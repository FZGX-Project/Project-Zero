"""Keeps the documentation in step with the code (ctest docs_check, 0.9.0).

    python -I tools/test/check_docs.py [--repo <source folder>]
    python -I tools/test/check_docs.py --self-test <scratch folder>

Checks (each problem is printed as "<file>:<line>: (<rule>) <what is wrong>"):
(a) settings: every key of src/app/settings.cpp's fields() (the keys of settings.ini) is in docs/SETTINGS.md's table
    of the keys (under the heading "settings.ini, key by key"): a table line there that holds both `[section]` and
    `key` (each in backticks); other tables of the file (a list of the files and their sections) do not count.
    (README.md is written for players and only links to that table.)
(b) development switches: every FZGX_* name the program reads (a string literal "FZGX_..." in a source file of src) is
    in the table of docs/SETTINGS.md "Development switches (environment variables)" (its first column, in backticks),
    and every name of that table is still read by a source file.
(c) command line: every option parse() of src/app/main.cpp compares (a == "--name") and every option of the graphics
    table run_options() of src/app/settings.cpp is listed by usage() (what --help prints).
(d) progress: docs/progress.csv says every module's game functions are decompiled, its total row is the sum of the
    rows and is the game's 4813 functions, and no module has fewer distinct "@orig <module> 0x<address>" markers in
    src/game than the table says are decompiled.
(e) retired wording: none of RETIRED (wording the code has left behind) is in README.md, tools/package/HOW_TO_PLAY.txt,
    third_party/README.md or docs/*.md. A phrase matches with any spaces or line breaks between its words, upper or
    lower case, as whole words (not inside a longer word: "data to choose" holds no "a to choose").
(f) links: every relative link of the Markdown files (README.md, CONTRIBUTING.md, third_party/README.md,
    docs/*.md, docs/images/SCREENSHOTS.md, .github/ISSUE_TEMPLATE/*.md) names a file that exists and, with
    "#anchor", a heading of that file (GitHub's anchor rules) or an <a id=...> / <a name=...> in it. Template paths
    with <...> are left out.
A rule that finds nothing to check (no settings fields, no options, no FZGX_ names, no progress table) is a problem
too: the code moved and this script must follow it.
Prints "docs_check: ok (...)" or the problems (exit code 1). --self-test writes a made-up tree into the folder and
checks that every rule fires exactly where it must (and nowhere else); exit code 0 = passed.
"""
import argparse
import csv
import io
import os
import re
import sys

# The game's function count (the analysis of main.dol, main.rel and the menu modules; docs/ARCHITECTURE.md "What makes
# it different"): the total row of docs/progress.csv must say it.
GAME_FUNCTIONS = 4813
# Wording the code has left behind (rule (e)): an earlier state of the backends, the menus and the compilers, the
# gamepad's menu buttons by letter (the code uses the positions: ImGui's bottom face button chooses, the right one goes
# back, src/app/ui/ui.cpp; "A" is the right button on a Nintendo gamepad), and the text window of the console program
# that ProjectZero.exe was before 0.9.0 (a window program now: no text window beside the game's, src/app/console.h),
# and the in-game menu's promise that the game goes on exactly where it was (the Start of Back + Start reaches the
# game: in a race its own pause screen opens, docs/PROBLEMS.md P-970).
RETIRED = [
    "OpenGL 4.1 later",
    "Vulkan now, OpenGL later",
    "later Dear ImGui",
    "clang/gcc/MSVC",
    "A: choose, B: back",
    "A to choose, B to go back",
    "Closing either window ends the game",
    "opens next to the game window",
    "exactly where it was when you close",
    "close it, and the game goes on exactly where it was",
]
ENV_SECTION = "Development switches (environment variables)"
SETTINGS_KEYS_HEADING = "settings.ini, key by key"
SOURCE_TYPES = (".c", ".cpp", ".h", ".hpp", ".inc")
FIELD_RE = re.compile(r'\b(?:boolean|text|choice|number|key)\(\s*"(\w+)",\s*"(\w+)"')
ENV_RE = re.compile(r'"(FZGX_[A-Z0-9_]+)')
COMPARE_RE = re.compile(r'\ba == "(-[-A-Za-z0-9]+)"')
RUN_OPTION_RE = re.compile(r'\{"(--[-a-z0-9]+)",')
STRING_RE = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
ORIG_RE = re.compile(r"/\* @orig (\w+) 0x([0-9A-Fa-f]+) \*/")
LINK_RE = re.compile(r"\[[^\]]*\]\(([^)\s]+)\)|href=\"([^\"]+)\"|src=\"([^\"]+)\"")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
ANCHOR_TAG_RE = re.compile(r"<a\s+(?:id|name)=\"([^\"]+)\"")


