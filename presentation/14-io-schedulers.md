---
module: 14
title: I/O schedulers
part: IV
minutes: 135
slides: 30
labs: lab14
kernel: 7.4
---

## A scheduler decides which request the device sees next

By the end of this module, you can:

- Say what a scheduler can improve, and what it cannot
- Describe `none`, `mq-deadline`, `kyber`, and `bfq`: algorithm, data structures, tunables, limits
- Select and configure a scheduler for a device, and keep the choice after a reboot
- Observe its decisions in debugfs and with tracepoints
- Prove the choice with a latency percentile, not with an opinion

::: notes
The code is in block/: elevator.c for the framework, blk-mq-sched.c for the calls from blk-mq, then mq-deadline.c, kyber-iosched.c, and the three bfq files. "Elevator" is the historical name of a scheduler, from the disk arm that moves in one direction like a lift. The kernel still uses both names.
:::

## A scheduler has four jobs, and each one can cost more than it gives

| Job | Helps when | Costs |
|---|---|---|
| Order by sector | A seek is expensive: hard disk | Sorting, a lock for the queue |
| Merge neighbors | The device handles large requests better | A lookup for each bio |
| Limit one class of I/O | Deep writes hide in the device and delay reads | Throughput: a shorter device queue |
| Share between processes | Several users compete for a slow device | Idle time, more CPU per request |

A scheduler only controls requests that **wait in the kernel**. When the device accepts everything at once, nothing waits, and nothing can be reordered.

::: notes
This is why a deep device queue weakens every scheduler. After queue_rq(), the order belongs to the device firmware. To keep control, a scheduler must hold requests back: kyber does it with tokens, bfq with one queue in service at a time, mq-deadline only with the depth limit of asynchronous requests. The third job explains why a scheduler can also help a fast SSD: its internal queue fills with writes, and the read arrives behind them.
:::

## The four old schedulers left with the single-queue block layer

| Scheduler | Idea | Today |
|---|---|---|
| `noop` | FIFO with merging | `none`, without a queue of its own |
| `anticipatory` | Wait briefly for the next near read | Removed before the others; the idea lives in `bfq` |
| `deadline` | Sorted, with an expiry time | `mq-deadline` |
| `cfq` | Time slices for each process | `bfq` has the same goals |

::: older
Linux 5.0 removed the legacy request path with `noop`, `deadline`, and `cfq`. Advice about `slice_sync`, `group_idle`, or `elevator=noop` is for older kernels.
:::

::: notes
In 7.4, the elevator= boot parameter only prints a warning: elevator_setup() in block/elevator.c. The name "deadline" is still accepted because mq-deadline declares it as an alias (elevator_alias). ionice worked with cfq; it does not work with every scheduler of today, as a later slide shows. Dates of removal come from the kernel history, not from the 7.4 tree.
:::

## The framework is one operation table and one private structure

![D14-6. A queue points to its elevator, which points to a type and to private data](../diagrams/graphviz/D14-6-elevator-objects.dot)

::: notes
struct elevator_type and struct elevator_mq_ops are in block/elevator.h, a private header: a scheduler is built inside the kernel tree. elv_register() refuses a type without insert_requests, dispatch_request, and finish_request. With none, q->elevator is NULL. elevator_tags holds the scheduler tags of each hardware queue; 7.4 allocates them before it freezes the queue. icq_size asks for per-process data in the I/O context: only bfq uses it. The hash finds a back merge from the end sector of a request.
:::

## A scheduler adds a stop before the driver

![D14-1. The life of a request with a scheduler and with none](../diagrams/mermaid/D14-1-request-life.mmd)

::: notes
Functions: blk_mq_submit_bio(), blk_mq_insert_request(), blk_mq_sched_dispatch_requests(), and blk_mq_dispatch_rq_list(). The plug exists in both cases: a request can wait in the task's plug before it reaches the scheduler. Flush and passthrough requests bypass the scheduler and go to the hctx dispatch list. Without a scheduler, blk_mq_try_issue_directly() or the queue_rqs() batch calls the driver from the submitting task: no list, no lock, no second tag.
:::

## With a scheduler, a request holds two kinds of tag

- **Scheduler tag**: one for each request in the kernel. `nr_requests` sets the number.
- **Driver tag**: one for each request in the device. The driver sets the number.
- The difference is the set of requests that the scheduler can order

