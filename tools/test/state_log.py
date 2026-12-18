#!/usr/bin/env python3
"""State logs of the game (docs/TESTING.md "The state log"): the game state of every race frame, written by
ProjectZero --state-log (src/app/parity.cpp) in the FZST format. This tool converts race input scripts into the input
table that --race-input reads, dumps the structure layouts of the console and of this program with clang, compares two
state logs field by field, and checks a log against recorded per-frame digests (tests/parity/*.digest: the original
game's state, recorded from the original game's code with a development tool that is not published).

  state_log.py input RACE.txt -o RACE.rin [--end N]                 race input script -> input table
  state_log.py compare FIRST.fzst SECOND.fzst [--frames N] [--max N] [--ignore REGEX] [--only REGEX]
  state_log.py show LOG.fzst --frame N [--obj NAME] [--index I] [--only REGEX]
  state_log.py layouts                                               (re)builds the layout cache, prints sizes
  state_log.py lint [--all] [--objects] [--verbose]                  offset comments vs the console layout
  state_log.py digest LOG.fzst -o DIGESTS [--ignore REGEX]           per-frame digests of the state (layout independent)
  state_log.py digest-check LOG.fzst DIGESTS [--ignore REGEX]        a log against recorded digests (ctest)
Needs clang (FZGX_CLANG, else the PATH; the toolchain of docs/BUILDING.md). Writes its layout cache into
build/state_log_layouts of the repository.
"""
import argparse
import glob
import hashlib
import json
import math
import os
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
TOOL = HERE  # layout_types.c and ppc_include/ (the console's C headers for clang)
CACHE = os.path.join(REPO, "build", "state_log_layouts")

# ---------------------------------------------------------------------------------------------------------------------
# The objects of the state log (same names, order and element types as src/app/parity_game.c).
OBJECTS = [
    ("pad_raw", "PADStatus"),
    ("pad_control_f", "PadControlF"),
    ("rand_seed", "u32"),
    ("enemy_rand_seed", "u32"),
    ("effect_rand_seed", "u32"),
    ("frame_counter", "s32"),
    ("submode", "s16"),
    ("race_state", "s16"),
    ("countdown", "s16"),
    ("game_settings", "GameSettings"),
    ("cars", "Car"),
    ("course", "CarCourse"),
    ("cpu", "CarCpu"),
    ("car_lod", "s16"),
    ("cameras", "Camera"),
]
# race frame 0 (race input line "!align <kind>", src/app/parity_game.c parity_game_aligned): the start countdown's
# first frame (countdown), the race start or the race state (race_start, race; not the title's attract demo), the
# title's attract demo (title)
ALIGN_KINDS = ("countdown", "race_start", "race", "title")
# Optional objects, logged after OBJECTS only when the race input switches them on ("!object NAME" in the race input
# script, "#object NAME" in its table; src/app/parity_game.c parity_game_enable_object): the digests recorded without
# them stay valid.
#   progress: the game progress (unlocks, tickets, the story clears and best times, the records): the rewards of a
#             story mission (tests/parity/race_story_*.txt)
#   ember:    the ember particles of the background types 11 and 12 (spline.c EmberWork, the background's work block
#             g_bg_work.work; only for a course with such a background: another background's work block is no
#             EmberWork): they draw g_rand_seed every frame
OPTIONAL_OBJECTS = ("progress", "ember")

PRIM = {  # C type -> (kind, size); kind f float, i signed, u unsigned
    "float": ("f", 4), "double": ("f", 8), "char": ("u", 1), "signed char": ("i", 1), "unsigned char": ("u", 1),
    "short": ("i", 2), "unsigned short": ("u", 2), "int": ("i", 4), "unsigned int": ("u", 4), "long": ("i", 4),
    "unsigned long": ("u", 4), "long long": ("i", 8), "unsigned long long": ("u", 8), "_Bool": ("u", 1),
    "short int": ("i", 2), "unsigned short int": ("u", 2), "long int": ("i", 4), "unsigned long int": ("u", 4),
    "long long int": ("i", 8), "unsigned long long int": ("u", 8),
}
# the C types whose size is the machine's long: 4 bytes on the console and on Windows, 8 on Linux (LP64); the layouts
# record each machine's size (build_layouts, Layout.prim)
LONG_TYPES = ("long", "unsigned long", "long int", "unsigned long int")
SCALAR = {"u8": ("u", 1), "s8": ("i", 1), "u16": ("u", 2), "s16": ("i", 2), "u32": ("u", 4), "s32": ("i", 4),
          "f32": ("f", 4), "f64": ("f", 8)}



# ---------------------------------------------------------------------------------------------------------------------
# layouts (clang record layout dumps of tools/test/layout_types.c for both machines)


def newest_header_time():
    t = os.path.getmtime(os.path.join(TOOL, "layout_types.c"))
    for root in (os.path.join(REPO, "src", "game"), os.path.join(REPO, "include")):
        for dirpath, _, files in os.walk(root):
            for name in files:
                if name.endswith(".h"):
                    t = max(t, os.path.getmtime(os.path.join(dirpath, name)))
    return t



def clang_exe():
    """clang of the toolchain: FZGX_CLANG, else the PATH."""
    import shutil
    return os.environ.get("FZGX_CLANG") or shutil.which("clang") or "clang"


def clang_args(target):
    args = [clang_exe(), "-std=c11", "-I" + os.path.join(REPO, "include"), "-I" + os.path.join(REPO, "src", "game")]
    if target == "console":
        args += ["--target=powerpc-unknown-eabi", "-ffreestanding", "-isystem", os.path.join(TOOL, "ppc_include"),
                 CONSOLE_LAYOUT_DEFINE]
    return args


def sizeof_long(target):
    """The size of a long on the machine (clang's __SIZEOF_LONG__)."""
    macros = subprocess.run(clang_args(target) + ["-dM", "-E", "-x", "c", os.devnull], capture_output=True, text=True)
    m = re.search(r"^#define __SIZEOF_LONG__ (\d+)$", macros.stdout, re.M)
    if not m:
        raise SystemExit("clang did not say the size of a long (%s):\n%s" % (target, macros.stderr[-3000:]))
    return int(m.group(1))


