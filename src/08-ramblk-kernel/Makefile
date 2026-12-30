# Build the ramblk module. By default for the running (lab) kernel:
#   make KDIR=/opt/kernel/perf/build
# SPDX-License-Identifier: GPL-2.0-only
KDIR ?= $(firstword $(wildcard /lib/modules/$(shell uname -r)/build /opt/kernel/debug/build))

obj-m := ramblk.o

.PHONY: all clean
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
