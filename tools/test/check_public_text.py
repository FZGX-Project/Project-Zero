"""Keeps the repository's text public-safe (ctest public_text).

    python -I tools/test/check_public_text.py [--repo <source folder>]
    python -I tools/test/check_public_text.py --self-test <scratch folder>

Reads every file git tracks in the repository (without git: every file under it, the .git and build folders left out)
and prints one line per problem, "<file>:<line>: (<rule>) <what> [<the text found>]". The rules are generic patterns,
not a list of known words:
  drive-path       a Windows drive path (X:\\... or X:/...) that is not one of the generic examples of
                   GENERIC_DRIVE_PATHS (a player's folder such as C:\\Games\\ProjectZero, Windows' own folders);
  home-path        a home folder of macOS or Linux (/Users/<name>, /home/<name>);
  maintainer-word  the word for the person who runs the project (except the code identifiers and the technical uses
                   of the word that CODE_IDENTIFIERS lists, each by its file and its text);
  work-notes       the name of the development history's notes section, or "accepted (...)" with that word;
  decision-number  a numbered decision or a review's numbered finding ("decision" or "review" / "finding" followed
                   by a short id or a number, "user decision"), a numbered work round ("round" and a number, "fix
                   round"), a quoted request ("(user, ..."), an approval with its date, a version's integration or
                   review ("the 0.6.0 integration", "the review of 0.2.1"), a bare id in brackets ("(M4)", "(F5:")
                   on a line that speaks of a decision, review or finding, or the name of the decisions file;
  machine-model    the shape of a graphics card's or a processor's model name (the project names no test machine);
  private-tool     the name of the development tool that compares the port with the original, its documentation
                   or its argument files, which are not published.
Left out: this script itself; third_party (vendored code) except our own README files there (third_party/README.md
and third_party/<name>/README.md); files with a NUL byte (pictures, binaries).

PENDING is the list of files and parts the repository is about to lose or change in a commit of its own (each entry
says why). A problem inside a pending part is not counted, and an entry that no longer matches any problem is itself a
problem ("pending entry no longer needed"): the list shrinks with the commits that remove those parts, and the final
tree has an empty list.

Prints "public_text: ok (N files read)" or the problems (exit code 1). --self-test writes a made-up tree into the
folder and checks that every rule fires where it must (and nowhere else); exit code 0 = passed.
"""
import argparse
import fnmatch
import hashlib
import os
import re
import subprocess
import sys
import tempfile

SELF = "tools/test/check_public_text.py"

# ---- the rules. The words are written so that the repository's own commit checks do not match this file's text.
WORD_M = "own" + "er"
RULES = [
    ("drive-path", re.compile(r"(?<![\w\\])([A-Za-z]):(/|\\\\|\\)([^\"'`<>|*?\n]*)"), "a Windows drive path"),
    ("home-path", re.compile(r"(?<![\w.~])/(?:Users|home)/[A-Za-z][\w.-]*"), "a home folder"),
    ("maintainer-word", re.compile(r"\b" + WORD_M + r"s?\b", re.I), "the maintainer word"),
    ("work-notes", re.compile(r"\bWorking notes\b|\baccepted \(" + WORD_M + r"\)", re.I),
     "the development notes"),
    ("decision-number", re.compile(
        r"\buser decisions?\b"                                                  # who decided
        r"|\bdecisions?\b[^.;:\n]{0,12}?(?<![\w.])(?:[A-Z]{1,2}\d{1,3}|\d{1,3})\b(?![.:]\d)"  # a numbered decision
        r"|\breview(?:'s)?(?:\s+findings?)?\s+(?:[A-Z]{1,2}\d{1,3}|\d{1,3})\b"  # a review's finding, a version's review
        r"|\bfindings?\s+[A-Z]{1,2}\d{1,3}\b"                                   # a numbered finding
        r"|\bround\s+\d{1,3}\b(?![.,]\d)|\bfix round\b"                         # a numbered or a fix round
        r"|\(user[,:]\s|\buser's session\b"                                     # a quoted request, a user's session
        r"|\b[Aa]pproved\b[^.\n]{0,20}?\b\d{4}-\d{2}-\d{2}\b"                   # an approval with its date
        r"|\b\d+\.\d+\.\d+(?:'s)?\s+(?:integration|review)\b"                   # a version's integration or review
        r"|\breview of \d+\.\d+\.\d+"                                          # the review of a version
        r"|\bDECISION" + r"S\b"), "a numbered decision"),
    ("machine-model", re.compile(r"\b(?:RTX|GTX|RX|Arc\s+[AB])\s?\d{3,4}\b|\bGe[F]orce\b|\bRade[o]n\b|\bRyz[e]n\b|"
                                 r"\bCore\s+(?:Ultra|i[3579])\b|\bXe[o]n\b|\bThreadr[i]pper\b|\bIris\s+Xe\b|"
                                 r"\bUHD\s+Graphics\b|\bIntel\s+Arc\b"), "a machine's model name"),
    ("private-tool", re.compile(r"PARITY\.md|tools[/\\]parity\b|oracle\.args"), "the private comparison tool"),
]

