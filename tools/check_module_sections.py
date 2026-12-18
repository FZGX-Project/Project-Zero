#!/usr/bin/env python3
"""Checks the linker sections that hold the statics of the menu modules (src/game/dol/module_sections.h, modules.c).

Every menu module (fze.<name>.rel, sources in src/game/<name>/) keeps its writable statics in its own sections so
that the module loader can give them their initial values again on every load. This script checks:

  objects     every object file of a module folder has no other writable data (no plain .data/.bss: e.g. a
              non-const file-scope compound literal, which #pragma clang section does not move), and no object
              outside the module folders (main.rel, main.dol, platform code) has data in a module's sections;
  executable  the marker symbols of each module bracket its sections in the right order, the ranges of two modules
              do not overlap, every data symbol inside a module's range was defined by that module's files and
              every data symbol defined only by a module's files lies inside its range.

Usage: check_module_sections.py --nm <llvm-nm> --objdump <llvm-objdump> --objects <file listing the object files of
fzgx_game, one per line> --exe <fzgx executable> [--sanitizer-data]. PE/COFF (Windows) and ELF (Linux) layouts; exit
code 0 = ok. ELF: const data that holds addresses is in .data.rel.ro (read-only once the program has started), which
counts as const; a module section without bytes has no __start_/__stop_ symbols, which is then no error.

--sanitizer-data (the checking build, docs/OUT_OF_BOUNDS.md): the array-bounds check puts its own unnamed data (the
source positions and types of its reports) into a plain .data section of every module object; such a section is then
accepted. The executable's checks stay as they are (every named static of a module inside its range); a module's
unnamed writable data (a non-const file-scope compound literal) is then found by the release build's run of this check.
"""
import argparse
import re
import subprocess
import sys

MODULES = ["title", "sel", "option", "customize", "car_colchg", "movie", "story", "replay", "pilotpoint",
           "winning", "profile", "interview"]

# writable data sections of an object: COFF .data/.bss and grouped .data$x/.bss$x, ELF .data/.bss(.x),
# and the module sections themselves (ELF fzm_<module>_data/_bss)
WRITABLE = re.compile(r"^(\.data|\.bss)(\$.*|\..*)?$|^fzm_\w+_(data|bss)$")
# ELF's .data.rel.ro (const data that holds addresses, such as a table of texts: the loader writes it once at the
# program's start and it is read-only after that; PE/COFF puts such data into .rdata) is no writable data of a module
RELRO = re.compile(r"^\.data\.rel\.ro(\..*)?$")
MODULE_SECTION = re.compile(r"^(?:\.(?:data|bss)\$fzm_(\w+?)_([amz])|fzm_(\w+)_(?:data|bss))$")


