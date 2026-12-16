#!/usr/bin/env python3
"""Bookkeeping for the decompilation of the game code.

Conventions (see docs/DECOMP.md):
  * every decompiled function is preceded by a line  `/* @orig <module> 0x<address> */`
  * renames are registered in tools/decomp/names/units/<module>__<unit>.csv  (symbol,name)
  * every function and global of a unit is declared in the unit's own header; the zero-initialised globals that no
    function file defines are in src/game/dol/main_data.c (main.dol) and src/game/main/rel_data.c (main.rel)

Subcommands:
  status     <work dir>                       progress numbers per module (+ docs/progress.csv)
  package    <work dir> <module> <unit> [--chunk N --part K | --chunk N --next] [--range LO-HI]
             write a work package (markdown) for a unit (--next: the next N functions not done yet;
             --boot with --next: the ones the game runs first come first)
  rename     <work dir>                       apply all registered renames to src/game sources
  syncnames  <work dir> [--check]             register the names of decompiled functions that are missing
                                              from the registry (from the definition after each @orig);
                                              --check writes nothing and exits 1 on a name it would register
                                              or on a MISMATCH
  syncnames  <work dir> --globals             (writes nothing) every registered global of a game unit is
                                              defined under that name in src/game (or, for an SDK object the
                                              port provides, in src/port / src/render); exit 1 on a dangling name
  check      <work dir> [files...]            syntax-check game sources with clang (all if none given)
  fixincludes <work dir>                      add headers for functions/globals a unit uses but cannot see (after rename)

<work dir> = the decompilation's work folder, given as the argument (funcdb.csv, signatures.csv, unitdb/, dtk/,
drafts_named/, coverage_session1.csv); it is not part of the repository.
"""
import csv
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
GAME = REPO / "src" / "game"
NAMES_DIR = REPO / "tools" / "decomp" / "names" / "units"
ORIG_RE = re.compile(r"/\* @orig (\w+) 0x([0-9A-Fa-f]+) \*/")
FN_RE = re.compile(r"^\.fn (\S+),")
INSN_RE = re.compile(r"^/\* ([0-9A-F]+) [0-9A-F]+ (?: ?[0-9A-F]{2}){4} \*/\t(\S+)\s*(.*)$")
OBJ_RE = re.compile(r"^\.obj (\S+),")
ENDOBJ_RE = re.compile(r"^\.endobj (\S+)")

MODULE_DIR = {"main": "dol", "main_rel": "main"}  # funcdb module -> src/game subfolder (others: same name)


def unit_dir(module):
    return MODULE_DIR.get(module, module)


def safe_unit(unit):
    return unit if unit and unit != "?" else "unknown"


def load_funcdb(work):
    return list(csv.DictReader(open(work / "funcdb.csv", encoding="utf-8")))


SPECIAL = {"_prolog", "_epilog", "_unresolved"}


def default_name(module, symbol):
    """Names that must differ from the dtk symbol: per-module REL entry points, the DOL main()."""
    if symbol in SPECIAL:
        return f"{unit_dir(module)}_{symbol.lstrip('_')}"
    if module == "main" and symbol == "main":
        return "game_main"
    return None


def load_renames():
    """(module, symbol) -> name. Registry files: tools/decomp/names/units/*.csv with columns module,symbol,name."""
    ren = {}
    if NAMES_DIR.exists():
        for f in sorted(NAMES_DIR.glob("*.csv")):
            for r in csv.DictReader(open(f, encoding="utf-8")):
                if r.get("module") and r.get("symbol") and r.get("name"):
                    ren[(r["module"], r["symbol"])] = r["name"]
    return ren


def current_name(ren, module, symbol, fallback=None):
    return ren.get((module, symbol)) or default_name(module, symbol) or fallback or symbol


def done_functions():
    """(module, address) of every decompiled function, from the @orig markers."""
    done = {}
    for f in GAME.rglob("*.c"):
        for m in ORIG_RE.finditer(f.read_text(encoding="utf-8", errors="replace")):
            done[(m.group(1), int(m.group(2), 16))] = f
    return done


def asm_dir(work, module):
    return work / "dtk" / "out" / ("asm" if module == "main" else f"{module}/asm")


