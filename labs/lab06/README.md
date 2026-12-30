# Lab 06: Compare ext4, F2FS, EROFS, and SquashFS

**Objective.** Put the same files in nine images, then measure what each format costs: image size, mount time, a walk of the tree, a sequential read, and random 4 KiB reads.

**Time.** 45 minutes (20 minutes if you only run the solution and read the results).

**Environment.** The lab VM. The script overwrites `/dev/vda`, a disk of the VM: never run it on your host. Use the `perf` kernel for the measurements, because the debug kernel (KASAN, lockdep) changes the ratios.

## Background

| Format | Type | What the script builds |
|---|---|---|
| ext4, F2FS | read-write | The smallest image that holds the tree (ext4), or a formatted device with room to spare (F2FS) |
| EROFS | read-only | No compression; LZ4HC with clusters of 4 KiB and 64 KiB; LZMA |
| SquashFS | read-only | LZ4HC, Zstandard, and XZ, with the default block of 128 KiB |

The tree contains copies of files from the VM image, plus `big.tar`, one large file that holds them all. Random reads use `big.tar`.

## Steps

1. Open `start/fscompare.py`. Complete the three functions marked `TODO`: the ext4 image, the mount times, and the random reads.
2. Try your version on a small tree:

   ```sh
   VM_NAME=lab06 docker/lab/run.sh 'python3 labs/lab06/start/fscompare.py --limit 8 --runs 3 --count 200'
   ```

3. Check it. The argument selects the script to verify:

   ```sh
   VM_NAME=lab06 docker/lab/run.sh 'labs/lab06/check.sh labs/lab06/start/fscompare.py'
   ```

4. Before you measure, write down your guesses: which format gives the smallest image, which one mounts first, and how many bytes the device reads for one random 4 KiB read.
5. Measure with the `perf` kernel and a larger tree:

   ```sh
   VM_MEM=6G VM_KERNEL=perf VM_TIMEOUT=1500 VM_NAME=lab06 docker/lab/run.sh \
       'python3 labs/lab06/solution/fscompare.py --limit 256 --runs 10 --repeat 3 --count 2000 -o out/lab06.json'
   ```

   The JSON file with every sample is in `build/vm/lab06/`.
6. Compare with the results of the course in `results/filesystems/`.

## Expected result

The script prints one line for each format, and exits with 0 only if every image returned exactly the source files. The order of the image sizes and the number of device bytes for each random read are stable from one machine to the next. The times are not: they come from a VM whose disk is a file on the host.

## Questions

1. Why does a random 4 KiB read on SquashFS read so much more than 4 KiB from the device? Which `mksquashfs` option changes that, and what does it cost?
2. EROFS and SquashFS cut a file in different ways before compression. Which side has a fixed size in each format, and why does it matter for a small random read?
3. The script mounts ext4 and F2FS with `MS_RDONLY`. What would a read-write mount add to the measurement?
4. The F2FS image is larger than the files it contains. Where does the space go, and how does the answer change on a 64 GB device?
5. Your product stores its root filesystem on eMMC and updates it with an A/B scheme. Which format do you choose, and which measurement of this lab matters least?
6. Why do these numbers not tell you which format is fastest on your board?
