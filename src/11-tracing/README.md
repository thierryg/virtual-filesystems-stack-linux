# Tracing scripts

Small tools used in modules 1, 3, 4, 7, and 15. Run them as root in the lab VM; they work on the debug and on the perf kernel. Take measurements only on the perf kernel.

| Script | Tool | Answers |
|---|---|---|
| `read-graph.sh [-c] [-d DEPTH] FILE [OFFSET [LENGTH]]` | ftrace, function graph | Which functions does one `pread()` call, cold (`-c`) or warm? |
| `writeback-events.sh [-n] FILE [KIB]` | trace-cmd | What happens between `write()`, `fsync()`, the journal, and the device flush? |
| `dirty-pages.sh SECONDS [INTERVAL]` | `/proc/meminfo` | How much data is dirty or under writeback over time? (CSV) |
| `dcache-lookups.bt COMM` | bpftrace, kprobes | How many lookups hit or miss, in RCU-walk and in ref-walk? |
| `open-latency.bt COMM` | bpftrace, kprobes | How long is the walk of `open()`, with and without a call to the filesystem? |
| `readahead.bt COMM` | bpftrace, tracepoints | How does the readahead window grow? |
| `read-layers.bt COMM` | bpftrace, kprobes | How long do `vfs_read()` and `filemap_read()` take, on a hit and on a miss? |
| `fsync-latency.bt` | bpftrace | How long is `fsync()`, and which requests does it send? |
| `block-latency.bt` | bpftrace, tracepoints | Is the time spent above the device or in the device? |

## Use

Give bpftrace a command with `-c`; it stops when the command ends. `COMM` is the name of the process to watch, at most 15 characters:

```sh
bpftrace readahead.bt -c 'dd if=/mnt/data of=/dev/null bs=4k count=256' dd
./block-latency.bt -c 'fio --name=r --filename=/dev/nvme0n1 --rw=randread --runtime=5'
```

## Check

- `make` checks the syntax of the shell scripts.
- `make check-bpf` asks bpftrace to resolve every probe on the running kernel. Run it in the VM, as root.

## Limits

- Tracepoints are fairly stable between kernel versions. kprobes are not: `do_file_open()`, for example, was `do_filp_open()` before. If a probe is missing, search for the new name in `/sys/kernel/tracing/available_filter_functions`.
- Functions that the compiler inlined, such as `lookup_fast()`, cannot be probed. A function can also be inlined in one caller only: a probe on `vfs_fsync_range()` attaches, but `fsync()` never reaches it, because `do_fsync()` has its own copy. No event is not proof of no call.
- bpftrace 0.23 cannot load a map key such as `cond ? "hit" : "miss"` when the strings differ in length (the kernel verifier refuses it). The scripts use separate branches instead.
- A probe costs time. On a warm path of a few hundred nanoseconds, the probe costs more than the function.
