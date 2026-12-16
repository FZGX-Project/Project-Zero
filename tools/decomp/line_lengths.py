#!/usr/bin/env python3
"""line_lengths.py: the 120-column rule of docs/CODING.md for the decompiled game (phase 8, PH8-13).

  line_lengths.py check <repo> [--list]   comment lines of src/game longer than 120 columns (characters of the
                                          UTF-8 text) are problems (exit 1);
                                          code lines longer than 120 columns are counted (the exception of
                                          docs/CODING.md: the code keeps the decompiled statement's form)
  line_lengths.py wrap <repo>             re-wrap the comment text of every line over 120 columns at a space
                                          (comment text only: the code tokens stay the same)
  line_lengths.py selftest

A line is a "comment line" when everything on it outside white space is comment text (a block comment or a line
comment). A "code line" has code on it, with or without a comment at its end. `wrap` moves the end of a comment to
a new line: inside a block comment the new line gets the comment's continuation prefix (" * " or the alignment of
the comment's text), after code the comment's text column. Lines of preprocessor directives and lines ending in a
backslash are not wrapped (they are counted), nor are comments holding
"port:", "fusecheck:" or "OOB-" (the port's notes stay byte for byte; such a line over 120 columns is counted apart). Files keep their line endings. Deletes nothing.
"""
import re
import sys
from pathlib import Path

LIMIT = 120
# comments that stay byte for byte (the clean-code work's rule for the port's notes): not re-wrapped
PROTECTED = ("port:", "fusecheck:", "OOB-")
SUFFIXES = (".c", ".h", ".inc", ".cpp")


def scan(lines):
    """Per line: (kind, comment_start, comment_kind, in_block_at_start).

    kind: 'blank', 'comment' (only comment text), 'code' (code, maybe a comment at the end).
    comment_start: column where the line's last comment starts if it runs to the end of the line (or -1).
    comment_kind: '/*' or '//' for that comment, '' else; '*' when the line starts inside a block comment.
    """
    out = []
    in_block = False
    for ln in lines:
        start_block = in_block
        i = 0
        n = len(ln)
        has_code = False
        has_comment = in_block
        tail_start = 0 if in_block else -1
        tail_kind = "*" if in_block else ""
        while i < n:
            if in_block:
                k = ln.find("*/", i)
                if k < 0:
                    i = n
                    break
                in_block = False
                i = k + 2
                continue
            c = ln[i]
            if c in " \t":
                i += 1
                continue
            if ln.startswith("/*", i):
                has_comment = True
                in_block = True
                tail_start, tail_kind = i, "/*"
                i += 2
                continue
            if ln.startswith("//", i):
                has_comment = True
                tail_start, tail_kind = i, "//"
                break
            has_code = True
            tail_start, tail_kind = -1, ""
            if c in "\"'":
                q = c
                i += 1
                while i < n and ln[i] != q:
                    i += 2 if ln[i] == "\\" else 1
                i += 1
                continue
            i += 1
        if not ln.strip():
            kind = "blank"
        elif has_code:
            kind = "code"
        else:
            kind = "comment" if has_comment else "code"
        out.append((kind, tail_start, tail_kind, start_block))
    return out


def files(repo):
    return sorted(p for p in (Path(repo) / "src/game").rglob("*") if p.is_file() and p.suffix in SUFFIXES)


def read(p):
    raw = p.read_bytes()
    crlf = b"\r\n" in raw
    text = raw.decode("utf-8", "surrogateescape")
    if crlf:
        text = text.replace("\r\n", "\n")
    return text.split("\n"), crlf


def write(p, lines, crlf):
    text = "\n".join(lines)
    if crlf:
        text = text.replace("\n", "\r\n")
    p.write_bytes(text.encode("utf-8", "surrogateescape"))


def check(repo, show):
    comment_long, kept_long, code_long = [], [], []
    for p in files(repo):
        lines, _ = read(p)
        rel = p.relative_to(repo).as_posix()
        infos = scan(lines)
        keep = protected(lines, infos)
        for no, (ln, info, kp) in enumerate(zip(lines, infos, keep), 1):
            if len(ln) > LIMIT:
                where = code_long if info[0] != "comment" else kept_long if kp else comment_long
                where.append("%s:%d: %d columns" % (rel, no, len(ln)))
    if show:
        for x in comment_long:
            print("comment line: " + x)
        for x in kept_long:
            print("port note line: " + x)
        for x in code_long:
            print("code line: " + x)
    print("comment lines over %d columns: %d; port-note comment lines over %d columns (kept byte for byte): %d; "
          "code lines over %d columns (the CODING.md exception): %d"
          % (LIMIT, len(comment_long), LIMIT, len(kept_long), LIMIT, len(code_long)))
    return 1 if comment_long else 0


def split_at(ln, lo):
    """index of the last space in ln[lo:LIMIT + 1] whose left part fits, or -1."""
    k = ln.rfind(" ", lo, LIMIT + 1)
    while k > lo and ln[:k].rstrip() != ln[:k]:
        k = ln.rfind(" ", lo, k)
    if k <= lo or not ln[:k].strip():
        return -1
    return k


