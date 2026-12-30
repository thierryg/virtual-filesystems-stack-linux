# Build every example. Kernel modules use the running lab kernel by default:
#   make KDIR=/opt/kernel/perf/build
# SPDX-License-Identifier: GPL-2.0-only
KDIR ?= $(firstword $(wildcard /lib/modules/$(shell uname -r)/build /opt/kernel/debug/build))
DIRS := $(patsubst %/Makefile,%,$(wildcard [0-9][0-9]-*/Makefile))
export KDIR
.PHONY: all clean $(DIRS)
all: $(DIRS)
$(DIRS):
	$(MAKE) -C $@
clean:
	for d in $(DIRS); do $(MAKE) -C $$d clean; done
