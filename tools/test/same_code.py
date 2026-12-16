#!/usr/bin/env python3
"""Proves that a change of names, comments or constants' spelling leaves the program's machine code and data the same.

  same_code.py fingerprint <build dir> -o <file>        what the build made, as JSON (gzip when <file> ends in .gz)
  same_code.py compare <a> <b> [--by-symbol] [--report <file>] [--allow-functions <file>]
  same_code.py selftest <scratch dir>                    the tool against tiny programs built with clang

fingerprint: the object files linked into ProjectZero.exe (taken from the build graph, build.ninja: the program's own
objects and the objects of the project's libraries it links, never the tests' objects and never a stale object of a
source file that is gone) and the exe. For every object file, every section that is not debug information
(.debug_*, .llvm_addrsig, .llvm.call-graph-profile): its name, size, flags and a hash of its bytes; its relocations by
place (the target's section and value, an undefined target by its name, the pointer slot of an extern global
".refptr.X" by X); the names of the defined symbols at their places; and for --by-symbol every defined symbol's
bytes and relocations by the target's name (COFF gives no object sizes, so a global's bytes are compared up to its last
nonzero byte: the alignment padding after it may change with its neighbours). For the exe: a hash of every section that
is not debug information and of the headers without the time stamp, the checksum, the symbol table pointer, the sizes
of the initialized data and of the image and the debug directory (these follow the size of the debug information);
".buildid" apart (the linker hashes the whole output there, debug information included). A build folder without
build.ninja (the self-test) is scanned for *.obj and one *.exe instead.

compare (exit 0: the same code and data; 1: a difference; 3: every object the same but the exe's code is laid out
differently, which only a different link order can cause: then compare --by-symbol tells whether only places moved):
- an object of both: every non-debug section's bytes, size and flags equal and its relocations at the same offsets
  with the same types and the same places; names may differ (that is what a rename does), the renames seen are listed
  and must be one to one (one old name -> one new name, never two old names -> one);
- an object of one build only: listed (a removed or added source file); it is not a difference by itself, the exe
  decides whether the program changed;
- the exe: every non-debug section but .buildid byte for byte, and the headers.
--by-symbol (for commits that move definitions between files): every defined function's bytes and relocations by the
target's name (through the renames) and every global's size, section kind and initial bytes, wherever they are now;
the exe's places may differ and are not compared. --allow-functions <file>: functions (one name per line) whose
bytes may differ in a --by-symbol compare; they are listed with the disassembly of both (llvm-objdump) for a reader to
check that only the way the global is reached changed.
"""
import argparse
import gzip
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

DEBUG_PREFIXES = (".debug", ".llvm_addrsig", ".llvm.call-graph-profile")
CODE_FLAG = 0x20  # IMAGE_SCN_CNT_CODE
EXE_NAME = "ProjectZero.exe"
FORMAT = 2  # raised whenever what a fingerprint holds changes: fingerprints of two formats are never compared


def is_debug(name):
    return name.startswith(DEBUG_PREFIXES)


def sha(data):
    return hashlib.sha256(data).hexdigest()[:32]


def generic(secname):
    """A section named after a symbol keeps the part before '$' plus a marker (".rdata$.refptr.<sym>")."""
    if "$.refptr." in secname:
        return secname.split("$")[0] + "$.refptr.<sym>"
    return secname


# ---------------------------------------------------------------------------------------------------------------------
# COFF objects


