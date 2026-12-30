#!/usr/bin/env python3
"""annotate.py - label a function_graph trace with the layer each function belongs to.

    annotate.py LAYERS.tsv TRACE          print known functions with their layer
    annotate.py --summary LAYERS.tsv TRACE   print the layers in the order they are entered

LAYERS.tsv has one "function<TAB>layer" pair per line. A layer of "?" is not filled in yet.
SPDX-License-Identifier: BSD-3-Clause
"""
import re
import sys

CALL = re.compile(r"\|(\s*)([A-Za-z_][\w.]*)(?: \[\w+\])?\(")


def main():
    args = sys.argv[1:]
    summary = args[:1] == ["--summary"]
    if summary:
        args = args[1:]
    if len(args) != 2:
        sys.exit(__doc__)
    layers = {}
    with open(args[0], encoding="ascii") as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                name, layer = line.rstrip("\n").split("\t")
                layers[name] = layer
    missing = sorted(n for n, layer in layers.items() if layer == "?")
    order = []
    with open(args[1], encoding="utf-8", errors="replace") as f:
        for line in f:
            m = CALL.search(line)
            # The compiler can add a suffix: ext4_mpage_readpages.isra.0
            name = m.group(2).split(".")[0] if m else None
            if name not in layers:
                continue
            layer = layers[name]
            if layer not in order:
                order.append(layer)
            if not summary:
                print(f"{layer:<12}|{m.group(1)}{name}()")
    if summary:
        print(" > ".join(order))
    if missing:
        sys.exit("still to label: " + ", ".join(missing))


if __name__ == "__main__":
    main()