class Problems:
    def __init__(self):
        self.items = []  # (file, line, rule, subject, text)

    def add(self, file, line, rule, subject, text):
        self.items.append((file, line, rule, subject, text))


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def function_body(text, signature):
    """The text of the function that starts with `signature` up to its closing brace at the start of a line, and the
    offset where it starts; (None, -1) if it is not there."""
    start = text.find(signature)
    if start < 0:
        return None, -1
    end = text.find("\n}\n", start)
    return (text[start:end + 2] if end >= 0 else text[start:]), start


def table_lines(text):
    """The Markdown table lines of a file as (line number, text)."""
    return [(n, line) for n, line in enumerate(text.splitlines(), 1) if line.lstrip().startswith("|")]


# ---- (a) settings
def settings_rows(text):
    """The table lines of docs/SETTINGS.md's table of the keys (under the heading SETTINGS_KEYS_HEADING, up to the
    next heading of its level or higher); None when that heading is not there. Other tables (a list of the files) do
    not count."""
    rows = []
    level = None
    for n, line in enumerate(text.splitlines(), 1):
        m = HEADING_RE.match(line)
        if m:
            if level is not None and len(m.group(1)) <= level:
                break
            if m.group(2).strip() == SETTINGS_KEYS_HEADING:
                level = len(m.group(1))
            continue
        if level is not None and line.lstrip().startswith("|"):
            rows.append((n, line))
    return rows if level is not None else None


def check_settings(repo, problems):
    src_rel = "src/app/settings.cpp"
    path = os.path.join(repo, src_rel)
    if not os.path.exists(path):
        problems.add(src_rel, 0, "a", "missing", "the settings model is not there: the checker must follow the code")
        return 0
    src = read(path)
    body, start = function_body(src, "std::vector<Field> make_fields()")
    fields = []
    if body:
        for m in FIELD_RE.finditer(body):
            fields.append((m.group(1), m.group(2), line_of(src, start + m.start())))
    if not fields:
        problems.add(src_rel, 0, "a", "none", "found no settings fields in make_fields(): the checker must follow the "
                     "code")
        return 0
    doc_rel, what = "docs/SETTINGS.md", "the table of the keys"
    doc_path = os.path.join(repo, doc_rel)
    rows = settings_rows(read(doc_path)) if os.path.exists(doc_path) else None
    if rows is None:
        problems.add(doc_rel, 0, "a", "place", f'{doc_rel} has no {what} (the heading "{SETTINGS_KEYS_HEADING}")')
        return len(fields)
    for section, key, line in fields:
        if not any(f"`[{section}]`" in row and f"`{key}`" in row for _, row in rows):
            problems.add(src_rel, line, "a", f"{doc_rel} [{section}] {key}",
                         f"settings.ini key [{section}] {key} is not in {doc_rel} ({what}: a table line with "
                         f"`[{section}]` and `{key}`)")
    return len(fields)


# ---- (b) development switches
def source_files(repo):
    for root, dirs, files in os.walk(os.path.join(repo, "src")):
        dirs.sort()
        for name in sorted(files):
            if name.endswith(SOURCE_TYPES):
                yield os.path.join(root, name)


def env_table(text):
    """{name: line} of the first column of the table under the heading ENV_SECTION, and whether the heading is there."""
    lines = text.splitlines()
    names = {}
    level = None
    for n, line in enumerate(lines, 1):
        m = HEADING_RE.match(line)
        if m:
            if level is not None and len(m.group(1)) <= level:
                break
            if m.group(2).strip() == ENV_SECTION:
                level = len(m.group(1))
            continue
        if level is not None and line.lstrip().startswith("|"):
            cells = line.strip().strip("|").split("|")
            for name in re.findall(r"`(FZGX_[A-Z0-9_]+)", cells[0] if cells else ""):
                names.setdefault(name, n)
    return names, level is not None


