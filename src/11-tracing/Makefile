# SPDX-License-Identifier: BSD-3-Clause
# Nothing to build: "all" only checks the syntax of the scripts.
# bpftrace resolves probes against the running kernel, so its check needs root and is a
# separate target to run in the lab VM.
SH := $(wildcard *.sh)
BT := $(wildcard *.bt)

all:
	@for f in $(SH); do sh -n $$f || exit 1; done
	@if command -v shellcheck >/dev/null; then shellcheck $(SH); fi
	@echo "11-tracing: $(words $(SH)) shell scripts checked"

check-bpf:
	@for f in $(BT); do echo "$$f"; bpftrace --dry-run $$f x >/dev/null || exit 1; done

clean:

.PHONY: all check-bpf clean
