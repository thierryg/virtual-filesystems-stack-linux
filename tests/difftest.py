#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""difftest.py - run the same random operations on two directories and compare them.

What it teaches: a reference filesystem that is already trusted (tmpfs or ext4) is the best
specification of a new one. Each operation runs on both sides; the results (value or errno)
must be equal, and so must the whole trees at regular intervals.

  difftest.py REFERENCE TESTED [--ops N] [--seed S] [--check-every N]
              [--max-runs N] [--name-max N] [--drop-caches] [--no-mmap] [--dirty-tail] [-v]

The run is reproducible: the seed and the number of the operation identify a failure, and
--trace prints the operations. --max-runs limits the number of separate ranges in a file:
tinyfs has 16 extents per inode, and the reference filesystem has no such limit.
"""
import argparse
import ctypes
import errno
import hashlib
import mmap
import os
import random
import stat
import sys

BS = 4096
LIBC = ctypes.CDLL(None, use_errno=True)
AT_FDCWD, RENAME_NOREPLACE = -100, 1


def renameat2(src, dst, flags):
    if LIBC.renameat2(AT_FDCWD, os.fsencode(src), AT_FDCWD, os.fsencode(dst), flags):
        num = ctypes.get_errno()
        raise OSError(num, os.strerror(num))


class Mismatch(Exception):
    pass


class Handle:
    """The same file, open on both sides. It can outlive its last name."""

    def __init__(self, key, fds):
        self.key, self.fds = key, fds


class Differ:
    def __init__(self, args):
        self.args = args
        self.roots = [args.reference, args.tested]
        self.rng = random.Random(args.seed)
        self.dirs, self.files, self.links = [""], [], []
        self.handles = []
        self.blocks = {}            # inode of the reference -> set of blocks written
        self.count = 0
        self.stats = {}

    # ---- both sides ----------------------------------------------------------------

    def both(self, name, detail, fn):
        """Run fn(root, side) on both sides and compare value or errno."""
        results = []
        for side, root in enumerate(self.roots):
            try:
                results.append(("ok", fn(root, side)))
            except OSError as exc:
                results.append(("error", errno.errorcode.get(exc.errno, exc.errno)))
        if self.args.trace:
            shown = results[0][1] if results[0][0] == "error" else "ok"
            print(f"{self.count}: {name} {detail} = {shown}")
        if results[0] != results[1]:
            show = [f"{kind} {value!r:.200}" for kind, value in results]
            raise Mismatch(f"operation {self.count}: {name} {detail}\n"
                           f"  reference: {show[0]}\n  tested:    {show[1]}")
        key = f"{name}{'' if results[0][0] == 'ok' else ' (' + str(results[0][1]) + ')'}"
        self.stats[key] = self.stats.get(key, 0) + 1
        return results[0]

    def key(self, path):
        return os.lstat(self.roots[0] + path).st_ino

    def name(self):
        """A short name, so that collisions happen; sometimes the longest one."""
        r = self.rng
        if r.random() < 0.03:
            return "L" * (self.args.name_max - 2) + f"{r.randrange(100):02}"
        if r.random() < 0.05:
            return f"é{r.randrange(5)}"
        return f"{r.choice('abcdef')}{r.randrange(12)}"

    def new_path(self):
        return f"{self.rng.choice(self.dirs)}/{self.name()}"

    def any_path(self):
        pool = self.files + self.links + self.dirs[1:]
        if not pool or self.rng.random() < 0.1:
            return self.new_path()
        return self.rng.choice(pool)

    def data(self, size):
        seed = self.rng.getrandbits(32).to_bytes(4, "little")
        out = hashlib.shake_128(seed).digest(min(size, 512))
        return (out * (size // len(out) + 1))[:size] if size else b""

    def allowed(self, key, pos, size):
        """Would this write keep the number of separate ranges below the limit?"""
        new = self.blocks.get(key, set()) | set(range(pos // BS, (pos + size - 1) // BS + 1))
        if sum(b - 1 not in new for b in new) > self.args.max_runs:
            return False
        self.blocks[key] = new
        return True

    def forget_blocks(self, key, size):
        self.blocks[key] = {b for b in self.blocks.get(key, set()) if b * BS < size}

    # ---- names ---------------------------------------------------------------------

    def op_create(self):
        path = self.new_path()
        mode = self.rng.choice([0o644, 0o600, 0o755, 0o4755])

        def run(root, side):
            os.close(os.open(root + path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, mode))
        if self.both("create", path, run)[0] == "ok":
            self.files.append(path)
            self.blocks[self.key(path)] = set()

    def op_mkdir(self):
        path = self.new_path()
        if self.both("mkdir", path, lambda root, _: os.mkdir(root + path))[0] == "ok":
            self.dirs.append(path)

    def op_symlink(self):
        path, size = self.new_path(), self.rng.choice([1, 10, 100, 1000, 4000])
        target = self.rng.choice(["a1", "../b2", "/nonexistent", "x" * size])
        if self.both("symlink", path, lambda root, _: os.symlink(target, root + path))[0] == "ok":
            self.links.append(path)

    def op_link(self):
        old, new = self.any_path(), self.new_path()
        run = self.both("link", f"{old} {new}", lambda root, _: os.link(
            root + old, root + new, follow_symlinks=False))
        if run[0] == "ok":
            (self.links if old in self.links else self.files).append(new)

    def op_unlink(self):
        path = self.any_path()
        if self.both("unlink", path, lambda root, _: os.unlink(root + path))[0] == "ok":
            (self.links if path in self.links else self.files).remove(path)

    def op_rmdir(self):
        path = self.rng.choice(self.dirs[1:] or ["/none"])
        if self.both("rmdir", path, lambda root, _: os.rmdir(root + path))[0] == "ok":
            self.dirs.remove(path)

    def op_rename(self):
        old = self.any_path()
        new = self.any_path() if self.rng.random() < 0.5 else self.new_path()
        flags = RENAME_NOREPLACE if self.rng.random() < 0.2 else 0
        same = old == new or (os.path.lexists(self.roots[0] + new) and
                              os.path.lexists(self.roots[0] + old) and self.key(old) == self.key(new))
        run = self.both("rename", f"{old} {new} flags={flags}",
                        lambda root, _: renameat2(root + old, root + new, flags))
        if run[0] != "ok" or same:
            return
        for pool in (self.files, self.links, self.dirs):
            if new in pool:
                pool.remove(new)
        for pool in (self.files, self.links, self.dirs):
            pool[:] = [new + p[len(old):] if p == old or p.startswith(old + "/") else p for p in pool]

    # ---- attributes ----------------------------------------------------------------

    def op_stat(self):
        path = self.any_path()
        self.both("stat", path, lambda root, _: self.attributes(os.lstat(root + path)))

    @staticmethod
    def attributes(st):
        # The size of a directory and the number of blocks are choices of the filesystem.
        size = None if stat.S_ISDIR(st.st_mode) else st.st_size
        return stat.filemode(st.st_mode), st.st_nlink, st.st_uid, st.st_gid, size

    def op_chmod(self):
        path, mode = self.any_path(), self.rng.choice([0o600, 0o640, 0o777, 0o2755, 0o1777])
        if path not in self.links:
            self.both("chmod", f"{path} {mode:o}", lambda root, _: os.chmod(root + path, mode))

    def op_chown(self):
        path, uid, gid = self.any_path(), self.rng.randrange(3000), self.rng.randrange(100000)
        self.both("chown", path, lambda root, _: os.lchown(root + path, uid, gid))

    def op_utime(self):
        path = self.any_path()
        when = (self.rng.randrange(-10 ** 9, 5 * 10 ** 9) * 10 ** 9 + self.rng.randrange(10 ** 9))

        def run(root, side):
            os.utime(root + path, ns=(when, when), follow_symlinks=False)
            return os.lstat(root + path).st_mtime_ns
        self.both("utime", path, run)

    def op_readlink(self):
        path = self.any_path()
        self.both("readlink", path, lambda root, _: os.readlink(root + path))

    def op_readdir(self):
        path = self.rng.choice(self.dirs)
        self.both("readdir", path or "/", lambda root, _: sorted(os.listdir(root + path)))

    # ---- data ----------------------------------------------------------------------

    def pick(self):
        """An open handle or a path, with the inode number of the reference."""
        if self.handles and self.rng.random() < 0.4:
            handle = self.rng.choice(self.handles)
            return handle.key, handle, f"handle {handle.key}"
        if not self.files:
            return None, None, ""
        path = self.rng.choice(self.files)
        return self.key(path), path, path

    def with_fd(self, target, side, fn, flags=os.O_RDWR):
        if isinstance(target, Handle):
            return fn(target.fds[side])
        fd = os.open(self.roots[side] + target, flags)
        try:
            return fn(fd)
        finally:
            os.close(fd)

    def position(self, size):
        r = self.rng.random()
        if r < 0.4:
            return self.rng.randrange(size + 1)
        if r < 0.6:
            return size
        if r < 0.8:
            return self.rng.randrange(size // BS + 1) * BS
        return self.rng.randrange(min(size * 2 + 20 * BS, self.args.max_size))

    def size_of(self, target):
        return self.with_fd(target, 0, lambda fd: os.fstat(fd).st_size, os.O_RDONLY)

    def op_write(self):
        key, target, what = self.pick()
        if target is None:
            return
        pos = self.position(self.size_of(target))
        size = self.rng.choice([1, 100, 511, BS, BS + 1, 3 * BS, 40000, self.rng.randrange(1, 130000)])
        if not self.allowed(key, pos, size):
            return
        data = self.data(size)
        self.both("write", f"{what} {pos}+{size}",
                  lambda _, side: self.with_fd(target, side, lambda fd: os.pwrite(fd, data, pos)))

    def op_append(self):
        key, target, what = self.pick()
        if target is None or isinstance(target, Handle):
            return
        size, data_size = self.size_of(target), self.rng.choice([1, 80, 1000, 5000])
        if not self.allowed(key, size, data_size):
            return
        data = self.data(data_size)
        self.both("append", what, lambda _, side: self.with_fd(
            target, side, lambda fd: os.write(fd, data), os.O_WRONLY | os.O_APPEND))

    def op_read(self):
        _, target, what = self.pick()
        if target is None:
            return
        pos = self.position(self.size_of(target))
        size = self.rng.choice([1, 100, BS, 70000, 300000])
        self.both("read", f"{what} {pos}+{size}",
                  lambda _, side: self.with_fd(target, side, lambda fd: os.pread(fd, size, pos)))

    def op_truncate(self):
        key, target, what = self.pick()
        if target is None:
            return
        size = self.position(self.size_of(target))
        self.both("truncate", f"{what} {size}",
                  lambda _, side: self.with_fd(target, side, lambda fd: os.ftruncate(fd, size)))
        self.forget_blocks(key, size)

    def op_open_trunc(self):
        if not self.files:
            return
        path = self.rng.choice(self.files)
        self.both("open(O_TRUNC)", path,
                  lambda _, side: self.with_fd(path, side, lambda fd: os.fstat(fd).st_size,
                                               os.O_WRONLY | os.O_TRUNC))
        self.blocks[self.key(path)] = set()

    def op_mmap_write(self):
        """Store through a shared mapping, then read with pread(): both views must agree."""
        key, target, what = self.pick()
        size = self.size_of(target) if target is not None else 0
        if not size or self.args.no_mmap:
            return
        pos = self.rng.randrange(size)
        data = self.data(self.rng.randrange(1, min(size - pos, 20000) + 1))
        if not self.allowed(key, pos, len(data)):
            return
        flush = self.rng.random() < 0.3
        # Bytes after the end of the file in the last page must never become file data.
        dirty_tail = self.args.dirty_tail and size % BS and self.rng.random() < 0.5 and self.allowed(key, size - 1, 1)

        def run(fd):
            with mmap.mmap(fd, size) as area:
                area[pos:pos + len(data)] = data
                if flush:
                    area.flush()
            return os.pread(fd, len(data) + 200, max(pos - 100, 0))
        if dirty_tail:
            self.both("mmap tail", what, lambda _, side: self.with_fd(
                target, side, lambda fd: self.mmap_tail(fd, size, pos, data)))
        else:
            self.both("mmap write", f"{what} {pos}+{len(data)}",
                      lambda _, side: self.with_fd(target, side, run))

    @staticmethod
    def mmap_tail(fd, size, pos, data):
        """mmap(2) itself: a mapping covers whole pages, so the tail can be written."""
        length = (size + BS - 1) // BS * BS
        LIBC.mmap.restype = ctypes.c_void_p
        LIBC.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int,
                              ctypes.c_int, ctypes.c_long]
        addr = LIBC.mmap(None, length, mmap.PROT_READ | mmap.PROT_WRITE, mmap.MAP_SHARED, fd, 0)
        if addr == ctypes.c_void_p(-1).value:
            raise OSError(ctypes.get_errno(), "mmap")
        ctypes.memmove(addr + pos, data, len(data))
        ctypes.memset(addr + size, 0xAA, length - size)
        LIBC.munmap(ctypes.c_void_p(addr), ctypes.c_size_t(length))
        return os.pread(fd, len(data), pos)

    def op_mmap_read(self):
        _, target, what = self.pick()
        size = self.size_of(target) if target is not None else 0
        if not size or self.args.no_mmap:
            return

        def run(fd):
            with mmap.mmap(fd, size, prot=mmap.PROT_READ) as area:
                return hashlib.sha256(area).hexdigest()
        self.both("mmap read", what, lambda _, side: self.with_fd(target, side, run, os.O_RDONLY))

    def op_fsync(self):
        _, target, what = self.pick()
        if target is not None:
            call = self.rng.choice([os.fsync, os.fdatasync])
            self.both("fsync", what, lambda _, side: self.with_fd(target, side, call))

    def op_open(self):
        if self.files and len(self.handles) < 8:
            path = self.rng.choice(self.files)
            fds = [os.open(root + path, os.O_RDWR) for root in self.roots]
            self.handles.append(Handle(self.key(path), fds))

    def op_close(self):
        if self.handles:
            for fd in self.handles.pop(self.rng.randrange(len(self.handles))).fds:
                os.close(fd)

    # ---- whole tree ----------------------------------------------------------------

    def tree(self, root):
        out, groups = {}, {}
        for base, dirs, files in os.walk(root):
            for name in [""] + dirs + files if base == root else dirs + files:
                path = os.path.join(base, name)
                st = os.lstat(path)
                item = self.attributes(st)
                if stat.S_ISLNK(st.st_mode):
                    item += (os.readlink(path),)
                elif stat.S_ISREG(st.st_mode):
                    with open(path, "rb") as f:
                        item += (hashlib.sha256(f.read()).hexdigest(),)
                if not stat.S_ISDIR(st.st_mode):
                    groups.setdefault(st.st_ino, []).append(os.path.relpath(path, root))
                out[os.path.relpath(path, root)] = item
        return out, sorted(sorted(g) for g in groups.values())

    def compare(self, why):
        (a, links_a), (b, links_b) = self.tree(self.roots[0]), self.tree(self.roots[1])
        for path in sorted(set(a) | set(b)):
            if a.get(path) != b.get(path):
                raise Mismatch(f"{why}: {path}\n  reference: {a.get(path)}\n  tested:    {b.get(path)}")
        if links_a != links_b:
            raise Mismatch(f"{why}: the groups of hard links differ")
        return len(a)

    def run(self):
        weights = {
            self.op_create: 8, self.op_mkdir: 3, self.op_symlink: 2, self.op_link: 3, self.op_unlink: 6,
            self.op_rmdir: 2, self.op_rename: 6, self.op_stat: 3, self.op_chmod: 2, self.op_chown: 1,
            self.op_utime: 1, self.op_readlink: 1, self.op_readdir: 2, self.op_write: 20,
            self.op_append: 8, self.op_read: 12, self.op_truncate: 7, self.op_open_trunc: 1,
            self.op_mmap_write: 6, self.op_mmap_read: 3, self.op_fsync: 2, self.op_open: 3, self.op_close: 3,
        }
        ops, w = list(weights), list(weights.values())
        for self.count in range(1, self.args.ops + 1):
            self.rng.choices(ops, w)[0]()
            if self.count % self.args.check_every == 0:
                self.compare(f"after operation {self.count}")
                if self.args.drop_caches:
                    os.sync()
                    with open("/proc/sys/vm/drop_caches", "w") as f:
                        f.write("3")
                    self.compare(f"after operation {self.count}, from disk")
        while self.handles:
            self.op_close()
        return self.compare("at the end")


def main():
    ap = argparse.ArgumentParser(description="Differential test of two filesystems")
    ap.add_argument("reference", help="empty directory on a trusted filesystem")
    ap.add_argument("tested", help="empty directory on the filesystem under test")
    ap.add_argument("--ops", type=int, default=3000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--check-every", type=int, default=250)
    ap.add_argument("--max-runs", type=int, default=6)
    ap.add_argument("--max-size", type=int, default=1 << 20)
    ap.add_argument("--name-max", type=int, default=122)
    ap.add_argument("--drop-caches", action="store_true", help="also compare after a cache drop (root)")
    ap.add_argument("--no-mmap", action="store_true")
    ap.add_argument("--dirty-tail", action="store_true", help="store after the end of the file "
                    "through a mapping; the reference must clear these bytes when the file grows")
    ap.add_argument("--compare-only", action="store_true", help="compare the two trees and exit")
    ap.add_argument("--trace", action="store_true", help="print each operation")
    ap.add_argument("-v", "--verbose", action="store_true", help="print the operation counts")
    args = ap.parse_args()
    args.reference, args.tested = args.reference.rstrip("/"), args.tested.rstrip("/")
    os.umask(0)
    differ = Differ(args)
    try:
        if args.compare_only:
            print(f"difftest: {differ.compare('comparison')} objects are identical")
            return 0
        objects = differ.run()
    except Mismatch as exc:
        print(f"difftest: MISMATCH (seed {args.seed}) {exc}")
        return 1
    if args.verbose:
        print(", ".join(f"{k}: {v}" for k, v in sorted(differ.stats.items())))
    print(f"difftest: seed {args.seed}, {args.ops} operations, {objects} objects at the end: identical")
    return 0


if __name__ == "__main__":
    sys.exit(main())
