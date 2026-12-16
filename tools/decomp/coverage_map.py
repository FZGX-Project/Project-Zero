#!/usr/bin/env python3
"""Maps a coverage log of the original game onto the function database.

The coverage log comes from a development tool that is not published (it ran the original game's code
with GC_COVERAGE=<file>): lines "module <id> <section> <addr> <size>" (the OS module list at
exit, i.e. where every REL was linked) and "hit <order> <addr> <frame>" (first call of a function).

Writes <out>.csv: module, symbol, name, unit, class, first_order, first_frame - one row per function
that ran - and prints a per-module / per-unit summary.

Usage: coverage_map.py <funcdb.csv> <data dir> <coverage.txt> <out.csv>
"""
import csv
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path


def module_ids(data_dir: Path):
    """REL module id -> funcdb module name."""
    ids = {1: "main_rel"}
    for rel in (data_dir / "files").glob("fze.*.rel"):
        mid = struct.unpack(">I", rel.read_bytes()[:4])[0]
        ids[mid] = rel.name[len("fze."):-len(".rel")]
    return ids


def main():
    funcdb, data_dir, cov, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4])
    rows = list(csv.DictReader(open(funcdb, encoding="utf-8")))
    by_mod_addr = {(r["module"], int(r["address"], 16)): r for r in rows}
    names = module_ids(data_dir)

    # Module lists: either one list (old logs) or "snapshot <first hit>" blocks, each valid from that
    # hit on, because RELs are linked/unlinked at changing addresses during a session.
    snapshots = []  # (first_hit, [(lo, hi, module name, section index)])
    hits = []
    for line in cov.read_text().splitlines():
        p = line.split()
        if p[0] == "snapshot":
            snapshots.append((int(p[1]), []))
        elif p[0] == "module":
            if not snapshots:
                snapshots.append((0, []))
            mid, sec, addr, size = int(p[1]), int(p[2]), int(p[3], 16), int(p[4], 16)
            if mid in names:
                snapshots[-1][1].append((addr, addr + size, names[mid], sec))
        elif p[0] == "hit":
            hits.append((int(p[1]), int(p[2], 16), int(p[3])))

    def sections_at(order):
        cur = []
        for first, secs in snapshots:
            if first <= order:
                cur = secs
            else:
                break
        return cur

    found, missing = [], 0
    for order, addr, frame in hits:
        row = None
        for lo, hi, mod, sec in sections_at(order):
            if lo <= addr < hi:
                row = by_mod_addr.get((mod, addr - lo))
                break
        if row is None:
            row = by_mod_addr.get(("main", addr))
        if row is None:
            missing += 1
            continue
        found.append((row, order, frame))

    with open(out, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["module", "symbol", "name", "unit", "class", "first_order", "first_frame"])
        for row, order, frame in found:
            w.writerow([row["module"], row["symbol"], row["name"], row["unit"], row["class"], order, frame])

    print(f"{len(hits)} hits, {len(found)} mapped to functions, {missing} unmapped")
    per_class = Counter(r["class"] for r, _, _ in found)
    print("by class:", dict(per_class))
    total_game = Counter(r["module"] for r in rows if r["class"] == "game")
    ran_game = Counter(r["module"] for r, _, _ in found if r["class"] == "game")
    for m in sorted(total_game):
        print(f"  {m:14s} game functions run {ran_game[m]:5d} / {total_game[m]:5d}")
    first_frames = defaultdict(list)
    for r, _, frame in found:
        if r["class"] == "game":
            first_frames[frame // 1000].append(r)
    print("game functions first called per 1000 frames:",
          " ".join(f"{k * 1000}:{len(v)}" for k, v in sorted(first_frames.items())))


if __name__ == "__main__":
    main()
