"""Keeps docs/PROBLEMS.md, the tests and the checklist of docs/STATUS.md in step (ctest problems_list, 0.7.0).

    python -I tools/test/check_problems.py --repo <source folder> --tests <build>/fzgx_tests.txt
    python -I tools/test/check_problems.py --self-test <scratch folder>

Checks (docs/PROBLEMS.md "Markers"; plan of the mega testing):
- docs/PROBLEMS.md: every entry of the index has its section ("### P-NNN" or, since 0.10.0, "### P-NNNN") and the
  other way round; each entry has the fields found, reproduce, expected, seen, how sure, evidence, test and state;
  the kind is one of A B C D N M T U (U, 0.9.1: the program's own controls and devices, found by a person with real
  devices); the index's state is the
  entry's; IDs are P-001..P-9999, three or four digits (P-000 is the markers' self-tests' made-up problem; a five-digit
  number is no ID, not even the four-digit one inside it); no absolute path of a PC (the file is public). Below, P-NNN
  stands for P-NNN or P-NNNN.
- the markers: every "# known-problem: P-NNN ..." line of a script under tests/ and every -DKNOWN_PROBLEM=P-NNN of the
  test files names an open entry (P-000 excepted).
- every open entry's test field names tests that exist in <build>/fzgx_tests.txt (written by the configure step) and
  carry the label known_problem, or says "none (<why>)"; every test with the label known_problem is named by an open
  entry. (0.8.0) A sweep test that the build leaves out (FZGX_SWEEP_TESTS off: listed "sweep,off") exists for these
  checks, but its labels are not judged (its script's marker gives known_problem only in a build with the sweep).
- the checklist (docs/STATUS.md, section "Checklist (phase 6)"): in each table with the columns id, test(s) and state,
  a line's state is "green (<commit>)", "known problem P-NNN[, P-NNN...]", "not tested: <what was tried>; code
  compared: <what>" (since 0.8.1, the lines no tool of ours reaches; their code was compared with the original's), "code
  compared only" or "to do (<who>)"; the tests it names in backticks exist (not checked for "to do": those are tests to
  be written), and every P-NNN it names is an open entry.
Prints "problems_list: ok (...)" or the list of what is wrong (exit code 1).
"""
import argparse
import os
import re
import sys

KINDS = set("ABCDNMTU")
FIELDS = ["found", "reproduce", "expected", "seen", "how sure", "evidence", "test", "state"]
ID_RE = re.compile(r"P-[0-9]{3,4}(?![0-9])")
MARKER_RE = re.compile(r"^# known-problem: (P-[0-9]{3,4}(?![0-9])) (expect|expect-regex|shows): ")
CMAKE_KNOWN_RE = re.compile(r"-DKNOWN_PROBLEM=(P-[0-9]{3,4}(?![0-9]))")
# an absolute path of a PC (Windows drive, a home folder): never in the public file
PRIVATE_RE = re.compile(r"(?<![A-Za-z])[A-Za-z]:[\\/]|/home/[A-Za-z]|/Users/[A-Za-z]")
TEST_NAME_RE = re.compile(r"`([A-Za-z0-9_]+)`")
STATES = ("green", "known problem ", "not tested: ", "code compared only", "to do (")


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def parse_problems(text, errors):
    """The entries of docs/PROBLEMS.md: {id: {"kind", "index_state", "fields": {name: value}}}."""
    entries = {}
    index = {}
    lines = text.splitlines()
    section = ""
    current = None
    field = None
    for n, line in enumerate(lines, 1):
        if line.startswith("## "):
            section = line[3:].strip()
            current = None
            field = None
            continue
        if section == "Index" and line.startswith("|") and not line.startswith("|---") and "| id |" not in line:
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            m = ID_RE.search(cells[0]) if cells else None
            if not m or len(cells) != 5:
                errors.append("docs/PROBLEMS.md:%d: an index line is not | id | kind | area | found by | state |: %s"
                              % (n, line))
                continue
            index[m.group(0)] = {"kind": cells[1], "state": cells[4], "line": n}
            continue
        m = re.match(r"^### (P-[0-9]{3,4})\s*$", line)
        if m:
            current = m.group(1)
            if current in entries:
                errors.append("docs/PROBLEMS.md:%d: %s has two sections" % (n, current))
            entries[current] = {"fields": {}, "line": n}
            field = None
            continue
        if current is None:
            continue
        m = re.match(r"^- \*\*([a-z ]+):\*\*\s*(.*)$", line)
        if m:
            field = m.group(1)
            entries[current]["fields"][field] = m.group(2).strip()
            continue
        if field and line.startswith("  ") and line.strip():
            entries[current]["fields"][field] += " " + line.strip()
        elif not line.strip():
            field = None
    for pid in sorted(set(index) | set(entries)):
        if pid == "P-000":
            errors.append("docs/PROBLEMS.md: P-000 is the self-tests' made-up problem and never an entry")
        if pid not in entries:
            errors.append("docs/PROBLEMS.md: %s is in the index but has no section \"### %s\"" % (pid, pid))
            continue
        if pid not in index:
            errors.append("docs/PROBLEMS.md: %s has a section but no line in the index" % pid)
            continue
        e = entries[pid]
        e["kind"] = index[pid]["kind"]
        e["index_state"] = index[pid]["state"]
        if e["kind"] not in KINDS:
            errors.append("docs/PROBLEMS.md: %s: kind \"%s\" is not one of %s"
                          % (pid, e["kind"], " ".join(sorted(KINDS))))
        for f in FIELDS:
            if not e["fields"].get(f):
                errors.append("docs/PROBLEMS.md: %s has no field \"%s\"" % (pid, f))
        state = e["fields"].get("state", "")
        if state and not e["index_state"].split(" (")[0].rstrip(".") == state.split(" (")[0].rstrip("."):
            errors.append("docs/PROBLEMS.md: %s: the index says \"%s\", the entry's state \"%s\""
                          % (pid, e["index_state"], state))
        if state and not re.match(r"^(open|\u2705 fixed in [0-9a-f]{7,}|not a problem|\u274c still not fixed)", state):
            errors.append("docs/PROBLEMS.md: %s: state \"%s\" is not open / \u2705 fixed in <commit> / not a problem "
                          "(why) / \u274c still not fixed" % (pid, state))
    for n, line in enumerate(lines, 1):
        if PRIVATE_RE.search(line):
            errors.append("docs/PROBLEMS.md:%d: an absolute path of a PC in the public file: %s" % (n, line.strip()))
    return entries


