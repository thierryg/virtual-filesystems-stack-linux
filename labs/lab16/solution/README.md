# Lab 16 — Answers

`fusedec.py` is the complete decoder and `trace.sh` records the two traces. All output below is from the lab VM (Linux 7.4, libfuse 3.18.3).

## Step 7

| Command | LOOKUP | OPEN | READ | FLUSH |
|---|---|---|---|---|
| first `cat hello` | 1 | 1 | 1 | 1 |
| second `cat hello`, at once | 0 | 1 | 0 | 0 |
| third `cat hello`, 2 seconds later | 1 | 1 | 0 | 0 |

- LOOKUP disappears while the entry timeout of 1 second runs.
- READ happens once: hellofs sets `keep_cache`, so the page stays valid across `open()`.
- FLUSH happens once per mount: hellofs has no such handler, the answer is `ENOSYS`, and the kernel does not ask again.
- The second `cat` also sends one GETATTR. The first read changed the access time, so the kernel marked it as doubtful (`fuse_invalidate_atime()`), and `cat` calls `fstat()`. In the third `cat`, the LOOKUP reply already carries fresh attributes.

## Questions

1. The kernel. A buffered read fills whole pages: here one page of 4096 bytes. The server answers with 14 bytes, which means end of file.
2. The second `read()` starts at offset 14, the known file size. The kernel returns 0 without a request.
3. READDIRPLUS can carry attributes and replace the LOOKUPs, but only if the server supplies them. `hello_readdir()` passes no `struct stat` and no `FUSE_FILL_DIR_PLUS`, so the entry arrives with nodeid 0, and `ls -l` must look up `hello`. mirrorfs fills the attributes: trace it and compare.
4. RELEASE is a background request that belongs to no process: the last reference to an open file can disappear in any context. The server must not use the caller's identity in `release`.
5. It moved the message into a pipe with `splice()`, to avoid a copy of large WRITE data. The message was small, so it then read it from the pipe into memory. This happens when the server has a `write_buf` handler: trace mirrorfs to see it.
