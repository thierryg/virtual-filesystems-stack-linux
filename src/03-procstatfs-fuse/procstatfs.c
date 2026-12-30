// SPDX-License-Identifier: BSD-3-Clause
/*
 * procstatfs - files whose content is generated on demand.
 *
 * It teaches what /proc-like files need: a snapshot taken at open(), a size that is not
 * known in advance, direct_io, a read() that blocks, and poll() with notifications.
 *
 *	/memory		memory summary, generated at each open()
 *	/cpu		time of each CPU by state, in seconds
 *	/self		requests served by this server
 *	/ticks		a stream: one line per period; blocks, and supports poll()
 *
 *	./procstatfs [-o interval=MS] [-o cached] /mnt
 *
 * -o cached leaves out direct_io, to show the empty files that result.
 */
#define FUSE_USE_VERSION 317
#define _GNU_SOURCE

#include <errno.h>
#include <fuse.h>
#include <fuse_lowlevel.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static struct ps_options {
	unsigned int interval;		/* period of /ticks, in milliseconds */
	int cached, help;
} opt = { .interval = 1000 };

static atomic_ulong nr_opens, nr_reads, nr_polls;

/* ---- generators: each writes one complete file to a stream -------------------- */

static int gen_memory(FILE *out)
{
	FILE *in = fopen("/proc/meminfo", "re");
	unsigned long total = 0, avail = 0, dirty = 0, val;
	char line[128];

	if (!in)
		return -errno;
	while (fgets(line, sizeof(line), in)) {
		if (sscanf(line, "MemTotal: %lu", &val) == 1)
			total = val;
		else if (sscanf(line, "MemAvailable: %lu", &val) == 1)
			avail = val;
		else if (sscanf(line, "Dirty: %lu", &val) == 1)
			dirty = val;
	}
	fclose(in);
	fprintf(out, "total_kib %lu\navailable_kib %lu\ndirty_kib %lu\nused_percent %.1f\n",
		total, avail, dirty, total ? 100.0 * (total - avail) / total : 0.0);
	return 0;
}

static int gen_cpu(FILE *out)
{
	FILE *in = fopen("/proc/stat", "re");
	double hz = sysconf(_SC_CLK_TCK);
	unsigned long user, nice, sys, idle, iowait;
	char line[256], name[16];

	if (!in)
		return -errno;
	fprintf(out, "%-6s %10s %10s %10s %10s\n", "cpu", "user", "system", "idle", "iowait");
	while (fgets(line, sizeof(line), in))
		if (sscanf(line, "%15s %lu %lu %lu %lu %lu", name, &user, &nice, &sys, &idle,
			   &iowait) == 6 && !strncmp(name, "cpu", 3))
			fprintf(out, "%-6s %10.2f %10.2f %10.2f %10.2f\n", name,
				(user + nice) / hz, sys / hz, idle / hz, iowait / hz);
	fclose(in);
	return 0;
}

static int gen_self(FILE *out)
{
	fprintf(out, "pid %d\nopens %lu\nreads %lu\npolls %lu\n", getpid(),
		atomic_load(&nr_opens), atomic_load(&nr_reads), atomic_load(&nr_polls));
	return 0;
}

static const struct node {
	const char *path;
	int (*generate)(FILE *out);	/* NULL: the /ticks stream */
} nodes[] = {
	{ "/memory", gen_memory },
	{ "/cpu", gen_cpu },
	{ "/self", gen_self },
	{ "/ticks", NULL },
};
#define NR_NODES (sizeof(nodes) / sizeof(nodes[0]))

static const struct node *find_node(const char *path)
{
	for (size_t i = 0; i < NR_NODES; i++)
		if (!strcmp(path, nodes[i].path))
			return &nodes[i];
	return NULL;
}

/* ---- one open file ---------------------------------------------------------------- */

struct handle {
	const struct node *node;
	char *data;			/* snapshot taken at open() */
	size_t len;
	unsigned long seen;		/* /ticks: last tick delivered to this reader */
	struct fuse_pollhandle *ph;	/* /ticks: poll() waiting for a notification */
	struct handle *next;		/* /ticks: list of open streams */
};

static pthread_mutex_t tick_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tick_cond;	/* CLOCK_MONOTONIC, see main() */
static struct handle *streams;
static unsigned long tick;
static bool stopping;
static pthread_t ticker;

static struct handle *handle_of(struct fuse_file_info *fi)
{
	return (struct handle *)(uintptr_t)fi->fh;
}