def is_open(entry):
    return entry.get("fields", {}).get("state", "").startswith("open")


def entry_tests(entry):
    """(tests named in backticks, whether the field says none)."""
    value = entry.get("fields", {}).get("test", "")
    return TEST_NAME_RE.findall(value), value.startswith("none")


def read_tests(path, errors):
    tests = {}
    if not os.path.isfile(path):
        errors.append("%s does not exist (the configure step writes it: configure the build first)" % path)
        return tests
    for line in read(path).splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split()
        tests[parts[0]] = set(parts[1].split(",")) if len(parts) > 1 else set()
    return tests


def scan_markers(repo):
    """{P-NNN: [where]} of the markers of the scripts and the KNOWN_PROBLEM of the test files under tests/."""
    found = {}
    for root, _dirs, files in os.walk(os.path.join(repo, "tests")):
        for name in files:
            path = os.path.join(root, name)
            rel = os.path.relpath(path, repo).replace(os.sep, "/")
            if name.endswith(".txt"):
                regex = MARKER_RE
            elif name.endswith(".cmake") or name == "CMakeLists.txt":
                regex = CMAKE_KNOWN_RE
            else:
                continue
            try:
                text = read(path)
            except UnicodeDecodeError:
                continue
            for n, line in enumerate(text.splitlines(), 1):
                for m in regex.finditer(line) if regex is CMAKE_KNOWN_RE else [regex.match(line)]:
                    if m and m.group(1) != "P-000":
                        found.setdefault(m.group(1), []).append("%s:%d" % (rel, n))
    return found