def run_clang(target):
    args = clang_args(target) + ["-fsyntax-only"]
    src = os.path.join(TOOL, "layout_types.c")
    lay = subprocess.run(args + ["-Xclang", "-fdump-record-layouts-complete", src], capture_output=True, text=True)
    if lay.returncode != 0:
        raise SystemExit("clang failed (%s):\n%s" % (target, lay.stderr[-3000:]))
    ast = subprocess.run(args + ["-Xclang", "-ast-dump", src], capture_output=True, text=True)
    return lay.stdout, ast.stdout


def parse_typedefs(ast_text):
    typedefs = {}
    pat = re.compile(r"TypedefDecl .*? (\w+) '([^']*)'(?::'([^']*)')?")
    for line in ast_text.splitlines():
        if "TypedefDecl" not in line:
            continue
        m = pat.search(line)
        if m:
            typedefs.setdefault(m.group(1), m.group(3) or m.group(2))
    return typedefs


def parse_records(text):
    """record name -> (size, entries); entries = [(offset text, depth, text)]"""
    records = {}
    for block in text.split("*** Dumping AST Record Layout")[1:]:
        entries = []
        size = None
        for line in block.splitlines():
            if "|" not in line:
                continue
            left, right = line.split("|", 1)
            body = right.strip()
            m = re.match(r"\[sizeof=(\d+)", body)
            if m:
                size = int(m.group(1))
                break
            depth = (len(right) - len(right.lstrip(" ")) - 1) // 2
            entries.append((left.strip(), depth, right.rstrip()))
        if not entries or size is None:
            continue
        root = entries[0][2].strip()
        m = re.match(r"(struct|union) (\w+)$", root)
        if m:
            records[m.group(2)] = {"size": size, "union": m.group(1) == "union", "entries": entries[1:]}
            continue
        # a typedef'd structure without a tag: known by its position ("@<file>:<line>:<column>", lint)
        m = re.match(r"(struct|union) \(unnamed at (.+):(\d+):(\d+)\)$", root)
        if m:
            key = "@%s:%s:%s" % (norm_path(m.group(2)), m.group(3), m.group(4))
            records[key] = {"size": size, "union": m.group(1) == "union", "entries": entries[1:]}
    return records


class Layout:
    """Leaf fields of the records of one machine."""

    def __init__(self, records, typedefs, ptr_size, long_size=4):
        self.records = records
        self.typedefs = typedefs
        self.ptr_size = ptr_size
        self.long_size = long_size
        self.cache = {}

    def prim(self, t):
        """(kind, size) of the primitive C type t on this machine."""
        kind, size = PRIM[t]
        return (kind, self.long_size) if t in LONG_TYPES else (kind, size)

    def resolve(self, t):
        t = t.replace("const ", "").replace("volatile ", "").strip()
        for _ in range(20):
            if t in self.typedefs:
                t = self.typedefs[t].replace("const ", "").replace("volatile ", "").strip()
            else:
                break
        return t

    def type_size(self, t):
        t = self.resolve(t)
        m = re.match(r"^(.*?)((\[\d+\])+)$", t)
        if "*" in t and not m:
            return self.ptr_size
        if m:
            n = 1
            for d in re.findall(r"\[(\d+)\]", m.group(2)):
                n *= int(d)
            return n * self.type_size(m.group(1).strip())
        if t in PRIM:
            return self.prim(t)[1]
        if t.startswith("enum "):
            return 4
        name = re.sub(r"^(struct|union) ", "", t)
        if name in self.records:
            return self.records[name]["size"]
        raise KeyError("size of " + t)

    def leaves_of_type(self, t, path, off):
        """[(path, offset, kind, size)] of a value of type t at off."""
        t = self.resolve(t)
        out = []
        m = re.match(r"^(.*?)((\[\d+\])+)$", t)
        if m and "*" not in m.group(1):
            base = m.group(1).strip()
            dims = [int(d) for d in re.findall(r"\[(\d+)\]", m.group(2))]
            rbase = self.resolve(base)
            if rbase in ("char",) and len(dims) == 1:
                return [(path, off, "b", dims[0])]
            esize = self.type_size(base)
            if len(dims) > 1:
                sub = base + "".join("[%d]" % d for d in dims[1:])
                ssize = self.type_size(sub)
                for k in range(dims[0]):
                    out += self.leaves_of_type(sub, "%s[%d]" % (path, k), off + k * ssize)
                return out
            for k in range(dims[0]):
                out += self.leaves_of_type(base, "%s[%d]" % (path, k), off + k * esize)
            return out
        if "*" in t:
            return [(path, off, "p", self.ptr_size)]
        if t in PRIM:
            kind, size = self.prim(t)
            return [(path, off, kind, size)]
        if t.startswith("enum "):
            return [(path, off, "i", 4)]
        name = re.sub(r"^(struct|union) ", "", t)
        if name in self.records:
            return [(path + p if p.startswith("[") else (path + "." + p if path else p), off + o, k, s)
                    for p, o, k, s in self.record_leaves(name)]
        raise KeyError("type " + t)

    def record_leaves(self, name):
        if name in self.cache:
            return self.cache[name]
        rec = self.records[name]
        leaves = self.walk(rec["entries"], 0, 1, rec["union"])
        self.cache[name] = leaves
        return leaves

    def walk(self, entries, start, depth, is_union):
        """Leaves of the members at `depth` from entries[start:] until a shallower line (relative paths)."""
        members = []  # [(leaves, extent)]
        i = start
        while i < len(entries) and entries[i][1] >= depth:
            off_text, d, text = entries[i]
            if d > depth:
                i += 1
                continue
            body = text.strip()
            j = i + 1
            while j < len(entries) and entries[j][1] > depth:
                j += 1
            if ":" in off_text:  # bit-field: not compared
                i = j
                continue
            off = int(off_text)
            anon = re.match(r"^(struct|union) .*\(anonymous", body) and (body.endswith(")") or "(anonymous" in body.split(" ")[-1])
            # offsets in the dump are relative to the dumped record, so are the leaves returned here
            if anon:
                leaves = self.walk(entries, i + 1, depth + 1, body.startswith("union"))
            else:
                typ, _, fname = body.rpartition(" ")
                if typ.startswith(("struct ", "union ")) and "[" not in typ and "*" not in typ and j > i + 1:
                    sub = self.walk(entries, i + 1, depth + 1, typ.startswith("union"))
                    leaves = [((fname + p) if p.startswith("[") else fname + "." + p, o, k, s) for p, o, k, s in sub]
                else:
                    leaves = self.leaves_of_type(typ, fname, off)
            extent = max([o + s for _, o, _, s in leaves] or [off]) - off
            members.append((leaves, extent))
            i = j
        if is_union and members:
            # the largest member; among equally large ones the one with the fewest single bytes (a float seen as
            # u8[4] would compare its bytes, which differ between the two byte orders)
            def rank(k):
                nbytes = sum(1 for _, _, kind, size in members[k][0] if size == 1 or kind == "b")
                return (members[k][1], -nbytes, -k)
            return members[max(range(len(members)), key=rank)][0]
        out = []
        for leaves, _ in members:
            out += leaves
        return out