# Generic example paths (normalised: lower case, forward slashes, no doubled slashes): a drive path that starts with
# one of these is an example, not a folder of a real PC.
GENERIC_DRIVE_PATHS = [
    "c:/games", "d:/games",              # a player's folder in the docs and the tests (C:\Games\ProjectZero)
    "c:/program files", "c:/windows", "c:/windowsapps",  # Windows' own folders
    "c:/sdks", "c:/tools",               # docs/BUILDING.md's example (C:\SDKs\..., C:\Tools\cmake\bin)
    "c:/discs", "d:/my", "e:/" + "fzgx data",  # tests/app/test_settings.cpp's made-up disc and data folders
    "c:/save",                           # tests/port/test_card.cpp's made-up save folder
    "z:/somewhere",                      # tools/test/check_problems.py's self-test path
]

# Code identifiers and technical uses of the maintainer word (the object a part belongs to: the SDK's ARQ requests,
# the AX voice's callback, the steering force's motion, the stall marker's thread slot, the FPU's previous thread; the
# decompilation tools' "the unit a data object belongs to"): (file, the text around the word). A hit of the rule is
# left out only when one of its file's texts covers it; any other use of the word in these files is still a problem.
W_ = WORD_M
CODE_IDENTIFIERS = [
    ("include/dolphin/arq.h", r"\bu32 " + W_ + r"\b"),
    ("include/dolphin/ax.h", r"taken away from its " + W_ + r"\b"),
    ("src/port/audio/ar.cpp", r"\bu32 " + W_ + r"\b|request->" + W_ + r" = " + W_ + r";"),
    ("src/port/os/os.cpp", r"the FPU's previous " + W_ + r"\b"),
    ("src/game/dol/steer_force.c", r"SteerForce\* " + W_ + r"\b|motion->" + W_ + r"\b|= " + W_ + r";"),
    ("src/game/dol/steer_force.h", r"SteerForce\* " + W_ + r";"),
    ("src/render/stall_marker.h", r"\bstruct " + W_.capitalize() + r"\b|~" + W_.capitalize() + r"\(|"
     + W_.capitalize() + r" " + W_ + r";|\b" + W_ + r"\.(?:slot|ended)\b|while the " + W_ + r" writes"),
    ("tools/check_module_sections.py", r"\b" + W_ + r"s\b"),
    ("tools/decomp/build_unitdb.py",
     r"\b" + W_ + r" = |, " + W_ + r", |\(module, " + W_ + r"\)|the " + W_ + r"s appear"),
    ("tools/decomp/unit_overrides.csv", r"\(" + W_ + r" [a-z_]+,"),
    ("tools/package/make_play_folder_linux.sh", r"--(?:numeric-)?" + W_ + r"\b"),  # tar's options
]
CODE_IDENTIFIER_FILES = {path for path, _text in CODE_IDENTIFIERS}
# A bare id in brackets ("(M4)", "(F4; ...)", "(F5: ...)") counts only on a line that speaks of a decision, a review
# or a finding.
BARE_ID = re.compile(r"\((?:[A-Z]{1,2}\d{1,3})(?=[);,:])")
DECISION_WORDS = re.compile(r"\b(?:decisions?|decided|reviews?|findings?)\b", re.I)

# PENDING: (path or glob, rules, first line regex or None, why). A path ending in "/" is a folder; rules None = every
# rule; a first-line regex = only from the first line that matches it to the end of the file.
PENDING = []
PENDING_TOOL_REFERENCES = []
PENDING += [(p, ["private-tool"], None, "the references to the comparison tool are rewritten in a commit of its own")
            for p in PENDING_TOOL_REFERENCES]


