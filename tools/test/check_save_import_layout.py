#!/usr/bin/env python3
"""The save import's field tables against the console's layout (ctest save_import_layout, 0.10.0).

    python -I tools/test/check_save_import_layout.py <save_import_tool>       the check, then its self-test
    python -I tools/test/check_save_import_layout.py <save_import_tool> --table-only   the check alone

The converter (src/app/save_import.c) swaps the multi-byte values of a console save by tables; `<tool> table` prints
them, one line per value: "<structure> 0x<offset> <size>". clang's layout of the structures for the console (32-bit
big-endian PowerPC, tools/test/state_log.py lint_args; the types of tools/test/save_import_layout_types.c) gives every
scalar of 2, 4 or 8 bytes (array elements expanded, every member of a union) of the game data (MemcardSaveData), one
custom machine of the garage (CustomMachine) and a ghost (MemcardGhostData). Each must be in the table, and the table
must hold nothing else. Rules:
- a byte covered by a 2, 4 or 8-byte scalar of any union member is swapped as that scalar; two such scalars that
  overlap without being the same (offset and size) are an error;
- the game data's progress is declared as bytes (MemcardSaveData.progress, u8[0x5360]) and is a GameProgress: its
  layout is laid over the game data at the progress' offset (its table lines too);
- a ghost's stream is declared as bytes (MemcardGhostData.stream) and holds 1000 GhostFrames (ghost.c reads it so):
  laid over the stream the same way;
- MemcardSaveHeader.save_time is declared u16[2] and is one u32 (the game reads and writes it so);
- the game data's bytes from 0x59E0 on (msg_shown) are no part of the file.
The self-test then leaves one line of each structure out of the table (GameProgress: the interview flags) and requires
the check to fail and to name that field. Prints "save_import_layout: ok (...)" or what is wrong (exit code 1).
Needs clang (FZGX_CLANG, else the PATH).
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import state_log  # noqa: E402

TYPES = os.path.join(HERE, "save_import_layout_types.c")
GAME_FILE_END = 0x59E0       # MemcardSaveData without msg_shown
GHOST_FRAMES = 1000
STRUCTS = ("MemcardSaveData", "CustomMachine", "MemcardGhostData")


class AllMembers(state_log.Layout):
    """Leaves of a record with every member of a union (state_log.Layout keeps only the largest)."""

    def walk(self, entries, start, depth, is_union):
        out = []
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
            if ":" in off_text:  # a bit-field: none in these structures
                raise SystemExit("save_import_layout: a bit-field in the save structures: " + body)
            off = int(off_text)
            anon = re.match(r"^(struct|union) .*\(anonymous", body) and (
                body.endswith(")") or "(anonymous" in body.split(" ")[-1])
            if anon:
                out += self.walk(entries, i + 1, depth + 1, body.startswith("union"))
            else:
                typ, _, fname = body.rpartition(" ")
                if typ.startswith(("struct ", "union ")) and "[" not in typ and "*" not in typ and j > i + 1:
                    sub = self.walk(entries, i + 1, depth + 1, typ.startswith("union"))
                    out += [((fname + p) if p.startswith("[") else fname + "." + p, o, k, s) for p, o, k, s in sub]
                else:
                    out += self.leaves_of_type(typ, fname, off)
            i = j
        return out


def layouts():
    lay_text, ast_text, err = state_log.lint_clang(TYPES)
    if err:
        raise SystemExit("save_import_layout: " + err)
    return AllMembers(state_log.parse_records(lay_text), state_log.parse_typedefs(ast_text), 4)


def scalars(lay, name, base=0, prefix=""):
    """[(offset, size, path)] of the 2/4/8-byte scalars of record `name` placed at `base`."""
    out = []
    for path, off, kind, size in lay.record_leaves(name):
        if kind != "b" and size in (2, 4, 8):
            out.append((base + off, size, prefix + path))
    return out


def expected(lay):
    """structure -> {(offset, size): [paths]} of the console layout with the rules above; problems."""
    problems = []
    sizes = {"MemcardSaveData": None, "GameProgress": 0x5360, "CustomMachine": 0x81C0, "MemcardGhostData": 0x3EA8,
             "GhostFrame": 0x10}
    for name, size in sizes.items():
        if name not in lay.records:
            problems.append("clang's layout has no %s" % name)
        elif size is not None and lay.records[name]["size"] != size:
            problems.append("%s is 0x%X bytes on the console, not 0x%X" % (name, lay.records[name]["size"], size))
    if problems:
        return {}, problems
    prog_off = [o for p, o, k, s in lay.record_leaves("MemcardSaveData") if p.startswith("progress[")]
    stream_off = [o for p, o, k, s in lay.record_leaves("MemcardGhostData") if p.startswith("stream[")]
    time_off = [o for p, o, k, s in lay.record_leaves("MemcardSaveData") if p.startswith("header.save_time[")]
    game = [(o, s, p) for o, s, p in scalars(lay, "MemcardSaveData")
            if o < GAME_FILE_END and not p.startswith("header.save_time[")]
    game.append((min(time_off), 4, "header.save_time (one u32)"))
    game += scalars(lay, "GameProgress", min(prog_off), "progress(GameProgress).")
    ghost = scalars(lay, "MemcardGhostData")
    for f in range(GHOST_FRAMES):
        ghost += scalars(lay, "GhostFrame", min(stream_off) + f * 0x10, "stream(GhostFrame[%d])." % f)
    result = {}
    for name, leaves in (("MemcardSaveData", game), ("CustomMachine", scalars(lay, "CustomMachine")),
                         ("MemcardGhostData", ghost)):
        m = {}
        for off, size, path in leaves:
            m.setdefault((off, size), []).append(path)
        keys = sorted(m)
        for a, b in zip(keys, keys[1:]):
            if b[0] < a[0] + a[1]:
                problems.append("%s: union members disagree: %s (0x%04X, %d bytes) overlaps %s (0x%04X, %d bytes)" %
                                (name, m[a][0], a[0], a[1], m[b][0], b[0], b[1]))
        result[name] = m
    return result, problems


def read_table(lines, lay):
    """structure -> list of (offset, size) of the converter's table (GameProgress laid over the game data)."""
    prog = [o for p, o, k, s in lay.record_leaves("MemcardSaveData") if p.startswith("progress[")]
    table = {name: [] for name in STRUCTS}
    problems = []
    for line in lines:
        m = re.match(r"^(\w+) 0x([0-9A-Fa-f]+) (\d+)$", line.strip())
        if not m:
            if line.strip():
                problems.append("a line of the table that is not '<structure> 0x<offset> <size>': " + line.strip())
            continue
        name, off, size = m.group(1), int(m.group(2), 16), int(m.group(3))
        if name == "GameProgress":
            name, off = "MemcardSaveData", off + min(prog)
        if name not in table:
            problems.append("a structure the check does not know: " + line.strip())
            continue
        table[name].append((off, size))
    return table, problems