class Coff:
    def __init__(self, data):
        self.data = data
        (self.machine, nsec, self.timestamp, symptr, nsym, opt_size, self.chars) = struct.unpack_from("<HHIIIHH", data, 0)
        self.strtab_off = symptr + nsym * 18
        self.sections = []
        off = 20 + opt_size
        for i in range(nsec):
            raw = data[off + 40 * i: off + 40 * i + 40]
            name = raw[:8].rstrip(b"\0").decode("latin-1")
            (vsize, vaddr, rawsize, rawptr, relptr, lnptr, nrel, nln, flags) = struct.unpack_from("<IIIIIIHHI", raw, 8)
            if name.startswith("/"):
                name = self.strz(self.strtab_off + int(name[1:]))
            self.sections.append(dict(name=name, rawsize=rawsize, rawptr=rawptr, relptr=relptr, nrel=nrel, flags=flags))
        self.symbols = []  # index -> (name, value, section number, storage class), aux entries None
        i = 0
        while i < nsym:
            e = data[symptr + 18 * i: symptr + 18 * i + 18]
            if e[:4] == b"\0\0\0\0":
                name = self.strz(self.strtab_off + struct.unpack_from("<I", e, 4)[0])
            else:
                name = e[:8].rstrip(b"\0").decode("latin-1")
            value, secnum, typ, sclass, naux = struct.unpack_from("<IhHBB", e, 8)
            self.symbols.append((name, value, secnum, sclass))
            for _ in range(naux):
                self.symbols.append(None)
            i += 1 + naux

    def strz(self, off):
        end = self.data.index(b"\0", off)
        return self.data[off:end].decode("latin-1")

    def section_bytes(self, s):
        if s["rawptr"] == 0:
            return b""
        return self.data[s["rawptr"]: s["rawptr"] + s["rawsize"]]

    def relocs(self, s):
        return [struct.unpack_from("<IIH", self.data, s["relptr"] + 10 * k) for k in range(s["nrel"])]

    def place(self, symidx):
        """Where a relocation's target is: ["extern", name] / ["refptr", name] / ["sec", index, generic name, value]."""
        name, value, secnum, sclass = self.symbols[symidx]
        if secnum <= 0:
            return ["extern", name]
        sec = self.sections[secnum - 1]
        if "$.refptr." in sec["name"]:
            r = self.relocs(sec)
            if len(r) == 1:
                return ["refptr", self.symbols[r[0][1]][0]]
        return ["sec", secnum, generic(sec["name"]), value]

    def target_name(self, symidx):
        """A relocation target by name: a symbol's name; for a section symbol (static data reached through its
        section) the section's generic name."""
        name, value, secnum, sclass = self.symbols[symidx]
        if secnum > 0:
            sec = self.sections[secnum - 1]
            if "$.refptr." in sec["name"]:
                r = self.relocs(sec)
                if len(r) == 1:
                    return "refptr:" + self.symbols[r[0][1]][0]  # the pointer slot of an extern global
            if name == sec["name"] and sclass == 3:
                return "<section %s>" % generic(name)
        return name


def object_fingerprint(path):
    data = path.read_bytes()
    c = Coff(data)
    secs = []
    for i, s in enumerate(c.sections):
        if is_debug(s["name"]):
            continue
        relocs = [[va, typ, c.place(si), c.target_name(si)] for va, si, typ in c.relocs(s)]
        secs.append({"index": i + 1, "name": s["name"], "generic": generic(s["name"]), "size": s["rawsize"],
                     "flags": s["flags"], "sha": sha(c.section_bytes(s)), "relocs": relocs})
    # defined symbols (not section symbols, not the compiler's own ".x" names) by place, and per symbol its bytes
    defined = []
    by_sec = {}
    for idx, e in enumerate(c.symbols):
        if not e:
            continue
        name, value, secnum, sclass = e
        if secnum <= 0 or name.startswith(".") or is_debug(c.sections[secnum - 1]["name"]):
            continue
        if name == c.sections[secnum - 1]["name"]:
            continue
        by_sec.setdefault(secnum, []).append((value, name, sclass))
    for secnum, entries in by_sec.items():
        s = c.sections[secnum - 1]
        body = c.section_bytes(s)
        ends = sorted({v for v, _, _ in entries} | {s["rawsize"]})
        rel = c.relocs(s)
        for value, name, sclass in sorted(entries):
            end = next((e for e in ends if e > value), s["rawsize"])
            own = [[va - value, typ, c.target_name(si)] for va, si, typ in rel if value <= va < end]
            code = bool(s["flags"] & CODE_FLAG)
            if code:
                digest = sha(body[value:end])
            else:
                # COFF gives no object sizes: a global's extent ends at the next symbol or the section's end, which
                # takes in the alignment padding after it; its bytes are compared up to its last nonzero byte
                part = body[value:end] if body else b""
                digest = "data:%s" % sha(part.rstrip(b"\0"))
            defined.append({"name": name, "sec": secnum, "generic": generic(s["name"]), "value": value,
                            "sclass": sclass, "kind": "function" if code else "data", "size": end - value,
                            "sha": digest, "relocs": own})
    return {"file_sha": sha(data), "sections": secs, "symbols": defined}


