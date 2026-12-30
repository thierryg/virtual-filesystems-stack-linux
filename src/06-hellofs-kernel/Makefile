# SPDX-License-Identifier: GPL-2.0-only
KDIR ?= $(firstword $(wildcard /lib/modules/$(shell uname -r)/build /opt/kernel/debug/build))
obj-m := hellofs.o

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
test: all
	sh test.sh
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
.PHONY: all test clean
