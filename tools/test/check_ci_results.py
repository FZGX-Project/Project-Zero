"""Checks the results of the ci tests (the label ci, tests/ci_tests.cmake): every ci test ran and passed.

    python -I tools/test/check_ci_results.py <build> <junit file>
    python -I tools/test/check_ci_results.py --self-test <scratch folder>

<build>/fzgx_ci_tests.txt (written by the configure step) names the ci tests; <junit file> is what
`ctest -L "^ci$" --output-junit <junit file>` wrote. ctest counts a skipped test as passed ("100% tests passed"), so a
test that skipped because something was missing would go unnoticed: this check fails when
- a ci test is missing from the results (it did not run, or ran under another name),
- a ci test was skipped or not run,
- a ci test failed,
- the results hold a test that is not a ci test (ctest -L "^ci$" ran something else),
- the list or the results hold no test at all.
Prints "check_ci_results: ok (N ci tests passed)" (exit code 0) or every problem (exit code 1); 2 for a file that
cannot be read. --self-test checks the rules with made-up results in <scratch folder> (made if missing; only files of
its own are written there).
"""
import os
import sys
import xml.etree.ElementTree as ET

LIST_NAME = "fzgx_ci_tests.txt"


def read_list(path):
    names = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                names.append(line)
    return names


def read_results(path):
    """{test name: (state, detail)}; state passed / failed / skipped (ctest's notrun and disabled count as skipped)."""
    root = ET.parse(path).getroot()
    results = {}
    for case in root.iter("testcase"):
        name = case.get("name", "")
        status = case.get("status", "")
        if case.find("skipped") is not None or status in ("notrun", "disabled"):
            node = case.find("skipped")
            detail = node.get("message", "") if node is not None else status
            results[name] = ("skipped", detail)
        elif case.find("failure") is not None or case.find("error") is not None or status not in ("run", ""):
            node = case.find("failure")
            if node is None:
                node = case.find("error")
            detail = node.get("message", "") if node is not None else status
            results[name] = ("failed", detail)
        else:
            results[name] = ("passed", "")
    return results


def check(names, results):
    problems = []
    if not names:
        problems.append("the list of ci tests is empty")
    if not results:
        problems.append("the results hold no test")
    for name in names:
        if name not in results:
            problems.append(f"{name}: missing from the results")
            continue
        state, detail = results[name]
        if state == "skipped":
            problems.append(f"{name}: skipped or not run ({detail})")
        elif state == "failed":
            problems.append(f"{name}: failed ({detail})")
    listed = set(names)
    for name in sorted(results):
        if name not in listed:
            problems.append(f"{name}: in the results but not a ci test")
    return problems


def run(build, junit):
    list_path = os.path.join(build, LIST_NAME)
    try:
        names = read_list(list_path)
    except OSError as e:
        print(f"check_ci_results: cannot read {list_path}: {e}")
        return 2
    try:
        results = read_results(junit)
    except (OSError, ET.ParseError) as e:
        print(f"check_ci_results: cannot read {junit}: {e}")
        return 2
    problems = check(names, results)
    if problems:
        for p in problems:
            print(f"check_ci_results: FAILED: {p}")
        print(f"check_ci_results: {len(problems)} problems ({len(names)} ci tests listed, {len(results)} results)")
        return 1
    print(f"check_ci_results: ok ({len(names)} ci tests passed)")
    return 0


def self_test(folder):
    os.makedirs(folder, exist_ok=True)
    build = os.path.join(folder, "build")
    os.makedirs(build, exist_ok=True)
    with open(os.path.join(build, LIST_NAME), "w", encoding="utf-8") as f:
        f.write("# made-up list\nalpha\nbeta\ngamma\n")
    passed = '<testcase name="{0}" classname="{0}" time="0.1" status="run"><system-out/></testcase>'
    skipped = ('<testcase name="{0}" classname="{0}" time="0" status="notrun">'
               '<skipped message="Skipped"/><system-out/></testcase>')
    failed = ('<testcase name="{0}" classname="{0}" time="0.1" status="fail">'
              '<failure message="Failed"/><system-out/></testcase>')
    disabled = '<testcase name="{0}" classname="{0}" time="0" status="disabled"><system-out/></testcase>'
    cases = [
        ("all passed", [passed.format(n) for n in ("alpha", "beta", "gamma")], 0),
        ("one skipped", [passed.format("alpha"), skipped.format("beta"), passed.format("gamma")], 1),
        ("one not run (status only)", [passed.format("alpha"), disabled.format("beta"), passed.format("gamma")], 1),
        ("one failed", [passed.format("alpha"), passed.format("beta"), failed.format("gamma")], 1),
        ("one missing", [passed.format("alpha"), passed.format("beta")], 1),
        ("one extra", [passed.format(n) for n in ("alpha", "beta", "gamma", "delta")], 1),
        ("no results", [], 1),
    ]
    bad = []
    for i, (what, testcases, want) in enumerate(cases):
        path = os.path.join(folder, f"case{i}.xml")
        with open(path, "w", encoding="utf-8") as f:
            f.write('<?xml version="1.0" encoding="UTF-8"?>\n<testsuite name="x" tests="%d">\n%s\n</testsuite>\n'
                    % (len(testcases), "\n".join(testcases)))
        got = run(build, path)
        print(f"check_ci_results self-test: {what}: exit {got} (want {want})")
        if got != want:
            bad.append(what)
    # an empty list fails even with results
    with open(os.path.join(build, LIST_NAME), "w", encoding="utf-8") as f:
        f.write("# made-up list, empty\n")
    path = os.path.join(folder, "case_empty_list.xml")
    with open(path, "w", encoding="utf-8") as f:
        f.write('<testsuite name="x" tests="1">%s</testsuite>\n' % passed.format("alpha"))
    got = run(build, path)
    print(f"check_ci_results self-test: empty list: exit {got} (want 1)")
    if got != 1:
        bad.append("empty list")
    # a file that is no XML
    path = os.path.join(folder, "case_broken.xml")
    with open(path, "w", encoding="utf-8") as f:
        f.write("<testsuite name=")
    got = run(build, path)
    print(f"check_ci_results self-test: broken results file: exit {got} (want 2)")
    if got != 2:
        bad.append("broken results file")
    if bad:
        print("check_ci_results self-test: FAILED: " + ", ".join(bad))
        return 1
    print("check_ci_results self-test: ok")
    return 0


def main(argv):
    if len(argv) == 3 and argv[1] == "--self-test":
        return self_test(argv[2])
    if len(argv) == 3:
        return run(argv[1], argv[2])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
