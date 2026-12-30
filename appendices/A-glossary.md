# A. Glossary

Terms as this course uses them. The number is the module that explains the term. Kernel names are in `code`.

## Kernel objects and the VFS

| Term | Meaning | Module |
|---|---|---|
| Address space | `struct address_space`: the cached folios of one inode, and the operations that fill and write them. Also called *mapping* | 2, 4 |
| `d_revalidate` | Dentry operation that asks the filesystem if a cached name is still valid. Used by network filesystems and FUSE | 3, 5 |
| Dcache | Cache of dentries, a hash table indexed by parent and name | 3 |
| Dentry | `struct dentry`: one name in one directory, linked to an inode | 2 |
| `errseq_t` | Error value with a counter: lets each open file learn about a write error exactly once | 4, 19 |
| File | `struct file`, or *open file description*: the state of one `open()`, such as position and flags. Several descriptors can share it | 2 |
| `filldir` / `dir_emit()` | How a filesystem gives directory entries to `getdents64()` | 18 |
| Folio | `struct folio`: one or more contiguous pages that the kernel handles as a unit | 4 |
| `fs_context` | State of a mount that is being configured: type, options, source | 5, 8 |
| `file_system_type` | One registered type; one line of `/proc/filesystems` | 2, 5 |
| Generation number | Number that changes when an inode number is used again; part of an NFS or FUSE handle | 5, 16 |
| Inode | `struct inode`: one file object: type, mode, size, times, and its operations. It has no name | 2 |
| Kiocb | `struct kiocb`: one read or write in the kernel, with position, flags, and completion | 4 |
| Mount | `struct mount`: one attachment of a tree in a namespace. One superblock can have several | 2, 8 |
| Mount namespace | Set of mounts that a group of processes sees | 8 |
| Mount propagation | Rule that copies mount events between peers: shared, slave, private, unbindable | 8 |
| Negative dentry | Dentry without an inode: caches the fact that the name does not exist | 3 |
| RCU-walk | Path walk without locks and without reference counts. Falls back to *ref-walk* with `-ECHILD` | 3 |
| Superblock | `struct super_block`: one mounted filesystem instance | 2 |
| VFS | Virtual Filesystem Switch: the common layer between the system calls and all filesystems | 1 |

## I/O and durability

| Term | Meaning | Module |
|---|---|---|
| AIO | Asynchronous I/O. Linux has the old `io_submit()` interface, and io_uring | 4, 15 |
| Buffered I/O | I/O through the page cache | 4 |
| DAX | Direct access: file pages of persistent memory are mapped without the page cache | 6, 13 |
| Delayed allocation | Blocks are chosen at writeback, not at `write()` | 4, 6 |
| Direct I/O | `O_DIRECT`: between user memory and the device, without the page cache. Not the same as durable | 4, 13 |
| Dirty | Newer in memory than on the device | 4 |
| FUA | Force Unit Access: this write is complete only when it is on stable storage | 7 |
| Flush | Command that empties the volatile cache of the device | 7 |
| Flusher | Kernel worker that writes dirty data in the background | 4 |
| iomap | Kernel library that maps file ranges to device ranges, for buffered and direct I/O | 4 |
| io_uring | System interface with two shared rings: submissions and completions | 13 |
| Journal | Log that makes a group of metadata changes atomic | 6 |
| Ordered mode | ext4 mode: file data is on the device before the metadata that points to it is committed | 6 |
| Page cache | File data in RAM | 4 |
| Readahead | Reading before the application asks | 4 |
| Writeback | Writing dirty data to the device | 4 |
| Write amplification | Bytes written to the medium divided by the bytes that the application wrote | 13 |

## Filesystems and storage

