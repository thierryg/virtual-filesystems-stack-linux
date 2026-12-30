# Lab 13. Solution

`reclog.c` has the options, and `bench.sh` measures the five steps:

```sh
bash solution/bench.sh             # all steps, about one minute
RUNS=5 bash solution/bench.sh group
```

| Step | Mechanism | Durability |
|---|---|---|
| 1. Larger writes | Fewer system calls, page cache lookups, and copies of a few bytes | Records in the user buffer are lost if the *process* crashes, not only the system |
| 2. Group commit | One journal commit and its flushes serve many records | The current group is not safe until `fdatasync()` returns |
| 3. Preallocation | See below | None lost, if the reader can detect the end of the valid records |
| 4. Readahead | Fewer round trips, each one larger | Not concerned |
| 5. Dirty limits | The flusher starts earlier, and the writer waits earlier | Better: less data waits in memory |

**Step 3.** `fallocate()` reserves *unwritten* extents. The first write to a block must convert its extent to written, which is a metadata change, so `fdatasync()` commits the journal for that block. A commit that only adds records to a block already written needs no journal. The size does not change either, because `fallocate()` set it. With groups of 1 KiB and blocks of 4 KiB, about one commit in four pays; with groups of 4 KiB, every commit pays. With `-z`, the blocks are already written and the size does not change: `fdatasync()` finds no metadata to commit, and sends only the data and a flush. Databases create their logs this way. The cost is one more write of the whole file, which matters for flash wear.

## Answers

1. No, or almost not. The page cache already merged the small writes: writeback sends full folios in both cases. The gain is CPU time.
2. No. A record is safe only after the `fdatasync()` of its group. The program must delay the message, or say "accepted".
3. The first write to each block converts it from unwritten to written, and this is metadata. `fdatasync()` may skip only the metadata that is not needed to read the data back, such as the modification time.
4. Random reads with short sequential runs: each run starts a large read that nobody uses. On a slow device, these reads also delay the others.
5. `dd` finishes later, because it cannot hide 256 MiB in memory. The data is safe at about the same time in both cases: the device decides. The final flush is short, and the system keeps clean memory.
