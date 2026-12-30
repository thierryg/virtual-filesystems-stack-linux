# Lab 10: solution

`nfs-lab.sh` is the test bench, `cto.py` the complete program, and `reader.py` a reader with a SIGTERM handler. `sh ../check.sh` verifies everything.

1. `close()` on client 1 sends the data to the server. Client 2 keeps its cached folios until it asks for the attributes again: at a new `open()`, or when the cached attributes expire.
2. When the attribute cache of client 2 expires (3 to 60 seconds after the last check), **if** the writer has flushed: by `fsync()`, by memory pressure, or by the periodic writeback. For a log, call `fsync()` after important lines, or use a log protocol.
3. The soft mount. A failed WRITE is dropped after the timeout. Only `fsync()` and `close()` report it, so check their return values.
4. Both clients have the same host name, so they send the same NFSv4 client owner string with different boot verifiers. The server concludes that one client has rebooted, and discards the open files and locks of the other one. The two clients then fight for the lease.
5. The shutdown stops the network first; then the unmount or a last flush waits for the server without a limit. Use `_netdev` so that the unmount comes before the network stop, and a limit on the stop job in systemd. For optional data, use `softerr` or an automount.

## Extras

- `extra/smb.sh`: with the defaults, `/proc/fs/cifs/DebugData` shows dialect 0x311 and neither `signed` nor `encrypted`.
- `extra/nbd.sh`: `e2fsck` reports a wrong reference count. Both ext4 instances allocated the same inode number for two different files. Nothing in the block protocol could prevent it.