def check_env(repo, problems):
    read_names = {}
    for path in source_files(repo):
        text = read(path)
        rel = os.path.relpath(path, repo).replace(os.sep, "/")
        for m in ENV_RE.finditer(text):
            read_names.setdefault(m.group(1), (rel, line_of(text, m.start())))
    doc_rel = "docs/SETTINGS.md"
    doc_path = os.path.join(repo, doc_rel)
    documented, found = env_table(read(doc_path)) if os.path.exists(doc_path) else ({}, False)
    if not read_names:
        problems.add("src", 0, "b", "none", "found no FZGX_ name in a string of src: the checker must follow the code")
    if not found:
        problems.add(doc_rel, 0, "b", "heading", f'no heading "{ENV_SECTION}"')
    for name, (rel, line) in sorted(read_names.items()):
        if name not in documented:
            problems.add(rel, line, "b", name, f"{name} is read by the program but not in {doc_rel}'s table "
                         f'"{ENV_SECTION}"')
    for name, line in sorted(documented.items()):
        if name not in read_names:
            problems.add(doc_rel, line, "b", name, f"{name} is in the table but no source file of src reads it any "
                         "more")
    return len(read_names)


# ---- (c) command line
def check_options(repo, problems):
    main_rel = "src/app/main.cpp"
    main_path = os.path.join(repo, main_rel)
    if not os.path.exists(main_path):
        problems.add(main_rel, 0, "c", "missing", "the program's main file is not there: the checker must follow the "
                     "code")
        return 0
    src = read(main_path)
    usage_body, _ = function_body(src, "void usage()")
    parse_body, parse_start = function_body(src, "bool parse(int argc, char** argv, Options& o)")
    if not usage_body or not parse_body:
        problems.add(main_rel, 0, "c", "functions", "usage() or parse() not found: the checker must follow the code")
        return 0
    usage_text = "".join(STRING_RE.findall(usage_body))
    options = [(m.group(1), main_rel, line_of(src, parse_start + m.start())) for m in COMPARE_RE.finditer(parse_body)]
    settings_rel = "src/app/settings.cpp"
    settings_path = os.path.join(repo, settings_rel)
    if os.path.exists(settings_path):
        settings_src = read(settings_path)
        table, table_start = function_body(settings_src, "const std::vector<RunOption>& run_options()")
        for m in RUN_OPTION_RE.finditer(table or ""):
            options.append((m.group(1), settings_rel, line_of(settings_src, table_start + m.start())))
    if not options:
        problems.add(main_rel, 0, "c", "none", "found no option compared in parse(): the checker must follow the code")
    for option, rel, line in options:
        if not re.search(r"(?<![\w-])" + re.escape(option) + r"(?![\w-])", usage_text):
            problems.add(rel, line, "c", option, f"option {option} is accepted but usage() (--help) does not list it")
    return len(options)


# ---- (d) progress
def check_progress(repo, problems):
    rel = "docs/progress.csv"
    path = os.path.join(repo, rel)
    if not os.path.exists(path):
        problems.add(rel, 0, "d", "missing", "no progress table")
        return 0
    rows = list(csv.reader(io.StringIO(read(path))))
    if not rows or rows[0][:3] != ["module", "game_functions", "decompiled"]:
        problems.add(rel, 1, "d", "header", "the first line must be: module,game_functions,decompiled")
        return 0
    markers = {}
    for root, dirs, files in os.walk(os.path.join(repo, "src", "game")):
        for name in files:
            if name.endswith((".c", ".h", ".inc")):
                for m in ORIG_RE.finditer(read(os.path.join(root, name))):
                    markers.setdefault(m.group(1), set()).add(int(m.group(2), 16))
    sum_functions = sum_done = 0
    modules = 0
    total = None
    for n, row in enumerate(rows[1:], 2):
        if len(row) < 3 or not row[1].isdigit() or not row[2].isdigit():
            problems.add(rel, n, "d", "row", f"not a row of module, two numbers: {','.join(row)}")
            continue
        module, functions, done = row[0], int(row[1]), int(row[2])
        if module == "total":
            total = (n, functions, done)
            continue
        modules += 1
        sum_functions += functions
        sum_done += done
        if done != functions:
            problems.add(rel, n, "d", module, f"{module}: {done} of {functions} game functions decompiled")
        have = len(markers.get(module, ()))
        if have < done:
            problems.add(rel, n, "d", module + " markers", f"{module}: {done} decompiled, but only {have} distinct "
                         f"@orig {module} markers in src/game")
    if total is None:
        problems.add(rel, len(rows), "d", "total", "no total row")
    else:
        n, functions, done = total
        if (functions, done) != (sum_functions, sum_done):
            problems.add(rel, n, "d", "total", f"the total row ({functions}, {done}) is not the sum of the rows "
                         f"({sum_functions}, {sum_done})")
        if functions != GAME_FUNCTIONS:
            problems.add(rel, n, "d", "total count", f"the total says {functions} game functions, the game has "
                         f"{GAME_FUNCTIONS}")
    return modules


