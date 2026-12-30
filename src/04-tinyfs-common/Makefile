# SPDX-License-Identifier: BSD-3-Clause
CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra -std=gnu11
all: mkfs.tinyfs
mkfs.tinyfs: mkfs.tinyfs.c tinyfs_format.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<
clean:
	rm -rf mkfs.tinyfs __pycache__
.PHONY: all clean
