// SPDX-License-Identifier: BSD-3-Clause
/*
 * uring_zc BACKING MOUNTPOINT [copy] - a FUSE server without libfuse, on io_uring, with
 * a buffer pool and zero-copy reads. Linux 7.3 or later, root, fuse.enable_uring=1.
 *
 * It teaches the raw protocol: FUSE_INIT on /dev/fuse, then ADD_QUEUE, ADD_BUFPOOL,
 * REGISTER, and COMMIT_AND_FETCH. The tree is one read-only file, "data", that shows
 * BACKING. With "copy", the file does not ask for zero-copy: the pool carries the data.
 *
 * One ring and one thread serve the queues of all CPUs: right for a demonstration, wrong
 * for speed. The counters printed at the end tell which path the reads took.
 */
#define _GNU_SOURCE
#include <sys/mount.h>	/* before linux/fs.h, which liburing.h includes */
#include <errno.h>
#include <fcntl.h>
#include <liburing.h>
#include <linux/fuse.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#define MAX_PAYLOAD	(256 * 1024)
#define DEPTH		2			/* entries per queue */
#define POOL_BUFS	2			/* buffers per queue */
#define DATA_INO	2
#define TAG_READ	1UL			/* low bit of user_data: backing file read */

struct entry {
	struct fuse_uring_req_header *hdr;
	struct iovec iov[2];
	unsigned int qid, slot;			/* slot: index in the registered buffer table */
	char *pool;				/* pool of this queue */
};

static struct io_uring ring;
static int dev, backing, want_zero_copy = 1;
static struct stat backing_st;
static unsigned long nr_zero_copy, nr_copied, bytes;

static void die(const char *what, int err)
{
	fprintf(stderr, "uring_zc: %s: %s\n", what, strerror(err < 0 ? -err : err));
	exit(1);
}

static struct io_uring_sqe *get_sqe(void)
{
	struct io_uring_sqe *sqe = io_uring_get_sqe(&ring);

	if (!sqe)
		die("submission queue full", EBUSY);	/* it has room for every entry, twice */
	return sqe;
}

static struct fuse_uring_cmd_req *prep_cmd(struct io_uring_sqe *sqe, unsigned int op,
					   unsigned int qid, void *data)
{
	struct fuse_uring_cmd_req *req = (void *)sqe->cmd;

	memset(sqe, 0, 128);
	sqe->opcode = IORING_OP_URING_CMD;
	sqe->fd = dev;
	sqe->cmd_op = op;
	sqe->uring_cmd_flags = IORING_URING_CMD_FIXED;	/* registered pool ... */
	sqe->buf_index = 0;				/* ... which is buffer 0 */
	req->qid = qid;
	io_uring_sqe_set_data(sqe, data);
	return req;
}

/* Submit one command and wait for its result: only used during the setup. */
static void setup_cmd(const char *what)
{
	struct io_uring_cqe *cqe;
	int ret = io_uring_submit_and_wait(&ring, 1);

	if (ret < 0 || (ret = io_uring_wait_cqe(&ring, &cqe)) < 0 || (ret = cqe->res) < 0)
		die(what, ret);
	io_uring_cqe_seen(&ring, cqe);
}

static void fill_attr(struct fuse_attr *a, uint64_t ino)
{
	memset(a, 0, sizeof(*a));
	a->ino = ino;
	a->mode = ino == FUSE_ROOT_ID ? S_IFDIR | 0555 : S_IFREG | 0444;
	a->nlink = ino == FUSE_ROOT_ID ? 2 : 1;
	a->size = ino == FUSE_ROOT_ID ? 0 : backing_st.st_size;
	a->blksize = 4096;
}

static void commit(struct entry *e, uint64_t unique, int error, size_t payload)
{
	struct fuse_out_header *out = (void *)e->hdr->in_out;
	struct io_uring_sqe *sqe = get_sqe();
	struct fuse_uring_cmd_req *req;

	*out = (struct fuse_out_header){ .len = sizeof(*out) + payload, .error = error,
					 .unique = unique };
	e->hdr->ring_ent_in_out.payload_sz = payload;
	req = prep_cmd(sqe, FUSE_IO_URING_CMD_COMMIT_AND_FETCH, e->qid, e);
	req->commit_id = unique;
}

