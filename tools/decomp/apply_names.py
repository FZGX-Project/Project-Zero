#!/usr/bin/env python3
"""Rewrites m2c drafts with the best known function names (readability for decompilers).

Sources, in priority order: identification CSVs (address,name,...) given with --ids (DOL
addresses), then the `name` column of funcdb.csv. Names ending in '?' are used without the '?'
but marked with a /*?*/ comment.

Usage: apply_names.py <funcdb.csv> <drafts dir> <out dir> [--ids a.csv b.csv ...]
"""
import argparse
import csv
import re
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("funcdb", type=Path)
    ap.add_argument("drafts", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--ids", type=Path, nargs="*", default=[])
    args = ap.parse_args()

    rows = list(csv.DictReader(open(args.funcdb, encoding="utf-8")))
    ids = {}
    for p in args.ids:
        if p.exists():
            for r in csv.DictReader(open(p, encoding="utf-8")):
                ids[int(r["address"], 16)] = r["name"]
    rename = {}
    for r in rows:
        sym, name = r["symbol"], r["name"]
        if r["module"] == "main" and int(r["address"], 16) in ids:
            name = ids[int(r["address"], 16)]
        if name != sym and name:
            uncertain = name.endswith("?")
            rename[sym] = name.rstrip("?") + ("/*?*/" if uncertain else "")
    pattern = re.compile(r"\b(fn_[0-9A-Fa-f_]+|lbl_[0-9A-Fa-f_]+)\b")

    n = 0
    for f in args.drafts.rglob("*.c"):
        if f.parts[-2].startswith("_"):
            continue
        text = f.read_text(encoding="utf-8", errors="replace")
        new = pattern.sub(lambda m: rename.get(m.group(1), m.group(1)), text)
        dst = args.out / f.relative_to(args.drafts)
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(new, encoding="utf-8")
        n += 1
    print(f"{n} drafts written, {len(rename)} symbols renamed")


if __name__ == "__main__":
    main()
