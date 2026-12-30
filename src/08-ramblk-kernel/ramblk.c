// SPDX-License-Identifier: GPL-2.0-only
/*
 * ramblk - a RAM disk that behaves like a small storage controller.
 *
 * What this file teaches (Linux 7.4):
 *   - the life of a blk-mq driver: tag set, queue limits, gendisk, teardown
 *   - ->queue_rq() and ->commit_rqs(): prepare requests, then ring one doorbell
 *   - completion from another context: hrtimer (an "interrupt") or work item
 *   - ->timeout() and the race between a late completion and the timeout
 *   - a volatile write cache: what REQ_OP_FLUSH and REQ_FUA must guarantee
 *
 * The device has one buffer, data, that serves every read. With wcache=1 there is
 * a second one, media, that stands for the non-volatile medium. A write goes to
 * data and marks its sectors dirty; a flush copies the dirty sectors to media.
 * A power cut (debugfs file "power") copies media back over the dirty sectors:
 * whatever was not flushed is lost, as with a real disk.
 *
 * Both buffers are allocated at load time. The write path must not allocate
 * memory: it runs when the kernel writes dirty pages to get memory back.
 */
#include <linux/bitmap.h>
#include <linux/blk-mq.h>
#include <linux/debugfs.h>
#include <linux/hrtimer.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>

#define RAMBLK_FLUSH_CHUNK	2048		/* sectors copied per lock hold */
#define RAMBLK_MAX_SECTORS	2048		/* largest request: 1 MiB */

static unsigned int size_mb = 256;
module_param(size_mb, uint, 0444);
MODULE_PARM_DESC(size_mb, "Capacity in MiB (default 256)");

static unsigned int hw_queues;
module_param(hw_queues, uint, 0444);
MODULE_PARM_DESC(hw_queues, "Hardware queues (default 0: one per online CPU)");

static unsigned int queue_depth = 64;
module_param(queue_depth, uint, 0444);
MODULE_PARM_DESC(queue_depth, "Tags per hardware queue (default 64)");

static unsigned int lbs = 512;
module_param_named(block_size, lbs, uint, 0444);
MODULE_PARM_DESC(block_size, "Logical block size in bytes (default 512)");

static bool wcache;
module_param(wcache, bool, 0444);
MODULE_PARM_DESC(wcache, "Emulate a volatile write cache (default 0)");

static bool fua = true;
module_param(fua, bool, 0444);
MODULE_PARM_DESC(fua, "With wcache=1, accept REQ_FUA (default 1)");

static unsigned int timeout_ms = 5000;
module_param(timeout_ms, uint, 0444);
MODULE_PARM_DESC(timeout_ms, "Request timeout in ms (default 5000)");

static unsigned int latency_us;
module_param(latency_us, uint, 0644);
MODULE_PARM_DESC(latency_us, "Added completion latency in us (default 0: complete at once)");

enum ramblk_stat {
	ST_READ, ST_WRITE, ST_FUA, ST_FLUSH, ST_DISCARD, ST_WRITE_ZEROES,
	ST_SECTORS_READ, ST_SECTORS_WRITTEN, ST_SECTORS_FLUSHED, ST_SECTORS_LOST,
	ST_DOORBELL, ST_COMMIT, ST_DROPPED, ST_TIMEOUT, ST_NR
};

static const char * const ramblk_stat_names[ST_NR] = {
	"read", "write", "fua", "flush", "discard", "write_zeroes",
	"sectors_read", "sectors_written", "sectors_flushed", "sectors_lost",
	"doorbell", "commit_rqs", "dropped", "timeout",
};

struct ramblk_dev;

/* One per hardware queue: requests prepared but not yet shown to the "device". */
struct ramblk_queue {
	spinlock_t		lock;		/* protects ring */
	struct list_head	ring;
} ____cacheline_aligned_in_smp;

