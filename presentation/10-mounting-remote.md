---
module: 10
title: Mounting remote filesystems
part: III
minutes: 90
slides: 20
labs: lab10
kernel: 7.4
---

## A network filesystem replaces the disk with a conversation

| | Local (ext4) | Network (NFS, SMB, 9p) |
|---|---|---|
| Superblock source | Block device | Server address and export |
| Superblock number | `dev_t` of the disk | Anonymous, `0:N` |
| Inode identity | Number in a table | File handle or path on the server |
| Attributes in memory | Always true | A copy that becomes stale |
| Read error | The disk failed | The server, the network, or a permission |
| Slowest case | Seconds | **No limit** |

By the end, you can explain what a client sees, how long it waits, and who is allowed to read.

::: notes
The VFS above does not change: same dentries, inodes, and page cache. The filesystem type has no FS_REQUIRES_DEV, so /proc/filesystems shows nodev. The superblock gets an anonymous device number, for example from set_anon_super_fc() or nfs_set_super(). Two consequences follow every slide of this module: cached data can be wrong, and any operation, even stat(), can block. All output comes from the lab VM: three network namespaces on one Linux 7.4 machine, unless the notes say otherwise.
:::

## NFS versions differ in state, ports, and features

| | v3 | v4.0 | v4.1 | v4.2 |
|---|---|---|---|---|
| State on the server | None, except locks | Open, lock, lease | Sessions, exactly once | Same |
| Ports | 111, 2049, mountd, lockd, statd | 2049 | 2049 | 2049 |
| Callback path | — | New connection to the client | Same connection | Same connection |
| Delegations | — | Files | Files, directories | Same |
| pNFS | — | — | Yes | Yes |
| Copy, clone, holes, labels | — | — | — | Yes |

::: older
In 7.4, selecting `CONFIG_NFS_V4` gives 4.1. Version 4.0 is a separate option, `CONFIG_NFS_V4_0`, and 4.2 is `CONFIG_NFS_V4_2`. NFSv2 is off by default.
:::

::: notes
See fs/nfs/Kconfig. mount.nfs from current nfs-utils tries 4.2 first and goes down until the server accepts (nfs(5) manual page). For firewalls, v4 is much simpler: one TCP port. v3 needs rpcbind and mountd, at least during the mount. NFS over UDP is disabled by default (NFS_DISABLE_UDP_SUPPORT is y): fragmentation can corrupt data at high rates. "Exactly once" comes from the session slots: the server keeps the reply of the last request in each slot, so a retransmitted rename does not fail with ENOENT. With v3, the server uses a best-effort duplicate request cache.
:::

## An NFSv4 mount opens a session, then walks to the export

![D10-1. NFSv4 mount](../diagrams/mermaid/D10-1-nfsv4-mount.mmd)

::: notes
The code is in fs/nfs: nfs_get_tree() in fs_context.c calls nfs4_try_get_tree() in nfs4super.c. nfs4_create_server() in nfs4client.c finds or creates the client; nfs4_init_client() starts trunking discovery, which sends EXCHANGE_ID. The state manager thread creates the session. do_nfs4_mount() then makes a private mount of the pseudo-root and follows the export path with mount_subtree(), like any path lookup, so it can cross filesystems and follow referrals on the way. NFSv3 is different: nfs_request_mount() asks mountd for the file handle with the MOUNT protocol, then FSINFO and PATHCONF read the limits. In the lab, /proc/self/mountstats counted these operations. mount.nfs 2.8.3 still calls mount(2), with addr= and clientaddr= added to the options; the kernel builds the filesystem context.
:::

## The client shares connections and superblocks between mounts

| Object | One per | Holds |
|---|---|---|
| `struct nfs_client` | Server, version, network namespace | Client ID, session, state manager |
| `struct rpc_clnt` | Program and security flavor | Timeouts, credentials, statistics |
| `struct rpc_xprt` | TCP connection (`nconnect` of them) | Socket, slots, congestion window |
| `struct nfs_server` | Superblock: server and `fsid` | `rsize`, `wsize`, attribute timeouts |

```console
# mount -o vers=4.2 10.9.0.1:/ /mnt/c1
# mount -o vers=4.2,nconnect=4 10.9.0.1:/d /mnt/x      (second mount, same server)
# ss -tn | grep -c 2049
1
# stat -c '%n %d' /mnt/c1 /mnt/x
/mnt/c1 33
/mnt/x 33
```

