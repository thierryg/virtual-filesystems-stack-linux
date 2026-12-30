// SPDX-License-Identifier: GPL-2.0-only
/*
 * mntparse - parse /proc/self/mountinfo and print the same lines as "lsmnt -q".
 *
 * Output: ID PARENT MAJ:MIN TYPE "SOURCE" "ROOT" "MOUNT POINT"
 *
 * Complete unescape() and parse_line(). The output functions are ready.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct entry {
	char *id, *parent, *dev, *root, *target, *type, *source;
};

/* Replace \ooo by the character that it encodes, in place. */
static void unescape(char *s)
{
	(void)s;	/* TODO */
}

/* Split one line at single spaces. Return 0, or -1 when the line is malformed. */
static int parse_line(char *line, struct entry *e)
{
	/* TODO: fill every member of *e, then unescape root, target, type, and source. */
	(void)line;
	(void)e;
	(void)unescape;
	return -1;
}

/* Same quoting as lsmnt -q */
static void put_quoted(const char *s)
{
	putchar('"');
	for (; *s; s++) {
		if (strchr("\"\\\n\t", *s))
			printf("\\%03o", (unsigned char)*s);
		else
			putchar(*s);
	}
	putchar('"');
}

int main(void)
{
	FILE *f = fopen("/proc/self/mountinfo", "re");
	struct entry e;
	size_t size = 0;
	char *line = NULL;
	ssize_t n;

	if (!f) {
		perror("/proc/self/mountinfo");
		return 1;
	}
	while ((n = getline(&line, &size, f)) > 0) {
		line[n - 1] = '\0';
		if (parse_line(line, &e)) {
			fputs("mntparse: malformed line\n", stderr);
			return 1;
		}
		printf("%s %s %s %s ", e.id, e.parent, e.dev, e.type);
		put_quoted(e.source);
		putchar(' ');
		put_quoted(e.root);
		putchar(' ');
		put_quoted(e.target);
		putchar('\n');
	}
	free(line);
	fclose(f);
	return 0;
}
