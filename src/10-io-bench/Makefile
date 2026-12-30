# Nothing to compile: "all" checks the Python files and the campaign definitions.
# SPDX-License-Identifier: GPL-2.0-only
.PHONY: all clean
all:
	python3 -m py_compile iobench.py report.py campaigns.py
	python3 iobench.py list > /dev/null
clean:
	rm -rf __pycache__
