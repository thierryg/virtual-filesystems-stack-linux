---
module: 19
title: Debugging, testing, and security
part: VI
minutes: 45
slides: 12
labs: lab19
kernel: 7.4
---

## Goal: find storage bugs before they find the data

A storage bug destroys data silently and is noticed weeks later. By the end of this module, you can choose a debug kernel, inject faults, read a blocked I/O, and define a test pipeline.

![D19-1. A test pipeline for filesystem and block code: each stage finds bugs that the previous one cannot](../diagrams/svg/D19-1-test-pipeline.svg)

::: notes
Each stage has its own class of bugs. The build finds interface changes and types. Unit tests check pure functions, such as the parser of a directory entry. The debug kernel finds memory and lock errors during ordinary operations. Functional suites find semantic errors, and faults exercise the error paths, which are the least tested part of any filesystem. Performance comes last, on another kernel: KASAN and lockdep change the timing, so never measure on the debug kernel. The essential rule is in the last box: a test that passes with a kernel report in dmesg is a failed test. This course does the same: docker/lab/run.sh prints the reports after each run, and tests/tinyfs-lib.sh fails on them. Keep the kernel configuration with each result.
:::

## One debug kernel covers most mistakes, at a price you never ship

| Option | Finds | Cost or limit |
|---|---|---|
| `KASAN` | Use after free, out of bounds, with both stacks | Shadow memory: 1/8 of RAM; much slower |
| `PROVE_LOCKING` | Lock order that can deadlock, wrong context | Off after its first report |
| `DEBUG_ATOMIC_SLEEP` | A sleep under a spinlock or RCU | Low |
| `DEBUG_VFS` | Broken VFS rules: `VFS_BUG_ON_INODE()` | Low |
| `DEBUG_KMEMLEAK` | Objects that nothing points to | Scan it twice; some false reports |
| `KCSAN` | Data races | Separate kernel, without KASAN |
| `KFENCE` | A sample of memory errors | Cheap: for **production** kernels |

::: notes
The lab debug kernel has all of the first five; see docker/lab/debug.fragment. lib/Kconfig.debug and Documentation/dev-tools/ describe each option. Generic KASAN describes 8 bytes with one shadow byte and checks each access; the hardware mode of arm64 uses memory tags and costs much less. DEBUG_VFS turns the assertions of include/linux/vfsdebug.h on, for example that i_count is zero in iput_final(). kmemleak compares pointers found in memory with the list of allocations, so start a scan with echo scan to /sys/kernel/debug/kmemleak, wait, and scan again. KFENCE guards a few objects at a time: useless in a short test, useful on a fleet of devices that runs for months. On a product, also consider panic_on_warn or kasan.fault=panic in the test benches, so that nobody ignores a report.
:::

## Read a report from the first line that belongs to your module

```text
BUG: KASAN: slab-use-after-free in __mutex_lock+0x1e19/0x2530
Read of size 8 at addr ffff88800643a068 by task cat/445
 memofs_read+0xb2/0x1b0 [memofs]              <- your code: who used it
Allocated by task 435:
 memofs_create+0xa7/0x4f0 [memofs]            <- which object
Freed by task 444:
 memofs_unlink+0x64/0x90 [memofs]             <- who freed it too early
```

```text
WARNING: possible circular locking dependency detected
cat/442 is trying to acquire lock: (&memo->lock), at: memofs_stats_show+0xe0
but task is already holding lock:  (&nsb->lock),  at: memofs_stats_show+0x51
-> #1 (&nsb->lock):  memofs_write+0x3c3       <- the other order, seen before
```

::: notes
Both excerpts are real, from Lab 19, shortened, with the arrows added. For KASAN, answer three questions in order: which object, who freed it, who used it. The top function is often innocent; here the mutex is a member of the freed structure, so the lock code was the first to touch it. One bug gave 20 reports in this run, so fix the first one and run again. For lockdep, look for the two functions of your module: they take the same two lock classes in opposite orders. No deadlock happened, and none is needed for the report. The first report of any kind turns lockdep off: print_circular_bug() calls debug_locks_off(), and KASAN taints the kernel with LOCKDEP_NOW_UNRELIABLE. Check debug_locks in /proc/lockdep_stats before you trust a silent log.
:::

## Error paths never run unless you break something

| Tool | Breaks | Typical use |
|---|---|---|
| `failslab` | Memory allocations | Fail the Nth allocation of one system call |
| `fail_make_request` | Bios of one disk, at random | `echo 1 > /sys/block/vda/make-it-fail` |
| `dm-flakey` | Writes or reads, for some seconds | Errors, lost writes, corrupt bytes |
| `dm-error`, `dm-dust` | Chosen sectors | One bad block |
| `dm-log-writes` | Nothing: records every write | Replay to each flush, then `fsck` |
| `null_blk`, `scsi_debug` | A whole virtual device | Slow, zoned, or failing disks |

```text
fault  1: open() = ENOMEM   file exists: False
fault  2: open() = success  file exists: True          16 faults, 0 inconsistent results
```

