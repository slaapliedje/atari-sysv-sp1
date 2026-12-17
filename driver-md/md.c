/*
 * md - MD/Net, WiFi through a SidecarTridge Multi-device on the cartridge
 * port, for Atari System V: a DLPI STREAMS driver that the stock TCP/IP
 * links under IP and ARP (strcf: `cenet ip /dev/md md 0`, the interface
 * md0).  The cartridge (a Pico W running Neil Rackett's MD/Net firmware)
 * bridges whole Ethernet frames to its WiFi; this end runs the stack.
 *
 * Written from the firmware's protocol description (md-net,
 * docs/mailbox-protocol.md); the DLPI half is nu.c's (driver-nu).
 *
 * The cartridge port has no write line and no interrupt:
 * - read side: the window at 0xFA4000 (here 0xFFFA4000) holds a header
 *   (magic "MDNB", the MAC, the address the cartridge got by DHCP, the
 *   sequence numbers) and received frames, in a ring of eight 2048-byte
 *   slots at 0xFAC000 (or one frame at 0xFA5000 on firmware without the
 *   ring).  The cartridge rewrites a slot only after it was acked.
 * - write side: a load in 0xFB0000, the address carrying the message:
 *   bits 9-13 a channel, bits 1-8 a byte.  A frame is its length on
 *   channels 2 and 3, each byte on channel 4, then a commit on 5.
 * - a callout every tick qenable()s the read queue of one open minor;
 *   its service procedure (mdrsrv) does all of it, as in nu.
 *
 * The Atari shares the cartridge's MAC and its IP address: the address
 * is in the header (mdstat -c prints it), not something to ask DHCP for.
 *
 *	sh driver-md/mkmod.sh EXPORTS OUTDIR	(GCC 2.7.2 on the PC)
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/cred.h>
#include <sys/cmn_err.h>
#include <sys/stream.h>
#include <sys/stropts.h>
#include <sys/dlpi.h>
#include <sys/socket.h>
#include <net/if.h>

#include "md.h"

/* netinet/in.h is NOT included: under _KERNEL it declares an array of the
 * incomplete struct protosw. All we need from if_ether.h is this: */
typedef unsigned char ether_addr_t[6];

extern clock_t lbolt;

int mddevflag = 0;
volatile unsigned char md_sink;

#define MD_WIN		0xFFFA0000UL	/* the cartridge's read window (ROM4) */
#define MD_CMD		0xFFFB0000UL	/* loads here are messages (ROM3) */
#define MD_STATUS	0x4010		/* long: 2 = the WiFi is up */
#define MD_MAGIC	0x4020		/* long 'MDNB' */
#define MD_VER		0x4024
#define MD_MAC		0x4026
#define MD_CFG		0x4032		/* ip, mask, gateway, dns: 4 bytes each */
#define MD_RX1SEQ	0x4044		/* single window: sequence, length */
#define MD_RX1LEN	0x4046
#define MD_TXACK	0x4048
#define MD_CREDITS	0x404a		/* frames waiting behind the published ones */
#define MD_CAPS		0x404c		/* bit 0: the ring */
#define MD_RSEQ		0x404e		/* ring: newest sequence */
#define MD_RLEN		0x4050		/* ring: 8 lengths */
#define MD_RX1BUF	0x5000
#define MD_RBUF		0xc000		/* ring: 8 slots of 2048 */
#define MD_MAGICVAL	0x4d444e42UL

#define MDC_RXACK	1
#define MDC_TXLEN	2
#define MDC_TXLENHI	3
#define MDC_TXDATA	4
#define MDC_TXCOMMIT	5
#define MDC_HELLO	6
#define MDC_BYE		7

#define H8(o)	(*(volatile unsigned char *)(MD_WIN + (o)))
#define H16(o)	(*(volatile unsigned short *)(MD_WIN + (o)))
#define H32(o)	(*(volatile unsigned long *)(MD_WIN + (o)))
#define MDC(chan, v) \
	(md_sink = *(volatile unsigned char *)(MD_CMD + ((chan) << 9) + (((v) & 0xff) << 1)))

#define MD_MAXFRAME	1514
#define MD_NMINOR	8
#define MD_MAXQ		64		/* frames waiting to be sent */
#define MD_TXBURST	4		/* frames a pass of the service procedure */

