#!/usr/bin/env python3
"""Contact sheets of frame dumps for the look pass (0.7.0: the check step looks at every long test's pictures).

usage:
  python -I tools/test/contact_sheet.py <out folder> <folder>... [--per-sheet N] [--columns N] [--scale N] [--jobs N]
  python -I tools/test/contact_sheet.py <out folder> --build <build dir> [--label REGEX] [--tests REGEX]
                                        [--ctest PATH] [options as above]
  python -I tools/test/contact_sheet.py --self-test <scratch folder>

Each <folder> is a folder of frame dumps (ProjectZero --dump: frame_<F>.png, also frame_<F>_<i>.png) or a scenario
test's OUT folder (tests/scenarios/run_scenario.cmake: its dump/ is taken); the folder's name names its sheets. With
--build, the folders are the OUT folders of the tests of that build whose label matches --label (a ctest label
regular expression, default ^long$; or --tests, a ctest -R regular expression): `ctest --show-only=json-v1` lists their
commands, and "-DOUT=<folder>" is the test's OUT folder (a test without one, or whose OUT folder holds no dump, is
listed in sheets.txt as such). A test's frame dumps come from its DUMP_EVERY (the long tests dump every 1200 frames).

Every picture is shown at 1/--scale of its size (default 4: 1280x896 -> 320x224; the pixel at the middle of each
block, no smoothing, so garbled pixels stay visible), --per-sheet pictures to a sheet (default 30) in --columns
columns (default 6), in frame order, each with its frame number in its top left corner. The out folder gets
<name>_<NN>.png (the sheets), sheets.txt (each sheet's pictures, and the folders without pictures) and flags.txt: the
pictures that look black or flat, to be looked at in full size - "black": no sampled pixel brighter than 24 of 255
(luma), "flat": 98 % or more of the sampled pixels have the most common colour, or the luma's standard deviation is
under 2 (one colour or a smooth wash: a frame that did not draw, or a fade; fades and loading screens are expected in
places, the look pass judges). One line per picture: name, picture, kind, mean luma, standard deviation, share of the
most common colour. The pictures are decoded in --jobs processes (default: the number of processors, at most 8), with
tools/render/compare_dumps.py's PNG reader (plain Python, about 0.7 s for a 1280x896 picture). Exit code 0; 1 when
no picture was found.

--self-test <scratch folder>: made-up frame dumps (a moving pattern, a black frame, a one-colour frame, a smooth
wash; no game material) in <scratch folder>, sheets made from them with a small --per-sheet: checks the number of
sheets, their size, that the flags are exactly the black, flat and smooth frames, and that a sheet's thumbnail holds
the frame's pixels. Exit code 0 when all checks pass.
"""
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "render"))
import compare_dumps  # noqa: E402  (read_png, write_png)

FRAME_RE = re.compile(r"^frame_([0-9]+)(?:_([0-9]+))?\.png$")
BLACK_MAX_LUMA = 24
FLAT_SHARE = 0.98
FLAT_STDDEV = 2.0
GAP = 4
BACKGROUND = (40, 40, 48)

# A 3x5 font for the labels (digits and "_"), each row 3 bits, drawn at 2x.
FONT = {
    "0": (7, 5, 5, 5, 7), "1": (2, 6, 2, 2, 7), "2": (7, 1, 7, 4, 7), "3": (7, 1, 7, 1, 7), "4": (5, 5, 7, 1, 1),
    "5": (7, 4, 7, 1, 7), "6": (7, 4, 7, 5, 7), "7": (7, 1, 1, 1, 1), "8": (7, 5, 7, 5, 7), "9": (7, 5, 7, 1, 7),
    "_": (0, 0, 0, 0, 7),
}
FONT_SCALE = 2


def frame_key(name):
    m = FRAME_RE.match(name)
    return (int(m.group(1)), int(m.group(2) or -1)) if m else None


def frame_label(name):
    m = FRAME_RE.match(name)
    return m.group(1).lstrip("0").rjust(1, "0") + (f"_{m.group(2)}" if m.group(2) else "")