| Setting | With `none` | With a scheduler |
|---|---|---|
| `nr_requests` | Depth of the device queue | 2 × min(device depth, 128) by default |
| `async_depth` | Always `nr_requests` | Limit for everything except reads |

::: notes
blk_mq_default_nr_requests() computes the default; the maximum is MAX_SCHED_RQ, 2048. async_depth is new as a queue attribute (its ABI entry is dated August 2025); older kernels had it as a scheduler attribute under iosched/. Each limit_depth() method applies it: __blk_mq_alloc_requests() calls the method before it takes the tag, so a writer sleeps in tag allocation while a reader still finds a free tag. Every read counts as synchronous for this limit, even readahead: see op_is_sync() and blk_mq_is_sync_read().
:::

## Dispatch asks the scheduler until the driver has no tag left

```c
/* block/blk-mq-sched.c: __blk_mq_do_dispatch_sched(), shortened */
do {
	if (e->type->ops.has_work && !e->type->ops.has_work(hctx))
		break;
	/* ... */
	budget_token = blk_mq_get_dispatch_budget(q);
	/* ... */
	rq = e->type->ops.dispatch_request(hctx);
	if (!rq) {
		blk_mq_put_dispatch_budget(q, budget_token);
		/* ... */
		break;
	}
	/* ... */
	list_add_tail(&rq->queuelist, &rq_list);
	count++;
	if (!blk_mq_get_driver_tag(rq))
		break;
} while (count < max_dispatch);
```

::: notes
Requests left on hctx->dispatch by an earlier failure go first: they were already chosen. max_dispatch is 1 when the device recently refused requests (hctx->dispatch_busy, a moving average), else nr_requests. The driver tag is taken one request at a time so that the scheduler decides as late as possible. The budget is a SCSI notion: the queue depth of one logical unit. mq-deadline and bfq set QUEUE_FLAG_SQ_SCHED: the whole device has one dispatch context.
:::

## The default is mq-deadline for one queue, none for several

- `elevator_set_default()`: `mq-deadline` with one hardware queue or shared tags, else `none`
- Drivers can opt out: loop, ublk, and similar use `BLK_MQ_F_NO_SCHED_BY_DEFAULT`
- Distributions override the default with a udev rule, so read the attribute

```sh
cat /sys/block/sda/queue/scheduler        # the active one is in brackets
echo bfq > /sys/block/sda/queue/scheduler
# /etc/udev/rules.d/60-iosched.rules
ACTION=="add|change", KERNEL=="sd[a-z]", ATTR{queue/rotational}=="1", ATTR{queue/scheduler}="bfq"
```

::: embedded
On a product without udev, write the attribute in the init script. Set `CONFIG_IOSCHED_BFQ=y`: it is off by default, and a module must exist in the root file system.
:::

::: notes
Neither Kconfig nor the command line selects a default scheduler in 7.4. elv_iosched_store() first loads the module "NAME-iosched", then elevator_change() allocates tags and data, freezes the queue, switches under q->elevator_lock, and unfreezes. A switch is safe under load but stops the queue for a moment. It returns EBUSY when another switch or a change of hardware queues runs. Tunables return to their defaults at each switch. A device tree has no property for the scheduler.
:::

## none: the request goes straight to the driver

- **Role**: remove the kernel from the decision; trust the device
- **Algorithm**: merge in the plug, take a driver tag, call the driver. Per-CPU software queues are used only when the driver is busy.
- **Structures**: `struct blk_mq_ctx`, one list per CPU and queue type
- **Tunables**: none of its own; `nr_requests`, `nomerges`, and `rq_affinity` still apply
- **Usage**: NVMe, fast virtual disks, loop and ublk devices
- **Limits**: no order, no priority, no fairness. A deep writer fills the device queue, and a reader waits behind it.

::: notes
When the driver is busy, blk_mq_do_dispatch_ctx() takes one request from each software queue in turn, so CPUs share the device fairly, but processes do not. Merging still works: first the plug, then the last few requests of the software queue (blk_bio_list_merge() checks eight). none is not "no waiting": when all driver tags are used, the submitter sleeps in blk_mq_get_tag(). A task that arrives at the right moment takes a freed tag before the sleepers, so the median of a reader can stay low while its tail grows.
:::

