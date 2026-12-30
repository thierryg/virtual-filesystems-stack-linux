#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""craft.py - damage a tinyfs image in one precise way, to test input validation.

  craft.py --list                 names of the defects, with what an implementation must do
  craft.py IMAGE DEFECT           change the image in place

The image must contain /file (at least 3 blocks), /other, /link, and /dir/sub/. Expected
behavior: "mount" = the mount is refused; "use" = the mount succeeds and an operation on the
object fails with EUCLEAN; "survive" = nothing can be detected at once, and nothing may crash.
"""
import struct
import sys

BS = 4096


class Image:
    def __init__(self, path):
        self.f = open(path, "r+b")
        self.blocks, self.inodes = self.get(12, "<II")
        self.ibm, self.bbm, self.table, self.data = self.get(28, "<IIII")

    def get(self, pos, fmt):
        self.f.seek(pos)
        return struct.unpack(fmt, self.f.read(struct.calcsize(fmt)))

    def put(self, pos, fmt, *values):
        self.f.seek(pos)
        self.f.write(struct.pack(fmt, *values))

    def inode(self, ino):
        return self.table * BS + ino * 256

    def extent(self, ino, i=0):
        return self.inode(ino) + 64 + 12 * i

    def slot(self, path):
        """Position on the disk of the directory entry of @path."""
        ino, pos = 1, None
        for name in path.strip("/").encode().split(b"/"):
            _, phys, count = self.get(self.extent(ino), "<III")
            for pos in range(phys * BS, (phys + count) * BS, 128):
                child, length = self.get(pos, "<IB")
                self.f.seek(pos + 6)
                if child and self.f.read(length) == name:
                    ino = child
                    break
            else:
                raise SystemExit(f"craft.py: {path} not found")
        return pos, ino

    def clear_bit(self, bitmap, n):
        pos = bitmap * BS + n // 8
        self.put(pos, "B", self.get(pos, "B")[0] & ~(1 << n % 8))


def on_super(pos, fmt, value):
    return lambda im: im.put(pos, fmt, value)


def on_inode(path, offset, fmt, *values):
    def change(im):
        im.put(im.inode(im.slot(path)[1] if path else 1) + offset, fmt, *values)
    return change


def on_entry(path, offset, fmt, value):
    return lambda im: im.put(im.slot(path)[0] + offset, fmt, value)


def extent_free(im):
    im.clear_bit(im.bbm, im.get(im.extent(im.slot("/file")[1]), "<III")[1])


def share_block(im):
    phys = im.get(im.extent(im.slot("/file")[1]), "<III")[1]
    im.put(im.extent(im.slot("/other")[1]) + 4, "<I", phys)


DEFECTS = {
    "magic": ("mount", on_super(0, "<I", 0x12345678)),
    "version": ("mount", on_super(4, "<H", 9)),
    "block-size": ("mount", on_super(8, "<I", 1024)),
    "blocks-huge": ("mount", on_super(12, "<I", 0xFFFFFFFF)),
    "blocks-beyond-device": ("mount", lambda im: im.put(12, "<I", im.blocks + 1)),
    "inodes-zero": ("mount", on_super(16, "<I", 0)),
    "inodes-huge": ("mount", on_super(16, "<I", 0xFFFFFFF0)),
    "layout": ("mount", lambda im: im.put(36, "<I", 0)),
    "bitmap-metadata-free": ("mount", lambda im: im.clear_bit(im.bbm, im.table)),
    "bitmap-inode0-free": ("mount", lambda im: im.clear_bit(im.ibm, 0)),
    "root-is-file": ("mount", on_inode("", 0, "<H", 0o100644)),
    "root-extents": ("mount", on_inode("", 2, "<H", 17)),
    "root-extent-outside": ("mount", on_inode("", 68, "<I", 0)),
    "mode": ("use", on_inode("/file", 0, "<H", 0o060644)),
    "extent-count": ("use", on_inode("/file", 2, "<H", 0xFFFF)),
    "nlink-zero": ("use", on_inode("/file", 4, "<I", 0)),
    "size-negative": ("use", on_inode("/file", 16, "<Q", 1 << 63)),
    "size-huge": ("use", on_inode("/file", 16, "<Q", 1 << 50)),
    "nanoseconds": ("use", on_inode("/file", 52, "<I", 4000000000)),
    "extent-in-metadata": ("use", on_inode("/file", 68, "<I", 0)),
    "extent-outside": ("use", on_inode("/file", 68, "<I", 0x0FFFFFFF)),
    "extent-wrap": ("use", on_inode("/file", 68, "<II", 0xFFFFFFFF, 3)),
    "extent-empty": ("use", on_inode("/file", 72, "<I", 0)),
    "extent-beyond-size": ("use", on_inode("/file", 64, "<I", 1000)),
    "extent-over-free": ("use", extent_free),
    "inode-free": ("use", lambda im: im.clear_bit(im.ibm, im.slot("/file")[1])),
    "link-size-zero": ("use", on_inode("/link", 16, "<Q", 0)),
    "link-size-big": ("use", on_inode("/link", 16, "<Q", 4096)),
    "dir-size-odd": ("use", on_inode("/dir", 16, "<Q", 100)),
    "dir-size-big": ("use", on_inode("/dir", 16, "<Q", 40 * BS)),
    "entry-inode": ("use", on_entry("/file", 0, "<I", 0xFFFFFFF0)),
    "entry-name-empty": ("use", on_entry("/file", 4, "B", 0)),
    "entry-name-long": ("use", on_entry("/file", 4, "B", 255)),
    "entry-name-slash": ("use", on_entry("/file", 6, "B", ord("/"))),
    "entry-name-nul": ("use", on_entry("/file", 6, "B", 0)),
    "shared-block": ("survive", share_block),
    "dir-loop": ("survive", lambda im: im.put(im.slot("/dir/sub")[0], "<I", 1)),
    "nlink-low": ("survive", on_inode("/dir", 4, "<I", 2)),
    "entry-type": ("survive", on_entry("/file", 5, "B", 99)),
}


def main():
    if sys.argv[1:] == ["--list"]:
        for name, (expected, _) in DEFECTS.items():
            print(name, expected)
    elif len(sys.argv) == 3 and sys.argv[2] in DEFECTS:
        DEFECTS[sys.argv[2]][1](Image(sys.argv[1]))
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
