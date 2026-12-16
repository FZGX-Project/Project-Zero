#!/usr/bin/env python3
"""Produce first-draft C for every function with m2c, in parallel.\n\nInput: the asm tree written by `dtk dol split` (one auto_XX_<addr>_text.s per code section and\nper module, plus the module's data sections). Output: one draft file per function:\n    <out>/<module>/<function>.c   (m2c output, or the m2c error text)\nand <out>/summary.csv with module, function, status, error count.\n\nThe asm is split at `.fn` boundaries into chunks; every chunk is decompiled together with the\nmodule's data sections so that float literals and jump tables resolve.\n\nUsage: m2c_drafts.py <dtk out dir> <draft out dir> [--m2c PATH] [--jobs N] [--modules a,b]\n"""
import argparse
import concurrent.futures as cf
import os
import re
import subprocess
import sys
from pathlib import Path

FN_RE = re.compile(r"^\.fn\s+([^,\s]+)")
ENDFN_RE = re.compile(r"^\.endfn\s+([^,\s]+)")
DEF_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\(")


def module_dirs(dtk_out: Path):
    """Yields (module name, asm dir). The DOL's asm lives directly in <dtk out>/asm."""
    yield "main", dtk_out / "asm"
    for d in sorted(dtk_out.iterdir()):
        if d.is_dir() and (d / "asm").is_dir():
            yield d.name, d / "asm"


def split_functions(text_file: Path):
    """Returns (header lines, list of (name, lines)) for one text-section asm file."""
    header, funcs, cur, name = [], [], None, None
    for line in text_file.read_text(encoding="utf-8", errors="replace").splitlines():
        m = FN_RE.match(line)
        if m:
            name, cur = m.group(1), [line]
            continue
        if cur is not None:
            cur.append(line)
            if ENDFN_RE.match(line):
                funcs.append((name, cur))
                cur = None
        elif not funcs:
            header.append(line)
    return header, funcs


def split_output(text: str, names):
    """Splits m2c output for a whole chunk into (preamble, {name: function text})."""
    lines = text.splitlines()
    starts = {}
    for i, line in enumerate(lines):
        if line and not line[0].isspace() and line.rstrip().endswith("{"):
            m = DEF_RE.search(line)
            if m and m.group(1) in names and m.group(1) not in starts:
                starts[m.group(1)] = i
    if not starts:
        return text, {}
    first = min(starts.values())
    preamble = "\n".join(lines[:first]).strip()
    bodies = {}
    for name, i in starts.items():
        j = i + 1
        while j < len(lines) and lines[j] != "}":
            j += 1
        # keep a leading comment block that belongs to the function
        k = i
        while k > first and lines[k - 1].startswith(("/*", " *", "//")):
            k -= 1
        bodies[name] = "\n".join(lines[k:j + 1]) + "\n"
    return preamble, bodies


def run_m2c(m2c, files, fn=None):
    cmd = [m2c, "-t", "ppc-mwcc-c", "--globals", "none", "--valid-syntax"]
    if fn:
        cmd += ["-f", fn]
    try:
        p = subprocess.run(cmd + [str(f) for f in files], capture_output=True, text=True, timeout=600)
        return p.returncode == 0 and p.stdout.strip() != "", p.stdout if p.returncode == 0 else p.stderr
    except subprocess.TimeoutExpired:
        return False, "m2c timeout"


def run_chunk(m2c, chunk_file: Path, data_files, out_dir: Path, names):
    """Decompiles a chunk in one m2c process; falls back to one process per function on failure."""
    ok, text = run_m2c(m2c, [chunk_file, *data_files])
    preamble, bodies = split_output(text, set(names)) if ok else ("", {})
    results = []
    for name in names:
        body = bodies.get(name)
        if body is None:  # chunk run failed or the function is missing: retry it alone
            fok, ftext = run_m2c(m2c, [chunk_file, *data_files], name)
            body = ftext if fok else "/* m2c failed */\n/*\n" + ftext + "\n*/\n"
            fpre = ""
            ok_fn = fok
        else:
            fpre, ok_fn = preamble, True
        text_out = (fpre + "\n\n" if fpre else "") + body
        (out_dir / f"{name}.c").write_text(text_out, encoding="utf-8")
        results.append((name, "ok" if ok_fn else "fail", body.count("M2C_ERROR")))
    return results


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dtk_out", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--m2c", default=os.environ.get("FZGX_M2C"),
                    help="the m2c program (default: the environment variable FZGX_M2C)")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--modules", default="")
    ap.add_argument("--chunk", type=int, default=40, help="functions per chunk file")
    ap.add_argument("--funcdb", type=Path, help="funcdb.csv; with --classes only those functions are drafted")
    ap.add_argument("--classes", default="game", help="comma separated classes to draft (with --funcdb)")
    ap.add_argument("--skip-existing", action="store_true")
    args = ap.parse_args()
    if not args.m2c:
        ap.error("no m2c program: pass --m2c <path to m2c> or set the environment variable FZGX_M2C")

    wanted = set(filter(None, args.modules.split(",")))
    allowed = None
    if args.funcdb:
        import csv
        classes = set(args.classes.split(","))
        with open(args.funcdb, encoding="utf-8") as f:
            allowed = {(r["module"], r["symbol"]) for r in csv.DictReader(f) if r["class"] in classes}
    jobs = []
    for module, asm_dir in module_dirs(args.dtk_out):
        if wanted and module not in wanted:
            continue
        texts = sorted(asm_dir.glob("auto_*_text.s")) + sorted(asm_dir.glob("auto_*_init.s"))
        data = [f for f in sorted(asm_dir.glob("auto_*.s")) if f not in texts]
        out_dir = args.out / module
        chunk_dir = args.out / "_chunks" / module
        out_dir.mkdir(parents=True, exist_ok=True)
        chunk_dir.mkdir(parents=True, exist_ok=True)
        for text in texts:
            header, funcs = split_functions(text)
            if allowed is not None:
                funcs = [fb for fb in funcs if (module, fb[0]) in allowed]
            if args.skip_existing:
                funcs = [fb for fb in funcs if not (out_dir / f"{fb[0]}.c").exists()]
            for i in range(0, len(funcs), args.chunk):
                part = funcs[i:i + args.chunk]
                chunk = chunk_dir / f"{text.stem}_{i // args.chunk:04d}.s"
                lines = list(header)
                for _, body in part:
                    lines += body + [""]
                chunk.write_text("\n".join(lines) + "\n", encoding="utf-8")
                jobs.append((module, chunk, data, out_dir, [n for n, _ in part]))

    total = sum(len(j[4]) for j in jobs)
    print(f"{total} functions in {len(jobs)} chunks, {args.jobs} workers", flush=True)
    rows, done = [], 0
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futs = {pool.submit(run_chunk, args.m2c, c, d, o, n): m for m, c, d, o, n in jobs}
        for fut in cf.as_completed(futs):
            module = futs[fut]
            for name, status, errors in fut.result():
                rows.append((module, name, status, errors))
            done += 1
            if done % 20 == 0:
                print(f"  {done}/{len(jobs)} chunks", flush=True)

    # summary over everything drafted so far (also earlier runs)
    rows = []
    for d in sorted(args.out.iterdir()):
        if d.is_dir() and not d.name.startswith("_"):
            for f in sorted(d.glob("*.c")):
                t = f.read_text(encoding="utf-8", errors="replace")
                rows.append((d.name, f.stem, "fail" if t.startswith("/* m2c failed") else "ok", t.count("M2C_ERROR")))
    with open(args.out / "summary.csv", "w", encoding="utf-8") as f:
        f.write("module,function,status,m2c_errors\n")
        for r in rows:
            f.write(",".join(map(str, r)) + "\n")
    ok = sum(1 for r in rows if r[2] == "ok")
    clean = sum(1 for r in rows if r[2] == "ok" and r[3] == 0)
    print(f"done: {ok}/{len(rows)} decompiled, {clean} without M2C_ERROR")


if __name__ == "__main__":
    sys.exit(main())