# ---- (e) retired wording
def wording_files(repo):
    files = ["README.md", "tools/package/HOW_TO_PLAY.txt", "third_party/README.md"]
    docs = os.path.join(repo, "docs")
    if os.path.isdir(docs):
        files += ["docs/" + f for f in sorted(os.listdir(docs)) if f.endswith(".md")]
    return [f for f in files if os.path.exists(os.path.join(repo, f))]


def check_wording(repo, problems):
    # whole words only: "data to choose, b to go back" is no "A to choose, B to go back"
    patterns = [(phrase, re.compile(r"(?<!\w)" + r"\s+".join(re.escape(w) for w in phrase.split()) + r"(?!\w)", re.I))
                for phrase in RETIRED]
    files = wording_files(repo)
    for rel in files:
        text = read(os.path.join(repo, rel))
        for phrase, pattern in patterns:
            for m in pattern.finditer(text):
                problems.add(rel, line_of(text, m.start()), "e", phrase, f'retired wording "{phrase}"')
    return len(files)


# ---- (f) links
def slug(text):
    t = text.strip().lower()
    t = re.sub(r"<[^>]+>", "", t)
    t = t.replace("`", "")
    t = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", t)
    t = re.sub(r"[^\w\- ]", "", t)
    return t.replace(" ", "-")


def anchors(path, cache):
    if path not in cache:
        result, counts, in_code = set(), {}, False
        if os.path.exists(path):
            for line in read(path).splitlines():
                if line.lstrip().startswith("```"):
                    in_code = not in_code
                    continue
                if in_code:
                    continue
                m = HEADING_RE.match(line)
                if m:
                    s = slug(m.group(2))
                    n = counts.get(s, 0)
                    counts[s] = n + 1
                    result.add(s if n == 0 else f"{s}-{n}")
                result.update(ANCHOR_TAG_RE.findall(line))
        cache[path] = result
    return cache[path]


def check_links(repo, problems):
    files = ["README.md", "CONTRIBUTING.md", "third_party/README.md", "docs/images/SCREENSHOTS.md"]
    for folder in ("docs", ".github/ISSUE_TEMPLATE"):
        path = os.path.join(repo, *folder.split("/"))
        if os.path.isdir(path):
            files += [folder + "/" + f for f in sorted(os.listdir(path)) if f.endswith(".md")]
    cache = {}
    links = 0
    for rel in files:
        path = os.path.join(repo, rel)
        if not os.path.exists(path):
            continue
        base = os.path.dirname(path)
        for n, line in enumerate(read(path).splitlines(), 1):
            for groups in LINK_RE.findall(line):
                target = next((g for g in groups if g), "")
                if not target or "<" in target or re.match(r"^[a-z]+:", target):
                    continue
                links += 1
                file_part, _, frag = target.partition("#")
                target_path = os.path.normpath(os.path.join(base, file_part)) if file_part else path
                if file_part and not os.path.exists(target_path):
                    problems.add(rel, n, "f", target, f"link to a file that is not there: {target}")
                    continue
                if frag and target_path.endswith(".md") and frag not in anchors(target_path, cache):
                    problems.add(rel, n, "f", target, f"link to an anchor that no heading makes: {target}")
    return links


def check(repo):
    problems = Problems()
    counts = {
        "settings keys": check_settings(repo, problems),
        "FZGX_ names": check_env(repo, problems),
        "options": check_options(repo, problems),
        "progress modules": check_progress(repo, problems),
        "files read for retired wording": check_wording(repo, problems),
        "relative links": check_links(repo, problems),
    }
    return problems, counts