def cmd_package(work, module, unit, chunk=0, part=0, addr_range=None, next_only=False, boot=False):
    funcs = load_funcdb(work)
    ren = load_renames()
    done = done_functions()
    ran = {}
    cov = work / "coverage_session1.csv"
    if cov.exists():
        for r in csv.DictReader(open(cov, encoding="utf-8")):
            ran[r["symbol"]] = int(r["first_frame"])
    by_sym = {r["symbol"]: r for r in funcs}
    if addr_range:  # all game functions of the module in an address range, whatever their unit
        lo, hi = addr_range
        mine = sorted([r for r in funcs if r["module"] == module and r["class"] == "game"
                       and lo <= int(r["address"], 16) < hi], key=lambda r: int(r["address"], 16))
    else:
        mine = sorted([r for r in funcs if r["module"] == module and r["unit"] == unit and r["class"] == "game"],
                      key=lambda r: int(r["address"], 16))
    if next_only:  # --next: the first `chunk` functions that are not decompiled yet
        mine = [r for r in mine if (r["module"], int(r["address"], 16)) not in done]
        part = 0
        if boot:  # --boot: those the game runs first (coverage session) come first
            mine.sort(key=lambda r: (ran.get(r["symbol"], 1 << 30), int(r["address"], 16)))
    if chunk:
        mine = mine[part * chunk:(part + 1) * chunk]
    mine_syms = {r["symbol"] for r in mine}

    # call graph from the asm: callers of my functions in other units, callees outside
    callers, callees = defaultdict(set), defaultdict(set)
    for mod_dir in [work / "dtk" / "out" / "asm"] + [d / "asm" for d in (work / "dtk" / "out").iterdir() if (d / "asm").is_dir()]:
        for f in list(mod_dir.glob("auto_*_text.s")) + list(mod_dir.glob("auto_*_init.s")):
            fn = None
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                m = FN_RE.match(line)
                if m:
                    fn = m.group(1)
                    continue
                mi = INSN_RE.match(line)
                if not mi or not fn:
                    continue
                if mi.group(2) in ("bl", "b"):
                    t = mi.group(3).strip()
                    if t in mine_syms and fn not in mine_syms:
                        callers[t].add(fn)
                    if fn in mine_syms and t in by_sym and t not in mine_syms:
                        callees[fn].add(t)

    data = [r for r in csv.DictReader(open(work / "unitdb" / "data.csv", encoding="utf-8"))
            if r["module"] == module and r["owner_unit"] == unit]

    def label(sym):
        r = by_sym.get(sym)
        n = current_name(ren, r["module"], sym, r["name"]) if r else sym
        where = f"{r['module']}/{r['unit']}" if r else "?"
        cls = r["class"] if r else "?"
        return f"{n}" + (f" [{sym}]" if n != sym else "") + f" ({where}, {cls})"

    out = []
    title = f"{module}/{unit}" + (f" part {part + 1}" if chunk else "")
    out.append(f"# Work package: {title}")
    out.append("")
    out.append(f"Target files: `src/game/{unit_dir(module)}/{safe_unit(unit)}.c` and `.h` "
               f"(header guard + `#define UNIT_{module}_{safe_unit(unit)}`).")
    out.append("")
    out.append("## Functions")
    out.append("")
    out.append("| symbol | name now | address | size | ran in session (first frame) | done | draft |")
    out.append("|---|---|---|---|---|---|---|")
    for r in mine:
        d = (module, int(r["address"], 16)) in done
        draft = work / "drafts_named" / module / f"{r['symbol']}.c"
        out.append(f"| {r['symbol']} | {current_name(ren, module, r['symbol'], r['name'])} | {r['address']} | {r['size']} | "
                   f"{ran.get(r['symbol'], '-')} | {'yes' if d else 'no'} | {draft.as_posix()} |")
    out.append("")
    out.append("## Callers in other units / callees outside this unit")
    out.append("")
    for r in mine:
        s = r["symbol"]
        if callers[s] or callees[s]:
            out.append(f"- **{current_name(ren, module, s, r['name'])}**: called by " + (", ".join(sorted(label(c) for c in callers[s])[:12]) or "-")
                       + "; calls " + (", ".join(sorted(label(c) for c in callees[s])[:20]) or "-"))
    out.append("")
    if not chunk or part == 0:
        out.append("## Data owned by this unit (assigned by reference + link order; verify)")
        out.append("")
        out.append("| symbol | section | address | size | referenced by |")
        out.append("|---|---|---|---|---|")
        unref = [r for r in data if not r["referencing_units"].strip()]
        refd = [r for r in data if r["referencing_units"].strip()]
        i = 0
        while i < len(refd):  # runs of objects with the same users (string/pointer tables) as one line
            j = i
            while j + 1 < len(refd) and refd[j + 1]["section"] == refd[i]["section"] and                     refd[j + 1]["referencing_units"] == refd[i]["referencing_units"]:
                j += 1
            r = refd[i]
            if j - i >= 3:
                total = sum(int(x["size"], 16) for x in refd[i:j + 1])
                out.append(f"| {r['symbol']} .. {refd[j]['symbol']} ({j - i + 1} objects) | {r['section']} | "
                           f"{r['address']}..{refd[j]['address']} | 0x{total:X} total | {r['referencing_units']} |")
                i = j + 1
                continue
            out.append(f"| {r['symbol']} | {r['section']} | {r['address']} | {r['size']} | {r['referencing_units']} |")
            i += 1
        out.append("")
        if unref:
            out.append(f"Plus {len(unref)} data symbols with no code reference found, placed here by link order "
                       f"({unref[0]['symbol']} .. {unref[-1]['symbol']}); they may be padding, strings reached "
                       "through other data, or belong to the next unit - check the data asm.")
            out.append("")
        out.append(f"Initial values: in the dtk asm data files under `{asm_dir(work, module).as_posix()}` "
                   "(search for `.obj <symbol>`). `.bss` symbols are zero-initialised.")
    pkg_dir = work / "packages"
    pkg_dir.mkdir(exist_ok=True)
    name = f"{module}__{safe_unit(unit)}" + (f"__part{part + 1}" if chunk else "") + ".md"
    (pkg_dir / name).write_text("\n".join(out) + "\n", encoding="utf-8")
    print((pkg_dir / name).as_posix())


