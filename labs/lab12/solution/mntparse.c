// SPDX-License-Identifier: GPL-2.0-only
/*
 * mntparse - parse /proc/self/mountinfo and print the same lines as "lsmnt -q".
 *
 * Output: ID PARENT MAJ:MIN TYPE "SOURCE" "ROOT" "MOUNT POINT"
 *
 * What it teaches: split first, unescape second; find the separator field instead of
 * counting fields; accept an empty source.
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
	char *out = s;

	while (*s) {
		if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' &&
		    s[3] >= '0' && s[3] <= '7') {
			*out++ = (s[1] - '0') << 6 | (s[2] - '0') << 3 | (s[3] - '0');
			s += 4;
		} else {
			*out++ = *s++;
		}
	}
	*out = '\0';
}

/* Split one line at single spaces. Return 0, or -1 when the line is malformed. */
static int parse_line(char *line, struct entry *e)
{
	/*
	 * No field contains a space, so " - " can only be the separator: a space in a
	 * name appears as \040. strsep() keeps empty fields, strtok() would merge them.
	 */
	char *tail = strstr(line, " - ");

	if (!tail)
		return -1;
	*tail = '\0';
	tail += 3;
	e->id = strsep(&line, " ");
	e->parent = strsep(&line, " ");
	e->dev = strsep(&line, " ");
	e->root = strsep(&line, " ");
	e->target = strsep(&line, " ");
	/* The rest of the first half: mount options and 0 to 3 optional fields. */
	e->type = strsep(&tail, " ");
	e->source = strsep(&tail, " ");
	if (!e->target || !e->source)
		return -1;
	unescape(e->root);
	unescape(e->target);
	unescape(e->type);
	unescape(e->source);
	return 0;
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