static struct timespec after_ms(unsigned int ms)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	ts.tv_sec += ms / 1000;
	ts.tv_nsec += ms % 1000 * 1000000L;
	if (ts.tv_nsec >= 1000000000L) {
		ts.tv_sec++;
		ts.tv_nsec -= 1000000000L;
	}
	return ts;
}

/* The event source: advance the counter, wake blocked readers, notify pollers. */
static void *ticker_main(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&tick_lock);
	while (!stopping) {
		struct timespec next = after_ms(opt.interval);

		while (!stopping && pthread_cond_timedwait(&tick_cond, &tick_lock, &next) == 0)
			;	/* woken by our own broadcast or by the shutdown */
		if (stopping)
			break;
		tick++;
		pthread_cond_broadcast(&tick_cond);
		for (struct handle *h = streams; h; h = h->next) {
			if (!h->ph)
				continue;
			fuse_notify_poll(h->ph);	/* the kernel wakes poll(), which asks again */
			fuse_pollhandle_destroy(h->ph);
			h->ph = NULL;
		}
	}
	pthread_mutex_unlock(&tick_lock);
	return NULL;
}

/* ---- FUSE operations ----------------------------------------------------------------- */

static int ps_getattr(const char *path, struct stat *st, struct fuse_file_info *fi)
{
	(void)fi;
	clock_gettime(CLOCK_REALTIME, &st->st_mtim);
	if (!strcmp(path, "/")) {
		st->st_mode = S_IFDIR | 0555;
		st->st_nlink = 2;
		return 0;
	}
	if (!find_node(path))
		return -ENOENT;
	st->st_mode = S_IFREG | 0444;
	st->st_nlink = 1;
	st->st_size = 0;	/* unknown until the content exists; /proc does the same */
	return 0;
}

static int ps_readdir(const char *path, void *buf, fuse_fill_dir_t fill, off_t off,
		      struct fuse_file_info *fi, enum fuse_readdir_flags flags)
{
	(void)off;
	(void)fi;
	(void)flags;
	if (strcmp(path, "/"))
		return -ENOENT;
	fill(buf, ".", NULL, 0, FUSE_FILL_DIR_DEFAULTS);
	fill(buf, "..", NULL, 0, FUSE_FILL_DIR_DEFAULTS);
	for (size_t i = 0; i < NR_NODES; i++)
		fill(buf, nodes[i].path + 1, NULL, 0, FUSE_FILL_DIR_DEFAULTS);
	return 0;
}

static int take_snapshot(struct handle *h)
{
	FILE *out = open_memstream(&h->data, &h->len);
	int err;

	if (!out)
		return -errno;
	err = h->node->generate(out);
	if (fclose(out) && !err)
		err = -ENOMEM;
	return err;
}

static int ps_open(const char *path, struct fuse_file_info *fi)
{
	const struct node *node = find_node(path);
	struct handle *h;
	int err;

	if (!node)
		return -ENOENT;
	if ((fi->flags & O_ACCMODE) != O_RDONLY)
		return -EACCES;
	h = calloc(1, sizeof(*h));
	if (!h)
		return -ENOMEM;
	h->node = node;
	atomic_fetch_add(&nr_opens, 1);

	if (node->generate) {
		err = take_snapshot(h);
		if (err) {
			free(h->data);
			free(h);
			return err;
		}
	} else {
		pthread_mutex_lock(&tick_lock);
		h->seen = tick;
		h->next = streams;
		streams = h;
		pthread_mutex_unlock(&tick_lock);
		fi->nonseekable = 1;
	}
	fi->direct_io = !opt.cached || !node->generate;
	fi->fh = (uintptr_t)h;
	return 0;
}

/* Wait for a tick that this reader has not seen; called with tick_lock held. */
static int wait_for_tick(struct handle *h, bool nonblock)
{
	struct fuse_session *se = fuse_get_session(fuse_get_context()->fuse);

	while (h->seen == tick) {
		struct timespec slice = after_ms(100);

		if (fuse_session_exited(se))
			return -EIO;	/* SIGTERM: the loop waits for this handler */
		if (nonblock)
			return -EAGAIN;
		/* The signal of the caller arrives as FUSE_INTERRUPT, not as a signal here */
		if (fuse_interrupted())
			return -EINTR;
		pthread_cond_timedwait(&tick_cond, &tick_lock, &slice);
	}
	return 0;
}

static int read_ticks(struct handle *h, char *buf, size_t size, bool nonblock)
{
	char line[64];
	int len, err;

	pthread_mutex_lock(&tick_lock);
	err = wait_for_tick(h, nonblock);
	if (!err) {
		len = snprintf(line, sizeof(line), "tick %lu missed %lu\n", tick,
			       tick - h->seen - 1);
		h->seen = tick;
	}
	pthread_mutex_unlock(&tick_lock);
	if (err)
		return err;
	if ((size_t)len > size)
		len = size;
	memcpy(buf, line, len);
	return len;
}

