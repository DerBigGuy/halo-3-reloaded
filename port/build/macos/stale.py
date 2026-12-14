#!/usr/bin/env python3
"""List objects whose Clang dependency files are stale, relative to the repository root."""
from functools import lru_cache
import os
from pathlib import Path
import re
import sys


@lru_cache(maxsize=None)
def mtime(path):
    try:
        return os.stat(path).st_mtime_ns
    except (FileNotFoundError, NotADirectoryError):
        return None


# Clang's Makefile dependencies escape spaces, hashes, dollars, and continued lines.
TOKEN = re.compile(r"(?:\\[ #]|[^\s])+")


def stale(depfile, obj):
    obj_time = mtime(obj)
    if obj_time is None:
        return True
    cutoff = min(obj_time, mtime(depfile))
    text = depfile.read_text(errors="surrogateescape").replace("\\\n", "")
    target, _, prereqs = text.partition(":")
    if target != "deps" or not prereqs.strip():
        return True
    for token in TOKEN.findall(prereqs):
        path = token.replace(r"\ ", " ").replace(r"\#", "#").replace("$$", "$")
        stamp = mtime(path)
        if stamp is None or stamp > cutoff:
            return True
    return False


for depfile in Path(sys.argv[1]).glob("*/*.d"):
    obj = depfile.with_suffix(".o")
    if stale(depfile, obj):
        print(obj)