static struct md_stats md_st;
static int md_up;			/* loaded and polled */
static int md_present;			/* the magic was there at the last poll */
static int md_ring;
static int md_tid;
static queue_t *md_pollq;
static unsigned short md_rseq;		/* ring: last sequence taken */
static unsigned short md_rx1seq;	/* single window: last sequence seen */
static unsigned char md_txseq;
static int md_txwait;			/* a commit not yet seen echoed */
static int md_idle;
static unsigned char md_txbuf[MD_MAXFRAME];

typedef struct {
	queue_t	*min_rdq;
	int	min_state;
	u_long	min_sap;
} enminor_t;

typedef struct {			/* LA's en_info_t, same offsets */
	unsigned char	if_flags;
	ether_addr_t	if_enaddr;		/* +1 */
	struct ifstats	if_stats;		/* +8 */
	unsigned int	if_wqcnt;		/* +48 */
	unsigned int	if_nextmin;		/* +52 */
} en_info_t;
#define ENF_RUNNING	1

static enminor_t en_min[MD_NMINOR];
static en_info_t en_if;
static unsigned char md_bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

extern struct ifstats *ifstats;
static void en_rproc();

/* ---------------------------------------------------------- mailbox half */

/*
 * Greet the cartridge: it forgets what it had published and takes the
 * mode from the version byte (2: the ring).  Its sequence numbers go on
 * from where they were, so they are read first.
 */
static void
md_hello()
{
	int i;

	md_ring = (H16(MD_CAPS) & 1) != 0;
	md_rseq = H16(MD_RSEQ);
	md_rx1seq = H16(MD_RX1SEQ);
	md_txseq = (unsigned char)H16(MD_TXACK);
	md_txwait = 0;
	md_idle = 0;
	MDC(0, 0);
	MDC(MDC_HELLO, md_ring ? 2 : 1);
	for (i = 0; i < 6; i++)
		en_if.if_enaddr[i] = md_st.mac[i] = H8(MD_MAC + i);
}

/* a frame of len bytes at window offset off */
static void
md_input(off, len)
unsigned long off;
int len;
{
	mblk_t *mp;

	if (len < 14 || len > MD_MAXFRAME) {
		md_st.ierrors++;
		return;
	}
	if ((mp = allocb(len, BPRI_MED)) == (mblk_t *)0) {
		md_st.nomem++;
		return;
	}
	bcopy((caddr_t)(MD_WIN + off), (caddr_t)mp->b_wptr, len);
	mp->b_wptr += len;
	md_st.ipackets++;
	en_rproc(mp);
}

/* take what the cartridge has published; 1 if there was something */
static int
md_recv()
{
	unsigned short newest, s;
	int n, took;

	if (!md_ring) {
		s = H16(MD_RX1SEQ);
		if (s == md_rx1seq)
			return 0;
		md_input((unsigned long)MD_RX1BUF, (int)H16(MD_RX1LEN));
		md_rx1seq = s;
		MDC(MDC_RXACK, s);
		return 1;
	}
	newest = H16(MD_RSEQ);
	n = (unsigned short)(newest - md_rseq);
	if (n > 8) {			/* the two sides lost each other */
		md_rseq = newest;
		MDC(MDC_RXACK, newest);
		md_st.resync++;
		return 0;
	}
	for (took = 0; md_rseq != newest; took++) {
		s = md_rseq + 1;
		md_input((unsigned long)MD_RBUF + (s & 7) * 2048UL,
		    (int)H16(MD_RLEN + (s & 7) * 2));
		md_rseq = s;
	}
	if (took) {
		MDC(MDC_RXACK, md_rseq);
		md_idle = 0;
		return 1;
	}
	/* frames wait behind a ring that does not move: the ack was lost */
	if (H16(MD_CREDITS) != 0 && ++md_idle >= 3) {
		MDC(MDC_RXACK, md_rseq);
		md_st.reack++;
		md_idle = 0;
	}
	return 0;
}

