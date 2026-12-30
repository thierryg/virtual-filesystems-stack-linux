---
module: 16
title: FUSE and libfuse architecture
part: V
minutes: 120
slides: 24
labs: lab16
kernel: 7.4
---

## FUSE turns filesystem methods into messages for a process

- `fs/fuse/` is a kernel filesystem without storage: each method becomes a request on `/dev/fuse`
- A user-space **server** answers: SSHFS, a cloud drive, an archive, or a prototype of your own
- libfuse is the reference library for writing that server

By the end of this module, you can:

- read the protocol, and predict which requests a system call causes;
- choose between the two libfuse APIs, and the right cache mode;
- say what passthrough, `io_uring`, and zero-copy change, and what they require;
- explain what an unprivileged user can and cannot do with a FUSE mount.

::: notes
FUSE means Filesystem in Userspace. The kernel part has existed since Linux 2.6.14; in 7.4 it is about 23,000 lines, virtiofs and CUSE included. The VFS sees an ordinary filesystem: struct file_system_type fuse_fs_type in fs/fuse/inode.c, with inode, dentry, and address space operations as in Module 02. Only the last step differs: instead of a bio, the filesystem sends a message and sleeps until a process answers. Everything in this module follows from that sleep: performance, because a request costs context switches; correctness, because caches avoid requests and can be stale; and security, because the process that answers may be hostile or dead.
:::

## Three programs cooperate, and only one is yours

![D16-1. FUSE architecture: an application, the kernel module, and the server process with libfuse; passthrough and io_uring are optional paths](../diagrams/graphviz/D16-1-fuse-architecture.dot)

::: notes
Follow the numbers. The application calls the VFS, the VFS calls a method of fs/fuse, and the method builds a struct fuse_args that fuse_chan_send() in fs/fuse/dev.c queues. A libfuse thread reads the request, calls your handler, and writes the reply. In 7.4 the transport is a separate object, struct fuse_chan in fuse_dev_i.h, distinct from struct fuse_conn, which holds what the filesystem negotiated. The same split serves /dev/fuse, io_uring, and virtiofs. The dashed lines are options that avoid part of the path: passthrough skips the server for data, and io_uring replaces the read() and write() pair. fusermount3 is needed only when the server is not privileged.
:::

## A mount binds one open `/dev/fuse` to one superblock

1. The server opens `/dev/fuse`: a new descriptor, not connected to anything
2. `mount("fuse")` with `fd=N`, `rootmode=`, `user_id=`, `group_id=`
3. `fuse_fill_super()` attaches the descriptor to a new `struct fuse_conn`
4. The kernel sends `FUSE_INIT`; other requests wait for the reply

| Who mounts | How |
|---|---|
| root, or root of a user namespace | the `mount()` family, called by libfuse |
| any other user | `fusermount3`, setuid root, mounts and passes the descriptor back over a socket |

When the last descriptor closes, the connection is aborted: a server that dies never blocks its users.

::: notes
fuse_opt_fd() in fs/fuse/inode.c refuses a descriptor that was opened in another user namespace than the one of the mount. The type of the mount is fuse, or fuse.subtype: libfuse sets the subtype from the program name, so /proc/mounts shows fuse.hellofs. fuse_dev_release() in dev.c ends the requests that the dying server had accepted, and calls fuse_chan_abort() when no other descriptor is left. Applications then get ENOTCONN, "Transport endpoint is not connected", until someone unmounts. In 7.4 the INIT exchange can also be synchronous: with the FUSE_DEV_IOC_SYNC_INIT ioctl, mount() returns only when the server has answered. libfuse 3.18.3 does not use that ioctl.
:::

## Every message starts with a fixed header

