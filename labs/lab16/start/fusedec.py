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

# TODO 1: describe struct fuse_in_header and struct fuse_out_header for the struct module.
#         Fields are in host byte order, without padding ("="): I = u32, i = s32, Q = u64,
#         H = u16. The in header has 40 bytes, the out header 16.
IN_HEADER = struct.Struct("=II")
OUT_HEADER = struct.Struct("=I")
assert IN_HEADER.size == 40 and OUT_HEADER.size == 16, "complete TODO 1"

# TODO 2: add the opcodes that appear in your traces (enum fuse_opcode).
OPCODES = {
    1: "LOOKUP", 26: "INIT",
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
    # TODO 3: decode the offset and size of READ, READDIR, and READDIRPLUS
    #         (struct fuse_read_in), and nlookup of FORGET (struct fuse_forget_in).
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