def check_checklist(status_text, entries, tests, errors):
    """The checklist section of docs/STATUS.md; returns the number of its lines."""
    m = re.search(r"^## Checklist \(phase 6\)\s*$", status_text, re.M)
    if not m:
        errors.append("docs/STATUS.md has no section \"## Checklist (phase 6)\"")
        return 0
    rest = status_text[m.end():]
    end = re.search(r"^## ", rest, re.M)
    section = rest[:end.start()] if end else rest
    count = 0
    header = None
    for line in section.splitlines():
        if not line.startswith("|"):
            header = None
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if header is None:
            header = [c.lower() for c in cells]
            continue
        if set(line.replace("|", "").strip()) <= set("-: "):
            continue
        if "id" not in header or "state" not in header or not any(h.startswith("test") for h in header):
            continue
        if len(cells) != len(header):
            errors.append("docs/STATUS.md checklist: a line has %d cells, its table %d: %s"
                          % (len(cells), len(header), line))
            continue
        row = dict(zip(header, cells))
        test_cell = next(cells[i] for i, h in enumerate(header) if h.startswith("test"))
        lid = row["id"]
        state = row["state"]
        count += 1
        if not state.startswith(STATES):
            errors.append("docs/STATUS.md checklist %s: state \"%s\" is not green (<commit>) / known problem P-NNN / "
                          "not tested: ...; code compared: ... / code compared only / to do (<who>)" % (lid, state))
            continue
        if state.startswith("not tested: ") and "; code compared: " not in state:
            errors.append("docs/STATUS.md checklist %s: \"%s\" does not say what of its code was compared: "
                          "not tested: <what was tried>; code compared: <what>" % (lid, state))
        if state.startswith("green") and not re.match(r"^green \([0-9a-f]{7,}\)", state):
            errors.append("docs/STATUS.md checklist %s: \"%s\" needs the commit: green (<commit>)" % (lid, state))
        if state.startswith("known problem") and not ID_RE.search(state):
            errors.append("docs/STATUS.md checklist %s: \"%s\" names no P-NNN" % (lid, state))
        for pid in ID_RE.findall(line):
            if pid not in entries or not is_open(entries[pid]):
                errors.append("docs/STATUS.md checklist %s names %s, which is no open entry of docs/PROBLEMS.md"
                              % (lid, pid))
        if state.startswith("to do ("):
            continue
        for name in TEST_NAME_RE.findall(test_cell):
            if name not in tests:
                errors.append("docs/STATUS.md checklist %s names the test %s, which this build does not have"
                              % (lid, name))
    return count


def check(repo, tests_path):
    errors = []
    problems_path = os.path.join(repo, "docs", "PROBLEMS.md")
    if not os.path.isfile(problems_path):
        return ["docs/PROBLEMS.md does not exist"], ""
    entries = parse_problems(read(problems_path), errors)
    tests = read_tests(tests_path, errors)
    # the markers name open entries
    markers = scan_markers(repo)
    for pid, where in sorted(markers.items()):
        if pid not in entries:
            errors.append("%s: the marker names %s, which docs/PROBLEMS.md does not have" % (where[0], pid))
        elif not is_open(entries[pid]):
            errors.append("%s: the marker names %s, whose entry is not open (%s): make it an expect line"
                          % (where[0], pid, entries[pid]["fields"].get("state", "")))
    # the open entries' tests exist and carry known_problem; every known_problem test is an open entry's
    named = set()
    for pid, e in sorted(entries.items()):
        if not is_open(e) or "fields" not in e:
            continue
        names, none = entry_tests(e)
        if not names and not none:
            errors.append("docs/PROBLEMS.md: %s's test field names no test in backticks and does not say \"none (why)\""
                          % pid)
        if none and not re.match(r"^none \(.+\)", e["fields"].get("test", "")):
            errors.append("docs/PROBLEMS.md: %s's test field says none but not why: \"none (<why>)\"" % pid)
        for name in names:
            named.add(name)
            if tests and name not in tests:
                errors.append("docs/PROBLEMS.md: %s names the test %s, which this build does not have" % (pid, name))
            elif tests and "known_problem" not in tests[name] and "off" not in tests[name]:
                errors.append("docs/PROBLEMS.md: %s names the test %s, which has no label known_problem (a marker "
                              "in its script, or the label where it is added)" % (pid, name))
    for name, labels in sorted(tests.items()):
        if "known_problem" in labels and name not in named:
            errors.append("the test %s has the label known_problem, but no open entry of docs/PROBLEMS.md names it"
                          % name)
    # the checklist
    status_path = os.path.join(repo, "docs", "STATUS.md")
    lines = check_checklist(read(status_path), entries, tests, errors) if os.path.isfile(status_path) else 0
    n_open = sum(1 for e in entries.values() if is_open(e))
    summary = "%d entries (%d open), %d marker IDs, %d tests, %d checklist lines" % (
        len(entries), n_open, len(markers), len(tests), lines)
    return errors, summary


