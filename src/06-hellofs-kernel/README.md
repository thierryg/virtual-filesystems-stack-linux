# hellofs in the kernel

The tree of `src/01-hellofs-fuse`, as a module for Linux 7.4 built on libfs.

```sh
make && insmod hellofs.ko
mkdir -p /mnt/h && mount -t hellofs -o who=VFS none /mnt/h
cat /mnt/h/hello; umount /mnt/h; rmmod hellofs
```

`make test` compares it with the FUSE version, then mounts and unmounts it 50 times. Lab VM only, root.
