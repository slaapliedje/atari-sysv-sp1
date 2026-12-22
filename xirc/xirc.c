/*
 * xirc - a Motif window for ircII
 *
 * ircII does the talking: the connection (TLS through Manx's stack on
 * Atari System V), PINGs, CTCP answers, its records. xirc starts it as
 *
 *	irc -d -b -l SCRIPT [-e irc off] NICK SERVER:PORT
 *
 * on two pipes. SCRIPT (xirc.irc, built in as script.h) has ircII echo
 * every line from the server tagged "@XIRC@ ", and turns ircII's own
 * display of messages, joins, names and topics off; xirc reads the tagged
 * lines as IRC and keeps a buffer per channel and per private chat, with
 * the channel's nicks and topic. ircII's other output (whois, errors,
 * /help) comes untagged and is shown in the buffer on screen. What is
 * typed goes to ircII: text as /quote PRIVMSG to the buffer's channel or
 * nick, the commands that need a channel with the one on screen, the rest
 * as typed.
 *
 * Motif 1.1 calls only: on Atari System V it is linked against the
 * system's own libXm.so (OSF/Motif 1.1.1), and builds the same with
 * Motif 2 elsewhere.
 *
 * Part of the Atari System V service pack (sp1): GPL version 2, see
 * ../LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <X11/Intrinsic.h>
#include <X11/StringDefs.h>
#include <X11/Shell.h>
#include <Xm/Xm.h>
#include <Xm/MainW.h>
#include <Xm/Form.h>
#include <Xm/Text.h>
#include <Xm/TextF.h>
#include <Xm/List.h>
#include <Xm/Label.h>
#include <Xm/PushB.h>
#include <Xm/CascadeB.h>
#include <Xm/RowColumn.h>
#include <Xm/SelectioB.h>
#include <Xm/MessageB.h>
#include <Xm/ToggleB.h>
#include <Xm/Separator.h>
#include <Xm/Protocols.h>

#include "script.h"

#define TAG		"@XIRC@ "
#define MAXBUF		64		/* buffers: status, channels, chats */
#define TEXTMAX		40000		/* a buffer's text is cut back to ... */
#define TEXTKEEP	30000		/* ... this, at a line's start */
#define MAXNICK		400		/* nicks shown for a channel */
#define NICKLEN		32
#define CHUNK		400		/* longest text in one PRIVMSG */
#define HIST		40		/* lines typed, for Up and Down */
#define NARG		24		/* Args for one widget, at most */

enum { B_STATUS, B_CHANNEL, B_CHAT };

typedef struct {
	char	pfx;			/* '@', '+' or ' ' */
	char	nick[NICKLEN];
} Nick;

typedef struct {
	int	type;
	char	name[64];
	char	*text;
	int	len, cap;
	char	topic[400];
	Nick	*nicks;
	int	nnick;
	int	names_open;		/* a 353 list is being read */
	int	joined;
	int	unread, mention;
} Buf;

static XtAppContext app;
static Widget top, textw, inputw, topicw, buflist, nicklist, targetw;
static Widget connect_dlg, join_dlg;
static Widget dlg_nick, dlg_server, dlg_port, dlg_name, dlg_tls, dlg_chans;

static Buf	*bufs[MAXBUF];
static int	nbuf, cur;		/* cur: the buffer on screen */
static char	me[NICKLEN];		/* our nick, from 001 and NICK */

static pid_t	child = -1;
static int	to_irc = -1, from_irc = -1;
static XtInputId in_id;
static char	inbuf[8192];
static int	inlen;
static char	script_path[256];
static char	ircprog[256] = "irc";

static char	cf_nick[NICKLEN], cf_server[128] = "irc.libera.chat";
static char	cf_name[128], cf_chans[256];
static int	cf_port = 6697, cf_tls = 1;

static char	*hist[HIST];
static int	nhist, hpos;

static void	show(int b);
static void	disconnect_irc(void);

/* --- small things ------------------------------------------------------ */

static char *
copystr(const char *s)
{
	char *p = malloc(strlen(s) + 1);

	if (p)
		strcpy(p, s);
	return p;
}

static int
eqcase(const char *a, const char *b)
{
	while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b))
		a++, b++;
	return *a == *b || tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

static int
ischan(const char *s)
{
	return *s == '#' || *s == '&' || *s == '+' || *s == '!';
}

/* the first n bytes of a and b the same, case aside */
static int
ncase(const char *a, const char *b, int n)
{
	for (; n > 0; n--, a++, b++)
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return 0;
	return 1;
}

/* copy at most n-1 bytes of s into d */
static void
put(char *d, const char *s, int n)
{
	strncpy(d, s, n - 1);
	d[n - 1] = '\0';
}

/* IRC's colours, bold, underline and reverse out of s, in place */
static void
plain(char *s)
{
	char *d = s;

	while (*s) {
		unsigned char c = *s;

		if (c == 3) {			/* ^C, then fg[,bg] */
			s++;
			if (isdigit((unsigned char)*s)) s++;
			if (isdigit((unsigned char)*s)) s++;
			if (*s == ',' && isdigit((unsigned char)s[1])) {
				s += 2;
				if (isdigit((unsigned char)*s)) s++;
			}
			continue;
		}
		if (c == 2 || c == 15 || c == 22 || c == 29 || c == 31 || c == 30 || c == 17) {
			s++;
			continue;
		}
		if (c < 32 && c != '\t') {
			s++;
			continue;
		}
		*d++ = *s++;
	}
	*d = '\0';
}

/* --- buffers ----------------------------------------------------------- */

static XmString
listname(Buf *b)
{
	char s[80];

	sprintf(s, "%c %.60s", b->mention ? '!' : b->unread ? '*' : ' ', b->name);
	return XmStringCreateSimple(s);
}

static void
relabel(int i)
{
	XmString x = listname(bufs[i]);

	XmListReplaceItemsPos(buflist, &x, 1, i + 1);
	XmStringFree(x);
	if (i == cur)
		XmListSelectPos(buflist, i + 1, False);
}

static int
findbuf(const char *name)
{
	int i;

	for (i = 0; i < nbuf; i++)
		if (eqcase(bufs[i]->name, name))
			return i;
	return -1;
}

static int
newbuf(int type, const char *name)
{
	Buf *b;
	XmString x;
	int i = findbuf(name);

	if (i >= 0)
		return i;
	if (nbuf == MAXBUF)
		return 0;
	b = (Buf *)calloc(1, sizeof *b);
	if (b == NULL)
		return 0;
	b->type = type;
	put(b->name, name, sizeof b->name);
	b->cap = 4096;
	b->text = malloc(b->cap);
	if (b->text == NULL) {
		free(b);
		return 0;
	}
	b->text[0] = '\0';
	bufs[nbuf] = b;
	x = listname(b);
	XmListAddItemUnselected(buflist, x, 0);
	XmStringFree(x);
	return nbuf++;
}

static void
freebuf(int i)
{
	Buf *b = bufs[i];

	if (i == 0)
		return;
	free(b->text);
	free(b->nicks);
	free(b);
	for (; i < nbuf - 1; i++)
		bufs[i] = bufs[i + 1];
	nbuf--;
}

