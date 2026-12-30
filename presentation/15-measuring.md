---
module: 15
title: Measuring I/O performance
part: IV
minutes: 135
slides: 24
labs: lab15
kernel: 7.4
---

## A number is useful when someone else can get it again

By the end of this module, you can:

- Choose the metric that matches the complaint
- Write a `fio` job that tests what you think it tests
- Read `iostat`, PSI, and the block tracepoints without the usual errors
- Follow one slow operation to the layer that delays it
- Run a campaign: fixed protocol, repetitions, raw data, and a conclusion with its limits

::: notes
This module has two halves: load generation, to compare settings, and observation, to explain a system in production. They answer different questions. A benchmark says what a device or a configuration can do; it does not say why an application is slow. Start a real investigation with observation, and use a benchmark only when a hypothesis needs a test.
:::

## Five metrics, and each one has a trap

| Metric | Question | Trap |
|---|---|---|
| IOPS | How many small operations? | Meaningless without size, depth, and latency |
| Throughput | How long for a large file? | Hides stalls of single requests |
| Latency | How long does one user wait? | The average hides the slow ones |
| CPU time per I/O | What does the software cost? | Includes the benchmark program |
| Queue length | How much work waits? | Long for a fast device, too: compare with the rate |

Give a **percentile** with its count: a p99.9 needs many thousands of samples.

::: notes
A page that needs 100 reads meets the p99 latency in most cases: 1 − 0.99^100 is 63%. That is why the tail matters more than the median for a service that issues many reads. A percentile cannot be averaged between runs or merged between devices; merge the histograms, or report the median of the per-run percentiles, and say which one. For real-time work, the maximum matters, and a short test does not find it.
:::

## Little's law links queue, rate, and latency

**L = λ × W**: requests in flight = rate × latency

- A device serves 32 requests at once, 250 µs each: at most 32 / 250 µs = 128,000 per second
- With 128 in flight, the rate stays 128,000. Latency = 128 / 128,000 = **1 ms**
- Below the knee, more depth gives more rate. Above it, more depth gives only more latency.

Use it as a check: `aqu-sz` ≈ (`r/s` + `w/s`) × `await` / 1000. If your numbers disagree, one of them is wrong.

::: notes
The law holds for averages in a stable system, whatever the distribution. It is arithmetic, not a measurement: the example describes the null_blk model of the campaign, which Figure D15-3 measures.
:::

## A closed test hides the stalls that users feel

| | Closed load | Open load |
|---|---|---|
| Next request | After the previous one completes | At its scheduled time |
| When the device stalls | The test also stops: one slow sample | Requests pile up: many slow samples |
| Good for | Maximum rate, engine comparison | A service with external users |
| `fio` | The default | `rate_iops=2000`, `rate_process=poisson` |

- A device stalls for 1 s during a 10 s test at depth 1. The closed test reports **one** bad request among thousands: the p99 looks perfect.
- At 2,000 requests per second, users sent about 2,000 requests during that second.

::: notes
This error has a name: coordinated omission. The load generator waits together with the system that it measures. With a rate, check in the output that fio reached it: if not, requests started late, and their waiting time is not in the latency. Use latency_target to find the highest rate that respects a limit. For real-time or recording systems, always test at the rate of the product, not at the maximum rate: a device behaves differently when it is not full.
:::

## Each layer has its observation point

![D15-1. Observation points on the storage stack](../diagrams/svg/D15-1-observation-points.svg)

::: notes
Counters are cheap and always available, so begin with them. Tracepoints give the time of each event and cost a little for each one: filter by device, and record to a different disk or to memory. The names in the figure are events of 7.4 in include/trace/events/. ext4slower and vfsstat are bcc tools; the lab VM has bpftrace and trace-cmd, so this module writes the equivalent programs. An event exists where the source defines it: a function that the compiler inlined has no probe.
:::

## A fio job states each parameter, even the defaults

<!-- include: src/10-io-bench/jobs/common.fio:1-17 lang=ini -->

::: notes
These settings are shared by all jobs of src/10-io-bench. time_based with runtime makes each run equally long; ramp_time excludes the start. norandommap lets a random job repeat a block, which avoids the memory and CPU cost of the map. randrepeat=0 gives a different sequence for each run, so repetitions are independent. The variables come from the runner. A job file that relies on defaults changes its meaning with the fio version, so also record the version.
:::

## The engine, the depth, and the percentile must match