## mq-deadline keeps every request in two orders

![D14-2. mq-deadline: a sorted tree and a FIFO for each direction, in each priority class](../diagrams/svg/D14-2-mq-deadline.svg)

::: notes
struct deadline_data holds one spinlock, the batching and starved counters, last_dir, and three struct dd_per_prio. Each of these has two red-black trees sorted by sector (sort_list), two FIFO lists (fifo_list), and the last dispatched position (latest_pos). dd_insert_request() adds the request to both and sets fifo_time to now plus the expiry time. Completion statistics are per class, because the class above blocks the class below until its requests complete.
:::

## mq-deadline runs batches in sector order, and checks expiry between them

```c
/* block/mq-deadline.c: __dd_dispatch_request(), shortened */
rq = deadline_next_request(per_prio, dd->last_dir);
if (rq && dd->batching < dd->fifo_batch) {
	data_dir = rq_data_dir(rq);
	goto dispatch_request;                  /* continue the batch */
}
if (!list_empty(&per_prio->fifo_list[DD_READ])) {
	if (deadline_fifo_request(per_prio, DD_WRITE) &&
	    (dd->starved++ >= dd->writes_starved))
		goto dispatch_writes;           /* writes waited enough */
	data_dir = DD_READ;
	goto dispatch_find_request;
}
/* ... dispatch_find_request: */
next_rq = deadline_next_request(per_prio, data_dir);
if (deadline_check_fifo(per_prio, data_dir) || !next_rq)
	rq = deadline_fifo_request(per_prio, data_dir);  /* the oldest */
```

::: notes
The deadline is soft. It is checked only when a new batch starts, so an expired request can wait for a full batch, and for the requests that the device already holds. The expiry selects the starting point of a batch, not a single request: the batch then continues in sector order from there. With fifo_batch=1 every request is a new decision: latency improves, and a hard disk loses throughput. dd_dispatch_request() calls this function for each class in order.
:::

## mq-deadline: few tunables, and one lock for the whole device

| Tunable (`iosched/`) | Default | Effect of a larger value |
|---|---|---|
| `read_expire`, `write_expire` | 500 ms, 5000 ms | Longer sorted runs, later rescue |
| `fifo_batch` | 16 | More throughput on a disk, more latency |
| `writes_starved` | 2 | More read batches before a write batch |
| `front_merges` | 1 | 0 skips a lookup that rarely succeeds |
| `prio_aging_expire` | 10000 ms | Lower classes can wait longer |

- **Usage**: SATA disk and SSD, eMMC, any single-queue device
- **Limits**: no fairness between processes; only the priority *class* counts; one lock limits the request rate

::: notes
Classes are strict: dd_dispatch_request() does not serve best effort while real-time requests are queued or in the device. dd_dispatch_prio_aged_requests() rescues requests older than prio_aging_expire. async_depth equals nr_requests by default, so asynchronous writes can take every scheduler tag until you lower it. Zoned devices no longer need this scheduler for write order: zone write plugging in block/blk-zoned.c does that work below any scheduler.
:::

## kyber limits what enters the device instead of sorting

![D14-3. kyber: four domains, a pool of tokens for each, and a feedback loop](../diagrams/svg/D14-3-kyber-domains.svg)

::: notes
struct kyber_queue_data is per device: one sbitmap_queue of tokens per domain, the latency histograms, the timer. struct kyber_hctx_data is per hardware queue: one list per domain, and one kyber_ctx_queue per software queue with its own lock. kyber_dispatch_request() serves the domains in turn, up to the batch size: 16 reads, 8 writes, 1 discard, 1 other. The domain OTHER holds flushes and everything that is not a read, a write, or a discard. There is no global lock in the fast path.
:::

## kyber changes the pools from measured percentiles

1. Each completion adds two samples: total latency, and latency in the device. Each histogram has 8 buckets of a quarter of the target.
2. A timer sums the histograms of all CPUs. A percentile needs 500 samples or one second.
3. If the p90 of the *device* latency of any domain misses its target, the device is congested.
4. During congestion, domains with a good p99 lose tokens. In every case, domains with a bad p99 gain tokens.

New depth = depth × (p99 bucket + 1) / 4, between 1 and the maximum of the domain.

