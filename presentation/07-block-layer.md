---
module: 07
title: Block layer and block drivers
part: II
minutes: 150
slides: 30
labs: lab07
kernel: 7.4
---

## Five layers hand over one I/O, and each has its own unit

| Layer | Unit | Question it answers |
|---|---|---|
| Page cache | `struct folio` | Which bytes of which file? |
| Filesystem | extent, `struct buffer_head` or `struct iomap` | Which blocks of the device? |
| Block core | `struct bio` | Which memory, which sectors, which operation? |
| blk-mq | `struct request` | Which tag, which queue, when? |
| Driver | command, descriptor | How does this device do it? |

This module follows the I/O down and back for a **read**, for **writeback**, and for a **flush**. Then we write the driver.

::: notes
Module 05 ended where the filesystem builds a bio. This one starts there and names every function until the folio is unlocked. All names are checked in the 7.4 sources; several differ from what older books and articles show: bh_submit() replaced submit_bh(), folio_end_read() replaced the pair "set uptodate, unlock", and queue limits are passed as a structure when the disk is created. Allow 45 minutes for the path, 45 for the driver contract, and 60 for ramblk and the lab.
:::

## A bio describes the I/O, a request carries it to the driver

![D07-1. The block layer objects and their links; green objects belong to the driver](../diagrams/graphviz/D07-1-block-objects.dot)

::: notes
A block_device exists for the whole disk and for each partition; the filesystem holds one in s_bdev. All of them share the gendisk and its request_queue. The tag set is the part that the driver fills: it says how many hardware queues exist, how deep they are, and how many bytes of private data follow each request. Several disks can share one tag set, as the namespaces of one NVMe controller do. Requests are allocated once, when the tag set is created, and reused: a tag is an index into that array. That is why a stale completion for an old tag is dangerous. Bio-based drivers, such as the device mapper, have a queue but no tag set and no requests.
:::

## A bio is memory, sectors, an operation, and a callback

```c
/* include/linux/blk_types.h, shortened */
struct bio {
	struct bio		*bi_next;	/* list inside a request */
	struct block_device	*bi_bdev;
	blk_opf_t		bi_opf;		/* REQ_OP_* | REQ_* flags */
	blk_status_t		bi_status;	/* result, read by bi_end_io */
	struct bio_vec		*bi_io_vec;	/* page, length, offset */
	struct bvec_iter	bi_iter;	/* sector and bytes left */
	bio_end_io_t		*bi_end_io;	/* called once at the end */
	void			*bi_private;	/* for the submitter */
	/* ... */
};
```

- `bi_iter` moves, `bi_io_vec` does not: a clone or a split shares the vectors
- `bi_sector` always counts 512-byte units, whatever the block size of the device
- After `submit_bio()`, the bio is not yours until `bi_end_io` runs

::: notes
A bio_vec can describe several physically contiguous pages, so one entry may cover a large folio. bio_for_each_segment() gives single-page pieces, bio_for_each_bvec() gives the full vectors. bio_alloc() takes from a mempool: with __GFP_DIRECT_RECLAIM it does not fail, it waits. That is safe only if you do not hold another unsubmitted bio from the same pool. bio_chain() makes a parent wait for a child, with the __bi_remaining counter; splitting uses it. The callback often runs in interrupt context. New in this kernel generation: BIO_COMPLETE_IN_TASK moves the callback to a worker when the submitter asks for it, see bio_endio() in block/bio.c.
:::

## The operation says what, the flags say how

| Operation | Data | Reaches the driver when |
|---|---|---|
| `REQ_OP_READ`, `REQ_OP_WRITE` | Yes | Always |
| `REQ_OP_FLUSH` | No | The device has a volatile cache |
| `REQ_OP_DISCARD` | No | `max_discard_sectors` > 0 |
| `REQ_OP_WRITE_ZEROES` | No | `max_write_zeroes_sectors` > 0 |
| `REQ_OP_ZONE_APPEND`, `REQ_OP_ZONE_*` | Append only | Zoned device |

Flags: `REQ_SYNC` (somebody waits), `REQ_RAHEAD`, `REQ_META`, `REQ_PREFLUSH`, `REQ_FUA`, `REQ_NOWAIT`, `REQ_ATOMIC`.

::: warning
A bio never carries `REQ_OP_FLUSH`: `submit_bio_noacct()` refuses it. A submitter sets `REQ_PREFLUSH` on a write, possibly empty, and blk-mq creates the flush request.
:::

::: notes
Operations with an odd number move data toward the device; op_is_write() tests that bit, which is why discard is 3. The checks are in the switch statement of submit_bio_noacct() in block/blk-core.c: an unsupported operation ends at once with BLK_STS_NOTSUPP, and callers such as blkdev_issue_zeroout() then fall back to writing zero pages. REQ_NOWAIT is what io_uring uses to avoid a sleep in the submitter: when no tag is free, the bio ends with BLK_STS_AGAIN and io_uring retries from a worker thread. REQ_RAHEAD allows a layer to fail the I/O under pressure, since nobody waits for it yet.
:::

