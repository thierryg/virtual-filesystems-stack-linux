# Lab 12: A mountinfo parser, checked against statmount()

**Objective.** Write a parser that is correct for every legal path, and prove it by comparison with the binary interface.

**Time.** 30 minutes. **Environment.** The lab VM, as root, in `/work`.

## Steps

1. Create difficult mounts: `. labs/lab12/start/hard-mounts.sh`, then read `/proc/self/mountinfo` with `cat -A`.
2. Try the usual one-liner: `awk '{ print $5, $9, $10 }' /proc/self/mountinfo`. Which lines are wrong, and why?
3. Complete the two functions of `start/mntparse.c`:
   - `unescape()`: turn `\040` and the other octal sequences back into characters;
   - `parse_line()`: split the line. The number of optional fields varies, and the source may be empty.
4. Compare with the kernel:

   ```sh
   make -C src/09-mount-api && make -C labs/lab12/start
   labs/lab12/start/mntparse > /tmp/text
   src/09-mount-api/lsmnt -q > /tmp/binary
   diff /tmp/text /tmp/binary && echo identical
   ```

5. Watch changes: run `src/09-mount-api/mntwatch poll 10` in the background, then `mntwatch fanotify 10`. Mount and unmount a tmpfs each time. What does each interface tell you?

## Expected result

`diff` prints nothing, with spaces, tabs, newlines, backslashes, and `#` in the names, with an empty source, and with zero, one, or two optional fields.

## Questions

1. Why can the parser look for `" - "` safely, although a directory can be named `a - b`?
2. `strtok(line, " ")` fails on one of the test mounts. Which one?
3. Your program runs for one minute while containers start and stop. Which IDs may it keep in a table?
4. Which mounts exist in the namespace but appear in neither output?