::: notes
kyber_timer_fn() implements steps 2 to 4, kyber_resize_domain() the last one. Buckets 0 to 3 are good, 4 to 7 are bad: a p99 in bucket 1 halves the pool, a p99 in bucket 7 doubles it. A pool never falls below one token. The sacrifice goes to the domain that has latency to spare: when reads miss 2 ms and writes are far below 10 ms, writes lose tokens. The tracepoint kyber_adjust prints every change.
:::

## kyber: two targets to set, and nothing for fairness

| Tunable | Default | Meaning |
|---|---|---|
| `iosched/read_lat_nsec` | 2,000,000 (2 ms) | Target for reads |
| `iosched/write_lat_nsec` | 10,000,000 (10 ms) | Target for writes |
| `async_depth` (queue attribute) | 75% of `nr_requests` | Scheduler tags for writes and async I/O |

- **Usage**: fast multi-queue device whose reads suffer from its own writes
- **Limits**: no sorting, so not for a hard disk; ignores I/O priority and cgroups; one bad target makes it useless; needs a steady flow of samples

::: warning
A target that the device cannot reach means permanent congestion. Measure the read latency without load first, then set the target above it.
:::

::: notes
The discard target, 5 seconds, has no attribute. On a device where a read takes 4 ms alone, the default target of 2 ms is always missed: kyber sees congestion forever and pushes the good domains to a depth of one. That is the common mistake on SD cards and hard disks. The latency targets are not limits for single requests: kyber never cancels or reorders a request because it is late.
:::

## bfq gives each process a queue, a weight, and a budget

![D14-4. bfq: budgets and the order of service for three processes](../diagrams/svg/D14-4-bfq-service.svg)

::: notes
struct bfq_queue holds the requests of one process and direction, sorted by sector; the asynchronous writes of the same priority share one queue. struct bfq_entity holds start, finish, budget, service, and weight, for a queue or for a cgroup. struct bfq_service_tree has an active tree ordered by finish time, and there is one for each priority class. The figure is a simplified computation: constant budgets, always backlogged queues, and no weight raising. The algorithm is B-WF2Q+, in block/bfq-wf2q.c; selection costs O(log N).
:::

## bfq serves one queue at a time, until one of four things happens

| The queue in service... | Expiration reason | Next budget |
|---|---|---|
| used its budget | `BFQQE_BUDGET_EXHAUSTED` | × 4, up to the maximum |
| took more than `timeout_sync` | `BFQQE_BUDGET_TIMEOUT` | × 2, up to the maximum |
| stayed empty during the idle time | `BFQQE_TOO_IDLE` | Smaller, or × 2 if requests are in flight |
| has no request and is not worth waiting for | `BFQQE_NO_MORE_REQUESTS` | What it used |

- The maximum budget is what the device can transfer during `timeout_sync` at its measured peak rate
- A slow queue is charged for its **time**, not for its sectors: random I/O cannot steal the disk

::: notes
bfq_select_queue() decides, __bfq_bfqq_recalc_budget() computes the next budget, and bfq_bfqq_charge_time() applies the time charge. A fifth reason, BFQQE_PREEMPTED, exists: a queue with a higher class or weight became busy. A large budget is not a privilege. The finish time grows with it, so the queue waits longer for its turn, then gets a longer sequential run. That is how bfq keeps throughput and proportional shares at the same time.
:::

## bfq waits on purpose, and raises the weight of interactive processes

**Device idling.** When the queue in service is empty, `bfq` can wait `slice_idle` (8 ms) for its next read: a synchronous reader sends one request at a time. Meanwhile it can *inject* requests of other queues.

**Weight raising** (`low_latency=1`)

- Interactive: a queue that was idle long enough gets weight × 30 for a limited time (3 to 25 s)
- Soft real time: a queue with a low, regular rate gets a further factor of 100
- A burst of new queues, such as a parallel build, gets no raising

::: notes
bfq_better_to_idle() decides about the wait; the timer is an hrtimer, bfq_idle_slice_timer(). For random I/O in a symmetric scenario the wait is cut to 2 ms (BFQ_MIN_TT). The interactive period depends on the measured speed of the device, bfq_wr_duration(); it ends early after a fixed amount of service. Raising applies only to queues with the default weight: a weight that you set is respected. This makes a desktop respond during a copy, and it makes a benchmark with short runs measure the raising, not the steady state.
:::