::: warning
`nconnect=` and `max_connect=` belong to the shared client. The second mount from the same server reuses the first connection, and its different value is ignored.
:::

::: notes
nfs_get_client() in fs/nfs/client.c searches with nfs_match_client(). nfs_compare_super() in super.c decides whether two mounts share a superblock: the same server, fsid, and compatible options. Use nosharecache to force a separate superblock; the two mounts are then two independent caches of the same files. The client is per network namespace: containers do not share it. An NFSv4 client identifies itself with a string made from its host name, plus an optional identifier. Two boards cloned from one image with the same host name look like one client that rebooted, and the server drops the state of the first. Set /sys/fs/nfs/net/nfs_client/identifier, or the nfs4_unique_id module parameter; see Documentation/filesystems/nfs/client-identifier.rst.
:::

## NFS options decide how long to wait and what to trust

| Option | Default on TCP | Effect |
|---|---|---|
| `hard` | Yes | Retry forever |
| `soft`, `softerr` | No | Fail after the major timeout: `EIO`, or `ETIMEDOUT` |
| `timeo=600`, `retrans=2` | Yes | In 0.1 s; first timeout 60 s, linear growth |
| `rsize=`, `wsize=` | Negotiated, up to 1 MiB | Size of one READ or WRITE |
| `nconnect=` | 1, maximum 16 | TCP connections to one server |
| `acregmin/max`, `acdirmin/max` | 3/60 s, 30/60 s | Lifetime of cached attributes |
| `lookupcache=positive` | `all` | Do not trust cached "does not exist" |
| `nocto` | `cto` | No check at open: for read-only trees |

::: notes
The defaults are in include/uapi/linux/nfs_fs.h; nfs_init_timeout_values() in fs/nfs/client.c applies them. actimeo= sets the four attribute values at once. noac is not the same as actimeo=0: it also makes every write synchronous (nfs_get_tree_common() sets SB_SYNCHRONOUS). intr and nointr have been ignored for many years: a fatal signal always ends the wait. A newer option, fatal_neterrors, decides whether ENETDOWN and ENETUNREACH are fatal. Its default is fatal when the mount is in a network namespace other than the initial one (fs/nfs/fs_context.c), so that a dead container does not leave stuck tasks behind. soft with a write workload can lose data: the error arrives at fsync() or close(), and many programs do not check.
:::

## Close-to-open: visible after close() here and open() there

![D10-2. Close-to-open between two clients](../diagrams/mermaid/D10-2-close-to-open.mmd)

::: notes
Writer side: nfs_file_flush() in fs/nfs/file.c runs at each close() of a file open for writing. It writes all dirty data and returns the write errors. Reader side: for v3, nfs_lookup_verify_inode() in fs/nfs/dir.c forces a GETATTR when LOOKUP_OPEN is set, unless nocto is used. For v4, the OPEN compound returns the attributes. When the change attribute differs, nfs_invalidate_mapping() drops the cached folios. An open descriptor that only reads is checked when the attribute cache expires, after 3 to 60 seconds. Therefore, tail -f on a remote log works, but late. Lab run with v3 and actimeo=60: the old descriptor still returned "one" after the writer closed the file; a new open() returned "two", and then the old descriptor returned "two" too, because both share one inode and one page cache.
:::

## Delegations, silly renames, and stale handles

| Mechanism | What it does | What you see |
|---|---|---|
| Read delegation (v4) | The server promises to warn before a change | No GETATTR at open |
| Write delegation (v4) | The client owns the file for a while | `close()` does not flush |
| Silly rename | Deleting an open file renames it | `.nfs000…` files |
| `ESTALE` | The file handle no longer exists | Error on a path that looks valid |
| Locks | v3: lockd and statd. v4: part of the protocol | Recovery after a server restart, in the grace period |

```console
# exec 3>/mnt/c1/victim ; rm /mnt/c1/victim ; ls -A /mnt/c1 | grep nfs
.nfs000000000000400200000001
# exec 8</mnt/c1/st         (then the file is deleted on the server)
OSError: [Errno 116] Stale file handle
```

::: notes
nfs4_file_flush() in fs/nfs/nfs4file.c asks nfs4_delegation_flush_on_close(): with a write delegation, close() only starts the writes. Consistency is safe, because the server recalls the delegation when another client opens the file; durability is not: use fsync(). nfs_unlink() in dir.c calls nfs_sillyrename() when the dentry has other users; the file is removed at the last close. If the client crashes before, the .nfs file stays, so clean such files with a timer on the server. ESTALE appears when a file is deleted on the server, or when an export is restored from a backup: the handle contains an inode number and a generation. Never put an SQLite database on NFS without testing the locks. local_lock= keeps locks on the client only.
:::