## queue_limits is the contract that shapes every request

| Field | Meaning | If 0, blk-mq uses |
|---|---|---|
| `logical_block_size` | Smallest unit of I/O | 512 |
| `physical_block_size`, `io_min`, `io_opt` | Hints for allocation and alignment | Logical size, no optimum |
| `max_hw_sectors` | Largest request | 255 sectors |
| `max_segments`, `max_segment_size` | Shape of the scatter-gather list | 128, 64 KiB |
| `max_hw_discard_sectors` | Largest discard | No discard |
| `max_write_zeroes_sectors` | Largest write-zeroes | Not supported |
| `features` | `BLK_FEAT_WRITE_CACHE`, `BLK_FEAT_FUA`, `BLK_FEAT_ROTATIONAL`, … | None |

The driver passes the structure to `blk_mq_alloc_disk()`; it never sees a request that breaks it.

::: notes
blk_validate_limits() in block/blk-settings.c fills the defaults and refuses contradictions. Always set max_hw_sectors and max_segments: the defaults are historic. A later change goes through queue_limits_start_update() and queue_limits_commit_update(), or the variant that freezes the queue. User space sees the result in /sys/block/<disk>/queue/ and may lower some values: max_sectors_kb, discard_max_bytes. Filesystems read them too: mkfs uses io_min and io_opt for the stripe, and a mount fails if the filesystem block is smaller than the logical block. Logical blocks larger than a page, up to 64 KiB, need a filesystem with FS_LBS. BLK_FEAT_FUA without BLK_FEAT_WRITE_CACHE is silently removed.
:::

## Filesystems build bios in four ways

| Way | Submit function | Completion (`bi_end_io`) | One bio covers |
|---|---|---|---|
| Buffer head | `bh_submit()` | `bh_end_read()`, `bh_end_write()` | One block |
| mpage | `mpage_readahead()`, `mpage_writepages()` | `mpage_read_end_io()`, `mpage_write_end_io()` | Contiguous blocks, many folios |
| iomap buffered | `iomap_bio_submit_read()`, `iomap_ioend_writeback_submit()` | `iomap_read_end_io()`, `ioend_writeback_end_bio()` | Contiguous extent, many folios |
| iomap direct | `iomap_dio_rw()` | `iomap_dio_bio_end_io()` | User pages |

ext4 has its own copy of the mpage idea: `ext4_mpage_readpages()` and `ext4_io_submit()`.

::: older
`submit_bh()` and `b_end_io` are gone: in 7.4, the caller of `bh_submit()` passes a bio completion function.
:::

::: notes
All of them end in submit_bio(), directly or through blk_crypto_submit_bio(), which handles inline encryption and its software fallback. bh_submit() is in fs/buffer.c: it needs a locked and mapped buffer, allocates a bio with one vector, and the completion function gets the buffer head back with bio_endio_bh(). Metadata goes this way: superblocks, bitmaps, journal blocks. The merge of many small bios into one request then depends on plugging. Direct I/O pins the user pages with bio_iov_iter_get_pages(), or bounces them when the device needs stable data. The old fs/direct-io.c still serves filesystems that have a get_block function and no iomap.
:::

## One read crosses five layers twice

![D07-2. Buffered read of an uncached page on ext4, from the folio to the driver and back](../diagrams/mermaid/D07-2-folio-to-request.mmd)

::: notes
Read the left side as "who holds the folio". The page cache locks it before readahead, and it stays locked until folio_end_read() in the completion path. The reader sleeps in between, in folio_wait_locked_killable() or folio_wait_bit_common(). The driver appears twice: queue_rq() in the context of the submitter or of a kblockd worker, complete() in interrupt or softirq context. The plug explains the step from readahead to blk_finish_plug(): read_pages() in mm/readahead.c starts it, so that all bios of one readahead window become a few requests. If the task sleeps with a plug, the scheduler flushes it through __blk_flush_plug(). Requests larger than 32 in number, or with a last request of 128 KiB, flush the plug earlier.
:::

## Buffered read: every function from folio to folio

| Step | ext4 (default path) | XFS (iomap) |
|---|---|---|
| 1. Miss | `filemap_get_pages()` → `page_cache_sync_ra()` → `read_pages()` | same |
| 2. Filesystem | `ext4_readahead()` → `ext4_mpage_readpages()` | `xfs_vm_readahead()` → `iomap_readahead()` |
| 3. Map | `ext4_map_blocks()` | `iomap_iter()` → `xfs_read_iomap_next()` |
| 4. Build bio | `bio_add_folio()` | `iomap_bio_read_folio_range()` |
| 5. Submit | `blk_crypto_submit_bio()` | `iomap_bio_submit_read()` |
| 6. Block, driver | `blk_mq_submit_bio()` → `->queue_rq()` | same |
| 7. Completion | `bio_endio()` → `mpage_end_io()` | `iomap_read_end_io()` |
| 8. Folio | `folio_end_read()` | `iomap_finish_folio_read()` → `folio_end_read()` |