def cmd_rename(work):
    # Source files only ever contain dtk symbols of the form fn_*/lbl_* (unique across modules)
    # until they are renamed, so the registry is applied by symbol.
    ren = {sym: name for (mod, sym), name in load_renames().items() if sym.startswith(("fn_", "lbl_"))}
    if not ren:
        print("no renames registered")
        return
    pat = re.compile(r"\b(" + "|".join(re.escape(s) for s in sorted(ren, key=len, reverse=True)) + r")\b")
    changed = 0
    for f in list(GAME.rglob("*.c")) + list(GAME.rglob("*.h")):
        t = f.read_text(encoding="utf-8")
        n = pat.sub(lambda m: ren[m.group(1)], t)
        if n != t:
            f.write_text(n, encoding="utf-8")
            changed += 1
    print(f"{len(ren)} renames registered, {changed} files updated")


def cmd_syncnames(work, check=False):
    """Registers the name of every decompiled function whose dtk symbol has no registry entry yet
    (decompilation runs cut off before they registered their names), in names/units/<module>__<file stem>.csv.
    Reports functions whose definition name differs from the registered name. check: writes nothing, returns 1 when
    a name would be registered or a definition differs from its registered name."""
    funcs = load_funcdb(work)
    sym_at = {(r["module"], int(r["address"], 16)): r["symbol"] for r in funcs}
    ren = load_renames()
    names_by_file = defaultdict(list)
    mismatches = []
    def_re = re.compile(r"^(?!return\b)[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(")
    for f in sorted(GAME.rglob("*.c")):
        lines = f.read_text(encoding="utf-8", errors="replace").splitlines()
        for i, line in enumerate(lines):
            m = ORIG_RE.search(line)
            if not m:
                continue
            module, addr = m.group(1), int(m.group(2), 16)
            sym = sym_at.get((module, addr))
            if not sym:
                continue
            name = None
            for nxt in lines[i + 1:i + 8]:
                t = nxt.strip()
                if not t or t.startswith(("/*", "*", "//", "#")):
                    continue
                dm = def_re.match(t)
                if dm:
                    name = dm.group(1)
                break
            if not name or name == sym:
                continue
            have = ren.get((module, sym))
            if have is None:
                names_by_file[(module, f.stem)].append((sym, name))
                ren[(module, sym)] = name
            elif have != name:
                mismatches.append(f"{f.relative_to(REPO)}: {module} {sym} defined as {name}, registered as {have}")
    if check:
        would = [(module, stem, sym, name) for (module, stem), rows in sorted(names_by_file.items())
                 for sym, name in rows]
        for module, stem, sym, name in would:
            print(f"WOULD REGISTER {module}__{stem}.csv: {module},{sym},{name}")
        for m in mismatches:
            print("MISMATCH", m)
        print(f"syncnames --check: {len(would)} names not registered, {len(mismatches)} mismatches")
        return 1 if would or mismatches else 0
    added = 0
    for (module, stem), rows in sorted(names_by_file.items()):
        path = NAMES_DIR / f"{module}__{stem}.csv"
        new = not path.exists()
        with open(path, "a", encoding="utf-8", newline="") as fh:
            if new:
                fh.write("module,symbol,name\n")
            for sym, name in rows:
                fh.write(f"{module},{sym},{name}\n")
                added += 1
    for m in mismatches:
        print("MISMATCH", m)
    print(f"{added} names registered from definitions, {len(mismatches)} mismatches")
    return 0