def describe(name, off, size, paths, prog_base):
    where = "%s 0x%04X %d %s" % (name, off, size, paths[0] if paths else "(no such scalar in the layout)")
    if paths and paths[0].startswith("progress(GameProgress)."):
        where = "GameProgress 0x%04X %d %s (MemcardSaveData 0x%04X)" % (
            off - prog_base, size, paths[0][len("progress(GameProgress)."):], off)
    return where


def check(lines, lay):
    exp, problems = expected(lay)
    if problems:
        return problems, 0
    table, tproblems = read_table(lines, lay)
    problems += tproblems
    prog_base = min(o for p, o, k, s in lay.record_leaves("MemcardSaveData") if p.startswith("progress["))
    count = 0
    for name in STRUCTS:
        seen = set()
        for key in table[name]:
            if key in seen:
                problems.append("the table swaps %s twice" % describe(name, key[0], key[1], exp[name].get(key, []),
                                                                       prog_base))
            seen.add(key)
        count += len(seen)
        for key in sorted(set(exp[name]) - seen):
            problems.append("missing from the table: " + describe(name, key[0], key[1], exp[name][key], prog_base))
        for key in sorted(seen - set(exp[name])):
            problems.append("the table swaps what the layout has no scalar for: " +
                            describe(name, key[0], key[1], [], prog_base))
    return problems, count


def self_test(lines, lay):
    """One line of each structure left out of the table: the check must fail and name it."""
    cases = [
        ("GameProgress", "interview_flags",
         lambda l: l.startswith("GameProgress ") and l.split()[1] == "0x%04X" % interview_offset(lay)),
        ("MemcardSaveData", "header.save_time", lambda l: l.startswith("MemcardSaveData 0x55C2 ")),
        ("CustomMachine", "eye", lambda l: l.strip() == "CustomMachine 0x0048 4"),
        ("MemcardGhostData", "lap_pos", lambda l: l.strip() == "MemcardGhostData 0x002E 2"),
    ]
    problems = []
    for struct, field, drop in cases:
        kept = [l for l in lines if not drop(l)]
        if len(kept) != len(lines) - 1:
            problems.append("self-test: the table has no single line for %s %s to leave out" % (struct, field))
            continue
        found, _ = check(kept, lay)
        named = [p for p in found if p.startswith("missing from the table: " + struct) and field in p]
        if not named:
            problems.append("self-test: without its line for %s %s the check did not name it (%s)" %
                            (struct, field, "; ".join(found) or "it passed"))
        else:
            print("self-test: " + named[0])
    return problems


def interview_offset(lay):
    for p, o, k, s in lay.record_leaves("GameProgress"):
        if p.startswith("extra.interview_flags["):
            return o
    raise SystemExit("save_import_layout: GameProgress has no extra.interview_flags")


def main(argv):
    if not argv or argv[0].startswith("-"):
        print(__doc__)
        return 2
    run = subprocess.run([argv[0], "table"], capture_output=True, text=True)
    if run.returncode != 0:
        print("save_import_layout: '%s table' failed (exit code %d)\n%s" % (argv[0], run.returncode, run.stderr))
        return 1
    lines = run.stdout.splitlines()
    lay = layouts()
    problems, count = check(lines, lay)
    if not problems and "--table-only" not in argv:
        problems = self_test(lines, lay)
    if problems:
        for p in problems:
            print("save_import_layout: " + p)
        return 1
    print("save_import_layout: ok (%d swapped values of the game data with its progress, a custom machine and a ghost "
          "match the console layout)" % count)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
