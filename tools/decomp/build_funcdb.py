#!/usr/bin/env python3
"""Builds the function database (funcdb.csv) from the decomp-toolkit split.

For every function: module, section, address, size, name, original translation unit (source file)
and how the unit was determined, plus the treatment class.

Translation units are recovered from the source-file names the game embeds in assert / debug
strings ("camera.c", "CMN is NULL in camera.c"): a function that references such a string belongs
to that file, and runs of functions between two functions of the same file are filled in (units
are contiguous in the binary). An optional reference split (another project's splits.txt files) is
only used to report agreement and to label the remaining gaps (`tu_source=ref`).

Usage: build_funcdb.py <dtk dir (config.yml, cfg/, out/)> <out csv> [--ref <reference config dir>] [--names <csv>]
"""
import argparse
import csv
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

SYM_RE = re.compile(r"^(\S+) = (\.\w+):0x([0-9A-Fa-f]+); // type:(\w+)(?: size:0x([0-9A-Fa-f]+))?")
OBJ_RE = re.compile(r"^\.obj (\S+),")
STRING_RE = re.compile(r'^\s*\.string "(.*)"')
FN_RE = re.compile(r"^\.fn (\S+),")
INSN_RE = re.compile(r"^/\* [0-9A-F]+ [0-9A-F]+ (?: ?[0-9A-F]{2}){4} \*/\t(\S+)\s*(.*)$")
FILE_RE = re.compile(r"(?<![A-Za-z0-9_])([A-Za-z_][A-Za-z0-9_]*)\.(c|cpp)\b")

# Library code in main.dol, by address range (decided from the SDK / middleware names found in it).
DOL_RANGES = [
    (0x80003100, 0x800055E0, "runtime"),   # .init: __start, memset/memcpy, TRK init stubs
    (0x800055E0, 0x80009FBC, "game"),      # game-side engine code at the start of .text
    (0x80009FBC, 0x8003A760, "sdk"),       # Dolphin SDK: PPC, OS, SI, EXI, DB, DVD, VI, PAD, AI, AR, ARQ, AX, DSP, CARD, GX
    (0x8003A760, 0x8005C298, "cri"),       # CRI ADX middleware (ADXT/ADXB/ADXF/SJ/SVM/cvFs/LSC/AXRNA/RNARES/mfCi)
    (0x8005C298, 0x80079654, "game"),      # sasnd sound library (from 0x8005C298) and the Amusement Vision engine library (mathutil, arc, avsystem, avload, avdisp, ...)
    (0x80079654, 0x80088648, "msl"),       # Metrowerks Standard Library (C runtime, stdio, string, math incl. sin/cos)
    (0x80088648, 0x8008E718, "trk"),       # MetroTRK debugger
    (0x8008E718, 0x80090000, "debug"),     # debugger / development hardware stubs after TRK
]

GAME_MODULES = {"main_rel", "customize", "option", "movie", "story", "title", "car_colchg", "sel",
                "replay", "pilotpoint", "winning", "profile", "interview"}
LIB_MODULES = {"movie_module": "cri"}  # CRI Sofdec


def module_dirs(root: Path):
    yield "main", root / "cfg" / "main", root / "out" / "asm"
    for d in sorted((root / "cfg").iterdir()):
        if d.name != "main":
            yield d.name, d, root / "out" / d.name / "asm"


def read_symbols(path: Path):
    syms = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        m = SYM_RE.match(line)
        if m:
            name, sec, addr, typ, size = m.groups()
            syms[name] = (sec, int(addr, 16), typ, int(size, 16) if size else 0)
    return syms


