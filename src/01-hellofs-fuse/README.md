# hellofs in user space

One read-only file on the libfuse high-level API. `src/06-hellofs-kernel` is the same tree in the kernel.

```sh
make
mkdir -p /mnt/h && ./hellofs -o who=VFS /mnt/h
cat /mnt/h/hello; fusermount3 -u /mnt/h
```

`make test` runs `test.sh` (lab VM, root). `make SAN="-fsanitize=address,undefined"` builds with sanitizers.