static void
md_xmit(mp)
mblk_t *mp;
{
	mblk_t *bp;
	register volatile unsigned char *d =
	    (volatile unsigned char *)(MD_CMD + (MDC_TXDATA << 9));
	register unsigned char *p;
	register int n;
	int len;

	len = 0;
	for (bp = mp; bp != (mblk_t *)0; bp = bp->b_cont) {
		n = bp->b_wptr - bp->b_rptr;
		if (n <= 0)
			continue;
		if (len + n > MD_MAXFRAME) {
			len = -1;
			break;
		}
		bcopy((caddr_t)bp->b_rptr, (caddr_t)(md_txbuf + len), n);
		len += n;
	}
	freemsg(mp);
	if (len < 14) {
		md_st.oerrors++;
		return;
	}
	MDC(MDC_TXLEN, len);
	MDC(MDC_TXLENHI, len >> 8);
	for (p = md_txbuf, n = len; n > 0; n--)
		md_sink = d[(unsigned int)*p++ << 1];
	MDC(MDC_TXCOMMIT, ++md_txseq);
	md_txwait = 1;
	md_st.opackets++;
}

/* send what the minors queued, round robin */
static int
md_send()
{
	queue_t *wq;
	mblk_t *mp;
	int s, tries, sent;

	sent = 0;
	s = splstr();
	for (tries = 0; en_if.if_wqcnt && tries < 2 * MD_NMINOR &&
	    sent < MD_TXBURST; tries++) {
		if (++en_if.if_nextmin >= MD_NMINOR)
			en_if.if_nextmin = 0;
		if (en_min[en_if.if_nextmin].min_rdq == (queue_t *)0)
			continue;
		wq = WR(en_min[en_if.if_nextmin].min_rdq);
		if ((mp = getq(wq)) == (mblk_t *)0)
			continue;
		en_if.if_wqcnt--;
		splx(s);
		md_xmit(mp);
		sent++;
		s = splstr();
	}
	splx(s);
	return sent;
}

/* frames queued for a cartridge that went away */
static void
md_drop()
{
	mblk_t *mp;
	int i, s;

	s = splstr();
	for (i = 0; i < MD_NMINOR; i++)
		if (en_min[i].min_rdq != (queue_t *)0)
			while ((mp = getq(WR(en_min[i].min_rdq))) != (mblk_t *)0) {
				freemsg(mp);
				md_st.txdead++;
			}
	en_if.if_wqcnt = 0;
	splx(s);
}

static void
md_ifstats()
{
	en_if.if_stats.ifs_ipackets = md_st.ipackets;
	en_if.if_stats.ifs_ierrors = md_st.ierrors + md_st.nomem;
	en_if.if_stats.ifs_opackets = md_st.opackets;
	en_if.if_stats.ifs_oerrors = md_st.oerrors + md_st.txdead + md_st.txnoack;
	en_if.if_stats.ifs_collisions = 0;
}

/* callout: the work itself is mdrsrv's, outside interrupt context */
static void
md_tick()
{
	if (md_up == 0)
		return;
	if (md_pollq != (queue_t *)0)
		qenable(md_pollq);
	md_tid = timeout(md_tick, (caddr_t)0, 1);
}

static int
md_magic()
{
	return H32(MD_MAGIC) == MD_MAGICVAL;
}

/* find the cartridge and greet it.  Process context (load or first open). */
static void
md_linit()
{
	int i;
	char mac[18];			/* xx:xx:xx:xx:xx:xx */

	if (md_up)
		return;
	if (!md_magic()) {
		cmn_err(CE_CONT, "md0: no MD/Net cartridge on the cartridge port\n");
		return;
	}
	md_hello();
	md_present = 1;
	for (i = 0; i < 6; i++) {
		mac[3 * i] = "0123456789abcdef"[(en_if.if_enaddr[i] >> 4) & 15];
		mac[3 * i + 1] = "0123456789abcdef"[en_if.if_enaddr[i] & 15];
		mac[3 * i + 2] = i < 5 ? ':' : '\0';
	}
	cmn_err(CE_CONT, "md0: MD/Net WiFi cartridge (%s), %s, WiFi %s\n", mac,
	    md_ring ? "8-frame ring" : "single window",
	    H32(MD_STATUS) == 2 ? "up" : "not up yet");
	en_if.if_flags |= ENF_RUNNING;
	md_up = 1;
	md_tid = timeout(md_tick, (caddr_t)0, 1);
}

/* ------------------------------------------------------------- DLPI half */

/* make mp's first block a fresh M_PCPROTO of `size` bytes, reusing it if it
 * is unshared and big enough (LA does the same), else allocating. */