/* a line into buffer i, with the time in front */
static void
addline(int i, const char *line)
{
	Buf *b;
	char stamp[16], *s;
	int n, add;
	time_t t;
	struct tm *tm;

	if (i < 0 || i >= nbuf)
		i = 0;
	b = bufs[i];
	time(&t);
	tm = localtime(&t);
	sprintf(stamp, "%02d:%02d ", tm->tm_hour, tm->tm_min);
	s = malloc(strlen(stamp) + strlen(line) + 2);
	if (s == NULL)
		return;
	sprintf(s, "%s%s\n", stamp, line);
	plain(s + strlen(stamp));
	n = strlen(s);
	if (s[n - 1] != '\n') {		/* (plain() took the newline) */
		s[n++] = '\n';
		s[n] = '\0';
	}
	add = n;
	if (b->len + add + 1 > b->cap) {
		int nc = b->cap;
		char *p;

		while (b->len + add + 1 > nc)
			nc *= 2;
		p = realloc(b->text, nc);
		if (p == NULL) {
			free(s);
			return;
		}
		b->text = p;
		b->cap = nc;
	}
	memcpy(b->text + b->len, s, add + 1);
	b->len += add;
	if (i == cur) {
		XmTextPosition end = XmTextGetLastPosition(textw);

		XmTextInsert(textw, end, s);
	}
	if (b->len > TEXTMAX) {		/* drop the oldest lines */
		char *cut = b->text + (b->len - TEXTKEEP);
		int drop;

		while (*cut && *cut != '\n')
			cut++;
		if (*cut)
			cut++;
		drop = cut - b->text;
		memmove(b->text, cut, b->len - drop + 1);
		b->len -= drop;
		if (i == cur)
			XmTextReplace(textw, 0, drop, "");
	}
	if (i == cur)
		XmTextShowPosition(textw, XmTextGetLastPosition(textw));
	free(s);
}

/* the same, marked unread (and a mention, if it names us) when not shown */
static void
say(int i, const char *line, int mention)
{
	if (i < 0 || i >= nbuf)
		i = 0;
	addline(i, line);
	if (i != cur) {
		Buf *b = bufs[i];
		int was = b->unread * 2 + b->mention;

		b->unread = 1;
		if (mention)
			b->mention = 1;
		if (was != b->unread * 2 + b->mention)
			relabel(i);
	}
}

static void
sayf1(int i, const char *fmt, const char *a)
{
	char s[1024];

	sprintf(s, fmt, a);
	say(i, s, 0);
}

/* --- nicks ------------------------------------------------------------- */

static int
nickcmp(const void *a, const void *b)
{
	const Nick *x = a, *y = b;
	int rx = x->pfx == '@' ? 0 : x->pfx == '+' ? 1 : 2;
	int ry = y->pfx == '@' ? 0 : y->pfx == '+' ? 1 : 2;
	const char *p, *q;

	if (rx != ry)
		return rx - ry;
	for (p = x->nick, q = y->nick; *p && tolower((unsigned char)*p) == tolower((unsigned char)*q); p++, q++)
		;
	return tolower((unsigned char)*p) - tolower((unsigned char)*q);
}

static void
shownicks(void)
{
	Buf *b = bufs[cur];
	XmString *items;
	int i;
	char s[NICKLEN + 2];

	XmListDeleteAllItems(nicklist);
	if (b->type != B_CHANNEL || b->nnick == 0)
		return;
	items = (XmString *)malloc(b->nnick * sizeof *items);
	if (items == NULL)
		return;
	for (i = 0; i < b->nnick; i++) {
		sprintf(s, "%c%s", b->nicks[i].pfx, b->nicks[i].nick);
		items[i] = XmStringCreateSimple(s);
	}
	XmListAddItems(nicklist, items, b->nnick, 0);
	for (i = 0; i < b->nnick; i++)
		XmStringFree(items[i]);
	free(items);
}

static int
findnick(Buf *b, const char *nick)
{
	int i;

	for (i = 0; i < b->nnick; i++)
		if (eqcase(b->nicks[i].nick, nick))
			return i;
	return -1;
}

static void
addnick(int bi, const char *n, int sort)
{
	Buf *b = bufs[bi];
	char pfx = ' ';

	for (; *n == '@' || *n == '+' || *n == '%' || *n == '~' || *n == '&'; n++)
		if (*n != '+')
			pfx = '@';		/* (half-ops and owners shown as ops) */
		else if (pfx == ' ')
			pfx = '+';
	if (!*n || findnick(b, n) >= 0 || b->nnick >= MAXNICK)
		return;
	if (b->nicks == NULL) {
		b->nicks = (Nick *)malloc(MAXNICK * sizeof(Nick));
		if (b->nicks == NULL)
			return;
	}
	b->nicks[b->nnick].pfx = pfx;
	put(b->nicks[b->nnick].nick, n, NICKLEN);
	b->nnick++;
	if (sort) {
		qsort(b->nicks, b->nnick, sizeof(Nick), nickcmp);
		if (bi == cur)
			shownicks();
	}
}

static int
delnick(int bi, const char *n)
{
	Buf *b = bufs[bi];
	int i = findnick(b, n);

	if (i < 0)
		return 0;
	memmove(&b->nicks[i], &b->nicks[i + 1], (b->nnick - i - 1) * sizeof(Nick));
	b->nnick--;
	if (bi == cur)
		shownicks();
	return 1;
}

/* --- ircII ------------------------------------------------------------- */

static void
send_irc(const char *line)
{
	int n = strlen(line);

	if (to_irc < 0) {
		say(cur, "*** Not connected: Server, Connect... first.", 0);
		return;
	}
	if (write(to_irc, line, n) != n || write(to_irc, "\n", 1) != 1)
		say(0, "*** Could not talk to irc.", 0);
}

/* a PRIVMSG (or ACTION) to target, cut into lines the server takes */
static void
privmsg(const char *target, const char *text, int action)
{
	char line[600], piece[CHUNK + 1];
	int n = strlen(text);

	while (n > 0) {
		int k = n > CHUNK ? CHUNK : n;

		if (k < n) {			/* cut at a space, if there is one */
			int j = k;

			while (j > CHUNK / 2 && text[j] != ' ')
				j--;
			if (text[j] == ' ')
				k = j;
		}
		memcpy(piece, text, k);
		piece[k] = '\0';
		if (action)
			sprintf(line, "/describe %s %s", target, piece);
		else
			sprintf(line, "/quote PRIVMSG %s :%s", target, piece);
		send_irc(line);
		text += k;
		n -= k;
		while (*text == ' ')
			text++, n--;
	}
}

