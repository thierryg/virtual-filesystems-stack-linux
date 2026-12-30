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

    # TODO 1: open the file for writing on the writer, write "two" at offset 0,
    #         do not close it, and print what the reader sees with look(old).
    # TODO 2: close it, and print what the old descriptor of the reader sees.
    # TODO 3: open the file again on the reader. Print the new and the old descriptor.


if __name__ == "__main__":
    main(*(sys.argv[1:] or ["/mnt/c1", "/mnt/c2"]))