```c
/* include/uapi/linux/fuse.h */
struct fuse_in_header {		/* kernel to server, 40 bytes */
	uint32_t len, opcode;
	uint64_t unique;		/* identifies the request */
	uint64_t nodeid;		/* inode, chosen by the server; root is 1 */
	uint32_t uid, gid, pid;		/* who asks */
	uint16_t total_extlen, padding;	/* extensions, in units of 8 bytes */
};
struct fuse_out_header {	/* server to kernel, 16 bytes */
	uint32_t len;
	int32_t error;			/* 0 or -errno */
	uint64_t unique;		/* copied from the request */
};
```

One `read()` returns one whole request. One `write()` must carry one whole reply.

::: notes
The listing groups fields of the same type on one line; the real header declares each one alone. Ordinary requests have even unique values, because fuse_get_unique_locked() adds FUSE_REQ_ID_STEP, which is 2; the ID of an interrupt is the ID of its target with bit 0 set. Bit 63, FUSE_UNIQUE_RESEND, marks a request that was sent again after FUSE_NOTIFY_RESEND, for servers that recover from a crash. A reply with unique 0 is a notification: the error field then holds the notification code. fuse_dev_do_write() rejects a reply whose length does not match the size passed to write(), an error outside -511 to 0, and an unknown unique value. A pid of 0 means that the caller lives in a PID namespace that the server cannot see.
:::

## Fifty opcodes, a few families

| Family | Opcodes | Remark |
|---|---|---|
| Session | INIT, DESTROY, INTERRUPT | DESTROY: `fuseblk`, virtiofs |
| Names | LOOKUP, CREATE, MKDIR, UNLINK, RENAME2, LINK | return a `nodeid` |
| Lifetime | FORGET, BATCH_FORGET | no reply |
| Attributes | GETATTR, SETATTR, STATX | SETATTR also truncates |
| Files | OPEN, READ, WRITE, FLUSH, FSYNC, RELEASE | `fh` belongs to the server |
| Directories | OPENDIR, READDIR, READDIRPLUS, RELEASEDIR | PLUS: lookups too |
| Space | FALLOCATE, LSEEK, COPY_FILE_RANGE_64 | optional |

`-ENOSYS` means "never ask again" for most optional operations.

::: notes
The list is enum fuse_opcode. FLUSH is sent for each close() of a descriptor, so several times for a file that was duplicated or inherited, and its error reaches close(). RELEASE is sent once, after the last reference disappears, in the background, and its error is lost. FSYNC is the only one of the three that promises durability. The ENOSYS convention is a real optimization: fuse_file_open() in file.c sets fc->no_open after ENOSYS, and later opens cost no request at all. The FUSE_NO_OPEN_SUPPORT flag of the kernel only announces this behavior. The flags are per connection, so an ENOSYS returned once by mistake disables the operation until the next mount. STATX exists since protocol 7.39 and is used only when the birth time is asked for.
:::

## FUSE_INIT fixes what both sides may use

- The kernel offers version 7.47 and a set of flags; the server replies with the subset it wants
- Same major version required; both use the smaller minor version
- Limits: `max_write`, `max_pages`, `max_readahead`, `max_background`, `request_timeout`

```c
static void *my_init(struct fuse_conn_info *conn, struct fuse_config *cfg)
{
	if (!fuse_set_feature_flag(conn, FUSE_CAP_WRITEBACK_CACHE))
		fuse_log(FUSE_LOG_WARNING, "no writeback cache\n");
	conn->max_write = 256 * 1024;
	conn->request_timeout = 60;		/* seconds; libfuse 3.18 */
	return NULL;
}
```

::: warning
A flag does nothing until the server sets it. Check the return value: an older kernel does not offer every flag.
:::

::: notes
The two sides are fuse_new_init() and process_init_reply() in fs/fuse/inode.c, and _do_init() in lib/fuse_lowlevel.c. Flags above bit 31 travel in flags2 and need FUSE_INIT_EXT. libfuse 3.18.3 speaks protocol 7.45, so it cannot enable what 7.46 and 7.47 added, whatever the kernel offers. It turns on by default: asynchronous read, automatic data invalidation, asynchronous direct I/O, atomic O_TRUNC, and READDIRPLUS when the handler exists. It leaves off: the writeback cache, splice for writes, passthrough, and shared mmap() with direct I/O. fuse_set_feature_flag() exists since 3.17; older code sets bits in conn->want after testing conn->capable. libfuse refuses the mount with EPROTO when the server wants a flag that the kernel did not offer.
:::