/* the IRC line s (without the tag) */
static void
from_server(char *s)
{
	char *prefix = NULL, *cmd, *arg[16], *nick, *p;
	char who[NICKLEN], line[1200];
	int na = 0, i, b;

	if (*s == ':')
		s++;
	/* ircII hands raw_irc "PREFIX COMMAND ARGS", or "* COMMAND ARGS" for a
	 * line without a prefix */
	prefix = s;
	if ((p = strchr(s, ' ')) == NULL)
		return;
	*p++ = '\0';
	cmd = p;
	if ((p = strchr(cmd, ' ')) != NULL) {
		*p++ = '\0';
		while (p && *p && na < 15) {
			if (*p == ':') {
				arg[na++] = p + 1;
				break;
			}
			arg[na++] = p;
			if ((p = strchr(p, ' ')) != NULL) {
				*p++ = '\0';
				while (*p == ' ')
					p++;
			}
		}
	}
	arg[na] = NULL;
	put(who, prefix, sizeof who);
	if ((nick = strchr(who, '!')) != NULL)
		*nick = '\0';
	nick = who;

	if (strcmp(cmd, "001") == 0 && na > 0) {
		put(me, arg[0], sizeof me);
		sayf1(0, "*** Connected as %s.", me);
		XtVaSetValues(top, XmNtitle, "xirc", NULL);
		if (cf_chans[0]) {
			sprintf(line, "/quote JOIN %.500s", cf_chans);
			send_irc(line);
		}
	} else if (strcmp(cmd, "PRIVMSG") == 0 && na > 1) {
		char *t = arg[1];
		int act = 0, ment;

		if (*t == '\001') {
			if (strncmp(t, "\001ACTION ", 8) != 0)
				return;		/* other CTCPs: ircII answers them */
			act = 1;
			t += 8;
			if ((p = strchr(t, '\001')) != NULL)
				*p = '\0';
		}
		if (ischan(arg[0]))
			b = newbuf(B_CHANNEL, arg[0]);
		else
			b = newbuf(B_CHAT, nick);
		ment = me[0] && (strstr(t, me) != NULL || !ischan(arg[0]));
		if (act)
			sprintf(line, "* %s %.1000s", nick, t);
		else
			sprintf(line, "<%s> %.1000s", nick, t);
		say(b, line, ment);
	} else if (strcmp(cmd, "NOTICE") == 0 && na > 1) {
		if (strchr(prefix, '!') == NULL || !me[0])
			b = 0;			/* from a server */
		else if (ischan(arg[0]))
			b = newbuf(B_CHANNEL, arg[0]);
		else if ((b = findbuf(nick)) < 0)
			b = cur;
		if (arg[1][0] == '\001')
			return;			/* CTCP replies: ircII shows them */
		sprintf(line, "-%s- %.1000s", nick, arg[1]);
		say(b, line, 0);
	} else if (strcmp(cmd, "JOIN") == 0 && na > 0) {
		b = newbuf(B_CHANNEL, arg[0]);
		if (eqcase(nick, me)) {
			bufs[b]->joined = 1;
			bufs[b]->nnick = 0;
			bufs[b]->names_open = 0;
			sayf1(b, "*** You joined %s.", arg[0]);
			show(b);
		} else {
			sprintf(line, "--> %s (%.200s) joined %s", nick,
			    strchr(prefix, '!') ? strchr(prefix, '!') + 1 : "", arg[0]);
			say(b, line, 0);
			addnick(b, nick, 1);
		}
	} else if (strcmp(cmd, "PART") == 0 && na > 0) {
		if ((b = findbuf(arg[0])) < 0)
			return;
		if (eqcase(nick, me)) {
			bufs[b]->joined = 0;
			bufs[b]->nnick = 0;
			if (b == cur)
				shownicks();
			sayf1(b, "*** You left %s.", arg[0]);
		} else {
			sprintf(line, "<-- %s left %s%s%.300s%s", nick, arg[0],
			    na > 1 && *arg[1] ? " (" : "", na > 1 ? arg[1] : "",
			    na > 1 && *arg[1] ? ")" : "");
			say(b, line, 0);
			delnick(b, nick);
		}
	} else if (strcmp(cmd, "QUIT") == 0) {
		sprintf(line, "<-- %s quit (%.300s)", nick, na > 0 ? arg[0] : "");
		for (i = 1; i < nbuf; i++)
			if ((bufs[i]->type == B_CHANNEL && delnick(i, nick)) ||
			    (bufs[i]->type == B_CHAT && eqcase(bufs[i]->name, nick)))
				say(i, line, 0);
	} else if (strcmp(cmd, "NICK") == 0 && na > 0) {
		int mine = eqcase(nick, me);

		sprintf(line, "*** %s is now known as %.60s", nick, arg[0]);
		if (mine) {
			put(me, arg[0], sizeof me);
			say(0, line, 0);
		}
		for (i = 1; i < nbuf; i++) {
			Buf *bb = bufs[i];
			int k;

			if (bb->type == B_CHANNEL && (k = findnick(bb, nick)) >= 0) {
				put(bb->nicks[k].nick, arg[0], NICKLEN);
				qsort(bb->nicks, bb->nnick, sizeof(Nick), nickcmp);
				if (i == cur)
					shownicks();
				say(i, line, 0);
			} else if (bb->type == B_CHAT && eqcase(bb->name, nick)) {
				put(bb->name, arg[0], sizeof bb->name);
				relabel(i);
				say(i, line, 0);
			}
		}
	} else if (strcmp(cmd, "KICK") == 0 && na > 1) {
		if ((b = findbuf(arg[0])) < 0)
			return;
		sprintf(line, "<-- %s was kicked from %s by %s (%.300s)", arg[1],
		    arg[0], nick, na > 2 ? arg[2] : "");
		say(b, line, eqcase(arg[1], me));
		if (eqcase(arg[1], me)) {
			bufs[b]->joined = 0;
			bufs[b]->nnick = 0;
			if (b == cur)
				shownicks();
		} else
			delnick(b, arg[1]);
	} else if (strcmp(cmd, "TOPIC") == 0 && na > 1) {
		b = newbuf(B_CHANNEL, arg[0]);
		put(bufs[b]->topic, arg[1], sizeof bufs[b]->topic);
		plain(bufs[b]->topic);
		if (b == cur)
			XmTextFieldSetString(topicw, bufs[b]->topic);
		sprintf(line, "*** %s set the topic: %.1000s", nick, arg[1]);
		say(b, line, 0);
	} else if (strcmp(cmd, "332") == 0 && na > 2) {
		b = newbuf(B_CHANNEL, arg[1]);
		put(bufs[b]->topic, arg[2], sizeof bufs[b]->topic);
		plain(bufs[b]->topic);
		if (b == cur)
			XmTextFieldSetString(topicw, bufs[b]->topic);
		sprintf(line, "*** Topic: %.1000s", arg[2]);
		say(b, line, 0);
	} else if (strcmp(cmd, "331") == 0 && na > 1) {
		if ((b = findbuf(arg[1])) >= 0)
			say(b, "*** No topic is set.", 0);
	} else if (strcmp(cmd, "353") == 0 && na > 3) {
		Buf *bb;

		b = newbuf(B_CHANNEL, arg[2]);
		bb = bufs[b];
		if (!bb->names_open) {		/* a new list: start afresh */
			bb->nnick = 0;
			bb->names_open = 1;
		}
		for (p = strtok(arg[3], " "); p; p = strtok(NULL, " "))
			addnick(b, p, 0);
	} else if (strcmp(cmd, "366") == 0 && na > 1) {
		if ((b = findbuf(arg[1])) < 0)
			return;
		bufs[b]->names_open = 0;
		qsort(bufs[b]->nicks, bufs[b]->nnick, sizeof(Nick), nickcmp);
		if (b == cur)
			shownicks();
		sprintf(line, "*** %d in %s.", bufs[b]->nnick, bufs[b]->name);
		say(b, line, 0);
	} else if (strcmp(cmd, "MODE") == 0 && na > 1 && ischan(arg[0])) {
		char *m = arg[1];
		int on = 1, ai = 2;

		if ((b = findbuf(arg[0])) < 0)
			return;
		line[0] = '\0';
		for (i = 1; i < na; i++) {
			strcat(line, " ");
			strncat(line, arg[i], 100);
		}
		sprintf(line + strlen(line), "  (by %s)", nick);
		{
			char out[1300];

			sprintf(out, "*** Mode %s%.1100s", arg[0], line);
			say(b, out, 0);
		}
		for (; *m; m++) {		/* +o, -o, +v, -v */
			if (*m == '+' || *m == '-') {
				on = *m == '+';
				continue;
			}
			if (strchr("ovhbkleIq", *m) == NULL || ai >= na)
				continue;
			if (*m == 'l' && !on)
				continue;
			if (*m == 'o' || *m == 'v') {
				Buf *bb = bufs[b];
				int k = findnick(bb, arg[ai]);

				if (k >= 0) {
					if (on)
						bb->nicks[k].pfx = *m == 'o' ? '@' :
						    bb->nicks[k].pfx == '@' ? '@' : '+';
					else if ((*m == 'o' && bb->nicks[k].pfx == '@') ||
					    (*m == 'v' && bb->nicks[k].pfx == '+'))
						bb->nicks[k].pfx = ' ';
					qsort(bb->nicks, bb->nnick, sizeof(Nick), nickcmp);
					if (b == cur)
						shownicks();
				}
			}
			ai++;
		}
	} else if (strcmp(cmd, "INVITE") == 0 && na > 1) {
		sprintf(line, "*** %s invites you to %.200s (/join %.200s)", nick, arg[1], arg[1]);
		say(cur, line, 1);
	} else if (strcmp(cmd, "ERROR") == 0) {
		sayf1(0, "*** Server: %.1000s", na > 0 ? arg[0] : "");
	}
	/* the other numerics: ircII shows them itself, untagged */
}