# Verbatim licence texts inside a notice file: (path, first line, last line, SHA-256 of the lines from the first to the
# last joined by "\n" with a final "\n"). Their lines are left out only while the text is unchanged (the Apache
# License's terms hold a word that the maintainer-word rule refuses).
LICENCE_TEXTS = [("tools/package/SDL3-built-in-parts.txt", "Apache License", "END OF TERMS AND CONDITIONS",
                  "a6cba85bc92e0cff7a450b1d873c0eaa2e9fc96bf472df0247a26bec77bf3ff9")]


def licence_lines(path, lines):
    """The line numbers (from 1) of the unchanged verbatim licence texts of LICENCE_TEXTS in a file."""
    skip = set()
    for p, first, last, digest in LICENCE_TEXTS:
        if p != path:
            continue
        a = next((i for i, l in enumerate(lines) if l.strip() == first), None)
        b = next((i for i, l in enumerate(lines) if l.strip() == last), None)
        if a is None or b is None or b < a:
            continue
        if hashlib.sha256(("\n".join(lines[a:b + 1]) + "\n").encode("utf-8")).hexdigest() == digest:
            skip.update(range(a + 1, b + 2))
    return skip


def is_scanned(path):
    if path == SELF:
        return False
    if path.startswith("third_party/"):
        return path == "third_party/README.md" or re.fullmatch(r"third_party/[^/]+/README\.md", path) is not None
    return True


def list_files(repo):
    try:
        out = subprocess.run(["git", "-C", repo, "ls-files", "-z"], capture_output=True, check=True).stdout
        files = [f for f in out.decode("utf-8").split("\0") if f]
        if files:
            return sorted(files)
    except (OSError, subprocess.CalledProcessError):
        pass
    files = []
    for root, dirs, names in os.walk(repo):
        rel = os.path.relpath(root, repo).replace("\\", "/")
        dirs[:] = [d for d in dirs if d != ".git" and not (rel == "." and d.startswith(("build", "out")))]
        for n in names:
            files.append(n if rel == "." else rel + "/" + n)
    return sorted(files)


def generic_drive_path(m):
    """A generic example, or a backslash escape of a string ("A:\\n...") that only looks like a drive path."""
    if m.group(2) == "\\" and m.group(3)[:1] in ("n", "t", "r", "0"):
        return True
    path = (m.group(1) + ":/" + m.group(3)).lower().replace("\\", "/")
    path = re.sub(r"/+", "/", path)
    rest = path[3:]
    if rest[:1] == "" or not (rest[0].isalnum() or rest[0] in "_.-~%$"):  # a bare drive root ("C:\" alone)
        return True
    return any(
        re.match(re.escape(g) + r"(?!\w)", path) for g in GENERIC_DRIVE_PATHS)


def line_problems(path, line):
    found = []
    for rule, rx, what in RULES:
        for m in rx.finditer(line):
            if rule == "drive-path" and generic_drive_path(m):
                continue
            if rule == "maintainer-word" and code_identifier(path, line, m):
                continue
            found.append((rule, what, m.group(0).split()[0] if rule == "drive-path" else m.group(0)))
    if DECISION_WORDS.search(line):
        for m in BARE_ID.finditer(line):
            found.append(("decision-number", "a bare id next to a decision or review", m.group(0) + ")"))
    return found


def code_identifier(path, line, m):
    """True when the maintainer word at m is one of the code identifiers or technical uses CODE_IDENTIFIERS lists."""
    if path not in CODE_IDENTIFIER_FILES:
        return False
    for p, text in CODE_IDENTIFIERS:
        if p != path:
            continue
        for t in re.finditer(text, line):
            if t.start() <= m.start() and m.end() <= t.end():
                return True
    return False


def pending_entry(path, rule, lineno, lines, starts):
    for i, (pat, rules, first, _why) in enumerate(PENDING):
        if rules is not None and rule not in rules:
            continue
        if pat.endswith("/"):
            hit = path.startswith(pat)
        else:
            hit = fnmatch.fnmatchcase(path, pat)
        if not hit:
            continue
        if first is not None:
            key = (path, i)
            if key not in starts:
                starts[key] = next((n for n, l in enumerate(lines, 1) if re.search(first, l)), None)
            if starts[key] is None or lineno < starts[key]:
                continue
        return i
    return None