## One uncached read() costs two context switches or more

![D16-2. One buffered read() through FUSE: the application sleeps while a libfuse thread reads the request, runs the handler, and writes the reply](../diagrams/mermaid/D16-2-read-through-fuse.mmd)

::: notes
In 7.4 the page cache side uses iomap: fuse_readahead() and fuse_read_folio() in file.c call iomap_readahead() and iomap_read_folio() with fuse_iomap_next(), and fuse_iomap_read_ops adds folios to one READ request until max_pages is reached. Readahead sends the request in the background, so a sequential reader often finds its data already there. The reply is copied from the buffer of the server into the folios by fuse_copy_args(), or moved with splice. A cache hit never leaves the kernel and costs the same as on ext4. That is the key to FUSE performance: the price is per request, not per byte. Make requests larger, or avoid them. __fuse_request_send() uses wake_up_sync() to hint that the caller is about to sleep.
:::

## A request moves through three queues

| Queue | Holds | Limit |
|---|---|---|
| `fch->bg_queue` | background requests over the limit | `max_background`, 12 by default |
| `fiq->pending` | requests that no thread has read yet | none |
| `fpq->processing[]` | requests in the server, hashed by `unique` | none |

- **Synchronous** requests (LOOKUP, GETATTR, write-through WRITE): the caller sleeps
- **Background** requests (readahead, writeback, asynchronous direct I/O, RELEASE): a callback ends them
- INTERRUPT goes first; FORGETs and requests then take turns
- Above `congestion_threshold` (9 by default), optional readahead and background writeback stop

::: notes
The state is a set of bits in enum fuse_req_flag, fuse_dev_i.h: FR_PENDING, then FR_SENT, then FR_FINISHED. flush_bg_queue() in dev.c moves requests from bg_queue to pending while active_background is below the limit. When num_background reaches max_background, fch->blocked is set, and the next task that needs a background request sleeps in fuse_get_req(). The defaults are small for a server backed by a network: raise max_background, and the threshold with it, when latency is high. An unprivileged server is capped by the module parameters max_user_bgreq and max_user_congthresh. fuse_dev_do_read() alternates forgets and requests with a small counter, forget_batch, so that a burst of evictions cannot starve the applications.
:::

## Interrupt, abort, and timeout handle a slow server

| Event | Effect |
|---|---|
| Signal, request not read yet | a fatal signal removes it; others wait |
| Signal, request already in the server | INTERRUPT is sent; the caller **still waits for the reply** |
| `umount -f`, or a write to `abort` | every request ends with an error, now |
| Request timeout | the kernel aborts the connection by itself |

```sh
echo 1 > /sys/fs/fuse/connections/$MINOR/abort
sysctl fs.fuse.default_request_timeout=60 fs.fuse.max_request_timeout=300
```

::: embedded
Set a default timeout on products: without one, a hung server leaves its callers in state D.
:::

::: notes
request_wait_answer() in dev.c has three waits: interruptible, then killable, then uninterruptible. The last one explains the classic symptom: kill -9 does not end the process, because its request is in the server. A handler should therefore honor interrupts, with fuse_interrupted() or fuse_req_interrupt_func(). The high-level API ignores them unless the intr option is set. The timeout code is req_timeout.c: fuse_check_timeout() runs every 15 seconds and aborts the whole connection, not only the late request. The smallest timeout is 15 seconds, and both sysctls default to 0, which means none. The detection can be up to 15 seconds late. The timeout does not apply to virtiofs. The directory name under connections is the device number of the mount; mount it with mount -t fusectl if it is empty. In the lab VM, a server stopped with SIGSTOP and a timeout of 15 gave ECONNABORTED after 15 seconds.
:::