| Term | Meaning | Module |
|---|---|---|
| Copy-on-write | A change goes to a new place, and the pointer is changed after. btrfs, bcachefs, ZFS | 6 |
| Copy-up | overlayfs copies a file from the lower to the upper layer before the first change | 6, 20 |
| dm, device-mapper | Framework for virtual block devices: linear, crypt, verity, snapshot, delay | 7, 9 |
| dm-verity | Read-only device whose blocks are checked against a tree of hashes | 9 |
| eMMC, UFS | Managed flash for embedded systems, with a controller that hides erase blocks | 6, 13 |
| EROFS | Read-only filesystem with compression, for system images | 6 |
| Erase block | Smallest unit that flash can erase | 6 |
| Extent | Contiguous range of blocks, described by start and length | 6 |
| FTL | Flash Translation Layer: maps logical sectors to flash pages | 1, 6 |
| fscrypt, fs-verity | Encryption for each directory; integrity for each read-only file | 6 |
| Log-structured | All writes go to the end of a log; a cleaner frees old segments. F2FS, UBIFS | 6 |
| MTD, UBI | Raw flash in the kernel; the layer above it for wear leveling and bad blocks | 6 |
| overlayfs | One tree made of read-only lower layers and a writable upper layer | 6 |
| Reflink | Two files share the same extents until one changes | 6, 13 |
| TRIM, discard | Tells the device which blocks have no useful content | 7, 9 |
| Whiteout | Entry in the upper layer that hides a name of the lower layer | 6 |

## Block layer

| Term | Meaning | Module |
|---|---|---|
| Bio | `struct bio`: one block I/O: device, sector, and memory segments | 7 |
| blk-mq | Multi-queue block layer: software queues for each CPU, hardware queues of the device | 7 |
| BFQ, Kyber, mq-deadline | The three I/O schedulers | 14 |
| Merge | Two adjacent I/Os become one request | 7 |
| Plug | List of requests that a task keeps for a moment, to submit them together | 7 |
| Queue depth | Number of requests in flight | 13, 15 |
| Request | `struct request`: one or more merged bios, with a tag | 7 |
| Tag | Number that identifies a request in the driver and in the device. No free tag: the submitter waits | 7 |
| WBT | Writeback throttling: limits background writes when reads become slow | 14 |

## Network and FUSE

| Term | Meaning | Module |
|---|---|---|
| Attribute cache | Attributes that a client uses without asking the server, for a limited time | 3, 10 |
| Close-to-open | NFS promise: an `open()` after another client's `close()` sees its data | 10 |
| COMMIT | NFS operation: the server puts unstable writes on stable storage | 10 |
| Delegation | The server lets one client manage a file alone, until it recalls the right | 10, 20 |
| Export | Directory that a server gives to clients. `export_operations` make file handles | 10 |
| File handle | Bytes that name a file without a path, valid after a reboot of the server | 10 |
| FORGET | FUSE message: the kernel dropped its references to a node ID | 16 |
| FUSE | Filesystem in Userspace: the kernel sends VFS operations to a process | 16 |
| `hard`, `soft` | NFS client waits forever, or returns an error after the timeouts | 10 |
| libfuse | User-space library of FUSE, with a high-level (paths) and a low-level (node IDs) API | 16 |
| `lookup` count | Number of references that the kernel holds on a FUSE node | 16 |
| Passthrough | FUSE: the kernel reads and writes a backing file without the server | 16 |
| Silly rename | NFS client renames a deleted open file to `.nfsXXXX` | 10 |
| SMB | Protocol of Windows shares; the Linux client is `cifs` | 10 |
| Splice | Moves pages between descriptors through a pipe without a copy to user memory | 13, 16 |

## Measurement and testing

| Term | Meaning | Module |
|---|---|---|
| Cold, warm | Before the read, the data is absent from the caches, or present | 4, 15 |
| KASAN | Kernel Address Sanitizer: finds use after free and out of bounds | 19 |
| kprobe | Probe on almost any kernel function; depends on the version | 3 |
| Lockdep | Checker that learns the order of locks and reports a possible deadlock | 19 |
| p99 | Value that 99% of the operations do not exceed | 14, 15 |
| PSI | Pressure Stall Information: share of time that tasks lose for CPU, memory, or I/O | 13, 15 |
| State D | Uninterruptible sleep of a task, usually for I/O or a lock | 19 |
| Tail latency | The slow end of the distribution: p99, p99.9, maximum | 15 |
| Tracepoint | Named event in the kernel source, with fields | 15 |
| xfstests | Test suite of the Linux filesystem developers, also `fstests` | 19 |