def wrap_line(ln, info):
    """[new lines] for one line over the limit, or None when it is left as it is."""
    kind, tail_start, tail_kind, start_block = info
    if ln.rstrip().endswith("\\") or ln.lstrip().startswith("#") or tail_start < 0:
        return None
    indent = len(ln) - len(ln.lstrip(" "))
    if tail_kind == "//":
        text_col = tail_start + 3 if ln.startswith("// ", tail_start) else tail_start + 2
        prefix = " " * tail_start + "// "
    elif tail_kind == "/*":
        text_col = tail_start + 3 if ln.startswith("/* ", tail_start) else tail_start + 2
        prefix = (" " * tail_start + " * ") if kind == "comment" else " " * text_col
    else:  # the line starts inside a block comment
        body = ln.lstrip(" ")
        if body.startswith("* ") or body == "*":
            prefix = " " * indent + "* "
            text_col = indent + 2
        else:
            prefix = " " * indent
            text_col = indent
    if kind == "code" and text_col > 100:
        return None
    k = split_at(ln, text_col)
    if k > text_col and ln[k:].strip() == "*/":  # never move the closing "*/" alone
        k = ln.rfind(" ", text_col, k)
        while k > text_col and ln[:k].rstrip() != ln[:k]:
            k = ln.rfind(" ", text_col, k)
    if k <= text_col:
        return None
    rest = ln[k:].lstrip(" ")
    first = ln[:k].rstrip()
    second = prefix + rest
    if second.strip() in ("", "*/"):
        return None
    return [first, second]


def continuation(prefix, nxt):
    """the text of the next line when it continues the same paragraph of a block comment with `prefix`, else None."""
    if not nxt.startswith(prefix) or nxt.rstrip().endswith("\\"):
        return None
    body = nxt[len(prefix):]
    if not body.strip() or body[0] == " " or body.strip() == "*/":
        return None
    if re.match(r"(- |\* |\||[0-9]+[.)] |```|`[^`]*`:|-{3})", body) or body.lstrip().startswith("/*"):
        return None
    return body


def protected(lines, infos):
    """per line: True when the line belongs to a comment holding a PROTECTED word (left byte for byte)."""
    keep = [False] * len(lines)
    i = 0
    while i < len(lines):
        j = i + 1
        while j < len(lines) and infos[j][3]:
            j += 1
        if any(k in ln for ln in lines[i:j] for k in PROTECTED):
            for x in range(i, j):
                keep[x] = True
        i = j
    return keep


def wrap_lines(lines):
    """the lines with every comment line over the limit re-wrapped; a block comment's paragraph flows on."""
    out = []
    pending = list(lines)
    infos = scan(lines)
    keep = protected(lines, infos)
    i = 0
    while i < len(pending):
        ln = pending[i]
        info = infos[i]
        if keep[i]:
            out.append(ln)
            i += 1
            continue
        m = re.match(r"(.*[^-])(-{5,})( \*/)?$", ln) if len(ln) > LIMIT else None
        if m and len(ln) - len(m.group(2)) + 4 <= LIMIT:
            # a separator line: its run of dashes is shortened to fit
            ln = m.group(1) + "-" * (LIMIT - len(ln) + len(m.group(2))) + (m.group(3) or "")
        res = wrap_line(ln, info) if len(ln) > LIMIT else None
        if res is None:
            out.append(ln)
            i += 1
            continue
        first, second = res
        prefix = second[:len(second) - len(second.lstrip(" "))]
        if second.lstrip(" ").startswith("* ") and info[2] != "//":
            prefix += "* "
        elif info[2] == "//":
            prefix += "// "
        out.append(first)
        rest = second[len(prefix):]
        closes = "*/" in rest or info[2] == "//"
        nxt_body = None
        if not closes and i + 1 < len(pending) and infos[i + 1][3]:
            nxt_body = continuation(prefix, pending[i + 1])
        if nxt_body is not None:
            # the overflow goes to the start of the next line of the same paragraph
            pending[i + 1] = prefix + rest + " " + nxt_body
        else:
            pending.insert(i + 1, second)
            keep.insert(i + 1, False)
            infos.insert(i + 1, ("comment", -1 if info[2] == "//" else 0, "//" if info[2] == "//" else "*",
                                 info[2] != "//"))
            if info[2] == "//":
                infos[i + 1] = ("comment", len(prefix) - 3, "//", False)
        i += 1
    return out


def wrap(repo):
    changed = 0
    for p in files(repo):
        lines, crlf = read(p)
        out = wrap_lines(lines)
        if out != lines:
            write(p, out, crlf)
            changed += 1
    print("%d files re-wrapped" % changed)
    return 0


def selftest():
    long_word = "word " * 30
    src = [
        "/* " + long_word + "end */",
        "int x; /* " + long_word + "end */",
        "    /* 0x00 */ u8 a; /* " + long_word + "*/",
        " * " + long_word,
        "// " + long_word,
        "#define X 1 /* " + long_word + "*/",
        "char* s = \"/* not a comment " + "x" * 120 + "\";",
    ]
    info = scan(src)
    kinds = [i[0] for i in info]
    assert kinds == ["comment", "code", "code", "code", "comment", "code", "code"], kinds
    assert wrap_line(src[0], info[0])[1].startswith(" * ")
    w = wrap_line(src[1], info[1])
    assert w[1].startswith(" " * 10) and len(w[0]) <= LIMIT, w
    assert wrap_line(src[5], info[5]) is None
    assert wrap_line(src[6], info[6]) is None
    assert scan(["/* a", " * " + long_word, " */"])[1] == ("comment", 0, "*", True)
    para = ["/* " + "aaaa " * 30 + "bbbb", " * cccc dddd */", "int y;"]
    w = wrap_lines(para)
    assert len(w) == 3 and all(len(x) <= LIMIT for x in w) and w[1].startswith(" * ") and w[1].endswith("dddd */"), w
    assert " ".join(x.strip(" /*") for x in w[:2]).split() == " ".join(x.strip(" /*") for x in para[:2]).split()
    print("selftest ok")
    return 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "selftest":
        return selftest()
    if len(argv) < 3:
        raise SystemExit(__doc__)
    if argv[1] == "check":
        return check(Path(argv[2]), "--list" in argv)
    if argv[1] == "wrap":
        return wrap(Path(argv[2]))
    raise SystemExit(__doc__)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
