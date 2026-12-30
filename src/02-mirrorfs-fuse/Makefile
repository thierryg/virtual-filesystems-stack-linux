# SPDX-License-Identifier: BSD-3-Clause
# pkg-config fails when a private dependency of libfuse (libnuma) has no .pc file
FUSE_CFLAGS := $(or $(shell pkg-config --cflags fuse3 2>/dev/null),-D_FILE_OFFSET_BITS=64 -I/usr/local/include/fuse3)
FUSE_LIBS := $(or $(shell pkg-config --libs fuse3 2>/dev/null),-L/usr/local/lib -lfuse3)
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra $(FUSE_CFLAGS) $(SAN)
LDLIBS += $(FUSE_LIBS) -pthread

# make SAN="-fsanitize=address,undefined" adds the sanitizers
all: mirrorfs
mirrorfs: mirrorfs.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)
test: all
	sh test.sh
clean:
	rm -f mirrorfs
.PHONY: all test clean