# ---------------------------------------------------------------------------------------------------------------------
# PE executable


def pe_fingerprint(path):
    d = path.read_bytes()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    coff = pe + 4
    nsec, opt = struct.unpack_from("<H", d, coff + 2)[0], struct.unpack_from("<H", d, coff + 16)[0]
    symptr = struct.unpack_from("<I", d, coff + 8)[0]
    nsym = struct.unpack_from("<I", d, coff + 12)[0]
    strtab = symptr + 18 * nsym
    secs = {}
    so = coff + 20 + opt
    for i in range(nsec):
        raw = d[so + 40 * i: so + 40 * i + 40]
        name = raw[:8].rstrip(b"\0").decode("latin-1")
        if name.startswith("/"):
            o = strtab + int(name[1:])
            name = d[o:d.index(b"\0", o)].decode("latin-1")
        vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", raw, 8)
        if not is_debug(name):
            secs[name] = {"vaddr": vaddr, "vsize": vsize, "size": rawsize, "sha": sha(d[rawptr:rawptr + rawsize])}
    hdr = bytearray(d[:so + 40 * nsec])
    for o, n in ((coff + 4, 4), (coff + 8, 4), (coff + 12, 4), (coff + 20 + 64, 4)):
        hdr[o:o + n] = b"\0" * n
    for i in range(nsec):  # debug sections' rows (long names) move with the debug information's size
        if d[so + 40 * i: so + 40 * i + 1] == b"/":
            hdr[so + 40 * i: so + 40 * i + 40] = b"\0" * 40
    # the optional header's SizeOfInitializedData and SizeOfImage and the debug directory follow the debug information
    # too (the sections themselves are compared one by one)
    for o, n in ((coff + 20 + 8, 4), (coff + 20 + 56, 4), (coff + 20 + 112 + 6 * 8, 8)):
        if o + n <= len(hdr):
            hdr[o:o + n] = b"\0" * n
    return {"sections": secs, "headers": sha(bytes(hdr))}


# ---------------------------------------------------------------------------------------------------------------------
# the build graph


def ninja_split(text):
    """The paths of a ninja build line's part ($-escapes: '$ ' space, '$:' colon, '$$' dollar)."""
    out, cur, i = [], "", 0
    while i < len(text):
        ch = text[i]
        if ch == "$" and i + 1 < len(text):
            cur += text[i + 1]
            i += 2
            continue
        if ch == " ":
            if cur:
                out.append(cur)
            cur = ""
        else:
            cur += ch
        i += 1
    if cur:
        out.append(cur)
    return out


