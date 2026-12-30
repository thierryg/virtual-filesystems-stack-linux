#!/bin/sh
# docker-pdf.sh - run md2pdf.py in the vfs-course/pdf image, without network.
#
#   tools/docker-pdf.sh --all -o book/linux-vfs.pdf
#
# Sources go in and PDFs come out as tar streams: bind mounts fail on some
# hosts (autofs, sshfs). The diagram cache survives in build/cache.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")/.."
# Only book/ comes back from the container: refuse any other output instead of losing it.
prev=""
for a; do
    case "$prev $a" in
    "-o book/"* | "--output book/"*) ;;
    "-o "* | "--output "*) echo "docker-pdf.sh: the output must be in book/: $a" >&2; exit 2 ;;
    esac
    prev=$a
done
image=${PDF_IMAGE:-vfs-course/pdf}
mkdir -p build/cache book
# Results are unpacked aside, then renamed one by one: builds can run in parallel.
tmp=$(mktemp -d build/pdf.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
tar cf - --exclude='*.ko' --exclude='*.o' README.md presentation labs appendices diagrams src tools results build/cache \
  | docker run --rm -i --network none -e "SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-}" "$image" sh -c '
      [ -n "$SOURCE_DATE_EPOCH" ] || unset SOURCE_DATE_EPOCH
      tar xf - && touch /tmp/start && mkdir -p book && python3 tools/md2pdf.py "$@" >&2
      echo $? > status
      find build/cache book status -type f \( -newer /tmp/start -o -name status \) -print0 | tar cf - --null -T -' md2pdf "$@" \
  | tar xf - -C "$tmp"
(cd "$tmp" && find build book -type f 2>/dev/null) | while IFS= read -r f; do mv -f "$tmp/$f" "$f"; done
exit "$(cat "$tmp/status")"
