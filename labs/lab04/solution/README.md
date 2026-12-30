# Lab 04: answers

`durable.c` in this directory is the complete program. The other files are the same as in `start/`.

1. A folio counts as "writeback" from the submission of its bio until the completion. The flusher submits much faster than the device writes, so most of the dirty data is already in flight.
2. The journal thread, `jbd2/vda-8`. The process that called `fsync()` wakes it and waits for the commit.
3. They disappear. The block layer removes the flush and the FUA flag when `queue/write_cache` says "write through". An `fsync()` then sends only the data and the journal blocks.
4. The `fsync()` of the directory makes the new entry durable, so it must come after the change. Before the rename it would only make the temporary name durable.
