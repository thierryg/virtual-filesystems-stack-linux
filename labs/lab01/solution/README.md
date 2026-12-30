# Lab 01: answers

The table is in `layers.tsv`. A few functions deserve a comment:

- `generic_file_read_iter()` has "file" in its name but is page cache code, in `mm/filemap.c`.
- `ext4_mpage_readpages()` is the ext4 copy of a generic helper. It builds the bio itself.
- `blk_finish_plug()` is where the request really leaves: the bio waited in the plug list of the task.

1. The first call goes through `file->f_op->read_iter`, so that ext4 can choose between DAX, direct, and buffered I/O. The page cache code is generic, so on a miss it needs ext4 again, through `a_ops->readahead`, to find the blocks.
2. Under `filemap_get_pages()`, in `io_schedule()`. The duration of this call is much larger than all others. The functions between them in the source, `filemap_update_page()` and `folio_put_wait_locked()`, do not appear because the compiler inlined them.
3. The read of page 0 opens a readahead window of 4 pages, so 16 KiB, because the request of one page is multiplied by 4. The number is in the `block_rq_issue` event if you enable it.
4. `rw_verify_area()` and `security_file_permission()`. The permission bits of the file are not checked again: this was done at `open()`.