::: notes
Step 7 in more detail: the interrupt handler calls blk_mq_complete_request(), blk-mq calls the driver's complete(), which calls blk_mq_end_request(); blk_update_request() then walks the bios of the request and calls bio_endio() on each. An error travels as blk_status_t in bio->bi_status. The folio is then unlocked without the uptodate flag; the reader wakes in filemap_read_folio() or filemap_update_page(), finds it not uptodate, and returns EIO, whatever the original status was. In iomap_finish_folio_read(), a folio that needs several bios keeps a counter, read_bytes_pending, and only the last completion unlocks it. With fs-verity, ext4 inserts a worker between steps 7 and 8. ext4 uses the XFS-like column only with the mount option buffered_iomap.
:::

## Writeback: the folio stays readable while it is written

| Step | ext4 (default path) | XFS (iomap) |
|---|---|---|
| 1. Start | `wb_workfn()` → `do_writepages()` | same |
| 2. Filesystem | `ext4_do_writepages()` | `iomap_writepages()` |
| 3. Allocate | `mpage_map_and_submit_extent()` | `->writeback_range()` |
| 4. Mark | `ext4_bio_write_folio()` | `iomap_writeback_folio()` |
| 5. Build, submit | `ext4_io_submit()` | `->writeback_submit()` |
| 6. Block, driver | `blk_mq_submit_bio()` → `->queue_rq()` | same |
| 7. Completion | `ext4_end_bio()` | `ioend_writeback_end_bio()` |
| 8. Folio | `folio_end_writeback()` | same |

::: notes
Step 4 calls folio_start_writeback(). The folio is locked from step 2 to step 4 only, then it is unlocked while the I/O runs; PG_writeback protects it from truncate and from reclaim. A new write to the same folio can proceed, unless the device needs stable pages, for example for a checksum: folio_wait_stable() then waits. Blocks allocated in step 3 may be in the unwritten state. The conversion needs a transaction, which an interrupt handler cannot start, so the completion moves to a worker: ext4_put_io_end_defer(), or xfs_end_bio() for XFS. An error is recorded with mapping_set_error(); the next fsync() of each open file reports it once, through file_check_and_advance_wb_err(). After completion the data may still be in the volatile cache of the device.
:::

## submit_bio() checks, throttles, and flattens recursion

1. `submit_bio()`: counts the I/O, sets the priority
2. `submit_bio_noacct()`: end of device, partition offset, supported operation
3. No write cache: removes `REQ_PREFLUSH` and `REQ_FUA`; an empty flush ends here
4. `blk_throtl_bio()`: cgroup `io.max` may hold the bio
5. `submit_bio_noacct_nocheck()`: trace point `block_bio_queue`
6. `__submit_bio()`: `blk_mq_submit_bio()`, or `->submit_bio()` of a bio-based driver

::: note
If a bio-based driver submits a bio inside its `->submit_bio()`, the new bio goes to `current->bio_list` and is handled after the return. A stack of ten devices does not use ten times the kernel stack.
:::

::: notes
Everything is in block/blk-core.c. Step 3 matters for performance analysis: on a device without a volatile cache, fsync() costs no flush at all at the driver, and a trace shows nothing. The list handling is __submit_bio_noacct(): bios for lower devices go first, then those for the same level, which keeps the order depth first and prevents deadlocks on the mempools. It has a consequence for driver authors: inside submit_bio(), never wait for a bio that you just submitted, because it has not started. fail_make_request and the newer per-disk error_injection debugfs file (Documentation/block/error-injection.rst) hook in here, before any driver.
:::

## blk_mq_submit_bio() turns a bio into a request

| Order | Function | Result |
|---|---|---|
| 1 | `bio_queue_enter()` | A reference on the queue; waits while it is frozen |
| 2 | `__bio_split_to_limits()` | First part fits the limits; the rest is submitted again |
| 3 | `blk_mq_attempt_bio_merge()` | Joined an existing request: done |
| 4 | `blk_mq_get_new_requests()` | A tag; may sleep until one is free |
| 5 | `blk_mq_bio_to_request()` | Sector, size, and bio are attached |
| 6 | `blk_insert_flush()` | Flush or FUA: the flush machinery takes over |
| 7 | `blk_add_rq_to_plug()` | The task has a plug: wait for more |
| 8 | insert, or `blk_mq_try_issue_directly()` | To the scheduler, or straight to `queue_rq()` |