# ---- --self-test: a made-up tree (nothing of the real one) and the problems it must give, as (rule, file, line,
# subject); every other line must pass
SELF_TEST_FILES = {
    "src/app/settings.cpp": (
        "std::vector<Field> make_fields() {\n"
        "  return {\n"
        '      boolean("launcher", "show_at_start", A::Live, "help", &Settings::show_launcher),\n'
        '      number("graphics", "window_width", A::Live, "help", 320, 16384, &Settings::window_width),\n'
        '      choice("graphics", "edge_smoothing", A::Live, "help", kNames, &Settings::edge_smoothing),\n'
        "  };\n"
        "}\n"
        "\n"
        "const std::vector<RunOption>& run_options() {\n"
        '  static const std::vector<RunOption> options = {{"--scaling", "scaling", ""}, };\n'
        '  static const std::vector<RunOption> more = {\n'
        '      {"--sharpening", "sharpening", "sharpening"},\n'
        "  };\n"
        "}\n"),
    "src/app/main.cpp": (
        "void usage() {\n"
        "  std::printf(\n"
        '      "  --disc FILE       your disc image\\n"\n'
        '      "  --console-colour M the colours\\n"\n'
        '      "  --help, -h        this list\\n"\n'
        '      "  --scaling M       the picture\\n", v);\n'
        "}\n"
        "\n"
        "bool parse(int argc, char** argv, Options& o) {\n"
        '    if (a == "--disc") o.disc = next();\n'
        '    else if (a == "--console") o.console = true;\n'
        '    else if (a == "--console-colour") o.c = next();\n'
        '    else if (a == "--help" || a == "-h") {\n'
        '    } else if (a == "--dump") o.dump = next();\n'
        "  return true;\n"
        "}\n"),
    "src/port/x/thing.cpp": (
        "// FZGX_IN_A_COMMENT is not read\n"
        'const char* e = std::getenv("FZGX_DOCUMENTED");\n'
        'const char* f = std::getenv("FZGX_NOT_DOCUMENTED");\n'
        "#ifdef FZGX_HEADER_GUARD_LIKE\n"
        "#endif\n"),
    "src/game/main/a.c": (
        "/* @orig main_rel 0x00000010 */\nvoid f(void) {}\n"
        "/* @orig main_rel 0x00000020 */\nvoid g(void) {}\n"
        "/* @orig main_rel 0x00000020 */\nvoid g_again(void) {}\n"
        "/* @orig title 0x00000100 */\nvoid t(void) {}\n"),
    "docs/progress.csv": (
        "module,game_functions,decompiled\n"
        "main_rel,2,2\n"
        "title,3,2\n"
        "sel,1,1\n"
        "total,6,5\n"),
    "README.md": (
        "# Readme\n"
        "\n"
        "<details>\n"
        "<summary>The settings file (settings.ini)</summary>\n"
        "\n"
        "| Section | Keys |\n"
        "|---|---|\n"
        "| `[launcher]` | `show_at_start` |\n"
        "| `[graphics]` | `window_width`, edge_smoothing without backticks |\n"
        "\n"
        "</details>\n"
        "\n"
        "| `[graphics]` | `edge_smoothing`: README.md's tables do not count for rule (a) |\n"
        "\n"
        "Rendered on Vulkan now, OpenGL\n"
        "later, see [the settings](docs/SETTINGS.md#graphics) and [nothing](docs/NOPE.md).\n"
        "A [bad anchor](docs/SETTINGS.md#no-such-heading), a [template](docs/images/<name>.png), [web](https://x.y).\n"),
    "docs/SETTINGS.md": (
        "# Settings\n"
        "\n"
        "## Graphics\n"
        "\n"
        "| file | what |\n"
        "|---|---|\n"
        "| `settings.ini` | `[graphics]` (`edge_smoothing`): another table than the keys' does not count |\n"
        "\n"
        "### settings.ini, key by key\n"
        "\n"
        "| section | key |\n"
        "|---|---|\n"
        "| `[launcher]` | `show_at_start` |\n"
        "| `[graphics]` | `window_width` |\n"
        "\n"
        "Gamepads: a to choose, b to go back.\n"
        "Pick the data to choose, b to go back; a big data: choose, b: backup (words that only contain a phrase).\n"
        "\n"
        "## Development switches (environment variables)\n"
        "\n"
        "| variable | what it does |\n"
        "|---|---|\n"
        "| `FZGX_DOCUMENTED=1` | something |\n"
        "| `FZGX_GONE` | read by nothing |\n"
        "\n"
        "## After\n"
        "\n"
        "| `FZGX_NOT_DOCUMENTED` | a table under another heading does not count |\n"),
    "docs/STATUS.md": (
        "# Status\n"
        "\n"
        "Built with clang/gcc/MSVC.\n"
        "\n"
        "## History\n"
        "\n"
        "Once: Vulkan now, OpenGL later (the whole file counts).\n"),
    "tools/package/HOW_TO_PLAY.txt": (
        "Menus: D-pad, A: choose,\n  B: back.\n"
        "A text window opens next to the\n  game window. Closing either\n  window ends the game.\n"),
    "third_party/README.md": "# Third party\n\nSee [the readme](../README.md#readme).\n",
    "docs/images/SCREENSHOTS.md": "Back to [the status](../STATUS.md#history).\n",
    "CONTRIBUTING.md": (
        "# Contributing\n\nBuild: [the settings](docs/SETTINGS.md#graphics); [gone](docs/BUILDING.md).\n"),
    ".github/ISSUE_TEMPLATE/bug_report.md": (
        "---\nname: Problem report\n---\n\n"
        "See [the readme](../../README.md#readme) and [the docs](../../docs/NOPE.md).\n"),
}
SELF_TEST_EXPECTED = {
    ("a", "src/app/settings.cpp", 5, "docs/SETTINGS.md [graphics] edge_smoothing"),
    ("b", "src/port/x/thing.cpp", 3, "FZGX_NOT_DOCUMENTED"),
    ("b", "docs/SETTINGS.md", 24, "FZGX_GONE"),
    ("c", "src/app/main.cpp", 11, "--console"),
    ("c", "src/app/main.cpp", 14, "--dump"),
    ("c", "src/app/settings.cpp", 12, "--sharpening"),
    ("d", "docs/progress.csv", 3, "title"),
    ("d", "docs/progress.csv", 3, "title markers"),
    ("d", "docs/progress.csv", 4, "sel markers"),
    ("d", "docs/progress.csv", 5, "total count"),
    ("e", "README.md", 15, "Vulkan now, OpenGL later"),
    ("e", "docs/SETTINGS.md", 16, "A to choose, B to go back"),
    ("e", "docs/STATUS.md", 3, "clang/gcc/MSVC"),
    ("e", "docs/STATUS.md", 7, "Vulkan now, OpenGL later"),
    ("e", "tools/package/HOW_TO_PLAY.txt", 1, "A: choose, B: back"),
    ("e", "tools/package/HOW_TO_PLAY.txt", 3, "opens next to the game window"),
    ("e", "tools/package/HOW_TO_PLAY.txt", 4, "Closing either window ends the game"),
    ("f", "README.md", 16, "docs/NOPE.md"),
    ("f", "README.md", 17, "docs/SETTINGS.md#no-such-heading"),
    ("f", "CONTRIBUTING.md", 3, "docs/BUILDING.md"),
    ("f", ".github/ISSUE_TEMPLATE/bug_report.md", 5, "../../docs/NOPE.md"),
}