def check(repo):
    problems, used, starts, count = [], set(), {}, 0
    for path in list_files(repo):
        if not is_scanned(path):
            continue
        full = os.path.join(repo, path)
        try:
            data = open(full, "rb").read()
        except OSError:
            continue
        if b"\0" in data:
            continue
        count += 1
        lines = data.decode("utf-8", errors="replace").splitlines()
        skip = licence_lines(path, lines)
        for n, line in enumerate(lines, 1):
            if n in skip:
                continue
            for rule, what, text in line_problems(path, line):
                p = pending_entry(path, rule, n, lines, starts)
                if p is not None:
                    used.add(p)
                    continue
                problems.append("%s:%d: (%s) %s [%s]" % (path, n, rule, what, text[:80]))
    for i, (pat, rules, _first, why) in enumerate(PENDING):
        if i not in used:
            problems.append("%s: (pending) pending entry no longer needed (%s): remove it from PENDING in %s"
                            % (pat, why, SELF))
    return problems, count


# ---- --self-test: a made-up tree, and the problems it must give as (file, line, rule)
def self_test(folder):
    os.makedirs(folder, exist_ok=True)
    folder = tempfile.mkdtemp(prefix="run_", dir=folder)  # a new tree each run: files of older trees never count
    tree = {
        "README.md": ["A player keeps the game in C:\\Games\\ProjectZero (an example).",            # 1 ok
                      "Data from Q:/Some/folder/data.",                                              # 2 drive-path
                      "Built in /Us" + "ers/someone/src and /ho" + "me/someone/src.",               # 3 home-path x2
                      "The " + WORD_M + " decided it.",                                               # 4 maintainer
                      "See the Working notes of STATUS.md.",                                          # 5 work-notes
                      "Kept: accepted (" + WORD_M + ").",                                             # 6 two rules
                      "As decision " + "D" + str(7) + " says; " + "DECI" + "SIONS file.",           # 7 decision x2
                      "Measured on an " + "RTX " + str(4090) + " with a " + "Ryz" + "en 7.",        # 8 machine x2
                      "Compare with tools/" + "parity/run.py (" + "PARITY" + ".md).",               # 9 private x2
                      "Windows' own C:\\Windows\\System32 and \"C:\\\\Program Files\\\\X\" are fine.",  # 10 ok
                      "Escapes such as \"A:\\ntext\" and the " + "D" + "0 section are no path or decision.",  # 11 ok
                      "The unit's ownership and the RX buffer 1024 bytes are fine.",                 # 12 ok
                      "As decision " + "F" + "5 and " + "user" + " decision 3 say.",                  # 13 decision x2
                      "Fixed after review " + "F" + "4 and review finding" + "s M" + "1.",            # 14 decision x2
                      "Its finding " + "F" + "1 of 0.2.1.",                                          # 15 decision
                      "Planned in round " + "21, then the fix " + "round.",                          # 16 decision x2
                      "Asked for (" + "user, \"a quote\").",                                        # 17 decision
                      "The kept request (" + "M" + "4) that the review asked for.",                  # 18 decision
                      "Seen in the " + "user's session of that day.",                                 # 19 decision
                      "Keys (F12) and (F4), the " + "D" + "0 section, " + "D" + "32, R4; round 0.5 up.",  # 20 ok
                      "The computer drivers' decisions repeat on background 13; a review of it.",  # 21 ok
                      "The pause (" + "F" + "5: the review asked for it) stays.",                     # 22 decision
                      "Approved " + "20" + "26-10" + "-14 by the team.",                              # 23 decision
                      "Seen in the 0.6.0 " + "integration and the review " + "of 0.2.1.",             # 24 decision x2
                      "The integration tests of 0.6.0 pass, and the key (F5: a hotkey) works."],  # 25 ok
        "src/x.c": ["/* the " + WORD_M + " of the slot */"],                                         # 1 maintainer
        "include/dolphin/arq.h": ["    u32 " + WORD_M + ";",                                          # ok (identifier)
                                  "/* the " + WORD_M + "'s choice */"],                              # 2 maintainer
        "third_party/lib/README.md": ["Approved by the " + WORD_M + "."],                             # 1 maintainer
        "third_party/lib/code.c": ["/* by the " + WORD_M + " */"],                                    # ok (vendored)
        "docs/STATUS.md": ["# Status", "An " + WORD_M + " line.", "## Old log",
                           "the " + WORD_M + " said"],                                                  # 2; 3-4 pending
        "tools/old/plan.json": ["{\"by\": \"the " + WORD_M + "\"}"],                                  # pending
        SELF: ["the " + WORD_M + " " + "DECI" + "SIONS"],                                              # ok (itself)
    }
    expected = {("README.md", 2, "drive-path"), ("README.md", 3, "home-path"), ("README.md", 4, "maintainer-word"),
                ("README.md", 5, "work-notes"), ("README.md", 6, "work-notes"), ("README.md", 6, "maintainer-word"),
                ("README.md", 7, "decision-number"), ("README.md", 8, "machine-model"),
                ("README.md", 9, "private-tool"), ("src/x.c", 1, "maintainer-word"),
                ("README.md", 13, "decision-number"), ("README.md", 14, "decision-number"),
                ("README.md", 15, "decision-number"), ("README.md", 16, "decision-number"),
                ("README.md", 17, "decision-number"), ("README.md", 18, "decision-number"),
                ("README.md", 19, "decision-number"), ("README.md", 22, "decision-number"),
                ("README.md", 23, "decision-number"), ("README.md", 24, "decision-number"),
                ("include/dolphin/arq.h", 2, "maintainer-word"),
                ("third_party/lib/README.md", 1, "maintainer-word"), ("docs/STATUS.md", 2, "maintainer-word")}
    expected_counts = {("README.md", 3, "home-path"): 2, ("README.md", 7, "decision-number"): 2,
                       ("README.md", 8, "machine-model"): 2, ("README.md", 9, "private-tool"): 2,
                       ("README.md", 13, "decision-number"): 2, ("README.md", 14, "decision-number"): 2,
                       ("README.md", 16, "decision-number"): 2, ("README.md", 24, "decision-number"): 2}
    for path, lines in tree.items():
        full = os.path.join(folder, path)
        os.makedirs(os.path.dirname(full) or folder, exist_ok=True)
        with open(full, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
    global PENDING
    saved = PENDING
    failures = []
    try:
        # the made-up tree has no git: the walk lists its files; its own pending list (one entry is never used)
        PENDING = [("docs/STATUS.md", None, r"^## Old log\s*$", "test"),
                   ("tools/old/", None, None, "test"),
                   ("tests/gone.txt", None, None, "test")]
        problems, count = check(folder)
    finally:
        PENDING = saved
    seen = {}
    for p in problems:
        m = re.match(r"^(.+?):(\d+): \((\S+)\)", p)
        if m:
            key = (m.group(1), int(m.group(2)), m.group(3))
            seen[key] = seen.get(key, 0) + 1
    for key in sorted(expected):
        want = expected_counts.get(key, 1)
        if seen.get(key, 0) != want:
            failures.append("expected %d problem(s) %s:%d (%s), found %d" % (want, key[0], key[1], key[2],
                                                                            seen.get(key, 0)))
    for key, n in sorted(seen.items()):
        if key not in expected:
            failures.append("unexpected problem %s:%d (%s) x%d" % (key[0], key[1], key[2], n))
    stale = [p for p in problems if "(pending) pending entry no longer needed" in p]
    if len(stale) != 1 or not stale[0].startswith("tests/gone.txt:"):
        failures.append("expected exactly one unused pending entry (tests/gone.txt), found %s" % stale)
    if count != len([p for p in tree if is_scanned(p)]):
        failures.append("files read: %d, expected %d" % (count, len([p for p in tree if is_scanned(p)])))
    for f in failures:
        print("self-test: " + f)
    if failures:
        print("check_public_text self-test: FAILED (%d)" % len(failures))
        return 1
    print("check_public_text self-test: ok (%d problems found where planted, none elsewhere)" % len(problems))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
    ap.add_argument("--self-test", metavar="DIR", help="check the checker on a made-up tree written into DIR")
    args = ap.parse_args()
    if args.self_test:
        return self_test(args.self_test)
    problems, count = check(args.repo)
    for p in problems:
        print(p)
    if problems:
        print("public_text: %d problem(s) in %d files read" % (len(problems), count))
        return 1
    print("public_text: ok (%d files read)" % count)
    return 0


if __name__ == "__main__":
    sys.exit(main())
