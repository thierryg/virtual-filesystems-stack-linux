---
module: 17
title: libfuse examples
part: V
minutes: 120
slides: 20
labs: lab17
kernel: 7.4
---

## Four servers, each with one new difficulty

| Server | API | What is new |
|---|---|---|
| hellofs | high-level | the minimum: four handlers and `fuse_main()` |
| mirrorfs | high-level | file handles, data without copies, cache modes, statistics |
| procstatfs | high-level | generated content, unknown sizes, blocking reads, `poll()` |
| tinyfs | low-level | a disk format, inode lifetime, allocation |

By the end of this module, you can:

- write a server that starts, stops, and reports errors correctly;
- find out from the outside why a FUSE mount is slow or wrong;
- explain two real bugs that come from the design of FUSE and not from the server;
- read tinyfs well enough to complete it in Lab 17 and port it in Module 18.

::: notes
The sources are src/01-hellofs-fuse, src/02-mirrorfs-fuse, src/03-procstatfs-fuse, and src/05-tinyfs-fuse with src/04-tinyfs-common. Each directory has a README.md and a Makefile. The outputs in this module come from the lab VM: Linux 7.4 debug kernel, libfuse 3.18.3. Counts and error codes are repeatable. Durations come from a debug kernel in a virtual machine: compare them with each other, never with real hardware. All servers define FUSE_USE_VERSION as 317, the first version that has fuse_set_feature_flag(). The course uses the high-level API for the first three because their trees are generated or borrowed, and the low-level API for the one that owns its inodes.
:::

## hellofs: a filesystem is four functions

<!-- include: src/01-hellofs-fuse/hellofs.c:40-55 lang=c -->

The other three are `readdir`, `open`, and `read`. An error is a **negative** errno value.

::: notes
The st argument arrives zeroed, so the handler sets only what it knows. Without use_ino, libfuse replaces st_ino by its own number; owner 0 and time 0 are simply what the zeroed structure says. The path always starts with a slash and is relative to the mount. A handler that is missing gives ENOSYS or a sensible default: an absent open succeeds, an absent write gives ENOSYS. The read handler returns the number of bytes, and zero at the end of the file; a short count in the middle of a file is an error of the server, because the kernel then assumes that the file ends there. hello_open() sets keep_cache since the text never changes: from the second open on, the page cache answers and the server sees no READ.
:::

## fuse_main() runs everything around your handlers

1. Parse `-f`, `-d`, `-s`, `-o`, after your own `fuse_opt_parse()`
2. Mount, through `fusermount3` when not root
3. Become a daemon, unless `-f` or `-d`: `fork()`, working directory `/`
4. Run the loop: `init()`, requests; SIGTERM, SIGINT, and SIGHUP leave it
5. Unmount, `destroy()`, and return 0, or a code from 1 to 8 that names the failed step

::: warning
Start threads and open sockets in `init()`, not in `main()`: `fork()` keeps only the calling thread. Resolve relative paths in `main()`: the daemon changes its directory.
:::

::: notes
The code is fuse_main_real() in lib/helper.c. The normal end is fusermount3 -u or umount: the kernel closes the connection, read() on /dev/fuse returns ENODEV, and the loop ends without error. A signal ends the loop from the other side, and the server unmounts itself. If a file is still open at that moment, its user gets ENOTCONN afterwards. kill -9 leaves the mount in place with no server: every access fails with ENOTCONN until fusermount3 -u -z removes it. procstatfs shows one more trap: a handler that waits for an event must also check fuse_session_exited(), or SIGTERM waits for the blocked thread. mirrorfs opens the lower directory before it daemonizes, so a wrong path is reported on the terminal and in the exit status.
:::

## mirrorfs: a loopback that keeps descriptors, not paths

- The root is one `O_PATH` descriptor; every path becomes an `*at()` call relative to it
- `open()` stores the lower descriptor in `fi->fh`; read and write never use the path

With the writeback cache, the kernel decides what to read and write:

<!-- include: src/02-mirrorfs-fuse/mirrorfs.c:239-248 lang=c -->

::: security
Handlers run with the server's credentials: add `default_permissions`, or check access yourself.
:::