/* Per-request driver data (PDU). blk-mq allocates it behind struct request. */
struct ramblk_cmd {
	struct ramblk_dev	*dev;
	struct hrtimer		timer;
	struct work_struct	flush_work;
	unsigned long		flags;
#define RAMBLK_CMD_DONE		0		/* somebody owns the completion */
	bool			dropped;
	blk_status_t		status;
};

struct ramblk_dev {
	u8			*data;		/* what reads return */
	u8			*media;		/* non-volatile copy, wcache=1 only */
	unsigned long		*dirty;		/* sectors newer in data than in media */
	sector_t		nr_sectors;
	bool			powered;
	spinlock_t		cache_lock;	/* writes to data, media, and dirty */
	struct mutex		flush_mutex;	/* one flush or power change at a time */
	struct workqueue_struct	*wq;
	struct ramblk_queue	*queues;
	struct blk_mq_tag_set	tag_set;
	struct gendisk		*disk;
	struct dentry		*debugfs;
	atomic_t		drop;		/* completions left to lose */
	atomic64_t		stats[ST_NR];
};

static struct ramblk_dev *ramblk;

static void ramblk_count(struct ramblk_dev *dev, enum ramblk_stat st, u64 n)
{
	atomic64_add(n, &dev->stats[st]);
}

/* ---- The medium and its volatile cache --------------------------------- */

/* Copy dirty sectors of [first, first + nr) from src to dst; mark them clean. */
static unsigned int ramblk_sync_range(struct ramblk_dev *dev, u8 *dst, const u8 *src,
				      sector_t first, sector_t nr)
{
	unsigned long s, end = first + nr;
	unsigned int copied = 0;

	lockdep_assert_held(&dev->cache_lock);
	for (s = find_next_bit(dev->dirty, end, first); s < end;
	     s = find_next_bit(dev->dirty, end, s + 1)) {
		memcpy(dst + (s << SECTOR_SHIFT), src + (s << SECTOR_SHIFT), SECTOR_SIZE);
		__clear_bit(s, dev->dirty);
		copied++;
	}
	return copied;
}

/* The same for the whole device, in steps, so that the CPU is never held for long. */
static u64 ramblk_sync_all(struct ramblk_dev *dev, u8 *dst, const u8 *src)
{
	sector_t s;
	u64 copied = 0;

	lockdep_assert_held(&dev->flush_mutex);
	for (s = 0; s < dev->nr_sectors; s += RAMBLK_FLUSH_CHUNK) {
		spin_lock(&dev->cache_lock);
		copied += ramblk_sync_range(dev, dst, src, s,
					    min_t(sector_t, RAMBLK_FLUSH_CHUNK,
						  dev->nr_sectors - s));
		spin_unlock(&dev->cache_lock);
		cond_resched();
	}
	return copied;
}

static void ramblk_read(struct ramblk_dev *dev, struct request *rq)
{
	u8 *p = dev->data + (blk_rq_pos(rq) << SECTOR_SHIFT);
	struct req_iterator iter;
	struct bio_vec bv;

	rq_for_each_segment(bv, rq, iter) {
		memcpy_to_bvec(&bv, p);
		p += bv.bv_len;
	}
}

/* Write, discard, and write zeroes: everything that changes the content. */
static blk_status_t ramblk_modify(struct ramblk_dev *dev, struct request *rq)
{
	sector_t sector = blk_rq_pos(rq);
	unsigned int nr = blk_rq_sectors(rq);
	u8 *p = dev->data + (sector << SECTOR_SHIFT);
	struct req_iterator iter;
	struct bio_vec bv;

	guard(spinlock)(&dev->cache_lock);
	if (!dev->powered)
		return BLK_STS_IOERR;

	if (req_op(rq) == REQ_OP_WRITE) {
		rq_for_each_segment(bv, rq, iter) {
			memcpy_from_bvec(p, &bv);
			p += bv.bv_len;
		}
	} else {
		memset(p, 0, (size_t)nr << SECTOR_SHIFT);
	}

	if (dev->media) {
		bitmap_set(dev->dirty, sector, nr);
		/* FUA: this data is on the medium before the request completes. */
		if (rq->cmd_flags & REQ_FUA)
			ramblk_sync_range(dev, dev->media, dev->data, sector, nr);
	}
	return BLK_STS_OK;
}