def linked_objects(build):
    """(exe path, [object paths]) of ProjectZero.exe from build.ninja."""
    lines = (build / "build.ninja").read_text(encoding="utf-8", errors="replace").splitlines()
    # join continuation lines ("$" at the end)
    joined, cur = [], ""
    for ln in lines:
        if ln.endswith("$") and not ln.endswith("$$"):
            cur += ln[:-1]
            continue
        joined.append(cur + ln)
        cur = ""
    rules = {}
    for ln in joined:
        if not ln.startswith("build "):
            continue
        head, _, rest = ln[6:].partition(": ")
        # the outputs may hold "$:" (escaped colon): split at the first unescaped ": "
        m = re.match(r"^((?:[^:$]|\$.)*?): (.*)$", ln[6:])
        if m:
            head, rest = m.group(1), m.group(2)
        outs = ninja_split(head.split(" | ")[0])
        rule_and_inputs = rest.split(" || ")[0]
        explicit, _, implicit = rule_and_inputs.partition(" | ")
        parts = ninja_split(explicit)
        rule, ins = (parts[0], parts[1:]) if parts else ("", [])
        for o in outs:
            rules[o] = (rule, ins, ninja_split(implicit))
    exe = next((o for o in rules if o.endswith("/" + EXE_NAME) and rules[o][0] != "phony"), None)
    if exe is None:
        raise SystemExit("no %s in %s/build.ninja" % (EXE_NAME, build))
    objs, seen = [], set()

    def add(path):
        if path in seen:
            return
        seen.add(path)
        if path.endswith(".obj"):
            objs.append(path)
        elif path.endswith(".a") and path in rules:
            for p in rules[path][1]:
                add(p)

    _, ins, implicit = rules[exe]
    for p in ins + implicit:
        add(p)
    return exe, sorted(objs)


def cmd_fingerprint(args):
    build = Path(args.build)
    if (build / "build.ninja").exists():
        exe, objs = linked_objects(build)
        exe_path = build / exe
        obj_paths = [(o, build / o) for o in objs]
    else:  # the self-test's folder
        obj_paths = [(p.relative_to(build).as_posix(), p) for p in sorted(build.rglob("*.obj"))]
        exes = sorted(build.rglob("*.exe"))
        exe_path = exes[0] if exes else None
    out = {"format": FORMAT, "objects": {}, "exe": None}
    missing = []
    for rel, p in obj_paths:
        if not p.exists():
            missing.append(rel)
            continue
        out["objects"][rel] = object_fingerprint(p)
    if missing:
        raise SystemExit("objects of the build graph not built: %s" % ", ".join(missing[:10]))
    if exe_path is not None and exe_path.exists():
        out["exe"] = pe_fingerprint(exe_path)
    opener = gzip.open if str(args.output).endswith(".gz") else open
    with opener(args.output, "wt", encoding="utf-8", newline="\n") as f:
        json.dump(out, f, separators=(",", ":"), sort_keys=True)
    print("fingerprint: %d objects%s -> %s" % (len(out["objects"]), " and the exe" if out["exe"] else "", args.output))
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# compare


def compare_objects(a, b, renames, lines):
    """Same code and data in two fingerprints of one object? Adds the names seen at the same places to renames."""
    diffs = []
    sa, sb = a["sections"], b["sections"]
    if len(sa) != len(sb):
        return ["non-debug section count %d != %d" % (len(sa), len(sb))]
    for x, y in zip(sa, sb):
        if x["generic"] != y["generic"]:
            diffs.append("section %s != %s" % (x["name"], y["name"]))
            continue
        refptr_pair = "$.refptr." in x["name"] and "$.refptr." in y["name"]
        if x["size"] != y["size"] or x["flags"] != y["flags"] or x["sha"] != y["sha"]:
            diffs.append("%s: bytes differ (size %#x / %#x)" % (x["name"], x["size"], y["size"]))
        ra, rb = x["relocs"], y["relocs"]
        if refptr_pair and len(ra) == 1 and len(rb) == 1:
            continue  # the pointer slot of an extern global: compared where it is used ("refptr X")
        if len(ra) != len(rb):
            diffs.append("%s: %d != %d relocations" % (x["name"], len(ra), len(rb)))
            continue
        for (va1, t1, p1, n1), (va2, t2, p2, n2) in zip(ra, rb):
            if va1 != va2 or t1 != t2 or p1[0] != p2[0] or (p1[0] == "sec" and p1 != p2):
                diffs.append("%s+%#x: relocation to %s != %s" % (x["name"], va1, p1, p2))
            elif p1[0] in ("extern", "refptr") and p1[1] != p2[1]:
                renames.setdefault(p1[1], set()).add(p2[1])
            elif n1 != n2 and not n1.startswith(("<", ".")) and not n2.startswith(("<", ".")):
                renames.setdefault(n1, set()).add(n2)
    # defined symbols at the same place with another name
    pa = {(s["generic"], s["sec"], s["value"], s["sclass"]): s["name"] for s in a["symbols"]}
    pb = {(s["generic"], s["sec"], s["value"], s["sclass"]): s["name"] for s in b["symbols"]}
    for k, n in pa.items():
        if k in pb and pb[k] != n:
            renames.setdefault(n, set()).add(pb[k])
    return diffs


