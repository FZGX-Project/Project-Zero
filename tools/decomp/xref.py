#!/usr/bin/env python3
"""Who references a symbol, across main.dol and all modules.

  xref.py <work dir> <symbol> [<symbol> ...]

Prints the functions that call it or take its address (with their unit from funcdb), and the data
objects that point at it.
"""
import csv
import re
import sys
from collections import defaultdict
from pathlib import Path

FN_RE = re.compile(r"^\.fn (\S+),")
OBJ_RE = re.compile(r"^\.obj (\S+),")


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    work, wanted = Path(sys.argv[1]), set(sys.argv[2:])
    funcdb = {r["symbol"]: r for r in csv.DictReader(open(work / "funcdb.csv", encoding="utf-8"))}
    hits = defaultdict(lambda: defaultdict(set))  # symbol -> kind -> set(where)
    dirs = [work / "dtk" / "out" / "asm"] + sorted(d / "asm" for d in (work / "dtk" / "out").iterdir() if (d / "asm").is_dir())
    pat = re.compile(r"\b(" + "|".join(re.escape(w) for w in wanted) + r")\b")
    for d in dirs:
        for f in d.glob("auto_*.s"):
            text_file = f.name.endswith("_text.s") or f.name.endswith("_init.s")
            cur = None
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                m = (FN_RE if text_file else OBJ_RE).match(line)
                if m:
                    cur = m.group(1)
                    continue
                if not cur or line.startswith((".endfn", ".endobj")):
                    continue
                for s in pat.findall(line):
                    if s == cur:
                        continue
                    if text_file:
                        kind = "called by" if re.search(r"\tb(l)?\s+" + re.escape(s) + r"\b", line) else "referenced by"
                    else:
                        kind = "pointed to by data"
                    hits[s][kind].add(cur)
    for s in sorted(wanted):
        print(f"== {s}" + (f"  ({funcdb[s]['module']}/{funcdb[s]['unit']}, {funcdb[s]['class']})" if s in funcdb else ""))
        if not hits[s]:
            print("   (no references)")
        for kind, where in hits[s].items():
            items = []
            for w in sorted(where):
                r = funcdb.get(w)
                items.append(f"{w}" + (f" [{r['module']}/{r['unit']}]" if r else ""))
            print(f"   {kind} ({len(items)}): " + ", ".join(items[:40]) + (" ..." if len(items) > 40 else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
