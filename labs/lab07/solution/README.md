# Lab 07: solution

`crash.sh` is the completed script of step 5. `sh labs/lab07/check.sh` runs all steps with checks.

## Answers

1. `submit_bio_noacct()` in `block/blk-core.c`. The queue does not have the write cache feature, so the function clears `REQ_PREFLUSH` and `REQ_FUA`. A bio without data then completes at once, and the driver sees nothing.
2. The journal commit block has the flags `REQ_PREFLUSH` and `REQ_FUA`. With FUA in the device, blk-mq sends one flush and one FUA write. Without it, `blk_insert_flush()` replaces the FUA write by a normal write and a second flush.
3. blk-mq calls `->queue_rq()` with `bd->last` false when it expects to send more requests. If the next one gets no tag, blk-mq calls `->commit_rqs()`. Without that method, the requests in the ring wait for the next doorbell. If no other I/O comes, `->timeout()` ends them with an error after `timeout_ms`. To see it, load with `hw_queues=1 queue_depth=4 latency_us=200 timeout_ms=1000`, select `mq-deadline`, and read with fio at queue depth 64. In our VM, fio stopped with "Connection timed out". With the scheduler `none`, `->commit_rqs()` was never called and the test passed.
4. The bit `RAMBLK_CMD_DONE`, set with `test_and_set_bit()`. The first one completes the request, the other one leaves it alone. `hrtimer_cancel()` then waits for a timer function that is still running, so that it cannot touch the request after its tag is used again.
5. The commit block of the synced file was durable before `fsync()` returned: preflush, then FUA. At the next mount, jbd2 replays each complete transaction and ignores the incomplete one. The errors come from writes that the kernel tried after the cut. They are lost, but nobody was told that they were safe.
6. The kernel writes dirty pages when it needs free memory. If the driver had to allocate memory for that write, it could wait for memory that only its own write can free. This is a deadlock. Drivers that must allocate use a mempool.

## Variation: a device that lies

In `ramblk_flush_work()`, remove the call to `ramblk_sync_all()`, so that a flush succeeds and does nothing. Run `crash.sh` again. In our VM, the second mount failed with "Structure needs cleaning": even the blocks written by `mkfs` were only in the volatile cache. Before the power cut, every program had worked without an error.