static mblk_t *
en_reuse(mp, size)
mblk_t *mp;
int size;
{
	mblk_t *np;

	if (mp->b_datap->db_ref == 1 &&
	    (mp->b_datap->db_lim - mp->b_datap->db_base) >= size) {
		mp->b_rptr = mp->b_datap->db_base;
		mp->b_wptr = mp->b_rptr;
		if (mp->b_cont) {
			freemsg(mp->b_cont);
			mp->b_cont = (mblk_t *)0;
		}
		np = mp;
	} else {
		np = allocb(size, BPRI_MED);
		if (np == (mblk_t *)0)
			return (mblk_t *)0;
		freemsg(mp);
	}
	np->b_datap->db_type = M_PCPROTO;
	return np;
}

static void
en_error_ack(q, mp, prim, dlerr, unixerr)
queue_t *q;
mblk_t *mp;
long prim, dlerr, unixerr;
{
	mblk_t *np;
	dl_error_ack_t *ea;

	np = en_reuse(mp, sizeof(dl_error_ack_t));
	if (np == (mblk_t *)0) {
		freemsg(mp);
		return;
	}
	ea = (dl_error_ack_t *)np->b_wptr;
	ea->dl_primitive = DL_ERROR_ACK;
	ea->dl_error_primitive = prim;
	ea->dl_errno = dlerr;
	ea->dl_unix_errno = unixerr;
	np->b_wptr += sizeof(dl_error_ack_t);
	putnext(q, np);
}

static void
en_uderror_ind(q, mp, err)
queue_t *q;
mblk_t *mp;
long err;
{
	dl_uderror_ind_t *ue;

	mp->b_rptr = mp->b_datap->db_base;
	ue = (dl_uderror_ind_t *)mp->b_rptr;
	bzero((caddr_t)ue, sizeof(dl_uderror_ind_t));
	ue->dl_primitive = DL_UDERROR_IND;
	ue->dl_errno = err;
	mp->b_wptr = mp->b_rptr + sizeof(dl_uderror_ind_t);
	mp->b_datap->db_type = M_PCPROTO;
	putnext(q, mp);
}

static void
en_send_up(q, mp)
queue_t *q;
mblk_t *mp;
{
	int s;

	if (canput(q->q_next)) {
		s = splstr();
		putnext(q, mp);
		splx(s);
	} else
		freemsg(mp);
}

/* prepend a DL_UNITDATA_IND; dst/src point at 6-byte addresses */
static mblk_t *
en_mkind(data, dst, src)
mblk_t *data;
unsigned char *dst, *src;
{
	mblk_t *ip;
	dl_unitdata_ind_t *ui;

	ip = allocb(36, BPRI_HI);
	if (ip == (mblk_t *)0)
		return (mblk_t *)0;
	ui = (dl_unitdata_ind_t *)ip->b_wptr;
	ui->dl_primitive = DL_UNITDATA_IND;
	ui->dl_dest_addr_length = 6;
	ui->dl_dest_addr_offset = 24;
	ui->dl_src_addr_length = 6;
	ui->dl_src_addr_offset = 30;
	ui->dl_reserved = 0;
	bcopy((caddr_t)dst, (caddr_t)(ip->b_wptr + 24), 6);
	bcopy((caddr_t)src, (caddr_t)(ip->b_wptr + 30), 6);
	ip->b_wptr += 36;
	ip->b_datap->db_type = M_PROTO;
	ip->b_cont = data;
	return ip;
}

/* a received frame: route by ethertype to the minor bound to it; frames
 * nobody is bound to (IPv6, ...) are dropped quietly */
static void
en_rproc(mp)
mblk_t *mp;
{
	unsigned char *f;
	u_long type;
	int i;
	mblk_t *ip;

	f = mp->b_rptr;
	type = (f[12] << 8) | f[13];
	for (i = 0; i < MD_NMINOR; i++)
		if (en_min[i].min_sap == type && en_min[i].min_state == DL_IDLE)
			break;
	if (i == MD_NMINOR || en_min[i].min_rdq == (queue_t *)0) {
		freemsg(mp);
		return;
	}
	ip = en_mkind(mp, f, f + 6);
	if (ip == (mblk_t *)0) {
		freemsg(mp);
		return;
	}
	mp->b_rptr += 14;
	en_send_up(en_min[i].min_rdq, ip);
}