::: notes
Two flags change. A process that opened the file write-only may write half a page; the kernel then reads the rest of that page through the same handle, so the server needs O_RDWR. With O_APPEND, Linux ignores the offset that pwrite() receives and appends, which would put a delayed page at the wrong place; the kernel computes the final offset itself, so the server removes the flag. O_DIRECT is removed because the request buffer of libfuse is not aligned as the lower filesystem requires. nullpath_ok tells libfuse that handlers with a file handle do not use the path: it then passes NULL when the file has no name any more. After mkdir() or create() by root, the server gives the new object to the caller with fchownat(), using fuse_get_context().
:::

## read_buf() describes data instead of copying it

<!-- include: src/02-mirrorfs-fuse/mirrorfs.c:300-307 lang=c -->

libfuse then moves the bytes: `splice()` from the file to `/dev/fuse`, or `pread()` and `writev()`.

::: notes
The counterpart is mirror_write_buf(): its argument describes either memory or a pipe that already holds the data, and fuse_buf_copy() chooses splice() or an ordinary write. FUSE_BUF_FD_SEEK means that pos is valid, so the shared file position is not used. The handler returns before the I/O happens, which has two consequences. An error of the lower read is reported by libfuse, not by the handler. The time that mirrorfs measures for read covers only the description; use the block layer or strace -T to time the transfer. Splice needs whole pages and a pipe of sufficient size. The option nosplice lets you measure whether it helps on your hardware: for small files it usually costs more than it saves.
:::

## Statistics turn a guess into a number

```text
write-through                                     writeback cache
operation       calls        bytes                operation       calls        bytes
getattr             2            0                getattr             3            0
create              1            0                utimens             1            0
write             256      1048576                create              1            0
flush               2            0                write               1      1048576
release             1            0                flush               2            0
fsync               1            0                release             1            0
                                                  fsync               1            0
```

Same work, `dd bs=4k count=256 conv=fsync`, in two cache modes.

::: notes
Output of the lab VM; the errors and avg_us columns are left out here. Each write() became one WRITE request in the first case. In the second, 256 calls became one request of 1 MiB, sent at fsync(). The operation utimens is new: with the writeback cache the kernel owns mtime, and must tell the server at the end. The two flush calls have a simple reason: dd duplicates the descriptor of its output file, so it closes the file twice. To read the counters of a live mount, use getfattr --only-values -n user.mirrorfs.stats on the root; setfattr -n user.mirrorfs.reset sets them to zero. The option stats=FILE writes the same table at unmount. In the code, the macro TIMED wraps each system call, and one X-macro list generates both the enum and the names, so an operation cannot be counted under the wrong name.
:::

## The writeback cache delays and merges writes

![D17-3. write() in mirrorfs, with and without the writeback cache](../diagrams/mermaid/D17-3-mirrorfs-write.mmd)

::: notes
The upper half is fuse_perform_write() in fs/fuse/file.c: the data goes into the page cache and into a WRITE request, and write() returns after the reply. An application that writes 4 KiB at a time pays one round trip for each call. The lower half uses iomap_file_buffered_write(), and later fuse_writepages() builds requests of up to max_pages. Three moments trigger it: the writeback timers, fsync(), and close(), since fuse_flush() writes dirty data before it sends FLUSH. What does the application lose? An error of the lower filesystem, such as ENOSPC, no longer reaches write(); it appears at fsync() or close(). What does the server lose? It no longer knows the current size and mtime, and it cannot change the file behind the mount.
:::

## procstatfs: generated files need direct_io

The size is unknown until the content exists, so `getattr` reports 0.

```text
$ stat -c '%s bytes' /mnt/p/memory; cat /mnt/p/memory
0 bytes
total_kib 1662356
available_kib 1509040
dirty_kib 4
used_percent 9.2
$ # the same server with -o cached, that is, without direct_io
$ cat /mnt/p/memory | wc -c
0
```

- Take the **snapshot at `open()`**: two reads of one open file must see one version
- `direct_io` sends every `read()` to the server, and a reply of 0 bytes ends the file

::: notes
Output of the lab VM. Without direct_io, the buffered read compares the offset with i_size, finds 0, and returns end of file: the server never receives a READ. With direct_io, fuse_direct_IO() in file.c sends the request whatever the size, and the reply decides. The kernel's own /proc has the same size 0, but its read method is called directly, so it needs no flag. take_snapshot() writes the whole text into memory with open_memstream() at open(), as single_open() does for seq_file. A tool that trusts st_size, such as an old backup program, still copies nothing: that is a property of the interface, not a bug. The alternative is to generate the content in getattr() and report the true size, which costs a generation for each ls -l and can be wrong at the next read.
:::

## Blocking reads need interrupts, poll() needs notifications