## libfuse offers a path API and an inode API

| | High-level, `fuse.h` | Low-level, `fuse_lowlevel.h` |
|---|---|---|
| Object | a path, `"/a/b"` | an inode number, `fuse_ino_t` |
| Handler result | return value, 0 or `-errno` | `fuse_reply_*()`, exactly once, from any thread |
| Name and inode table | kept by libfuse | yours, with LOOKUP and FORGET |
| Rename of a directory | paths change: libfuse locks the tree | nothing to do |
| Hard links | two paths, two inodes | one inode |
| Passthrough | not possible | `fuse_passthrough_open()` |
| Good for | small tools, generated files | disk filesystems, network clients, kernel ports |

::: notes
The high-level library is itself a low-level server: lib/fuse.c implements fuse_lowlevel_ops, turns each nodeid into a path in get_path_common(), and calls your struct fuse_operations. The path costs a walk up the node table and a lock on each component, so a rename waits for the operations below that directory. Low-level handlers can reply later, from another thread, which is how an asynchronous or network server keeps few threads. Forgetting to reply leaves the application blocked; replying twice corrupts memory. fuse_passthrough_open() takes a fuse_req_t, which a high-level handler does not have. The low-level API maps one to one onto kernel methods, so Module 18 starts from it.
:::

## The API revolves around five objects

![D16-3. libfuse API objects: the high-level object owns a session and a table of nodes; the session delivers requests](../diagrams/mermaid/D16-3-libfuse-objects.mmd)

::: notes
A low-level server creates only the session: fuse_session_new(), fuse_session_mount(), fuse_session_loop() or fuse_session_loop_mt(), fuse_session_unmount(), fuse_session_destroy(). fuse_main() does all of that for the high-level API. struct fuse_file_info carries values in both directions: flags of open() on the way in; fh, direct_io, keep_cache, noflush, parallel_direct_writes, and backing_id on the way out. The fh value is 64 bits: a descriptor, a pointer, or an index. The kernel returns it with each request on that open file and never interprets it. Use conn->want_ext through fuse_set_feature_flag(), because conn->want has only 32 bits. Define FUSE_USE_VERSION before the include: it selects the prototypes, and symbol versions keep old binaries working.
:::

## An inode lives until the kernel forgets it

![D16-4. LOOKUP, FORGET, and unlink of an open file: the inode outlives its name](../diagrams/mermaid/D16-4-lookup-forget.mmd)

::: notes
Each reply that carries a fuse_entry_out adds one to the lookup count of that nodeid: LOOKUP, CREATE, MKDIR, MKNOD, SYMLINK, LINK, and every READDIRPLUS entry except "." and "..". fuse_iget() in inode.c increments fi->nlookup, and fuse_evict_inode() returns the total in one FORGET. The server subtracts, and frees the inode only at zero. Two mistakes are common: freeing in UNLINK, which breaks open files, and reusing a nodeid with the same generation, which connects an old dentry to a new file. At unmount there may be no FORGET at all: the server must then drop every count itself. The high-level library handles this by renaming an open file to .fuse_hidden followed by numbers, and unlinks it at the last RELEASE; the hard_remove option turns that off.
:::

## Names and attributes are cached for a time you choose

- `entry_timeout`: the name-to-inode link is trusted, no LOOKUP
- `attr_timeout`: size, mode, and times are trusted, no GETATTR
- `negative_timeout`: a missing name is trusted, off by default

| Backend changes | Setting |
|---|---|
| Only through this mount | long timeouts, for example one day |
| Rarely, and the server is told | long timeouts and invalidation |
| At any time | 0 or 1 second, or a stale view |

Notifications remove cached state early: `inval_entry`, `expire_entry`, `inval_inode`, `delete`, `increment_epoch` (functions `fuse_lowlevel_notify_*()`).

