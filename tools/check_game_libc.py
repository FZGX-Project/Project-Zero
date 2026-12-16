#!/usr/bin/env python3
"""The game code calls main.dol's own C library functions where their results reach the game, never the host's
(docs/CODING.md; ctest game_libc_guard).

The host's rand and qsort give other numbers and other orders of equal elements than the console's (MSL: main.dol
0x80082908, 0x8008279C), and Windows and Linux differ from each other too. The game code uses dol/msl_stdlib.h
(msl_rand, msl_qsort) instead, so this fails on every use of the names qsort, rand and srand, and of the C libraries'
variants of them (qsort_s, qsort_r, rand_s, rand_r), in src/game (*.c, *.h and the *.inc files they include) outside
dol/msl_stdlib.c (which may use the plain names, not the variants), after taking out comments, strings and character
constants (a name in a comment is fine; a call, a function pointer or a #define of them is not).

It also knows the C library calls of the game code whose results could differ between C libraries but are left to
the host, and fails when one of them is used anywhere else, so that a new one is looked at:
  - atof in main/rep_memcard.c (2: a replay caption's wait times, read from the disc's text) and sscanf in
    movie/movie.c (1: a caption line's numbers and text): the float parsing of MSL and of the host can differ in the
    last bit of a float; Windows's UCRT and Linux's glibc are both correctly rounded, so only a C library that is not
    would differ (to check for Linux, 0.10.0);
  - bsearch in main/sel_static_disp.c (1): the keys of its table are unique, so every C library finds the same element.
  The other random-number, float-parsing and search functions of the C libraries (WATCHED) are not used at all.

  check_game_libc.py [--repo DIR]      exit code 0 = clean, 1 = a use to look at
  check_game_libc.py --self-test DIR   the checker on a made-up tree written into DIR (ctest game_libc_guard_selftest):
                                       every planted use found (the variants, an .inc file), no name that only starts
                                       or ends like one (rand_seed, msl_rand, p->qsort_s), nothing in comments
"""
import argparse
import os
import re
import sys

# names that only main.dol's own functions may be (dol/msl_stdlib.h), with the file that implements them
FORBIDDEN = ("qsort", "rand", "srand")
# the host C libraries' own variants of them (UCRT qsort_s / rand_s, glibc and BSD qsort_r, POSIX rand_r): the host's
# numbers and orders too, so forbidden as well; {variant: the name main.dol's replacement stands for}
VARIANTS = {"qsort_s": "qsort", "qsort_r": "qsort", "rand_s": "rand", "rand_r": "rand"}
OWN_FILE = "dol/msl_stdlib.c"
# host C library functions left in the game code: {name: {file under src/game: number of uses}}, see the docstring
KNOWN = {
    "atof": {"main/rep_memcard.c": 2},
    "sscanf": {"movie/movie.c": 1},
    "bsearch": {"main/sel_static_disp.c": 1},
}
# C library functions whose results can differ between C libraries: allowed only where KNOWN lists them (with the
# C libraries' variants: the _s and _l forms of UCRT, the _r and 48 families of POSIX / glibc)
WATCHED = ("atof", "strtod", "strtof", "strtold", "sscanf", "vsscanf", "bsearch", "random", "srandom", "drand48",
           "lrand48", "mrand48", "erand48", "nrand48", "jrand48", "srand48", "seed48", "lcong48", "random_r",
           "srandom_r", "drand48_r", "lrand48_r", "sscanf_s", "vsscanf_s", "bsearch_s", "_atof_l", "_strtod_l",
           "_strtof_l", "_sscanf_l", "strtod_l", "strtof_l")
# the source files of the game code that are read (.inc: tables and code pulled in by #include)
SOURCE_TYPES = (".c", ".h", ".inc")
# a whole name (not part of a longer one such as msl_rand or rand_seed, not a member after "." or "->"); the longest
# names first so that the alternation names the variant itself
NAME = re.compile(r"(?<![\w.>])(" + "|".join(sorted(FORBIDDEN + tuple(VARIANTS) + WATCHED, key=len, reverse=True)) +
                  r")\b")


