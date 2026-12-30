# SPDX-License-Identifier: GPL-2.0-only
# Lab 18: map.c, file.c, and inode.c are incomplete. The other files come from step 4.
obj-m := tinyfs.o
tinyfs-y := super.o alloc.o map.o inode.o file.o dir.o namei.o
ccflags-y := -I$(src)/../../../src/04-tinyfs-common

ifeq ($(KERNELRELEASE),)
STEP4 := ../../../src/07-tinyfs-kernel/step4
COPIES := super.c alloc.c dir.c namei.c tinyfs.h
KDIR ?= $(firstword $(wildcard /lib/modules/$(shell uname -r)/build /opt/kernel/debug/build))
all: $(COPIES)
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
$(COPIES): %: $(STEP4)/%
	cp $< $@
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(COPIES)
.PHONY: all clean
endif
