# SPDX-License-Identifier: GPL-2.0-only
# One Makefile for both passes: kbuild reads the first part, make the second.
obj-m := tinyfs.o
tinyfs-y := super.o alloc.o map.o inode.o file.o dir.o namei.o
ccflags-y := -I$(src)/../../04-tinyfs-common
ccflags-$(WRONG_LOCK_ORDER) += -DTINYFS_WRONG_LOCK_ORDER

ifeq ($(KERNELRELEASE),)
KDIR ?= $(firstword $(wildcard /lib/modules/$(shell uname -r)/build /opt/kernel/debug/build))
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
.PHONY: all clean
endif
