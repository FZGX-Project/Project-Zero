#!/usr/bin/env python3
"""Source-unit database: which functions and data each original source file owns, and how units
depend on each other. Drives the order of the decompilation waves.

Data ownership: modules are linked in source-unit order, so every data/bss symbol belongs to one
of the units that reference it and the owners appear in the same order as the units' code. Each
data symbol is assigned to the referencing unit that keeps the assignment monotone in link order
(unreferenced symbols go to the unit currently "open").

Outputs (in <out dir>):
  units.csv   module, unit, functions, game_functions_run (if coverage given), first_frame, deps, level
  data.csv    module, symbol, section, address, size, owner_unit, referencing_units
  unit_deps.csv  module, unit, depends_on (unit), calls, data_refs

Usage: build_unitdb.py <dtk dir> <funcdb.csv> <out dir> [--coverage coverage.csv]
"""
import argparse
import csv
import re
from collections import Counter, defaultdict
from pathlib import Path

SYM_RE = re.compile(r"^(\S+) = (\.\w+):0x([0-9A-Fa-f]+); // type:(\w+)(?: size:0x([0-9A-Fa-f]+))?")
FN_RE = re.compile(r"^\.fn (\S+),")
INSN_RE = re.compile(r"^/\* [0-9A-F]+ [0-9A-F]+ (?: ?[0-9A-F]{2}){4} \*/\t(\S+)\s*(.*)$")
REF_RE = re.compile(r"([A-Za-z_]\w*)@(?:ha|l|sda21)")
DATA_SECTIONS = {".data", ".rodata", ".bss", ".sdata", ".sbss", ".sdata2", ".sbss2"}


