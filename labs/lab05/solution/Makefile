# SPDX-License-Identifier: GPL-2.0-only
KDIR ?= $(firstword $(wildcard /lib/modules/$(shell uname -r)/build /opt/kernel/debug/build))

obj-m := emptyfs.o

.PHONY: all clean
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