| Mistake | Result |
|---|---|
| `ioengine=psync` with `iodepth=32` | The depth is 1: a synchronous call has one request |
| `libaio` with `direct=0` | Submission blocks: the engine is no longer asynchronous |
| `clat` reported as latency | The wait in the submission call, `slat`, is missing |
| Small file, `direct=0` | You measure the page cache |
| Read of blocks never written | An SSD answers without reading its flash |
| `numjobs=8` without `group_reporting` | Eight partial results |

Check the depth in the output: `IO depths`, or `iodepth_level` in the JSON.

::: notes
slat is the time in the submission call, clat the time from submission to completion, and lat their sum. With io_uring and SQPOLL, the submission happens in another thread and slat loses its usual meaning. When all request tags are used, the submitter sleeps in the submission call, so the wait appears in slat: this is why the course uses lat_percentiles=1. The JSON output has nanoseconds; the text output changes its unit from line to line, a common source of errors by a factor of 1000.
:::

## iostat -x shows a device, not the cause

| Column | Meaning | Look for |
|---|---|---|
| `r/s`, `w/s`, `f/s` | Completed requests, and flushes | Flushes from `fsync()` |
| `rareq-sz`, `wareq-sz` | Average request size, KiB | Small sizes for a sequential load |
| `rrqm/s`, `%rrqm` | Merged requests | Low for a sequential load |
| `r_await`, `w_await` | Average time, queue + device, ms | Compare with the idle device |
| `aqu-sz` | Average number in flight | Depth that the load creates |
| `%util` | Time with at least one request | Only "not idle" |

```sh
iostat -xyt 1 nvme0n1          # -y: skip the average since boot
```

::: notes
The source is /proc/diskstats: 17 values per device after its name, documented in Documentation/admin-guide/iostats.rst. await starts when the request is allocated, so it includes the time in the scheduler. It does not include the wait for a tag or the throttling of the bio, which come before the request exists. An application can thus see 100 ms while iostat shows 2 ms.
:::

## %util at 100% does not mean that the device is full

- The kernel counts the time during which **at least one** request is in flight: `update_io_ticks()`
- One request at a time on an NVMe device: `%util` ≈ 100, and the device could do far more
- A device that serves requests in parallel is full when more depth gives no more rate

**To find saturation**, look at rate and latency together:

1. Latency grows, rate does not: the device, or a limit, is saturated
2. Latency grows, rate falls: errors, throttling by temperature, or garbage collection
3. Rate is low, latency is normal: the application does not ask for more

::: notes
%util was a good indicator for a disk that served one request at a time. io_ticks has the resolution of a jiffy, so it is also inaccurate for very short requests at low rates. The attribute queue/iostats disables these counters; queue/iostats_passthrough adds passthrough commands to them. Lab 15 creates a case with 100% and a mostly idle device, so that participants can see it once.
:::

## Counters say who waits and what the kernel does

| Source | Content |
|---|---|
| `/proc/pressure/io` | Share of time that tasks wait for I/O: `some`, `full` |
| `/proc/PID/io` | `rchar` asked by the process; `read_bytes` from storage |
| `/proc/PID/stack`, `/proc/PID/wchan` | Where a blocked task sleeps |
| `/proc/vmstat` | `pgpgin`, `pgpgout`, `nr_dirty`, `nr_writeback`, `workingset_*` |
| cgroup `io.stat`, `io.pressure` | The same for one group |
| `/sys/kernel/debug/block/DEV/` | Tags, dispatch lists, scheduler state |

A cache hit ratio for one process: compare `rchar` with `read_bytes`.

::: notes
PSI separates "some tasks wait" from "no task can work" (full). It needs CONFIG_PSI, and on some distributions psi=1 on the command line. write_bytes counts pages that the process made dirty, not completed writes; cancelled_write_bytes counts those that were truncated before writeback. In /proc/vmstat, the exact list of names changes between versions, so read the file on your kernel. On a system that hangs, sysrq-w prints the stacks of all blocked tasks.
:::

## blktrace records the life of each request

```sh
blktrace -d /dev/nvme0n1 -w 10 -o t            # run it in a tmpfs directory
blkparse -i t -d t.bin -O                      # merge the per-CPU files
btt -i t.bin                                   # time between the stages
```

