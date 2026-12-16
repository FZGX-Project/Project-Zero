#!/usr/bin/env python3
"""header_lines.py: the file-header pointer lines of the decompiled game (phase 8, checklist PH8-06 and PH8-09).

  header_lines.py map   <worktree>                      print file -> doc from docs/game/README.md's file map
  header_lines.py apply <worktree> <doc> [<doc> ...]    insert the pointer line into every file of those documents
  header_lines.py check <worktree>                      every src/game file has exactly one pointer line, naming the
                                                        document of the README file map, right after its header comment;
                                                        every relative link of docs/game/*.md resolves
  header_lines.py selftest <scratch dir>

The source of truth is the file map ("## The file map" of docs/game/README.md): every src/game file in exactly one
document, every document present; it is cross-checked against a CSV file map (columns file, doc) when given (--csv). The pointer line is its own comment, inserted on the line right after
the line that closes the file's first comment (the header comment, which must start on line 1), so every existing
line stays byte for byte:
    /* Subsystem document: docs/game/<doc>.md */
Writes files with newline='\\n'. Deletes nothing.
"""
import csv
import re
import sys
from pathlib import Path

PREFIX = "/* Subsystem document: docs/game/"


def pointer(doc):
    return PREFIX + doc + ".md */"


def read_map(wt):
    """{src/game/<path>: doc} from the README file map."""
    text = (Path(wt) / "docs/game/README.md").read_text(encoding="utf-8")
    sect = text.split("## The file map", 1)[1]
    sect = re.split(r"\n## ", sect, maxsplit=1)[0]
    items = re.split(r"\n- ", "\n" + sect)
    out = {}
    for it in items[1:]:
        m = re.match(r"\[[^\]]+\]\((\w+)\.md\) \((\d+)\): (.*)", it, re.S)
        if not m:
            raise SystemExit("file map item not understood: " + it[:80])
        doc, n, body = m.group(1), int(m.group(2)), " ".join(m.group(3).split())
        files = []
        # groups: `dir/`: a, b, c; `dir2/`: d; top-level names after the last group
        for part in body.split(";"):
            part = part.strip()
            g = re.match(r"`([\w/]+)/`: (.*)", part)
            if g:
                files += [g.group(1) + "/" + f.strip() for f in g.group(2).split(",") if f.strip()]
            else:
                files += [f.strip() for f in part.split(",") if f.strip()]
        if len(files) != n:
            raise SystemExit("%s: %d files listed, the count says %d" % (doc, len(files), n))
        for f in files:
            key = "src/game/" + f
            if key in out:
                raise SystemExit("file in two documents: " + key)
            out[key] = doc
    return out


def header_end(lines):
    """index of the line that closes the first comment (which starts on line 1), or raise."""
    if not lines or not lines[0].startswith("/*"):
        raise ValueError("no header comment on line 1")
    for i, ln in enumerate(lines):
        start = 2 if i == 0 else 0
        k = ln.find("*/", start)
        if k >= 0:
            if ln[k + 2:].strip():
                raise ValueError("text after the header comment on line %d" % (i + 1))
            return i
    raise ValueError("header comment not closed")


def apply_file(path, doc):
    raw = Path(path).read_bytes()
    if b"\r\n" in raw:
        raise ValueError("CRLF file")
    lines = raw.decode("latin-1").split("\n")
    if any(ln.startswith(PREFIX) for ln in lines):
        raise ValueError("pointer line already there")
    e = header_end(lines)
    lines.insert(e + 1, pointer(doc))
    with open(path, "w", encoding="latin-1", newline="\n") as fh:
        fh.write("\n".join(lines))


def check(wt, fmap):
    probs = []
    game = sorted(str(p.relative_to(wt)).replace("\\", "/") for p in (Path(wt) / "src/game").rglob("*")
                  if p.is_file() and p.suffix in (".c", ".h", ".inc", ".cpp"))
    for f in game:
        if f not in fmap:
            probs.append(f + ": not in the README file map")
    for f in sorted(fmap):
        p = Path(wt) / f
        if not p.is_file():
            probs.append(f + ": in the file map, no such file")
            continue
        lines = p.read_text(encoding="latin-1").split("\n")
        hits = [i for i, ln in enumerate(lines) if ln.startswith(PREFIX)]
        if len(hits) != 1:
            probs.append("%s: %d pointer lines" % (f, len(hits)))
            continue
        try:
            e = header_end(lines)
        except ValueError as ex:
            probs.append("%s: %s" % (f, ex))
            continue
        if hits[0] != e + 1:
            probs.append("%s: pointer line %d is not right after the header comment (line %d)" % (f, hits[0] + 1, e + 1))
        if lines[hits[0]] != pointer(fmap[f]):
            probs.append("%s: pointer line names the wrong document: %s" % (f, lines[hits[0]]))
        if not (Path(wt) / ("docs/game/" + fmap[f] + ".md")).is_file():
            probs.append("%s: docs/game/%s.md does not exist" % (f, fmap[f]))
        if len(lines[hits[0]]) > 120:
            probs.append(f + ": pointer line longer than 120 columns")
    return probs, len(game)


LINK = re.compile(r"\]\(([^)\s]+)\)")