## pNFS splits data from metadata; copy offload skips the client

- **pNFS (4.1):** the client asks for a *layout*, then reads and writes the storage directly
- Layout drivers in `fs/nfs/`: files, flexible files, and block or SCSI volumes
- The metadata server stays the owner of names, locks, and layouts, and can recall a layout
- **Copy (4.2):** `copy_file_range()` becomes a COPY operation: no data crosses the network
- **Clone (4.2):** `cp --reflink` becomes CLONE, when the server filesystem shares extents

```console
# cp /mnt/c1/big /mnt/c1/big2                      (32 MiB, ext4 on the server)
# grep -E 'WRITE:|CLONE:|COPY:' /proc/self/mountstats    (first two columns: count)
       WRITE: 128 128 ...      <- creation of "big" only
       CLONE: 1 1 ...          <- refused: ext4 cannot share extents
        COPY: 1 1 ...          <- one request, 244 bytes sent
```

::: embedded
A small device rarely needs pNFS. Copy offload helps at once: an update image is duplicated on the server at the speed of its disk.
:::

::: notes
pnfs_update_layout() in fs/nfs/pnfs.c gets the layout; when it fails, the client falls back to normal I/O through the metadata server. The files layout expects NFS data servers; flexfiles can mirror and use v3 data servers; the block and SCSI layouts require fencing of a dead client. nfs42_proc_copy() and nfs42_proc_clone() are in nfs42proc.c. The server may run a long COPY in the background and report the end with a callback. A copy between two servers exists too, behind an nfsd module parameter that is off by default. pNFS was not run in the lab: it needs a server with a layout type. The operations in the output come from /proc/self/mountstats.
:::

## An SMB mount builds a connection, a session, and a tree

```text
mount.cifs //server/share      ->  fs/smb/client/
  cifs_smb3_do_mount()              cifsfs.c
    cifs_mount()                    connect.c
      cifs_get_tcp_session()        TCP 445, NEGOTIATE   -> struct TCP_Server_Info
      cifs_get_smb_ses()            SESSION_SETUP, user  -> struct cifs_ses
      cifs_get_tcon()               TREE_CONNECT, share  -> struct cifs_tcon
    sget_fc(cifs_match_super)       share the superblock when it is compatible
```

- One mount has **one user** by default: the server checks this user, not the local caller
- `multiuser` gives each local user a separate session and separate credentials
- Local permission bits come from `uid=`, `file_mode=`, and `dir_mode=` without POSIX extensions

::: notes
This is the main conceptual difference with NFS. NFS sends the identity of the caller with each request; SMB binds the identity to a session. Put the password in a file with credentials=, mode 0600: options on the command line are visible to all users in ps. mount.cifs is a helper of cifs-utils; it resolves the name and passes ip= to the kernel. Kerberos needs the cifs.upcall helper through request-key. The old SMB1 dialect exists only with CONFIG_CIFS_ALLOW_INSECURE_LEGACY, and is never negotiated: you must ask for vers=1.0.
:::

## SMB negotiates features: check what you really have

| Feature | Linux 7.4 client | Samba 4.22 server | To force |
|---|---|---|---|
| Dialects | Offers 2.1, 3.0, 3.0.2, 3.1.1 | 2.0.2 to 3.1.1 | `vers=3.1.1` |
| Signing | Enabled, not required | Enabled, not required | `sign` |
| Encryption | Off, unless the server asks | Possible, not required | `seal` |
| Leases | On | On | `nolease` to disable |
| Multichannel | Off | On | `multichannel,max_channels=4` |
| POSIX extensions | Offered, but used only with `posix` | Off (on since 4.23) | `posix` to require |
| Compression | Off, experimental | No | `compress`, `CONFIG_CIFS_COMPRESSION` |
| On timeout | **Soft** | — | `hard` |

::: security
Neither signing nor encryption is guaranteed by default. Over a network that you do not control, use `seal`, with `vers=3.1.1`.
:::

