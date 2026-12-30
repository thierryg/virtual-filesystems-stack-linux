# Lab 14: Select a scheduler from its p99

**Objective**: compare the four schedulers on one device under one load, and select one with a justification based on the p99 of the reader.

**Time**: 45 minutes. **Environment**: lab VM, performance kernel. The device is a null_blk model: 4 requests at a time, 2 ms each, one hardware queue.

```sh
VM_KERNEL=perf docker/lab/run.sh
cd labs/lab14
```

## Steps

1. Read `start/compare.sh`. Compute the maximum request rate of the device from its parameters. With 64 writes in flight and no scheduler, how long would a read wait if the order were strictly first come, first served? Write down your prediction for the median and for the p99.
2. Complete the script: run the load with each scheduler, three times, interleaved. Print the median p99 of the reader, its spread, and the rate of the writer.
3. While the load runs with `mq-deadline`, read the scheduler's state in a second script or in the background:

   ```sh
   D=/sys/kernel/debug/block/nullb0
   wc -l $D/sched/write1_fifo_list; cat $D/sched/{batching,starved}
   grep busy $D/hctx0/{sched_tags,tags}
   ```

4. Repeat with `kyber` and read `$D/sched/*_tokens`. Which pool became smaller?
5. Change **one** tunable of your best scheduler. Predict the effect on both the reader and the writer, then run again. Suggestions: `async_depth`, `nr_requests`, `iosched/fifo_batch`, `iosched/writes_starved`, `iosched/slice_idle`, `iosched/read_lat_nsec`.
6. Write the justification in one sentence: device, load, percentile, value, spread, and what the writer loses.

## Expected result

A table with four rows, and a justification that another team can check. The name of the scheduler can differ between teams, because the goal can differ. `sh labs/lab14/check.sh` runs a short version of the solution and checks facts of Module 14: default selection, reset of the tunables, `async_depth`.

The model has no seek cost and no cache. The ranking is valid for this model only.

## Questions

1. With `mq-deadline`, `async_depth` at 2 helps the reader more than `iosched/fifo_batch`. Why?
2. `none` has the lowest CPU cost. Why does its reader wait so long here?
3. What does `kyber` do when its read target is 2 ms and the device needs 2 ms for each request?
4. You move the disk behind a device-mapper target. Where do you set the scheduler now?
5. How do you make the choice permanent on a system with udev, and on one without it?