def module_dirs(root: Path):
    yield "main", root / "cfg" / "main", root / "out" / "asm"
    for d in sorted((root / "cfg").iterdir()):
        if d.name != "main":
            yield d.name, d, root / "out" / d.name / "asm"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dtk", type=Path)
    ap.add_argument("funcdb", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--coverage", type=Path)
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    funcs = list(csv.DictReader(open(args.funcdb, encoding="utf-8")))
    fn_unit = {r["symbol"]: (r["module"], r["unit"], r["class"]) for r in funcs}
    ran = {}
    if args.coverage and args.coverage.exists():
        for r in csv.DictReader(open(args.coverage, encoding="utf-8")):
            ran[r["symbol"]] = int(r["first_frame"])

    data_rows = []
    deps = defaultdict(Counter)       # (module, unit) -> Counter((module, unit) -> calls)
    data_deps = defaultdict(Counter)
    for module, cfg, asm_dir in module_dirs(args.dtk):
        syms = {}
        for line in (cfg / "symbols.txt").read_text(encoding="utf-8").splitlines():
            m = SYM_RE.match(line)
            if m:
                syms[m.group(1)] = (m.group(2), int(m.group(3), 16), m.group(4), int(m.group(5) or "0", 16))
        refs = defaultdict(set)  # data symbol -> set of (module, unit)
        for f in list(asm_dir.glob("auto_*_text.s")) + list(asm_dir.glob("auto_*_init.s")):
            fn = None
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                m = FN_RE.match(line)
                if m:
                    fn = m.group(1)
                    continue
                if fn is None or fn not in fn_unit or fn_unit[fn][2] != "game":
                    continue
                mi = INSN_RE.match(line)
                if not mi:
                    continue
                op, a = mi.group(1), mi.group(2)
                me = (fn_unit[fn][0], fn_unit[fn][1])
                if op in ("bl", "b"):
                    t = a.strip()
                    if t in fn_unit and fn_unit[t][2] == "game":
                        other = (fn_unit[t][0], fn_unit[t][1])
                        if other != me:
                            deps[me][other] += 1
                for s in REF_RE.findall(a):
                    if s in fn_unit and fn_unit[s][2] == "game":  # function address taken
                        other = (fn_unit[s][0], fn_unit[s][1])
                        if other != me:
                            deps[me][other] += 1
                    elif s in syms and syms[s][0] in DATA_SECTIONS:
                        refs[s].add(me)

        # unit link order = order of each unit's first function
        unit_order = {}
        for r in sorted((r for r in funcs if r["module"] == module and r["class"] == "game"),
                        key=lambda r: int(r["address"], 16)):
            unit_order.setdefault(r["unit"], len(unit_order))
        # Data reached only through other data (pointer tables, string tables) belongs with the
        # objects that point at it: propagate code references along data -> data pointers.
        pointed_from = defaultdict(set)
        for f in asm_dir.glob("auto_*.s"):
            if f.name.endswith("_text.s") or f.name.endswith("_init.s"):
                continue
            cur_obj = None
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                mo = re.match(r"^\.obj (\S+),", line)
                if mo:
                    cur_obj = mo.group(1)
                    continue
                if line.startswith(".endobj"):
                    cur_obj = None
                    continue
                if cur_obj:
                    for tgt in re.findall(r"\.4byte ([A-Za-z_]\w*)", line):
                        if tgt in syms and tgt != cur_obj:
                            pointed_from[tgt].add(cur_obj)
        for _ in range(6):
            changed = False
            for tgt, srcs in pointed_from.items():
                if refs.get(tgt):
                    continue
                inherited = set()
                for s0 in srcs:
                    inherited |= refs.get(s0, set())
                if inherited:
                    refs[tgt] = set(inherited)
                    changed = True
            if not changed:
                break

        by_section = defaultdict(list)
        for s, (sec, addr, typ, size) in syms.items():
            if sec in DATA_SECTIONS and typ != "function":
                by_section[sec].append((addr, s, size))
        for sec, items in by_section.items():
            cur = None
            for addr, s, size in sorted(items):
                cands = sorted({u for (mod, u) in refs.get(s, ()) if mod == module and u in unit_order},
                               key=lambda u: unit_order[u])
                if cands:
                    later = [u for u in cands if cur is None or unit_order[u] >= unit_order[cur]]
                    cur = later[0] if later else cands[-1]
                owner = cur or "?"
                users = sorted({f"{mod}/{u}" for (mod, u) in refs.get(s, ())})
                data_rows.append((module, s, sec, f"0x{addr:08X}", f"0x{size:X}", owner, " ".join(users)))
                for (mod, u) in refs.get(s, ()):
                    if (mod, u) != (module, owner):
                        data_deps[(mod, u)][(module, owner)] += 1

    # unit table with dependency levels (cycles collapse onto the same level)
    units = defaultdict(lambda: {"functions": 0, "ran": 0, "first_frame": None})
    for r in funcs:
        if r["class"] != "game":
            continue
        u = units[(r["module"], r["unit"])]
        u["functions"] += 1
        if r["symbol"] in ran:
            u["ran"] += 1
            ff = ran[r["symbol"]]
            u["first_frame"] = ff if u["first_frame"] is None else min(u["first_frame"], ff)
    graph = {k: set(deps[k]) | set(data_deps[k]) for k in units}
    level = {}
    for _ in range(len(units) + 1):
        changed = False
        for k in units:
            lv = 1 + max((level.get(d, 0) for d in graph[k] if d in units and d != k), default=0)
            lv = min(lv, 50)
            if level.get(k) != lv:
                level[k], changed = lv, True
        if not changed:
            break

    with open(args.out / "units.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["module", "unit", "functions", "functions_run", "first_frame", "deps", "level"])
        for k in sorted(units, key=lambda k: (level[k], k)):
            u = units[k]
            w.writerow([k[0], k[1], u["functions"], u["ran"], "" if u["first_frame"] is None else u["first_frame"],
                        len(graph[k]), level[k]])
    with open(args.out / "data.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["module", "symbol", "section", "address", "size", "owner_unit", "referencing_units"])
        w.writerows(data_rows)
    with open(args.out / "unit_deps.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["module", "unit", "depends_on", "calls", "data_refs"])
        for k in sorted(units):
            for d in sorted(graph[k]):
                w.writerow([k[0], k[1], f"{d[0]}/{d[1]}", deps[k][d], data_deps[k][d]])
    lv = Counter(level.values())
    print(f"{len(units)} units, {len(data_rows)} data symbols; units per level: {dict(sorted(lv.items()))}")


if __name__ == "__main__":
    main()
