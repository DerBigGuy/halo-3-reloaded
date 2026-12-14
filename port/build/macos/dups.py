#!/usr/bin/env python3
"""Record duplicate symbols to weaken using the order in the compiler response file."""
import os
import re
import shlex
import sys

log, weakdir, response = sys.argv[1:]
os.makedirs(weakdir, exist_ok=True)
with open(response, errors="surrogateescape") as f:
    order = {shlex.split(line)[0]: i for i, line in enumerate(f)}
symbol = None
objects = {}
files = []


def flush():
    global files
    if symbol and len(files) > 1:
        # ld can report the same definitions in a different order from its inputs.
        for f in sorted(files, key=order.__getitem__)[1:]:
            objects.setdefault(f, set()).add(symbol)
    files = []


with open(log, errors="surrogateescape") as f:
    for line in f:
        m = re.match(r"^duplicate symbol '(.*)' in:", line)
        if m:
            flush()
            symbol = m.group(1)
            if symbol.startswith("_"):
                symbol = symbol[1:]
        elif symbol and line.startswith("    ") and line[4:].rstrip("\n") in order:
            files.append(line[4:].rstrip("\n"))
        else:
            flush()
            symbol = None
flush()
for f, syms in objects.items():
    path = os.path.join(weakdir, os.path.basename(f) + ".txt")
    old = set(open(path).read().split("\n")) if os.path.exists(path) else set()
    open(path, "w").write("\n".join(sorted(old | syms | {""}) ))
    print(f)
