# SPDX-License-Identifier: GPL-2.0-only
FUSE_CFLAGS := $(or $(shell pkg-config --cflags fuse3 2>/dev/null),-D_FILE_OFFSET_BITS=64 -I/usr/local/include/fuse3)
FUSE_LIBS := $(or $(shell pkg-config --libs fuse3 2>/dev/null),-L/usr/local/lib -lfuse3)
CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra -std=gnu11 -I../04-tinyfs-common $(FUSE_CFLAGS)
LDLIBS += $(FUSE_LIBS) -lpthread
# make SAN=1: address and undefined behavior sanitizers
ifdef SAN
CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
endif
all: tinyfs-fuse
tinyfs-fuse: server.c disk.c tinyfs.h ../04-tinyfs-common/tinyfs_format.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ server.c disk.c $(LDLIBS)
clean:
	rm -f tinyfs-fuse *.o
.PHONY: all clean