<!-- include: src/03-procstatfs-fuse/procstatfs.c:332-342 lang=c -->

- `poll()` in the kernel sends POLL once, then sleeps
- The server keeps the handle `ph`, and calls `fuse_notify_poll()` at the next event
- The kernel wakes the sleeper, which sends POLL again and receives the new state

::: notes
The kernel side is fuse_file_poll() in file.c, and the notification is FUSE_NOTIFY_POLL, a message with unique 0. The library passes ph only when somebody really waits; the server owns it, and must destroy the previous one, or it leaks for each call. The other half of the title is wait_for_tick(): a read of /ticks sleeps in the server. When the user presses Ctrl-C, the signal goes to the application, and the kernel sends INTERRUPT. libfuse delivers it only with cfg->intr, as a signal to the thread of the handler, and fuse_interrupted() reports it. The program poll_ticks.c in the same directory tests this path, and test.sh interrupts a blocked reader. A handler that blocks also occupies one of the ten threads: with many readers, use the low-level API and reply later.
:::

## Case study 1: mmap() fails with ENODEV

**Symptom.** Programs that map their files, such as SQLite in WAL mode or a linker, fail on a mount that works for everything else.

```text
mirrorfs options         mapping      result
(default)                MAP_SHARED   ok: hello mmap
,direct                  MAP_SHARED   ENODEV
,direct                  MAP_PRIVATE  ok: hello mmap
,direct,direct_mmap      MAP_SHARED   ok: hello mmap
```

**Cause.** `direct_io` keeps no page cache, and a shared mapping **is** the page cache.

**Fix.** Set `FUSE_CAP_DIRECT_IO_ALLOW_MMAP` (Linux 6.6, libfuse 3.17), or do not use `direct_io` for that file.

::: notes
Reproduced in the lab VM with src/02-mirrorfs-fuse/case-mmap.sh. The test is in fuse_file_mmap(), fs/fuse/file.c: for a file with FOPEN_DIRECT_IO and a mapping with VM_MAYSHARE, it returns -ENODEV unless fc->direct_io_allow_mmap is set. A read-only MAP_SHARED mapping fails as well, which surprises people. A private mapping is allowed: the kernel first drops the cached pages of the file, then maps. With the capability, the mapping uses the page cache, while read() and write() go to the server. The kernel writes back and invalidates the range around each direct request, but a server that changes the file by itself remains invisible to the mapping. The flag is a promise that the application accepts this weaker coherence.
:::

## Case study 2: two hard links, two versions of one file

```text
== mirrorfs writeback                             (b is a hard link to a: "old-data")
a written, still open:   b='old-data'  lower='old-data'
a closed:                b='new-data+'  a='new-data+more'
inode cache dropped:     b='new-data+more'
```

- `a` and `b` are one file, with one inode number in `stat`
- The high-level API numbers **paths**: two nodeids, so two kernel inodes and two page caches
- Writeback cache: the new data stays in the cache of `a` until it is flushed, and `b` keeps its old **size** even after that

**Fix.** Use the low-level API with one nodeid for each file, or do not enable the writeback cache.

::: notes
Reproduced in the lab VM with case-hardlink.sh, with all timeouts set to 0; the debug output shows NODEID 2 for a and NODEID 3 for b. Without the writeback cache, all three lines show the new data. The first line is a delay: the new data is in the page cache of a only. The second line is worse, since it does not repair itself. The data of b is read again, but its size is not: with the writeback cache, fuse_change_attributes_i() in fs/fuse/inode.c keeps the i_size of the kernel and ignores the size from the server. The reader gets 9 bytes, a truncated file, until the inode leaves the cache. The library finds nodes by parent and name in find_node(), lib/fuse.c; the kernel finds inodes by nodeid only, in fuse_iget(). use_ino changes what stat() prints, not the nodeid. tinyfs has no such problem: its nodeid is the inode number.
:::

## tinyfs is a complete disk filesystem in five areas

![D17-1. tinyfs disk layout: super block, inode bitmap, block bitmap, inode table, and data, with the content of one inode and one directory block](../diagrams/svg/D17-1-tinyfs-layout.svg)