static void
en_proto(q, mp)
queue_t *q;
mblk_t *mp;
{
	enminor_t *min;
	union DL_primitives *p;
	mblk_t *np, *cp, *hp;
	unsigned char *dst, hdr[14];
	u_long sap;
	int i, s;

	min = (enminor_t *)q->q_ptr;
	p = (union DL_primitives *)mp->b_rptr;
	if ((en_if.if_flags & ENF_RUNNING) == 0) {
		en_error_ack(min->min_rdq, mp, (long)p->dl_primitive, (long)DL_NOTINIT, 0L);
		return;
	}
	switch (p->dl_primitive) {
	case DL_BIND_REQ:
		if (min->min_state != DL_UNBOUND) {
			en_error_ack(min->min_rdq, mp, (long)DL_BIND_REQ, (long)DL_OUTSTATE, 0L);
			return;
		}
		sap = p->bind_req.dl_sap;
		for (i = 0; i < MD_NMINOR; i++)
			if (en_min[i].min_state == DL_IDLE && en_min[i].min_sap == sap) {
				en_error_ack(min->min_rdq, mp, (long)DL_BIND_REQ, 0L, 0L);
				return;
			}
		min->min_state = DL_IDLE;
		min->min_sap = sap;
		np = en_reuse(mp, 30);
		if (np == (mblk_t *)0) {
			en_error_ack(min->min_rdq, mp, (long)DL_BIND_REQ, (long)DL_SYSERR, (long)ENOMEM);
			return;
		}
		{
			dl_bind_ack_t *ba = (dl_bind_ack_t *)np->b_wptr;
			ba->dl_primitive = DL_BIND_ACK;
			ba->dl_sap = sap;
			ba->dl_addr_length = 6;
			ba->dl_addr_offset = 24;
			ba->dl_max_conind = 0;
			ba->dl_growth = 0;
		}
		bcopy((caddr_t)en_if.if_enaddr, (caddr_t)(np->b_wptr + 24), 6);
		np->b_wptr += 30;
		putnext(min->min_rdq, np);
		return;

	case DL_UNBIND_REQ:
		if (min->min_state != DL_IDLE) {
			en_error_ack(min->min_rdq, mp, (long)DL_UNBIND_REQ, (long)DL_OUTSTATE, 0L);
			return;
		}
		min->min_state = DL_UNBOUND;
		min->min_sap = 0;
		np = en_reuse(mp, 8);
		if (np == (mblk_t *)0) {
			en_error_ack(min->min_rdq, mp, (long)DL_UNBIND_REQ, (long)DL_SYSERR, (long)ENOMEM);
			return;
		}
		{
			dl_ok_ack_t *oa = (dl_ok_ack_t *)np->b_wptr;
			oa->dl_primitive = DL_OK_ACK;
			oa->dl_correct_primitive = DL_UNBIND_REQ;
		}
		np->b_wptr += 8;
		putnext(min->min_rdq, np);
		return;

	case DL_INFO_REQ:
		np = en_reuse(mp, 70);
		if (np == (mblk_t *)0) {
			en_error_ack(min->min_rdq, mp, (long)DL_INFO_REQ, (long)DL_SYSERR, (long)ENOMEM);
			return;
		}
		{
			dl_info_ack_t *ia = (dl_info_ack_t *)np->b_wptr;
			bzero((caddr_t)ia, 64);
			ia->dl_primitive = DL_INFO_ACK;
			ia->dl_max_sdu = 1500;
			ia->dl_min_sdu = 1;
			ia->dl_mac_type = DL_ETHER;
			ia->dl_current_state = min->min_state;
			ia->dl_max_idu = 1500;
			ia->dl_service_mode = DL_CLDLS;
			ia->dl_provider_style = DL_STYLE1;
			ia->dl_addr_offset = 64;
			np->b_wptr += 64;
			if (min->min_state != DL_UNBOUND) {
				ia->dl_addr_length = 6;
				bcopy((caddr_t)en_if.if_enaddr, (caddr_t)np->b_wptr, 6);
				np->b_wptr += 6;
			}
		}
		putnext(min->min_rdq, np);
		return;

	case DL_UNITDATA_REQ:
		if (min->min_state != DL_IDLE) {
			en_uderror_ind(min->min_rdq, mp, (long)DL_OUTSTATE);
			return;
		}
		dst = mp->b_rptr + p->unitdata_req.dl_dest_addr_offset;
		if (bcmp((caddr_t)md_bcast, (caddr_t)dst, 6) == 0) {
			/* broadcasts are also heard locally, as LA does */
			cp = copymsg(mp);
			if (cp != (mblk_t *)0 && cp->b_cont != (mblk_t *)0) {
				np = en_mkind(cp->b_cont, dst, en_if.if_enaddr);
				if (np != (mblk_t *)0) {
					freeb(cp);
					en_send_up(min->min_rdq, np);
				} else
					freemsg(cp);
			} else if (cp != (mblk_t *)0)
				freemsg(cp);
		}
		bcopy((caddr_t)dst, (caddr_t)hdr, 6);
		bcopy((caddr_t)en_if.if_enaddr, (caddr_t)(hdr + 6), 6);
		hdr[12] = (unsigned char)(min->min_sap >> 8);
		hdr[13] = (unsigned char)min->min_sap;
		hp = allocb(14, BPRI_MED);
		if (hp == (mblk_t *)0) {
			en_uderror_ind(min->min_rdq, mp, (long)DL_UNDELIVERABLE);
			return;
		}
		bcopy((caddr_t)hdr, (caddr_t)hp->b_wptr, 14);
		hp->b_wptr += 14;
		hp->b_cont = mp->b_cont;
		mp->b_cont = (mblk_t *)0;
		freeb(mp);
		if (!md_present || en_if.if_wqcnt >= MD_MAXQ) {
			md_st.txdead++;		/* no cartridge to take it: no queue */
			freemsg(hp);
			return;
		}
		/* only queued here: mdrsrv puts it on the wire */
		s = splstr();
		putq(q, hp);
		en_if.if_wqcnt++;
		splx(s);
		if (md_pollq != (queue_t *)0)
			qenable(md_pollq);
		return;

	default:
		freemsg(mp);
		return;
	}
}

