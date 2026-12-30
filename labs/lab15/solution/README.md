# Lab 15. Solution

`layers.bt` prints the average of each interval for the reads of the application. `diagnose.py` runs it and applies the rules of the table. `rqtime.bt` is the histogram program of Module 15.

| Case | Interval that holds the time | Layer | Confirmation |
|---|---|---|---|
| 1 | Bio queued to completed on the dm device; the requests of the disk below are fast | Device-mapper target (`dm-delay`, 20 ms) | Load a `linear` table |
| 2 | None: the call is slow, and the bio that appears is fast | cgroup limit: `io.max` with `riops=50` | `riops=max` |
| 3 | Bio queued to request issued | Block queue: 48 writers compete for 4 driver tags, and the read waits with them | Stop the writer, or select a scheduler and lower `async_depth` |
| 4 | Request issued to completed | The device: 20 ms for each request | None in software: cache, or replace the device |

**Case 2 is the difficult one.** `submit_bio_noacct()` calls `blk_throtl_bio()` before the event `block_bio_queue`. The bio appears in the trace only when the limit releases it, so the block layer looks innocent. The evidence is the gap between the start of the system call and the first event, the stack of the process, and `io.pressure` of its cgroup.

## Answers

1. Case 2: between the system call and the first block event. The same picture appears for a filesystem lock, a journal commit, or a page cache wait: read `/proc/PID/stack` to separate them.
2. Case 3: `iostat` shows a busy device with many writes, while `r_await` stays near the time of the device plus the scheduler. The wait for a tag happens before the request is counted. The event `block_rq_tag_wait` shows it.
3. Yes, but `mq-deadline` alone helps only a little: the device has 4 tags, so `nr_requests` is 8, and the 48 writers hold all 8 scheduler tags. Lower `async_depth` to 4 as well, or use `bfq`: then a tag stays free for the read, and the scheduler can put it first.
4. No. One request is in flight, so nothing can be reordered.
5. `/proc/diskstats` (or `iostat`) with `/proc/PID/stack` and `/proc/pressure/io`: they need no tool and answer steps 1 to 3.