/* ---- Completion --------------------------------------------------------- */

/*
 * A request must be completed exactly once, but the timer and ->timeout() may
 * both try. The one that sets RAMBLK_CMD_DONE owns the completion.
 */
static void ramblk_complete(struct ramblk_cmd *cmd)
{
	if (!test_and_set_bit(RAMBLK_CMD_DONE, &cmd->flags))
		blk_mq_complete_request(blk_mq_rq_from_pdu(cmd));
}

/* The "interrupt handler": hard interrupt context. */
static enum hrtimer_restart ramblk_timer_fn(struct hrtimer *timer)
{
	ramblk_complete(container_of(timer, struct ramblk_cmd, timer));
	return HRTIMER_NORESTART;
}

/* The device has executed the command: report it now or after latency_us. */
static void ramblk_finish(struct ramblk_cmd *cmd)
{
	unsigned int us = READ_ONCE(latency_us);

	if (us)
		hrtimer_start(&cmd->timer, us_to_ktime(us), HRTIMER_MODE_REL);
	else
		ramblk_complete(cmd);
}

/* ->complete(): runs on a CPU close to the submitter, chosen by blk-mq. */
static void ramblk_complete_rq(struct request *rq)
{
	struct ramblk_cmd *cmd = blk_mq_rq_to_pdu(rq);

	blk_mq_end_request(rq, cmd->status);
}

static enum blk_eh_timer_return ramblk_timeout(struct request *rq)
{
	struct ramblk_cmd *cmd = blk_mq_rq_to_pdu(rq);
	struct ramblk_dev *dev = cmd->dev;

	/* The flush worker still uses the command and always ends: wait for it. */
	if (req_op(rq) == REQ_OP_FLUSH)
		return BLK_EH_RESET_TIMER;

	/* The completion won the race: the request is no longer ours. */
	if (test_and_set_bit(RAMBLK_CMD_DONE, &cmd->flags))
		return BLK_EH_DONE;

	/* "Abort the command": it must not touch the request once it is reused. */
	hrtimer_cancel(&cmd->timer);
	ramblk_count(dev, ST_TIMEOUT, 1);
	pr_warn_ratelimited("%s: tag %d timed out, op %u sector %llu\n",
			    dev->disk->disk_name, rq->tag, req_op(rq),
			    (unsigned long long)blk_rq_pos(rq));
	cmd->status = BLK_STS_TIMEOUT;
	blk_mq_complete_request(rq);
	return BLK_EH_DONE;
}

/* ---- Submission --------------------------------------------------------- */

static void ramblk_flush_work(struct work_struct *work)
{
	struct ramblk_cmd *cmd = container_of(work, struct ramblk_cmd, flush_work);
	struct ramblk_dev *dev = cmd->dev;

	/*
	 * Every write completed before this flush was issued is dirty, or was
	 * copied by an earlier flush. The mutex makes sure that the earlier flush
	 * has finished its copy.
	 */
	mutex_lock(&dev->flush_mutex);
	if (!dev->powered)
		cmd->status = BLK_STS_IOERR;
	else if (dev->media)
		ramblk_count(dev, ST_SECTORS_FLUSHED,
			     ramblk_sync_all(dev, dev->media, dev->data));
	mutex_unlock(&dev->flush_mutex);
	ramblk_finish(cmd);
}

static blk_status_t ramblk_execute(struct ramblk_dev *dev, struct request *rq)
{
	if (!READ_ONCE(dev->powered))
		return BLK_STS_IOERR;

	switch (req_op(rq)) {
	case REQ_OP_READ:
		ramblk_count(dev, ST_READ, 1);
		ramblk_count(dev, ST_SECTORS_READ, blk_rq_sectors(rq));
		ramblk_read(dev, rq);
		return BLK_STS_OK;
	case REQ_OP_WRITE:
		ramblk_count(dev, ST_WRITE, 1);
		ramblk_count(dev, ST_SECTORS_WRITTEN, blk_rq_sectors(rq));
		if (rq->cmd_flags & REQ_FUA)
			ramblk_count(dev, ST_FUA, 1);
		return ramblk_modify(dev, rq);
	case REQ_OP_DISCARD:
		ramblk_count(dev, ST_DISCARD, 1);
		return ramblk_modify(dev, rq);
	case REQ_OP_WRITE_ZEROES:
		ramblk_count(dev, ST_WRITE_ZEROES, 1);
		return ramblk_modify(dev, rq);
	default:
		return BLK_STS_NOTSUPP;
	}
}

