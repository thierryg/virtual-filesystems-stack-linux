#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""fusedec.py - decode the FUSE messages in an strace log of a FUSE server.

It teaches the two headers of the protocol: every request starts with struct
fuse_in_header, and every reply with struct fuse_out_header (include/uapi/linux/fuse.h).

    strace -f -xx -s 4096 -e trace=read,splice,writev -o server.trace -p PID
    fusedec.py server.trace            one line per message
    fusedec.py --opcodes server.trace  request names only, one per line
"""
import argparse
import os
import re
import struct
import sys

# struct fuse_in_header: len, opcode, unique, nodeid, uid, gid, pid, total_extlen, padding
IN_HEADER = struct.Struct("=IIQQIIIHH")
# struct fuse_out_header: len, error, unique
OUT_HEADER = struct.Struct("=IiQ")

OPCODES = {
    1: "LOOKUP", 2: "FORGET", 3: "GETATTR", 4: "SETATTR", 5: "READLINK", 6: "SYMLINK",
    8: "MKNOD", 9: "MKDIR", 10: "UNLINK", 11: "RMDIR", 12: "RENAME", 13: "LINK",
    14: "OPEN", 15: "READ", 16: "WRITE", 17: "STATFS", 18: "RELEASE", 20: "FSYNC",
    21: "SETXATTR", 22: "GETXATTR", 23: "LISTXATTR", 24: "REMOVEXATTR", 25: "FLUSH",
    26: "INIT", 27: "OPENDIR", 28: "READDIR", 29: "RELEASEDIR", 30: "FSYNCDIR",
    31: "GETLK", 32: "SETLK", 33: "SETLKW", 34: "ACCESS", 35: "CREATE", 36: "INTERRUPT",
    37: "BMAP", 38: "DESTROY", 39: "IOCTL", 40: "POLL", 41: "NOTIFY_REPLY",
    42: "BATCH_FORGET", 43: "FALLOCATE", 44: "READDIRPLUS", 45: "RENAME2", 46: "LSEEK",
    47: "COPY_FILE_RANGE", 48: "SETUPMAPPING", 49: "REMOVEMAPPING", 50: "SYNCFS",
    51: "TMPFILE", 52: "STATX", 53: "COPY_FILE_RANGE_64",
}

HEX_STRING = re.compile(r'"((?:\\x[0-9a-f]{2})+)"')
RESULT = re.compile(r"\)\s*=\s*(\d+)")


def messages(path):
    """Yield (kind, bytes) for each read() and writev() that completed with data."""
    with open(path, encoding="ascii", errors="replace") as log:
        for line in log:
            kind = "in" if re.search(r"\bread\b", line) else \
                   "out" if re.search(r"\bwritev\b", line) else None
            result = RESULT.search(line)
            if not kind or not result:
                continue
            data = b"".join(bytes.fromhex(s.replace("\\x", ""))
                            for s in HEX_STRING.findall(line))
            if len(data) == int(result.group(1)):
                yield kind, data


def detail(opcode, body):
    """Describe the arguments of the requests met in this lab."""
    if opcode in (1, 10, 11):
        return repr(body.rstrip(b"\0").decode(errors="replace"))    # the body is the name
    if opcode in (15, 28, 44) and len(body) >= 20:
        _fh, offset, size = struct.unpack_from("=QQI", body)
        return f"offset={offset} size={size}"
    if opcode in (14, 27) and len(body) >= 4:
        return f"flags={struct.unpack_from('=I', body)[0]:#o}"
    if opcode in (22, 23) and len(body) >= 8:
        name = body[8:].rstrip(b"\0").decode(errors="replace")
        return f"size={struct.unpack_from('=I', body)[0]} {name}".rstrip()
    if opcode == 2 and len(body) >= 8:
        return f"nlookup={struct.unpack_from('=Q', body)[0]}"
    if opcode == 26 and len(body) >= 8:
        return "protocol=%d.%d" % struct.unpack_from("=II", body)
    return ""


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("trace")
    parser.add_argument("--opcodes", action="store_true", help="request names only")
    args = parser.parse_args()

    pending = {}
    for kind, data in messages(args.trace):
        if kind == "in" and len(data) >= IN_HEADER.size:
            length, opcode, unique, nodeid, uid, _gid, pid, _ext, _pad = \
                IN_HEADER.unpack_from(data)
            if length != len(data) or opcode not in OPCODES:
                continue            # a read() that is not from the FUSE device
            pending[unique] = OPCODES[opcode]
            if args.opcodes:
                print(OPCODES[opcode])
            else:
                print(f"-> unique={unique:<5} {OPCODES[opcode]:<12} nodeid={nodeid:<3} "
                      f"uid={uid} pid={pid} {detail(opcode, data[IN_HEADER.size:])}".rstrip())
        elif kind == "out" and len(data) >= OUT_HEADER.size:
            length, error, unique = OUT_HEADER.unpack_from(data)
            if length != len(data) or args.opcodes:
                continue
            text = os.strerror(-error) if error else f"{length - OUT_HEADER.size} bytes"
            print(f"<- unique={unique:<5} {pending.get(unique, '?'):<12} {text}")


if __name__ == "__main__":
    try:
        main()
    except BrokenPipeError:
        sys.exit(0)