static void
from_irc_line(char *s)
{
	if (strncmp(s, TAG, sizeof TAG - 1) == 0)
		from_server(s + sizeof TAG - 1);
	else if (*s)
		say(cur, s, 0);
}

static void
irc_gone(int reaped)
{
	int st, i;

	if (in_id) {
		XtRemoveInput(in_id);
		in_id = 0;
	}
	if (from_irc >= 0)
		close(from_irc);
	if (to_irc >= 0)
		close(to_irc);
	from_irc = to_irc = -1;
	if (child > 0 && !reaped)
		waitpid(child, &st, 0);
	child = -1;
	me[0] = '\0';
	for (i = 1; i < nbuf; i++)
		if (bufs[i]->type == B_CHANNEL) {
			bufs[i]->joined = 0;
			bufs[i]->nnick = 0;
		}
	shownicks();
	say(0, "*** Disconnected. Server, Connect... to connect again.", 0);
	if (cur != 0)
		say(cur, "*** Disconnected.", 0);
	XtVaSetValues(top, XmNtitle, "xirc (not connected)", NULL);
}

static void
readable(XtPointer cd, int *fd, XtInputId *id)
{
	int n = read(from_irc, inbuf + inlen, sizeof inbuf - inlen - 1);
	char *s, *nl;

	if (n <= 0) {
		if (n < 0 && errno == EINTR)
			return;
		if (inlen > 0) {
			inbuf[inlen] = '\0';
			from_irc_line(inbuf);
			inlen = 0;
		}
		irc_gone(0);
		return;
	}
	inlen += n;
	inbuf[inlen] = '\0';
	s = inbuf;
	while ((nl = strchr(s, '\n')) != NULL) {
		*nl = '\0';
		if (nl > s && nl[-1] == '\r')
			nl[-1] = '\0';
		from_irc_line(s);
		s = nl + 1;
	}
	inlen -= s - inbuf;
	memmove(inbuf, s, inlen);
	if (inlen == sizeof inbuf - 1) {	/* a line too long: show it cut */
		inbuf[inlen] = '\0';
		from_irc_line(inbuf);
		inlen = 0;
	}
}

static int
write_script(void)
{
	FILE *f;

	sprintf(script_path, "/var/tmp/xirc%ld.irc", (long)getpid());
	f = fopen(script_path, "w");
	if (f == NULL)
		return -1;
	fputs(script_text, f);
	fclose(f);
	return 0;
}

static int
seeded(void)
{
	char p[300];
	const char *h = getenv("MANX_HOME");
	struct stat st;

	if (h && *h)
		sprintf(p, "%.280s/seed", h);
	else {
		h = getenv("HOME");
		sprintf(p, "%.280s/.manx/seed", h && strcmp(h, "/") ? h : "");
	}
	return stat(p, &st) == 0;
}

static void
connect_irc(void)
{
	int up[2], down[2];
	char server[200], line[300];
	char *argv[16];
	int ac = 0;
	static char namevar[200];

	if (child > 0)
		disconnect_irc();
	if (!cf_nick[0]) {
		say(0, "*** No nickname: Server, Connect...", 0);
		return;
	}
	if (cf_tls && !seeded()) {
		say(0, "*** TLS needs a random seed, made once: in a terminal, run", 0);
		say(0, "***     manxtrust seed", 0);
		say(0, "*** and type random keys until the bar is full; then connect again.", 0);
		say(0, "*** (Or connect without TLS, to a server's plain port.)", 0);
		show(0);
		return;
	}
	if (script_path[0] == '\0' && write_script() < 0) {
		say(0, "*** Could not write the script for irc in /var/tmp.", 0);
		return;
	}
	if (pipe(up) < 0 || pipe(down) < 0) {
		say(0, "*** No pipes.", 0);
		return;
	}
	sprintf(server, "%.150s:%d", cf_server, cf_port);
	argv[ac++] = ircprog;
	argv[ac++] = "-d";
	argv[ac++] = "-b";
	argv[ac++] = "-l";
	argv[ac++] = script_path;
	if (!cf_tls) {
		argv[ac++] = "-e";
		argv[ac++] = "irc";
		argv[ac++] = "off";
	}
	argv[ac++] = cf_nick;
	argv[ac++] = server;
	argv[ac] = NULL;
	if (cf_name[0]) {
		sprintf(namevar, "IRCNAME=%.180s", cf_name);
		putenv(namevar);
	}
	child = fork();
	if (child < 0) {
		say(0, "*** Could not start irc.", 0);
		close(up[0]); close(up[1]); close(down[0]); close(down[1]);
		return;
	}
	if (child == 0) {
		dup2(down[0], 0);
		dup2(up[1], 1);
		dup2(up[1], 2);
		close(up[0]); close(up[1]); close(down[0]); close(down[1]);
		putenv("TERM=dumb");
		execvp(argv[0], argv);
		printf("*** Could not run %s: is ircII installed?\n", argv[0]);
		_exit(127);
	}
	close(up[1]);
	close(down[0]);
	from_irc = up[0];
	to_irc = down[1];
	fcntl(to_irc, F_SETFD, 1);
	fcntl(from_irc, F_SETFD, 1);
	inlen = 0;
	in_id = XtAppAddInput(app, from_irc, (XtPointer)XtInputReadMask, readable, NULL);
	sprintf(line, "*** Connecting to %.150s as %s%s...", server, cf_nick,
	    cf_tls ? " with TLS (the handshake takes a while on a 68030)" : "");
	say(0, line, 0);
	XtVaSetValues(top, XmNtitle, "xirc (connecting)", NULL);
}