::: notes
The high-level library uses one second for both timeouts. fuse_dentry_revalidate() in dir.c compares the expiry time in d_fsdata with jiffies, and sends LOOKUP when it has passed; RCU walk stops there with -ECHILD. Attributes have a finer state: inval_mask in struct fuse_inode records which fields an operation made doubtful, so a write does not discard the owner and mode. A notification is written to /dev/fuse with unique 0. Never send one from the handler that is serving a request on the same object: fuse_reverse_inval_entry() takes the lock of the parent directory, which the waiting application may hold, and both sides stop. Send it from another thread. The epoch, protocol 7.44, invalidates every dentry of the mount at once.
:::

## Four data modes: pick one for each open file

| Mode | How | read() | write() | Shared `mmap()` |
|---|---|---|---|---|
| Write-through | default | page cache | WRITE sent before return | yes |
| Writeback cache | `FUSE_CAP_WRITEBACK_CACHE` | page cache | dirty folio, WRITE later | yes |
| Direct I/O | `fi->direct_io` | always a request | always a request | only with a flag |
| Passthrough | `fi->backing_id` | lower file | lower file | lower file |

- `keep_cache`: keep the pages at `open()`; without it, each `open()` drops them
- `auto_cache` (high-level): keep them if size and mtime did not change

::: warning
With the writeback cache the kernel owns size and mtime. Do not use it when files also change behind the mount.
:::

::: notes
See fuse-io.rst and fuse_cache_write_iter() in file.c. Write-through also fills the page cache, so later reads hit. The writeback cache is per connection, not per file; it merges small writes, and it makes the kernel read partial pages from a file that was opened write-only. The server must then open with O_RDWR and without O_APPEND. Dirty data is flushed at close(), at fsync(), and by the usual writeback timers. fuse_get_cache_mask() lists the attributes that the kernel stops believing from the server. The flag that permits shared mmap() with direct I/O is FUSE_CAP_DIRECT_IO_ALLOW_MMAP; Module 17 shows the ENODEV that results without it. Modes cannot be mixed freely on one inode: iomode.c refuses an ordinary cached open while a passthrough open exists, with EIO.
:::

## Threads wait in read() on the same descriptor

- `fuse_session_loop()`: one thread, one request at a time; simple, and a slow handler blocks everyone
- `fuse_session_loop_mt()`: starts a thread when all others are busy, up to `max_threads` (10)
- `-o clone_fd`: each thread gets its own descriptor of the connection (`FUSE_DEV_IOC_CLONE`)

What the kernel serializes for you:

| Case | Lock |
|---|---|
| Two writes to one inode | `i_rwsem`, unless `parallel_direct_writes` |
| Create, unlink, rename in a directory | `i_rwsem` of the directory |
| Lookups in one directory | a mutex, unless `FUSE_CAP_PARALLEL_DIROPS` is set |
| Everything else, including reads of one file | none: handlers run in parallel |

::: notes
Your handlers must be thread-safe: fuse_main() is multithreaded unless -s is given. The loop is fuse_do_work() in lib/fuse_loop_mt.c. A worker that takes a request and finds no idle colleague creates one; idle threads are kept, since creating threads is expensive. A cloned descriptor has its own processing table and lock, struct fuse_pqueue, so replies do not contend. The pending queue and its lock stay shared by the whole connection, which limits scaling on many CPUs; io_uring removes that. libfuse does not set FUSE_CAP_PARALLEL_DIROPS by itself, so fuse_lock_inode() then serializes the lookups and listings of each directory: set the flag if your handlers are ready. libfuse blocks SIGTERM, SIGINT, SIGHUP, and SIGQUIT in the workers: the main thread handles them.
:::

## Fewer and larger requests are the first optimization

| Setting | Effect | Limit in 7.4 |
|---|---|---|
| `max_write` | bytes in one WRITE | 1 MiB with the default page limit |
| `max_pages` | pages in one request | `fs.fuse.max_pages_limit`, 256 |
| `max_read`, `max_readahead` | bytes in one READ | the bdi `read_ahead_kb` too |
| READDIRPLUS | LOOKUP replies inside the listing | automatic mode by default |
| `splice()` | moves pages, no copy to user memory | pipe size |