def check_one_to_one(renames, lines):
    ok = True
    inverse = {}
    for old, news in sorted(renames.items()):
        lines.append("rename seen: %s -> %s" % (old, ", ".join(sorted(news))))
        if len(news) != 1:
            ok = False
            lines.append("    NOT ONE TO ONE: %s became several names" % old)
        for n in news:
            inverse.setdefault(n, set()).add(old)
    for n, olds in sorted(inverse.items()):
        if len(olds) != 1:
            ok = False
            lines.append("    NOT ONE TO ONE: %s all became %s" % (sorted(olds), n))
    return ok


def compare_exe(a, b, lines):
    if a is None or b is None:
        lines.append("exe: not in both fingerprints")
        return a is None and b is None
    ok = True
    for name in sorted(set(a["sections"]) | set(b["sections"])):
        x, y = a["sections"].get(name), b["sections"].get(name)
        if x is None or y is None:
            lines.append("exe section %s: only in one" % name)
            ok = False
            continue
        same = x == y
        if name == ".buildid":
            lines.append("exe section .buildid: %s (a hash of the whole output; not compared)" %
                         ("same" if same else "differs"))
            continue
        lines.append("exe section %s: %s" % (name, "same" if same else "DIFFERENT (size %#x / %#x)" % (x["size"],
                                                                                                    y["size"])))
        ok = ok and same
    hs = a["headers"] == b["headers"]
    lines.append("exe headers (time stamp, checksum, symbol table pointer, data and image sizes, debug directory "
                 "blanked): " +
                 ("same" if hs else "DIFFERENT"))
    return ok and hs


def symbols_by_name(fp):
    out = {}
    for rel, o in fp["objects"].items():
        for s in o["symbols"]:
            key = s["name"]
            if s["sclass"] == 3:  # a static: its name is unique in its object only
                key = "%s@%s" % (s["name"], Path(rel).stem)
            out.setdefault(key, []).append((rel, s))
    return out


def by_symbol(fa, fb, renames, allowed, lines):
    """Every defined symbol's bytes and relocations by target name, wherever it lives."""
    sa, sb = symbols_by_name(fa), symbols_by_name(fb)
    bad = 0
    moved = []
    mapping = {old: next(iter(new)) for old, new in renames.items() if len(new) == 1}

    def mapped(name):
        base, at, where = name.partition("@")
        return mapping.get(base, base) + at + where

    def mapped_target(name):
        if name.startswith("refptr:"):
            return "refptr:" + mapping.get(name[7:], name[7:])
        return mapping.get(name, name)

    for key, entries in sorted(sa.items()):
        nkey = mapped(key)
        if key.partition("@")[1] and nkey not in sb:  # a static moved to another file: look it up by name alone
            cands = [k for k in sb if k.partition("@")[0] == nkey.partition("@")[0]]
            if len(cands) == 1:
                nkey = cands[0]
        if nkey not in sb:
            lines.append("by-symbol: %s only in A (%s)" % (key, entries[0][0]))
            bad += 1
            continue
        if len(entries) != 1 or len(sb[nkey]) != 1:
            continue  # COMDAT copies (inline functions of headers): compared by their objects
        (ra, x), (rb, y) = entries[0], sb[nkey][0]
        rel_a = [[o, t, mapped_target(n)] for o, t, n in x["relocs"]]
        rel_b = [[o, t, n] for o, t, n in y["relocs"]]
        same = (x["kind"] == y["kind"] and (x["kind"] == "data" or x["size"] == y["size"]) and x["sha"] == y["sha"]
                and rel_a == rel_b and x["generic"].split("$")[0] == y["generic"].split("$")[0])
        if ra != rb:
            moved.append("%s: %s -> %s" % (key, ra, rb))
        if not same:
            name = key.partition("@")[0]
            if name in allowed or mapped(name) in allowed:
                lines.append("by-symbol: %s differs (ALLOWED: read its disassembly below)" % key)
                lines.append("    A %s, B %s" % (ra, rb))
            else:
                lines.append("by-symbol: %s DIFFERS (%s %s size %#x / %#x)" % (key, ra, rb, x["size"], y["size"]))
                bad += 1
    for key in sorted(set(sb) - {mapped(k) for k in sa}):
        if not any(k.partition("@")[0] == key.partition("@")[0] for k in sa):
            lines.append("by-symbol: %s only in B (%s)" % (key, sb[key][0][0]))
            bad += 1
    for m in moved:
        lines.append("moved: " + m)
    lines.append("by-symbol: %d symbols compared, %d moved to another object, %d differences" % (len(sa), len(moved),
                                                                                              bad))
    return bad == 0