/* /quit to ircII, a few seconds for it to go, then SIGTERM */
static void
disconnect_irc(void)
{
	int st, i, gone = 0;

	if (child <= 0)
		return;
	send_irc("/quit");
	if (to_irc >= 0) {
		close(to_irc);
		to_irc = -1;
	}
	for (i = 0; i < 4 && !gone; i++) {
		if (waitpid(child, &st, WNOHANG) == child)
			gone = 1;
		else
			sleep(1);
	}
	if (!gone) {
		kill(child, SIGTERM);
		waitpid(child, &st, 0);
	}
	irc_gone(1);
}

/* --- what is typed ----------------------------------------------------- */

static void
remember(const char *s)
{
	if (nhist == HIST) {
		free(hist[0]);
		memmove(hist, hist + 1, (HIST - 1) * sizeof *hist);
		nhist--;
	}
	hist[nhist++] = copystr(s);
	hpos = nhist;
}

static const char *
chan_or_say(void)
{
	Buf *b = bufs[cur];

	if (b->type != B_CHANNEL) {
		say(cur, "*** That needs a channel: pick one on the left.", 0);
		return NULL;
	}
	return b->name;
}

static void
typed(char *s)
{
	char line[700], word[40], *rest;
	Buf *b = bufs[cur];
	const char *c;
	int i;

	if (*s == '\0')
		return;
	remember(s);
	if (s[0] != '/' || s[1] == '/') {	/* text ("//x" sends "/x") */
		if (s[0] == '/')
			s++;
		if (b->type == B_STATUS) {
			say(0, "*** This is the status window: /join #channel, or pick a channel on the left.", 0);
			return;
		}
		if (to_irc < 0) {
			say(cur, "*** Not connected.", 0);
			return;
		}
		privmsg(b->name, s, 0);
		sprintf(line, "<%s> %.600s", me, s);
		addline(cur, line);
		return;
	}
	/* a command: the first word, lower case */
	for (i = 0, rest = s + 1; *rest && *rest != ' ' && i < (int)sizeof word - 1; rest++)
		word[i++] = tolower((unsigned char)*rest);
	word[i] = '\0';
	while (*rest == ' ')
		rest++;

	if (strcmp(word, "me") == 0) {
		if (b->type == B_STATUS)
			return;
		privmsg(b->name, rest, 1);
		sprintf(line, "* %s %.600s", me, rest);
		addline(cur, line);
	} else if (strcmp(word, "msg") == 0 || strcmp(word, "query") == 0) {
		char to[64];

		for (i = 0; *rest && *rest != ' ' && i < 63; rest++)
			to[i++] = *rest;
		to[i] = '\0';
		while (*rest == ' ')
			rest++;
		if (!to[0])
			return;
		i = newbuf(ischan(to) ? B_CHANNEL : B_CHAT, to);
		if (word[0] == 'q' || !*rest)
			show(i);
		if (*rest) {
			privmsg(to, rest, 0);
			sprintf(line, "<%s> %.600s", me, rest);
			addline(i, line);
		}
	} else if (strcmp(word, "part") == 0 || strcmp(word, "leave") == 0) {
		if (ischan(rest)) {
			char ch[64];

			for (i = 0; *rest && *rest != ' ' && i < 63; rest++)
				ch[i++] = *rest;
			ch[i] = '\0';
			while (*rest == ' ')
				rest++;
			sprintf(line, "/quote PART %s :%.300s", ch, rest);
		} else {
			if ((c = chan_or_say()) == NULL)
				return;
			sprintf(line, "/quote PART %s :%.300s", c, rest);
		}
		send_irc(line);
	} else if (strcmp(word, "close") == 0) {
		if (cur == 0)
			return;
		if (b->type == B_CHANNEL && b->joined) {
			sprintf(line, "/quote PART %s :", b->name);
			send_irc(line);
		}
		i = cur;
		XmListDeletePos(buflist, i + 1);
		freebuf(i);
		cur = -1;
		show(i - 1);
	} else if (strcmp(word, "topic") == 0) {
		if ((c = chan_or_say()) == NULL)
			return;
		if (*rest)
			sprintf(line, "/quote TOPIC %s :%.500s", c, rest);
		else
			sprintf(line, "/quote TOPIC %s", c);
		send_irc(line);
	} else if (strcmp(word, "kick") == 0) {
		char who[64];

		if ((c = chan_or_say()) == NULL)
			return;
		for (i = 0; *rest && *rest != ' ' && i < 63; rest++)
			who[i++] = *rest;
		who[i] = '\0';
		while (*rest == ' ')
			rest++;
		sprintf(line, "/quote KICK %s %s :%.300s", c, who, *rest ? rest : who);
		send_irc(line);
	} else if (strcmp(word, "op") == 0 || strcmp(word, "deop") == 0 ||
	    strcmp(word, "voice") == 0 || strcmp(word, "devoice") == 0) {
		if ((c = chan_or_say()) == NULL || !*rest)
			return;
		sprintf(line, "/quote MODE %s %c%c %.200s", c, word[0] == 'd' ? '-' : '+',
		    strstr(word, "op") ? 'o' : 'v', rest);
		send_irc(line);
	} else if (strcmp(word, "names") == 0 && !*rest) {
		if ((c = chan_or_say()) == NULL)
			return;
		sprintf(line, "/quote NAMES %s", c);
		send_irc(line);
	} else if (strcmp(word, "clear") == 0) {
		b->len = 0;
		b->text[0] = '\0';
		XmTextSetString(textw, "");
	} else if (strcmp(word, "quit") == 0 || strcmp(word, "exit") == 0) {
		if (child > 0) {
			send_irc(s);
			if (to_irc >= 0) {
				close(to_irc);
				to_irc = -1;
			}
		}
	} else
		send_irc(s);		/* /join, /whois, /nick, /away, /list ... */
}

static void
input_activate(Widget w, XtPointer cd, XtPointer d)
{
	char *s = XmTextFieldGetString(inputw);

	XmTextFieldSetString(inputw, "");
	typed(s);
	XtFree(s);
}

