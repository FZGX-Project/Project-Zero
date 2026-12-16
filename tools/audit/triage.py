"""Sorts the reports of the checking build (docs/OUT_OF_BOUNDS.md) into one line per site.

    python -I tools/audit/triage.py <logs folder> [<logs folder> ...] [--repo <source folder>] [--new-only]

A logs folder holds the sanitizers' report files of a run of the checking build (-DFZGX_SANITIZE=address): the ctest
folder <build>/sanitizer_logs (one file <test>.<process id> per program run), or any folder of files written with
log_path. Each file may hold address sanitizer reports (==N==ERROR: AddressSanitizer: <kind>), the heap guard's line
after such a report ([heap-guard] ..., src/port/os/heap_guard.c) and array-bounds reports (<file>:<line>:<col>: runtime
error: index ... out of bounds ...).

One line per site (kind, access and source line of the first frame in the project's code), sorted by file and line:

    <known|NEW> <kind> <access> <size> <file:line> <function> caller <game caller> | <what was hit> | tests <n>: <names>
        | frame <first frame> | bytes <the 8 bytes there>

- kind: the sanitizer's (global-buffer-overflow, use-after-poison, heap-buffer-overflow, ...) or index (the array-bounds
  check); hw-read when the first frame is the port's code (src/port, src/render) reading memory the game handed it
  (a heap block or a static of the game): the site is then the game's call below it;
- game caller: for a site in a helper file (dol/mathutil.c and the like) or in the port's code, the first frame in
  src/game below it, so that a read made by a helper names the game function that called it ("-" otherwise);
- what was hit: the static next to the address (the address sanitizer's "N bytes after global variable ..."), the
  array type of an index report, or the heap guard's heap, cell, request and block offset;
- frame and bytes: from the heap guard's line (the game's frame counter of the first report, the port's 8 bytes there).

A site is known when docs/OUT_OF_BOUNDS.md (in --repo, default: this script's repository) lists its file:line in the
table "Sites the checking build reports today" or when its source line or one of the five lines above it carries an
OOB-<number> tag. --new-only prints only the sites that are not known. The last line is always
"triage: N sites, M known, K new". Exit code 0 (also with new sites: the caller decides); 2 when a folder is missing.
Never writes or deletes anything.
"""
import argparse
import os
import re
import sys

# a source position in the repository: the first of these top folders that matches (the checkout's own folder may be
# named like one of them; with several matches the last one, the deepest)
SOURCES = [re.compile(r"(?:^|[/\s])(%s/[^\s:()]+?\.(?:c|cpp|h|hpp)):(\d+)" % top)
           for top in (r"src/(?:game|port|app|render)", "tests", "third_party", "tools")]
# files whose functions are helpers: a read there is named by the game function that called the helper too
HELPERS = ("src/game/dol/mathutil.c", "src/game/dol/msl_math.c", "src/game/main/toolkit.c")
ASAN_START = re.compile(r"^==\d+==ERROR: AddressSanitizer: ([\w-]+)", re.M)
UBSAN = re.compile(r"^(\S+?):(\d+):\d+: runtime error: (.*)$", re.M)
FRAME = re.compile(r"^\s*#\d+ 0x[0-9a-fA-F]+ in (.+?) (\S+?)(?::\d+)?$", re.M)
GUARD = re.compile(r"^\[heap-guard\] frame (-?\d+) pc (\S+) (READ|WRITE) size (\d+), (.*?)(?:; 8 bytes: (.*))?$", re.M)
TABLE_HEADING = re.compile(r"^#+ .*Sites the checking build reports today", re.I)


def norm(text):
    text = text.replace("\\", "/")
    for source in SOURCES:
        found = list(source.finditer(text))
        if found:
            return found[-1].group(1) + ":" + found[-1].group(2)
    return None


def frames_of(text):
    """[(function, 'src/...:line' or None)] of the stack frames in a report, the sanitizer's own left out."""
    out = []
    for m in FRAME.finditer(text):
        fn, loc = m.group(1), m.group(2)
        if "compiler-rt" in loc or "/asan_" in loc or "sanitizer_common" in loc:
            continue
        out.append((fn, norm(m.group(0))))
    return out


def short_function(fn):
    fn = fn.split("(")[0]
    return fn.rsplit("::", 1)[-1] if "::" in fn else fn


def site_of(frames):
    """(function, file:line, game caller) of a report's stack."""
    first = next(((fn, loc) for fn, loc in frames if loc), None)
    if first is None:
        return ("?", "?", "-")
    caller = "-"
    if not (first[1].startswith("src/game/") and first[1].split(":")[0] not in HELPERS):
        for fn, loc in frames:
            if loc and loc.startswith("src/game/") and loc.split(":")[0] not in HELPERS:
                caller = "%s (%s)" % (short_function(fn), loc)
                break
    return (short_function(first[0]), first[1], caller)


def test_of(path):
    name = os.path.basename(path)
    name = re.sub(r"\.\d+$", "", name)
    return re.sub(r"\.ubsan$", "", name)