::: notes
The function is in block/blk-mq.c. Step 1 is the counterpart of blk_mq_freeze_queue(): changing limits or removing a disk waits until all these references are gone. Step 2 allocates the new bio from the disk's bio_split pool and chains it. Between steps 3 and 4, rq_qos_throttle() may put the task to sleep: this is where writeback throttling (wbt), iolatency and iocost act. Step 4 has two kinds of tags. Without a scheduler, the request gets a driver tag at once. With a scheduler, it gets a scheduler tag, and the driver tag only at dispatch. Step 8 issues directly when there is no scheduler and the hardware queue is not busy: the submitter's own context then runs queue_rq().
:::

## Plugging and merging trade a little latency for fewer commands

```c
struct blk_plug plug;

blk_start_plug(&plug);          /* current->plug = &plug */
/* ... submit_bio() many times ... */
blk_finish_plug(&plug);         /* blk_mq_flush_plug_list() */
```

- **Plug merge:** `blk_attempt_plug_merge()` compares with the last request of this task, without a lock
- **Scheduler merge:** `blk_mq_sched_bio_merge()` looks at queued requests of the same queue
- The plug is flushed at the end, when the task sleeps, at 32 requests, or after a 128 KiB request
- A list of requests reaches the driver together: `queue_rqs()`, or `queue_rq()` with `bd->last`

::: notes
The constants are BLK_MAX_REQUEST_COUNT and BLK_PLUG_FLUSH_SIZE in block/blk.h; the count doubles when the plug holds requests of several queues. Merging needs adjacent sectors, the same operation and compatible flags, and a result within the limits: see blk_rq_merge_ok() in block/blk-merge.c. Flush and FUA writes are never merged. In a trace, a plug merge is the event block_bio_backmerge between block_plug and block_unplug. For the driver, the gain is not only the merge: one doorbell write for a batch avoids one MMIO access per command, and in a virtual machine one exit per command. Set /sys/block/<disk>/queue/nomerges to 2 to see the difference in a test.
:::

## blk-mq maps CPUs to hardware queues

![D07-3. Software queues, hardware queues, and tags for 8 CPUs and 4 hardware queues](../diagrams/svg/D07-3-blk-mq-mapping.svg)

::: notes
A software queue, struct blk_mq_ctx, exists per CPU and needs almost no locking. A hardware queue, struct blk_mq_hw_ctx, has a lock only for its dispatch list. The map is an array indexed by CPU, in struct blk_mq_queue_map. There can be three maps: default, read, and poll; NVMe uses them with the module parameters write_queues and poll_queues. Drivers with interrupt vectors implement map_queues so that the CPU that submits also receives the interrupt. Look at the result with ls /sys/block/<disk>/mq/ and cat cpu_list in each directory. With one hardware queue, as on eMMC or an SD card, all CPUs share one set of tags, and mq-deadline is the default scheduler if it is available (elevator_set_default() in block/elevator.c).
:::

## Dispatch takes one of three routes to queue_rq()

| Route | Condition | Context |
|---|---|---|
| Direct issue: `blk_mq_try_issue_directly()` | No scheduler, no plug, queue not busy | Submitting task |
| Plug list: `blk_mq_flush_plug_list()` | A plug, no scheduler | Task, at `blk_finish_plug()` |
| Queue run: `blk_mq_run_hw_queue()` → `blk_mq_sched_dispatch_requests()` | Scheduler, busy queue, or plug flushed by `schedule()` | Task, or `kblockd` worker |

A queue run takes, in this order: requests left in `hctx->dispatch`, then the scheduler or the software queues.

::: warning
`queue_rq()` runs inside an RCU read-side section and must not sleep. If your bus sleeps (I2C, SPI, SDIO), set `BLK_MQ_F_BLOCKING`: blk-mq then uses SRCU and a context that may sleep.
:::

::: notes
The macro blk_mq_run_dispatch_ops() in block/blk-mq.h chooses between rcu_read_lock() and srcu_read_lock(). It also makes quiesce work: blk_mq_quiesce_queue() sets a flag and waits for a grace period, after which no queue_rq() is running. Requests go to hctx->dispatch when the driver returned a resource error; they are served first and no scheduler sees them again. __blk_mq_sched_dispatch_requests() in block/blk-mq-sched.c has the order. After a completion, blk_mq_sched_restart() runs the queue again if somebody waits for a tag. Interrupts are enabled in queue_rq(), so a lock shared with the interrupt handler needs the irqsave form.
:::

## A request has three states, and one owner at a time

![D07-4. States of a request: rq->state, set by blk-mq functions that the driver calls](../diagrams/svg/D07-4-request-states.svg)