| Letter | Stage | | Interval | Time in |
|---|---|---|---|---|
| Q | Bio enters the block layer | | Q2G | Wait for a request |
| G | Request allocated | | G2I | Plug |
| I | Inserted in the scheduler | | I2D | Scheduler |
| D | Sent to the driver | | D2C | Device |
| C | Completed | | Q2C | Everything |

::: notes
blktrace uses the same places as the block tracepoints and adds messages from the drivers and from bfq (blk_add_trace_msg()). M and F mark back and front merges, P and U plug and unplug. If the scheduler is none, I can be missing: the request goes directly to D. CONFIG_BLK_DEV_IO_TRACE is required. Never write the trace to the device under test: the trace creates events, which create more trace.
:::

## trace-cmd records tracepoints of all layers with one clock

```sh
cd /tmp                                        # a tmpfs
trace-cmd record -e block:block_rq_insert -e block:block_rq_issue \
    -e block:block_rq_complete -e jbd2:jbd2_run_stats \
    -e writeback:balance_dirty_pages -- fio job.fio
trace-cmd report | less
cat /sys/kernel/tracing/events/block/block_rq_issue/format
```

- One timeline for the journal, writeback, and the block layer
- Filter in the kernel: `-e block:block_rq_issue -f 'bytes > 65536'`
- Function graph for one call: `trace-cmd record -p function_graph -g vfs_fsync_range`

::: notes
jbd2_run_stats prints how long each commit phase took. balance_dirty_pages prints the pause that a writer got. block_rq_tag_wait is a recent event that tells when a submitter waits for a tag. The function graph tracer slows every traced function, so use its times to compare branches of one call, not as absolute values. The lab kernels have these tracers; a product kernel often has CONFIG_FTRACE disabled, so check before you need it.
:::

## bpftrace builds the histogram in the kernel

```c
// Time in the scheduler and time in the device, for each device
tracepoint:block:block_rq_insert { @i[args.dev, args.sector] = nsecs; }
tracepoint:block:block_rq_issue {
	$t = @i[args.dev, args.sector];
	if ($t) { @queue_us[args.dev] = hist((nsecs - $t) / 1000); }
	delete(@i[args.dev, args.sector]);
	@d[args.dev, args.sector] = nsecs;
}
tracepoint:block:block_rq_complete {
	$t = @d[args.dev, args.sector];
	if ($t) { @device_us[args.dev] = hist((nsecs - $t) / 1000); }
	delete(@d[args.dev, args.sector]);
}
END { clear(@i); clear(@d); }
```

bcc and libbpf-tools: `biolatency`, `biosnoop`, `ext4slower`, `cachestat`, `vfsstat`.

::: notes
The program is labs/lab15/solution/rqtime.bt; the lab check runs it in the VM. The key is device and first sector: a request that is merged after its insertion keeps its first sector for a back merge, but not for a front merge, so a few requests are lost. The cost of the events is small but not zero: at several hundred thousand requests per second it changes the result. biosnoop prints one line per request, for low rates; biolatency prints a histogram and suits high rates.
:::

## To find the slow layer, cut the path in half

1. **Who waits?** `/proc/pressure/io`, then `/proc/PID/stack`
2. **In which call?** `strace -T -e trace=%file,%desc -p PID`
3. **Is there a request for it?** No: lock, journal, dirty throttling, cgroup limit
4. **Insert to issue long?** Scheduler, depth, or the driver is busy
5. **Issue to complete long?** The device, or a stacked device below: repeat there
6. **Compare** with a run on an idle system, then test the hypothesis with one change

::: warning
Two layers can be slow. After a fix, start again from step 1.
:::

::: notes
For a stacked device, block_rq events exist only on the devices with requests. A dm-delay target holds bios: block_bio_queue shows the bio on the dm device, then nothing until the target sends it to the lower device. This gap is the signature of a slow device-mapper target, and Lab 15 contains it. A cgroup limit (io.max) is harder to see: the throttling code holds the bio before block_bio_queue fires (submit_bio_noacct_nocheck() has the event). The trace shows fast requests, while the system call is slow.
:::

## A campaign needs a protocol before the first run

| Rule | Value for real hardware |
|---|---|
| Duration | 60 s after 15 s of ramp |
| Repetitions | 5, interleaved: A B C D, A B C D |
| Result | Median, and the spread (max − min) |
| SSD state | Preconditioned: filled twice, then random writes |
| Machine | Fixed CPU frequency, no other load, stable temperature |
| Cache | Dropped before buffered tests |
| Record | Kernel, configuration, model, firmware, `fio` version, raw JSON |