static void handle_request(struct entry *e)
{
	struct fuse_in_header in;
	struct fuse_uring_ent_in_out *ent = &e->hdr->ring_ent_in_out;
	char *payload = e->pool + ent->offset;
	size_t len = 0;
	int err = 0;

	memcpy(&in, e->hdr->in_out, sizeof(in));
	switch (in.opcode) {
	case FUSE_LOOKUP: {
		struct fuse_entry_out *out = (void *)payload;

		if (in.nodeid != FUSE_ROOT_ID || strcmp(payload, "data")) {
			err = -ENOENT;
			break;
		}
		memset(out, 0, sizeof(*out));
		out->nodeid = DATA_INO;
		out->entry_valid = out->attr_valid = 60;
		fill_attr(&out->attr, DATA_INO);
		len = sizeof(*out);
		break;
	}
	case FUSE_GETATTR: {
		struct fuse_attr_out *out = (void *)payload;

		memset(out, 0, sizeof(*out));
		out->attr_valid = 60;
		fill_attr(&out->attr, in.nodeid);
		len = sizeof(*out);
		break;
	}
	case FUSE_OPEN: {
		struct fuse_open_out *out = (void *)payload;

		memset(out, 0, sizeof(*out));
		out->open_flags = want_zero_copy ? FOPEN_IO_URING_ZERO_COPY : 0;
		len = sizeof(*out);
		break;
	}
	case FUSE_READ: {
		struct fuse_read_in rd;
		struct io_uring_sqe *sqe;
		ssize_t n;

		memcpy(&rd, e->hdr->op_in, sizeof(rd));
		if (ent->flags & FUSE_URING_ENT_ZERO_COPY) {
			/* The slot holds the page cache folios of the reader: the lower
			 * file system fills them directly. Address 0 is their start. */
			sqe = get_sqe();
			memset(sqe, 0, 128);
			io_uring_prep_read_fixed(sqe, backing, NULL, rd.size, rd.offset, e->slot);
			io_uring_sqe_set_data64(sqe, (unsigned long)e | TAG_READ);
			nr_zero_copy++;
			return;			/* commit when the read completes */
		}
		n = pread(backing, payload, rd.size, rd.offset);
		if (n < 0) {
			err = -errno;
			break;
		}
		nr_copied++;
		bytes += len = n;
		break;
	}
	case FUSE_FLUSH:
	case FUSE_RELEASE:
		break;
	default:
		err = -ENOSYS;
	}
	commit(e, in.unique, err, err ? 0 : len);
}

static void init_handshake(void)
{
	static union {
		char raw[MAX_PAYLOAD + 4096];
		struct {
			struct fuse_in_header h;
			struct fuse_init_in init;
		} in;
	} buf;
	struct {
		struct fuse_out_header h;
		struct fuse_init_out init;
	} out = { 0 };
	uint64_t offered;
	uint64_t need = FUSE_OVER_IO_URING | FUSE_HAS_IO_URING_BUFPOOL;

	if (read(dev, &buf, sizeof(buf)) < 0 || buf.in.h.opcode != FUSE_INIT)
		die("FUSE_INIT", errno);
	offered = buf.in.init.flags | (uint64_t)buf.in.init.flags2 << 32;
	printf("kernel protocol %u.%u, io_uring %s, buffer pools %s\n", buf.in.init.major,
	       buf.in.init.minor, offered & FUSE_OVER_IO_URING ? "yes" : "no",
	       offered & FUSE_HAS_IO_URING_BUFPOOL ? "yes" : "no");
	if ((offered & need) != need)
		die("missing kernel feature", EOPNOTSUPP);

	out.h.len = sizeof(out);
	out.h.unique = buf.in.h.unique;
	out.init.major = FUSE_KERNEL_VERSION;
	out.init.minor = FUSE_KERNEL_MINOR_VERSION;
	out.init.max_readahead = MAX_PAYLOAD;
	out.init.max_write = MAX_PAYLOAD;
	out.init.max_pages = MAX_PAYLOAD / 4096;
	out.init.flags = FUSE_INIT_EXT | FUSE_MAX_PAGES | FUSE_ASYNC_READ;
	out.init.flags2 = FUSE_OVER_IO_URING >> 32;
	if (write(dev, &out, sizeof(out)) != sizeof(out))
		die("INIT reply", errno);
}

