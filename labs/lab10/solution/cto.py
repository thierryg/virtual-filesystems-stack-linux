#!/usr/bin/env python3
"""cto.py WRITER READER - show close-to-open consistency between two NFS mounts.

Teaches which event makes data visible: close() flushes on the writer, and
open() revalidates on the reader. A descriptor that stays open is not enough.

SPDX-License-Identifier: GPL-2.0-only
"""
import os
import sys

NAME = "cto.txt"


def look(fd):
    return os.pread(fd, 100, 0).decode()


def main(writer, reader):
    with open(os.path.join(writer, NAME), "w") as f:
        f.write("one")
    old = os.open(os.path.join(reader, NAME), os.O_RDONLY)
    print("1. reader, first open:            ", look(old))

    w = os.open(os.path.join(writer, NAME), os.O_WRONLY)
    os.pwrite(w, b"two", 0)
    print("2. writer wrote, not closed:      ", look(old))

    os.close(w)
    print("3. writer closed, old descriptor: ", look(old))

    new = os.open(os.path.join(reader, NAME), os.O_RDONLY)
    print("4. writer closed, new open():     ", look(new))
    print("5. old descriptor, after that:    ", look(old))


if __name__ == "__main__":
    main(*(sys.argv[1:] or ["/mnt/c1", "/mnt/c2"]))
