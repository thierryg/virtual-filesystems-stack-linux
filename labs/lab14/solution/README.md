# Lab 14. Solution

`compare.py` is the complete comparison. Full run, about 3 minutes:

```sh
python3 solution/compare.py
python3 solution/compare.py --set mq-deadline:async_depth=2 --set bfq:iosched/low_latency=0
```

**Step 1.** 4 requests every 2 ms: at most 2,000 requests per second. In strict order, a read would wait for 64 / 4 × 2 ms = 32 ms, plus its own 2 ms. The measurement is different: tags are not given in strict order. `blk_mq_get_tag()` first tries to take a free tag, and sleeps only if there is none. A read that arrives just after a completion overtakes all the sleeping writes; an unlucky one waits for many rounds. Expect a low median and a long tail.

**Step 3.** The device has 4 tags, so the default `nr_requests` is only 8. `sched_tags` is busy with the writes that wait, `tags` with the 4 requests in the device. The difference is what the scheduler can reorder; all other writes wait for a scheduler tag, and so can the read.

**A good justification**: "null_blk model, 4 slots of 2 ms; one synchronous reader and one writer at depth 64: the reader's p99 is X ms with scheduler S, against Y ms with `none`; spread Z ms over 3 runs; the writer loses W%."

## Answers

1. `async_depth` equals `nr_requests` by default, so the writes hold all 8 scheduler tags and the read waits for a tag, where `mq-deadline` cannot see it. With `async_depth` at 2, a tag is always free for the read. `fifo_batch` changes only the order among requests that already have a tag.
2. The writes hold the 4 driver tags, and many more wait for one. `none` does not know that a user waits for the read.
3. The p90 of the device latency is at or above the target, so the device always looks congested. `kyber` takes tokens from the domains whose own p99 is good. With a target below what the device can do, the pools shrink without helping. Set `read_lat_nsec` above the unloaded latency.
4. On the lower disk: it has the requests. A bio-based device-mapper target has no scheduler.
5. A udev rule that matches the disk and sets `ATTR{queue/scheduler}`, then its tunables. Without udev: the init script, after the driver has created the disk. Write the measurement in a comment.
