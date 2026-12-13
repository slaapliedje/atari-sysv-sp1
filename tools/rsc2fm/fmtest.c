/*
 * fmtest - load a FaceMaker file made by rsc2fm and pop up its dialogs,
 * printing what each one returns: the exit object's index, as form_do()
 * returned it on GEM.
 *	fmtest FILE.fm [SHELL ...]
 * Menu items print the widget they were called with.  Build on ASV:
 *	cc -o fmtest fmtest.c -lFm -lmalloc -lMrm -lXm -lXt -lX11 \
 *		-lsocket -lsockhost -lnsl -lgen
 */
#include <stdio.h>
#include <Fm.h>
#include <Xm/Xm.h>

static int exitobj = -1;

static void *
rscexit(w, obj)
Widget w;
int obj;
{
	exitobj = obj;
	return (void *)0;
}

static void *
menu(w)
Widget w;
{
	printf("menu: %s\n", XtName(w));
	fflush(stdout);
	return (void *)0;
}

main(argc, argv)
int argc;
char **argv;
{
	Widget top, w;
	char av[80];
	int i;

	top = FmInitialize("fmtest", "Fmtest", NULL, 0, &argc, argv);
	FmAttachFunction("RscMenu", menu, "None", 1, "Widget");
	FmAttachFunction("RscExit", rscexit, "None", 2, "Widget", "Int");
	if (argc < 2 || FmLoad(argv[1]) == NULL) {
		fprintf(stderr, "fmtest: cannot load %s\n", argc < 2 ? "(none)" : argv[1]);
		exit(1);
	}
	printf("loaded %s\n", argv[1]);
	fflush(stdout);
	for (i = 2; i < argc; i++) {
		w = NULL;
		sprintf(av, "%sAV", argv[i]);
		FmAttachAv(av, (caddr_t)&w);
		FmUpdateAv(av);
		if (w == NULL) {
			printf("%s: no such shell\n", argv[i]);
			continue;
		}
		exitobj = -1;
		(void)FmPopupAndWait(w);
		printf("%s returned %d\n", argv[i], exitobj);
		fflush(stdout);
	}
	FmLoop();
}
