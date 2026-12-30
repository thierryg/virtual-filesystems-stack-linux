# Lab 17: disk.c and server.c are incomplete; the header is the one of the course.
# SPDX-License-Identifier: GPL-2.0-only
SRC := ../../../src/05-tinyfs-fuse
FUSE_CFLAGS := $(or $(shell pkg-config --cflags fuse3 2>/dev/null),-D_FILE_OFFSET_BITS=64 -I/usr/local/include/fuse3)
FUSE_LIBS := $(or $(shell pkg-config --libs fuse3 2>/dev/null),-L/usr/local/lib -lfuse3)
CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra -std=gnu11 -I$(SRC) -I../../../src/04-tinyfs-common \
	  $(FUSE_CFLAGS)
LDLIBS += $(FUSE_LIBS) -lpthread
ifdef SAN
CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
endif
all: tinyfs-fuse
tinyfs-fuse: server.c disk.c $(SRC)/tinyfs.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ server.c disk.c $(LDLIBS)
clean:
	rm -f tinyfs-fuse
.PHONY: all clean