::: notes
The states are MQ_RQ_IDLE, MQ_RQ_IN_FLIGHT and MQ_RQ_COMPLETE in include/linux/blk-mq.h. IDLE has two meanings: free, or allocated but not yet given to the driver. blk_mq_start_request() arms the timeout and makes the tag visible to blk_mq_tag_to_rq(), so call it before the hardware can complete the command. A driver that calls blk_mq_end_request() directly, as ramblk could for an immediate completion, goes from IN_FLIGHT to IDLE without COMPLETE. blk-mq does not protect you against two completions of one tag: the second one would end a request that already belongs to another I/O. A driver with a late interrupt or an abort needs its own test; ramblk uses one atomic bit.
:::

## struct blk_mq_ops is the contract with the driver

| Method | Status | Context | Duty |
|---|---|---|---|
| `queue_rq` | **Required** | No sleep, unless `BLK_MQ_F_BLOCKING` | Start one request |
| `commit_rqs` | Required if you use `bd->last` | Same | Ring the doorbell |
| `queue_rqs` | Optional | Same | Take a list; leave what does not fit |
| `complete` | Required with `blk_mq_complete_request()` | Hard interrupt, softirq, or task | End the request |
| `timeout` | Default: wait again | `kblockd` worker | Abort, reset, or wait |
| `init_request` | Optional | Sleeps; once per tag | Allocate DMA memory |
| `init_hctx`, `map_queues` | Optional | Sleeps; at creation | Connect queues and CPUs |
| `poll` | Optional | Task; no interrupt | Look for completions |

::: notes
blk_mq_alloc_tag_set() refuses a set without queue_rq, and one with only one half of the get_budget and put_budget pair; SCSI uses budgets for limits that belong to the target, not to a queue. commit_rqs is the forgotten one: blk-mq passes last as false when more requests follow, but the next one may then fail to get a tag. Without commit_rqs, the commands already written to the ring stay invisible to the hardware until the next I/O, or until the timeout. If timeout is NULL, blk_mq_rq_timed_out() in block/blk-mq.c starts the timer again, for ever. init_request also runs for the flush request of each hardware queue, which is outside the tag range.
:::

## The return value of queue_rq() decides who acts next

| Return | Meaning | What blk-mq does |
|---|---|---|
| `BLK_STS_OK` | The driver owns the request | Nothing, until completion |
| `BLK_STS_DEV_RESOURCE` | Device full; a completion will free a slot | Keeps it in `hctx->dispatch`; retries after a completion |
| `BLK_STS_RESOURCE` | No memory, no DMA mapping | Same, and also retries after a delay |
| Any other status | Failed | `blk_mq_end_request(rq, status)` |

::: warning
Do not return `BLK_STS_DEV_RESOURCE` when no command is in flight: no completion would run the queue again, and the I/O would hang.
:::

- Return a resource error **before** you give the command to the hardware
- To retry later from another context: `blk_mq_requeue_request()`

::: notes
The switch is in blk_mq_dispatch_rq_list() and, for direct issue, in blk_mq_try_issue_directly(). The delay is BLK_MQ_RESOURCE_DELAY. The definition of both resource codes, with the reasoning, is a comment in include/linux/blk_types.h. After blk_mq_start_request(), a resource error is still allowed: __blk_mq_requeue_request() puts the state back to idle. A driver can also stop its queue with blk_mq_stop_hw_queue() and start it from the interrupt handler, as virtio-blk does when its ring is full. After BLK_STS_OK the request may already be complete, or even reused for another I/O: do not touch it after you have rung the doorbell.
:::

## DMA goes out from the submitter, completion comes back near it

:::: columns
::: column
**Submission**

- `blk_rq_map_sg()` fills a scatterlist: virtio-blk, SCSI, eMMC
- `blk_rq_dma_map_iter_start()` maps without a scatterlist: NVMe
- Then write the descriptor, and ring the doorbell
:::
::: column
**Completion**

- The interrupt handler finds the request by its tag
- `blk_mq_complete_request()` picks the CPU
- `->complete()` unmaps and calls `blk_mq_end_request()`
- Many at once: `blk_mq_end_request_batch()`
:::
::::

`blk_mq_complete_request()` completes here, or sends an IPI to the submitting CPU, or raises a softirq when there is only one hardware queue.

::: notes
The choice is in blk_mq_complete_request_remote(): same CPU or shared cache means here. The sysfs file rq_affinity changes the rule: 2 forces the submitting CPU, 0 switches it off. blk_mq_tag_to_rq() converts the tag from the hardware to a request; NVMe adds a generation counter to detect a wrong tag from the device. For polled I/O (IORING_SETUP_IOPOLL), no interrupt arrives: the task calls the poll method through bio_poll() and iocb_bio_iopoll(). The iterator API is in include/linux/blk-mq-dma.h; with an IOMMU it can join all segments into one address range. bi_end_io functions therefore run in hard interrupt, softirq or task context: write them for the strictest case.
:::

## Flush orders the past, FUA protects one write