def build_layouts(force=False):
    os.makedirs(CACHE, exist_ok=True)
    path = os.path.join(CACHE, "layouts.json")
    if not force and os.path.exists(path) and os.path.getmtime(path) >= newest_header_time():
        with open(path) as f:
            cached = json.load(f)
        if all("long" in d for d in cached.values()):  # (a cache from before the long sizes is made again)
            return cached
    result = {}
    for target, ptr in (("console", 4), ("native", 8)):
        lay_text, ast_text = run_clang(target)
        records = parse_records(lay_text)
        typedefs = parse_typedefs(ast_text)
        result[target] = {"records": records, "typedefs": typedefs, "ptr": ptr, "long": sizeof_long(target)}
    with open(path, "w") as f:
        json.dump(result, f)
    return result


class Types:
    """Paired leaves of every type for the console and the native machine."""

    def __init__(self, force=False):
        data = build_layouts(force)
        self.lay = {t: Layout(d["records"], d["typedefs"], d["ptr"], d["long"]) for t, d in data.items()}
        self.cache = {}

    def console_size(self, t):
        if t in SCALAR:
            return SCALAR[t][1]
        return self.lay["console"].type_size(t)

    def console_offset(self, t, field):
        for p, o, k, s in self.lay["console"].leaves_of_type(t, "", 0):
            if p == field or p.startswith(field + ".") or p.startswith(field + "["):
                return o
        raise KeyError("%s.%s" % (t, field))

    def pairs(self, t):
        """[(path, kind, console off, console size, native off, native size)] sorted by console offset."""
        if t in self.cache:
            return self.cache[t]
        if t in SCALAR:
            kind, size = SCALAR[t]
            res = [("", kind, 0, size, 0, size)]
        else:
            c = {p: (o, k, s) for p, o, k, s in self.lay["console"].leaves_of_type(t, "", 0)}
            n = {p: (o, k, s) for p, o, k, s in self.lay["native"].leaves_of_type(t, "", 0)}
            res = []
            for p, (co, ck, cs) in c.items():
                if p not in n:
                    continue
                no, nk, ns = n[p]
                if ck == "p" or nk == "p":
                    res.append((p, "p", co, cs, no, ns))
                elif ck == nk and cs == ns:
                    res.append((p, ck, co, cs, no, ns))
            res.sort(key=lambda r: r[2])
        self.cache[t] = res
        return res


# ---------------------------------------------------------------------------------------------------------------------
# state logs


def read_log(path):
    """Yields (race frame, host frame, {name: (type, elem size, [bytes or None])}, big endian, pointer size)."""
    with open(path, "rb") as f:
        head = f.read(12)
        if head[:4] != b"FZST":
            raise SystemExit("%s: not a state log" % path)
        big = head[8] == 1
        ptr = head[9]
        while True:
            tag = f.read(4)
            if len(tag) < 4:
                return
            if tag != b"FRM1":
                raise SystemExit("%s: bad record" % path)
            frame, host, nobj = struct.unpack("<III", f.read(12))
            objs = {}
            for _ in range(nobj):
                n = f.read(1)[0]
                name = f.read(n).decode()
                n = f.read(1)[0]
                typ = f.read(n).decode()
                count, elem = struct.unpack("<II", f.read(8))
                raw = f.read(count * (elem + 1))
                elems = []
                for k in range(count):
                    base = k * (elem + 1)
                    elems.append(raw[base + 1:base + 1 + elem] if raw[base] else None)
                objs[name] = (typ, elem, elems)
            yield frame, host, objs, big, ptr


CODES = {("f", 4): "I", ("f", 8): "Q", ("i", 1): "b", ("u", 1): "B", ("i", 2): "h", ("u", 2): "H", ("i", 4): "i",
         ("u", 4): "I", ("i", 8): "q", ("u", 8): "Q"}


class Decoder:
    """Unpacks every compared leaf of an element of a type into a tuple (floats as their bits, pointers as 0/1)."""

    def __init__(self, types, t, big):
        self.pairs = [p for p in types.pairs(t)]
        side = 2 if big else 4
        fmt = ">" if big else "<"
        pos = 0
        self.ptr_slots = []
        for idx, pr in enumerate(self.pairs):
            path, kind, off, size = pr[0], pr[1], pr[side], pr[side + 1]
            if off < pos:  # overlapping (should not happen): drop the leaf
                raise SystemExit("overlapping leaf %s.%s" % (t, path))
            if off > pos:
                fmt += "%dx" % (off - pos)
            if kind == "p":
                fmt += "I" if size == 4 else "Q"
                self.ptr_slots.append(idx)
            elif kind == "b":
                fmt += "%ds" % size
            else:
                fmt += CODES[(kind, size)]
            pos = off + size
        self.st = struct.Struct(fmt)

    def unpack(self, data):
        v = list(self.st.unpack_from(data))
        for k in self.ptr_slots:
            v[k] = 1 if v[k] else 0
        return v


