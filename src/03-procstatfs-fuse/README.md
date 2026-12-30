# procstatfs

Files generated on demand, like `/proc`: `/memory`, `/cpu`, `/self`, and the stream `/ticks`.

| Option | Effect |
|---|---|
| `interval=MS` | Period of `/ticks`, 1000 by default |
| `cached` | Leave out `direct_io`: the generated files then read as empty |

```sh
make && mkdir -p /mnt/p && ./procstatfs -o interval=200 /mnt/p
cat /mnt/p/memory; cat /mnt/p/ticks | head -3; ./poll_ticks /mnt/p/ticks 3
```

`make test` runs `test.sh` (lab VM, root).