::: notes
Client defaults: smb3_init_fs_context() in fs/smb/client/fs_context.c, SMB2_negotiate() in smb2pdu.c, and CIFSSEC_DEF in cifsglob.h. Server defaults: testparm -sv in the lab image (Samba 4.22.11); the change in 4.23 is from its release notes. Measured with these defaults: dialect 3.1.1, cipher AES128-GCM negotiated but not used, no "signed" and no "encrypted" in /proc/fs/cifs/DebugData, and soft in /proc/mounts. With seal, both shares were marked encrypted. With posix, Samba 4.22 refused the mount (error 95) until "smb3 unix extensions = yes"; then chmod and symlinks worked. The in-kernel server, ksmbd, was not run: it needs ksmbd.mountd from ksmbd-tools, absent from the image.
:::

## Between a host and its virtual machine: 9p or virtiofs

| | 9p | virtiofs |
|---|---|---|
| Protocol | 9P2000.L, from Plan 9 | FUSE requests on virtqueues |
| Host side | Inside QEMU, or diod | `virtiofsd`, vhost-user process |
| Transports | virtio, TCP, vsock, USB gadget | virtio only |
| Default cache | None | FUSE rules, chosen by the server |
| Shared page cache | No | With DAX: guest maps host memory |
| Main limit | `msize`, many round trips | Needs shared memory for the VM |

```console
# grep ' / ' /proc/mounts
root0 / 9p rw,relatime,cache=0xf,access=client,msize=262144,trans=virtio 0 0
# cat /sys/bus/virtio/drivers/9pnet_virtio/virtio*/mount_tag
root0
```

::: embedded
9p over the USB gadget transport (`trans=usbg`) gives a board a root filesystem from the development PC, without a network.
:::

::: notes
The lab VM itself runs on 9p: the output is its root. v9fs_get_tree() in fs/9p/vfs_super.c opens a session, then creates a superblock without a match function, so each mount is separate. cache=loose never validates with the server: safe here, because the container does not change while the VM runs. For a source tree that is edited on the host, use cache=none or mmap. virtio_fs_get_tree() in fs/fuse/virtio_fs.c looks for the tag and builds a fuse_conn whose queue is a virtqueue; everything above is the FUSE code of Module 16. virtio_fs_setup_dax() maps the shared memory region of the device; support in virtiofsd depends on its version. virtiofs was not run: the lab image has no virtiofsd.
:::

## netfs and FS-Cache: shared code for network filesystems

| Filesystem | Kernel or FUSE | Uses `fs/netfs` for | Typical use |
|---|---|---|---|
| 9p, AFS, SMB | Kernel | Reads, writes, local cache | VMs, campus, Windows and NAS |
| Ceph | Kernel | Reads, local cache | Clusters, object storage below |
| NFS | Kernel | Reads, only with `fsc` | UNIX and Linux servers |
| SSHFS | FUSE | — | Quick access with an SSH account |

- `netfs_file_read_iter()`, `netfs_writepages()`: split requests, retry, large folios
- **FS-Cache** with `cachefiles`: a copy on a local disk, enabled with `-o fsc`
- The cache helps slow links and large read-only trees; it does not make offline work possible

::: notes
See Documentation/filesystems/netfs_library.rst. The filesystem supplies struct netfs_request_ops, with callbacks such as prepare_read and issue_read; the library cuts a request into subrequests, takes each one from the cache or from the server, and collects the results. FS-Cache lives in fs/netfs since 6.8. The cachefilesd daemon names the cache directory and deletes old objects. Coherency data (size, change attribute) is stored with each object, so a changed file is downloaded again. SSHFS transfers with SFTP: every operation crosses to user space on both sides, permissions are those of the SSH account, and links and locks are limited. It is a tool for people, not for products.
:::

## A network block device shares sectors, not files

![D10-3. Network filesystem and network block device compared](../diagrams/svg/D10-3-fs-versus-block.svg)

::: notes
In the lab, extra/nbd.sh exports one image to two clients. Both mounted ext4 and created one file each. Then e2fsck -fn found a wrong reference count: the second initiator had reused the same inode number. After a cut with a 5 s timeout, sync failed with EIO, and ext4 showed "shutdown" in /proc/mounts. NBD is the simplest protocol: a 28-byte request header on TCP, no security except TLS in user space. iSCSI carries SCSI commands and needs open-iscsi. NVMe over TCP or RDMA keeps the queue model of NVMe and has the lowest overhead; its native multipath helps with path loss. All of them turn a network problem into a block timeout: ext4 then aborts its journal and becomes read-only, whereas an NFS hard mount only waits. A root filesystem on a network block device needs an initramfs. Multi-initiator use requires a cluster filesystem, such as GFS2 or OCFS2, with a distributed lock manager.
:::