def fmt_value(kind, v):
    if kind == "f":
        x = struct.unpack("<f", struct.pack("<I", v))[0] if v <= 0xFFFFFFFF else struct.unpack("<d", struct.pack("<Q", v))[0]
        return "%.9g" % x
    if kind == "b":
        return repr(v)
    if kind == "p":
        return "ptr" if v else "NULL"
    return str(v)


def as_float(v):
    return struct.unpack("<f", struct.pack("<I", v))[0]


def ulps(a, b):
    def key(v):
        return v if v < 0x80000000 else 0x80000000 - v
    return abs(key(a) - key(b))


def describe(kind, a, b):
    if kind == "f" and a <= 0xFFFFFFFF and b <= 0xFFFFFFFF:
        fa, fb = as_float(a), as_float(b)
        d = fb - fa if not (math.isnan(fa) or math.isnan(fb)) else float("nan")
        return "%s vs %s (diff %.3g, %d ulp)" % (fmt_value(kind, a), fmt_value(kind, b), d, ulps(a, b))
    return "%s vs %s" % (fmt_value(kind, a), fmt_value(kind, b))


def relative(kind, a, b, floor):
    """Relative difference of two leaf values (floats; integers count as 1 when they differ)."""
    if kind != "f" or a > 0xFFFFFFFF or b > 0xFFFFFFFF:
        return 1.0 if a != b else 0.0
    fa, fb = as_float(a), as_float(b)
    if math.isnan(fa) or math.isnan(fb) or math.isinf(fa) or math.isinf(fb):
        return 1.0 if a != b else 0.0
    return abs(fa - fb) / max(abs(fa), abs(fb), floor)


def diff_frames(path_a, path_b, ignore=None, only=None):
    """Yields (race frame, host frame of A, [(field, kind, value A, value B)]) for the frames of two state logs."""
    types = Types()
    decoders = {}
    ignore = re.compile(ignore) if ignore else None
    only = re.compile(only) if only else None
    for (fo, ho, oo, bo, _), (fn, hn, on, bn, _) in zip(read_log(path_a), read_log(path_b)):
        if fo != fn:
            print("frame numbers differ: %d vs %d" % (fo, fn))
            return
        diffs = []
        for name, (typ, _, elems_o) in oo.items():
            if name not in on:
                continue
            _, _, elems_n = on[name]
            if len(elems_o) != len(elems_n):
                diffs.append(("%s.count" % name, "u", len(elems_o), len(elems_n)))
            for k in range(min(len(elems_o), len(elems_n))):
                eo, en = elems_o[k], elems_n[k]
                label = "%s[%d]" % (name, k) if len(elems_o) > 1 or typ not in SCALAR else name
                if (eo is None) != (en is None):
                    diffs.append(("%s.present" % label, "u", int(eo is not None), int(en is not None)))
                    continue
                if eo is None:
                    continue
                for key in ((typ, bo), (typ, bn)):
                    if key not in decoders:
                        decoders[key] = Decoder(types, typ, key[1])
                do, dn = decoders[(typ, bo)], decoders[(typ, bn)]
                vo, vn = do.unpack(eo), dn.unpack(en)
                if vo == vn:
                    continue
                for idx, (a, b) in enumerate(zip(vo, vn)):
                    if a != b:
                        path, kind = do.pairs[idx][0], do.pairs[idx][1]
                        diffs.append((label + ("." + path if path else ""), kind, a, b))
        if ignore:
            diffs = [d for d in diffs if not ignore.search(d[0])]
        if only:
            diffs = [d for d in diffs if only.search(d[0])]
        yield fo, ho, diffs


def generic_name(field):
    return re.sub(r"\[\d+\]", "[]", field)


def compare(args):
    first = {}  # field -> (frame, text)
    worst = {}  # generic field -> (relative difference, frame, field, text, frames above the threshold)
    shown = 0
    frames = 0
    differing_frames = 0
    for fo, ho, diffs in diff_frames(args.first, args.second, args.ignore, args.only):
        if args.frames and frames >= args.frames:
            break
        frames += 1
        if not diffs:
            continue
        differing_frames += 1
        for field, kind, a, b in diffs:
            generic = generic_name(field)
            if generic not in first:
                first[generic] = (fo, field, describe(kind, a, b))
            if args.errors:
                rel = relative(kind, a, b, args.floor)
                old = worst.get(generic)
                count = (old[4] if old else 0) + (rel >= args.threshold)
                if old is None or rel > old[0]:
                    worst[generic] = (rel, fo, field, describe(kind, a, b), count)
                else:
                    worst[generic] = old[:4] + (count,)
        if shown < args.max:
            shown += 1
            print("race frame %d (host frame %d): %d field(s) differ" % (fo, ho, len(diffs)))
            for field, kind, a, b in diffs[:args.fields]:
                print("  %-60s %s" % (field, describe(kind, a, b)))
            if len(diffs) > args.fields:
                print("  ... %d more" % (len(diffs) - args.fields))
    print("compared %d frames, %d with differences" % (frames, differing_frames))
    if args.errors:
        print("largest relative difference of each float field (|a-b| / max(|a|, |b|, %g)), above %g:" % (
            args.floor, args.threshold))
        rows = sorted(worst.items(), key=lambda kv: -kv[1][0])
        for generic, (rel, frame, field, text, count) in rows[:args.errors]:
            if rel < args.threshold:
                break
            print("  %9.3g  frame %6d  %4d frames  %-52s %s" % (rel, frame, count, field, text))
    if first:
        print("first difference of each field (first log vs second log):")
        for generic, (frame, field, text) in sorted(first.items(), key=lambda kv: (kv[1][0], kv[0]))[:args.summary]:
            print("  frame %6d  %-60s %s" % (frame, field, text))
    return 0 if not first else 1


