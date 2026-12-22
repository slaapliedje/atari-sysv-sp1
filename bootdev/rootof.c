/*
 * rootof - the major and minor numbers of the root file system's device:
 * "49 0" for acsi0s0. For rootdisk (sp1 bootdev/), at boot.
 * Copyright 2026 Slaapliedje. GNU General Public License version 2.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <stdio.h>

int
main()
{
	struct stat st;

	if (stat("/", &st) < 0) {
		perror("rootof: /");
		return 1;
	}
	/* SVR4's dev_t: major above an 18-bit minor (sysmacros.h's user
	 * major() and minor() read the old 16-bit kind) */
	printf("%d %d\n", (int)((unsigned long)st.st_dev >> L_BITSMINOR & L_MAXMAJ),
	    (int)(st.st_dev & L_MAXMIN));
	return 0;
}
