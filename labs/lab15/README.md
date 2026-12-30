# Lab 15: Find the slow layer

**Objective**: find which layer delays an application, with observation tools only, and prove it.

**Time**: 45 minutes. **Environment**: lab VM, performance kernel, a shell in the VM.

```sh
VM_KERNEL=perf docker/lab/run.sh
cd labs/lab15
bash start/setup.sh start 1        # then 2, 3, 4
tail -n 3 /tmp/app.log
```

The application `app` reads 4 KiB at a random position of `/dev/lab15`, works for 2 ms, and starts again. In each case it is slow for a different reason. Do not read `setup.sh`, and do not look at `dmsetup table`, `lsmod`, or the cgroup files until you have a conclusion.

## Steps, for each case

1. **Who waits?** `cat /proc/pressure/io`, then `cat /proc/$(pgrep -x app)/stack`.
2. **How long is the call?** `strace -T -e trace=preadv,preadv2 -p $(pgrep -x app)`, a few lines.
3. **Which device?** `ls -l /dev/lab15`, `lsblk`, then `iostat -xy 1 3`. Compare `r_await` with the time of the call.
4. **Cut the path.** Record the block events for two seconds and follow one sector:

   ```sh
   cd /tmp && trace-cmd record -e block:block_bio_queue -e block:block_rq_insert \
       -e block:block_rq_issue -e block:block_rq_complete -e block:block_bio_complete sleep 2
   trace-cmd report | grep ' R' | tail -n 20
   ```

5. **Conclude**: note the interval that holds the time, and the layer.
6. **Confirm**: now you can read the configuration. Remove the cause with one command and check `/tmp/app.log`.

Then write a bpftrace program that prints the average of each interval, and run it on the four cases.

## Expected result

| Case | Interval that holds the time | Evidence | Layer |
|---|---|---|---|
| 1 | | | |
| 2 | | | |
| 3 | | | |
| 4 | | | |

`bash start/setup.sh stop` removes everything. `sh labs/lab15/check.sh` runs the solution on the four cases.

## Questions

1. In one case, every block event is fast, but the call is slow. Where is the time?
2. In which case does `iostat` show the correct device but the wrong cause?
3. Case 3: would a different scheduler help? Test it.
4. Case 4: would a different scheduler help? Why?
5. Which single tool would you copy to a product that has no eBPF and no tracing?