::: notes
The output comes from labs/lab19/extra/failnth.py in the lab VM: it writes N to /proc/thread-self/fail-nth, so that the Nth possible failure of one open(O_CREAT) happens. This is better than random faults, because every allocation is tested once and the run can be repeated. Of 16 faults, 8 returned ENOMEM and 8 were absorbed, and no run left half a file. The debugfs directories failslab and fail_make_request hold probability, interval, times, and task-filter; Documentation/fault-injection/fault-injection.rst describes them. Linux 7.4 also has CONFIG_BLK_ERROR_INJECTION, with rules for each disk by operation, sector range, status, and delay; see Documentation/block/error-injection.rst. The lab kernel does not enable it, so it was not run here.
:::

## A write error is reported once, and then the data is gone

`labs/lab19/extra/badblock.py`: ext4, with one block that cannot be written

```text
write()               4096
fsync()               [Errno 5] Input/output error
fsync() again         None
read()                b'new!'
read(), cache dropped b'old!'
```

::: warning
After a failed `fsync()`, do not call it again. Write the data again, somewhere else, or stop.
:::

::: notes
Real output from the lab VM. A device-mapper table maps the only data block of the file to the error target; the journal is healthy, so ext4 continues to work. The writeback fails, mapping_set_error() records the error in the errseq_t of the address space, and the folio is marked clean. The first fsync() on each open file reports the error and advances the position of this file, in file_check_and_advance_wb_err(); the second one finds nothing dirty and no new error. The read still returns the new data from the page cache, until reclaim drops the folio. A process that opens the file after the report never hears about the error. Test your own application with this script: many retry fsync() and continue. The paper by Rebello and others in Appendix H measures how databases react.
:::

## Use the test suites that the filesystem developers use

| Suite | Tests | Where |
|---|---|---|
| xfstests (`fstests`) | Regression, stress, crash, and fault tests for all major filesystems | xfstests-dev on git.kernel.org |
| `fsx` | Random reads, writes, truncates, and `mmap()` on one file, against a model | In xfstests |
| `fsstress` | Parallel random metadata operations | In xfstests |
| kselftest | System calls: mount API, overlayfs, FUSE | `tools/testing/selftests/filesystems` |
| KUnit | Functions inside the kernel: ext4, FAT, HFS+, SMB | `CONFIG_EXT4_KUNIT_TESTS`, … |

For a private filesystem, start with three oracles: a reference filesystem, `fsck`, and a silent kernel log.

::: notes
None of these suites was run for this course; the table describes them. xfstests, fsx, and fsstress are not in the lab image. KCSAN, KFENCE, syzkaller, and power cuts on a real board, on the other slides of this module, are described and were not run either. xfstests needs two partitions or disks: TEST_DEV, which is kept, and SCRATCH_DEV, which is formatted again and again; then ./check -g quick runs the short group. Documentation/filesystems/adding-new-filesystems.rst names it as the standard test infrastructure for a new filesystem. The differential test of this course, tests/difftest.py, has the same idea as fsx at a small scale: it applies the same random operations to tinyfs and to a reference tree, and compares both. A random test must print its seed. KUnit tests run at boot or at module load, without user space, which suits parsers and block arithmetic.
:::

## Test power loss in three steps: model, relay, field

| Step | Method | Shows |
|---|---|---|
| Model | `dm-log-writes`: replay up to each flush, then `fsck` | Every possible order that the filesystem allows |
| Emulated device | `ramblk` with its `power` file, or QEMU killed | Data that was only in the device cache |
| Real board | Programmable supply or relay, thousands of cuts | A device that lies about flush |

On the board, the test program writes numbered records with a checksum, calls `fsync()`, and **then** sends the number to another machine.

::: embedded
Cut the supply of the board, not the reset line: the eMMC keeps its power during a reset.
:::

::: notes
After each cut, three questions. Does the filesystem mount without a manual repair? Is every record that was announced to the other machine present and correct? Is the root filesystem still able to boot? The order in the test program matters: announce a record only after fsync() has returned, or the test accuses the filesystem of its own mistake. Vary the moment of the cut at random, with a load that also makes the device erase blocks. A supply with large capacitors falls slowly, and that is a separate, harder case: below its minimum voltage, the device may write nonsense. dm-log-writes needs the replay tool of xfstests and was not run for this course. Labs 7 and 18 use the emulated method: ramblk has a volatile cache, and its debugfs file power drops the content.
:::

## A blocked I/O tells you where it waits

![D19-2. From a task that does not progress to the layer that holds it](../diagrams/svg/D19-2-blocked-io.svg)

::: notes
Start with the state, then the stack, then the counters. In the lab VM, a suspended dm device gave this stack for an fsync(): folio_wait_bit_common, folio_wait_writeback, __filemap_fdatawait_range, file_write_and_wait_range, ext4_sync_file, do_fsync. Both numbers in inflight were 0: the request never reached the driver, so the layer above it held the bio. echo w > /proc/sysrq-trigger prints this for all blocked tasks at once, and sysrq-d prints the locks when lockdep is on. khungtaskd prints the same stack after 120 seconds by default, with "blocked in I/O wait"; with CONFIG_DETECT_HUNG_TASK_BLOCKER it also names the holder of a mutex. State D is not an error in itself. A killable wait, such as the RPC one, accepts SIGKILL; an ordinary one does not, and no signal helps until the I/O ends. request_wait_answer() is in fs/fuse/dev.c.
:::