## bfq has the most tunables, and three of them matter

| Tunable (`iosched/`) | Default | Use |
|---|---|---|
| `low_latency` | 1 | 0 for a server: exact shares, no heuristic |
| `slice_idle`, `slice_idle_us` | 8 ms | 0 on an SSD or RAID: no waiting, weaker shares |
| `timeout_sync` | 125 ms | Longest service of one queue; it also sizes budgets |
| `strict_guarantees` | 0 | 1: one request in the device at a time. Slow, exact. |
| `max_budget` | 0 (automatic) | Fixed maximum, in sectors |
| `fifo_expire_sync`, `fifo_expire_async` | 125, 250 ms | Age rescue *inside* a queue |
| `back_seek_max`, `back_seek_penalty` | 16384 KiB, 2 | Accept a small backward seek |

::: notes
Defaults are in block/bfq-iosched.c, and the attributes in bfq_attrs. timeout_sync is HZ/8 jiffies, so the value shown depends on HZ: 124 with HZ=250. async_depth is 75% of nr_requests; bfq derives smaller limits for asynchronous I/O and during weight raising (bfq_depth_updated()). Setting strict_guarantees also forces slice_idle to at least 8 ms.
:::

## bfq is for slow devices with several users

- **Usage**: hard disk, SD card, eMMC, USB storage; desktops; cgroups that share a slow disk
- **Cgroups**: `io.bfq.weight`, 1 to 1000, default 100. Groups and queues form one tree of entities.
- **Priorities**: class *and* level. Weight = (8 − level) × 10

**Limits**

- One lock and a long decision for each request: the request rate is limited by the CPU
- Idling wastes a device with a deep internal queue
- Heuristics: the same test can give two results after a change of its start order
- It disables writeback throttling (`wbt`) while it is active

::: notes
Classes are strict, except that the idle class gets a small share so that it does not starve. bfq merges the queues of processes that cooperate on the same area, such as the vCPU threads of a virtual machine. io.weight belongs to the io.cost controller, not to bfq: writing io.weight has no effect on bfq shares. bfq_init_queue() sets QUEUE_FLAG_DISABLE_WBT_DEF, and the exit path enables wbt again.
:::

## Four schedulers, one table

| | `none` | `mq-deadline` | `kyber` | `bfq` |
|---|---|---|---|---|
| Unit of decision | None | Direction and class | Domain | Process or cgroup |
| Order | Arrival | Sector, with expiry | Arrival in a domain | Sector in a queue |
| Holds back | Nothing | `async_depth` | Tokens | One queue in service |
| Priority class / level | No / no | Yes / no | No / no | Yes / yes |
| Cgroup weight | No | No | No | Yes |
| Shared lock | No | Per device | Per CPU and queue | Per device |
| Best on | Fast NVMe | SATA, eMMC | Fast, mixed load | Slow, many users |

::: notes
Read the row "holds back" first: it says how each scheduler keeps something to decide. "No" for none and kyber in the priority row means that the scheduler ignores it; the device can still receive the priority, for example a SATA disk with NCQ priority enabled. The cgroup controllers io.max, io.latency, and io.cost work above the scheduler, so they are available with all four.
:::

## A minimal scheduler needs three methods and a list

```c
/* block/elevator.c: elv_register(), shortened */
/* finish request is mandatory */
if (WARN_ON_ONCE(!e->ops.finish_request))
	return -EINVAL;
/* insert_requests and dispatch_request are mandatory */
if (WARN_ON_ONCE(!e->ops.insert_requests || !e->ops.dispatch_request))
	return -EINVAL;
```

| Method | What a FIFO scheduler does |
|---|---|
| `init_sched`, `exit_sched` | Allocate and free a list and a lock |
| `insert_requests` | Append to the list, under the lock |
| `dispatch_request` | Remove the first request, or return NULL |
| `has_work` | Report whether the list is empty |
| `finish_request` | Free per-request data: an empty function here |

::: notes
Read kyber_sched or mq_deadline in the source as a template: struct elevator_type, elv_register() in the init function, MODULE_ALIAS("NAME-iosched") so that a write to the attribute loads the module. elevator.h is in block/, not in include/linux/: build such a module inside the kernel tree. A request that dispatch_request() returns must leave every structure of the scheduler. The table describes a design; this course does not ship or test such a module.
:::