def run(cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def module_of_object(path):
    p = path.replace("\\", "/").replace("/./", "/")
    for m in MODULES:
        if "/fzgx_game.dir/%s/" % m in p:
            return m
    return None


def object_sections(objdump, path):
    """[(name, size)] of the sections of an object file."""
    return [(name, size) for name, size, _ in sections_with_addresses(objdump, path)]


def sections_with_addresses(objdump, path):
    """[(name, size, address)] of the sections of an object file or program."""
    out = run([objdump, "-h", path])
    sections = []
    for line in out.splitlines():
        f = line.split()
        if len(f) >= 4 and f[0].isdigit():
            sections.append((f[1], int(f[2], 16), int(f[3], 16)))
    return sections


def data_symbols(nm, paths):
    """{path: set of names} of the data/bss symbols (defined) of object files (nm prints 'path:' headers)."""
    result = {}
    out = run([nm, "--defined-only"] + paths) if len(paths) > 1 else (paths[0] + ":\n" + run([nm, "--defined-only", paths[0]]))
    current = None
    for line in out.splitlines():
        if line.endswith(":") and not line.startswith(" "):
            current = line[:-1]
            result.setdefault(current, set())
            continue
        f = line.split()
        if current is not None and len(f) == 3 and f[1] in "dDbB":
            result[current].add(f[2])
    return result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--nm", required=True)
    ap.add_argument("--objdump", required=True)
    ap.add_argument("--objects", required=True)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--sanitizer-data", action="store_true")
    args = ap.parse_args()

    with open(args.objects) as f:
        objects = [l.strip() for l in f if l.strip()]
    errors = []
    sanitizer_sections = 0
    used_kinds = set()  # (module, "data" or "bss") of the module sections with bytes in the objects

    # 1. object files
    defined_by = {}  # symbol name -> set of modules (None = outside the modules)
    for i in range(0, len(objects), 200):
        chunk = objects[i:i + 200]
        syms = data_symbols(args.nm, chunk)
        for path, names in syms.items():
            mod = module_of_object(path)
            for n in names:
                defined_by.setdefault(n, set()).add(mod)
    for path in objects:
        mod = module_of_object(path)
        is_markers = re.search(r"[/\\]dol[/\\]modules\.c\.o(bj)?$", path) is not None
        for name, size in object_sections(args.objdump, path):
            if RELRO.match(name) or (not WRITABLE.match(name) and not MODULE_SECTION.match(name)):
                continue
            ms = MODULE_SECTION.match(name)
            if ms and size > 0:
                used_kinds.add((ms.group(1) or ms.group(3), "data" if "data" in name else "bss"))
            if mod is not None:
                if size == 0:
                    continue
                if args.sanitizer_data and name == ".data":
                    sanitizer_sections += 1
                    continue
                if not ms or (ms.group(1) or ms.group(3)) != mod or (ms.group(2) not in (None, "m")):
                    errors.append("%s (module %s): writable data in section %s (%d bytes) outside the module's "
                                  "sections" % (path, mod, name, size))
            elif ms:
                if is_markers and ms.group(2) in ("a", "z"):
                    continue
                errors.append("%s (not a module file): data in the module section %s" % (path, name))

    # 2. the executable
    exe_syms = []
    for line in run([args.nm, args.exe]).splitlines():
        f = line.split()
        if len(f) == 3 and f[1] in "dDbB":
            exe_syms.append((int(f[0], 16), f[1], f[2]))
    addr = {n: a for a, t, n in exe_syms}
    relro = [(a, a + size) for name, size, a in sections_with_addresses(args.objdump, args.exe) if RELRO.match(name)]
    # PE/COFF: modules.c's markers bracket every module's sections, also empty ones; ELF: the linker's
    # __start_/__stop_ symbols, only for a section that has bytes
    pe_markers = any(n.startswith("fzm_") and n.endswith("_data_a") for n in addr)
    ranges = []  # (begin, end, module, kind)
    for m in MODULES:
        for kind in ("data", "bss"):
            a = addr.get("fzm_%s_%s_a" % (m, kind))
            z = addr.get("fzm_%s_%s_z" % (m, kind))
            if a is None or z is None:
                a = addr.get("__start_fzm_%s_%s" % (m, kind))
                z = addr.get("__stop_fzm_%s_%s" % (m, kind))
            if a is None or z is None:
                if pe_markers and kind == "data" and ("fzm_%s_data_a" % m) not in addr:
                    errors.append("%s: no markers for module %s" % (args.exe, m))
                elif not pe_markers and (m, kind) in used_kinds:
                    errors.append("%s: no markers for module %s .%s" % (args.exe, m, kind))
                continue
            if z < a:
                errors.append("%s: module %s .%s: end marker 0x%X before the start marker 0x%X" % (args.exe, m, kind,
                                                                                                   z, a))
            ranges.append((a, z, m, kind))
    ranges.sort()
    for (a1, z1, m1, k1), (a2, z2, m2, k2) in zip(ranges, ranges[1:]):
        if a2 < z1:
            errors.append("%s: the ranges of %s .%s and %s .%s overlap" % (args.exe, m1, k1, m2, k2))

    def range_of(a):
        for b, e, m, k in ranges:
            if b <= a < e:
                return m
        return None

    inside = 0
    for a, t, n in exe_syms:
        if n.startswith("fzm_") or n.startswith("__start_fzm_") or n.startswith("__stop_fzm_"):
            continue
        if any(b <= a < e for b, e in relro):
            continue
        m = range_of(a)
        owners = defined_by.get(n)
        if m is not None:
            inside += 1
            if owners is not None and m not in owners:
                errors.append("%s: %s (0x%X) lies in the sections of module %s but is defined by %s" % (
                    args.exe, n, a, m, ", ".join(sorted(o or "non-module files" for o in owners))))
            elif owners is None:
                errors.append("%s: %s (0x%X) lies in the sections of module %s, defined by no object of fzgx_game" %
                              (args.exe, n, a, m))
        elif owners is not None and None not in owners:
            errors.append("%s: %s (0x%X), a static of module %s, lies outside the module's sections" % (
                args.exe, n, a, "/".join(sorted(owners))))

    for e in errors:
        print("ERROR " + e)
    total = sum(e - b for b, e, m, k in ranges)
    if args.sanitizer_data:
        print("%d plain .data sections of module objects accepted (--sanitizer-data)" % sanitizer_sections)
    print("%d objects, %d module ranges (%d bytes), %d data symbols inside them: %s" % (
        len(objects), len(ranges), total, inside, "FAILED" if errors else "ok"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
