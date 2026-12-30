#!/usr/bin/env python3
"""nbd.py - the transmission phase of NBD, both ends, in 90 lines.

Teaches what a network block device is: sectors and flushes on a TCP connection,
no files, no names, no users. The kernel driver (drivers/block/nbd.c) speaks
only this phase; the handshake that finds an export by name is left to user
space, and is omitted here because both ends agree on the size.

    nbd.py server IMAGE PORT              one process per connection
    nbd.py client DEVICE HOST PORT SIZE   returns once the device is ready

Lab VM only. SPDX-License-Identifier: GPL-2.0-only
"""
import fcntl
import os
import socket
import struct
import sys

SET_SOCK, SET_BLKSIZE, DO_IT, CLEAR_SOCK, SET_SIZE_BLOCKS, SET_TIMEOUT, SET_FLAGS = (
    0xAB00, 0xAB01, 0xAB03, 0xAB04, 0xAB07, 0xAB09, 0xAB0A)
READ, WRITE, DISC, FLUSH = range(4)
HAS_FLAGS, SEND_FLUSH = 1, 4
BLOCK = 4096


def receive(sock, size):
    data = bytearray()
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise EOFError
        data += part
    return bytes(data)


def serve(sock, image):
    fd = os.open(image, os.O_RDWR)
    while True:
        magic, _flags, kind, cookie, offset, length = struct.unpack(">IHHQQI", receive(sock, 28))
        assert magic == 0x25609513
        if kind == DISC:
            return
        payload = b""
        if kind == READ:
            payload = os.pread(fd, length, offset)
        elif kind == WRITE:
            os.pwrite(fd, receive(sock, length), offset)
        elif kind == FLUSH:
            os.fsync(fd)
        sock.sendall(struct.pack(">IIQ", 0x67446698, 0, cookie) + payload)


def server(image, port):
    listener = socket.create_server(("", int(port)))
    while True:
        sock, peer = listener.accept()
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        if os.fork() == 0:
            print("nbd: connection from", peer[0], flush=True)
            try:
                serve(sock, image)
            except EOFError:
                pass
            os._exit(0)
        sock.close()


def client(device, host, port, size):
    sock = socket.create_connection((host, int(port)))
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    dev = os.open(device, os.O_RDWR)
    fcntl.ioctl(dev, SET_BLKSIZE, BLOCK)
    fcntl.ioctl(dev, SET_SIZE_BLOCKS, int(size) // BLOCK)
    fcntl.ioctl(dev, SET_FLAGS, HAS_FLAGS | SEND_FLUSH)
    fcntl.ioctl(dev, SET_TIMEOUT, 5)
    fcntl.ioctl(dev, SET_SOCK, sock.fileno())
    if os.fork() == 0:                    # DO_IT blocks for the life of the device
        try:
            fcntl.ioctl(dev, DO_IT)
        except OSError as error:
            print("nbd: disconnected:", error, flush=True)
        fcntl.ioctl(dev, CLEAR_SOCK)
        os._exit(0)


if __name__ == "__main__":
    {"server": server, "client": client}[sys.argv[1]](*sys.argv[2:])