## Priorities, cgroups, and wbt act at different places

| Mechanism | Acts | With which scheduler |
|---|---|---|
| `ionice`, `ioprio_set()` | In the scheduler | `bfq`; `mq-deadline` for the class only |
| `io.prio.class` | Changes the priority of each bio | Same |
| `io.max`, `io.latency`, `io.cost` | Before the request exists | All |
| `wbt_lat_usec` | Before the tag, for writeback | All; off by default with `bfq` |

::: warning
`ionice` does not reach buffered writes. The flusher thread sends them later, with its own priority. Use `io.prio.class` or `io.max` on the cgroup.
:::

::: notes
bio_set_ioprio() in block/blk-core.c takes the priority of the submitting task, then blkcg_set_ioprio() applies the cgroup policy. A task without an I/O priority gets one from its nice value. rq_qos_throttle() runs wbt, io.latency, and io.cost before the tag allocation. io.prio.class exists only with CONFIG_BLK_CGROUP_IOPRIO. Real-time I/O priority needs CAP_SYS_ADMIN or CAP_SYS_NICE. One more limit: the wait for a scheduler tag ignores the priority. With a small nr_requests, most requests wait there, and the scheduler sees too few of them to choose: the campaign part priority-deep shows it.
:::

## debugfs shows the queues, tracepoints show the decisions

```sh
D=/sys/kernel/debug/block/sda
grep . $D/sched/{batching,starved,queued,owned_by_driver}      # mq-deadline
cat $D/sched/read1_fifo_list                                   # best-effort reads that wait
grep . $D/sched/*_tokens                                       # kyber
cat $D/hctx0/{dispatch_busy,sched_tags,tags}
trace-cmd record -e kyber sleep 10
bpftrace -e 't:block:block_rq_insert { @t[args.dev, args.sector] = nsecs; }
  t:block:block_rq_issue /@t[args.dev, args.sector]/ {
    @wait_us = hist((nsecs - @t[args.dev, args.sector]) / 1000);
    delete(@t[args.dev, args.sector]); }'
```

- **insert to issue** = time in the scheduler. **issue to complete** = time in the device.

::: notes
bfq has no sched/ attributes; its bfq_log messages appear in blktrace. The event block_rq_tag_wait, new in recent kernels, says that a submitter waits, and for which kind of tag. Lab 14 runs the commands of this slide in the lab VM. If the insert to issue time is near zero, the scheduler has nothing to decide, and a different scheduler cannot help. biolatency -Q from bcc prints the same split.
:::

## Start from the device and the goal, then measure

![D14-5. A starting point: the measurement of the next slides decides](../diagrams/graphviz/D14-5-selection.dot)

::: notes
Read the tree as a list of hypotheses. A hard disk with one user: mq-deadline. A hard disk or an SD card with several users: bfq. A fast NVMe device: none. A fast device with a latency problem caused by writes: try kyber and mq-deadline with a lower async_depth, and compare with wbt or io.latency. For per-process or per-cgroup guarantees on a fast device, a cgroup controller costs less than bfq. Three questions belong with every choice: which percentile, for which process, under which load?
:::

## Six common errors with schedulers

- **Stacked devices**: a scheduler acts on requests. A device-mapper or MD device that passes bios has none: configure the physical disks.
- **Scheduling twice**: in a guest, `none` is often right. The host sees all guests; the guest sees only itself.
- **Buffered-write test**: the page cache absorbs the writes. The scheduler sees only the flusher.
- **Too few tags**: when `nr_requests` is small, requests wait *before* the scheduler, in no useful order
- **`cfq` guides**: the tunables no longer exist, and `ionice` can do nothing
- **Average latency**: `bfq` and `kyber` change the p99. The average can become worse.

::: notes
Request-based device mapper (some multipath setups) is an exception to the first point: it has requests. The second point depends on the host: with one virtual disk per physical disk, scheduling in the guest can make sense because only the guest knows its processes. Check which I/O reaches a scheduler with the block_rq_insert event: requests that bypass the scheduler never trigger it.
:::

## Measured in the lab VM: what each scheduler does to a reader