**A difference smaller than the spread is not a difference.**

::: notes
Interleaving protects against drift: temperature, garbage collection, a cron job. If you run all repetitions of A and then all of B, a slow change of the machine looks like an effect of B. In the lab VM, the campaign is shorter: 5 to 15 seconds and three repetitions, with the exact values in campaigns.py. It is enough to show behavior on a model device, not to qualify hardware.
:::

## The course runner applies the protocol

```sh
python3 src/10-io-bench/iobench.py list
src/10-io-bench/campaign.sh reader-direct-writer      # one part, in a lab VM
python3 src/10-io-bench/report.py results/vm          # medians, spread, CSV

# On a real test machine. It ERASES the device:
fio --version; DEV=/dev/sdb fio jobs/precondition.fio
python3 iobench.py run -o out --campaign hardware --dev /dev/sdb --destroy /dev/sdb latency
```

- Each run gives one JSON file: fio output, all queue attributes, CPU time, disk counters
- The runner sets a scheduler, then its tunables, and restores the attributes
- It refuses a device that is mounted, or has partitions or holders

::: notes
The hardware campaign follows section 7 of the course plan and takes about 12 hours for all parts; select the parts that answer your question. report.py refuses shortened test runs, so a smoke test never becomes a result. The CPU time per I/O is the busy time of the machine divided by the requests: it includes fio. The charts of the next slides are generated from the CSV files by the scripts of diagrams/charts/.
:::

## Model devices make one property visible at a time

| Device | What you control | What is missing |
|---|---|---|
| `null_blk` | Queues, depth, completion time, bandwidth | Media, seeks, a real cache |
| `scsi_debug` | The same, through the SCSI layer; errors | Speed |
| `dm-delay` | Milliseconds for reads, writes, and flushes | Only a delay: no queue limit |
| `dm-flakey` | Periods of errors or dropped writes | Timing |
| `brd`, zram | RAM speed | Everything else |

```sh
modprobe null_blk irqmode=2 completion_nsec=2000000 submit_queues=1 poll_queues=0 \
    hw_queue_depth=4
dmsetup create slow --table "0 $(blockdev --getsz /dev/sda) delay /dev/sda 0 0 /dev/sda 0 50"
```

::: notes
irqmode=2 completes each request from a timer after completion_nsec. The depth is then the parallelism of the device, so the maximum rate is hw_queue_depth divided by completion_nsec. poll_queues is 1 by default and adds a hardware queue: without poll_queues=0, a device with submit_queues=1 has two queues, and its default scheduler is none. The dm-delay table delays writes and flushes by 50 ms and leaves reads alone: the two groups are the read target, then the write target. dm-flakey with drop_writes tests what an application does when the storage lies.
:::

## Latency of a reader during a background writer

![D15-2. Percentiles of a synchronous 4 KiB reader, slow null_blk model, lab VM](../diagrams/svg/D15-2-latency-percentiles.svg)

::: notes
Medians of three runs. Model: null_blk, 4 requests at a time, 2 ms each. With a direct writer, the p99 of the reader is 73 ms with none, 95 ms with mq-deadline, and about 4 ms with kyber and bfq. With a buffered writer, all four are closer: 2 ms with bfq, 4 ms with kyber and mq-deadline, 10 ms with none. The part reader-buffered-writer-nowbt repeats this case without writeback throttling (wbt). Only mq-deadline changes much: its p99 goes from 4 to 27 ms, so in this model wbt, not the scheduler, protected the reader. The device has no seek cost, so the chart shows how each scheduler lets the reader pass the queue of the writer, and not the value of sorting. Lab VM numbers never rank schedulers for real hardware.
:::

## Rate and latency against queue depth

![D15-3. A device with 32 slots of 250 µs: null_blk, lab VM](../diagrams/svg/D15-3-queue-depth.svg)

::: notes
Medians of three runs. Little's law predicts the shape: the rate grows with the depth up to 32, then stays under 32 / 250 µs = 128,000 per second, while the latency grows with the depth. The VM reaches 108,000 to 118,000 at depth 32, and about 122,000 at depth 128, where the median latency is close to 1 ms instead of 0.27 ms. bfq is the exception: its median stays at 0.54 ms, but its p99 is 8.5 ms against 2.5 ms. The campaign does not show why; a trace of the dispatch order would. The difference between the schedulers at a low depth is their CPU cost.
:::

