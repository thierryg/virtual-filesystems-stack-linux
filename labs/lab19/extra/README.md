# Lab 19, extra: two fault injection demonstrations

Both run as root in the lab VM, debug kernel, and take a few seconds.

| Script | Shows |
|---|---|
| `badblock.py` | One bad block under ext4: `write()` succeeds, the first `fsync()` fails, the second one succeeds, and the data is lost |
| `failnth.py` | Every memory allocation of one `open(O_CREAT)` fails in turn; the filesystem must return an error or succeed, and never leave half a file |

```sh
docker/lab/run.sh 'python3 labs/lab19/extra/badblock.py'
docker/lab/run.sh 'make -s -C labs/lab19/solution && python3 labs/lab19/extra/failnth.py'
```
