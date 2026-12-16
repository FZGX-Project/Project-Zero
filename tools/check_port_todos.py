#!/usr/bin/env python3
"""Every "PORT TODO" of the program's code is fixed or accepted, except the ones listed here (ctest repo_port_todos).

A "PORT TODO(<topic>)" comment marks something the port does not do as the console does yet (docs/DECOMP.md). Since
0.5.0 every one of them has been fixed or turned into an explained "port:" note (docs/STATUS.md; the last one, the race
captures' read-back, in 0.6.0), so this fails on any PORT TODO in src/ and include/ that ALLOWED does not list, and on
an ALLOWED entry that is gone (then the list is updated). It reports each line as file:line. Only the program's code
is searched: the docs and tools/ (old work plans, this script) talk about PORT TODOs without being one.

  check_port_todos.py [--repo DIR]      exit code 0 = only the allowed ones, 1 = a line to look at
"""
import argparse
import os
import re
import sys

# the PORT TODOs still open: {(file under the repo, topic): number of lines}. None since 0.6.0: the last one, the
# race captures' read-back of the GPU's copy (game.c game_event_capture_store), is GXPortCopyToMemory now.
ALLOWED = {}
SEARCHED = ("src", "include")
# "PORT TODO", also written "PORT_TODO" / "port todo", with its topic in brackets when it has one
MARK = re.compile(r"\bPORT[ _-]?TODO\b(?:\(([^)]*)\))?", re.IGNORECASE)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    args = ap.parse_args()
    found = {}
    files = 0
    for top in SEARCHED:
        for root, dirs, names in os.walk(os.path.join(args.repo, top)):
            dirs.sort()
            for name in sorted(names):
                path = os.path.join(root, name)
                with open(path, "rb") as f:
                    data = f.read()
                if b"\0" in data:
                    continue  # a binary file (an icon)
                files += 1
                rel = os.path.relpath(path, args.repo).replace(os.sep, "/")
                for number, line in enumerate(data.decode("utf-8", errors="replace").split("\n"), 1):
                    for m in MARK.finditer(line):
                        topic = (m.group(1) or "").strip()
                        found.setdefault((rel, topic), []).append(f"{rel}:{number}: {line.strip()}")
    problems = []  # (the problem, the lines it is about)
    for (rel, topic), lines in sorted(found.items()):
        allowed = ALLOWED.get((rel, topic), 0)
        if len(lines) != allowed:
            what = f"PORT TODO({topic})" if topic else "PORT TODO"
            problems.append((f"{what}: {len(lines)} line(s) where {allowed} are allowed: fix it, or turn it into a "
                             f"\"port:\" note that explains why the port does it this way", lines))
    for (rel, topic), allowed in sorted(ALLOWED.items()):
        if (rel, topic) not in found:
            problems.append((f"{rel}: PORT TODO({topic}): allowed ({allowed}) but not there any more: take it out of "
                             f"ALLOWED (tools/check_port_todos.py)", []))
    for text, lines in problems:
        print(text)
        for line in lines:
            print(f"  {line}")
    total = sum(len(lines) for lines in found.values())
    print(f"check_port_todos: {files} files of {' and '.join(s + '/' for s in SEARCHED)}; {total} PORT TODO line(s) "
          f"({', '.join(f'{rel} {topic}' for rel, topic in sorted(found)) or 'none'}); {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