| Scheduler | Reader, IOPS | Reader p50 / p99, ms | Writer, MiB/s | CPU per I/O, µs |
|--|--|---|--|--|
| `none` | 120 | 2.1 / 73 | 230 | 1.2 |
| `mq-deadline` | 51 | 14.2 / 95 | 237 | 3.4 |
| `kyber` | 339 | 2.1 / 4.3 | 177 | 2.0 |
| `bfq` | 453 | 2.1 / 4.1 | 220 | 5.2 |
| `mq-deadline`, `async_depth` = 2 | 488 | 2.0 / 2.2 | 120 | – |

- Model: null_blk, 4 requests at a time, 2 ms each. Load: one synchronous 4 KiB reader and one direct writer, 64 requests deep
- With 4 device slots, `nr_requests` is 8: the writer takes every tag, and the reader waits **before** `mq-deadline` can prefer it
- **No seek cost**: these numbers never rank schedulers for real hardware

::: notes
Medians of three runs in the lab VM, from results/vm/: reader-direct-writer (15 seconds after a ramp of 2), deadline-tunables (10 seconds) for the last row, and overhead-1q for the CPU column, which is the busy time of the whole VM, fio included, on a null_blk that completes at once. The spread of the reader rate is 47% for none and at most 6% for the others: with none, the reader depends on the luck of each tag allocation.

mq-deadline is worse than none here, and the tunables show why. Raising nr_requests to 128 only doubles the reader rate (115 IOPS, p50 8.2 ms). Limiting the writer with async_depth gives the best p99 of the table, 2.2 ms, but halves the writer. fifo_batch and writes_starved change nothing, because the reader is not in the scheduler yet. bfq has a price too: the p99.9 of the writer reaches 10 seconds with low_latency=1, and 0.28 seconds with low_latency=0.

To repeat it, run src/10-io-bench/campaign.sh reader-direct-writer overhead-1q deadline-tunables bfq-tunables on an idle machine, then report.py. For a real device, use iobench.py run --campaign hardware with --dev: it follows the full protocol with five repetitions. Module 15 shows the same data as a chart.
:::

## Lab 14: choose a scheduler from its p99

- Create a slow device with null_blk
- Run the same mixed load with each of the four schedulers
- Read the scheduler's queues in debugfs while the load runs
- Change one tunable, predict the effect, and check it
- Write a one-line justification: device, load, percentile, value, spread

Files: `labs/lab14/`. Time: 45 minutes.

::: notes
The expected answer is not a name. Two students can select different schedulers and both be right, if the goal is different: reader latency or total throughput. Ask for the evidence: the p99 of the reader, the throughput of the writer, and the spread between repetitions. A difference smaller than the spread is not a result.
:::

## Key takeaways

- A scheduler can only order what waits in the kernel
- `none`: least CPU. `mq-deadline`: sorted batches with expiry. `kyber`: token pools from latency targets. `bfq`: proportional shares for each process.
- The default is `mq-deadline` for one hardware queue and `none` for several; `async_depth` is now a queue attribute
- `ionice` works with `bfq`, partly with `mq-deadline`, and never for buffered writes
- A switch resets every tunable: write the scheduler first, then its settings
- The insert-to-issue time says whether a scheduler matters at all

::: notes
If participants remember one procedure, it should be this one: measure insert to issue and issue to complete under the real load. If the time is in the device, look at the depth and the load. If it is in the scheduler queue, compare schedulers with the percentile that the application cares about. Then set the choice in a udev rule or an init script, with a comment that says which measurement justified it.
:::

## Quiz

1. A device has eight hardware queues. Which scheduler does the kernel select, and why?
2. A read has expired in `mq-deadline`. Why can it still wait?
3. With default settings on an SD card, `kyber` pushes the writes to a depth of one. Why?
4. Why does `bfq` leave a disk idle while other processes have requests?
5. `ionice -c 3 cp a b` does not protect other readers. Give two possible reasons.

::: notes
1. none: elevator_set_default() uses mq-deadline only for one queue or shared tags. 2. Expiry is checked only between batches, and the device already holds requests. 3. The read target of 2 ms is out of reach, so the device always looks congested, and the domain with good latency loses tokens. 4. The queue in service belongs to a synchronous reader: waiting a few milliseconds for its next request keeps its share and avoids two seeks. 5. The scheduler ignores priorities (none, kyber), or the writes are buffered and the flusher sends them with another priority.
:::
