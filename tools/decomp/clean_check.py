#!/usr/bin/env python3
"""The clean-code rules of docs/CODING.md "Clean code", checked on the text of src/game.

  clean_check.py [--repo DIR] [--files LIST] [--allow CSV]      the listed files pass the rules (exit 0) or not (1)
  clean_check.py --report FILE                                  counts per file for every file of src/game (CSV)
  clean_check.py --ratchet BASELINE                             no file's counts went up against a --report baseline
  clean_check.py --summary [--work DIR]                         the numbers of docs/STATUS.md
  clean_check.py --self-test DIR                                every rule on a made-up tree written into DIR

--files: the files that must be clean (default tools/decomp/clean_files.txt, one path relative to the repository per
line, '#' starts a comment). --allow: names a clean file may still declare (default tools/decomp/clean_allow.csv:
name,kind,file,reason; the reason says why the name stays).

Rules for a listed file (the names it DECLARES: its structures' fields, its globals, functions, constants, enum
members, typedefs and variables; a use of another file's name counts against that file):
  unknown     no unk*, offset-named (s_str_6DB8, g_sel_8CA28) or value-named (FLAG_40000000) name, unless allowed;
              unused_<offset> (a field the game never touches) and pad_<offset> are fine
  value_name  no constant (#define or enum member) whose name ends in a number of any length that is its own value
              (CTGR_91 0x91, BAND_5 = BITMAP_ID(.., 0x5)), a zero-padded offset (ACT_SETUP_08), a numbered twin of
              another name of the file (FLAG_END_2 next to FLAG_END) or a member of a numbered set without a base
              name (DRAW_STATE_0 / DRAW_STATE_1 and no DRAW_STATE: the number counts the members instead of naming
              them), unless allowed; a lone number that is not the value (PLAYERS_4P) is fine
              (unknown also covers a name with a word flag<hex> / bit<n>: sound_race_flag10_update is named after a
              bit, not after what the bit means; FLAG2_ of a flags2 word, one digit, is fine)
  dtk         no disassembler name (fn_, lbl_) and no field_0x.. name in the code of the file (a comment may name
              the original's label)
  unk_type    no type (typedef name or structure, union or enum tag) declared with a CamelCase unknown name, a word
              followed by Unk and an offset (RecordUnk1C), unless allowed; the whole name must match (CarUnkAccel is a
              name); a use of another file's such type is counted as foreign_unknown, not as a problem (unk_ and
              *_unk_* type names are "unknown" already)
  vague       no function named by an offset or a kind number (_kind3, _cb_cc, _hook_c8, fade2), unless allowed
  comment_unk no unk_<hex> word in a comment unless a name of src/game or include is spelled so
  header      the file starts with a comment that is not an @orig marker
  uncommented a comment above every function definition (the @orig marker line does not count)
  sparse      a function of 60 lines or more has at least one comment line per 40 lines
Rules for all of src/game (listed or not):
  line_macro  no __LINE__ or __FILE__ outside game.h's GAME_ASSERT_LINE
  pending     no #include "pending.h" (the bring-up's header of functions not decompiled yet is gone)
--report writes for every file the counts of these rules plus "foreign_unknown" (unknown-style names it uses that
another file declares) and, in its last column "foreign_names", those names with their use counts (what other files
still owe it); --ratchet fails when a file's unknown, value_name, dtk, vague, comment_unk, header,
uncommented or sparse count is higher than in the baseline (a file not in the baseline is compared against zeros only
when listed; a rule the baseline has no column for is not compared: its ratchet starts with the next baseline).
All counts are heuristics on the text (comments and strings left out where it matters); the review judges the truth.
rob.c's pilot model sets (a new, narrow rule): s_rob_bones_{1000,500,100}_* (50 / 45 / 45 tables),
s_rob_parts_{1000,500,100}_* (45 each), s_rob_parts_{1000,500} and s_rob_part_num_{1000,500} (279 names) are not
unknown: the number is the game's own model-set suffix (file names "_1000" / "_500" / "_100" of display-list slots
2 / 3 / 4). Only while the chain holds (rob_model_sets: bones_N used only inside parts_N_* tables, parts_N_* only in
the slot-N table, the slot tables only in their slot's case, each suffix only in its slot, these counts); otherwise
all of them count as unknown again. --self-test checks the chain on the repository's rob.c and on a wrong copy.
A declaration that starts with an offset comment at column 0 ("/* 0x22800 */ static const s8 s_x[8] = {") is a
declaration of the file like any other.
"""
import argparse
import bisect
import collections
import csv
import os
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
RATCHET_KEYS = ("unknown", "value_name", "dtk", "vague", "comment_unk", "header", "uncommented", "sparse", "unk_type")

COMMENT_RE = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*', re.S)
IDENT_RE = re.compile(r"\b[A-Za-z_][A-Za-z0-9_]*\b")
HEXRUN_RE = re.compile(r"_(?:0x)?([0-9A-Fa-f]*[0-9][0-9A-Fa-f]*)(?=_|$)")
# words of hex letters and digits that are no offsets: types, byte orders, sizes
TYPE_TOKENS = {"f32", "f64", "s32", "u32", "s16", "u16", "u64", "s64", "be16", "be32", "be64", "le16", "le32", "b32",
               "64b", "1d", "2d", "3d", "4d"}
