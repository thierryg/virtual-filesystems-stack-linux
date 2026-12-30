#!/usr/bin/env python3
"""fscompare.py - build one tree into several filesystem images and compare them.

What it teaches: the size of an image, the cost of mount(2), and the cost of a small
random read are three different questions, and each on-disk format answers them
differently. The disk counters show how many bytes a 4 KiB read really costs.

    fscompare.py --dev /dev/vda --limit 256 --runs 10 -o out/lab06.json

Run it as root in the lab VM only: it overwrites the device given with --dev.
SPDX-License-Identifier: BSD-3-Clause
"""
import argparse
import ctypes
import hashlib
import json
import os
import platform
import random
import shutil
import statistics
import subprocess
import sys
import tarfile
import time
from pathlib import Path

MIB = 1 << 20
MNT = Path("/mnt/lab06")
WORK = Path("/tmp/lab06")
SOURCES = ("/usr/bin", "/usr/lib/python3", "/usr/lib/x86_64-linux-gnu", "/usr/share")
MS_RDONLY = 1

libc = ctypes.CDLL(None, use_errno=True)


def run(*cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{' '.join(cmd)} failed:\n{r.stdout[-800:]}{r.stderr[-800:]}")


def mount(dev, fstype, flags=0):
    """mount(2) without mount(8), so that only the kernel is timed. Returns seconds."""
    t = time.perf_counter()
    r = libc.mount(dev.encode(), str(MNT).encode(), fstype.encode(), flags, None)
    t = time.perf_counter() - t
    if r:
        err = ctypes.get_errno()
        raise OSError(err, f"mount {fstype}: {os.strerror(err)}")
    return t


def umount():
    if libc.umount2(str(MNT).encode(), 0):
        raise OSError(ctypes.get_errno(), "umount2")


def drop_caches():
    os.sync()
    Path("/proc/sys/vm/drop_caches").write_text("3")


def disk_read_bytes(dev):
    """Bytes read from the device: field 3 of /sys/block/DEV/stat, in 512-byte sectors."""
    return int(Path("/sys/block", Path(dev).name, "stat").read_text().split()[2]) * 512


# --- The tree -------------------------------------------------------------------------
def walk_sorted(top):
    """Paths below `top` in a fixed order, one directory at a time."""
    for folder, dirs, names in os.walk(top):
        dirs.sort()
        for name in sorted(names):
            yield Path(folder, name)


def make_tree(tree, limit):
    """Copy regular files up to `limit` bytes, then add one tar file of all of them."""
    total = 0
    share = limit // len(SOURCES)
    for source in SOURCES:
        used = 0
        for path in walk_sorted(source):
            if used > share * 0.95:
                break                       # full enough: do not scan the rest of /usr
            if path.is_symlink() or not path.is_file():
                continue
            size = path.stat().st_size
            if used + size > share:
                continue
            dest = tree / path.relative_to("/")
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, dest)
            used += size
        total += used
    with tarfile.open(WORK / "big.tar", "w", format=tarfile.USTAR_FORMAT) as tar:
        tar.add(tree, arcname=".")
    shutil.move(WORK / "big.tar", tree / "big.tar")
    return total


def files(top):
    return sorted(p for p in top.rglob("*") if p.is_file())


def digest(top):
    """One hash for names and contents: proves that every image holds the same tree."""
    h = hashlib.sha256()
    for path in files(top):
        if "lost+found" in path.parts:
            continue
        h.update(str(path.relative_to(top)).encode())
        with open(path, "rb") as f:
            while chunk := f.read(MIB):
                h.update(chunk)
    return h.hexdigest()