`ls -l` on N files: 1 + N requests become a few READDIRPLUS.

::: notes
libfuse asks for the largest max_write that fs.fuse.max_pages_limit allows, and derives max_pages from it. The default readahead of 128 KiB often limits sequential reads before max_pages does: write read_ahead_kb in /sys/class/bdi, or see Module 13. In automatic mode, fuse_use_readdirplus() in readdir.c uses READDIRPLUS for the first block of a listing, then only if someone looked up entries of that directory; a plain ls therefore pays for attributes once. Splice in: when the server has a write_buf handler, a large WRITE arrives in a pipe, and libfuse can splice it to a file. Splice helps only for large transfers. For small requests libfuse copies from the pipe at once, which costs one more system call than read(); Lab 16 shows it.
:::

## Passthrough: the kernel uses a backing file directly

1. Negotiate: `fuse_set_feature_flag(conn, FUSE_CAP_PASSTHROUGH)`
2. In `open`: `fi->backing_id = fuse_passthrough_open(req, backing_fd)`
3. `read()`, `write()`, `splice()`, `mmap()` go to the backing file: the server sees none of them
4. In `release`: `fuse_passthrough_close(req, id)`

| Requirement | Reason |
|---|---|
| `CAP_SYS_ADMIN` | the kernel keeps the file open, invisible to `lsof` |
| No writeback cache | with both, passthrough stays off |
| Same backing file for every open of the inode | otherwise `open()` fails with EIO |

Versions: Linux 6.9, libfuse 3.17.

::: notes
The code is backing.c, passthrough.c, and iomode.c. fuse_backing_open() stores the path and the credentials of the server in an IDR; the I/O then runs with those credentials, through the backing-file helpers that overlayfs also uses. FUSE stays in charge of names, attributes, and permissions: open, getattr, and rename still reach the server. After a write the kernel invalidates the cached attributes, so a GETATTR follows. The hidden reference also escapes RLIMIT_NOFILE. max_backing_stack_depth says whether the backing file may be on a stacked filesystem. The first public libfuse release with this API is 3.17.1. Protocol 7.47 adds a second version: the server chooses 64-bit IDs with FUSE_DEV_IOC_BACKING_CREATE. libfuse 3.18.3 supports only the first. In the lab VM, reading a 16 MiB file through passthrough_hp caused 0 READ requests, and 64 with --nopassthrough.
:::

## FUSE over io_uring replaces the read and write pair

![D16-5. FUSE over io_uring: one system call commits a reply and fetches a request](../diagrams/mermaid/D16-5-fuse-io-uring.mmd)

::: notes
The kernel side is dev_uring.c, since Linux 6.14; libfuse supports it since 3.18.0, and 3.18.3 fixes several defects, so do not use earlier ones. Three conditions: CONFIG_FUSE_IO_URING, the module parameter enable_uring, which is off by default, and the libfuse option -o io_uring. If a condition is missing, libfuse continues with /dev/fuse. Two gains: one system call commits a reply and waits for the next request, and the request is handled on the CPU of the caller, by a thread that is bound to it. The price is memory: libfuse allocates 8 entries per CPU, each with a payload buffer of max_write bytes. With 1 MiB requests and 8 CPUs, that is 64 MiB. io_uring_q_depth changes the depth. The kernel uses the ring only after each possible CPU has a registered entry: is_ring_ready().
:::

## 7.3 and 7.4 added pools, zero-copy, and extent maps

| Feature | What it does | Requires | In libfuse 3.18.3 |
|---|---|---|---|
| Buffer pool (7.3) | entries share payload buffers | `io_uring` transport | no |
| Zero-copy (7.3) | the server gets the client's pages as a fixed buffer | a pool, `CAP_SYS_ADMIN` | no |
| Passthrough v2 (7.4) | 64-bit backing IDs chosen by the server | `CAP_SYS_ADMIN` | no |
| Extent map (7.4) | file ranges map to DAX device ranges | passthrough v2, `CAP_SYS_RAWIO`, an fsdev DAX device | no |

