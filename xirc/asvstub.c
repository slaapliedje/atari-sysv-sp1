/* asvstub.c - regcmp and regex for ASV's libXm.so, which takes them from
 * libgen (only for the file selection box's filter, which xirc does not
 * use; libgen has no shared library and is not ours to copy in): a
 * pattern never compiles, so nothing matches. */
char *regcmp(const char *s, ...) { return (char *)0; }
char *regex(const char *re, const char *s, ...) { return (char *)0; }