static int ps_read(const char *path, char *buf, size_t size, off_t off,
		   struct fuse_file_info *fi)
{
	struct handle *h = handle_of(fi);

	(void)path;
	atomic_fetch_add(&nr_reads, 1);
	if (!h->node->generate)
		return read_ticks(h, buf, size, fi->flags & O_NONBLOCK);
	if ((size_t)off >= h->len)
		return 0;	/* with direct_io, this is what ends the file */
	if (size > h->len - off)
		size = h->len - off;
	memcpy(buf, h->data + off, size);
	return size;
}

/*
 * Report the state now, and keep the handle to report the next change. The server owns
 * ph: the previous one is replaced and must be destroyed.
 */
static int ps_poll(const char *path, struct fuse_file_info *fi, struct fuse_pollhandle *ph,
		   unsigned int *revents)
{
	struct handle *h = handle_of(fi);

	(void)path;
	atomic_fetch_add(&nr_polls, 1);
	if (h->node->generate) {
		*revents = POLLIN | POLLRDNORM;
		if (ph)
			fuse_pollhandle_destroy(ph);
		return 0;
	}
	pthread_mutex_lock(&tick_lock);
	if (ph) {
		if (h->ph)
			fuse_pollhandle_destroy(h->ph);
		h->ph = ph;
	}
	if (h->seen != tick)
		*revents = POLLIN | POLLRDNORM;
	pthread_mutex_unlock(&tick_lock);
	return 0;
}

static int ps_release(const char *path, struct fuse_file_info *fi)
{
	struct handle *h = handle_of(fi);

	(void)path;
	pthread_mutex_lock(&tick_lock);
	for (struct handle **p = &streams; *p; p = &(*p)->next) {
		if (*p == h) {
			*p = h->next;
			break;
		}
	}
	if (h->ph)
		fuse_pollhandle_destroy(h->ph);
	pthread_mutex_unlock(&tick_lock);
	free(h->data);
	free(h);
	return 0;
}

/* Threads start here: fuse_main() has already called fork() to become a daemon. */
static void *ps_init(struct fuse_conn_info *conn, struct fuse_config *cfg)
{
	(void)conn;
	cfg->intr = 1;			/* deliver FUSE_INTERRUPT, for fuse_interrupted() */
	cfg->nullpath_ok = 1;
	errno = pthread_create(&ticker, NULL, ticker_main, NULL);
	if (errno) {
		perror("procstatfs: ticker");
		exit(1);
	}
	return NULL;
}

static void ps_destroy(void *data)
{
	(void)data;
	pthread_mutex_lock(&tick_lock);
	stopping = true;
	pthread_cond_broadcast(&tick_cond);
	pthread_mutex_unlock(&tick_lock);
	pthread_join(ticker, NULL);
}

static const struct fuse_operations ps_ops = {
	.getattr = ps_getattr,
	.readdir = ps_readdir,
	.open = ps_open,
	.read = ps_read,
	.poll = ps_poll,
	.release = ps_release,
	.init = ps_init,
	.destroy = ps_destroy,
};

static const struct fuse_opt option_spec[] = {
	{ "interval=%u", offsetof(struct ps_options, interval), 1 },
	{ "cached", offsetof(struct ps_options, cached), 1 },
	{ "-h", offsetof(struct ps_options, help), 1 },
	{ "--help", offsetof(struct ps_options, help), 1 },
	FUSE_OPT_END
};

int main(int argc, char *argv[])
{
	struct fuse_args args = FUSE_ARGS_INIT(argc, argv);
	pthread_condattr_t attr;
	int ret;

	if (fuse_opt_parse(&args, &opt, option_spec, NULL) == -1)
		return 1;
	if (opt.help) {
		printf("usage: %s [options] <mountpoint>\n\n"
		       "    -o interval=MS         period of /ticks (1000)\n"
		       "    -o cached              no direct_io: shows the empty files\n\n", argv[0]);
		fuse_opt_add_arg(&args, "--help");
		args.argv[0][0] = '\0';
	}
	if (!opt.interval) {
		fprintf(stderr, "procstatfs: interval must not be 0\n");
		return 1;
	}
	pthread_condattr_init(&attr);
	pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	pthread_cond_init(&tick_cond, &attr);
	ret = fuse_main(args.argc, args.argv, &ps_ops, NULL);
	fuse_opt_free_args(&args);
	return ret;
}