# --- The images -----------------------------------------------------------------------
def ext4(tree, img, size):
    """Smallest size, in steps of 2%, that holds the tree. `resize2fs -M` is not enough: its
    estimate is careful and can leave 30% of the image free."""
    room = size + 8 * MIB
    while True:
        img.write_bytes(b"")
        os.truncate(img, room // 4096 * 4096)
        r = subprocess.run(["mke2fs", "-q", "-F", "-t", "ext4", "-m", "0", "-d", str(tree),
                            str(img)], capture_output=True, text=True)
        if r.returncode == 0:
            return
        if room > 2 * size + 64 * MIB:
            sys.exit(f"mke2fs failed:\n{r.stderr[-800:]}")
        room += size // 50 + MIB


def f2fs(tree, img, size):
    os.truncate(img, size * 3 // 2 + 128 * MIB)
    run("mkfs.f2fs", "-q", "-f", str(img))
    run("sload.f2fs", "-f", str(tree), str(img))


def erofs(*options):
    return lambda tree, img, size: run("mkfs.erofs", "--quiet", *options, str(img), str(tree))


def squashfs(*options):
    def build(tree, img, size):
        img.unlink()
        run("mksquashfs", str(tree), str(img), "-noappend", "-quiet", "-no-progress", *options)
    return build


FORMATS = {
    "ext4": ("ext4", ext4),
    "f2fs": ("f2fs", f2fs),
    "erofs": ("erofs", erofs()),
    "erofs-lz4hc": ("erofs", erofs("-zlz4hc")),
    "erofs-lz4hc-64k": ("erofs", erofs("-zlz4hc", "-C65536")),
    "erofs-lzma": ("erofs", erofs("-zlzma")),
    "squashfs-lz4hc": ("squashfs", squashfs("-comp", "lz4", "-Xhc")),
    "squashfs-zstd": ("squashfs", squashfs("-comp", "zstd")),
    "squashfs-xz": ("squashfs", squashfs("-comp", "xz")),
}


# --- The measurements ----------------------------------------------------------------
def mount_times(dev, fstype, flags, runs):
    times = []
    for _ in range(runs):
        drop_caches()
        times.append(mount(dev, fstype, flags) * 1000)
        umount()
    return times


def cold(dev, fstype, flags, work):
    """Run `work` on a fresh mount with empty caches: (seconds, bytes read, result)."""
    drop_caches()
    mount(dev, fstype, flags)
    try:
        before = disk_read_bytes(dev)
        t = time.perf_counter()
        result = work()
        t = time.perf_counter() - t
        return t, disk_read_bytes(dev) - before, result
    finally:
        umount()


def walk():
    return sum(1 for d, dirs, names in os.walk(MNT) for n in dirs + names
               if os.lstat(os.path.join(d, n)))


def read_all():
    total = 0
    buf = bytearray(MIB)
    for path in files(MNT):
        with open(path, "rb", buffering=0) as f:
            while n := f.readinto(buf):
                total += n
    return total


def random_reads(count, seed):
    """`count` reads of 4 KiB at random offsets of big.tar; latencies in microseconds."""
    rng = random.Random(seed)
    fd = os.open(MNT / "big.tar", os.O_RDONLY)
    os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_RANDOM)
    blocks = os.fstat(fd).st_size // 4096
    lat = []
    for _ in range(count):
        offset = rng.randrange(blocks) * 4096
        t = time.perf_counter()
        os.pread(fd, 4096, offset)
        lat.append((time.perf_counter() - t) * 1e6)
    os.close(fd)
    return sorted(lat)


def refuses_writes():
    try:
        (MNT / "probe").write_text("x")
    except OSError as e:
        return os.strerror(e.errno)
    (MNT / "probe").unlink()
    return None


def measure(name, args, tree, size, want):
    fstype, build = FORMATS[name]
    img = WORK / "image"
    img.touch()
    t = time.perf_counter()
    build(tree, img, size)
    build_s = time.perf_counter() - t
    image = img.stat().st_size
    run("dd", f"if={img}", f"of={args.dev}", "bs=1M", "conv=fsync", "status=none")
    img.unlink()

    mount(args.dev, fstype)
    st = os.statvfs(MNT)
    same = digest(MNT) == want
    write_error = refuses_writes()
    umount()

    # Measure read-only: a read-write ext4 or F2FS mount also writes to the disk.
    mounts = mount_times(args.dev, fstype, MS_RDONLY, args.runs)
    walks, reads, rand = [], [], []
    for i in range(args.repeat):
        walks.append(cold(args.dev, fstype, MS_RDONLY, walk))
        reads.append(cold(args.dev, fstype, MS_RDONLY, read_all))
        rand.append(cold(args.dev, fstype, MS_RDONLY, lambda: random_reads(args.count, i)))
    med = statistics.median
    lat = [x for r in rand for x in r[2]]
    lat.sort()
    return {
        "format": name, "fstype": fstype, "build_s": round(build_s, 2),
        "image_bytes": image, "used_bytes": (st.f_blocks - st.f_bfree) * st.f_frsize,
        "same_content": same, "write_error": write_error,
        "mount_ms": [round(m, 3) for m in mounts],
        "walk_ms": [round(w[0] * 1000, 1) for w in walks], "walk_disk_bytes": med(w[1] for w in walks),
        "entries": walks[0][2],
        "read_s": [round(r[0], 3) for r in reads], "read_bytes": reads[0][2],
        "read_disk_bytes": med(r[1] for r in reads),
        "rand_p50_us": round(lat[len(lat) // 2], 1), "rand_p99_us": round(lat[len(lat) * 99 // 100], 1),
        "rand_count": args.count, "rand_disk_bytes": med(r[1] for r in rand),
    }


def table(results):
    med = statistics.median
    base = results[0]["read_bytes"]
    print(f"\n{'format':16} {'image':>8} {'used':>8} {'ratio':>6} {'mount':>7} {'walk':>7} {'read':>7} "
          f"{'p50':>7} {'p99':>7} {'disk per':>9}")
    print(f"{'':16} {'MiB':>8} {'MiB':>8} {'':>6} {'ms':>7} {'ms':>7} {'MiB/s':>7} {'us':>7} {'us':>7} {'4K, KiB':>9}")
    for r in results:
        print(f"{r['format']:16} {r['image_bytes'] / MIB:8.1f} {r['used_bytes'] / MIB:8.1f} "
              f"{r['image_bytes'] / base:6.2f} "
              f"{med(r['mount_ms']):7.2f} {med(r['walk_ms']):7.1f} "
              f"{r['read_bytes'] / MIB / med(r['read_s']):7.0f} {r['rand_p50_us']:7.0f} "
              f"{r['rand_p99_us']:7.0f} {r['rand_disk_bytes'] / r['rand_count'] / 1024:9.1f}")


def main():
    p = argparse.ArgumentParser(description="Compare filesystem images built from one tree.")
    p.add_argument("--dev", default="/dev/vda", help="test disk, overwritten")
    p.add_argument("--limit", type=int, default=16, help="size of the source files, in MiB")
    p.add_argument("--runs", type=int, default=5, help="mounts per format")
    p.add_argument("--repeat", type=int, default=1, help="repetitions of each read test")
    p.add_argument("--count", type=int, default=500, help="random reads per repetition")
    p.add_argument("--formats", default=",".join(FORMATS))
    p.add_argument("-o", "--output", help="JSON file with every sample")
    args = p.parse_args()

    shutil.rmtree(WORK, ignore_errors=True)
    tree = WORK / "tree"
    tree.mkdir(parents=True)
    MNT.mkdir(parents=True, exist_ok=True)
    make_tree(tree, args.limit * MIB)
    want = digest(tree)
    size = sum(p.stat().st_size for p in files(tree))
    print(f"tree: {len(files(tree))} files, {size / MIB:.1f} MiB", flush=True)
    for fstype in sorted({FORMATS[f][0] for f in args.formats.split(",")}):
        subprocess.run(["modprobe", "-q", fstype])       # keep module loading out of the times

    results = []
    for name in args.formats.split(","):
        results.append(measure(name, args, tree, size, want))
        print(f"done {name}", flush=True)
    table(results)
    if args.output:
        system = {"kernel": platform.release(), "machine": platform.machine(),
                  "cpus": os.cpu_count(), "device": args.dev,
                  "scheduler": Path("/sys/block", Path(args.dev).name, "queue/scheduler").read_text().strip(),
                  "mem_kib": int(Path("/proc/meminfo").read_text().split()[1]),
                  "args": vars(args), "tree_files": len(files(tree)), "tree_bytes": size}
        Path(args.output).write_text(json.dumps({"system": system, "results": results}, indent=1) + "\n")
    shutil.rmtree(WORK)
    return 0 if all(r["same_content"] for r in results) else 1


if __name__ == "__main__":
    sys.exit(main())