## Automounting delays the mount until the first access

- **autofs:** the kernel detects the access; a daemon runs `mount`; idle mounts expire
- **systemd:** an `.automount` unit uses the same kernel filesystem
- **Submount:** crossing an `fsid` on the server creates a new mount, with no daemon

```console
# stat -c %n /mnt/c1/sub ; grep -c 10.9.0.1 /proc/mounts     (sub: other file system)
/mnt/c1/sub
1
# ls /mnt/c1/sub ; grep -c 10.9.0.1 /proc/mounts
f
2
```

- The hook is `->d_automount()`, called by `follow_automount()` in `fs/namei.c`
- A simple `stat()` does not trigger it; `open()`, or a path that goes through it, does

::: notes
For NFS, nfs_d_automount() in fs/nfs/namespace.c builds a submount context from the parent superblock, and adds the mount to an expiry list. nfs_mountpoint_expiry_timeout is a module parameter. SMB uses the same method for DFS links. Submounts explain why df shows entries that nobody mounted. For autofs, autofs_d_automount() in fs/autofs/root.c sends a packet on a pipe and waits; all other processes that need this path wait in autofs_d_manage(). Automounting is the best way to avoid a boot that depends on a server. But a dead server then blocks the first user, not the boot: combine with softerr for optional data. The autofs daemon was not run: the image has no automount package.
:::

## NFS root shortens the edit, build, and boot loop

```text
# U-Boot
setenv bootargs root=/dev/nfs rw ip=dhcp console=ttyS0,115200 \
       nfsroot=192.168.1.10:/srv/board1,vers=4.2,rsize=65536,wsize=65536
tftp ${kernel_addr_r} Image; tftp ${fdt_addr_r} board.dtb
booti ${kernel_addr_r} - ${fdt_addr_r}
```

- Needs `CONFIG_ROOT_NFS`, `CONFIG_IP_PNP`, and the network driver built in
- Defaults: `rsize=4096,wsize=4096` and version 3 when it is configured: always set your own
- The kernel tries 6 times, then gives up, and the boot ends in a panic
- Export with `no_root_squash` on the development network only

::: warning
Network managers can reset the interface and freeze the root. Tell NetworkManager or systemd-networkd to leave this interface alone.
:::

::: notes
See fs/nfs/nfsroot.c, NFS_DEF_OPTIONS, and mount_nfs_root() in init/do_mounts.c, which doubles its delay from 5 to 30 seconds. nfsroot.rst still lists timeo=7 and retrans=3; the code uses the TCP defaults (60 s, 2) unless you change them. ip= also accepts a static form: ip=client:server:gateway:netmask:host:device:off. When the kernel uses an initramfs, it does not do any of this: the init script must. The result of ip=dhcp is in /proc/net/pnp. Not run in the lab: the lab kernel has NFS as a module.
:::

## Who are you, and who else can read this traffic?

| Method | Identity | Integrity | Privacy | Needs |
|---|---|---|---|---|
| `sec=sys` | **Claimed by the client** | No | No | Nothing |
| `sec=krb5` | Kerberos ticket | Header only | No | KDC, keytab, gssd |
| `sec=krb5i`, `krb5p` | Kerberos ticket | Yes | `krb5p` only | Same |
| `xprtsec=tls` | Server certificate | Yes | Yes | `tlshd` on both sides |
| `xprtsec=mtls` | Both machines | Yes | Yes | Client certificate |
| SMB `seal` | User session | Yes | Yes | SMB 3.0 or later |

::: security
`root_squash` maps UID 0 to nobody. It does not stop a root user on the client from becoming UID 1000 with `su`. With `sec=sys`, the client machine is trusted.
:::

::: notes
NFS over TLS (RFC 9289) in the 7.4 source: the client option xprtsec=none, tls, or mtls is parsed by nfs_parse_xprtsec_policy() in fs/nfs/fs_context.c. xs_tls_handshake_sync() in net/sunrpc/xprtsock.c passes the socket to user space with a netlink upcall (net/handshake), because the kernel has no TLS handshake; then kTLS encrypts the records. The server checks its export option xprtsec= in check_xprtsec_policy(), fs/nfsd/export.c; its default accepts all three modes, so set xprtsec=mtls or tls:mtls to require protection. TLS protects the transport, and user identity is still sec=sys inside it. State of the tools in December 2026: nfs-utils 2.8.3 (Debian 13) accepts xprtsec= on both sides; the handshake daemon tlshd comes from ktls-utils (1.0.0 in Debian 13; release 1.2 and later add a default keyring for NFS). Not run: the lab has no tlshd and its kernel has no CONFIG_TLS. There, the mount failed with "No such process", ESRCH: nobody listens to the handshake request.
:::