::: notes
The definition is src/04-tinyfs-common/tinyfs_format.h, shared by mkfs.tinyfs, the server, and the kernel module. Two counts, blocks and inodes, determine the whole layout: tinyfs_compute_layout() is the only code that places the areas, and a reader compares its result with the positions in the super block. That single test rejects every image with overlapping areas. The structures have fixed-size little-endian fields and no hidden padding, and _Static_assert checks their sizes at compile time. Sixteen extents per inode keep the code short; a fragmented file therefore hits a limit and gets EFBIG. There is no journal: after a crash, the state flag says that the image was not unmounted cleanly, and tinyfsck.py must check it. The checker is written in Python from the description, not from the C code, so that one misunderstanding does not hide in both.
:::

## The server keeps two kinds of state

![D17-2. tinyfs structures: what is on disk, and what exists only in the memory of the server](../diagrams/mermaid/D17-2-tinyfs-structures.mmd)

::: notes
The metadata areas are mapped with mmap(), so the inode table is an array: tfs_iget() checks a slot and returns a pointer into the mapping. Changing an inode changes the page cache of the image, and fsync() on the image writes data and metadata together. disk.c knows nothing of FUSE, and server.c knows nothing of bitmaps: that boundary, tinyfs.h, is what Module 18 reuses. Two things exist only in memory. The free counters are recomputed at mount, since a counter on disk may be wrong after a crash. The nlookup array counts kernel references, one 64-bit counter per inode. The nodeid is the tinyfs inode number, and 1 is the root on both sides, so no translation table is needed.
:::

## Mapping: from a block of the file to a block of the disk

<!-- include: src/05-tinyfs-fuse/disk.c:398-413 lang=c -->

The answer is a **run**: a start and a length, so one call covers many blocks. `phys` 0 is a hole.

::: notes
Every disk filesystem has this function: ext4_map_blocks(), or the iomap_begin() method that Module 18 writes. Reading a hole returns zeros without any disk access; op_read() points to a page of zeros. Writing calls tfs_map_create(), which allocates at the block after the previous extent if it is free, and merges the new extent with its neighbors. Sequential writes therefore keep one extent. A new block holds old data, so op_write_buf() clears the part that the write does not cover before it extends the size: otherwise another user's deleted data would become readable. Truncate has the opposite duty: it clears the end of the last block, so that a later extension shows zeros. The checker verifies this rule.
:::

## An unlinked file survives until the last FORGET

<!-- include: src/05-tinyfs-fuse/server.c:279-287 lang=c -->
<!-- include: src/05-tinyfs-fuse/server.c:89-92 lang=c -->

- `op_unlink()` removes the name; the inode is freed only if the kernel has no reference
- `op_destroy()` frees what is left, because unmount sends no FORGET

::: notes
Compare with Module 02: this is iput_final() and evict_inode() in user space, with nlookup in the role of the inode cache. get_entry() adds one for each reply that carries an entry: lookup, create, link, and each READDIRPLUS entry that fits in the buffer. reply_entry() handles a detail that many servers miss: if fuse_reply_entry() fails because the caller was interrupted, the kernel never got the reference, so the server takes it back. i_generation changes each time a slot is reused; the pair of nodeid and generation lets the kernel detect an old reference. The high-level API hides all this and renames the open file to a .fuse_hidden name instead, which other clients of the same directory can see.
:::

## Debug from the outside before you add printf()

| Question | Tool |
|---|---|
| Which requests arrive, with which result? | `server -d mnt`, or `strace -f -p PID` |
| Which requests, on a system in production? | tracepoints `fuse:fuse_request_send`, `fuse:fuse_request_end` |
| Is the server stuck? | `/sys/fs/fuse/connections/N/waiting` stays above 0 |
| Where is it stuck? | `gdb -p PID`, then `thread apply all bt` |
| How do I free the callers? | write 1 to `.../N/abort` |
| Is my memory handling correct? | `make SAN="-fsanitize=address,undefined"`, then run in the foreground |

```text
  PID STAT WCHAN                 COMMAND
  141 D    request_wait_answer   cat /mnt/m/hello        # after kill -9
```

::: notes
The output is from the lab VM. mirrorfs served a mount of hellofs, and hellofs was stopped with SIGSTOP, so the request of cat was inside mirrorfs: kill -9 did not end cat, and waiting was 1 for both connections. A write to abort ended it at once, and later accesses gave "Transport endpoint is not connected". When the server has not read the request yet, kill -9 works, because the kernel can still remove the request from its queue. The directory needs mount -t fusectl none /sys/fs/fuse/connections, which systemd does on most distributions. Each entry has the minor number of the mount in /proc/self/mountinfo. The option -d keeps the server in the foreground and prints opcode, nodeid, sizes, and result. The tracepoints need no restart. AddressSanitizer works with FUSE servers as with any program; the servers of this module pass their tests with it.
:::

