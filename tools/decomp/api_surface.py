#!/usr/bin/env python3
"""Lists every library function (SDK, CRI, MSL, ...) that game code uses.

A function is "used" when a game function calls it (`bl`/`b` to it) or takes its address
(`lis/addi` of the symbol: callbacks). The result is the specification of the native platform
layer: each entry must be implemented in src/port (or made unnecessary).

Usage: api_surface.py <dtk dir> <funcdb.csv> <out.csv>
Output columns: class, name, symbol, address, calls, address_taken, callers (first few)
"""
import csv
import re
import sys
from collections import defaultdict
from pathlib import Path

FN_RE = re.compile(r"^\.fn (\S+),")
INSN_RE = re.compile(r"^/\* [0-9A-F]+ [0-9A-F]+ (?: ?[0-9A-F]{2}){4} \*/\t(\S+)\s*(.*)$")


def main():
    dtk, funcdb, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    rows = list(csv.DictReader(open(funcdb, encoding="utf-8")))
    by_symbol = {r["symbol"]: r for r in rows}  # symbols are globally unique in the dtk split
    game = {(r["module"], r["symbol"]) for r in rows if r["class"] == "game"}

    calls = defaultdict(int)
    taken = defaultdict(int)
    callers = defaultdict(set)
    asm_dirs = [("main", dtk / "out" / "asm")] + [(d.name, d / "asm") for d in sorted((dtk / "out").iterdir())
                                                  if d.is_dir() and (d / "asm").is_dir()]
    for module, asm_dir in asm_dirs:
        for f in list(asm_dir.glob("auto_*_text.s")) + list(asm_dir.glob("auto_*_init.s")):
            fn = None
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                m = FN_RE.match(line)
                if m:
                    fn = m.group(1)
                    continue
                if fn is None or (module, fn) not in game:
                    continue
                m = INSN_RE.match(line)
                if not m:
                    continue
                op, args = m.group(1), m.group(2)
                if op in ("bl", "b"):
                    target = args.strip()
                    r = by_symbol.get(target)
                    if r and r["class"] != "game":
                        calls[target] += 1
                        callers[target].add(fn)
                else:
                    for s in re.findall(r"([A-Za-z_]\w*)@(?:ha|l|sda21)", args):
                        r = by_symbol.get(s)
                        if r and r["class"] != "game" and op == "addi":
                            taken[s] += 1
                            callers[s].add(fn)

    used = sorted(set(calls) | set(taken), key=lambda s: (by_symbol[s]["class"], by_symbol[s]["name"]))
    with open(out, "w", newline="", encoding="utf-8") as fo:
        w = csv.writer(fo)
        w.writerow(["class", "name", "symbol", "module", "address", "calls", "address_taken", "callers"])
        for s in used:
            r = by_symbol[s]
            w.writerow([r["class"], r["name"], s, r["module"], r["address"], calls[s], taken[s],
                        " ".join(sorted(callers[s])[:6])])
    per_class = defaultdict(int)
    for s in used:
        per_class[by_symbol[s]["class"]] += 1
    print(f"{len(used)} library functions used by game code: {dict(per_class)}")


if __name__ == "__main__":
    main()