def self_test(folder):
    """Writes the made-up tree under `folder` (overwriting earlier runs' files) and checks that check() finds exactly
    SELF_TEST_EXPECTED; 0 = passed."""
    for rel, text in SELF_TEST_FILES.items():
        path = os.path.join(folder, *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    problems, counts = check(folder)
    found = {(rule, file, line, subject) for file, line, rule, subject, _ in problems.items}
    ok = True
    for item in sorted(SELF_TEST_EXPECTED - found):
        print(f"FAILED: not found: {item[1]}:{item[2]}: ({item[0]}) {item[3]}")
        ok = False
    for file, line, rule, subject, text in sorted(problems.items):
        if (rule, file, line, subject) not in SELF_TEST_EXPECTED:
            print(f"FAILED: found by mistake: {file}:{line}: ({rule}) {text}")
            ok = False
    print(f"check_docs self-test: {len(SELF_TEST_FILES)} made-up files, {len(found)} problem(s) found, "
          f"{len(SELF_TEST_EXPECTED)} expected: {'passed' if ok else 'FAILED'}")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
    ap.add_argument("--self-test", metavar="DIR", help="check the checker on a made-up tree written into DIR")
    args = ap.parse_args()
    if args.self_test:
        return self_test(args.self_test)
    problems, counts = check(args.repo)
    for file, line, rule, subject, text in problems.items:
        print(f"{file}:{line}: ({rule}) {text}")
    summary = ", ".join(f"{n} {what}" for what, n in counts.items())
    if problems.items:
        print(f"docs_check: {len(problems.items)} problem(s) ({summary})")
        return 1
    print(f"docs_check: ok ({summary})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