/* Prepare one command: the "device" does not see it before the doorbell. */
static void ramblk_ring_add(struct ramblk_queue *rbq, struct request *rq)
{
	struct ramblk_cmd *cmd = blk_mq_rq_to_pdu(rq);

	if (atomic_dec_if_positive(&cmd->dev->drop) >= 0) {
		cmd->dropped = true;
		ramblk_count(cmd->dev, ST_DROPPED, 1);
	}
	spin_lock(&rbq->lock);
	list_add_tail(&rq->queuelist, &rbq->ring);
	spin_unlock(&rbq->lock);
}

/* Show the prepared requests to the "device", which executes them. */
static void ramblk_ring_doorbell(struct ramblk_dev *dev, struct ramblk_queue *rbq)
{
	struct ramblk_cmd *cmd;
	struct request *rq, *next;
	LIST_HEAD(batch);

	spin_lock(&rbq->lock);
	list_splice_init(&rbq->ring, &batch);
	spin_unlock(&rbq->lock);

	if (list_empty(&batch))
		return;
	ramblk_count(dev, ST_DOORBELL, 1);

	list_for_each_entry_safe(rq, next, &batch, queuelist) {
		list_del_init(&rq->queuelist);
		cmd = blk_mq_rq_to_pdu(rq);
		if (cmd->dropped)
			continue;	/* lost command: ->timeout() finds it */
		cmd->status = ramblk_execute(dev, rq);
		ramblk_finish(cmd);
	}
}

/*
 * ->queue_rq(): process context, inside an RCU read-side section. The tag set has
 * no BLK_MQ_F_BLOCKING flag, so this function must not sleep.
 */
static blk_status_t ramblk_queue_rq(struct blk_mq_hw_ctx *hctx,
				    const struct blk_mq_queue_data *bd)
{
	struct ramblk_queue *rbq = hctx->driver_data;
	struct request *rq = bd->rq;
	struct ramblk_cmd *cmd = blk_mq_rq_to_pdu(rq);
	struct ramblk_dev *dev = cmd->dev;

	cmd->flags = 0;
	cmd->status = BLK_STS_OK;
	cmd->dropped = false;

	/* From here on, the timeout runs and the driver owns the request. */
	blk_mq_start_request(rq);

	if (req_op(rq) == REQ_OP_FLUSH) {
		/* A flush takes long: a worker executes it, outside the ring. */
		ramblk_count(dev, ST_FLUSH, 1);
		queue_work(dev->wq, &cmd->flush_work);
	} else {
		ramblk_ring_add(rbq, rq);
	}

	if (bd->last)
		ramblk_ring_doorbell(dev, rbq);
	return BLK_STS_OK;
}

/* ->commit_rqs(): blk-mq promised more requests (last == false), then stopped. */
static void ramblk_commit_rqs(struct blk_mq_hw_ctx *hctx)
{
	struct ramblk_dev *dev = hctx->queue->queuedata;

	ramblk_count(dev, ST_COMMIT, 1);
	ramblk_ring_doorbell(dev, hctx->driver_data);
}

static int ramblk_init_hctx(struct blk_mq_hw_ctx *hctx, void *driver_data,
			    unsigned int hctx_idx)
{
	struct ramblk_dev *dev = driver_data;

	hctx->driver_data = &dev->queues[hctx_idx];
	return 0;
}