#define ENIOC_GETADDR	(('E' << 8) | 1)

static void
md_snap(st)
struct md_stats *st;
{
	int i;

	md_st.status = md_present ? H32(MD_STATUS) : 0;
	md_st.caps = md_present ? H16(MD_CAPS) : 0;
	md_st.ring = md_ring;
	md_st.present = md_present;
	if (md_present)
		for (i = 0; i < 4; i++) {
			md_st.ip[i] = H8(MD_CFG + i);
			md_st.mask[i] = H8(MD_CFG + 4 + i);
			md_st.gw[i] = H8(MD_CFG + 8 + i);
			md_st.dns[i] = H8(MD_CFG + 12 + i);
		}
	bcopy((caddr_t)&md_st, (caddr_t)st, sizeof *st);
}

static void
en_ioctl(q, mp)
queue_t *q;
mblk_t *mp;
{
	struct iocblk *ioc;
	mblk_t *dp;
	int n;

	ioc = (struct iocblk *)mp->b_rptr;
	mp->b_datap->db_type = M_IOCNAK;
	if ((mp->b_wptr - mp->b_rptr) < sizeof(struct iocblk) ||
	    ioc->ioc_count == TRANSPARENT) {
		qreply(q, mp);
		return;
	}
	switch (ioc->ioc_cmd) {
	case ENIOC_GETADDR:
		n = 6;
		break;
	case MDIOC_STATS:
		n = sizeof(struct md_stats);
		break;
	default:
		qreply(q, mp);
		return;
	}
	dp = mp->b_cont;
	if (dp == (mblk_t *)0 || (dp->b_datap->db_lim - dp->b_datap->db_base) < n) {
		if (dp)
			freemsg(dp);
		dp = allocb(n, BPRI_MED);
		mp->b_cont = dp;
	}
	if (dp == (mblk_t *)0) {
		ioc->ioc_error = ENOMEM;
		qreply(q, mp);
		return;
	}
	dp->b_rptr = dp->b_datap->db_base;
	if (ioc->ioc_cmd == ENIOC_GETADDR)
		bcopy((caddr_t)en_if.if_enaddr, (caddr_t)dp->b_rptr, 6);
	else
		md_snap((struct md_stats *)dp->b_rptr);
	dp->b_wptr = dp->b_rptr + n;
	ioc->ioc_count = n;
	ioc->ioc_error = 0;
	mp->b_datap->db_type = M_IOCACK;
	qreply(q, mp);
}