![D07-5. A journal commit block with PREFLUSH and FUA, on a device with and without FUA support](../diagrams/mermaid/D07-5-flush-fua.mmd)

::: notes
REQ_PREFLUSH: every write completed before this bio was submitted is durable before the data of this bio is written. REQ_FUA: the data of this bio is durable at its completion. Neither says anything about writes still in flight: the submitter must wait for those first. blk_insert_flush() in block/blk-flush.c computes the steps, and blk_flush_complete_seq() goes from one to the next. One flush request per hardware queue, allocated in advance, serves all waiting bios: concurrent fsync() calls share flushes. The driver sees only simple requests, REQ_OP_FLUSH without data and REQ_OP_WRITE with or without REQ_FUA, never REQ_PREFLUSH. Bio-based drivers get the flags unchanged and must handle both.
:::

## fsync() is only as good as the flush in the driver

| Step of `fsync()` on ext4 | Function | Sent to the device |
|---|---|---|
| 1. Write the dirty folios, wait | `file_write_and_wait_range()` | Writes |
| 2. Commit the transaction | `jbd2_journal_commit_transaction()` | Journal writes |
| 3. Commit block | `journal_submit_commit_record()` | Write, `REQ_PREFLUSH` + `REQ_FUA` |
| 4. Nothing to commit, data only | `blkdev_issue_flush()` | Empty `REQ_PREFLUSH` |
| 5. Report old errors | `file_check_and_advance_wb_err()` | – |

The driver must

- set `BLK_FEAT_WRITE_CACHE` if **any** layer below can lose completed writes
- end `REQ_OP_FLUSH` only when earlier completed writes are durable

::: embedded
Test an eMMC or USB bridge with a real power cut; do not trust its data sheet.
:::

::: notes
The caller is ext4_sync_file() in fs/ext4/fsync.c. The preflush of step 3 also covers the file data of step 1, because the data writes have completed before. ext4_fsync_journal() asks jbd2_trans_will_send_data_barrier() whether a commit will send that flush; if not, step 4 does it. With the fast_commit feature, a small record replaces the full commit, again with both flags on its last block. XFS does the same with its log: xfs_file_fsync(), then xfs_log_force_inode(). A driver that forgets BLK_FEAT_WRITE_CACHE gives excellent fsync() numbers and lost files. Users can lie too: writing "write through" to queue/write_cache removes all flushes.
:::

## Discard, zeroing, zones, atomic writes: optional

| Service | Enabled by | Who uses it |
|---|---|---|
| Discard | `max_hw_discard_sectors` | `fstrim`, `mkfs` |
| Write zeroes | `max_write_zeroes_sectors` | `blkdiscard -z`, `mkfs` |
| Zoned | `BLK_FEAT_ZONED` | F2FS, Btrfs, XFS, zonefs |
| Atomic writes | `BLK_FEAT_ATOMIC_WRITES` | Databases, with `RWF_ATOMIC` |

::: warning
After a discard, the content is undefined unless the device promises more. Use write zeroes, not discard, when you need zeros.
:::

::: embedded
On eMMC and SD cards, a weekly `fstrim` usually costs less latency than the mount option `discard`.
:::

::: notes
Discard is a hint, so an error is not a data loss. blkdev_issue_zeroout() in block/blk-lib.c tries write zeroes and falls back to ordinary writes of the zero page. For zoned devices, the block layer orders writes per zone with zone write plugging (block/blk-zoned.c), so a driver may use many queues. Atomic writes promise that a write is stored completely or not at all after a power loss, for a size between atomic_write_unit_min_bytes and atomic_write_unit_max_bytes in sysfs; such a bio is never split. ramblk supports the first two services; both write zeros in memory. The embedded advice is a rule of thumb: measure with your card.
:::

## Errors travel up as blk_status_t, and end as an errno

| Status | errno | Typical cause |
|---|---|---|
| `BLK_STS_IOERR` | `EIO` | Everything without a better code |
| `BLK_STS_MEDIUM` | `ENODATA` | Unreadable sector |
| `BLK_STS_TIMEOUT` | `ETIMEDOUT` | The device did not answer |
| `BLK_STS_NOTSUPP` | `EOPNOTSUPP` | Operation or flag not supported |
| `BLK_STS_NOSPC` | `ENOSPC` | Thin pool is full |
| `BLK_STS_OFFLINE` | `ENODEV` | Device removed |

- The block layer does **not** retry: SCSI, NVMe, and MMC do it in their drivers
- Default timeout: 30 s, if `tag_set.timeout` is 0
- `->timeout()` returns `BLK_EH_DONE` or `BLK_EH_RESET_TIMER`

