#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""tinyfsck.py - independent consistency checker for tinyfs (read-only, no repair).

What it teaches: a checker that shares no code with the implementations finds the errors
that they have in common. The format is written again here, from the specification in
README.md, and not generated from tinyfs_format.h.

  tinyfsck.py IMAGE                check; exit status 0 = consistent, 1 = errors
  tinyfsck.py --strict IMAGE       leaks and an unclean state are errors too
  tinyfsck.py --dump IMAGE         also print the super block, the inodes, and the tree

Errors are contradictions between structures (a block used twice, a name that leads to a
free inode). Warnings are what an interrupted run leaves behind without danger: leaked
blocks, orphan inodes, stale counters.
"""
import argparse
import stat
import struct
import sys

BS = 4096
MAGIC, VERSION = 0x53464E54, 1
CLEAN, ERROR = 1, 2
SUPER = struct.Struct("<IHHIIIIIIIIIIQ16s16s")
INODE = struct.Struct("<HHIIIQQQQIIII")
EXTENT = struct.Struct("<III")
DIRENT = struct.Struct("<IBB122s")
INODE_SIZE, EXTENTS, ROOT = 256, 16, 1
MAX_SIZE = 0xFFFFFFFF * BS
FTYPES = {1: stat.S_IFREG, 2: stat.S_IFDIR, 3: stat.S_IFLNK}


class Checker:
    def __init__(self, dev, dump=False):
        self.dev, self.dump = dev, dump
        self.errors, self.warnings = [], []
        self.owner = {}                     # data block -> inode number
        self.inodes = {}                    # inode number -> fields

    def error(self, msg):
        self.errors.append(msg)

    def warn(self, msg):
        self.warnings.append(msg)

    def block(self, n):
        self.dev.seek(n * BS)
        data = self.dev.read(BS)
        if len(data) != BS:
            raise ValueError(f"block {n} cannot be read")
        return data

    # Super block and layout: nothing else can be checked when these are wrong.
    def read_super(self):
        raw = self.block(0)
        f = SUPER.unpack_from(raw)
        (magic, version, self.state, bsize, self.blocks, self.ninodes, self.free_blocks,
         self.free_inodes, ibm, bbm, table, data, mounts, _, uuid, label) = f
        if magic != MAGIC:
            raise ValueError(f"bad magic number {magic:#x}")
        if version != VERSION:
            raise ValueError(f"unknown version {version}")
        if bsize != BS:
            raise ValueError(f"unsupported block size {bsize}")
        if not 16 <= self.blocks <= 1 << 28 or not 16 <= self.ninodes <= 1 << 26:
            raise ValueError(f"counts out of range: {self.blocks} blocks, {self.ninodes} inodes")
        self.dev.seek(0, 2)
        if self.blocks * BS > self.dev.tell():
            raise ValueError("the filesystem is larger than the device")
        bits = BS * 8
        self.ibm = 1
        self.bbm = self.ibm + (self.ninodes + bits - 1) // bits
        self.table = self.bbm + (self.blocks + bits - 1) // bits
        self.data = self.table + (self.ninodes + 15) // 16
        if (ibm, bbm, table, data) != (self.ibm, self.bbm, self.table, self.data):
            raise ValueError(f"layout {ibm}/{bbm}/{table}/{data} does not match the counts")
        if self.data >= self.blocks:
            raise ValueError("no data area")
        if any(raw[SUPER.size:]):
            self.error("super block: the reserved area is not zero")
        if self.state & ~(CLEAN | ERROR):
            self.error(f"super block: unknown state bits {self.state:#x}")
        if self.state & ERROR:
            self.warn("the error flag is set")
        if not self.state & CLEAN:
            self.warn("not unmounted cleanly")
        if self.dump:
            print(f"super: {self.blocks} blocks, {self.ninodes} inodes, free {self.free_blocks} "
                  f"and {self.free_inodes}, state {self.state:#x}, mounts {mounts}, "
                  f"label {label.rstrip(bytes(1)).decode(errors='replace')!r}, uuid {uuid.hex()}")
            print(f"areas: inode bitmap {ibm}, block bitmap {bbm}, inode table {table}, data {data}")

    def read_bitmap(self, start, nblocks, valid, what):
        raw = b"".join(self.block(start + i) for i in range(nblocks))
        bits = int.from_bytes(raw, "little")
        if bits >> valid != (1 << (len(raw) * 8 - valid)) - 1:
            self.error(f"{what} bitmap: a bit past the end is clear")
        used = {i * 8 + j for i, byte in enumerate(raw) if byte for j in range(8) if byte >> j & 1}
        return {b for b in used if b < valid}

    def read_inode(self, ino, raw):
        mode, count, nlink, uid, gid, size, at, mt, ct, an, mn, cn, gen = INODE.unpack_from(raw)
        name = f"inode {ino}"
        fmt = stat.S_IFMT(mode)
        if fmt not in FTYPES.values():
            self.error(f"{name}: invalid mode {mode:#o}")
            return
        if count > EXTENTS:
            self.error(f"{name}: {count} extents")
            return
        if size > MAX_SIZE:
            self.error(f"{name}: size {size} is above the maximum")
        if max(an, mn, cn) >= 10 ** 9:
            self.error(f"{name}: invalid nanoseconds")
        extents = [EXTENT.unpack_from(raw, INODE.size + i * EXTENT.size) for i in range(EXTENTS)]
        if any(any(e) for e in extents[count:]):
            self.error(f"{name}: unused extents are not zero")
        extents = extents[:count]
        end, last = 0, (size + BS - 1) // BS
        for log, phys, length in extents:
            if not length or log < end or log + length > last:
                self.error(f"{name}: extent {log}+{length} is empty, unsorted, or beyond the size {size}")
            if phys < self.data or phys + length > self.blocks:
                self.error(f"{name}: extent at {phys}+{length} is outside the data area")
                return
            for b in range(phys, phys + length):
                if b in self.owner:
                    self.error(f"{name}: block {b} is already used by inode {self.owner[b]}")
                self.owner[b] = ino
            end = log + length
        # The tail of the last block must be zero, or a later extension exposes old data.
        if size % BS and extents and extents[-1][0] + extents[-1][2] == last:
            if any(self.block(extents[-1][1] + extents[-1][2] - 1)[size % BS:]):
                self.error(f"{name}: data after the end of the file is not zero")
        mapped = sum(e[2] for e in extents)
        if fmt == stat.S_IFDIR and (size % BS or mapped != size // BS):
            self.error(f"{name}: directory of {size} bytes with {mapped} blocks")
        if fmt == stat.S_IFLNK and not (0 < size < BS and mapped == 1):
            self.error(f"{name}: symbolic link of {size} bytes with {mapped} blocks")
        self.inodes[ino] = dict(fmt=fmt, nlink=nlink, size=size, extents=extents, found=0, subdirs=0)
        if self.dump:
            print(f"inode {ino}: mode {mode:o} links {nlink} owner {uid}:{gid} size {size} gen {gen} "
                  f"extents {' '.join(f'{lo}->{p}+{n}' for lo, p, n in extents) or '-'}")

    def walk(self):
        """Read every reachable directory once, from the root."""
        root = self.inodes.get(ROOT)
        if not root or root["fmt"] != stat.S_IFDIR:
            self.error("the root inode is not a directory")
            return
        todo, seen = [(ROOT, "")], {ROOT}
        while todo:
            ino, path = todo.pop()
            names = set()
            for _, phys, length in self.inodes[ino]["extents"]:
                raw = b"".join(self.block(b) for b in range(phys, phys + length))
                for off in range(0, len(raw), DIRENT.size):
                    self.entry(ino, path, DIRENT.unpack_from(raw, off), names, seen, todo)

    def entry(self, parent, path, fields, names, seen, todo):
        child, nlen, dtype, padded = fields
        if not child:
            return
        where = f"directory {parent} ({path or '/'})"
        if not 1 <= nlen <= 122:
            self.error(f"{where}: name of {nlen} bytes")
            return
        name = padded[:nlen]
        if any(padded[nlen:]) or b"/" in name or b"\0" in name or name in (b".", b".."):
            self.error(f"{where}: invalid name {name!r}")
        if name in names:
            self.error(f"{where}: duplicate name {name!r}")
        names.add(name)
        node = self.inodes.get(child)
        full = f"{path}/{name.decode(errors='backslashreplace')}"
        if self.dump:
            print(f"entry {full} -> {child}")
        if not node:
            self.error(f"{full}: leads to inode {child}, which is free or invalid")
            return
        if FTYPES.get(dtype) != node["fmt"]:
            self.error(f"{full}: type {dtype} does not match the inode")
        node["found"] += 1
        if node["fmt"] == stat.S_IFDIR:
            self.inodes[parent]["subdirs"] += 1
            if child in seen:
                self.error(f"{full}: second name for directory {child}")
                return
            seen.add(child)
            todo.append((child, full))

    def run(self):
        self.read_super()
        bits = BS * 8
        used_i = self.read_bitmap(self.ibm, (self.ninodes + bits - 1) // bits, self.ninodes, "inode")
        used_b = self.read_bitmap(self.bbm, (self.blocks + bits - 1) // bits, self.blocks, "block")
        if 0 not in used_i:
            self.error("inode bitmap: number 0 is not reserved")
        if ROOT not in used_i:
            self.error("inode bitmap: the root inode is free")
        for b in range(self.table, self.data):
            raw = self.block(b)
            base = (b - self.table) * 16
            for ino in range(max(base, 1), base + 16):
                if ino in used_i:
                    self.read_inode(ino, raw[(ino - base) * INODE_SIZE:][:INODE_SIZE])
        for b in sorted(set(range(self.data)) - used_b):
            self.error(f"block bitmap: metadata block {b} is free")
        lost = sorted(set(self.owner) - used_b)
        if lost:
            self.error(f"block bitmap: {len(lost)} blocks in use are marked free, first {lost[0]} "
                       f"(inode {self.owner[lost[0]]})")
        leaked = sorted(b for b in used_b if b >= self.data and b not in self.owner)
        if leaked:
            self.warn(f"{len(leaked)} blocks are marked used without an owner, first {leaked[0]}")
        self.walk()
        for ino, node in self.inodes.items():
            if ino != ROOT and not node["found"]:
                self.warn(f"inode {ino} has no name (link count {node['nlink']})")
            elif node["fmt"] == stat.S_IFDIR:
                if node["nlink"] != 2 + node["subdirs"]:
                    self.error(f"inode {ino}: link count {node['nlink']}, "
                               f"expected {2 + node['subdirs']}")
            elif node["nlink"] != node["found"]:
                self.error(f"inode {ino}: link count {node['nlink']}, {node['found']} names")
        free = (self.blocks - len(used_b), self.ninodes - len(used_i))
        if free != (self.free_blocks, self.free_inodes):
            (self.error if self.state & CLEAN else self.warn)(
                f"counters {self.free_blocks}/{self.free_inodes}, the bitmaps say {free[0]}/{free[1]}")
        return len(self.inodes), len(self.owner)


def main():
    ap = argparse.ArgumentParser(description="Consistency checker for tinyfs (read-only)")
    ap.add_argument("--strict", action="store_true", help="warnings are errors")
    ap.add_argument("--dump", action="store_true", help="print the structures")
    ap.add_argument("-q", "--quiet", action="store_true", help="print only problems")
    ap.add_argument("image")
    args = ap.parse_args()
    with open(args.image, "rb") as dev:
        chk = Checker(dev, args.dump)
        try:
            inodes, blocks = chk.run()
        except ValueError as exc:
            print(f"{args.image}: not a valid tinyfs: {exc}")
            return 1
    for msg in chk.errors:
        print(f"ERROR: {msg}")
    for msg in chk.warnings:
        print(f"warning: {msg}")
    bad = bool(chk.errors or (args.strict and chk.warnings))
    if bad or not args.quiet:
        print(f"{args.image}: {inodes} inodes, {blocks} data blocks, {len(chk.errors)} errors, "
              f"{len(chk.warnings)} warnings: {'INCONSISTENT' if bad else 'consistent'}")
    return int(bad)


if __name__ == "__main__":
    sys.exit(main())
