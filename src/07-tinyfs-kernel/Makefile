# Build the four steps. Each one is a module named tinyfs: load one at a time.
# SPDX-License-Identifier: GPL-2.0-only
STEPS := step1 step2 step3 step4
all clean:
	for s in $(STEPS); do $(MAKE) -C $$s $@ || exit 1; done
.PHONY: all clean
