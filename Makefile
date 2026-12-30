# Makefile - build the PDFs, the images, the example code, and run the tests.
#
#   make images       PDF tools and lab image (docker/), about 25 minutes the first time
#   make pdf          the whole course in one file: book/linux-vfs.pdf
#   make check        validate the Markdown sources
#   make diagrams     regenerate the charts from results/
#   make code         compile every program and module of src/ in the lab container
#   make test         run every lab check in lab VMs, JOBS at a time
#   make shell        interactive shell in the lab VM
#   make vm CMD="lsblk"     one command in the lab VM
#   make lint         shellcheck and Python byte-compilation
#   make clean        remove build/ and compiled files
#   make clean-images remove the two Docker images of this course
# SPDX-License-Identifier: BSD-3-Clause
CMD ?= lsblk
JOBS ?= 3
.PHONY: images pdf-image lab-image pdf check diagrams code test shell vm lint clean clean-images

images: pdf-image lab-image

pdf-image:
	docker build -t vfs-course/pdf docker/pdf

lab-image:
	docker build -t vfs-course/lab:7.4 docker/lab

pdf:
	tools/docker-pdf.sh --all -o book/linux-vfs.pdf

check:
	python3 tools/md2pdf.py --check

diagrams:
	tar cf - diagrams results src/10-io-bench | docker run --rm -i --network none vfs-course/pdf sh -ec \
	  'tar xf -; for f in diagrams/charts/*.py; do echo "$$f" >&2; python3 "$$f" >&2; done; tar cf - diagrams/svg' | tar xf -

code:
	docker/lab/run.sh -c 'make -C src'

test:
	tests/run-labs.sh -j $(JOBS)

shell:
	docker/lab/run.sh

vm:
	docker/lab/run.sh '$(CMD)'

lint:
	shellcheck -S warning docker/lab/*.sh tools/*.sh tests/*.sh labs/*/check.sh
	python3 -m compileall -q tools diagrams labs src tests

clean:
	rm -rf build
	find src labs tests \( -name '*.o' -o -name '*.ko' -o -name '*.mod' -o -name '*.mod.c' \) -delete

clean-images:
	docker rmi vfs-course/lab:7.4 vfs-course/pdf