# a definition at file scope: the line starts in column 0 (after leading /* ... */ comments such as an offset), is no
# declaration of something defined elsewhere, and names the object before '=', ';', ',', '[' or ") (" (a table of
# function pointers), or after the closing brace of a struct written in place ("} s_tables = {")
FILE_SCOPE_LEAD = re.compile(r"^(?:/\*.*?\*/\s*)+")
FILE_SCOPE_NAME = re.compile(r"\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*(?:=|;|,|\)\s*[\[(])")
FILE_SCOPE_FUNC = re.compile(r"^(?!return\b|typedef\b|extern\b)[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\([^;]*$")


def file_scope_names(paths):
    """Names defined at file scope (objects and functions) in the given C/C++ files."""
    names = set()
    for f in paths:
        lines = f.read_text(encoding="utf-8", errors="replace").splitlines()
        for k, line in enumerate(lines):
            s = FILE_SCOPE_LEAD.sub("", line) if line.startswith("/*") else line
            if not s or s[0] in " \t#/*{":
                continue
            if s.startswith("}"):
                m = re.match(r"^}\s*([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*[=;]", s)
                if m:
                    names.add(m.group(1))
                continue
            if s.startswith(("extern ", "typedef ", "return")):
                continue
            m = FILE_SCOPE_FUNC.match(s)
            if m and "=" not in s.split("(")[0]:
                tail = " ".join(lines[k:k + 12])
                if "{" in tail and (";" not in tail.split("{")[0]):
                    names.add(m.group(1))  # a function definition (its body follows)
            head = s.split("=")[0] + ("=" if "=" in s else "")
            for m in re.finditer(r"\(\s*\*\s*(?:const\s+)?([A-Za-z_]\w*)\s*[\[)]", head):
                names.add(m.group(1))  # a pointer to a function or to an array: (*name)[8], (*const name[N])(void)
            for m in FILE_SCOPE_NAME.finditer(head):
                names.add(m.group(1))
    return names


def cmd_syncnames_globals(work):
    """Every registered global (a data symbol of the dtk split: lbl_ / gap_ names) of a game unit must be defined in
    src/game under its registered name; an SDK object the port provides (the render modes GXNtsc480IntDf ...) is
    defined in src/port or src/render instead and is listed apart. Writes nothing; 1 when a name is dangling."""
    game_names = file_scope_names(sorted(GAME.rglob("*.c")) + sorted(GAME.rglob("*.inc")))
    port_files = [f for d in ("port", "render", "app") for ext in ("*.c", "*.cpp")
                  for f in sorted((REPO / "src" / d).rglob(ext))]
    port_names = file_scope_names(port_files)
    dangling, by_port, checked = [], [], 0
    for path in sorted(NAMES_DIR.glob("*.csv")):
        for r in csv.DictReader(open(path, encoding="utf-8")):
            sym, name = r.get("symbol") or "", r.get("name") or ""
            if not sym.startswith(("lbl_", "gap_")) or not name:
                continue
            checked += 1
            if name in game_names:
                continue
            if name in port_names:
                by_port.append(f"{path.name}: {r['module']},{sym},{name}")
            else:
                dangling.append(f"{path.name}: {r['module']},{sym},{name}")
    for line in by_port:
        print("PORT", line)
    for line in dangling:
        print("DANGLING", line)
    print(f"syncnames --globals: {checked} registered globals, {len(by_port)} defined by the port, "
          f"{len(dangling)} not defined anywhere")
    return 1 if dangling else 0


def cmd_check(work, files):
    files = [Path(f).resolve() for f in files] or sorted(GAME.rglob("*.c"))
    clang = "clang"
    bad = 0
    for f in files:
        p = subprocess.run([clang, "-std=c11", "-fsyntax-only", "-Wall", "-Wno-unused-function",
                            "-Wno-unused-variable", "-I", str(REPO / "include"), "-I", str(GAME), str(f)],
                           capture_output=True, text=True)
        if p.returncode != 0:
            bad += 1
            print(f"FAIL {f.relative_to(REPO)}")
            print("\n".join(p.stderr.splitlines()[:15]))
    print(f"{len(files) - bad}/{len(files)} files pass the syntax check")
    return bad


