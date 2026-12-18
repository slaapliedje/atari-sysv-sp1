/*
 * joytest.c - ubjoy.c on the PC against a dump made by `ubuser -r`
 * (x56-hid.txt): cc -I. -o joytest joytest.c ubjoy.c; ./joytest FILE
 * For each interface: the layout the descriptor gives, and each report
 * decoded.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "ubjoy.h"

static char *uname[] = { "?", "X", "Y", "Z", "Rx", "Ry", "Rz", "Slider", "Dial", "Wheel",
	"Rudder", "Throttle", "Accel", "Brake", "Hat" };

static struct ubj_layout l;
static int have;

static void
layout(unsigned char *rd, int n)
{
	int i;

	have = ubj_parse(rd, n, &l) == 0;
	if (!have) {
		printf("  -> no joystick in these %d bytes\n", n);
		return;
	}
	printf("  -> report id %d, %d bytes: %d axes, %d hats, %d buttons\n", l.report_id, l.nbytes,
	    l.naxes, l.nhats, l.nbuttons);
	for (i = 0; i < l.naxes; i++)
		printf("     axis %d %-8s bit %3d size %2d range %ld..%ld\n", i, uname[l.axis[i].usage],
		    l.axis[i].bit, l.axis[i].size, l.axis[i].lmin, l.axis[i].lmax);
	for (i = 0; i < l.nhats; i++)
		printf("     hat %d bit %d size %d range %ld..%ld\n", i, l.hat[i].bit, l.hat[i].size,
		    l.hat[i].lmin, l.hat[i].lmax);
	if (l.nbuttons)
		printf("     buttons at bits %d..%d\n", l.button[0], l.button[l.nbuttons - 1]);
}

int
main(int argc, char **argv)
{
	static unsigned char rd[4096], rep[64];
	char line[512], *p;
	int n = 0, i;
	FILE *f = fopen(argc > 1 ? argv[1] : "x56-hid.txt", "r");

	if (!f) { perror("open"); return 1; }
	while (fgets(line, sizeof line, f)) {
		if (strncmp(line, "hid ", 4) == 0) {
			fputs(line, stdout);
			n = 0; have = 0;
		} else if ((p = strstr(line, "rd: ")) != NULL) {
			for (p += 4; *p && *p != '\n'; p += 3)
				rd[n++] = strtoul(p, NULL, 16);
		} else if (strstr(line, "endpoint ") && n) {
			layout(rd, n);
			n = 0;
		} else if ((p = strstr(line, "report (")) != NULL && have) {
			struct ub_joystate st;
			int m = 0;

			p = strchr(p, ':') + 1;
			while (*p == ' ') { rep[m++] = strtoul(p, &p, 16); }
			memset(&st, 0, sizeof st);
			if (ubj_decode(&l, rep, m, &st)) {
				printf("     axes");
				for (i = 0; i < st.naxes; i++) printf(" %6d", st.axis[i]);
				printf("  hat");
				for (i = 0; i < st.nhats; i++) printf(" %d", st.hat[i]);
				printf("  buttons %08lx %08lx\n", st.buttons[1], st.buttons[0]);
			}
		}
	}
	return 0;
}