/* Up and Down: the lines typed before */
static void
hist_action(Widget w, XEvent *e, String *p, Cardinal *n)
{
	if (*n < 1 || nhist == 0)
		return;
	if (p[0][0] == 'p' && hpos > 0)
		hpos--;
	else if (p[0][0] == 'n' && hpos < nhist)
		hpos++;
	XmTextFieldSetString(inputw, hpos < nhist ? hist[hpos] : "");
	XmTextFieldSetInsertionPosition(inputw, XmTextFieldGetLastPosition(inputw));
}

/* Tab: the nick being typed, from the channel's */
static void
complete_action(Widget w, XEvent *e, String *p, Cardinal *n)
{
	char *s = XmTextFieldGetString(inputw);
	XmTextPosition pos = XmTextFieldGetInsertionPosition(inputw);
	Buf *b = bufs[cur];
	int start = pos, i, len, hit = -1;
	char out[NICKLEN + 4];

	while (start > 0 && s[start - 1] != ' ')
		start--;
	len = pos - start;
	if (len > 0 && b->type == B_CHANNEL)
		for (i = 0; i < b->nnick; i++)
			if (ncase(b->nicks[i].nick, s + start, len)) {
				hit = i;
				break;
			}
	if (hit >= 0) {
		sprintf(out, "%s%s", b->nicks[hit].nick, start == 0 ? ": " : " ");
		XmTextFieldReplace(inputw, start, pos, out);
		XmTextFieldSetInsertionPosition(inputw, start + strlen(out));
	}
	XtFree(s);
}

/* --- the window -------------------------------------------------------- */

static void
show(int b)
{
	Buf *bb;
	char t[100];

	if (b < 0 || b >= nbuf)
		b = 0;
	bb = bufs[b];
	cur = b;
	XmTextSetString(textw, bb->text);
	XmTextShowPosition(textw, XmTextGetLastPosition(textw));
	XmTextFieldSetString(topicw, bb->topic);
	if (bb->unread || bb->mention) {
		bb->unread = bb->mention = 0;
	}
	relabel(b);
	XmListSelectPos(buflist, b + 1, False);
	shownicks();
	sprintf(t, " %.60s ", bb->type == B_STATUS ? "(status)" : bb->name);
	{
		XmString x = XmStringCreateSimple(t);

		XtVaSetValues(targetw, XmNlabelString, x, NULL);
		XmStringFree(x);
	}
	XmProcessTraversal(inputw, XmTRAVERSE_CURRENT);
}

static void
buflist_pick(Widget w, XtPointer cd, XtPointer d)
{
	XmListCallbackStruct *l = (XmListCallbackStruct *)d;

	show(l->item_position - 1);
}

static void
nick_pick(Widget w, XtPointer cd, XtPointer d)
{
	XmListCallbackStruct *l = (XmListCallbackStruct *)d;
	char *s;

	if (!XmStringGetLtoR(l->item, XmSTRING_DEFAULT_CHARSET, &s))
		return;
	show(newbuf(B_CHAT, s + 1));		/* (after the @ / + column) */
	XtFree(s);
}

/* --- settings: ~/.xircrc ----------------------------------------------- */

static void
rcpath(char *p)
{
	const char *h = getenv("HOME");

	sprintf(p, "%.200s/.xircrc", h && strcmp(h, "/") ? h : "");
}

static void
load_rc(void)
{
	char p[256], l[300], *v;
	FILE *f;

	rcpath(p);
	if ((f = fopen(p, "r")) == NULL)
		return;
	while (fgets(l, sizeof l, f)) {
		if ((v = strchr(l, '\n')) != NULL)
			*v = '\0';
		if ((v = strchr(l, '=')) == NULL)
			continue;
		*v++ = '\0';
		if (strcmp(l, "nick") == 0) put(cf_nick, v, sizeof cf_nick);
		else if (strcmp(l, "server") == 0) put(cf_server, v, sizeof cf_server);
		else if (strcmp(l, "port") == 0) cf_port = atoi(v);
		else if (strcmp(l, "tls") == 0) cf_tls = atoi(v);
		else if (strcmp(l, "name") == 0) put(cf_name, v, sizeof cf_name);
		else if (strcmp(l, "channels") == 0) put(cf_chans, v, sizeof cf_chans);
	}
	fclose(f);
}

static void
save_rc(void)
{
	char p[256];
	FILE *f;

	rcpath(p);
	if ((f = fopen(p, "w")) == NULL)
		return;
	fprintf(f, "nick=%s\nserver=%s\nport=%d\ntls=%d\nname=%s\nchannels=%s\n",
	    cf_nick, cf_server, cf_port, cf_tls, cf_name, cf_chans);
	fclose(f);
}

/* --- dialogs and menus ------------------------------------------------- */

static void
dlg_ok(Widget w, XtPointer cd, XtPointer d)
{
	char *s;

	s = XmTextFieldGetString(dlg_nick); put(cf_nick, s, sizeof cf_nick); XtFree(s);
	s = XmTextFieldGetString(dlg_server); put(cf_server, s, sizeof cf_server); XtFree(s);
	s = XmTextFieldGetString(dlg_port); cf_port = atoi(s); XtFree(s);
	s = XmTextFieldGetString(dlg_name); put(cf_name, s, sizeof cf_name); XtFree(s);
	s = XmTextFieldGetString(dlg_chans); put(cf_chans, s, sizeof cf_chans); XtFree(s);
	cf_tls = XmToggleButtonGetState(dlg_tls);
	if (cf_port <= 0)
		cf_port = cf_tls ? 6697 : 6667;
	XtUnmanageChild(connect_dlg);
	save_rc();
	connect_irc();
}

static void
dlg_cancel(Widget w, XtPointer cd, XtPointer d)
{
	XtUnmanageChild(connect_dlg);
}

static void
tls_toggled(Widget w, XtPointer cd, XtPointer d)
{
	char *s = XmTextFieldGetString(dlg_port);
	int on = XmToggleButtonGetState(dlg_tls);

	/* the usual ports follow the switch */
	if (strcmp(s, "6697") == 0 && !on)
		XmTextFieldSetString(dlg_port, "6667");
	else if (strcmp(s, "6667") == 0 && on)
		XmTextFieldSetString(dlg_port, "6697");
	XtFree(s);
}

/* a label and a field, one row of the connect dialog under `above' */
static Widget
row(Widget form, Widget above, const char *label, const char *name, int cols)
{
	Widget l, f;
	Arg a[NARG];
	int n;

	n = 0;
	XtSetArg(a[n], XmNtopAttachment, above ? XmATTACH_WIDGET : XmATTACH_FORM); n++;
	if (above) { XtSetArg(a[n], XmNtopWidget, above); n++; }
	XtSetArg(a[n], XmNtopOffset, 6); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 35); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightOffset, 8); n++;
	XtSetArg(a[n], XmNcolumns, cols); n++;
	f = XmCreateTextField(form, (char *)name, a, n);
	XtManageChild(f);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_OPPOSITE_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, f); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_OPPOSITE_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, f); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNleftOffset, 8); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, f); n++;
	XtSetArg(a[n], XmNalignment, XmALIGNMENT_END); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple((char *)label)); n++;
	l = XmCreateLabel(form, "label", a, n);
	XtManageChild(l);
	return f;
}