def load_fingerprint(path):
    opener = gzip.open if str(path).endswith(".gz") else open
    with opener(path, "rt", encoding="utf-8") as f:
        return json.load(f)


def cmd_compare(args):
    fa = load_fingerprint(args.a)
    fb = load_fingerprint(args.b)
    for name, f in ((args.a, fa), (args.b, fb)):
        if f.get("format") != FORMAT:
            raise SystemExit("same_code: %s is a fingerprint of format %s, this tool writes format %d: make it again"
                             % (name, f.get("format"), FORMAT))
    lines = []
    renames = {}
    bad = 0
    common = sorted(set(fa["objects"]) & set(fb["objects"]))
    for rel in sorted(set(fa["objects"]) - set(fb["objects"])):
        lines.append("object only in A (removed): %s" % rel)
    for rel in sorted(set(fb["objects"]) - set(fa["objects"])):
        lines.append("object only in B (added): %s" % rel)
    identical = renamed = 0
    for rel in common:
        x, y = fa["objects"][rel], fb["objects"][rel]
        if x["file_sha"] == y["file_sha"]:
            identical += 1
            continue
        diffs = compare_objects(x, y, renames, lines)
        if diffs:
            bad += 1
            lines.append("%s: CODE/DATA DIFFER" % rel)
            lines += ["    " + d for d in diffs[:20]]
            if len(diffs) > 20:
                lines.append("    ... %d more" % (len(diffs) - 20))
        else:
            renamed += 1
    lines.append("objects: %d in both, %d byte-identical, %d with the same code and data (names, debug information "
                 "or time stamp differ), %d with code/data differences" % (len(common), identical, renamed, bad))
    map_ok = check_one_to_one(renames, lines)
    allowed = set()
    if args.allow_functions:
        allowed = {l.strip() for l in open(args.allow_functions, encoding="utf-8") if l.strip()
                   and not l.startswith("#")}
    if args.by_symbol:
        sym_ok = by_symbol(fa, fb, renames, allowed, lines)
        lines.append("exe: not compared byte for byte (--by-symbol: places may move)")
        exe_ok = True
        ok = sym_ok and map_ok
        rc = 0 if ok else 1
    else:
        exe_ok = compare_exe(fa["exe"], fb["exe"], lines)
        if bad == 0 and map_ok and not exe_ok:
            lines.append("LAYOUT ONLY: every object has the same code and data, the exe's sections differ (link "
                         "order?): run compare --by-symbol")
            rc = 3
        else:
            rc = 0 if (bad == 0 and map_ok and exe_ok) else 1
    lines.append("same_code: " + {0: "SAME code and data", 1: "DIFFERENT", 3: "LAYOUT ONLY"}[rc])
    text = "\n".join(lines)
    print(text)
    if args.report:
        with open(args.report, "w", encoding="utf-8", newline="\n") as f:
            f.write(text + "\n")
    if args.by_symbol and allowed:
        disassemble_allowed(args, allowed)
    return rc