static int
mdwput(q, mp)
queue_t *q;
mblk_t *mp;
{
	switch (mp->b_datap->db_type) {
	case M_PROTO:
	case M_PCPROTO:
		en_proto(q, mp);
		break;
	case M_IOCTL:
		en_ioctl(q, mp);
		break;
	case M_FLUSH:
		if (*mp->b_rptr & FLUSHW) {
			int s = splstr();
			mblk_t *fp;

			while ((fp = getq(q)) != (mblk_t *)0) {
				freemsg(fp);
				if (en_if.if_wqcnt)
					en_if.if_wqcnt--;
			}
			splx(s);
			*mp->b_rptr &= ~FLUSHW;
		}
		if (*mp->b_rptr & FLUSHR) {
			flushq(RD(q), FLUSHDATA);
			qreply(q, mp);
		} else
			freemsg(mp);
		break;
	default:
		freemsg(mp);
		break;
	}
	return 0;
}

/* read-side service procedure: all the cartridge's work */
static int
mdrsrv(q)
queue_t *q;
{
	int i, work;

	if (md_up == 0)
		return 0;
	md_st.polls++;
	if (!md_magic()) {
		/* the cartridge is restarting (its window reads as zeros) or
		 * was pulled: nothing to talk to until the magic is back */
		if (md_present) {
			md_present = 0;
			md_drop();
		}
		return 0;
	}
	if (!md_present || (md_ring && H16(MD_RX1SEQ) != md_rx1seq)) {
		/* back, or it restarted between two polls: it is in
		 * single-window mode again and publishing there */
		md_hello();
		md_present = 1;
		md_st.rehello++;
	}
	if (md_txwait) {
		if ((unsigned char)H16(MD_TXACK) == md_txseq)
			md_txwait = 0;
		else if (++md_txwait > 4) {	/* three ticks and no echo */
			md_st.txnoack++;
			md_txwait = 0;
		}
	}
	work = 0;
	for (i = 0; i < 4; i++) {
		work = md_recv();
		work |= md_send();
		if (!work)
			break;
	}
	md_ifstats();
	if (work)		/* frames still coming: again before the next tick */
		qenable(q);
	return 0;
}

/*
 * XGETEDT (sysm68k 76), what prtconf prints under the MD line of the
 * boot's hardware page; see nudriverinfo.
 */
struct md_xedt {
	char		x_name[64];
	int		x_unit;
	unsigned int	x_ksize;
};

int
mddriverinfo(dev, cmd, buf, len)
dev_t dev;
int cmd;
caddr_t buf;
int len;
{
	static char text[] = "MD/Net WiFi cartridge 00:00:00:00:00:00";
	struct md_xedt x;
	int n, i;

	if (cmd != 76)
		return EINVAL;
	if (md_up == 0)
		md_linit();
	n = md_up ? 1 : 0;
	if (len == sizeof n)
		return copyout((caddr_t)&n, buf, sizeof n) ? EFAULT : 0;
	if (len != sizeof n + n * sizeof x)
		return EINVAL;
	if (copyout((caddr_t)&n, buf, sizeof n))
		return EFAULT;
	if (n == 0)
		return 0;
	for (i = 0; i < 6; i++) {
		text[22 + 3 * i] = "0123456789abcdef"[(en_if.if_enaddr[i] >> 4) & 15];
		text[23 + 3 * i] = "0123456789abcdef"[en_if.if_enaddr[i] & 15];
	}
	bzero((caddr_t)&x, sizeof x);
	bcopy((caddr_t)text, (caddr_t)x.x_name, sizeof text);
	x.x_unit = 0;
	x.x_ksize = 16;
	return copyout((caddr_t)&x, buf + sizeof n, sizeof x) ? EFAULT : 0;
}

static int
mdopen(q, devp, flag, sflag, crp)
queue_t *q;
dev_t *devp;
int flag, sflag;
struct cred *crp;
{
	int m;

