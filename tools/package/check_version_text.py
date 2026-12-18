"""Checks that a program file is the version it should be, in every place it names its version.

    python -I tools/package/check_version_text.py [--any-commit] [--no-resource] <ProjectZero.exe> <x.y.z[-rcN]>
    python -I tools/package/check_version_text.py --self-test

The program names its version twice: in its data as ASCII ("<x.y.z[-rcN]> <commit> <date>", src/app/version.cmake)
and in its version information as UTF-16 (Explorer's Properties > Details: the text x.y.z[-rcN] next to FileVersion and
ProductVersion, src/app/version_resource.h.in). This check passes only when
- an ASCII string is exactly "<version> <commit> <date>" (the commit 7 to 64 hex digits, never "-dirty"; with
  --any-commit, as the ctest app_version_text checks a development build, also "<hash>-dirty.<hash>" or "nogit");
- the UTF-16 text of the version is in the file (not with --no-resource: a program of a system without version
  information, Linux);
- no ASCII or UTF-16 string names another version with a release candidate's suffix (x.y.z-rcN): a release (no
  suffix) holds no "-rc" version at all, so a resource left over from a candidate's build fails here.
Prints "check_version_text: ok (...)" (exit code 0) or every problem (exit code 1); 2 for a file that cannot be read.
--self-test checks the rules on made-up bytes.
"""
import re
import sys

VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+(-rc[1-9][0-9]*)?$")
RC_RE = re.compile(r"[0-9]+\.[0-9]+\.[0-9]+-rc[0-9]+")


def ascii_strings(data, minlen=5):
    return [m.group().decode("ascii") for m in re.finditer(rb"[\x20-\x7e]{%d,}" % minlen, data)]


def utf16_strings(data, minlen=5):
    out = []
    for start in (0, 1):  # (a UTF-16 string may start at an odd offset of the file)
        for m in re.finditer(rb"(?:[\x20-\x7e]\x00){%d,}" % minlen, data[start:]):
            out.append(m.group().decode("utf-16-le"))
    return out


def check(data, version, any_commit=False, no_resource=False):
    problems = []
    if not VERSION_RE.match(version):
        return ["the expected version %r is not x.y.z or x.y.z-rcN" % version]
    commit = r"\S+" if any_commit else r"[0-9a-f]{7,64}"
    line_re = re.compile(r"^%s %s [0-9]{4}-[0-9]{2}-[0-9]{2}$" % (re.escape(version), commit))
    texts = ascii_strings(data)
    if not any(line_re.match(s) for s in texts):
        named = sorted({s for s in texts if re.match(r"^[0-9]+\.[0-9]+\.[0-9]+\S* \S+ [0-9]{4}-", s)})
        problems.append("no version text \"%s <commit> <date>\" (version texts found: %s)" % (
            version, ", ".join(named) or "none"))
    wide = utf16_strings(data)
    if version not in wide and not no_resource:
        problems.append("no UTF-16 text %s (the version information)" % version)
    for kind, strings in (("ASCII", texts), ("UTF-16", wide)):
        for s in sorted(set(strings)):
            for m in RC_RE.finditer(s):
                if m.group() != version:
                    problems.append("the %s string \"%s\" names the version %s" % (kind, s, m.group()))
    return problems


def self_test():
    def blob(ascii_line, wide_text, extra=b""):
        return (b"\x00\x01" + ascii_line.encode() + b"\x00\x7f" + b"\x00" + wide_text.encode("utf-16-le") +
                b"\x00\x00" + extra)

    cases = [
        ("release", blob("1.0.0 abcdef0 2026-12-20", "1.0.0"), "1.0.0", True),
        ("candidate", blob("1.0.0-rc1 abcdef0 2026-12-20", "1.0.0-rc1"), "1.0.0-rc1", True),
        ("long commit", blob("1.0.0 " + "a" * 40 + " 1999-12-31", "1.0.0"), "1.0.0", True),
        ("resource of the candidate", blob("1.0.0 abcdef0 2026-12-20", "1.0.0-rc1"), "1.0.0", False),
        ("a candidate's text left over", blob("1.0.0 abcdef0 2026-12-20", "1.0.0", "1.0.0-rc1".encode("utf-16-le")),
         "1.0.0", False),
        ("data of the candidate", blob("1.0.0-rc1 abcdef0 2026-12-20", "1.0.0"), "1.0.0", False),
        ("other candidate", blob("1.0.0-rc2 abcdef0 2026-12-20", "1.0.0-rc2"), "1.0.0-rc1", False),
        ("dirty", blob("1.0.0 abcdef0-dirty.123456 2026-12-20", "1.0.0"), "1.0.0", False),
        ("dirty, --any-commit", blob("1.0.0 abcdef0-dirty.123456 2026-12-20", "1.0.0"), "1.0.0", True),
        ("candidate left over, --any-commit", blob("1.0.0 nogit 1999-12-31", "1.0.0-rc1"), "1.0.0", False),
        ("no resource", blob("1.0.0 abcdef0 2026-12-20", "x"), "1.0.0", False),
        ("no resource, --no-resource", blob("1.0.0 abcdef0 2026-12-20", "x"), "1.0.0", True),
        ("candidate left over, --no-resource", blob("1.0.0 abcdef0 2026-12-20", "1.0.0-rc1"), "1.0.0", False),
        ("bad expectation", blob("1.0.0-beta abcdef0 1999-12-31", "1.0.0-beta"), "1.0.0-beta", False),
    ]
    failed = 0
    for name, data, version, want_ok in cases:
        problems = check(data, version, any_commit=name.endswith("--any-commit"),
                         no_resource=name.endswith("--no-resource"))
        ok = not problems
        print("check_version_text self-test: %s: %s (want %s)%s" % (
            name, "ok" if ok else "refused", "ok" if want_ok else "refused",
            "" if ok else ": " + problems[0]))
        if ok != want_ok:
            failed += 1
    print("check_version_text self-test: %s" % ("ok" if not failed else "FAILED"))
    return 0 if not failed else 1


def main(argv):
    if len(argv) == 2 and argv[1] == "--self-test":
        return self_test()
    any_commit = len(argv) > 1 and argv[1] == "--any-commit"
    if any_commit:
        argv = argv[:1] + argv[2:]
    no_resource = len(argv) > 1 and argv[1] == "--no-resource"
    if no_resource:
        argv = argv[:1] + argv[2:]
    if len(argv) != 3:
        print(__doc__)
        return 2
    try:
        with open(argv[1], "rb") as f:
            data = f.read()
    except OSError as e:
        print("check_version_text: cannot read %s: %s" % (argv[1], e))
        return 2
    problems = check(data, argv[2], any_commit, no_resource)
    for p in problems:
        print("check_version_text: %s: %s" % (argv[1], p))
    if problems:
        return 1
    print("check_version_text: ok (%s: the version %s in its data%s, no other candidate's version)" % (
        argv[1], argv[2], "" if no_resource else " and its version information"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