# ----------------------------------------------------------------------------------------------------------------------
# --self-test: made-up files in a scratch folder (no game material): a correct set passes, each broken one fails with
# its message.
GOOD_PROBLEMS = """# Problems

## Index

| id | kind | area | found by | state |
|---|---|---|---|---|
| [P-101](#p-101) | B | a | b | open |
| [P-102](#p-102) | D | a | b | open |
| [P-103](#p-103) | B | a | b | \u2705 fixed in abcdef1 |

## Problems

### P-101

- **found:** today
- **reproduce:** run it
- **expected:** right
- **seen:** wrong
- **how sure:** twice
- **evidence:** kept outside the repository
- **test:** `scenario_a` (its marker)
- **state:** open

### P-102

- **found:** today
- **reproduce:** run it
- **expected:** fast
- **seen:** slow
- **how sure:** once
- **evidence:** kept outside the repository
- **test:** none (a real-time cost)
- **state:** open

### P-103

- **found:** today
- **reproduce:** run it
- **expected:** right
- **seen:** wrong
- **how sure:** twice
- **evidence:** kept outside the repository
- **test:** `scenario_b`
- **state:** \u2705 fixed in abcdef1
"""
GOOD_STATUS = """# Status

## Checklist (phase 6)

| id | what is checked | test(s) | kind | state |
|---|---|---|---|---|
| X-01 | a | `scenario_a` | E | known problem P-101 |
| X-02 | b | `scenario_b` | E | green (abcdef1) |
| X-03 | c | `scenario_new` (to be written) | R | to do (gp) |
| X-04 | d | none | R | code compared only |
| X-05 | e | none | R+E | not tested: the best result; code compared: the rewards |

## Next
"""
GOOD_TESTS = "# tests\nscenario_a full,known_problem\nscenario_b full,quick\n"
GOOD_SCRIPT = ("# known-problem: P-101 expect: right\n# known-problem: P-101 shows: wrong\n"
               "# known-problem: P-000 shows: x\n100 !end\n")
# (0.10.0) four-digit IDs: an open entry P-1001 named by the checklist
FOUR_DIGIT_PROBLEMS = GOOD_PROBLEMS.replace(
    "| [P-103](#p-103) | B | a | b | \u2705 fixed in abcdef1 |\n",
    "| [P-103](#p-103) | B | a | b | \u2705 fixed in abcdef1 |\n| [P-1001](#p-1001) | T | a | b | open |\n") + """
### P-1001

- **found:** today
- **reproduce:** run it
- **expected:** right
- **seen:** wrong
- **how sure:** once
- **evidence:** kept outside the repository
- **test:** none (a made-up problem)
- **state:** open
"""
FOUR_DIGIT_STATUS = GOOD_STATUS.replace("\n\n## Next", "\n| X-06 | f | none | R | known problem P-1001 |\n\n## Next")