def disassemble_allowed(args, allowed):
    """Writes the disassembly of the allowed functions of both builds next to the report (llvm-objdump)."""
    objdump = shutil.which("llvm-objdump")
    if not objdump or not args.report or not args.build_a or not args.build_b:
        print("(no disassembly: needs llvm-objdump on PATH, --report, --build-a and --build-b)")
        return
    for tag, build, fp in (("A", args.build_a, args.a), ("B", args.build_b, args.b)):
        f = load_fingerprint(fp)
        out = []
        for rel, o in sorted(f["objects"].items()):
            if any(s["name"] in allowed for s in o["symbols"]):
                for name in sorted(allowed):
                    if any(s["name"] == name for s in o["symbols"]):
                        r = subprocess.run([objdump, "-dr", "--no-show-raw-insn", "--disassemble-symbols=" + name,
                                            str(Path(build) / rel)], capture_output=True, text=True)
                        out.append("== %s %s\n%s" % (rel, name, r.stdout))
        Path(args.report + ".disasm_" + tag + ".txt").write_text("\n".join(out), encoding="utf-8")


# ---------------------------------------------------------------------------------------------------------------------
# self-test

SELFTEST_A = r"""
int g_counter = 3;
static int s_hidden = 5;
const char* panic_text(int line);
__attribute__((noinline)) static int helper_add(int x) { return x + s_hidden; }
__attribute__((noinline)) int unit_step(int x) {
    g_counter += helper_add(x) * 7;
    return g_counter;
}
__attribute__((noinline)) int unit_line(void) { return LINE_EXPR; }
__attribute__((noinline)) void unit_set(int v) { s_hidden = v; }
"""
SELFTEST_MAIN = r"""
extern int g_counter;
extern int g_table[4];
int unit_step(int x);
int unit_line(void);
int main(void) { return unit_step(g_counter) + unit_line() + g_table[2]; }
"""
SELFTEST_TABLE = "int g_table[4] = {1, 2, 3, 4};\n"


