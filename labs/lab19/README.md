# Lab 19: Find three planted bugs in a module

**Objective**: find three bugs that ordinary use does not reveal, with KASAN and lockdep, and explain each report before you change a line.

**Time**: 25 minutes. **Environment**: lab VM, debug kernel (KASAN, lockdep, kmemleak). Never load this module on your workstation: it corrupts kernel memory.

`start/memofs.c` is a small filesystem in memory. Each file holds a memo of at most 64 bytes, and the file `stats` lists all memos, the last changed first. It compiles without a warning.

## Steps

1. **Use it.** Build the module and run the operations of an application:

   ```sh
   docker/lab/run.sh 'make -s -C labs/lab19/start && sh labs/lab19/start/trigger.sh labs/lab19/start'
   less build/vm/last/run.log
   ```

2. **Read the first report**, before any other. Which two locks? Which function takes them in which order?
3. **Read the second report.** What is the size of the object, which byte was written, and by which function? Find the allocation in the source.
4. **The third bug is hidden.** By default, KASAN prints one report per boot. Boot again with more reports allowed:

   ```sh
   VM_APPEND=kasan_multi_shot docker/lab/run.sh \
       'make -s -C labs/lab19/start && sh labs/lab19/start/trigger.sh labs/lab19/start' > /tmp/log
   grep -E 'trigger|BUG:|WARNING:' /tmp/log
   ```

   Count the reports of step 3 of the script. How many bugs are behind them?
5. **Correct** the three bugs in a copy of the file, one at a time, and run the script after each one.
6. **Verify** your directory:

   ```sh
   VM_APPEND=kasan_multi_shot docker/lab/run.sh 'sh labs/lab19/check.sh labs/lab19/start'
   ```

   The last five checks describe the original bugs: they fail when `start/` is corrected. The first eight must pass.

## Expected result

One line for each bug, before the correction:

| | Report | Object or locks | Function at fault | Cause in one sentence |
|---|---|---|---|---|
| 1 | | | | |
| 2 | | | | |
| 3 | | | | |

## Questions

1. The program did not hang. Why does lockdep report a deadlock?
2. After the first report, `debug_locks` in `/proc/lockdep_stats` is 0. What does this change for the rest of the test?
3. In the KASAN report of step 2, the memory state shows eight `00` and then `fc`. What do these values mean?
4. For the third bug, the first function of the call trace is in `kernel/locking/`. Is the bug there?
5. `trigger.sh` prints a wrong result for one step. On a production kernel, would the result be wrong as well?

## Extra

`extra/` has two short demonstrations of fault injection: a bad block under ext4, and `fail-nth`. See [extra/README.md](extra/README.md).