def strip_code(text):
    """The text with comments, string literals and character constants replaced by spaces (newlines kept)."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = end
        elif text.startswith("//", i):
            end = text.find("\n", i)
            end = n if end < 0 else end
            out.append(" " * (end - i))
            i = end
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def scan(game, known):
    """(problem lines, {(name, file): [file:line, ...]} of the watched uses, number of files read) of the game code
    under `game` (src/game), with `known` as KNOWN."""
    problems = []
    counts = {}
    files = 0
    for root, dirs, names in os.walk(game):
        dirs.sort()
        for name in sorted(names):
            if not name.endswith(SOURCE_TYPES):
                continue
            path = os.path.join(root, name)
            rel = os.path.relpath(path, game).replace(os.sep, "/")
            files += 1
            with open(path, encoding="utf-8", errors="replace") as f:
                code = strip_code(f.read())
            for number, line in enumerate(code.split("\n"), 1):
                for m in NAME.finditer(line):
                    fn = m.group(1)
                    where = f"src/game/{rel}:{number}"
                    base = VARIANTS.get(fn, fn)
                    if base in FORBIDDEN:
                        if rel != OWN_FILE or fn != base:
                            own = "main.dol never seeds rand (no srand)" if base == "srand" else f"msl_{base}"
                            problems.append(f"{where}: {fn}: the host's {fn}; use main.dol's own (dol/msl_stdlib.h: "
                                            f"{own})")
                    else:
                        counts.setdefault((fn, rel), []).append(where)
    for (fn, rel), wheres in sorted(counts.items()):
        allowed = known.get(fn, {}).get(rel, 0)
        if len(wheres) != allowed:
            problems.append(f"{', '.join(wheres)}: {fn}: {len(wheres)} use(s) where {allowed} are known; a C library "
                            f"function whose result can differ between C libraries (check_game_libc.py: look at it and "
                            f"list it in KNOWN with the reason)")
    for fn, per_file in sorted(known.items()):
        for rel, allowed in sorted(per_file.items()):
            if (fn, rel) not in counts:
                problems.append(f"src/game/{rel}: {fn}: listed as known ({allowed}) but not used any more: update "
                                f"KNOWN")
    return problems, counts, files


# --self-test: a made-up game tree (no disc bytes, nothing of the real tree) and the problems it must give, as
# (file under src/game, line, name); every other line must pass
SELF_TEST_FILES = {
    "dol/msl_stdlib.c": "/* the own file may define and call the plain names */\n"
                        "int rand(void) { return 0; }\n"
                        "void qsort(void* b, int n, int s, int (*c)(const void*, const void*)) { (void)rand(); }\n"
                        "int f(void) { int v; return rand_s(&v); }\n",
    "main/variants.c": "void sort_cars(void) {\n"
                       "    qsort_s(base, n, size, compare, context);\n"
                       "    qsort_r(base, n, size, compare, context);\n"
                       "}\n"
                       "int roll(void) { unsigned v; rand_s(&v); return rand_r(&seed) + rand (); }\n"
                       "void (*sorter)(void) = (void (*)(void))qsort;\n",
    "main/table.inc": "    qsort(list, 4, sizeof(int), by_value),\n"
                      "    srand48(7), random_r(&state, &out),\n",
    "main/clean.c": "/* qsort_s, rand_s and qsort in a comment */\n"
                    "static const char* text = \"rand_s(&v) qsort_r\";\n"
                    "int rand_x, rand_key, rand_seed, msl_rand_count;\n"
                    "int g(void) { return msl_rand() + car.rand_x + p->qsort_s; }\n"
                    "void h(void) { msl_qsort(list, 4, 4, by_value); }\n",
    "main/notes.txt": "qsort(...) in a file that is not code\n",
}
SELF_TEST_EXPECTED = {
    ("dol/msl_stdlib.c", 4, "rand_s"),
    ("main/variants.c", 2, "qsort_s"),
    ("main/variants.c", 3, "qsort_r"),
    ("main/variants.c", 5, "rand_s"),
    ("main/variants.c", 5, "rand_r"),
    ("main/variants.c", 5, "rand"),
    ("main/variants.c", 6, "qsort"),
    ("main/table.inc", 1, "qsort"),
    ("main/table.inc", 2, "srand48"),
    ("main/table.inc", 2, "random_r"),
}


def self_test(folder):
    """Writes the made-up tree under `folder`/src/game (overwriting earlier runs' files) and checks that scan() finds
    exactly SELF_TEST_EXPECTED; 0 = passed."""
    game = os.path.join(folder, "src", "game")
    for rel, text in SELF_TEST_FILES.items():
        path = os.path.join(game, *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    problems, _, files = scan(game, {})
    found = set()
    for p in problems:
        m = re.match(r"src/game/([^:]+):(\d+): (\w+): ", p)
        if m:
            found.add((m.group(1), int(m.group(2)), m.group(3)))
        else:
            for where in re.findall(r"src/game/([^:,]+):(\d+)", p):
                found.add((where[0], int(where[1]), re.search(r": (\w+): \d+ use", p).group(1)))
    ok = True
    for item in sorted(SELF_TEST_EXPECTED - found):
        print(f"FAILED: not found: src/game/{item[0]}:{item[1]}: {item[2]}")
        ok = False
    for item in sorted(found - SELF_TEST_EXPECTED):
        print(f"FAILED: found by mistake: src/game/{item[0]}:{item[1]}: {item[2]}")
        ok = False
    print(f"check_game_libc self-test: {files} made-up files read, {len(found)} use(s) found, "
          f"{len(SELF_TEST_EXPECTED)} expected: {'passed' if ok else 'FAILED'}")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument("--self-test", metavar="DIR", help="check the checker on a made-up tree written into DIR")
    args = ap.parse_args()
    if args.self_test:
        return self_test(args.self_test)
    problems, counts, files = scan(os.path.join(args.repo, "src", "game"), KNOWN)
    for p in problems:
        print(p)
    watched = sum(len(w) for w in counts.values())
    print(f"check_game_libc: {files} files of src/game; {watched} use(s) of the host C library functions it watches "
          f"({', '.join(f'{fn} {rel}' for fn, rel in sorted(counts))}); {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