::: warning
"In the kernel" is not "available": today these four need code written against `linux/fuse.h`, without libfuse.
:::

::: notes
Pool: FUSE_IO_URING_CMD_ADD_QUEUE, then ADD_BUFPOOL with one region; the kernel picks a buffer per request and reports its offset. Entries no longer need one large buffer each, so the depth can grow. Zero-copy: the server sets FOPEN_IO_URING_ZERO_COPY in the open reply, and the kernel registers the folios in the buffer table of the ring with io_buffer_register_bvec(). The server passes that index to IORING_OP_READ_FIXED on its backing file, so the data never crosses the server's memory. Only READ and WRITE qualify, in can_zero_copy_req(). Extent maps, ext_map.c, serve read, write, and mmap() with iomap and DAX, for memory-like devices; the file size cannot change, and fsync() does nothing yet. FUSE also uses iomap for its own page cache, but 7.4 has no general iomap mode where a server returns block mappings for an ordinary disk.
The lab VM confirms the first two rows: labs/lab16/extra/uring_zc.c, without libfuse, served an 8 MiB file with 67 zero-copy READ requests and no copied one.
:::

## An unprivileged mount must not harm anyone else

| Threat | Defense |
|---|---|
| A setuid program or device node in the mount | `fusermount3` forces `nosuid,nodev`; a user namespace ignores them |
| Watching or blocking other users | only the mount owner may enter, root included |
| Mounting over another user's directory | `fusermount3` checks write access to the mount point |
| Too many mounts | `mount_max` in `/etc/fuse.conf` |

- `allow_other` opens the mount to all; users need `user_allow_other` in `/etc/fuse.conf`
- `default_permissions` makes the **kernel** check mode, owner, and ACLs; without it, your server must

::: security
`allow_other` without `default_permissions` on a server that runs as root gives root's access to every user.
:::

::: notes
fuse_allow_current_process() in dir.c compares all six real, effective, and saved IDs of the caller with the mount owner: the same idea as ptrace, because a server that delays or observes a process controls it. With allow_other in a user namespace, access is limited to that namespace and its children. The parameter allow_sys_admin_access lets a process with CAP_SYS_ADMIN enter any FUSE mount, for backup or monitoring agents. Root daemons that walk every mount, such as updatedb or a backup, get EACCES by default, and with allow_other they can hang. On the other side, the server must distrust the kernel's names no less than a network server does: use openat() relative to a directory descriptor, with O_NOFOLLOW, never a concatenated path. Idmapped mounts need FUSE_ALLOW_IDMAP and default_permissions.
:::

## Choose FUSE for reach, the kernel for speed

| Need | Choice |
|---|---|
| A prototype, a cloud or archive backend, a user without root | FUSE |
| A block-based FUSE filesystem with a proper `sync` at unmount | `fuseblk` |
| A character device in user space | CUSE, `/dev/cuse` |
| Share a host directory with a virtual machine | virtiofs: the FUSE protocol on virtio |
| A **block** device in user space, any filesystem on top | ublk |
| Root filesystem, heavy metadata load, no process to restart | a kernel filesystem |

::: embedded
FUSE keeps a vendor filesystem out of the kernel image: a crash is a restart, not a panic, and an update is a package.
:::

::: notes
fuseblk is a mount of type fuse with FS_REQUIRES_DEV: the superblock belongs to a block device, unmount waits for a DESTROY reply, and sync reaches the server. It needs real root. Since 7.4, FUSE_HAS_SYNCFS gives sync() to other servers that opened /dev/fuse with CAP_SYS_ADMIN. CUSE shares dev.c and starts with CUSE_INIT. virtiofs, virtio_fs.c, replaces /dev/fuse by virtqueues, so the host daemon is the server and there is no local process to kill; its DAX window maps host page cache in the guest. ublk works one layer lower: requests are block I/O, and a normal filesystem with its page cache sits on top. FUSE as a root filesystem works from an initramfs, but the server must survive shutdown, and memory reclaim can depend on it.
:::

