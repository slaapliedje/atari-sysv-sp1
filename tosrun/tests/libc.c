#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>

int main(int argc, char **argv)
{
	FILE *f;
	char line[128];
	int i;
	DIR *d;
	struct dirent *e;
	time_t t = time(0);

	printf("mintlib hello: %d arguments\n", argc);
	for (i = 0; i < argc; i++)
		printf("  argv[%d] = %s\n", i, argv[i]);
	printf("getenv(\"TERM\") = %s\n", getenv("TERM") ? getenv("TERM") : "(none)");
	printf("time: %s", ctime(&t));
	f = fopen("libc.txt", "w");
	if (!f) { perror("fopen"); return 1; }
	for (i = 0; i < 3; i++)
		fprintf(f, "line %d, %f\n", i, i * 1.5);
	fclose(f);
	f = fopen("libc.txt", "r");
	while (fgets(line, sizeof line, f))
		printf("read: %s", line);
	fclose(f);
	d = opendir(".");
	if (d) {
		printf("directory:");
		while ((e = readdir(d)) != 0)
			printf(" %s", e->d_name);
		printf("\n");
		closedir(d);
	}
	char *p = malloc(100000);
	printf("malloc(100000) %s\n", p ? "ok" : "failed");
	return 7;
}