## Other languages speak to libfuse, or to the kernel

| Language | Package | Level |
|---|---|---|
| Python | pyfuse3 | low-level API of libfuse 3, asynchronous |
| Python | mfusepy, from the fusepy family | high-level API, through `ctypes` |
| Rust | fuser | the protocol in Rust, inode-based |
| Rust | fuse-backend-rs | the protocol for FUSE and virtiofs daemons |
| Go | go-fuse | the protocol in Go, inode and path layers |

::: note
**Not run for this course.** Check the state of each project, its protocol version, and its license before you choose.
:::

::: notes
This slide comes from general knowledge of these projects, and nothing on it was executed in the lab VM. The important distinction is between bindings and implementations. A binding calls libfuse, and gets new features when both libfuse and the binding support them. An implementation speaks the protocol on /dev/fuse itself, uses only fusermount3 for the mount, and decides alone when it supports passthrough or io_uring. The concepts of this module hold in every case: nodeids, lookup counts, timeouts, and errno values, because they belong to the kernel protocol. Python is fine for a prototype or a metadata-heavy cloud backend, where the network dominates. Rust removes the memory errors that the sanitizers of the previous slide look for, and not the protocol errors, such as a missing reply or a wrong count.
:::

## Lab 17: let a reference filesystem find your bugs

**Differential testing**: run the same random operations on tinyfs and on a trusted filesystem, then compare.

1. Compare each result: return value, errno, data read
2. Compare the final trees: names, types, sizes, link counts, contents
3. Unmount, and run `tinyfsck.py --strict` on the image
4. On a difference, replay the same seed and shorten the sequence

**Objective.** Complete the missing parts of tinyfs in user space until the differential test and the consistency check pass.

::: notes
A hand-written test checks what its author thought of; a random sequence combines rename, truncate, and holes in ways that nobody plans. Three rules make it useful. The seed is printed, so a failure can be replayed. The reference is a different implementation, here a kernel filesystem. Known differences are excluded on purpose and in writing, for example inode numbers, directory sizes, and the limits of tinyfs. The consistency checker catches what comparison cannot: a leaked block or a wrong bitmap has no visible effect until the disk is full. fsx and fsstress from the xfstests project use the same idea for kernel filesystems; Module 21 covers them. The instructions are in labs/lab17/README.md.
:::

## Key takeaways

- The high-level API gives a working filesystem in about a hundred lines
- Keep a descriptor in `fi->fh`, and describe data with `read_buf()` and `write_buf()`
- Generated files: snapshot at `open()`, size 0, `direct_io`
- Count requests per operation: it explains most performance surprises
- Shared `mmap()` and `direct_io` exclude each other unless you enable a capability
- The path API makes one inode for each **name**; the low-level API lets you make one for each **file**
- Test against a reference with random operations, and check the disk with independent code

::: notes
The four servers form a path. hellofs shows the calls, mirrorfs the data path, procstatfs the waiting, and tinyfs the ownership of inodes. The two case studies share a lesson: both failures come from a contract between the kernel's caches and the server, and neither is visible in the server's log. Look at which cache holds the data, and who may change it. Module 18 takes tinyfs into the kernel: the disk code keeps its ideas, and server.c is replaced by VFS methods.
:::

## Quiz

1. Your server starts a thread in `main()`, and the thread never runs once the server is a daemon. Why?
2. `cat` prints nothing from a generated file, although `read` was never called. What is missing?
3. Why does a server open files with `O_RDWR` when the application asked for `O_WRONLY`?
4. Two hard links of one file have different sizes. Which two choices together cause it?
5. In tinyfs, what would happen if `op_unlink()` freed the inode at once?

::: notes
1. fuse_main() calls fork() to become a daemon, and only the calling thread exists in the child. Create threads in init().

2. direct_io in the open reply. With the page cache, the kernel trusts the size 0 from getattr and returns end of file without asking.

3. For the writeback cache: a partial write to a page makes the kernel read the rest of that page through the same handle.

4. The path-based API, which gives each name its own kernel inode, and the writeback cache, which keeps new data in the page cache of one of them and makes the kernel ignore the size that the server reports for the other.

5. A process with the file open would read freed blocks, or those of a new file that received the same inode and blocks. The kernel would later send FORGET for an inode that already belongs to someone else.
:::