::: notes
The table blk_errors in block/blk-core.c converts in both directions. Direct I/O returns the converted code; buffered reads always return EIO. blk_mq_timeout_work() scans the tags of the queue, waits until all submissions in progress have ended, then calls the timeout method for each expired request. So a request that times out is never still inside queue_rq(). The race that remains is between the completion and the timeout. BLK_EH_DONE means "completed, or somebody will complete it"; it does not complete the request for you. During recovery, a real driver quiesces its queues, resets the hardware, and then requeues or fails what was in flight, with blk_mq_tagset_busy_iter().
:::

## Stacked devices pass bios, the lowest one has requests

![D07-6. ext4 on dm-crypt on LVM on NVMe, down and up](../diagrams/svg/D07-6-stacked-devices.svg)

::: notes
Read the right column from the bottom. dm_submit_bio() in drivers/md/dm.c clones the bio for each target it touches and calls the target's map function: linear_map() changes two fields and returns; crypt_map() keeps the bio and returns DM_MAPIO_SUBMITTED, because encryption needs a worker or at least new pages. Limits stack as well: blk_stack_limits() takes the strictest value of each field, and the write cache and FUA features are inherited. An empty flush is sent to every device below by __send_empty_flush(). The loop driver is different: it is a blk-mq driver whose device is a file, so the I/O enters a second filesystem from a worker thread. ublk sends each request to a user-space server through io_uring.
:::

## The block device is also a file, with an owner

:::: columns
::: column
**As a file**

- `/dev/nvme0n1` opens an inode of the internal `bdev` filesystem
- Its page cache is the **buffer cache**: `sb_bread()` uses the same folios
- Tables: `def_blk_fops`, `def_blk_aops` in `block/fops.c`
:::
::: column
**As a claimed device**

- A mount opens it with a **holder**: the superblock
- A second exclusive open fails with `EBUSY`: `mkfs`, another filesystem, LVM
- `blk_holder_ops`: the device tells its holder to sync, freeze, or shut down
:::
::::

::: warning
A plain `dd of=/dev/sda1` on a mounted filesystem still works by default: `CONFIG_BLK_DEV_WRITE_MOUNTED` is `y`.
:::

::: notes
The pseudo filesystem is in block/bdev.c; struct bdev_inode joins the block_device and its inode. Because the buffer cache and the page cache of files are separate, a program that reads /dev/sda1 may see old file data: the filesystem writes data with bios that bypass the cache of the device. bd_prepare_to_claim() implements the exclusive claim, for a partition and for the whole disk. The holder operations of filesystems are fs_holder_ops in fs/super.c. When the last user closes the device, blkdev_flush_mapping() writes and drops its cache. With CONFIG_BLK_DEV_WRITE_MOUNTED disabled, or the boot parameter bdev_allow_write_mounted=0, a write open of a mounted device fails.
:::

## Real drivers follow the same pattern

| Driver | Hardware queues | Doorbell in | Notable |
|---|---|---|---|
| NVMe (`drivers/nvme/host/pci.c`) | Up to one per CPU | `nvme_commit_rqs()` | `queue_rqs`, polling, batch completion |
| virtio-blk (`drivers/block/virtio_blk.c`) | Set by the host | `virtio_commit_rqs()` | A doorbell is an exit to the host |
| SCSI, UFS, SATA (`drivers/scsi/scsi_lib.c`) | 1 or more | `scsi_commit_rqs()` | Budgets, error handler thread |
| eMMC, SD (`drivers/mmc/core/queue.c`) | 1 | None | Blocking, retries in the driver |
| loop (`drivers/block/loop.c`) | 1 | None | Device is a file |
| ublk (`drivers/block/ublk_drv.c`) | Chosen by the server | io_uring command | Driver in user space |

::: notes
Compare the tables: grep for "struct blk_mq_ops" in drivers/. The smallest real one is loop, with queue_rq and complete only. nvme_queue_rq() is worth reading in class: check the queue, prepare the command and its DMA mapping, copy it into the ring under a spinlock, and write the doorbell if bd->last is true. mmc_mq_queue_rq() shows the opposite world: one command at a time without command queuing, a card that may need seconds, and recovery with a reset of the bus. drivers/block/null_blk is the driver for measuring the block layer itself, and brd is a bio-based RAM disk without requests; ramblk stands between the two, and is made to be read.
:::

## ramblk: prepare each request, ring one doorbell

<!-- include: src/08-ramblk-kernel/ramblk.c:367-381 lang=c -->

- `queue_rq()` calls `blk_mq_start_request()`, then adds the request to a ring
- `ramblk_ring_doorbell()` executes the whole ring: `memcpy()`, then complete or start a timer
- `latency_us` = 0 completes at once; otherwise an `hrtimer` plays the interrupt

