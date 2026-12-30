# Lab 17: answers

The completed server is `src/05-tinyfs-fuse`. `check.sh` without an argument tests it.

| Task | Function | Point to remember |
|---|---|---|
| 1 | `tfs_map()` | A hole has a length too: the caller advances by it |
| 2 | `tfs_truncate()` | Clear the tail first; an error then leaves the file unchanged |
| 3 | `drop_link()` | The name and the kernel reference are independent: free the inode when both are gone |
| 4 | `do_rename()` | The old parent always loses one link; the new parent gains one only if nothing was replaced |

Task 3, in order: LOOKUP (`nlookup` = 1), OPEN, UNLINK (link count 0, inode kept), WRITE (still
works), RELEASE, FORGET (`nlookup` = 0, link count 0: `forget_one()` frees the inode).

## Questions

1. `tinyfsck.py` finds it after the first unmount, because the rule "zero after the end" is part
   of the format. The differential test needs a longer sequence: shrink, grow, then read from the
   disk and not from the page cache.
2. Unmount sends no FORGET. A file that was unlinked while open, and never forgotten, would stay
   allocated for ever.
3. The third one: with `keep_cache` and the writeback cache, reads are served from the page cache
   of the kernel. This is why the test uses `--drop-caches`, and compares again from the disk.
4. An error in the common code: for example, both could compute the same wrong position for the
   inode table, and agree.