static void
make_connect_dialog(void)
{
	Widget form, ok, cancel, sep;
	Arg a[NARG];
	int n;

	n = 0;
	XtSetArg(a[n], XmNdialogTitle, XmStringCreateSimple("Connect")); n++;
	XtSetArg(a[n], XmNautoUnmanage, False); n++;
	XtSetArg(a[n], XmNfractionBase, 100); n++;
	connect_dlg = form = XmCreateFormDialog(top, "connect", a, n);
	dlg_nick = row(form, NULL, "Nickname:", "nick", 16);
	dlg_server = row(form, dlg_nick, "Server:", "server", 26);
	dlg_port = row(form, dlg_server, "Port:", "port", 6);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, dlg_port); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 35); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple("TLS (encrypted)")); n++;
	dlg_tls = XmCreateToggleButton(form, "tls", a, n);
	XtAddCallback(dlg_tls, XmNvalueChangedCallback, tls_toggled, NULL);
	XtManageChild(dlg_tls);
	dlg_name = row(form, dlg_tls, "Real name:", "name", 26);
	dlg_chans = row(form, dlg_name, "Join channels:", "channels", 26);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, dlg_chans); n++;
	XtSetArg(a[n], XmNtopOffset, 10); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	sep = XmCreateSeparator(form, "sep", a, n);
	XtManageChild(sep);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, sep); n++;
	XtSetArg(a[n], XmNtopOffset, 8); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 8); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 15); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNrightPosition, 45); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple("Connect")); n++;
	ok = XmCreatePushButton(form, "ok", a, n);
	XtAddCallback(ok, XmNactivateCallback, dlg_ok, NULL);
	XtManageChild(ok);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, sep); n++;
	XtSetArg(a[n], XmNtopOffset, 8); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 8); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 55); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNrightPosition, 85); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple("Cancel")); n++;
	cancel = XmCreatePushButton(form, "cancel", a, n);
	XtAddCallback(cancel, XmNactivateCallback, dlg_cancel, NULL);
	XtManageChild(cancel);
	XtVaSetValues(form, XmNdefaultButton, ok, XmNcancelButton, cancel, NULL);
	XtAddCallback(dlg_nick, XmNactivateCallback, dlg_ok, NULL);
}

static void
open_connect(void)
{
	char port[12];

	XmTextFieldSetString(dlg_nick, cf_nick);
	XmTextFieldSetString(dlg_server, cf_server);
	sprintf(port, "%d", cf_port);
	XmTextFieldSetString(dlg_port, port);
	XmTextFieldSetString(dlg_name, cf_name);
	XmTextFieldSetString(dlg_chans, cf_chans);
	XmToggleButtonSetState(dlg_tls, cf_tls, False);
	XtManageChild(connect_dlg);
	XmProcessTraversal(dlg_nick, XmTRAVERSE_CURRENT);
}

static void
join_ok(Widget w, XtPointer cd, XtPointer d)
{
	XmSelectionBoxCallbackStruct *s = (XmSelectionBoxCallbackStruct *)d;
	char *ch, line[200];

	if (!XmStringGetLtoR(s->value, XmSTRING_DEFAULT_CHARSET, &ch))
		return;
	if (*ch) {
		sprintf(line, "/join %s%.150s", ischan(ch) ? "" : "#", ch);
		send_irc(line);
	}
	XtFree(ch);
}

static void
quit_now(void)
{
	disconnect_irc();
	if (script_path[0])
		unlink(script_path);
	exit(0);
}

static void
menu_cb(Widget w, XtPointer cd, XtPointer d)
{
	switch ((long)cd) {
	case 1: open_connect(); break;
	case 2: disconnect_irc(); break;
	case 3: quit_now(); break;
	case 4:
		if (!join_dlg) {
			Arg a[NARG];
			int n = 0;

			XtSetArg(a[n], XmNselectionLabelString, XmStringCreateSimple("Channel to join:")); n++;
			XtSetArg(a[n], XmNdialogTitle, XmStringCreateSimple("Join")); n++;
			join_dlg = XmCreatePromptDialog(top, "join", a, n);
			XtAddCallback(join_dlg, XmNokCallback, join_ok, NULL);
			XtUnmanageChild(XmSelectionBoxGetChild(join_dlg, XmDIALOG_HELP_BUTTON));
		}
		XtManageChild(join_dlg);
		break;
	case 5: typed("/part"); break;
	case 6: typed("/close"); break;
	case 7: {
		Widget m;
		Arg a[NARG];
		int n = 0;

		XtSetArg(a[n], XmNmessageString, XmStringCreateLtoR(
		    "xirc: a Motif window for ircII.\n\n"
		    "Type text to talk in the channel or chat on screen;\n"
		    "/join #channel, /msg nick text, /me does something,\n"
		    "/part, /close, /topic, /whois nick, /nick newnick,\n"
		    "/quit. Other commands go to ircII as typed (/help).\n"
		    "Tab finishes a nick; Up and Down bring back lines.\n"
		    "Double-click a nick for a private chat.",
		    XmSTRING_DEFAULT_CHARSET)); n++;
		XtSetArg(a[n], XmNdialogTitle, XmStringCreateSimple("About xirc")); n++;
		m = XmCreateMessageDialog(top, "about", a, n);
		XtUnmanageChild(XmMessageBoxGetChild(m, XmDIALOG_CANCEL_BUTTON));
		XtUnmanageChild(XmMessageBoxGetChild(m, XmDIALOG_HELP_BUTTON));
		XtManageChild(m);
		break;
	}
	}
}

static void
menu(Widget bar, const char *title, char mn, const char **items, int first)
{
	Widget pd, cb, b;
	Arg a[NARG];
	int n, i;

	pd = XmCreatePulldownMenu(bar, "pulldown", NULL, 0);
	n = 0;
	XtSetArg(a[n], XmNsubMenuId, pd); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple((char *)title)); n++;
	XtSetArg(a[n], XmNmnemonic, mn); n++;
	cb = XmCreateCascadeButton(bar, (char *)title, a, n);
	XtManageChild(cb);
	if (strcmp(title, "Help") == 0)
		XtVaSetValues(bar, XmNmenuHelpWidget, cb, NULL);
	for (i = 0; items[i]; i++) {
		n = 0;
		XtSetArg(a[n], XmNlabelString, XmStringCreateSimple((char *)items[i])); n++;
		b = XmCreatePushButton(pd, "item", a, n);
		XtAddCallback(b, XmNactivateCallback, menu_cb, (XtPointer)(long)(first + i));
		XtManageChild(b);
	}
}

static void
wm_close(Widget w, XtPointer cd, XtPointer d)
{
	quit_now();
}

static void
on_signal(int s)
{
	if (script_path[0])
		unlink(script_path);
	if (child > 0)
		kill(child, SIGTERM);
	_exit(1);
}

