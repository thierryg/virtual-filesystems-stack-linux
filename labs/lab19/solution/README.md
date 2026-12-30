# Lab 19: answers

`memofs.c` in this directory is the corrected module. Compare it with `diff -u start/memofs.c solution/memofs.c`.

| | Report | Object or locks | Function at fault | Cause |
|---|---|---|---|---|
| 1 | lockdep: possible circular locking dependency | `memo->lock` and `nsb->lock` | `memofs_write()` | It takes the lock of the list while it holds the lock of the memo; `memofs_stats_show()` nests them the other way |
| 2 | KASAN: slab-out-of-bounds, write of size 1 | 64-byte text buffer, from `memofs_create()` | the allocation, seen in `memofs_write()` | A full memo has 64 characters and a NUL: 65 bytes |
| 3 | KASAN: slab-use-after-free | the 192-byte `struct memo`, then its text | `memofs_unlink()` | `unlink()` removes a name. The open file still uses the inode and its private data |

## Corrections

1. `memofs_write()` releases the lock of the memo, then takes the lock of the list. The order is written in a comment above `memofs_sb()`. The other valid correction, the list lock first in both functions, makes every write wait for a reader of `stats`.
2. Allocate `MEMO_MAX + 1` bytes.
3. Free the memo in `evict_inode()`, which runs after the last reference to the inode is gone.

## Questions

1. lockdep records the order of each pair of lock classes, on every task, since the boot. It found both orders, at different times, in the same or in different tasks. A deadlock needs only bad timing.
2. lockdep is off until the next boot. Later lock errors are not reported, and silence proves nothing. KASAN does the same: its first report calls `add_taint()` with `LOCKDEP_NOW_UNRELIABLE`. For this reason, `check.sh` tests the correct module first, and then checks that lockdep is still on.
3. Each byte of shadow memory describes 8 bytes. `00`: all 8 are valid. `fc`: slab redzone. 8 × 8 = 64 valid bytes, and the write went to the first byte after them. `fb` is freed memory.
4. No. The mutex is a member of the freed structure, so the lock code is the first to touch it. Read down to the first function of your module, then read "Freed by task": it names `memofs_unlink()`.
5. Often not. Without KASAN, the freed memory usually keeps its content until something else gets it, so the read returns the expected text on a quiet machine, and another user's data on a busy one. This is the reason to test with KASAN and not with the result alone.
