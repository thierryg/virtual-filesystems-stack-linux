# Lab 10: NFS server and client in network namespaces

**Objective.** Run an NFS server and two clients on one machine, observe close-to-open consistency, then remove the server and compare hard and soft mounts.

| | |
|---|---|
| Time | 60 minutes, plus 20 minutes for the extras |
| Environment | Lab VM, debug kernel. The lab erases `/dev/vda`. |
| Module | 10, Mounting remote filesystems |

```text
c1 10.9.0.11 --- /mnt/c1 ---+
                            +--- srv 10.9.0.1: nfsd, /srv/export (ext4 on /dev/vda)
c2 10.9.0.12 --- /mnt/c2 ---+
```

## Steps

1. Start the VM with `docker/lab/run.sh`, then `cd labs/lab10/solution`. Read `nfs-lab.sh`: it only builds the test bench.
2. Run `sh nfs-lab.sh up`, then mount on both clients: `sh nfs-lab.sh mount c1` and `sh nfs-lab.sh mount c2`. Read the options that the kernel chose in `/proc/mounts`.
3. Complete `start/cto.py`. It keeps files open on both clients and prints what each one sees: before `close()`, after `close()` on the old descriptor, and after a new `open()`.
4. Run it with NFSv3 and a long attribute cache, so that the effect is easy to see:
   `sh nfs-lab.sh mount c2 vers=3,nolock,actimeo=60`, with `EXPORT=/srv/export` in the environment.
5. Run it again with `vers=4.2`. Explain the difference.
6. Mount c1 with `timeo=30,retrans=1` (hard) and c2 with `softerr,timeo=30,retrans=1`. Run `sh nfs-lab.sh cut`, then read a file on each client.
7. Look at both processes with `ps -eo pid,stat,wchan:30,args`, and at `dmesg`. Send SIGTERM to a blocked `cat`, then to `solution/reader.py`, which has a handler. Then use SIGKILL.
8. Run `sh nfs-lab.sh join`. What does the blocked reader on c1 return?
9. Run the check: `sh labs/lab10/check.sh`.

## Extras

- **SMB**: `sh labs/lab10/extra/smb.sh` starts Samba in `srv` and mounts the share from `c1`. Compare the negotiated features with the table in Module 10.
- **NBD**: `sh labs/lab10/extra/nbd.sh` exports a disk image as a block device to both clients, and shows what happens when two initiators mount it.

## Expected result

- Client 2 sees the new content only after `close()` on client 1 **and** a new `open()` on client 2.
- After the cut, the soft mount returns `ETIMEDOUT`. The hard mount waits, and completes when the server is back.

## Questions

1. Why does the server have the new data before client 2 can see it?
2. A logger on client 1 keeps its file open for days. When does a reader on client 2 see the lines?
3. Which of the two mounts can lose data that the application believes it has written? Which system call reports it?
4. `nfs-lab.sh` writes to `/sys/fs/nfs/net/nfs_client/identifier`. What happens without it?
5. Why can a hard mount block the shutdown of a board, and how do you avoid it?
