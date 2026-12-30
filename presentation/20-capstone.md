---
module: 20
title: Capstone review
part: VI
minutes: 45
slides: 4
labs: lab20
kernel: 7.4
---

## The case: a gateway that misses its deadline, in three different ways

![D20-1. The gateway: an overlay of EROFS and ext4 on a slow eMMC, and settings on an NFS share](../diagrams/graphviz/D20-1-capstone.dot)

Reports: the **first** cycle is far too long; **every** cycle is late; the loop **stops** when the network is down.

::: notes
The goal is to combine all layers in one diagnosis. Give the three reports in the words of a customer, and no hint about the layer. The system is real, built in the lab VM by labs/lab20/start/setup.sh: an EROFS image as the lower layer, ext4 behind dm-delay as the upper layer, and an NFSv4.2 share from a server in another network namespace. The delays of the eMMC model are 1 ms per read, 5 ms per write, and 25 ms per flush; say clearly that they are chosen to be visible and are not measurements of a device. Each report has one cause in one layer, and the three layers are different. Ask each team to write, before any command, the path of one log record from write() to the medium.
:::

## Lab 20: map, diagnose, propose, and measure

```sh
VM_KERNEL=perf docker/lab/run.sh
cd labs/lab20 && sh start/setup.sh build && sh start/setup.sh up
python3 start/gateway.py --cycles 60
```

| Step | Time | Result |
|---|---|---|
| Map | 5 min | Mount tree, and the path of one record |
| Diagnose | 15 min | For each report: one layer, one piece of evidence |
| Propose | 10 min | One change at a time, median before and after |
| Review | 15 min | A recommendation, with what a power cut can lose |

::: notes
Teams of two or three; each team presents one report in the review. Good first commands are findmnt, strace -c -w, and cat /proc/<pid>/stack; they are enough for all three reports. Two traps are intended. The first problem disappears after the first run, because the copy-up is done once; participants must run setup.sh down, build, and up to see it again. And the loop does not always stop when the cable is cut: with a read delegation, the NFSv4 client opens the file without the server. setup.sh cut changes the settings first, which recalls the delegation. Accept a change only with a number and with a sentence about durability. check.sh builds the same system and tests the changes of the solution, in about two minutes.
:::

## The review: three causes, three layers, and one design rule

| Report | Layer and evidence | Change | Before → after |
|---|---|---|---|
| First cycle | overlayfs: copy-up of a 16 MB log, in `openat()` | no log in the image | 183 → 55 ms |
| Every cycle | ext4 and device: `fsync()` | overwrite, `fdatasync()` | median 66 → 35 ms |
| | | `fsync()` in a thread, each second | median 66 → 0.4 ms |
| Network down | NFS client: state D, in `nfs4_file_open()` | settings in the background | longest 3313 → 1.1 ms |

**Rule: a loop with a deadline never waits for storage or for the network.**

::: notes
The numbers come from one run of check.sh in the lab VM, with the performance kernel and the delays of the model. They compare designs, not devices. Row 1: ovl_copy_up_flags() took 129 of the 179 ms spent in openat(). A new file has no copy-up, and its first cycle is as late as the others. Row 2: overwriting a preallocated file removes the journal transaction and keeps the guarantee, but one write and one flush are still longer than the deadline. No filesystem option changes that; only the design does. The thread can lose about one second of records, so alarms need their own path. Row 3: the state was D, with rpc_wait_bit_killable on top of the stack. The mount option soft is not a correction: the loop would still wait for the timeout. labs/lab20/solution/README.md has the complete answer and the recommendation.
:::

## Final quiz, and where to go next

1. One `write()` returned. Name every place where the data can be.
2. A process is in state D. Which three files or commands do you read first?
3. Read-only root, writable `/etc`, no loss at a power cut: which layers?
4. Which measurement justifies a change of the I/O scheduler?
5. When is FUSE the right answer?

Next: read one small filesystem, `fs/ramfs`, then `fs/minix`; run the labs on your own board; follow `linux-fsdevel`.

::: notes
1. In the page cache, as dirty folios; then in a request, in the volatile cache of the device, and on the medium after a flush. Only fsync() tells you that the last step is done (Modules 04 and 07).
2. /proc/<pid>/stack, then the in-flight counters of /sys/block/<dev>/inflight, then the kernel log, with sysrq-w for all blocked tasks (Module 19).
3. EROFS over dm-verity, with an overlay whose upper layer is ext4 or F2FS on a data partition; the application still needs fsync(), and rename() for whole files (Modules 06, 09, and 13).
4. The latency percentiles of your own workload on your own device, with a competing load, repeated (Modules 14 and 15). A result from this VM does not.
5. When the content is generated or remote, when a crash must not stop the kernel, or when the format is not trusted; and when the round trip is not the measured limit (Modules 16 to 18).
Reading list: Appendix H. Reference by method, option, and tracepoint: Appendices C, D, and F.
:::