/* Called once per tag when the set is created, not once per I/O. */
static int ramblk_init_request(struct blk_mq_tag_set *set, struct request *rq,
			       unsigned int hctx_idx, int numa_node)
{
	struct ramblk_cmd *cmd = blk_mq_rq_to_pdu(rq);

	cmd->dev = set->driver_data;
	hrtimer_setup(&cmd->timer, ramblk_timer_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	INIT_WORK(&cmd->flush_work, ramblk_flush_work);
	return 0;
}

static const struct blk_mq_ops ramblk_mq_ops = {
	.queue_rq	= ramblk_queue_rq,
	.commit_rqs	= ramblk_commit_rqs,
	.complete	= ramblk_complete_rq,
	.timeout	= ramblk_timeout,
	.init_hctx	= ramblk_init_hctx,
	.init_request	= ramblk_init_request,
};

static const struct block_device_operations ramblk_fops = {
	.owner		= THIS_MODULE,
};

/* ---- debugfs: /sys/kernel/debug/ramblk0/ -------------------------------- */

static int stats_show(struct seq_file *m, void *v)
{
	struct ramblk_dev *dev = m->private;
	int i;

	for (i = 0; i < ST_NR; i++)
		seq_printf(m, "%-16s %lld\n", ramblk_stat_names[i],
			   (long long)atomic64_read(&dev->stats[i]));
	if (dev->dirty)
		seq_printf(m, "%-16s %u\n", "sectors_dirty",
			   bitmap_weight(dev->dirty, dev->nr_sectors));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(stats);

static int ramblk_power_get(void *data, u64 *val)
{
	struct ramblk_dev *dev = data;

	*val = READ_ONCE(dev->powered);
	return 0;
}

/* 0: cut the power; the volatile cache is lost and I/O fails. 1: restore it. */
static int ramblk_power_set(void *data, u64 val)
{
	struct ramblk_dev *dev = data;
	bool cut;

	guard(mutex)(&dev->flush_mutex);
	spin_lock(&dev->cache_lock);
	cut = dev->powered && !val;
	WRITE_ONCE(dev->powered, !!val);
	spin_unlock(&dev->cache_lock);
	if (cut && dev->media)
		ramblk_count(dev, ST_SECTORS_LOST,
			     ramblk_sync_all(dev, dev->data, dev->media));
	return 0;
}
DEFINE_DEBUGFS_ATTRIBUTE(ramblk_power_fops, ramblk_power_get, ramblk_power_set, "%llu\n");

static void ramblk_debugfs_init(struct ramblk_dev *dev)
{
	dev->debugfs = debugfs_create_dir(dev->disk->disk_name, NULL);
	debugfs_create_file("stats", 0444, dev->debugfs, dev, &stats_fops);
	debugfs_create_file_unsafe("power", 0644, dev->debugfs, dev, &ramblk_power_fops);
	debugfs_create_atomic_t("drop", 0644, dev->debugfs, &dev->drop);
}

/* ---- Creation and removal ----------------------------------------------- */

static int ramblk_alloc_buffers(struct ramblk_dev *dev)
{
	size_t bytes = dev->nr_sectors << SECTOR_SHIFT;

	dev->data = vzalloc(bytes);
	if (!dev->data)
		return -ENOMEM;
	if (!wcache)
		return 0;
	dev->media = vzalloc(bytes);
	dev->dirty = kvcalloc(BITS_TO_LONGS(dev->nr_sectors), sizeof(long), GFP_KERNEL);
	return dev->media && dev->dirty ? 0 : -ENOMEM;
}

static void ramblk_free(struct ramblk_dev *dev)
{
	if (dev->wq)
		destroy_workqueue(dev->wq);
	kvfree(dev->dirty);
	vfree(dev->media);
	vfree(dev->data);
	kfree(dev->queues);
	kfree(dev);
}

static int __init ramblk_init(void)
{
	struct queue_limits lim = {
		.logical_block_size		= lbs,
		.max_hw_sectors			= RAMBLK_MAX_SECTORS,
		.max_segments			= 256,
		.max_hw_discard_sectors		= RAMBLK_MAX_SECTORS,
		.discard_granularity		= lbs,
		.max_write_zeroes_sectors	= RAMBLK_MAX_SECTORS,
	};
	struct ramblk_dev *dev;
	unsigned int i;
	int ret;

	if (!size_mb || size_mb > 65536 || !timeout_ms)
		return -EINVAL;

	dev = kzalloc_obj(*dev, GFP_KERNEL);
	if (!dev)
		return -ENOMEM;
	dev->nr_sectors = (sector_t)size_mb << (20 - SECTOR_SHIFT);
	dev->powered = true;
	spin_lock_init(&dev->cache_lock);
	mutex_init(&dev->flush_mutex);

	ret = ramblk_alloc_buffers(dev);
	if (ret)
		goto free_dev;

	ret = -ENOMEM;
	/* WQ_MEM_RECLAIM: a flush must make progress when memory is short. */
	dev->wq = alloc_workqueue("ramblk", WQ_MEM_RECLAIM | WQ_UNBOUND, 0);
	if (!dev->wq)
		goto free_dev;

	dev->tag_set.ops = &ramblk_mq_ops;
	dev->tag_set.nr_hw_queues = min(hw_queues ?: num_online_cpus(), nr_cpu_ids);
	dev->tag_set.queue_depth = queue_depth;
	dev->tag_set.numa_node = NUMA_NO_NODE;
	dev->tag_set.cmd_size = sizeof(struct ramblk_cmd);
	dev->tag_set.timeout = msecs_to_jiffies(timeout_ms);
	dev->tag_set.driver_data = dev;

	dev->queues = kzalloc_objs(*dev->queues, dev->tag_set.nr_hw_queues, GFP_KERNEL);
	if (!dev->queues)
		goto free_dev;
	for (i = 0; i < dev->tag_set.nr_hw_queues; i++) {
		spin_lock_init(&dev->queues[i].lock);
		INIT_LIST_HEAD(&dev->queues[i].ring);
	}

	ret = blk_mq_alloc_tag_set(&dev->tag_set);
	if (ret)
		goto free_dev;

	/* Without BLK_FEAT_WRITE_CACHE, the block layer never sends a flush. */
	if (wcache)
		lim.features |= BLK_FEAT_WRITE_CACHE | (fua ? BLK_FEAT_FUA : 0);

	dev->disk = blk_mq_alloc_disk(&dev->tag_set, &lim, dev);
	if (IS_ERR(dev->disk)) {
		ret = PTR_ERR(dev->disk);
		goto free_tags;
	}
	dev->disk->fops = &ramblk_fops;
	dev->disk->private_data = dev;
	strscpy(dev->disk->disk_name, "ramblk0");
	set_capacity(dev->disk, dev->nr_sectors);

	/* The device is live as soon as add_disk() runs: it reads the partition table. */
	ret = add_disk(dev->disk);
	if (ret)
		goto put_disk;

	ramblk_debugfs_init(dev);
	ramblk = dev;
	pr_info("%s: %u MiB, %u queues x %u tags, write cache %s, FUA %s\n",
		dev->disk->disk_name, size_mb, dev->tag_set.nr_hw_queues,
		dev->tag_set.queue_depth, wcache ? "on" : "off",
		wcache && fua ? "on" : "off");
	return 0;

put_disk:
	put_disk(dev->disk);
free_tags:
	blk_mq_free_tag_set(&dev->tag_set);
free_dev:
	ramblk_free(dev);
	return ret;
}

static void __exit ramblk_exit(void)
{
	struct ramblk_dev *dev = ramblk;

	debugfs_remove_recursive(dev->debugfs);
	del_gendisk(dev->disk);		/* no new I/O; waits for requests in flight */
	put_disk(dev->disk);
	blk_mq_free_tag_set(&dev->tag_set);
	ramblk_free(dev);
}

module_init(ramblk_init);
module_exit(ramblk_exit);

MODULE_DESCRIPTION("Teaching blk-mq RAM disk with an emulated volatile write cache");
MODULE_LICENSE("GPL");
