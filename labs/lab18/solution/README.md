# Lab 18: answers

The completed module is `src/07-tinyfs-kernel/step4`. `check.sh` without an argument tests it.

| Task | Function | Point to remember |
|---|---|---|
| 1 | `tinyfs_get_block()` | Repeat the lookup after `down_write()`: another task can have filled the hole |
| 2 | `tinyfs_setsize()` | Clear the tail, take `invalidate_lock`, empty the page cache, free the blocks |
| 3 | `tinyfs_evict_inode()` | Page cache, blocks, inode on disk, number: in this order |
| 4 | `tinyfs_fsync()` | `simple_fsync_noflush()`, the bitmaps, then `blkdev_issue_flush()` |
| 5 | `tinyfs_truncate_blocks()` | `i_map_sem` first, then `s_alloc_lock`, as in `tinyfs_get_block()` |

## Questions

1. A dirty folio of the file can be written after its block was given to another file: the other
   file is corrupted. A reader can also map the block and see the new owner's data.
2. When the bit is clear, another task can create an inode with this number. It would write the
   same slot of the inode table that the eviction still uses.
3. The name is lost, and sometimes the whole file: the directory block was only in the cache. It is
   not an error: POSIX and Linux require `fsync()` on the directory. The FUSE version keeps the
   name, because `fsync()` on the image writes everything.
4. `tinyfs_get_block()` holds `i_map_sem` and waits for `s_alloc_lock`; the truncate holds
   `s_alloc_lock` and waits for `i_map_sem`. lockdep reasons about classes of locks, not about one
   file. For one file, `i_rwsem` separates `write()` from truncate, and `invalidate_lock` separates
   page faults from truncate, so today the two chains do not meet. Correct it all the same: the
   protection is an accident, and the next caller of `tinyfs_get_block()` can remove it.
5. Reads and writes of different files run in parallel; only allocation is serialized, for a few
   microseconds.