def thumbnail(path, scale):
    """(width, height, RGBA bytes, statistics) of the picture at 1/scale (the middle pixel of each block)."""
    w, h, rows = compare_dumps.read_png(path)
    tw, th = max(1, w // scale), max(1, h // scale)
    off = scale // 2
    data = bytearray()
    for ty in range(th):
        row = rows[min(h - 1, ty * scale + off)]
        line = bytearray(tw * 4)
        start = min(w - 1, off) * 4
        for c in range(3):
            line[c::4] = row[start + c::scale * 4][:tw]
        line[3::4] = b"\xff" * tw
        data += line
    r, g, b = data[0::4], data[1::4], data[2::4]
    n = tw * th
    luma = [(77 * x + 150 * y + 29 * z) >> 8 for x, y, z in zip(r, g, b)]
    mean = sum(luma) / n
    var = sum((v - mean) * (v - mean) for v in luma) / n
    counts = {}
    for px in memoryview(bytes(data)).cast("I"):
        counts[px] = counts.get(px, 0) + 1
    share = max(counts.values()) / n
    stats = dict(mean=mean, stddev=var ** 0.5, share=share, max_luma=max(luma), width=w, height=h)
    return tw, th, bytes(data), stats


def flag_of(stats):
    if stats["max_luma"] <= BLACK_MAX_LUMA:
        return "black"
    if stats["share"] >= FLAT_SHARE or stats["stddev"] < FLAT_STDDEV:
        return "flat"
    return ""


def thumb_job(args):
    path, scale = args
    return thumbnail(path, scale)


def draw_label(canvas, cw, x0, y0, text, max_w):
    """Draws `text` in white on a black box at (x0, y0) of the RGBA canvas (bytearray, width cw), at most max_w
    pixels wide (the characters that do not fit are left out)."""
    s = FONT_SCALE
    text = text[:max(0, (max_w // s - 1) // 4)]
    box_w, box_h = (4 * len(text) + 1) * s, 7 * s
    for y in range(box_h):
        i = ((y0 + y) * cw + x0) * 4
        canvas[i:i + box_w * 4] = b"\x00\x00\x00\xff" * box_w
    for k, ch in enumerate(text):
        glyph = FONT.get(ch)
        if not glyph:
            continue
        for gy, bits in enumerate(glyph):
            for gx in range(3):
                if bits & (4 >> gx):
                    for dy in range(s):
                        px = x0 + (1 + 4 * k + gx) * s
                        i = ((y0 + (1 + gy) * s + dy) * cw + px) * 4
                        canvas[i:i + s * 4] = b"\xff\xff\xff\xff" * s


def make_sheet(path, thumbs, columns):
    """thumbs: list of (label, tw, th, data). Writes the sheet; returns its size."""
    tw = max(t[1] for t in thumbs)
    th = max(t[2] for t in thumbs)
    cols = min(columns, len(thumbs))
    rows_n = (len(thumbs) + columns - 1) // columns
    cw = cols * tw + (cols + 1) * GAP
    ch = rows_n * th + (rows_n + 1) * GAP
    canvas = bytearray(bytes(BACKGROUND) + b"\xff") * (cw * ch)
    for k, (label, w, h, data) in enumerate(thumbs):
        x0 = GAP + (k % columns) * (tw + GAP)
        y0 = GAP + (k // columns) * (th + GAP)
        for y in range(h):
            i = ((y0 + y) * cw + x0) * 4
            canvas[i:i + w * 4] = data[y * w * 4:(y + 1) * w * 4]
        if w >= 40 and h >= 20:
            draw_label(canvas, cw, x0 + 2, y0 + 2, label, w - 4)
    compare_dumps.write_png(path, cw, ch, [bytes(canvas[y * cw * 4:(y + 1) * cw * 4]) for y in range(ch)])
    return cw, ch


def dump_folder(folder):
    sub = os.path.join(folder, "dump")
    return sub if os.path.isdir(sub) else folder


def frames_of(folder):
    names = [n for n in os.listdir(folder) if frame_key(n)] if os.path.isdir(folder) else []
    return sorted(names, key=frame_key)


def tests_of_build(build, label, tests, ctest):
    """[(test name, OUT folder or None)] of the build's tests (ctest --show-only=json-v1)."""
    cmd = [ctest, "--show-only=json-v1"]
    if tests:
        cmd += ["-R", tests]
    if label or not tests:
        cmd += ["-L", label or "^long$"]
    p = subprocess.run(cmd, cwd=build, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise SystemExit(f"{' '.join(cmd)} in {build} failed (exit {p.returncode}):\n"
                         + p.stderr.decode("utf-8", "replace"))
    found = []
    for t in json.loads(p.stdout.decode("utf-8", "replace")).get("tests", []):
        out = None
        for arg in t.get("command", []) or []:
            if arg.startswith("-DOUT="):
                out = arg[len("-DOUT="):]
        found.append((t["name"], out))
    return found


def make_sheets(out_dir, sources, per_sheet=30, columns=6, scale=4, jobs=None, log=print):
    """sources: [(name, folder or None)]. Returns (number of pictures, number of sheets, flagged lines)."""
    os.makedirs(out_dir, exist_ok=True)
    jobs = jobs or min(8, os.cpu_count() or 1)
    sheet_lines, flag_lines = [], []
    n_pictures = n_sheets = 0
    with concurrent.futures.ProcessPoolExecutor(max_workers=jobs) as pool:
        for name, folder in sources:
            if folder is None:
                sheet_lines.append(f"{name}: no OUT folder (not a scenario run)")
                continue
            dump = dump_folder(folder)
            frames = frames_of(dump)
            if not frames:
                sheet_lines.append(f"{name}: no pictures in {dump}")
                continue
            results = list(pool.map(thumb_job, [(os.path.join(dump, f), scale) for f in frames]))
            for f, (_, _, _, st) in zip(frames, results):
                kind = flag_of(st)
                if kind:
                    flag_lines.append(f"{name} {f} {kind} mean {st['mean']:.1f} stddev {st['stddev']:.2f} "
                                      f"share {st['share'] * 100:.1f} %")
            for k in range(0, len(frames), per_sheet):
                part = list(zip(frames[k:k + per_sheet], results[k:k + per_sheet]))
                sheet = os.path.join(out_dir, f"{name}_{k // per_sheet + 1:02d}.png")
                cw, ch = make_sheet(sheet, [(frame_label(f), r[0], r[1], r[2]) for f, r in part], columns)
                sheet_lines.append(f"{os.path.basename(sheet)} {cw}x{ch}: {name} {part[0][0]} .. {part[-1][0]} "
                                   f"({len(part)} pictures)")
                n_sheets += 1
            n_pictures += len(frames)
            log(f"{name}: {len(frames)} pictures, {(len(frames) + per_sheet - 1) // per_sheet} sheets")
    with open(os.path.join(out_dir, "sheets.txt"), "w", encoding="utf-8") as f:
        f.write("".join(line + "\n" for line in sheet_lines))
    with open(os.path.join(out_dir, "flags.txt"), "w", encoding="utf-8") as f:
        f.write("# pictures that look black or flat (tools/test/contact_sheet.py): look at them in full size\n")
        f.write("".join(line + "\n" for line in flag_lines))
    log(f"{n_pictures} pictures on {n_sheets} sheets, {len(flag_lines)} black or flat (flags.txt) in {out_dir}")
    return n_pictures, n_sheets, flag_lines


def self_test(scratch):
    """Made-up frame dumps -> sheets; returns the number of failed checks."""
    dump = os.path.join(scratch, "selftest_run", "dump")
    out = os.path.join(scratch, "sheets")
    os.makedirs(dump, exist_ok=True)
    w, h = 160, 112
    expected_flags = {}
    for i in range(7):
        frame = 100 * (i + 1)
        name = f"frame_{frame:06d}.png"
        if i == 2:  # black
            rows = [b"\x00\x00\x00\xff" * w] * h
            expected_flags[name] = "black"
        elif i == 4:  # one colour
            rows = [b"\x30\x80\xc0\xff" * w] * h
            expected_flags[name] = "flat"
        elif i == 5:  # a smooth wash (a fade): every row a little brighter, stddev under 2
            rows = [bytes([100 + y // 40, 100 + y // 40, 100 + y // 40, 255]) * w for y in range(h)]
            expected_flags[name] = "flat"
        else:  # a moving pattern
            rows = [bytes(((x * 7 + y * 3 + i * 20) & 255, (x ^ y) & 255, (y * 5) & 255, 255)[c]
                          for x in range(w) for c in range(4)) for y in range(h)]
        compare_dumps.write_png(os.path.join(dump, name), w, h, rows)
    # an interpolated picture (unlocked frame rate) sorts after its frame
    compare_dumps.write_png(os.path.join(dump, "frame_000100_1.png"), w, h, [b"\x10\x20\x30\xff" * w] * h)
    expected_flags["frame_000100_1.png"] = "flat"
    failures = 0

    def check(ok, what):
        nonlocal failures
        print(("ok   " if ok else "FAIL ") + what)
        failures += 0 if ok else 1

    n_pictures, n_sheets, flags = make_sheets(out, [("selftest_run", os.path.dirname(dump)), ("no_out", None)],
                                              per_sheet=3, columns=2, scale=4, jobs=2, log=lambda s: None)
    check(n_pictures == 8, f"8 pictures read ({n_pictures})")
    check(n_sheets == 3, f"3 sheets of at most 3 pictures ({n_sheets})")
    got = {line.split()[1]: line.split()[2] for line in flags}
    check(got == expected_flags, f"the flags are the black, one-colour and smooth frames ({got})")
    with open(os.path.join(out, "sheets.txt"), encoding="utf-8") as f:
        sheets_txt = f.read()
    check("no_out: no OUT folder" in sheets_txt, "a test without an OUT folder is listed")
    check("frame_000100.png .. frame_000200.png" in sheets_txt, "the first sheet starts with frame 100 and its "
          "interpolated picture, in frame order")
    sw, sh, rows = compare_dumps.read_png(os.path.join(out, "selftest_run_01.png"))
    tw, th = w // 4, h // 4
    check((sw, sh) == (2 * tw + 3 * GAP, 2 * th + 3 * GAP), f"the first sheet is 2x2 cells of {tw}x{th} ({sw}x{sh})")
    # the second cell (frame_000100_1: one colour 10 20 30) right of the first, below its label
    y, x = GAP + th - 2, GAP + tw + GAP + tw - 2
    check(rows[y][x * 4:x * 4 + 3] == b"\x10\x20\x30", "a thumbnail holds its frame's pixels")
    _, _, src = compare_dumps.read_png(os.path.join(dump, "frame_000100.png"))
    y, x = GAP + th - 1, GAP + tw - 1
    want = src[(th - 1) * 4 + 2][((tw - 1) * 4 + 2) * 4:((tw - 1) * 4 + 2) * 4 + 3]
    check(rows[y][x * 4:x * 4 + 3] == want, "the thumbnail takes the middle pixel of each 4x4 block")
    print("contact sheet self-test: " + ("ok" if failures == 0 else f"{failures} checks failed"))
    return failures


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", nargs="?", help="the folder for the sheets")
    ap.add_argument("folders", nargs="*", help="dump folders or scenario OUT folders")
    ap.add_argument("--build", help="a build folder: the OUT folders of its tests (--label / --tests)")
    ap.add_argument("--label", help="ctest label regular expression (default ^long$)")
    ap.add_argument("--tests", help="ctest -R regular expression of the test names")
    ap.add_argument("--ctest", default="ctest", help="the ctest program (default: ctest on the PATH)")
    ap.add_argument("--per-sheet", type=int, default=30)
    ap.add_argument("--columns", type=int, default=6)
    ap.add_argument("--scale", type=int, default=4)
    ap.add_argument("--jobs", type=int, default=None)
    ap.add_argument("--self-test", metavar="SCRATCH")
    a = ap.parse_args(argv)
    if a.self_test:
        return 1 if self_test(a.self_test) else 0
    if not a.out or (not a.folders and not a.build):
        ap.error("an out folder and dump folders or --build are needed")
    sources = [(os.path.basename(os.path.normpath(f)), f) for f in a.folders]
    if a.build:
        sources += tests_of_build(a.build, a.label, a.tests, a.ctest)
    n_pictures, _, _ = make_sheets(a.out, sources, a.per_sheet, a.columns, a.scale, a.jobs)
    return 0 if n_pictures else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