def _object_bytes(lines):
    """Reconstructs the bytes of one data object from dtk asm directives (relocations -> zeros), with the
    decoder of dataobj.py (verified byte for byte against the dtk .o files: .8byte, NaN-commented words,
    .rel, .string16 ...)."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import dataobj

    return dataobj.decode(lines)[0]


def read_strings(asm_dir: Path):
    """label -> [(offset, string)] for every NUL-terminated ASCII run (>= 3 chars) inside each data
    object, whether dtk wrote it as .string or as raw .4byte words merged with other data."""
    out = {}
    for f in asm_dir.glob("auto_*.s"):
        if f.name.endswith("_text.s") or f.name.endswith("_init.s"):
            continue
        label, body = None, []
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            m = OBJ_RE.match(line)
            if m:
                label, body = m.group(1), []
                continue
            if line.startswith(".endobj") and label:
                data = _object_bytes(body)
                found = []
                for sm in re.finditer(rb"[\x20-\x7e]{3,}\x00", data):
                    found.append((sm.start(), sm.group()[:-1].decode("ascii")))
                if found:
                    out[label] = found
                label = None
                continue
            if label:
                body.append(line)
    return out


def function_refs(asm_dir: Path, syms, strings_by_addr):
    """function name -> set of strings it references (with simple base-register tracking)."""
    refs = defaultdict(set)
    for f in asm_dir.glob("auto_*.s"):
        if not (f.name.endswith("_text.s") or f.name.endswith("_init.s")):
            continue
        fn, regs = None, {}
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            m = FN_RE.match(line)
            if m:
                fn, regs = m.group(1), {}
                continue
            m = INSN_RE.match(line)
            if not m or fn is None:
                continue
            op, args = m.group(1), [a.strip() for a in m.group(2).split(",")]
            # direct symbol references (lis/addi pairs, sda21 loads)
            for a in args:
                for s in re.findall(r"([A-Za-z_][\w.]*)@(?:ha|l|sda21)", a):
                    if s in syms:
                        sec, addr, _, _ = syms[s]
                        if (sec, addr) in strings_by_addr:
                            refs[fn].add(strings_by_addr[(sec, addr)])
            # base + offset: addi rD, rA, SYM@l  /  addi rD, rA, imm with rA = known symbol address
            if op in ("addi", "subi") and len(args) == 3:
                d, a, imm = args
                if imm.endswith("@l"):
                    s = imm[:-2]
                    if s in syms:
                        regs[d] = syms[s][:2]
                    continue
                if a in regs:
                    try:
                        v = int(imm, 0)
                    except ValueError:
                        regs.pop(d, None)
                        continue
                    sec, base = regs[a]
                    key = (sec, base + (v if op == "addi" else -v))
                    if key in strings_by_addr:
                        refs[fn].add(strings_by_addr[key])
                    if d != a:
                        regs.pop(d, None)
                    continue
            if args and re.fullmatch(r"r\d+", args[0]) and op not in ("stw", "stb", "sth", "stfs", "stfd", "cmpw", "cmplw", "cmpwi", "cmplwi"):
                regs.pop(args[0], None)
    return refs


def read_ref_units(ref_dir: Path, module: str):
    """Reference split: (section, start) -> subsystem directory name."""
    path = ref_dir / ("splits.txt" if module == "main" else f"{module}/splits.txt")
    units, cur = {}, None
    if not path.exists():
        return units
    for line in path.read_text(encoding="utf-8").splitlines():
        if line and not line[0].isspace() and line.endswith(":"):
            parts = line[:-1].split("/")
            cur = parts[-2] if len(parts) >= 2 and parts[-2] not in ("dol", "rel") else parts[-1].removesuffix(".c")
            continue
        m = re.match(r"\s+(\.\w+)\s+start:0x([0-9A-Fa-f]+)", line)
        if m and cur:
            units[(m.group(1), int(m.group(2), 16))] = cur
    return units


def read_extra_names(path: Path):
    """address -> name from a CSV whose first two columns are hex address and name (DOL only)."""
    names = {}
    if path and path.exists():
        for row in csv.reader(path.read_text(encoding="utf-8").splitlines()[1:]):
            if len(row) >= 2 and row[1] and not row[1].startswith(("fn_", "sub_", "FUN_")):
                names[int(row[0], 16)] = row[1]
    return names


def read_ref_names(ref_dir: Path, module: str):
    """(section, address) -> name from a reference symbols.txt (auto names skipped)."""
    path = ref_dir / ("symbols.txt" if module == "main" else f"{module}/symbols.txt")
    names = {}
    if path.exists():
        for name, (sec, addr, typ, _) in read_symbols(path).items():
            if typ == "function" and not re.match(r"(fn|lbl|func)_", name):
                names[(sec, addr)] = name
    return names


def read_unit_overrides(module):
    """Corrections of the source-unit attribution found while decompiling:
    tools/decomp/unit_overrides.csv (module,symbol,unit,reason)."""
    path = Path(__file__).resolve().parent / "unit_overrides.csv"
    out = {}
    if path.exists():
        for r in csv.DictReader(open(path, encoding="utf-8")):
            if r["module"] == module:
                out[r["symbol"]] = r["unit"]
    return out


def classify(module, addr, tu):
    if module in LIB_MODULES:
        return LIB_MODULES[module]
    if module == "sample":
        return "loader"
    if module in GAME_MODULES:
        return "game"
    for lo, hi, cls in DOL_RANGES:
        if lo <= addr < hi:
            return cls
    if tu and tu != "?":
        return "game"
    return "dol_unclassified"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dtk", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--ref", type=Path)
    ap.add_argument("--names", type=Path, help="extra DOL names (csv: address,name,...) from our own earlier analysis")
    args = ap.parse_args()

    rows, report = [], []
    for module, cfg, asm_dir in module_dirs(args.dtk):
        syms = read_symbols(cfg / "symbols.txt")
        strings = read_strings(asm_dir)
        strings_by_addr = {(syms[l][0], syms[l][1] + off): s for l, lst in strings.items() if l in syms for off, s in lst}
        refs = function_refs(asm_dir, syms, strings_by_addr)
        funcs = sorted(((v[0], v[1], n, v[3]) for n, v in syms.items() if v[2] == "function"), key=lambda t: (t[0], t[1]))

        # 1) direct evidence
        tu, src = {}, {}
        for sec, addr, name, size in funcs:
            files = Counter()
            for s in refs.get(name, ()):
                for m in FILE_RE.finditer(s):
                    files[m.group(1)] += 1
            if files:
                tu[name] = files.most_common(1)[0][0]
                src[name] = "string"
        # 2) fill runs between two functions of the same unit
        by_sec = defaultdict(list)
        for sec, addr, name, size in funcs:
            by_sec[sec].append(name)
        for names in by_sec.values():
            last_i, last_tu = None, None
            for i, n in enumerate(names):
                if n in tu:
                    if last_tu == tu[n] and last_i is not None:
                        for k in range(last_i + 1, i):
                            tu[names[k]], src[names[k]] = tu[n], "fill"
                    last_i, last_tu = i, tu[n]
        # 3) reference split for agreement and gaps
        ref_units = read_ref_units(args.ref, module) if args.ref else {}
        ref_by_func = {}
        if ref_units:
            starts = sorted(ref_units)
            for sec, addr, name, size in funcs:
                cand = [k for k in starts if k[0] == sec and k[1] <= addr]
                if cand:
                    ref_by_func[name] = ref_units[max(cand, key=lambda k: k[1])]
        agree = sum(1 for n in tu if n in ref_by_func and ref_by_func[n] == tu[n])
        compared = sum(1 for n in tu if n in ref_by_func)
        for sec, addr, name, size in funcs:
            if name not in tu and name in ref_by_func and not ref_by_func[name].startswith("fn_"):
                tu[name], src[name] = ref_by_func[name], "ref"
        n_string = sum(1 for v in src.values() if v == "string")
        n_fill = sum(1 for v in src.values() if v == "fill")
        n_ref = sum(1 for v in src.values() if v == "ref")
        report.append(f"{module}: {len(funcs)} functions, unit from strings {n_string}, filled {n_fill}, "
                      f"from reference {n_ref}, none {len(funcs) - len(tu)}; agreement with reference "
                      f"{agree}/{compared}")
        extra = read_extra_names(args.names) if module == "main" else {}
        ref_names = read_ref_names(args.ref, module) if args.ref else {}
        unit_fix = read_unit_overrides(module)
        for sec, addr, name, size in funcs:
            t = tu.get(name, "?")
            if name in unit_fix:
                t, src[name] = unit_fix[name], "override"
            label, label_src = name, "dtk" if not name.startswith("fn_") else "none"
            if label_src == "none" and addr in extra:
                label, label_src = extra[addr], "own"
            if label_src == "none" and (sec, addr) in ref_names:
                label, label_src = ref_names[(sec, addr)], "ref"
            rows.append((module, sec, f"0x{addr:08X}", f"0x{size:X}", name, label, label_src, t,
                         src.get(name, "none"), classify(module, addr, t)))

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with open(args.out, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["module", "section", "address", "size", "symbol", "name", "name_source", "unit", "unit_source", "class"])
        w.writerows(rows)
    print("\n".join(report))
    cls = Counter(r[9] for r in rows)
    print("names:", dict(Counter(r[6] for r in rows)))
    print("classes:", dict(cls))


if __name__ == "__main__":
    sys.exit(main())