## Treat every image from outside as hostile code

- In-kernel parsers of complex formats run with full privileges; **checksums do not stop** an attacker, who computes them too
- Fuzzers such as **syzkaller** mount mutated images all day; run your parser under them, with KASAN
- `fsck` first is no protection by itself: the device can change its answers after the check

| Medium | Policy |
|---|---|
| System partition | Signed image: dm-verity, read-only |
| Your data partition | `nosuid,nodev,noexec`, one filesystem type only |
| USB stick, SD card | No automount; known `-t`; or parse it in user space with FUSE |
| Unused filesystem modules | Not built, or blocked in `modprobe.d` |

::: notes
Only a few filesystem types can be mounted from a user namespace: those with FS_USERNS_MOUNT, for example tmpfs, overlayfs, proc, and FUSE. None of the ordinary disk formats has the flag, because their maintainers do not promise to survive a crafted image. The documentation of EROFS is more precise: a crafted image may give garbage to users, and nothing more, and a violation of this rule is treated as a bug. A FUSE server that parses the image without privileges limits the damage to one process; Lab 17 and tests/tinyfs-crafted.sh use the same crafted images on both versions of tinyfs. To begin your own fuzzing without syzkaller, change single fields of a valid image, mount it in the debug VM, read everything, and look at dmesg. Lab 11 blocks modules. Always give -t to mount: detection tries more parsers.
:::

## Lab 19: find three planted bugs in a module

`labs/lab19/start/memofs.c` compiles without a warning and gives almost the right results.

```sh
VM_APPEND=kasan_multi_shot docker/lab/run.sh \
  'make -s -C labs/lab19/start && sh labs/lab19/start/trigger.sh labs/lab19/start'
```

1. Name the locks, or the object, of each report
2. Explain the cause in one sentence, **before** you change a line
3. Correct one bug at a time, and run the script again
4. Verify: `sh labs/lab19/check.sh labs/lab19/start`

::: notes
Plan 25 minutes, in pairs. memofs keeps short memos in memory; it has no disk format, so all attention goes to the reports. Without kasan_multi_shot, KASAN prints only one report per boot, and the third bug stays hidden: let participants discover this. With it, 21 KASAN reports appear for two bugs. The instructor should ask, for each pair, why the production kernel would not have shown the problem. check.sh tests the correct module first, because the first report turns lockdep off until the next boot. The name of the module has a story: it was called notefs, and mount -t notefs did not work. mount(8) reads the prefix "no" as "any type except", here except tefs. Answers are in labs/lab19/solution/README.md; labs/lab19/extra has the two fault demonstrations of this module.
:::

## Key takeaways

- A kernel report during a test is a failed test, even when the result is right
- The first report counts, and silence means something only while lockdep is on
- Fail each allocation, each write, and the power supply on purpose
- `fsync()` reports a write error once; the application must have a plan
- Reference filesystem, `fsck`, and silent log: three oracles for any storage code
- State, stack, in-flight counters: three steps to locate a blocked I/O
- Mount only what you signed or formatted; parse the rest in user space

::: notes
If participants keep one habit, let it be the debug kernel in the continuous integration: it costs one more QEMU boot per change and finds most memory and lock errors on the first run. The second habit is a scripted fault for each error path that they write. For a team without a storage specialist, a realistic minimum is: build with W=1, boot in QEMU with KASAN and lockdep, run the functional tests, inject one bad block and one power cut, and fail on any report. Module 20 uses the diagnosis part of this module in a complete system.
:::

## Quiz

1. KASAN names `__mutex_lock()` in its first line. Is the bug in the mutex code?
2. A test ran for one hour, and dmesg shows one KASAN report and no lockdep report. What do you know about the locks?
3. Why is `fail-nth` better than a probability of 1% for one system call?
4. `fsync()` fails, the program calls it again, and it returns 0. Is the data safe?
5. A task is in state D, and `inflight` of its disk is `0 0`. Name two possible causes.

::: notes
1. No. The mutex belongs to an object that was freed. Look for the first function of your module in the trace, and for the "Freed by task" stack.
2. Nothing after the KASAN report: it taints the kernel and turns lockdep off. Correct the memory error and run the test again.
3. Each allocation fails exactly once, in order, and the run can be repeated. With 1%, some error paths are never executed, and a failure is hard to reproduce.
4. No. The error was reported once, and the folio is clean although the write failed. The cache can still show the new data, until it is dropped. Write the data again to another place.
5. The request waits above the driver: a suspended device-mapper device, a cgroup limit such as io.max, a frozen filesystem or queue; or the task does not wait for this disk at all, but for a lock whose holder waits elsewhere.
:::