## Lab 16: decode FUSE requests with strace

**Objective.** Read the protocol with your own eyes: complete a small decoder, then explain every request behind two commands.

1. Trace the hellofs server while `cat hello` runs, then `ls -l`
2. Complete the header description and the opcode table in `start/fusedec.py`
3. Explain each request, and predict what a second `cat` within one second sends
4. Mount again with other timeouts, and compare

```text
-> unique=4     LOOKUP       nodeid=1   uid=0 pid=485 'hello'
<- unique=4     LOOKUP       128 bytes
-> unique=6     OPEN         nodeid=2   uid=0 pid=485 flags=0o100000
-> unique=8     READ         nodeid=2   uid=0 pid=485 offset=0 size=4096
<- unique=8     READ         14 bytes
-> unique=12    RELEASE      nodeid=2   uid=0 pid=0
```

::: notes
The listing is an extract of the solution's output in the lab VM, for cat hello. unique=10 is FLUSH, which hellofs does not implement: the answer is ENOSYS, and the kernel never sends FLUSH again on this mount. RELEASE has pid 0, because it is sent in the background. READ asks for 4096 bytes, one page, although the file has 14. For ls -l the sequence is GETATTR, two extended attribute requests, OPENDIR, READDIRPLUS, LOOKUP, READDIRPLUS, RELEASEDIR. The LOOKUP is a good question for the group: hellofs returns names without attributes, so READDIRPLUS saves nothing. The second cat sends OPEN, GETATTR, and RELEASE only: name and data are cached, and the GETATTR follows from the access time that the first read made doubtful. Tools and answers are in labs/lab16.
:::

## Key takeaways

- A FUSE request is a message with an opcode, a unique ID, and a nodeid; its cost is per request
- `FUSE_INIT` decides everything: a feature needs the kernel, the library, and your flag
- The low-level API is inode-based, with explicit replies and lookup counts; the high-level API hides both
- Keep an unlinked inode until FORGET brings its count to zero
- Timeouts and data modes trade freshness for speed; notifications repair the trade
- Passthrough and `io_uring` remove the server or the system calls from the data path
- By default only the mount owner can enter: `allow_other` needs `default_permissions`

::: notes
If participants remember one sentence: find out which requests a workload sends before tuning anything. The tools are strace, the -d option, the statistics of mirrorfs in Module 17, and the tracepoints fuse:fuse_request_send and fuse:fuse_request_end, defined in fs/fuse/fuse_trace.h. Module 17 builds four servers, and Module 18 moves the last one into the kernel. The comparison there makes the numbers of this module concrete.
:::

## Quiz

1. A process ignores `kill -9` while it reads a FUSE file. Why, and how do you free it?
2. The server deletes its inode structure in the UNLINK handler. Which application breaks?
3. Which two settings make the kernel open a file without asking the server about its name or attributes?
4. The server sets both the writeback cache and passthrough. What happens?
5. Your kernel is 7.4 and your server uses libfuse 3.18.3. Can it use zero-copy?

::: notes
1. The request is already in the server, so request_wait_answer() waits without interruption for the reply. Abort the connection: write to its abort file, use umount -f, or kill the server.

2. One that still has the file open: its next READ carries the nodeid of a freed structure. Free it when FORGET brings the lookup count to zero.

3. entry_timeout and attr_timeout, while they last. The OPEN request itself is still sent, unless the server answered ENOSYS to an earlier one.

4. process_init_reply() leaves passthrough disabled. The writeback cache works, FUSE_DEV_IOC_BACKING_OPEN fails with EPERM, and an open reply with a backing ID would fail with EIO.

5. No. The kernel supports it, but the library speaks protocol 7.45 and has no code for buffer pools, on which zero-copy depends. The server would have to drive /dev/fuse and io_uring itself.
:::