def selftest(args):
    clang = os.environ.get("FZGX_CLANG") or shutil.which("clang")
    if not clang:
        print("selftest: no clang (FZGX_CLANG or PATH)")
        return 2
    root = Path(args.dir)
    root.mkdir(parents=True, exist_ok=True)

    def build(name, unit_text, table_file=None):
        d = root / name
        d.mkdir(exist_ok=True)
        sources = {"unit.c": unit_text if table_file else unit_text + SELFTEST_TABLE, "main.c": SELFTEST_MAIN}
        if table_file:
            sources[table_file] = SELFTEST_TABLE  # the table moved into a file of its own
        for src, text in sources.items():
            (d / src).write_text(text, encoding="utf-8")
            r = subprocess.run([clang, "-O2", "-g", "-c", str(d / src), "-o", str(d / (src[:-2] + ".obj"))],
                               capture_output=True, text=True)
            if r.returncode:
                raise SystemExit("selftest: clang failed: " + r.stderr)
        r = subprocess.run([clang] + [str(d / (src[:-2] + ".obj")) for src in sources] + ["-o", str(d / "t.exe")],
                           capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("selftest: link failed: " + r.stderr)
        fp = root / (name + ".json")
        cmd_fingerprint(argparse.Namespace(build=str(d), output=str(fp)))
        return fp

    base = SELFTEST_A.replace("LINE_EXPR", "__LINE__")
    variants = {
        # names and a comment: the same code and data
        "renamed": (base.replace("g_counter", "g_step_total").replace("s_hidden", "s_bonus")
                    .replace("helper_add", "helper_add_bonus").replace("unit_step(int x) {",
                                                                     "unit_step(int x) { /* a comment */")
                    .replace("unit_line(void) { return __LINE__; }", "unit_line(void) { return __LINE__; }"), 0),
        # a constant changed: different
        "constant": (base.replace("* 7", "* 8"), 1),
        # a comment line above a __LINE__: different (the number the code returns moves)
        "line": (base.replace("__attribute__((noinline)) int unit_line", "/* one more line */\n"
                              "__attribute__((noinline)) int unit_line"), 1),
    }
    # the main.c of the renamed variant must name the new global too
    fp_base = build("base", base)
    failures = 0
    for name, (text, want) in variants.items():
        if name == "renamed":
            global SELFTEST_MAIN
            saved = SELFTEST_MAIN
            SELFTEST_MAIN = saved.replace("g_counter", "g_step_total")
            fp = build(name, text)
            SELFTEST_MAIN = saved
        else:
            fp = build(name, text)
        report = root / ("compare_" + name + ".txt")
        ns = argparse.Namespace(a=str(fp_base), b=str(fp), by_symbol=False, report=str(report), allow_functions=None,
                                build_a=None, build_b=None)
        old_stdout = sys.stdout
        sys.stdout = open(os.devnull, "w")
        try:
            rc = cmd_compare(ns)
        finally:
            sys.stdout.close()
            sys.stdout = old_stdout
        text_out = report.read_text(encoding="utf-8")
        ok = rc == want
        if name == "renamed":
            for need in ("rename seen: g_counter -> g_step_total", "rename seen: s_hidden -> s_bonus",
                         "rename seen: helper_add -> helper_add_bonus"):
                if need not in text_out:
                    ok = False
                    print("selftest %s: missing '%s'" % (name, need))
        else:
            if "CODE/DATA DIFFER" not in text_out or ".text" not in text_out:
                ok = False
                print("selftest %s: the differing section is not named" % name)
        print("selftest %-17s exit %d (want %d): %s" % (name, rc, want, "ok" if ok else "FAILED"))
        failures += 0 if ok else 1
    # a table moved into a file of its own: the normal compare sees a difference, --by-symbol the same code and data
    fp_moved = build("moved", base, table_file="table.c")
    for label, b_fp, by_sym, want in (("by-symbol renamed", root / "renamed.json", True, 0),
                                      ("moved", fp_moved, False, 1), ("by-symbol moved", fp_moved, True, 0)):
        report = root / ("compare_%s.txt" % label.replace(" ", "_"))
        ns = argparse.Namespace(a=str(fp_base), b=str(b_fp), by_symbol=by_sym, report=str(report),
                                allow_functions=None, build_a=None, build_b=None)
        sys.stdout, old_stdout = open(os.devnull, "w"), sys.stdout
        try:
            rc = cmd_compare(ns)
        finally:
            sys.stdout.close()
            sys.stdout = old_stdout
        ok = rc == want
        if label == "by-symbol moved" and "moved: g_table: unit.obj -> table.obj" not in report.read_text("utf-8"):
            ok = False
            print("selftest %s: the move of g_table is not listed" % label)
        print("selftest %-17s exit %d (want %d): %s" % (label, rc, want, "ok" if ok else "FAILED"))
        failures += 0 if ok else 1
    print("selftest: %s" % ("PASS" if failures == 0 else "%d FAILED" % failures))
    return 0 if failures == 0 else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("fingerprint")
    p.add_argument("build")
    p.add_argument("-o", "--output", required=True)
    p = sub.add_parser("compare")
    p.add_argument("a")
    p.add_argument("b")
    p.add_argument("--by-symbol", action="store_true")
    p.add_argument("--report")
    p.add_argument("--allow-functions")
    p.add_argument("--build-a", help="with --allow-functions: the build folder of A (for the disassembly)")
    p.add_argument("--build-b")
    p = sub.add_parser("selftest")
    p.add_argument("dir")
    args = ap.parse_args(argv)
    if args.cmd == "fingerprint":
        return cmd_fingerprint(args)
    if args.cmd == "compare":
        return cmd_compare(args)
    return selftest(args)


if __name__ == "__main__":
    sys.exit(main())
