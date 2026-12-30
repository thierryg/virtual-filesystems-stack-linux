# Programs for the mount API: newmount, lsmnt, mntwatch.
# SPDX-License-Identifier: GPL-2.0-only
CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra
PROGS := newmount lsmnt mntwatch
.PHONY: all clean
all: $(PROGS)
$(PROGS): %: %.c mount-uapi.h
	$(CC) $(CFLAGS) -o $@ $<
clean:
	rm -f $(PROGS)
