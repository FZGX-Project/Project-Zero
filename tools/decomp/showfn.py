#!/usr/bin/env python3
"""Prints the assembly of functions from the dtk split, compactly (one instruction per line,
without the address/encoding columns).

Usage: showfn.py <dtk out dir> <symbol> [<symbol> ...] [--max N]
"""
import re
import sys
from pathlib import Path

FN_RE = re.compile(r"^\.fn (\S+),")
INSN_RE = re.compile(r"^/\* ([0-9A-F]+) [0-9A-F]+ (?: ?[0-9A-F]{2}){4} \*/\t(.*)$")


def main():
    args = sys.argv[1:]
    max_lines = 400
    if "--max" in args:
        i = args.index("--max")
        max_lines = int(args[i + 1])
        del args[i:i + 2]
    root, wanted = Path(args[0]), set(args[1:])
    files = list(root.glob("asm/auto_*_text.s")) + list(root.glob("*/asm/auto_*_text.s"))
    for f in files:
        cur, n = None, 0
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            m = FN_RE.match(line)
            if m:
                cur = m.group(1) if m.group(1) in wanted else None
                n = 0
                if cur:
                    print(f"== {cur}")
                continue
            if cur is None:
                continue
            if line.startswith(".endfn"):
                cur = None
                continue
            m = INSN_RE.match(line)
            if m:
                n += 1
                if n <= max_lines:
                    print(f"  {m.group(1)[-4:]} {m.group(2)}")
            elif line.startswith(".L"):
                print(line)


if __name__ == "__main__":
    main()