def cmd_fixincludes(work):
    """After renames: add the header that declares each function/global a unit uses but cannot see."""
    decl = {}
    for h in sorted(GAME.rglob("*.h")):
        rel = h.relative_to(GAME).as_posix()
        for line in h.read_text(encoding="utf-8", errors="replace").splitlines():
            m = re.match(r"^\s*(?:extern\s+)?[\w\s\*]+?\b(\w+)\s*\(", line)
            if m and not line.strip().startswith(("#", "/*", "*", "//", "typedef", "return")):
                decl.setdefault(m.group(1), rel)
            m = re.match(r"^extern\s+[^;()]*?\b(\w+)\s*(\[[^\]]*\])*\s*;", line.strip())
            if m:
                decl.setdefault(m.group(1), rel)
    total = 0
    for _ in range(4):
        added = 0
        for f in sorted(GAME.rglob("*.c")):
            p = subprocess.run(["clang", "-std=c11", "-fsyntax-only", "-I", str(REPO / "include"), "-I", str(GAME), str(f)],
                               capture_output=True, text=True)
            names = set(re.findall(r"undeclared (?:function|identifier) '(\w+)'", p.stderr))
            want = sorted({decl[n] for n in names if n in decl})
            if not want:
                continue
            t = f.read_text(encoding="utf-8")
            own = f.relative_to(GAME).with_suffix(".h").as_posix()
            new_lines = [f'#include "{h}"' for h in want if f'#include "{h}"' not in t and h != own]
            if not new_lines:
                continue
            incs = list(re.finditer(r'(?m)^#include "[^"]+"\n', t))
            if incs:  # after the file's last include line (inside its clang-format block)
                at = incs[-1].end()
                t = t[:at] + "\n".join(new_lines) + "\n" + t[at:]
            else:
                t = "\n".join(new_lines) + "\n" + t
            f.write_text(t, encoding="utf-8")
            added += len(new_lines)
            print(f"{f.relative_to(REPO)}: + {', '.join(new_lines)}")
        total += added
        if not added:
            break
    print(f"{total} includes added")


def cmd_status(work):
    funcs = [r for r in load_funcdb(work) if r["class"] == "game"]
    done = done_functions()
    per = defaultdict(lambda: [0, 0])
    for r in funcs:
        per[r["module"]][0] += 1
        if (r["module"], int(r["address"], 16)) in done:
            per[r["module"]][1] += 1
    total = sum(v[0] for v in per.values())
    ok = sum(v[1] for v in per.values())
    rows = [("module", "game_functions", "decompiled")] + [(m, v[0], v[1]) for m, v in sorted(per.items())]
    with open(REPO / "docs" / "progress.csv", "w", newline="", encoding="utf-8") as f:
        csv.writer(f).writerows(rows + [("total", total, ok)])
    for m, v in sorted(per.items()):
        print(f"  {m:14s} {v[1]:5d} / {v[0]:5d}")
    print(f"total {ok} / {total} game functions decompiled ({100.0 * ok / max(total, 1):.1f}%)")


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    cmd, work = sys.argv[1], Path(sys.argv[2])
    if cmd == "package":
        chunk = part = 0
        rest = sys.argv[5:]
        if "--chunk" in rest:
            chunk = int(rest[rest.index("--chunk") + 1])
        rng = None
        if "--range" in rest:
            lo, hi = rest[rest.index("--range") + 1].split("-")
            rng = (int(lo, 16), int(hi, 16))
        if "--part" in rest:
            part = int(rest[rest.index("--part") + 1]) - 1
        cmd_package(work, sys.argv[3], sys.argv[4], chunk, part, rng, "--next" in rest, "--boot" in rest)
    elif cmd == "rename":
        cmd_rename(work)
    elif cmd == "syncnames":
        if "--globals" in sys.argv[3:]:
            return cmd_syncnames_globals(work)
        return cmd_syncnames(work, check="--check" in sys.argv[3:])
    elif cmd == "check":
        return 1 if cmd_check(work, sys.argv[3:]) else 0
    elif cmd == "status":
        cmd_status(work)
    elif cmd == "fixincludes":
        cmd_fixincludes(work)
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