def check_links(wt):
    """the relative links of docs/game/*.md that name no existing file or folder."""
    probs = []
    for doc in sorted((Path(wt) / "docs/game").glob("*.md")):
        for no, ln in enumerate(doc.read_text(encoding="utf-8").split("\n"), 1):
            for target in LINK.findall(ln):
                if re.match(r"[a-z]+:", target) or target.startswith("#"):
                    continue
                path = target.split("#", 1)[0]
                if path and not (doc.parent / path).exists():
                    probs.append("docs/game/%s:%d: link to a missing file: %s" % (doc.name, no, target))
    return probs


def cross_csv(fmap, csv_path):
    probs = []
    with open(csv_path, encoding="utf-8") as fh:
        rows = {r["file"]: r["doc"] for r in csv.DictReader(fh)}
    for f in sorted(set(rows) | set(fmap)):
        if rows.get(f) != fmap.get(f):
            probs.append("%s: README %s, file_map.csv %s" % (f, fmap.get(f), rows.get(f)))
    return probs


def selftest(d):
    # the made-up tree in its own folder; every file of it is written anew, so a second run in the same folder gives
    # the same result (the selftest adds no file after its first check)
    d = Path(d) / "tree"
    (d / "docs/game").mkdir(parents=True, exist_ok=True)
    (d / "src/game/main").mkdir(parents=True, exist_ok=True)
    (d / "docs/game/README.md").write_text(
        "# x\n\n## The file map\n\nEvery file.\n\n- [A](a.md) (2): `main/`: one.c, one.h\n"
        "- [B](b.md) (1): game.h\n\n## Next\n", encoding="utf-8", newline="\n")
    for n in ("a", "b"):
        (d / ("docs/game/%s.md" % n)).write_text("# " + n + "\n", encoding="utf-8", newline="\n")
    (d / "src/game/main/one.c").write_text("/* one.c - x\n * y. */\n#include \"game.h\"\n", encoding="ascii",
                                           newline="\n")
    (d / "src/game/main/one.h").write_text("/* one.h - x */\n#ifndef X\n#endif\n", encoding="ascii", newline="\n")
    (d / "src/game/game.h").write_text("/* game.h\n */\n", encoding="ascii", newline="\n")
    fmap = read_map(d)
    assert fmap == {"src/game/main/one.c": "a", "src/game/main/one.h": "a", "src/game/game.h": "b"}, fmap
    probs, _ = check(d, fmap)
    assert len(probs) == 3 and all("0 pointer lines" in p for p in probs), probs
    for f, doc in fmap.items():
        apply_file(d / f, doc)
    probs, n = check(d, fmap)
    assert probs == [] and n == 3, probs
    t = (d / "src/game/main/one.c").read_text()
    assert t == "/* one.c - x\n * y. */\n/* Subsystem document: docs/game/a.md */\n#include \"game.h\"\n", t
    try:
        apply_file(d / "src/game/main/one.c", "a")
        raise AssertionError("second apply not refused")
    except ValueError:
        pass
    # wrong document and a misplaced line are found
    (d / "src/game/game.h").write_text("/* game.h */\n\n/* Subsystem document: docs/game/a.md */\n",
                                       encoding="ascii", newline="\n")
    probs, _ = check(d, fmap)
    assert len(probs) == 2 and "not right after" in probs[0] and "wrong document" in probs[1], probs
    # text after the closing */ is refused
    try:
        header_end(["/* x */ int a;"])
        raise AssertionError("text after */ not refused")
    except ValueError:
        pass
    # a file not in the map is found (the map without game.h)
    probs, _ = check(d, {f: doc for f, doc in fmap.items() if f != "src/game/game.h"})
    assert any("game.h: not in the README file map" in p for p in probs), probs
    # a broken link of docs/game is found, a good one and a web link are not
    (d / "docs/game/b.md").write_text("# b\n[a](a.md#x) [w](https://example.org) [no](nothere.md)\n",
                                      encoding="utf-8", newline="\n")
    lp = check_links(d)
    assert len(lp) == 1 and "nothere.md" in lp[0], lp
    print("selftest ok")


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    cmd = argv[1]
    if cmd == "selftest":
        selftest(argv[2])
        return 0
    wt = Path(argv[2])
    fmap = read_map(wt)
    csv_path = None
    if "--csv" in argv:
        csv_path = argv[argv.index("--csv") + 1]
    if cmd == "map":
        for f in sorted(fmap):
            print(f, fmap[f])
        print("%d files" % len(fmap))
        if csv_path:
            pr = cross_csv(fmap, csv_path)
            print("\n".join(pr) if pr else "file_map.csv: same")
        return 0
    if cmd == "apply":
        docs = [a for a in argv[3:] if not a.startswith("--") and a != csv_path]
        n = 0
        for f in sorted(fmap):
            if fmap[f] in docs:
                apply_file(wt / f, fmap[f])
                n += 1
        print("%d files" % n)
        return 0
    if cmd == "check":
        probs, n = check(wt, fmap)
        probs += check_links(wt)
        if csv_path:
            probs += cross_csv(fmap, csv_path)
        print("\n".join(probs) if probs else "header lines ok: %d files of src/game, %d in the file map; the links of "
              "docs/game resolve" % (n, len(fmap)))
        return 1 if probs else 0
    raise SystemExit(__doc__)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
