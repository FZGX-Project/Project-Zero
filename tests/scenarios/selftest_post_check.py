"""The POST_CHECK of the known-problem markers' self-tests (tests/scenarios/run_scenario.cmake, tests/cmake/
v070_scaffold.cmake): python -I selftest_post_check.py [--wrong | --wrong-two] <OUT>/out.txt

Reads the run's standard output (out.txt, written by run_scenario.cmake right after the run). Without --wrong it
passes when the output has the memory card prompt's scene line and prints "post-check: ok (N lines read)"; with
--wrong it prints the difference "post-check: DIFF wrong value 15 (the rules say 20)" and fails (exit 1), as a rules
checker does that disagrees with the run; --wrong-two prints that difference and a second one, "post-check: DIFF a
second wrong value 7 (the rules say 9)", and fails.
"""
import sys


def main(argv):
    wrong = "--wrong" in argv
    wrong_two = "--wrong-two" in argv
    paths = [a for a in argv if not a.startswith("--")]
    if len(paths) != 1:
        print("usage: selftest_post_check.py [--wrong | --wrong-two] <out.txt>")
        return 2
    with open(paths[0], encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    if not any(line.startswith("scene: MD_TITLE / SMD_TITLE_MEMCARD") for line in lines):
        print("post-check: the memory card prompt's scene line is missing in " + paths[0])
        return 1
    if wrong or wrong_two:
        print("post-check: DIFF wrong value 15 (the rules say 20)")
        if wrong_two:
            print("post-check: DIFF a second wrong value 7 (the rules say 9)")
        return 1
    print("post-check: ok (%d lines read)" % len(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