## Buffered, direct, and io_uring on one device

![D15-4. Seven ways to read 4 KiB blocks: null_blk with a RAM store, lab VM](../diagrams/svg/D15-4-engines.svg)

::: notes
Medians of three runs. Hide the chart first and ask: which cases have the latency of the device, 50 µs, and which one never reaches the device? pread() and io_uring at depth 1 are equal: 18,800 and 18,700 reads per second, p50 52 µs. The warm cache answers in 0.5 µs, 1.4 million per second. The cold case is a mixture: the 1 GiB device enters the cache during the run, so half of the reads take under 1 µs and the slowest percent takes 57 µs. At depth 32, io_uring reaches 385,000, and 399,000 with fixed buffers and files. SQPOLL gives 497,000, but with a spread of 18% and one CPU that polls: 4.1 µs of CPU time per read instead of 1. Compare cases at the same depth: a change from depth 1 to depth 32 is a change of the workload, not a benefit of the engine. Fixed buffers and SQPOLL save CPU time, which matters only when the CPU is the limit.
:::

## Seven mistakes that make a benchmark wrong

- **Warm cache**: the second run reads memory
- **Empty SSD**: no garbage collection, and unwritten blocks read as zeros without flash access
- **Short run**: the write cache of the device absorbs everything
- **Wrong engine**: the depth stays at 1
- **Heat**: the device slows itself down after a minute
- **Noisy host**: another VM, a cron job, power saving
- **One run**: no spread, no conclusion

::: embedded
Test on the product, with its power supply, its enclosure, and its worst permitted temperature. An evaluation board on a desk is a different device.
:::

::: notes
Each mistake has a check. Warm cache: the disk counters show no reads. Empty SSD: precondition, or compare with a run after filling. Short run: plot the throughput over time (write_bw_log in fio). Wrong engine: iodepth_level in the output. Heat: the temperature in the SMART log. Noisy host: steal time in /proc/stat, which the runner records with each result.
:::

## Lab 15: find the slow layer in a prepared system

`setup.sh` prepares a system with a hidden problem, a different one for each case number. An application writes and reads, and it is slow.

- Follow the six steps; use only observation tools
- Do not read the setup script, `dmsetup table`, or the cgroup files first
- Write down the evidence: which interval is long, in which trace
- Name the layer, then confirm it with one change

Files: `labs/lab15/`. Time: 45 minutes.

::: notes
The cases are a slow device-mapper target, a cgroup limit, a device queue full of writes, and a slow device. The four look the same from the application: a read takes many milliseconds. Only the trace separates them. Let participants work in pairs, one on the tools and one on the notes, then exchange the evidence with another pair before they see the solution.
:::

## Key takeaways

- Choose the metric from the complaint, and use percentiles
- L = λ × W: check every result with it
- `%util` says "not idle". Saturation is a rate that no longer grows.
- Insert to issue is the software queue; issue to complete is the device
- No request at all? Look at locks, the journal, dirty throttling, and cgroup limits
- Protocol first, then repetitions, median, spread, raw data

::: notes
Ask participants to review one benchmark result that they used in a past decision: do they know the engine, the depth, the duration, the state of the device, and the spread? Most results fail at least one point. The bpftrace program of this module and the runner are small enough to copy to a product. The report of a campaign is complete when a colleague can repeat it without a question.
:::

## Quiz

1. `iostat` shows 100% `%util`, 4,000 `r/s`, and 0.25 ms `r_await`. Is this NVMe device saturated?
2. `fio` with `psync` and `iodepth=64` reports 64 times fewer IOPS than you expect. Why?
3. An application waits 200 ms for a read, but `r_await` is 1 ms. Name two explanations.
4. You run A five times, then B five times. What can go wrong?
5. The p99 of three runs is 4, 5, and 9 ms. With a new setting it is 4, 4, and 8 ms. Conclusion?

::: notes
1. aqu-sz is 4,000 × 0.25 / 1000 = 1: one request at a time. The device is busy, not saturated. 2. A synchronous engine has a depth of 1 for each job; use io_uring or numjobs. 3. The time is before the request exists: a wait for a tag, io.max throttling, a lock, or dirty throttling; or the slow request is rare and the average hides it. 4. Drift of the machine looks like an effect of B; interleave the runs. 5. None: the difference is smaller than the spread.
:::