static String fallback[] = {
	/* the session's grey (as Mwm.colour), not Motif 1.1's own blue; 1.1
	 * does not work shadows out from the background, so they are given */
	"XIrc*background: #b4bccc",
	"XIrc*foreground: black",
	"XIrc*topShadowColor: #e4e8f0",
	"XIrc*bottomShadowColor: #646c80",
	"XIrc*armColor: #9aa2b4",
	"XIrc*selectColor: #4a6a94",
	"XIrc*troughColor: #9aa2b4",
	"XIrc*highlightColor: black",
	"XIrc*XmText.background: white",
	"XIrc*XmTextField.background: white",
	"XIrc*XmList.background: white",
	"XIrc*text.fontList: fixed",
	"XIrc*input.fontList: fixed",
	"XIrc*buffers.fontList: fixed",
	"XIrc*nicks.fontList: fixed",
	"XIrc*topic.fontList: fixed",
	"XIrc*text.rows: 24",
	"XIrc*text.columns: 72",
	"XIrc*buffers.visibleItemCount: 16",
	NULL
};

static XtActionsRec actions[] = {
	{ "xirc-history", hist_action },
	{ "xirc-complete", complete_action },
};

int
main(int argc, char **argv)
{
	Widget mainw, bar, form, label;
	Arg a[NARG];
	int n, i;
	Atom del;
	static const char *srv_items[] = { "Connect...", "Disconnect", "Quit", NULL };
	static const char *chan_items[] = { "Join...", "Leave", "Close", NULL };
	static const char *help_items[] = { "About xirc", NULL };

	top = XtAppInitialize(&app, "XIrc", NULL, 0, &argc, argv, fallback, NULL, 0);
	XtAppAddActions(app, actions, XtNumber(actions));

	signal(SIGPIPE, SIG_IGN);
	/* (not over nohup's or a background shell's "ignore") */
	if (signal(SIGINT, on_signal) == SIG_IGN)
		signal(SIGINT, SIG_IGN);
	signal(SIGTERM, on_signal);
	if (signal(SIGHUP, on_signal) == SIG_IGN)
		signal(SIGHUP, SIG_IGN);
	load_rc();
	if (getenv("XIRC_IRC"))
		put(ircprog, getenv("XIRC_IRC"), sizeof ircprog);
	else if (access("/opt/ircii/bin/irc", X_OK) == 0)	/* the patcher's */
		strcpy(ircprog, "/opt/ircii/bin/irc");
	/* xirc [nick [server[:port]]] [-notls] */
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-notls") == 0 || strcmp(argv[i], "-nossl") == 0) {
			cf_tls = 0;
			if (cf_port == 6697)
				cf_port = 6667;
		} else if (!cf_nick[0] || i == 1)
			put(cf_nick, argv[i], sizeof cf_nick);
		else {
			char *c = strchr(argv[i], ':');

			if (c) {
				*c++ = '\0';
				cf_port = atoi(c);
			}
			put(cf_server, argv[i], sizeof cf_server);
		}
	}

	mainw = XmCreateMainWindow(top, "main", NULL, 0);
	XtManageChild(mainw);
	bar = XmCreateMenuBar(mainw, "menubar", NULL, 0);
	menu(bar, "Server", 'S', srv_items, 1);
	menu(bar, "Channel", 'C', chan_items, 4);
	menu(bar, "Help", 'H', help_items, 7);
	XtManageChild(bar);

	form = XmCreateForm(mainw, "form", NULL, 0);

	/* the bottom row: where text goes, and the line typed */
	n = 0;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 10); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple(" (status) ")); n++;
	targetw = label = XmCreateLabel(form, "target", a, n);
	XtManageChild(label);
	n = 0;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, label); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	inputw = XmCreateTextField(form, "input", a, n);
	XtAddCallback(inputw, XmNactivateCallback, input_activate, NULL);
	XtOverrideTranslations(inputw, XtParseTranslationTable(
	    "<Key>Up: xirc-history(prev)\n"
	    "<Key>Down: xirc-history(next)\n"
	    "<Key>Tab: xirc-complete()"));
	XtManageChild(inputw);
	/* (the label is not tied to the field's top as well: Motif 1.1's Form
	 * calls a pair that refer to each other circular, and loops) */

	/* the channels and chats, on the left */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, inputw); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNselectionPolicy, XmBROWSE_SELECT); n++;
	XtSetArg(a[n], XmNscrollBarDisplayPolicy, XmAS_NEEDED); n++;
	XtSetArg(a[n], XmNlistSizePolicy, XmCONSTANT); n++;
	XtSetArg(a[n], XmNwidth, 130); n++;
	buflist = XmCreateScrolledList(form, "buffers", a, n);
	XtAddCallback(buflist, XmNbrowseSelectionCallback, buflist_pick, NULL);
	XtManageChild(buflist);

	/* the nicks of the channel on screen, on the right */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, inputw); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNselectionPolicy, XmBROWSE_SELECT); n++;
	XtSetArg(a[n], XmNscrollBarDisplayPolicy, XmAS_NEEDED); n++;
	XtSetArg(a[n], XmNlistSizePolicy, XmCONSTANT); n++;
	XtSetArg(a[n], XmNwidth, 120); n++;
	nicklist = XmCreateScrolledList(form, "nicks", a, n);
	XtAddCallback(nicklist, XmNdefaultActionCallback, nick_pick, NULL);
	XtManageChild(nicklist);

	/* the topic, then the text, between them */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, XtParent(buflist)); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, XtParent(nicklist)); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNeditable, False); n++;
	XtSetArg(a[n], XmNcursorPositionVisible, False); n++;
	XtSetArg(a[n], XmNtraversalOn, False); n++;
	topicw = XmCreateTextField(form, "topic", a, n);
	XtManageChild(topicw);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, topicw); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, XtParent(buflist)); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, XtParent(nicklist)); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, inputw); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNeditMode, XmMULTI_LINE_EDIT); n++;
	XtSetArg(a[n], XmNeditable, False); n++;
	XtSetArg(a[n], XmNcursorPositionVisible, False); n++;
	XtSetArg(a[n], XmNwordWrap, True); n++;
	XtSetArg(a[n], XmNscrollHorizontal, False); n++;
	XtSetArg(a[n], XmNtraversalOn, False); n++;
	textw = XmCreateScrolledText(form, "text", a, n);
	XtManageChild(textw);
	XtManageChild(form);
	XmMainWindowSetAreas(mainw, bar, NULL, NULL, NULL, form);

	make_connect_dialog();
	newbuf(B_STATUS, "Status");
	cur = 0;
	say(0, "*** xirc: a Motif window for ircII. Server, Connect... to start.", 0);

	XtVaSetValues(top, XmNtitle, "xirc (not connected)", XmNiconName, "xirc",
	    XmNdeleteResponse, XmDO_NOTHING, NULL);
	del = XmInternAtom(XtDisplay(top), "WM_DELETE_WINDOW", False);
	XmAddWMProtocolCallback(top, del, wm_close, NULL);
	XtRealizeWidget(top);
	fcntl(ConnectionNumber(XtDisplay(top)), F_SETFD, 1);	/* not for irc */
	show(0);
	if (cf_nick[0] && argc > 1)
		connect_irc();
	else
		open_connect();
	XtAppMainLoop(app);
	return 0;
}