def parse_file(path):
    """The reports of one file: dicts with kind, access, size, loc, function, caller, what, frame, bytes."""
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    reports = []
    starts = [m.start() for m in ASAN_START.finditer(text)]
    for i, start in enumerate(starts):
        end = starts[i + 1] if i + 1 < len(starts) else len(text)
        block = text[start:end]
        # an array-bounds report after this one belongs to no address sanitizer block
        u = UBSAN.search(block)
        if u:
            block = block[:u.start()]
        kind = ASAN_START.search(block).group(1)
        acc = re.search(r"\b(READ|WRITE) of size (\d+)", block)
        fn, loc, caller = site_of(frames_of(block))
        what = ""
        g = re.findall(r"is located (\d+) bytes (after|before|inside of) global variable '([^']+)'[^\n]*? of size (\d+)",
                       block)
        if g:
            after = [x for x in g if x[1] == "after"]
            off, rel, name, size = (after or g)[0]
            what = "%s bytes %s %s (size %s)" % (off, rel, name, size)
        guard = GUARD.search(block)
        frame, data = "-", "-"
        if guard:
            frame, data = guard.group(1), guard.group(6) or "-"
            what = re.sub(r" cell 0x[0-9a-fA-F]+", " cell", guard.group(5))
        reports.append(dict(kind=kind, access=acc.group(1) if acc else "?", size=acc.group(2) if acc else "?", loc=loc,
                            function=fn, caller=caller, what=what, frame=frame, bytes=data))
    for m in UBSAN.finditer(text):
        tail = text[m.end():m.end() + 4000]
        nxt = re.search(r"^\S+?:\d+:\d+: runtime error:|^==\d+==ERROR", tail, re.M)
        if nxt:
            tail = tail[:nxt.start()]
        fn, loc, caller = site_of(frames_of(tail))
        here = norm(m.group(1) + ":" + m.group(2))
        if here:
            loc = here
        reports.append(dict(kind="index", access="-", size="-", loc=loc, function=fn, caller=caller,
                            what=m.group(3).strip(), frame="-", bytes="-"))
    for r in reports:
        if r["loc"] and re.match(r"src/(port|render)/", r["loc"]) and r["caller"] != "-" and \
                (r["what"].startswith("heap ") or "global variable" in r["what"] or " bytes " in r["what"]):
            # the port's code read memory the game handed it: the site is the game's call
            r["kind"] = "hw-read"
            r["what"] = "%s by %s at %s" % (r["what"], r["function"], r["loc"])
            r["function"], r["loc"] = r["caller"].split(" (")[0], r["caller"].split(" (")[1].rstrip(")")
    return reports


def known_sites(repo):
    """file:line entries of the table of docs/OUT_OF_BOUNDS.md that lists the sites reported today."""
    path = os.path.join(repo, "docs", "OUT_OF_BOUNDS.md")
    sites = set()
    if not os.path.exists(path):
        return sites
    inside = False
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#"):
                inside = bool(TABLE_HEADING.match(line))
                continue
            if inside and line.startswith("|"):
                for m in re.finditer(r"(src/[\w/.-]+\.(?:c|cpp)):(\d+)(?:[-/](\d+))*", line):
                    sites.add("%s:%s" % (m.group(1), m.group(2)))
                    for extra in re.findall(r"[-/](\d+)", m.group(0)[len(m.group(1)) + 1:]):
                        sites.add("%s:%s" % (m.group(1), extra))
    return sites


def tagged(repo, loc):
    """The source line of loc or one of the five above it has an OOB-<number> tag."""
    if not loc or ":" not in loc:
        return False
    path, line = loc.rsplit(":", 1)
    full = os.path.join(repo, path)
    if not os.path.exists(full):
        return False
    with open(full, encoding="utf-8", errors="replace") as f:
        lines = f.readlines()
    n = int(line)
    return any(re.search(r"\bOOB-\d+\b", l) for l in lines[max(0, n - 6):n])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("folders", nargs="+")
    ap.add_argument("--repo", default=os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")))
    ap.add_argument("--new-only", action="store_true")
    args = ap.parse_args()

    sites = {}
    for folder in args.folders:
        if not os.path.isdir(folder):
            print("triage: no folder %s" % folder)
            return 2
        for name in sorted(os.listdir(folder)):
            path = os.path.join(folder, name)
            if not os.path.isfile(path):
                continue
            for r in parse_file(path):
                key = (r["kind"], r["access"], r["loc"] or "?")
                s = sites.setdefault(key, dict(r, tests=set(), count=0, frames=[]))
                s["tests"].add(test_of(path))
                s["count"] += 1
                if r["frame"] != "-":
                    s["frames"].append(int(r["frame"]))
                    if s["bytes"] == "-":
                        s["bytes"] = r["bytes"]
                if not s["what"] and r["what"]:
                    s["what"] = r["what"]
    known = known_sites(args.repo)
    n_known = 0
    lines = []
    for key in sorted(sites, key=lambda k: (k[2].rsplit(":", 1)[0], int(k[2].rsplit(":", 1)[1]) if ":" in k[2] else 0,
                                            k[0], k[1])):
        s = sites[key]
        is_known = s["loc"] in known or tagged(args.repo, s["loc"])
        n_known += is_known
        if args.new_only and is_known:
            continue
        tests = sorted(s["tests"])
        names = ", ".join(tests[:6]) + (", ..." if len(tests) > 6 else "")
        lines.append("%-5s %s %s %s %s %s caller %s | %s | tests %d: %s | frame %s | bytes %s" % (
            "known" if is_known else "NEW", s["kind"], s["access"], s["size"], s["loc"], s["function"], s["caller"],
            s["what"] or "-", len(tests), names, min(s["frames"]) if s["frames"] else "-", s["bytes"]))
    for line in lines:
        print(line)
    print("triage: %d sites, %d known, %d new" % (len(sites), n_known, len(sites) - n_known))
    return 0


if __name__ == "__main__":
    sys.exit(main())