	if (sflag == MODOPEN)
		return EINVAL;
	if (q->q_ptr)
		return 0;				/* already open */
	if (sflag == CLONEOPEN) {
		for (m = 0; m < MD_NMINOR; m++)
			if (en_min[m].min_rdq == (queue_t *)0)
				break;
		if (m == MD_NMINOR)
			return ENOSPC;
		*devp = makedevice(itoemajor(getmajor(*devp), -1), m);
	} else {
		m = getminor(*devp);
		if (m < 0 || m >= MD_NMINOR)
			return EINVAL;
	}
	/* without a cartridge the open still succeeds (and DLPI answers
	 * DL_NOTINIT): a failed open would make slink at boot take down
	 * every interface */
	md_linit();
	q->q_ptr = (caddr_t)&en_min[m];
	WR(q)->q_ptr = (caddr_t)&en_min[m];
	en_min[m].min_rdq = q;
	en_min[m].min_state = DL_UNBOUND;
	en_min[m].min_sap = 0;
	if (md_pollq == (queue_t *)0)
		md_pollq = q;
	return 0;
}

static int
mdclose(q, flag, crp)
queue_t *q;
int flag;
struct cred *crp;
{
	enminor_t *min;
	mblk_t *mp;
	int s, i;

	min = (enminor_t *)q->q_ptr;
	s = splstr();
	while ((mp = getq(WR(q))) != (mblk_t *)0) {	/* frames never sent */
		freemsg(mp);
		if (en_if.if_wqcnt)
			en_if.if_wqcnt--;
	}
	q->q_ptr = (caddr_t)0;
	WR(q)->q_ptr = (caddr_t)0;
	min->min_rdq = (queue_t *)0;
	min->min_state = DL_UNBOUND;
	min->min_sap = 0;
	if (md_pollq == q) {		/* hand the poll to another open minor */
		md_pollq = (queue_t *)0;
		for (i = 0; i < MD_NMINOR; i++)
			if (en_min[i].min_rdq != (queue_t *)0) {
				md_pollq = en_min[i].min_rdq;
				break;
			}
	}
	splx(s);
	return 0;
}

static struct module_info md_minfo = { 0x4d44, "md", 1, 1500, 4800, 2000 };
static struct qinit mdrinit = { 0, mdrsrv, mdopen, mdclose, 0, &md_minfo, 0 };
static struct qinit mdwinit = { mdwput, 0, 0, 0, 0, &md_minfo, 0 };
struct streamtab mdinfo = { &mdrinit, &mdwinit, 0, 0 };

/* register the interface for netstat -i */
void
mdstart()
{
	en_if.if_stats.ifs_name = "md";
	en_if.if_stats.ifs_unit = 0;
	en_if.if_stats.ifs_active = 1;
	en_if.if_stats.ifs_mtu = 1500;
	en_if.if_stats.ifs_next = ifstats;
	ifstats = &en_if.if_stats;
}

/*
 * md is a loadable module (sp1 dlm/): a STREAMS driver on external major
 * 47, registered at boot with `modadmin -r sdev md 47`; the first open of
 * /dev/md0 (the clone device, minor 47) loads it.  The load fails (ENXIO)
 * when no MD/Net cartridge answers, so whether one is there is whether
 * the module loads.
 */
#include <sys/conf.h>
#include "sys/moddefs.h"

static int md_load(), md_unload();

struct mod_drv_data md_drvdata[] = {
	{ { 0 }, 0, 0,
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, mddriverinfo, 0, 0, &mdinfo, &mddevflag },
	  47, 1 }
};

MOD_DRV_WRAPPER(md, md_load, md_unload, 0, "MD/Net WiFi cartridge (md)");

static int
md_load()
{
	md_linit();
	if (md_up == 0)
		return ENXIO;
	mdstart();
	return 0;
}

static int
md_unload()
{
	struct ifstats **pp;
	int m, s;

	for (m = 0; m < MD_NMINOR; m++)
		if (en_min[m].min_rdq != (queue_t *)0)
			return EBUSY;
	s = splstr();
	md_up = 0;			/* md_tick stops re-arming */
	untimeout(md_tid);
	for (pp = &ifstats; *pp != (struct ifstats *)0; pp = &(*pp)->ifs_next)
		if (*pp == &en_if.if_stats) {
			*pp = en_if.if_stats.ifs_next;
			break;
		}
	splx(s);
	if (md_present && md_magic())
		MDC(MDC_BYE, 0);
	md_present = 0;
	return 0;
}