/* One pool per queue, all inside one registered buffer; one slot per entry. */
static void setup_queues(unsigned int nr_queues)
{
	size_t pool_size = POOL_BUFS * MAX_PAYLOAD;
	size_t total = nr_queues * pool_size;
	struct entry *entries = calloc(nr_queues * DEPTH, sizeof(*entries));
	struct iovec region = { .iov_len = total };
	__u64 tag = 0;
	int ret;

	region.iov_base = mmap(NULL, total, PROT_READ | PROT_WRITE,
			       MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
	if (!entries || region.iov_base == MAP_FAILED)
		die("memory", ENOMEM);
	ret = io_uring_register_buffers_sparse(&ring, 1 + nr_queues * DEPTH);
	if (ret)
		die("sparse buffer table", ret);
	ret = io_uring_register_buffers_update_tag(&ring, 0, &region, &tag, 1);
	if (ret < 0)
		die("pool registration", ret);

	for (unsigned int q = 0; q < nr_queues; q++) {
		char *pool = (char *)region.iov_base + q * pool_size;
		struct fuse_uring_cmd_req *req;

		req = prep_cmd(get_sqe(), FUSE_IO_URING_CMD_ADD_QUEUE, q, NULL);
		req->flags = FUSE_URING_ZERO_COPY;
		setup_cmd("ADD_QUEUE");
		req = prep_cmd(get_sqe(), FUSE_IO_URING_CMD_ADD_BUFPOOL, q, NULL);
		req->bufpool.uaddr = (unsigned long)pool;
		req->bufpool.len = pool_size;
		setup_cmd("ADD_BUFPOOL");

		for (unsigned int i = 0; i < DEPTH; i++) {
			struct entry *e = &entries[q * DEPTH + i];
			struct io_uring_sqe *sqe = get_sqe();

			e->qid = q;
			e->pool = pool;
			e->slot = 1 + q * DEPTH + i;
			e->hdr = aligned_alloc(4096, 4096);
			if (!e->hdr)
				die("memory", ENOMEM);
			e->iov[0] = (struct iovec){ e->hdr, sizeof(*e->hdr) };
			req = prep_cmd(sqe, FUSE_IO_URING_CMD_REGISTER, q, e);
			req->ent_zero_copy_buf_index = e->slot;
			sqe->addr = (unsigned long)e->iov;	/* no payload: the pool has it */
			sqe->len = 2;
		}
	}
	printf("%u queues, %u entries, pool of %zu KiB\n", nr_queues, nr_queues * DEPTH,
	       total / 1024);
}

int main(int argc, char *argv[])
{
	unsigned int nr_queues = sysconf(_SC_NPROCESSORS_CONF);
	struct io_uring_cqe *cqe;
	char opts[128];
	int ret;

	if (argc < 3) {
		fprintf(stderr, "usage: %s BACKING MOUNTPOINT [copy]\n", argv[0]);
		return 2;
	}
	want_zero_copy = argc < 4 || strcmp(argv[3], "copy");
	setvbuf(stdout, NULL, _IOLBF, 0);
	backing = open(argv[1], O_RDONLY | O_CLOEXEC);
	if (backing < 0 || fstat(backing, &backing_st))
		die(argv[1], errno);
	dev = open("/dev/fuse", O_RDWR | O_CLOEXEC);
	if (dev < 0)
		die("/dev/fuse", errno);
	snprintf(opts, sizeof(opts), "fd=%d,rootmode=40000,user_id=0,group_id=0", dev);
	if (mount("uring_zc", argv[2], "fuse.uring_zc", MS_NOSUID | MS_NODEV, opts))
		die("mount", errno);

	init_handshake();
	ret = io_uring_queue_init(4 * nr_queues * DEPTH, &ring, IORING_SETUP_SQE128);
	if (ret)
		die("io_uring", ret);
	setup_queues(nr_queues);

	while ((ret = io_uring_submit_and_wait(&ring, 1)) >= 0 || ret == -EINTR) {
		unsigned int head, seen = 0;

		io_uring_for_each_cqe(&ring, head, cqe) {
			unsigned long data = io_uring_cqe_get_data64(cqe);
			struct entry *e = (void *)(data & ~TAG_READ);

			seen++;
			if (data & TAG_READ) {
				/* in_out still holds the request: nothing was replied yet */
				uint64_t unique = e->hdr->ring_ent_in_out.commit_id;
				int res = cqe->res;

				if (res > 0)
					bytes += res;
				commit(e, unique, res < 0 ? res : 0, res < 0 ? 0 : res);
			} else if (cqe->res) {
				goto out;	/* unmounted: -ENOTCONN or -ECONNABORTED */
			} else {
				handle_request(e);
			}
		}
		io_uring_cq_advance(&ring, seen);
	}
out:
	printf("reads: %lu zero-copy, %lu copied, %lu bytes\n", nr_zero_copy, nr_copied, bytes);
	return 0;
}