def show(args):
    types = Types()
    only = re.compile(args.only) if args.only else None
    for frame, host, objs, big, _ in read_log(args.log):
        if frame != args.frame:
            continue
        print("race frame %d (host frame %d)" % (frame, host))
        for name, (typ, _, elems) in objs.items():
            if args.obj and name != args.obj:
                continue
            dec = Decoder(types, typ, big)
            for k, e in enumerate(elems):
                if args.index is not None and k != args.index:
                    continue
                if e is None:
                    print("%s[%d]: missing" % (name, k))
                    continue
                for (path, kind, *_), v in zip(dec.pairs, dec.unpack(e)):
                    field = "%s[%d].%s" % (name, k, path) if path else "%s[%d]" % (name, k)
                    if only and not only.search(field):
                        continue
                    print("  %-60s %s" % (field, fmt_value(kind, v)))
        return 0
    print("frame %d not in the log" % args.frame)
    return 1



BUTTONS = {"LEFT": 0x0001, "RIGHT": 0x0002, "DOWN": 0x0004, "UP": 0x0008, "Z": 0x0010, "R": 0x0020, "L": 0x0040,
           "A": 0x0100, "B": 0x0200, "X": 0x0400, "Y": 0x0800, "START": 0x1000}


def convert_input(args):
    """Race input script (frames from race frame 0; the syntax of src/app/input_script.h: FRAME [Pn:]BUTTON[:ON/PERIOD]
    ... [stick X Y] [cstick X Y] [trig L R], "!poke NAME VALUE", "!object NAME" (an optional object of the state log,
    OPTIONAL_OBJECTS), "!end") -> input table; --end N ends it at race frame N instead."""
    ports = {}  # port -> (start frame, buttons [(mask, on, period)], sx, sy, cx, cy, l, r)
    events = []  # (frame, order, text)
    last = 0
    with open(args.script) as f:
        lines = f.readlines()
    for n, line in enumerate(lines, 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        words = line.split()
        frame = int(words[0])
        if frame < last:
            raise SystemExit("%s:%d: frames must ascend" % (args.script, n))
        last = frame
        port = None
        state = None
        k = 1
        while k < len(words):
            w = words[k]
            if w.startswith("!"):
                cmd = w[1:]
                if cmd == "align":
                    if words[k + 1] not in ALIGN_KINDS:
                        raise SystemExit("%s:%d: unknown alignment %s" % (args.script, n, words[k + 1]))
                    events.append((-1, 0, "align " + words[k + 1]))
                    k += 1
                elif cmd == "object":
                    if words[k + 1] not in OPTIONAL_OBJECTS:
                        raise SystemExit("%s:%d: unknown object %s" % (args.script, n, words[k + 1]))
                    events.append((-1, 0, "#object " + words[k + 1]))
                    k += 1
                elif cmd == "end":
                    events.append((frame, 2, "%d end" % frame))
                elif cmd in ("poke", "pin", "set"):
                    events.append((frame, 1, "%d %s %s %s" % (frame, cmd, words[k + 1], words[k + 2])))
                    k += 2
                else:
                    raise SystemExit("%s:%d: unknown command %s" % (args.script, n, w))
                k += 1
                continue
            m = re.match(r"^P([1-4]):(.*)$", w)
            if m:
                port = int(m.group(1)) - 1
                w = m.group(2)
            if port is None:
                port = 0
            if state is None:
                state = {"buttons": [], "sx": 0, "sy": 0, "cx": 0, "cy": 0, "l": 0, "r": 0}
            if w in ("stick", "cstick", "trig"):
                a, b = int(words[k + 1]), int(words[k + 2])
                if w == "stick":
                    state["sx"], state["sy"] = a, b
                elif w == "cstick":
                    state["cx"], state["cy"] = a, b
                else:
                    state["l"], state["r"] = a, b
                k += 3
                continue
            if w:
                m = re.match(r"^([A-Z]+)(?::(\d+)/(\d+))?$", w)
                if not m or m.group(1) not in BUTTONS:
                    raise SystemExit("%s:%d: bad word %s" % (args.script, n, w))
                on, period = (int(m.group(2)), int(m.group(3))) if m.group(2) else (1, 1)
                state["buttons"].append((BUTTONS[m.group(1)], on, period))
            k += 1
        if state is None and port is None and not any(w.startswith("!") for w in words[1:]):
            state = {"buttons": [], "sx": 0, "sy": 0, "cx": 0, "cy": 0, "l": 0, "r": 0}
            port = 0
        if state is not None:
            ports.setdefault(port, []).append((frame, state))
    if getattr(args, "end", None) is not None:
        # --end N: the race input ends at race frame N instead of at its own "!end" (the digest tests share one race
        # input and end each where its race has ended: tests/parity/sweep.json "end", check_state_log.cmake -DFRAMES)
        events = [e for e in events if e[1] != 2]
        events.append((args.end, 2, "%d end" % args.end))
    end = max([e[0] for e in events if e[1] == 2] or [last])
    for port, entries in ports.items():
        prev = None
        for idx, (start, st) in enumerate(entries):
            stop = entries[idx + 1][0] if idx + 1 < len(entries) else end + 1
            pulsed = any(p > 1 for _, _, p in st["buttons"])
            for fr in range(start, stop if pulsed else start + 1):
                mask = 0
                for bit, on, period in st["buttons"]:
                    if (fr - start) % period < on:
                        mask |= bit
                l = st["l"] or (255 if mask & BUTTONS["L"] else 0)
                r = st["r"] or (255 if mask & BUTTONS["R"] else 0)
                text = "pad %d 0x%04X %d %d %d %d %d %d" % (port, mask, st["sx"], st["sy"], st["cx"], st["cy"], l, r)
                if text != prev:
                    events.append((fr, 0, "%d %s" % (fr, text)))
                    prev = text
    events.sort(key=lambda e: (e[0], e[1]))
    with open(args.output, "w", newline="\n") as f:
        f.write("# race input table (tools/test/state_log.py input %s)\n" % os.path.basename(args.script))
        for _, _, text in events:
            f.write(text + "\n")
    return 0


def record_offsets(rec):
    """name -> offset of the members of a record dump, including those of its anonymous structs and unions."""
    offs = {}
    entries = rec["entries"]
    skip_below = None
    for off_text, depth, text in entries:
        if skip_below is not None and depth > skip_below:
            continue
        skip_below = None
        body = text.strip()
        if re.match(r"^(struct|union) .*\(anonymous", body) and body.endswith(")"):
            # its members follow one level deeper and belong to this record; the member itself is known by the
            # position of its keyword ("anon@<file>:<line>:<column>", the lint's key of its implicit field)
            mm = re.search(r"\(anonymous at (.+):(\d+):(\d+)\)$", body)
            if mm and ":" not in off_text:
                offs.setdefault("anon@%s:%s:%s" % (norm_path(mm.group(1)), mm.group(2), mm.group(3)), int(off_text))
            continue
        typ, _, name = body.rpartition(" ")
        offs.setdefault(name, int(off_text.split(":")[0]))  # a bit-field: the byte holding its first bit
        skip_below = depth  # members of a named nested record belong to that record's own definition
    return offs


CONSOLE_LAYOUT_DEFINE = "-DFZGX_CONSOLE_LAYOUT=1"  # the console sizes of the SDK's opaque objects (include/dolphin)


def norm_path(path):
    if not os.path.isabs(path):
        path = os.path.join(REPO, path)
    return os.path.normcase(os.path.normpath(path))


def lint_args():
    return [clang_exe(), "-std=c11", "-fsyntax-only", "-I" + os.path.join(REPO, "include"),
            "-I" + os.path.join(REPO, "src", "game"), "--target=powerpc-unknown-eabi", "-ffreestanding", "-isystem",
            os.path.join(TOOL, "ppc_include"), "-Wno-everything", CONSOLE_LAYOUT_DEFINE]


def lint_clang(src):
    """(layout dump, AST dump, error text) of one translation unit for the console target."""
    args_c = lint_args()
    lay = subprocess.run(args_c + ["-Xclang", "-fdump-record-layouts-complete", src], capture_output=True, text=True,
                         cwd=REPO, encoding="utf-8", errors="replace")
    ast = subprocess.run(args_c + ["-Xclang", "-ast-dump", src], capture_output=True, text=True, cwd=REPO,
                         encoding="utf-8", errors="replace")
    err = None
    if lay.returncode != 0 or ast.returncode != 0:
        err = "%s: clang failed:\n%s" % (src, (lay.stderr or ast.stderr)[-3000:])
    return lay.stdout, ast.stdout, err


LINT_TOKEN = re.compile(r"([A-Za-z]:[^:<>, ]+:\d+:\d+|[^:<>, ]+\.[ch]:\d+:\d+|line:\d+:\d+|col:\d+)")
LINT_FULL = re.compile(r"^(.*):(\d+):(\d+)$")
LINT_COMMENT = re.compile(r"/\*\s*0x([0-9A-Fa-f]+)\s*\*/")


def lint_tu(src, only_file=None, keep=None):
    """Checks the /* 0x.. */ offset comments of the structures of one translation unit. only_file: check only the
    structures defined in that file. Returns (checked {record key: name}, problems [text], unchecked [text], error
    text or None, the checked fields {"<file>:<line> <structure>.<field>"})."""
    lay_text, ast_text, err = lint_clang(src)
    if err:
        return {}, [], [], err, set()
    records = parse_records(lay_text)
    offsets = {name: record_offsets(rec) for name, rec in records.items()}
    only = norm_path(only_file) if only_file else None
    fields_checked = set()
    cur_file, cur_line, cur_col = None, 0, 0
    stack = []  # (depth, record key or None)
    sources = {}
    checked, problems, unchecked = {}, [], []
    done_lines = set()

    def source_line(path, lno):
        if path not in sources:
            try:
                with open(path if os.path.isabs(path) else os.path.join(REPO, path), encoding="utf-8",
                          errors="replace") as f:
                    sources[path] = f.read().splitlines()
            except OSError:
                sources[path] = []
        lines = sources[path]
        return lines[lno - 1] if 0 < lno <= len(lines) else ""

    for line in ast_text.splitlines():
        m = re.match(r"^([| `-]*)(\w+)", line)
        if not m:
            continue
        depth = len(m.group(1))
        node = m.group(2)
        begin = None
        last = None
        # locations in printing order (types in quotes and member names may name a file too: "(unnamed at
        # <file>:<line>:<col>)", "(anonymous at ...)")
        for tok in LINT_TOKEN.findall(re.sub(r"'[^']*'|\((?:anonymous|unnamed)(?: struct| union)? at [^)]*\)", "",
                                             line)):
            if tok.startswith("line:"):
                _, ln, col = tok.split(":")
                cur_line, cur_col = int(ln), int(col)
            elif tok.startswith("col:"):
                cur_col = int(tok[4:])
            else:
                mm = LINT_FULL.match(tok)
                if not mm:
                    continue
                cur_file, cur_line, cur_col = mm.group(1), int(mm.group(2)), int(mm.group(3))
            last = (cur_file, cur_line)
            if begin is None:
                begin = (cur_file, cur_line, cur_col)
        while stack and stack[-1][0] >= depth:
            stack.pop()
        if node == "RecordDecl":
            mm = re.search(r" (struct|union) (\w+) definition", line)
            if mm:
                key = mm.group(2)
            elif re.search(r" (struct|union) definition", line) and begin and begin[0]:
                key = "@%s:%d:%d" % (norm_path(begin[0]), begin[1], begin[2])
                if key not in offsets:
                    key = None  # an anonymous member: its fields belong to the enclosing record
            else:
                key = None
            stack.append((depth, key))
            continue
        if node != "FieldDecl" or last is None or last[0] is None:
            continue
        if " implicit " in line:
            # the unnamed field of an anonymous struct / union member: its comment is on the line of the keyword
            mm = re.search(r"\(anonymous at (.+?):(\d+):(\d+)\)'", line)
            if not mm:
                continue
            field = "anon@%s:%s:%s" % (norm_path(mm.group(1)), mm.group(2), mm.group(3))
            last = (mm.group(1), int(mm.group(2)))
        else:
            mm = re.search(r"FieldDecl 0x\w+ [^']*? (\w+) '", line)  # (... col:N [referenced] name 'type')
            if not mm:
                continue
            field = mm.group(1)
        root = next((key for _, key in reversed(stack) if key), None)
        path, lno = last
        if only and norm_path(path) != only:
            continue
        if keep is not None and root not in keep:
            continue
        if (path, lno) in done_lines:  # "u8 r, g, b;": the comment is the offset of the first one
            continue
        done_lines.add((path, lno))
        text = source_line(path, lno)
        # the offset comment before the field's name as a whole word (a short name such as "c" can be a piece of
        # its own comment "/* 0x1C */")
        cm = LINT_COMMENT.search(re.split(r"(?<![\w])%s(?![\w])" % re.escape(field), text, maxsplit=1)[0])
        if not cm:
            continue
        where = "%s:%d" % (os.path.relpath(norm_path(path), REPO), lno)
        if root is None or root not in offsets or field not in offsets[root]:
            unchecked.append("%s: %s (no console layout of its structure)" % (where, field))
            continue
        name = root if not root.startswith("@") else "(unnamed at %s)" % where.rsplit(":", 1)[0]
        checked.setdefault(root, name)
        fields_checked.add("%s %s.%s" % (where, name, field))
        want = int(cm.group(1), 16)
        got = offsets[root][field]
        if want != got:
            label = field if not field.startswith("anon@") else "(anonymous member)"
            problems.append("%s: %s.%s: comment 0x%X, console layout 0x%X" % (where, name, label, want, got))
    return checked, problems, unchecked, None, fields_checked


def lint_units(all_files):
    """The translation units of the lint: [(source, only_file)]."""
    if not all_files:
        return [(os.path.join(TOOL, "layout_types.c"), None)]
    import tempfile
    os.makedirs(CACHE, exist_ok=True)
    fd, src = tempfile.mkstemp(prefix="all_headers_", suffix=".c", dir=CACHE)  # several lint runs may overlap
    os.close(fd)
    lines = ['#include "game.h"']
    for h in sorted(glob.glob(os.path.join(REPO, "include", "**", "*.h"), recursive=True)):
        lines.append('#include "%s"' % os.path.relpath(h, os.path.join(REPO, "include")).replace("\\", "/"))
    for h in sorted(glob.glob(os.path.join(REPO, "src", "game", "**", "*.h"), recursive=True)):
        rel = os.path.relpath(h, os.path.join(REPO, "src", "game")).replace("\\", "/")
        if rel != "game.h" and "/" in rel:
            lines.append('#include "%s"' % rel)
    with open(src, "w") as f:
        f.write("\n".join(lines) + "\n")
    units = [(src, None)]
    # every .c file of the game that defines a structure with offset comments (only its own structures)
    decl = re.compile(r"^\s*/\*\s*0x[0-9A-Fa-f]+\s*\*/\s*[A-Za-z_]")
    for c in sorted(glob.glob(os.path.join(REPO, "src", "game", "**", "*.c"), recursive=True)):
        with open(c, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if re.search(r"\b(struct|union)\b[^;{()]*\{", text) and any(decl.match(l) for l in text.splitlines()):
            units.append((c, c))
    return units


def lint(args):
    """Checks the /* 0x... */ offset comments of the structure fields against clang's console layout (32-bit
    big-endian PowerPC, the SDK's objects at their console sizes: FZGX_CONSOLE_LAYOUT). The comment of a field is
    its offset in the structure it is declared in."""
    from concurrent.futures import ThreadPoolExecutor
    if args.objects:
        return lint_objects(args)
    units = lint_units(args.all)
    try:
        with ThreadPoolExecutor(max_workers=max(1, min(len(units), os.cpu_count() or 4))) as pool:
            results = list(pool.map(lambda u: lint_tu(*u), units))
    finally:
        if args.all:
            os.remove(units[0][0])  # the generated translation unit of the headers
    checked, seen, problems, unchecked, fields = {}, set(), [], [], set()
    for chk, probs, unch, err, fchk in results:
        if err:
            print(err)
            return 2
        checked.update(chk)
        fields |= fchk
        for p in probs:
            if p not in seen:
                seen.add(p)
                problems.append(p)
        for u in unch:
            if u not in seen:
                seen.add(u)
                unchecked.append(u)
    for p in problems:
        print(p)
    if args.verbose:
        for u in unchecked:
            print("not checked: " + u)
    print("%d structure(s) with offset comments checked in %d translation unit(s), %d field(s); %d field(s) whose offset "
          "comment differs from the console layout%s" % (len(checked), len(units), len(fields), len(problems),
                                                         "; %d commented field(s) not checkable (--verbose)" %
                                                         len(unchecked) if unchecked else ""))
    return 1 if problems else 0


def lint_objects(args):
    """lint --objects: only the structures of the compared objects (OBJECTS) and the ones inside them."""
    src = os.path.join(TOOL, "layout_types.c")
    lay_text, ast_text, err = lint_clang(src)
    if err:
        print(err)
        return 2
    records = parse_records(lay_text)
    layout = Layout(records, parse_typedefs(ast_text), 4)
    keep = set()
    todo = [t for _, t in OBJECTS if t not in SCALAR]
    while todo:
        t = re.sub(r"(\[\d+\])+$", "", layout.resolve(todo.pop())).strip()
        t = re.sub(r"^(struct|union) ", "", t)
        if t in keep or t not in records:
            continue
        keep.add(t)
        for _, _, text in records[t]["entries"]:
            body = text.strip()
            typ = body.rpartition(" ")[0]
            if typ and "*" not in typ and "(anonymous" not in body:
                todo.append(typ)
    checked, problems, unchecked, err, fields = lint_tu(src, keep=keep)
    for p in problems:
        print(p)
    print("%d structure(s) of the compared objects checked, %d field(s); %d field(s) whose offset comment differs from "
          "the console layout" % (len(checked), len(fields), len(problems)))
    return 1 if problems else 0



def layouts(args):
    types = Types(force=True)
    for name, typ in OBJECTS:
        if typ in SCALAR:
            continue
        pairs = types.pairs(typ)
        nc = len(types.lay["console"].leaves_of_type(typ, "", 0))
        print("%-14s %-13s console 0x%04X native 0x%04X  %d compared leaves (%d in the console layout)" % (
            name, typ, types.lay["console"].type_size(typ), types.lay["native"].type_size(typ), len(pairs), nc))
    return 0


# fields that differ between two runs of the same race in another program, not in the game: the state before the
# race and times from the programs' clocks, the error code of controllers 2-4 (connected in our input scripts,
# not in every other run); the optional object progress: the save data's encryption key (made from the clock when
# the game data is saved, spline.c progress_encrypt). The recorded digests (tests/parity) leave them out.
HARNESS_IGNORE = (r"game_settings\[0\]\.(start_time|pause_time|draw_time|rank_order|car_pos)|"
                  r"pad_raw\[[123]\]\.err|progress\[0\]\.crypt_key")


def frame_digests(path, ignore=HARNESS_IGNORE):
    """Yields (race frame, digest) of a state log: SHA-256 (first 16 hex digits) over the console image of every
    compared object - each paired leaf's value written big-endian at its console offset into a zeroed element of the
    console size (pointers, padding, unpaired and ignored fields stay zero) - so a console-side log and ours give the
    same digests for the same state, whatever the byte order, pointer size and field names (a renamed field keeps its
    bytes).
    """
    types = Types()
    pattern = re.compile(ignore) if ignore else None
    plans = {}  # type -> [(index in the decoded values, console offset, struct code)] or None for a scalar
    for frame, _, objs, big, _ in read_log(path):
        h = hashlib.sha256()
        for name in sorted(objs):
            typ, _, elems = objs[name]
            dec = Decoder(types, typ, big)
            size = types.console_size(typ)
            for k, e in enumerate(elems):
                label = "%s[%d]" % (name, k)
                h.update(("%s=%d;" % (label, e is not None)).encode())
                if e is None:
                    continue
                key = (typ, label if pattern else "")
                if key not in plans:
                    plan = []
                    for idx, (path_, kind, co, cs, _, _) in enumerate(dec.pairs):
                        field = label + ("." + path_ if path_ else "")
                        if kind == "p" or (pattern and pattern.search(field)):
                            continue
                        plan.append((idx, co, cs, kind))
                    plans[key] = plan
                image = bytearray(size)
                values = dec.unpack(e)
                for idx, co, cs, kind in plans[key]:
                    v = values[idx]
                    if kind == "b":
                        image[co:co + cs] = v
                    else:
                        image[co:co + cs] = struct.pack(">" + CODES[(kind, cs)], v)
                h.update(bytes(image))
        yield frame, h.hexdigest()[:16]


def digest_ignore(args):
    """The fields a digest leaves out: the harness differences and --ignore REGEX (the fields of a recorded known
    difference, e.g. the random seeds: tests/parity/sweep.json "digest_ignore")."""
    return HARNESS_IGNORE + ("|" + args.ignore if args.ignore else "")


def digest(args):
    """digest LOG -o FILE [--ignore REGEX]: the per-frame digests of a state log ("<race frame> <digest>" lines)."""
    with open(args.output, "w", newline="\n") as f:
        f.write("# state digests (tools/test/state_log.py digest%s) of %s\n"
                % (" --ignore '%s'" % args.ignore if args.ignore else "", os.path.basename(args.log)))
        n = 0
        for frame, d in frame_digests(args.log, digest_ignore(args)):
            f.write("%d %s\n" % (frame, d))
            n += 1
    print("%d frames" % n)
    return 0


def digest_check(args):
    """digest-check LOG DIGESTS [--ignore REGEX]: the frames of LOG against recorded digests (the original's state;
    --ignore as the digests were recorded); exit code 1 and the first differing frames if they differ."""
    want = {}
    with open(args.digests) as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                frame, d = line.split()
                want[int(frame)] = d
    checked = 0
    bad = []
    for frame, d in frame_digests(args.log, digest_ignore(args)):
        if frame not in want:
            continue
        checked += 1
        if want[frame] != d:
            bad.append(frame)
    missing = len(want) - checked
    print("%d frames checked against %s: %d differ, %d missing" % (checked, os.path.basename(args.digests), len(bad),
                                                                   missing))
    if bad:
        print("first differing race frames: %s" % " ".join(str(x) for x in bad[:10]))
    return 1 if bad or missing else 0




def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("input")
    p.add_argument("script")
    p.add_argument("-o", "--output", required=True)
    p.add_argument("--end", type=int, help="end at this race frame instead of at the script's own !end")
    p = sub.add_parser("compare")
    p.add_argument("first")
    p.add_argument("second")
    p.add_argument("--frames", type=int, default=0)
    p.add_argument("--max", type=int, default=3, help="frames shown in detail")
    p.add_argument("--fields", type=int, default=40, help="fields shown per frame")
    p.add_argument("--summary", type=int, default=60)
    p.add_argument("--ignore")
    p.add_argument("--only")
    p.add_argument("--errors", type=int, default=0, help="list the N fields with the largest relative difference")
    p.add_argument("--threshold", type=float, default=1e-4, help="with --errors: smallest relative difference listed")
    p.add_argument("--floor", type=float, default=1.0, help="with --errors: magnitudes below this count as this")
    p = sub.add_parser("digest")
    p.add_argument("log")
    p.add_argument("-o", "--output", required=True)
    p.add_argument("--ignore", help="also leave out these fields (a regex on names like rand_seed[0])")
    p = sub.add_parser("digest-check")
    p.add_argument("log")
    p.add_argument("digests")
    p.add_argument("--ignore", help="the --ignore the digests were recorded with")
    p = sub.add_parser("show")
    p.add_argument("log")
    p.add_argument("--frame", type=int, required=True)
    p.add_argument("--obj")
    p.add_argument("--index", type=int)
    p.add_argument("--only")
    sub.add_parser("layouts")
    p = sub.add_parser("lint")
    p.add_argument("--all", action="store_true", help="every header of src/game, not only the compared types")
    p.add_argument("--objects", action="store_true", help="only the structures of the compared objects")
    p.add_argument("--verbose", action="store_true", help="also list the commented fields that cannot be checked")
    args = ap.parse_args(argv)
    return {"input": convert_input, "compare": compare, "show": show, "layouts": layouts, "lint": lint,
            "digest": digest, "digest-check": digest_check}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