def self_test(folder):
    cases = [
        ("good", {}, None),
        ("marker_unknown", {"script": GOOD_SCRIPT + "# known-problem: P-104 shows: x\n"},
         "names P-104, which docs/PROBLEMS.md does not have"),
        ("marker_closed", {"script": GOOD_SCRIPT + "# known-problem: P-103 shows: x\n"},
         "whose entry is not open"),
        ("test_missing", {"tests": "# tests\nscenario_b full\n"},
         "names the test scenario_a, which this build does not have"),
        ("label_missing", {"tests": "# tests\nscenario_a full\nscenario_b full\n"}, "which has no label known_problem"),
        ("label_unnamed", {"tests": GOOD_TESTS + "scenario_c full,known_problem\n"},
         "the test scenario_c has the label known_problem, but no open entry"),
        ("field_missing", {"problems": GOOD_PROBLEMS.replace("- **how sure:** once\n", "")},
         "P-102 has no field \"how sure\""),
        ("kind_bad", {"problems": GOOD_PROBLEMS.replace("| D | a |", "| Q | a |")}, "kind \"Q\""),
        ("index_missing", {"problems": GOOD_PROBLEMS.replace("| [P-102](#p-102) | D | a | b | open |\n", "")},
         "P-102 has a section but no line in the index"),
        ("state_differs", {"problems": GOOD_PROBLEMS.replace(
            "| [P-102](#p-102) | D | a | b | open |", "| [P-102](#p-102) | D | a | b | \u274c still not fixed |")},
         "the index says \"\u274c still not fixed\""),
        ("state_unmarked", {"problems": GOOD_PROBLEMS.replace("| \u2705 fixed in abcdef1 |", "| fixed in abcdef1 |")
                            .replace("- **state:** \u2705 fixed in abcdef1", "- **state:** fixed in abcdef1")},
         "is not open / \u2705 fixed in <commit>"),
        ("private_path", {"problems": GOOD_PROBLEMS.replace("- **seen:** slow", "- **seen:** slow in Z:/somewhere")},
         "an absolute path of a PC"),
        ("none_why", {"problems": GOOD_PROBLEMS.replace("none (a real-time cost)", "none")}, "says none but not why"),
        ("checklist_state", {"status": GOOD_STATUS.replace("code compared only", "fine")}, "state \"fine\""),
        ("checklist_test", {"status": GOOD_STATUS.replace("`scenario_b`", "`scenario_z`")},
         "names the test scenario_z, which this build does not have"),
        ("checklist_problem", {"status": GOOD_STATUS.replace("known problem P-101", "known problem P-103")},
         "names P-103, which is no open entry"),
        ("checklist_commit", {"status": GOOD_STATUS.replace("green (abcdef1)", "green")}, "needs the commit"),
        # (0.8.1) a "not tested" line says what of its code was compared; the old state words are gone
        ("not_tested_code", {"status": GOOD_STATUS.replace("; code compared: the rewards", "")},
         "does not say what of its code was compared"),
        ("not_reachable_old", {"status": GOOD_STATUS.replace("not tested: the best result",
                                                             "not reachable by our tools: the best result")},
         "state \"not reachable by our tools"),
        ("cmake_known", {"cmake": "add_test(NAME x COMMAND y -DKNOWN_PROBLEM=P-105)\n"},
         "names P-105, which docs/PROBLEMS.md does not have"),
        # (0.8.0) a sweep test the build leaves out ("sweep,off") may be named by an open entry and the checklist
        ("sweep_off", {"tests": "# tests\nscenario_a sweep,off\nscenario_b full,quick\n"}, None),
        ("sweep_missing", {"tests": "# tests\nscenario_b full,quick\n",
                           "status": GOOD_STATUS.replace("| X-04 | d | none |", "| X-04 | d | `scenario_s` |")},
         "names the test scenario_a, which this build does not have"),
        # (0.10.0) IDs have three or four digits; a five-digit one is no ID (not even the four-digit ID inside it)
        ("four_digit", {"problems": FOUR_DIGIT_PROBLEMS, "status": FOUR_DIGIT_STATUS}, None),
        ("five_digit_checklist", {"problems": FOUR_DIGIT_PROBLEMS,
                                  "status": FOUR_DIGIT_STATUS.replace("known problem P-1001", "known problem P-10011")},
         "names no P-NNN"),
        ("five_digit_index", {"problems": FOUR_DIGIT_PROBLEMS.replace("P-1001", "P-10011").replace("p-1001", "p-10011"),
                              "status": GOOD_STATUS},
         "an index line is not"),
    ]
    failed = 0
    for name, change, want in cases:
        repo = os.path.join(folder, name)
        for sub in ("docs", os.path.join("tests", "scenarios"), os.path.join("tests", "cmake")):
            os.makedirs(os.path.join(repo, sub), exist_ok=True)
        files = {
            os.path.join(repo, "docs", "PROBLEMS.md"): change.get("problems", GOOD_PROBLEMS),
            os.path.join(repo, "docs", "STATUS.md"): change.get("status", GOOD_STATUS),
            os.path.join(repo, "tests", "scenarios", "a.txt"): change.get("script", GOOD_SCRIPT),
            os.path.join(repo, "tests", "cmake", "x.cmake"): change.get("cmake", "# nothing\n"),
            os.path.join(repo, "fzgx_tests.txt"): change.get("tests", GOOD_TESTS),
        }
        for path, text in files.items():
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
        errors, _ = check(repo, os.path.join(repo, "fzgx_tests.txt"))
        if want is None:
            ok = not errors
        else:
            ok = any(want in e for e in errors)
        print("self-test %-18s %s%s" % (name, "ok" if ok else "FAILED", "" if ok else ": " + "; ".join(errors)
                                       if errors else ": no error (expected: %s)" % want))
        failed += 0 if ok else 1
    if failed:
        print("problems_list self-test: %d of %d cases failed" % (failed, len(cases)))
        return 1
    print("problems_list self-test: ok (%d cases)" % len(cases))
    return 0


def main():
    sys.stdout.reconfigure(errors="backslashreplace")  # the states hold \u2705 / \u274c
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--repo", help="the source folder")
    ap.add_argument("--tests", help="<build>/fzgx_tests.txt")
    ap.add_argument("--self-test", metavar="FOLDER", help="check the checker on made-up files in FOLDER")
    a = ap.parse_args()
    if a.self_test:
        return self_test(a.self_test)
    if not a.repo or not a.tests:
        ap.error("--repo and --tests are needed")
    errors, summary = check(a.repo, a.tests)
    if errors:
        for e in errors:
            print("problems_list: " + e)
        print("problems_list: %d problems with the problem list (%s)" % (len(errors), summary))
        return 1
    print("problems_list: ok (%s)" % summary)
    return 0


if __name__ == "__main__":
    sys.exit(main())