## A hard mount waits; a soft mount gives up

![D10-4. NFS client when the server stops](../diagrams/mermaid/D10-4-server-loss.mmd)

::: notes
rpc_check_timeout() in net/sunrpc/clnt.c makes the choice. A hard task logs "not responding, still trying" once and continues. A soft task gets EIO; with softerr it gets ETIMEDOUT. In the lab: with timeo=30,retrans=1, the softerr reader failed with "Connection timed out" after 13 seconds, because two requests timed out one after the other. The hard reader waited in rpc_wait_bit_killable and returned the data when the server came back. The state D is TASK_KILLABLE: any fatal signal ends the wait. SIGKILL always works; SIGTERM works only when the program has no handler for it, as lab 10 shows. When unmount blocks, umount -f calls nfs_umount_begin(), which kills the pending RPC tasks of this superblock; it can still return EBUSY the first time, so repeat it. umount -l only removes the mount from the tree: the blocked tasks and the superblock stay. For boot and shutdown, use _netdev or a remote-fs dependency, so that the network stops after the unmount. SMB is soft by default, and marks the session for reconnection after missed echo replies.
:::

## Lab 10: two clients, one server, and a cut cable

1. Start the bench: server and clients in three network namespaces
2. Print what the reader sees: before `close()`, after it, and after a new `open()`
3. Cut the network, and compare `hard` with `softerr`
4. Restore the network: what does the blocked reader return?

```console
1. reader, first open:             one
2. writer wrote, not closed:       one
3. writer closed, old descriptor:  one
4. writer closed, new open():      two
5. old descriptor, after that:     two
```

`labs/lab10/README.md`: 60 minutes. Extras: SMB with Samba, and NBD with two initiators.

::: notes
The output is from the lab VM. The bench uses network namespaces because the NFS client, the server, and their state are per network namespace: two clients on one kernel are really two clients. They have the same host name, so the script gives each one its own identifier. The cut takes the server ends of the virtual cables down: the sockets stay open and the packets disappear. Killing the server process would be different, because TCP then answers with a reset and the client learns the loss at once.
:::

## Key takeaways

- A network mount has no block device: identity, caching, and waiting are the topics
- Close-to-open: `close()` on the writer **and** `open()` on the reader
- `hard` protects data; `soft` protects response time, and must be a decision
- `sec=sys` trusts the client machine; TLS protects the wire, Kerberos identifies the user
- SMB defaults: signing optional, encryption off, retry soft; check `/proc/fs/cifs/DebugData`
- A network block device has one initiator
- Automount, `_netdev`, and `nofail` keep a dead server out of your boot

::: notes
Use nfsstat -m, mountstats, and /proc/self/mountstats (Module 12) to see the options and the operations really used. Appendix D has the option tables of NFS and SMB. Good homework: for each remote mount of your product, write one sentence that says what the application does when the server is absent for one hour. If nobody knows the answer, the option hard was chosen by default, not by design.
:::

## Quiz

1. Client A appends to a file and calls `fsync()`, but does not close it. Client B has the file open. Does B see the data at once?
2. A process that reads from NFS is in state D, and `kill` does nothing. What do you try next?
3. Why can a program on a `soft` mount lose data without a message?
4. An export has `root_squash` and `sec=sys`. Root on the client wants the files of UID 1000. Possible?
5. Two boards mount the same iSCSI volume with ext4, one of them read-only. Is it safe?

::: notes
1. No guarantee. The data is on the server, but B uses its cached attributes until they expire, up to 60 seconds. B sees it after a new open(), or with a lock.

2. kill -9: the wait is killable. A plain kill fails when the program has a SIGTERM handler. Then umount -f, twice if needed.

3. The write is asynchronous. The error comes at fsync() or close(), and the program does not check them.

4. Yes: su to UID 1000 on the client. The server believes the UID. Use Kerberos.

5. No. The read-only node caches metadata that the other one changes, and it never revalidates. It reads garbage or reports corruption. Its mount can also replay the journal and write.
:::
