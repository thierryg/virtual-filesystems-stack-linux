# SPDX-License-Identifier: BSD-3-Clause
# KHDR: exported headers of the running kernel, when /usr/include is older
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra $(if $(KHDR),-isystem $(KHDR))
LDLIBS += -luring

all: uring_zc
uring_zc: uring_zc.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)
clean:
	rm -f uring_zc
.PHONY: all clean