DTK_RE = re.compile(r"^(fn|lbl|jtbl|jumptable|func)_[0-9A-Fa-f_]+$|^lbl_\d+_(data|bss|rodata|sdata|sbss)_[0-9A-Fa-f]+$")
FIELD0X_RE = re.compile(r"^field_0x[0-9A-Fa-f]+$", re.I)
UNK_RE = re.compile(r"(^|_)unk($|_|[0-9A-Z])", re.I)
NUMBER_WORD_RE = re.compile(r"(?:^|_)(?:flag[0-9][0-9a-f]+|bit[0-9]+)(?:_|$)", re.I)  # flag10, FLAG31_X, s_bit3
FINE_RE = re.compile(r"^_?(unused|pad)_?(0x)?[0-9A-Fa-f]+$", re.I)  # unused_3BA, pad_14: named by the rules
VAGUE_RE = re.compile(r"(_kind\d+(_|$)|_cb_[0-9a-f]{2}(_|$)|_hook_[0-9a-f]{2,}(_|$)|(fade|page|mode|step|state)\d$)")
COMMENT_UNK_RE = re.compile(r"\bunk_[0-9A-Fa-f]+\b")
UNK_TYPE_RE = re.compile(r"^[A-Z][A-Za-z]*Unk[0-9A-Fa-f]+$")  # the whole name: RecordUnk1C, not CarUnkAccel
TYPE_TAG_RE = re.compile(r"\b(?:struct|union|enum)\s+([A-Za-z_]\w*)\s*\{")
CONST_DEF_RE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)(?![\w(])[ \t]*([^\n]*)$", re.M)
CONST_ENUM_RE = re.compile(r"^[ \t]*([A-Z_][A-Z0-9_]*)[ \t]*=[ \t]*([^,;\n]+)", re.M)
CONST_TAIL_RE = re.compile(r"_(?:0x)?([0-9A-Fa-f]*[0-9][0-9A-Fa-f]*)$")
FLOAT_RE = re.compile(r"0[xX][0-9A-Fa-f]*\.?[0-9A-Fa-f]*[pP][-+]?\d+[fFlL]?|\d*\.\d+(?:[eE][-+]?\d+)?[fF]?|"
                      r"\d+\.\d*(?:[eE][-+]?\d+)?[fF]?|\d+[eE][-+]?\d+[fF]?")
INT_RE = re.compile(r"\b(0[xX][0-9A-Fa-f]+|\d+)[uUlL]*\b")
KEYWORDS = set("""auto break case char const continue default do double else enum extern float for goto if inline int
long register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while
_Bool _Static_assert""".split())


def blank(text):
    """text with comments and string literals blanked to spaces (newlines kept, so lines and columns stay)."""
    def sub(m):
        s = m.group(0)
        if s[0] in "\"'":
            return s[0] + "".join("\n" if c == "\n" else " " for c in s[1:-1]) + s[-1]
        return "".join("\n" if c == "\n" else " " for c in s)
    return COMMENT_RE.sub(sub, text)


def comments_of(text):
    """The text of the comments (string literals left out)."""
    return "\n".join(m.group(0) for m in COMMENT_RE.finditer(text) if m.group(0)[0] not in "\"'")


def classify(ident):
    """The kind of an unknown-style name, or None for an ordinary one."""
    if DTK_RE.match(ident) or FIELD0X_RE.match(ident):
        return "dtk"
    if FINE_RE.match(ident):
        return None
    if UNK_RE.search(ident):
        return "unknown"
    if NUMBER_WORD_RE.search(ident):
        return "unknown"  # named after a bit's value or number (sound_race_flag10_update), not what it means
    runs = [r for r in HEXRUN_RE.findall(ident) if len(r) >= 3 and r.lower() not in TYPE_TOKENS]
    if runs:
        return "unknown"  # named by an offset, an address or its value
    return None


FUNC_DEF_RE = re.compile(
    r"^(?!(?:typedef|struct|union|enum|return|if|while|for|switch|else|do|extern)\b)"
    r"(?:(?:static|inline|const|unsigned|signed|struct|enum|volatile)\s+)*"
    r"[A-Za-z_][\w]*[\s\*]+([A-Za-z_]\w*)\s*\(([^;{]*(\{.*)?)$")


def find_functions(lines, blines):
    """[(name, first line index, body end index, commented above)] of the function definitions at column 0."""
    out = []
    n = len(lines)
    for i, sl in enumerate(blines):
        if not sl or sl[0] in " \t#}{/*":
            continue
        m = FUNC_DEF_RE.match(sl)
        if not m or m.group(1) in KEYWORDS:
            continue
        j, buf, ok = i, sl, False
        while j < n and j < i + 12:
            if "{" not in buf and ";" in buf.split(")")[-1]:
                break
            if "{" in buf and ")" in buf:
                ok = True
                break
            j += 1
            if j < n:
                buf += " " + blines[j]
        if not ok:
            continue
        # the body's end: the brace that closes the first '{' at or after the signature
        depth, end, started = 0, None, False
        for k in range(i, n):
            for ch in blines[k]:
                if ch == "{":
                    depth += 1
                    started = True
                elif ch == "}":
                    depth -= 1
                    if started and depth == 0:
                        end = k
                        break
            if end is not None:
                break
        if end is None:
            continue
        commented = False
        k = i - 1
        while k >= 0:
            t = lines[k].strip()
            if not t:
                break
            if t.startswith("/* @orig") and t.endswith("*/") and t.count("*/") == 1:
                k -= 1
                continue
            if t.startswith(("/*", "*", "//")) or t.endswith("*/"):
                if re.sub(r"[/\*\-=\s]", "", t) and "clang-format" not in t:
                    commented = True
                k -= 1
                continue
            if t.startswith("#"):
                k -= 1
                continue
            break
        out.append((m.group(1), i, end, commented))
    return out


def has_header(lines):
    for t in lines[:6]:
        t = t.strip()
        if not t or t.startswith("/* clang-format"):
            continue
        if t in ("/*", "/**"):
            return True
        if t.startswith(("/*", "//")):
            return bool(re.sub(r"[/\*\-=\s]", "", t)) and "@orig" not in t
        return False
    return False


DECL_LINE = re.compile(r"^\s+(?:(?:const|volatile|struct|union|enum|unsigned|signed|static)\s+)*[A-Za-z_]\w*"
                       r"(?:\s*\*+\s*|\s+)([^;=(){}]+?)\s*(?:=[^;]*)?;")
ENUM_MEMBER = re.compile(r"^\s*([A-Za-z_]\w*)\s*(?:=[^,]*)?,?\s*$")


def value_named_constants(text, declared):
    """[(name, line, why)] of the constants of value_name: a trailing number that is the constant's own value, a
    zero-padded offset, or the number of a twin of another declared name."""
    out = []
    for rx in (CONST_DEF_RE, CONST_ENUM_RE):
        for m in rx.finditer(text):
            name, value = m.group(1), blank(m.group(2))
            tail = CONST_TAIL_RE.search(name)
            if not tail or tail.group(1).lower() in TYPE_TOKENS:
                continue
            run = tail.group(1)
            want = {int(run, 16)} | ({int(run, 10)} if run.isdigit() else set())
            lits = {int(x, 16) if x[:2].lower() == "0x" else int(x, 10)
                    for x in INT_RE.findall(FLOAT_RE.sub(" ", value))}
            why = None
            if want & lits:
                why = "its own value"
            elif len(run) >= 2 and run[0] == "0":
                why = "a zero-padded offset"
            elif name[:tail.start()] in declared:
                why = "a numbered twin of " + name[:tail.start()]
            if why:
                out.append((name, text.count("\n", 0, m.start()) + 1, why))
    # a numbered set without a base name: two or more constants STEM_0, STEM_1 ... and no STEM (the number counts
    # the members instead of naming them: BG_BIG_OBJ_DRAW_STATE_0 / _1)
    sets = collections.defaultdict(list)
    for rx in (CONST_DEF_RE, CONST_ENUM_RE):
        for m in rx.finditer(text):
            sm = re.match(r"^(\w+?)_(\d+)$", m.group(1))
            if sm:
                sets[sm.group(1)].append((m.group(1), text.count("\n", 0, m.start()) + 1))
    flagged = {o[0] for o in out}
    for stem, members in sets.items():
        if len({n for n, _ in members}) >= 2 and stem not in declared:
            for name, line in members:
                if name not in flagged:
                    flagged.add(name)
                    out.append((name, line, "a numbered set without a base name (%s_<n>)" % stem))
    return out


def declared_names(text, btext):
    """Names this file declares: #defines, enum members, fields and variables, file-scope objects and functions,
    typedef names."""
    names = set(re.findall(r"^\s*#\s*define\s+([A-Za-z_]\w*)", text, re.M))
    blines = btext.splitlines()
    tlines = text.splitlines()
    in_enum = 0
    for k, line in enumerate(blines):
        if k < len(tlines) and tlines[k][:2] == "/*" and line.strip():
            # a declaration after an offset comment at column 0 ("/* 0x22800 */ static const s8 s_x[8] = {"):
            # the comment is blanked to spaces, so the line is read from its first character after it
            line = line.lstrip()
        if re.search(r"\benum\b[^;{()]*\{", line):
            in_enum = 1
            continue
        if in_enum:
            if "}" in line:
                in_enum = 0
                m = re.match(r"^\s*}\s*([A-Za-z_]\w*)\s*;", line)
                if m:
                    names.add(m.group(1))
                continue
            for part in line.split(","):
                m = ENUM_MEMBER.match(part + ",") if part.strip() else None
                if m:
                    names.add(m.group(1))
            continue
        m = DECL_LINE.match(line)
        if m:
            for d in m.group(1).split(","):
                dm = re.match(r"^\s*\**\s*(?:const\s+)?([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*(?::\s*\w+)?\s*$", d)
                if dm:
                    names.add(dm.group(1))
        m = re.match(r"^\s*}\s*([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*[;=]", line)
        if m:
            names.add(m.group(1))  # "} Name;" of a typedef, "} s_tables = {"
        if line and line[0] not in " \t#{}":
            head = line.split("=")[0] + ("=" if "=" in line else "")
            for mm in re.finditer(r"\(\s*\*\s*(?:const\s+)?([A-Za-z_]\w*)\s*[\[)]", head):
                names.add(mm.group(1))
            mm = re.match(r"^(?:extern\s+|static\s+|typedef\s+)?[^;(]*?\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*(?:=|;|,)",
                          head)
            if mm and mm.group(1) not in KEYWORDS:
                names.add(mm.group(1))
            mm = re.match(r"^[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(", line)
            if mm and not line.startswith(("typedef", "return")) and mm.group(1) not in KEYWORDS:
                names.add(mm.group(1))  # a function's definition or prototype
    return names


# The pilot model sets of rob.c (a new, narrow rule; docs/CODING.md "Clean code"): the number in these static tables'
# names is the game's own model-set suffix, not an offset. rob.c picks the parts of display-list slot 2 from
# s_rob_parts_1000, slot 3 from s_rob_parts_500 and slot 4 from g_pilot_parts (the _100 set), and builds the model
# file names of slots 2 / 3 / 4 with the suffixes "_1000" / "_500" / "_100". The rule holds only when this chain does:
# every s_rob_bones_<N>_* table is used only inside s_rob_parts_<N>_* tables, every s_rob_parts_<N>_* table only
# inside its slot's table, the slot tables only in their slot's case, and the families have exactly these counts.
ROB_FILE = "src/game/main/rob.c"
ROB_SETS = ("1000", "500", "100")
ROB_SLOT = {"1000": 2, "500": 3, "100": 4}
ROB_SLOT_TABLE = {"1000": "s_rob_parts_1000", "500": "s_rob_parts_500", "100": "g_pilot_parts"}
ROB_FAMILY_COUNTS = {"bones_1000": 50, "bones_500": 45, "bones_100": 45, "parts_1000": 45, "parts_500": 45,
                     "parts_100": 45, "tables": 4}
ROB_TABLES = ("s_rob_parts_1000", "s_rob_part_num_1000", "s_rob_parts_500", "s_rob_part_num_500")
ROB_NAME_RE = re.compile(r"\bs_rob_(bones|parts)_(1000|500|100)_\w+|\bs_rob_(?:parts|part_num)_(?:1000|500)\b")


def rob_model_sets(text, btext):
    """(the model-set names of rob.c the rule accepts, [chain errors]); no names when the chain does not hold."""
    errors = []
    names = set(m.group(0) for m in ROB_NAME_RE.finditer(btext))
    ctext = COMMENT_RE.sub(lambda m: m.group(0) if m.group(0)[0] in "\"'" else
                           "".join("\n" if c == "\n" else " " for c in m.group(0)), text)  # comments blanked
    # file-scope initializers: name -> (start, end) offsets of its "{ ... }"
    inits = {}
    for m in re.finditer(r"^[^\n]*?\b([A-Za-z_]\w*)\s*\[[^\]\n]*\]\s*=\s*\{", btext, re.M):
        depth, j = 0, m.end() - 1
        while j < len(btext):
            if btext[j] == "{":
                depth += 1
            elif btext[j] == "}":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        inits[m.group(1)] = (m.end() - 1, j)

    def inside(pos):
        return [n for n, (a, b) in inits.items() if a <= pos <= b]

    def case_before(pos):
        cm = None
        for cm in re.finditer(r"\bcase\s+(\d+)\s*:", btext[:pos]):
            pass
        return int(cm.group(1)) if cm else None
    fam = collections.Counter()
    for n in names:
        m = re.match(r"s_rob_(bones|parts)_(1000|500|100)_", n)
        fam["%s_%s" % m.groups() if m else "tables"] += 1
    for k, want in ROB_FAMILY_COUNTS.items():
        if fam[k] != want:
            errors.append("%s: %d tables, the rule names %d" % (k, fam[k], want))
    for n in sorted(names):
        m = re.match(r"s_rob_(bones|parts)_(1000|500|100)_", n)
        for r in re.finditer(r"\b%s\b" % re.escape(n), btext):
            if n in inits and inits[n][0] > r.start() and btext.rfind("\n", 0, r.start()) == \
                    btext.rfind("\n", 0, inits[n][0]):
                continue  # the definition itself
            holders = inside(r.start())
            line = btext.count("\n", 0, r.start()) + 1
            if m and m.group(1) == "bones":
                if not holders or not all(o.startswith("s_rob_parts_%s_" % m.group(2)) for o in holders):
                    errors.append("rob.c:%d: %s used outside the s_rob_parts_%s_* tables" % (line, n, m.group(2)))
            elif m:
                if holders != [ROB_SLOT_TABLE[m.group(2)]]:
                    errors.append("rob.c:%d: %s used outside %s" % (line, n, ROB_SLOT_TABLE[m.group(2)]))
            else:
                setn = n.rsplit("_", 1)[1]
                if holders or case_before(r.start()) != ROB_SLOT[setn]:
                    errors.append("rob.c:%d: %s used outside the slot %d case" % (line, n, ROB_SLOT[setn]))
    for setn in ROB_SETS:
        tab = ROB_SLOT_TABLE[setn]
        if tab not in inits:
            errors.append("the slot table %s is not defined in rob.c" % tab)
        refs = [r.start() for r in re.finditer(r"\b%s\s*\[" % tab, btext) if not inside(r.start())
                and not (tab in inits and r.start() < inits[tab][0] and btext.find("\n", r.start()) > inits[tab][0])]
        if not refs or any(case_before(x) != ROB_SLOT[setn] for x in refs):
            errors.append("%s is not (only) the parts of slot %d" % (tab, ROB_SLOT[setn]))
        for x in re.finditer(r'"_%s"' % setn, ctext):
            # a suffix is the one of its slot: in a "case <slot>:" (strcat) or as element <slot> of a row "{...}"
            row_open = ctext.rfind("{", 0, x.start())
            in_row = row_open > ctext.rfind("}", 0, x.start()) and ctext.rfind(";", 0, x.start()) < row_open
            where = (ctext[row_open + 1:x.start()].count(",") if in_row else case_before(x.start()))
            if where != ROB_SLOT[setn]:
                errors.append('rob.c:%d: the file name suffix "_%s" is not the one of slot %d' % (
                    ctext.count("\n", 0, x.start()) + 1, setn, ROB_SLOT[setn]))
        if not re.search(r'"_%s"' % setn, ctext):
            errors.append('rob.c has no file name suffix "_%s"' % setn)
    return (set() if errors else names), errors


def load_allow(path):
    allow = collections.defaultdict(set)  # name -> files ("" = any)
    if path and path.exists():
        for r in csv.DictReader(open(path, encoding="utf-8")):
            if r.get("name"):
                allow[r["name"].strip()].add((r.get("file") or "").strip())
    return allow


def allowed(allow, name, rel):
    files = allow.get(name)
    return bool(files) and ("" in files or rel in files)


def check_file(path, rel, allow, all_names):
    """Counts and problems of one file: ({rule: count}, [(rule, line, text)], foreign unknown names)."""
    text = path.read_text(encoding="utf-8", errors="replace")
    btext = blank(text)
    lines, blines = text.splitlines(), btext.splitlines()
    while len(blines) < len(lines):
        blines.append("")
    probs = []
    declared = declared_names(text, btext)
    used = collections.Counter(IDENT_RE.findall(btext))
    first_line = {}
    for k, l in enumerate(blines):
        for ident in IDENT_RE.findall(l):
            first_line.setdefault(ident, k + 1)
    foreign = 0
    foreign_names = []
    tags = set(TYPE_TAG_RE.findall(btext))
    rob_names = rob_model_sets(text, btext)[0] if rel == ROB_FILE else set()
    for ident in sorted(used):
        kind = classify(ident)
        if not kind:
            if UNK_TYPE_RE.match(ident):
                if ident in declared or ident in tags:
                    if not allowed(allow, ident, rel):
                        probs.append(("unk_type", first_line.get(ident, 0), ident))
                else:
                    foreign += 1
                    foreign_names.append("%s(%d)" % (ident, used[ident]))
            continue
        if kind == "dtk":
            probs.append(("dtk", first_line.get(ident, 0), ident))
        elif ident in declared:
            if not allowed(allow, ident, rel) and ident not in rob_names:
                probs.append(("unknown", first_line.get(ident, 0), ident))
        else:
            foreign += 1
            foreign_names.append("%s(%d)" % (ident, used[ident]))
    seen = set()
    for name, line, why in value_named_constants(text, declared):
        if name in seen or classify(name) or allowed(allow, name, rel):
            continue  # a name classify sees is counted as unknown already
        seen.add(name)
        probs.append(("value_name", line, "%s (%s)" % (name, why)))
    funcs = find_functions(lines, blines)
    for name, start, end, commented in funcs:
        if VAGUE_RE.search(name) and not allowed(allow, name, rel):
            probs.append(("vague", start + 1, name))
        if not commented:
            probs.append(("uncommented", start + 1, name))
        length = end - start + 1
        if length >= 60:
            # lines that hold a comment (their text differs once comments are blanked; a string literal's line
            # differs too, so only lines whose blanked text lost a "/*" or "//" count)
            ncomment = sum(1 for k in range(start + 1, end + 1)
                           if ("/*" in lines[k] or "//" in lines[k] or lines[k].lstrip().startswith("*"))
                           and blines[k] != lines[k])
            if ncomment < length // 40:
                probs.append(("sparse", start + 1, "%s (%d lines, %d comment lines)" % (name, length, ncomment)))
    line_starts = [0] + [k + 1 for k, ch in enumerate(text) if ch == "\n"]
    for c in COMMENT_RE.finditer(text):
        if c.group(0)[0] in "\"'":
            continue
        for m in COMMENT_UNK_RE.finditer(c.group(0)):
            if m.group(0) not in all_names:
                probs.append(("comment_unk", bisect.bisect_right(line_starts, c.start() + m.start()), m.group(0)))
    if not has_header(lines):
        probs.append(("header", 1, "no header comment"))
    counts = collections.Counter(p[0] for p in probs)
    counts["functions"] = len(funcs)
    counts["foreign_unknown"] = foreign
    counts["foreign_names"] = " ".join(foreign_names)
    return counts, probs


def global_rules(repo):
    """Problems of the rules for all of src/game: [(rule, file, line, text)]."""
    game = repo / "src" / "game"
    out = []
    for p in sorted(game.rglob("*")):
        if p.suffix not in (".c", ".h", ".inc"):
            continue
        rel = p.relative_to(repo).as_posix()
        text = p.read_text(encoding="utf-8", errors="replace")
        btext = blank(text)
        raw_lines = text.splitlines()
        for k, line in enumerate(btext.splitlines()):
            for m in re.finditer(r"\b(__LINE__|__FILE__)\b", line):
                if rel == "src/game/game.h" and m.group(1) == "__FILE__" and "OSPanic(__FILE__, (line), msg)" in line:
                    continue  # GAME_ASSERT_LINE: the one allowed use
                out.append(("line_macro", rel, k + 1, m.group(1)))
            if re.match(r'^\s*#\s*include\s+"pending\.h"', raw_lines[k] if k < len(raw_lines) else ""):
                out.append(("pending", rel, k + 1, '#include "pending.h"'))
    return out


def game_files(repo):
    game = repo / "src" / "game"
    return sorted(p for p in game.rglob("*") if p.suffix in (".c", ".h", ".inc"))


def all_declared(repo):
    names = set()
    for p in game_files(repo) + sorted((repo / "include").rglob("*.h")):
        text = p.read_text(encoding="utf-8", errors="replace")
        names |= set(IDENT_RE.findall(blank(text)))
    return names


def read_list(path):
    if not path.exists():
        return []
    out = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.split("#")[0].strip()
        if line:
            out.append(line)
    return out


def report(repo, allow, out_path):
    names = all_declared(repo)
    keys = ("functions", "foreign_unknown") + RATCHET_KEYS + ("foreign_names",)
    rows = []
    for p in game_files(repo):
        rel = p.relative_to(repo).as_posix()
        counts, _ = check_file(p, rel, allow, names)
        rows.append([rel] + [counts.get(k, 0) for k in keys])
    with open(out_path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(("file",) + keys)
        w.writerows(rows)
    print("clean_check: report of %d files -> %s" % (len(rows), out_path))
    return 0


def ratchet(repo, allow, baseline, listed):
    base = {}
    with open(baseline, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            base[r["file"]] = r
    names = all_declared(repo)
    worse = []
    for p in game_files(repo):
        rel = p.relative_to(repo).as_posix()
        counts, _ = check_file(p, rel, allow, names)
        b = base.get(rel)
        if b is None and rel not in listed:
            continue
        for k in RATCHET_KEYS:
            if b and k not in b:
                continue  # a rule newer than the baseline
            was = int(b[k]) if b else 0
            if counts.get(k, 0) > was:
                worse.append("%s: %s %d -> %d" % (rel, k, was, counts.get(k, 0)))
    for w in worse:
        print("RATCHET " + w)
    print("clean_check --ratchet: %d count(s) went up against %s" % (len(worse), os.path.basename(baseline)))
    return 1 if worse else 0


def summary(repo, listed, allow, work):
    names = all_declared(repo)
    files = game_files(repo)
    clean = []
    for rel in listed:
        p = repo / rel
        if p.exists() and not check_file(p, rel, allow, names)[1]:
            clean.append(rel)
    orig = re.compile(r"/\* @orig (\w+) 0x([0-9A-Fa-f]+) \*/")
    marks = set()
    for rel in clean:
        if rel.endswith(".c"):
            text = (repo / rel).read_text("utf-8", "replace")
            marks |= {(m.group(1), int(m.group(2), 16)) for m in orig.finditer(text)}
    total = 0
    prog = repo / "docs" / "progress.csv"
    if prog.exists():
        for r in csv.reader(open(prog, encoding="utf-8")):
            if r and r[0] == "total":
                total = int(r[1])
    funcs = len(marks)
    unit = "@orig markers"
    if not work:
        # without the function database: the markers against all markers of src/game (not against the function
        # total of progress.csv, a different count)
        every = set()
        for p in files:
            if p.suffix == ".c":
                every |= {(m.group(1), int(m.group(2), 16)) for m in orig.finditer(p.read_text("utf-8", "replace"))}
        total = len(every)
    if work:
        starts = set()
        for r in csv.DictReader(open(Path(work) / "funcdb.csv", encoding="utf-8")):
            if r.get("class") == "game":
                starts.add((r["module"], int(r["address"], 16)))
        funcs = len(marks & starts)
        unit = "game functions"
    print("clean: %d of %d files of src/game, %d of %d %s" % (len(clean), len(files), funcs, total, unit))
    return 0


def check_listed(repo, listed, allow):
    names = all_declared(repo)
    bad = 0
    for rel in listed:
        p = repo / rel
        if not p.exists():
            print("%s: listed but missing" % rel)
            bad += 1
            continue
        _, probs = check_file(p, rel, allow, names)
        for rule, line, what in probs:
            print("%s:%d: %s: %s" % (rel, line, rule, what))
        bad += 1 if probs else 0
    glob_probs = global_rules(repo)
    for rule, rel, line, what in glob_probs:
        print("%s:%d: %s: %s" % (rel, line, rule, what))
    print("clean_check: %d listed file(s), %d with problems; %d problem(s) of the rules for all of src/game" % (
        len(listed), bad, len(glob_probs)))
    return 1 if bad or glob_probs else 0


# ---------------------------------------------------------------------------------------------------------------------
# self-test: a made-up tree, each rule broken once

SELF_FILES = {
    "src/game/game.h": (
        "/* game.h: the self-test's common header. */\n"
        "#define GAME_ASSERT_LINE(cond, line, msg) \\\n"
        "    do { if (!(cond)) OSPanic(__FILE__, (line), msg); } while (0)\n"),
    "src/game/mod/clean.c": (
        "/* clean.c: a file that follows every rule. */\n"
        "#include \"game.h\"\n"
        "\n"
        "/* A counter of the frames (pad_04 and unused_08 are fine names). */\n"
        "typedef struct Counter {\n"
        "    /* 0x00 */ int frames;\n"
        "    /* 0x04 */ int pad_04;\n"
        "    /* 0x08 */ int unused_08;\n"
        "    /* 0x0C */ int unk_0C; /* allowed by the list */\n"
        "} Counter;\n"
        "\n"
        "/* Another file's record (a use of an unknown type name: counted as foreign, not a problem). */\n"
        "extern struct OtherUnk40* g_counter_other;\n"
        "\n"
        "/* Counts one frame; mentions Other.unk_40, a name that exists. */\n"
        "/* @orig main 0x80001000 */\n"
        "void counter_step(Counter* c) {\n"
        "    c->frames++;\n"
        "}\n"),
    "src/game/mod/other.h": (
        "/* other.h: declares a structure with an unknown field (not listed, so not checked). */\n"
        "typedef struct Other {\n"
        "    /* 0x40 */ int unk_40;\n"
        "} Other;\n"),
    "src/game/mod/dirty.c": (
        "#include \"game.h\"\n"                                                  # header (line 1)
        "#include \"other.h\"\n"
        "int g_menu_unk_8E51D;\n"                                                # unknown (line 3)
        "#define FLAG_40000000 0x40000000u\n"                                    # unknown (line 4)
        "/* a hook named by its offset */\n"
        "void menu_race_hook_c8(void) {\n"                                       # vague (line 6)
        "    fn_80001234();\n"                                                   # dtk (line 7)
        "}\n"
        "void menu_quiet(Other* o) {\n"                                          # uncommented (line 9)
        "    o->unk_40 = 1; /* uses another file's unknown field: counted, no problem */\n"
        "}\n"
        "/* unk_77 is not a name anywhere */\n"                                  # comment_unk (line 12)
        "/* A long function without part comments. */\n"
        "void menu_long(void) {\n"                                               # sparse (line 14)
        + "    g_menu_unk_8E51D++;\n" * 80 +
        "}\n"
        "int menu_line(void) { return __LINE__; }\n"                            # line_macro (line 96, all files)
        "#include \"pending.h\"\n"),                                             # pending (line 97, all files)
    "src/game/mod/consts.h": (
        "/* consts.h: constants named by their value, an offset or a twin's number, and fine ones. */\n"
        "#define MENU_CTGR_91 0x91\n"                                            # value_name (line 2)
        "#define MENU_ACT_SETUP_08 24\n"                                         # value_name (line 3)
        "#define MENU_FLAG_END 0x20u\n"
        "#define MENU_FLAG_END_2 0x10u /* ends it too */\n"                      # value_name (line 5)
        "#define MENU_BAND_5 BITMAP_ID(MENU_CTGR_91, 0x5)\n"                     # value_name (line 6)
        "#define MENU_PLAYERS_4P 4\n"
        "#define MENU_PIO2_1 0x1.921FB54p+0\n"
        "#define MENU_SLOTS 3\n"
        "enum { MENU_KIND_NONE = 0,\n"
        "       MENU_KIND_3 = 3 };\n"                                            # value_name (line 11)
        "typedef struct MenuUnk1C {\n"                                          # unk_type (line 12)
        "    int count;\n"
        "} MenuUnk1C;\n"
        "typedef struct MenuUnkAccel {\n"                                       # a name: Accel is no offset
        "    int count;\n"
        "} MenuUnkAccel;\n"
        "#define MENU_DRAW_STATE_0 0x02000000u\n"                                # value_name (line 18): a set
        "#define MENU_DRAW_STATE_1 0x04000000u\n"                                # value_name (line 19): no base
        "#define MENU_FLAG2_DIRT 0x4u /* a bit of the flags2 word: fine */\n"
        "extern int menu_flag10_timer;\n"                                       # unknown (line 21): flag10
        "void menu_bit3_set(void);\n"                                           # unknown (line 22): bit3
        "#define MENU_STREAM 2\n"
        "#define MENU_STREAM_0 0\n"                                              # value_name (line 24): own value
        "#define MENU_STREAM_1 0x10\n"),                                         # value_name (line 25): a twin
    "src/game/mod/offsets.c": (
        "/* offsets.c: declarations that start with an offset comment at column 0 (the original's data offsets). */\n"
        "/* 0x22800 */ static const signed char s_menu_table_22800[8] = {\n"     # unknown (line 2)
        "    1, 2, 3, 4, 5, 6, 7, 8,\n"
        "};\n"
        "/* 0x22808 */ int g_menu_unk_22808;\n"                                   # unknown (line 5)
        "/* 0x2280C */ static int s_menu_count;\n"
        "/* Reads the table. */\n"
        "int menu_table_read(int i) { return s_menu_table_22800[i] + g_menu_unk_22808 + s_menu_count; }\n"),
}
SELF_EXPECT = {("header", "src/game/mod/dirty.c", 1), ("unknown", "src/game/mod/dirty.c", 3),
               ("unknown", "src/game/mod/dirty.c", 4), ("vague", "src/game/mod/dirty.c", 6),
               ("dtk", "src/game/mod/dirty.c", 7), ("uncommented", "src/game/mod/dirty.c", 9),
               ("comment_unk", "src/game/mod/dirty.c", 12), ("sparse", "src/game/mod/dirty.c", 14),
               ("uncommented", "src/game/mod/dirty.c", 96), ("line_macro", "src/game/mod/dirty.c", 96),
               ("pending", "src/game/mod/dirty.c", 97), ("value_name", "src/game/mod/consts.h", 2),
               ("value_name", "src/game/mod/consts.h", 3), ("value_name", "src/game/mod/consts.h", 5),
               ("value_name", "src/game/mod/consts.h", 6), ("value_name", "src/game/mod/consts.h", 11),
               ("unk_type", "src/game/mod/consts.h", 12), ("unknown", "src/game/mod/offsets.c", 2),
               ("unknown", "src/game/mod/offsets.c", 5), ("value_name", "src/game/mod/consts.h", 18),
               ("value_name", "src/game/mod/consts.h", 19), ("unknown", "src/game/mod/consts.h", 21),
               ("unknown", "src/game/mod/consts.h", 22), ("value_name", "src/game/mod/consts.h", 24),
               ("value_name", "src/game/mod/consts.h", 25)}


def self_test(folder):
    root = Path(folder)
    for rel, text in SELF_FILES.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8", newline="\n")
    (root / "tools" / "decomp").mkdir(parents=True, exist_ok=True)
    allow_path = root / "tools" / "decomp" / "clean_allow.csv"
    allow_path.write_text("name,kind,file,reason\nunk_0C,field,src/game/mod/clean.c,the self-test's allowed name\n",
                          encoding="utf-8")
    allow = load_allow(allow_path)
    names = all_declared(root)
    got = set()
    for rel in ("src/game/mod/clean.c", "src/game/mod/dirty.c", "src/game/mod/consts.h", "src/game/mod/offsets.c"):
        counts, probs = check_file(root / rel, rel, allow, names)
        got |= {(rule, rel, line) for rule, line, _ in probs}
        if rel.endswith("dirty.c") and counts.get("foreign_unknown") != 1:
            print("self-test: foreign_unknown of dirty.c %s (want 1: Other.unk_40)" % counts.get("foreign_unknown"))
            got.add(("foreign", rel, 0))
    glob_probs = global_rules(root)
    got |= {(rule, rel, line) for rule, rel, line, _ in glob_probs}
    ok = True
    for e in sorted(SELF_EXPECT - got):
        print("self-test: MISSING %s %s:%d" % e)
        ok = False
    for e in sorted(got - SELF_EXPECT):
        print("self-test: UNEXPECTED %s %s:%d" % e)
        ok = False
    # rob.c's model-set rule: the chain holds on the repository's rob.c (279 names) and fails on a wrong copy
    rob_path = REPO / ROB_FILE
    if rob_path.exists():
        rt = rob_path.read_text(encoding="utf-8", errors="replace")
        rnames, rerr = rob_model_sets(rt, blank(rt))
        wm = re.search(r"(s_rob_parts_1000_\w+\[\d+\] = \{[^;]*?)s_rob_bones_1000_", rt)
        wt = rt[:wm.end() - len("1000_")] + "500_" + rt[wm.end():] if wm else rt  # a bones_500 table in a parts_1000
        wnames, werr = rob_model_sets(wt, blank(wt))
        if len(rnames) != 279 or rerr:
            print("self-test: rob.c model sets: %d names (want 279), chain errors: %s" % (len(rnames), rerr[:5]))
            ok = False
        if wnames or not any("used outside the s_rob_parts_500_* tables" in e for e in werr):
            print("self-test: the wrong rob.c copy was not caught: %d names, %s" % (len(wnames), werr[:3]))
            ok = False
    else:
        print("self-test: %s not found" % rob_path)
        ok = False
    # the ratchet: a baseline of the tree, then one more uncommented function
    base = root / "baseline.csv"
    sys.stdout, old = open(os.devnull, "w"), sys.stdout
    try:
        report(root, allow, base)
        same = ratchet(root, allow, base, set())
        with open(root / "src/game/mod/dirty.c", "a", encoding="utf-8", newline="\n") as f:
            f.write("void menu_more(void) {\n}\n")
        worse = ratchet(root, allow, base, set())
    finally:
        sys.stdout.close()
        sys.stdout = old
    if same != 0 or worse != 1:
        print("self-test: ratchet %d/%d (want 0 for the same tree, 1 after one more uncommented function)" % (same,
                                                                                                          worse))
        ok = False
    print("clean_check self-test: %d rule hits expected, %d found; ratchet %s: %s" % (
        len(SELF_EXPECT), len(got & SELF_EXPECT), "ok" if same == 0 and worse == 1 else "FAILED",
        "PASS" if ok else "FAILED"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=str(REPO))
    ap.add_argument("--files")
    ap.add_argument("--allow")
    ap.add_argument("--report")
    ap.add_argument("--ratchet")
    ap.add_argument("--summary", action="store_true")
    ap.add_argument("--work", help="with --summary: the work folder (funcdb.csv) to count game functions")
    ap.add_argument("--self-test", metavar="DIR")
    args = ap.parse_args()
    if args.self_test:
        return self_test(args.self_test)
    repo = Path(args.repo)
    allow = load_allow(Path(args.allow) if args.allow else repo / "tools" / "decomp" / "clean_allow.csv")
    listed = read_list(Path(args.files) if args.files else repo / "tools" / "decomp" / "clean_files.txt")
    if args.report:
        return report(repo, allow, args.report)
    if args.ratchet:
        return ratchet(repo, allow, args.ratchet, set(listed))
    if args.summary:
        return summary(repo, listed, allow, args.work)
    return check_listed(repo, listed, allow)


if __name__ == "__main__":
    sys.exit(main())