::: notes
The full file is src/08-ramblk-kernel/ramblk.c. Follow ramblk_init(): buffers, workqueue, tag set, limits, disk, add_disk(). The disk is live as soon as add_disk() runs, since it reads the partition table, so everything must be ready before. ramblk_exit() goes in the opposite order, and del_gendisk() waits for the requests in flight. The data buffer is allocated at load time: the write path must not allocate memory, because it runs when the kernel tries to free some. Remove commit_rqs as an experiment, and load with hw_queues=1, queue_depth=4, a latency, and mq-deadline: in our VM, fio then failed with "Connection timed out". With the scheduler none, the same test passed, so the bug hides easily.
:::

## ramblk: exactly one completion, even when the device is late

<!-- include: src/08-ramblk-kernel/ramblk.c:247-260 lang=c -->

The volatile cache (`wcache=1`) is a second buffer and a bitmap of dirty sectors:

- Write: change `data`, set the bits · FUA: also copy to `media` · Flush: copy all dirty sectors
- `echo 0 > power`: copy `media` back over the dirty sectors, then fail all I/O

::: notes
Both the timer function and the timeout handler try to set RAMBLK_CMD_DONE, and the winner completes the request. The loser must not touch it again. hrtimer_cancel() waits for a running timer function, so nothing of the old command remains when the tag is reused. A flush runs in a workqueue with WQ_MEM_RECLAIM and takes a mutex. The mutex is needed for correctness: a second flush finds clean bits while the first one is still copying, and must not report success before the copy ends. The bits are set in the same critical section as the data. Write "1" to the debugfs file drop to lose one command and see the timeout; "power" is the tool for the crash test of the lab.
:::

## Lab 07: build ramblk, put ext4 on it, and cut the power

```sh
make -C src/08-ramblk-kernel
insmod src/08-ramblk-kernel/ramblk.ko size_mb=256 wcache=1
cat /sys/block/ramblk0/queue/{write_cache,fua,scheduler}
mkfs.ext4 -q /dev/ramblk0 && mount /dev/ramblk0 /mnt/ramblk
fio --name=v --directory=/mnt/ramblk --size=64M --rw=randwrite --bs=4k \
    --ioengine=io_uring --iodepth=16 --direct=1 --verify=crc32c
cat /sys/kernel/debug/ramblk0/stats
echo 0 > /sys/kernel/debug/ramblk0/power     # cut
```

1. Count the flushes of one `fsync()`, with `fua=1` and with `fua=0`
2. Complete `start/crash.sh`: which file survives the power cut?
3. Lose one command with `drop`, and find the error in `dmesg`

::: notes
Allow 45 minutes, in the lab VM only. The debug kernel has KASAN and lockdep, so do not compare its speed with anything. check.sh runs all steps on the solution. Ask for a prediction before each count: on a new file, an fsync() needs one journal commit, thus a preflush and a FUA write. In the lab VM, we counted one flush and one FUA write with fua=1, and two flushes with fua=0. Then let ramblk_flush_work() complete without the copy, and run the crash test again: in our run, ext4 refused to mount ("Structure needs cleaning"). Before the cut, nothing had shown the fault.
:::

## Key takeaways

- The folio is locked during a read, and marked "writeback" during a write; `bi_end_io` ends both
- `submit_bio()` splits, merges, and may sleep; `queue_rq()` must not sleep by default
- `queue_limits` describes the device once, and the block layer enforces it
- `bd->last` needs `commit_rqs()`
- A request must be completed exactly once: the driver decides the race with the timeout
- `BLK_FEAT_WRITE_CACHE` and a correct flush make `fsync()` true

::: notes
If the group remembers one picture, it should be D07-2 with two additions: who sleeps where, and in which context the way back runs. The table slides for reads and writeback are reference material for tracing: module 15 uses the same function names as probe points, and src/11-tracing has the scripts. Module 13 returns to plugging, polling and queue depth as optimizations, and module 14 opens the box called scheduler between blk_mq_submit_bio() and queue_rq(). Module 18 mounts tinyfs on ramblk and uses its power cut as a test.
:::

## Quiz

1. Which function unlocks a folio after a buffered read, and in which context can it run?
2. A device has no volatile cache. What does the driver see when a program calls `fsync()`?
3. `queue_rq()` returns `BLK_STS_DEV_RESOURCE` while the device is idle. What happens?
4. Why does a driver that tests `bd->last` need `commit_rqs()`?
5. Two `fsync()` calls run at the same time. How many flushes does the device get?

::: notes
1. folio_end_read(), called by the bi_end_io function: hard interrupt, softirq or task context. 2. Only the data and journal writes: submit_bio_noacct() removes REQ_PREFLUSH and REQ_FUA and ends an empty flush. 3. The request waits in hctx->dispatch for a completion that never comes: the I/O hangs until something else runs the queue. Return BLK_STS_RESOURCE in that case. 4. blk-mq may announce more requests and then fail to deliver them, for example without a free tag; commit_rqs() makes the device start what it already has. 5. One or two, or more: the flush machinery keeps one flush in flight per hardware queue and joins all waiters into the next one.
:::
