/*
 * mdstat - the md driver's counters and what the MD/Net cartridge says
 * (sp1 driver-md).  Run as root.
 *
 *   mdstat	the cartridge (link, address) and the driver's counters
 *
 * The counters come from the driver (MDIOC_STATS on /dev/md0), which the
 * open loads when a cartridge is there.
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stropts.h>
#include <sys/types.h>
#include "md.h"

static char *
ip(unsigned char *a)
{
	static char b[4][20];
	static int n;

	n = (n + 1) & 3;
	sprintf(b[n], "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
	return b[n];
}

int
main(int argc, char **argv)
{
	static char *link[] = { "starting", "connecting", "up", "failed: check its settings" };
	struct md_stats st;
	struct strioctl ic;
	int fd;

	if ((fd = open("/dev/md0", O_RDWR)) < 0) {
		perror("/dev/md0 (no MD/Net cartridge, or the md module is not installed)");
		return 1;
	}
	ic.ic_cmd = MDIOC_STATS;
	ic.ic_timout = 5;
	ic.ic_len = sizeof st;
	ic.ic_dp = (char *)&st;
	if (ioctl(fd, I_STR, &ic) < 0) {
		perror("MDIOC_STATS");
		return 1;
	}
	if (!st.present) {
		printf("md0: the cartridge does not answer (restarting, or pulled)\n");
	} else {
		printf("md0: MD/Net cartridge %02x:%02x:%02x:%02x:%02x:%02x, WiFi %s, %s\n",
		    st.mac[0], st.mac[1], st.mac[2], st.mac[3], st.mac[4], st.mac[5],
		    st.status < 4 ? link[st.status] : "?", st.ring ? "8-frame ring" : "single window");
		printf("     address %s netmask %s gateway %s name server %s\n",
		    ip(st.ip), ip(st.mask), ip(st.gw), ip(st.dns));
	}
	printf("     in %lu frames, %lu bad, %lu without a buffer; out %lu, %lu bad, %lu dropped\n",
	    st.ipackets, st.ierrors, st.nomem, st.opackets, st.oerrors, st.txdead);
	printf("     ring resyncs %lu, acks repeated %lu, commits not echoed %lu, cartridge restarts %lu, polls %lu\n",
	    st.resync, st.reack, st.txnoack, st.rehello, st.polls);
	return 0;
}
