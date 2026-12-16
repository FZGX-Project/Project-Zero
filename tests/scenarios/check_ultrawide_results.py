#!/usr/bin/env python3
"""The race result screens on an ultrawide screen (docs/WIDESCREEN.md "Result screens"; ctests ultrawide_results and
ultrawide_results_gl, driven by check_ultrawide_results.cmake).

usage: python -I check_ultrawide_results.py <wide.png> <plain.png> <aspect> [<blocks.png>]

<wide.png> is a result screen of a run with --aspect <aspect> (the game in its Wide Screen mode: the race scenes are
widened), <plain.png> the same frame of the same scenario at the game's own 16:9. The result screens keep the 16:9
layout in the middle of the wider picture (only the 3D behind is wider, "Hor+": the middle of the widened 3D picture is
the 16:9 one), so the middle 16:9 area of the wide picture must be the plain picture. Checks:
  - the wide picture is as tall as the plain one and wider by the widening (aspect / 16:9): the result screen was
    widened (else the test would check nothing);
  - its middle 16:9 area against the plain picture: the mean difference and the share of pixels far off are small, and
    so is the mean difference of every block of BLOCK x BLOCK pixels in it. Anything of the panels drawn in the wrong
    place (the machine model behind the pilot outside its panel, the rows' place numbers and the strips left of the
    machine circles cut away by a scissor box left in the game's 16:9 coordinates) makes some blocks differ a lot;
  - the same for narrow blocks of COLUMN_W x COLUMN_H pixels: a scissor box edge one frame buffer pixel off (two boxes
    that touch overlapping or leaving a gap, a box that is empty at 16:9 drawing one column) is a thin vertical line
    that the square blocks average away.
  The pictures differ a little everywhere because the wide one is rendered with more EFB columns and narrowed, the plain
  one widened from 640 columns.
<blocks.png> (optional): the block differences as a grey picture, for looking at a failure.
Exit code 0 when every check holds, 1 otherwise (the reasons on standard output).
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "render"))
from compare_dumps import read_png, write_png  # noqa: E402  (plain Python PNG tools of the repository)

# Thresholds, measured in 0.2.1 at --scale 1 on the two screens the cmake script first checked (the time result at
# frame 8900, the ranking at 9300; it now checks 8900, 9078 and 9256, with the same values at 9256): with the fix,
# Vulkan 21:9 mean 1.09 / 1.05, 0.09 / 0.05 % far off, worst block 13.3 / 11.1; Vulkan and OpenGL 32:9 mean 1.20 /
# 1.23, 0.13 / 0.08 %, worst block 13.3 / 12.1. Without it (the machine model drawn across the wide picture, the rows'
# left parts cut away): Vulkan 21:9 worst block 84.1 / 93.5 (24-32 blocks above 30), OpenGL 32:9 107.4 / 108.6 (28-109
# blocks above 40). The Grand Prix screens at --scale 2 gave up to 27.6 on a thin bright line of the 3D behind.
MAX_MEAN = 6.0          # mean channel difference (0..255) over the middle area
MAX_FAR_SHARE = 0.01    # share of pixels differing by more than 48 in a channel
BLOCK = 16              # block size in pixels of the plain picture
MAX_BLOCK_MEAN = 40.0   # mean channel difference of the worst block
# Narrow blocks, at two horizontal offsets (0 and COLUMN_W / 2), measured in 0.2.1 on frame 9078 (the rows sliding in:
# at 16:9 the scissor boxes of their right parts are still empty): with the scissor edges rounded outwards (the first
# version of 0.2.1 part 2) a column of the rows' right parts showed, Vulkan 21:9 53.8, OpenGL 32:9 76.7; rounded to the
# nearest pixel 15.1 / 14.4. Frames 8900 and 9256: at most 17.3; every frame 8850-9375 of a Vulkan run at 21:9
# looked at: at most 28.9 (the 3D behind, resampled).
COLUMN_W = 4
COLUMN_H = 32
MAX_COLUMN_MEAN = 40.0  # mean channel difference of the worst narrow block


def aspect_value(text):
    if ":" in text:
        a, b = text.split(":", 1)
        return float(a) / float(b)
    return float(text)


def middle_of(wide_rows, ww, pw):
    """The middle pw columns of the wide picture (linear interpolation at the fractional offset), RGB per row."""
    x0 = (ww - pw) / 2.0
    out = []
    for row in wide_rows:
        line = bytearray(3 * pw)
        for x in range(pw):
            fx = x0 + x
            i = int(fx)
            t = fx - i
            j = min(i + 1, ww - 1)
            for c in range(3):
                line[3 * x + c] = int(round(row[4 * i + c] * (1.0 - t) + row[4 * j + c] * t))
        out.append(line)
    return out


def main(argv):
    if len(argv) not in (4, 5):
        print(__doc__)
        return 2
    ww, wh, wrows = read_png(argv[1])
    pw, ph, prows = read_png(argv[2])
    aspect = aspect_value(argv[3])
    k = aspect / (16.0 / 9.0)
    problems = []
    want_w = pw * k
    print(f"plain picture {pw} x {ph}, wide picture {ww} x {wh} (widened by {k:.4f}: {want_w:.1f} x {ph})")
    if wh != ph or abs(ww - want_w) > 2.0:
        problems.append(f"the wide picture is {ww} x {wh}, not about {want_w:.0f} x {ph}: the result screen was not "
                        f"widened to {argv[3]}")
    else:
        mid = middle_of(wrows, ww, pw)
        total = far = 0
        bw = (pw + BLOCK - 1) // BLOCK
        bh = (ph + BLOCK - 1) // BLOCK
        bsum = [0] * (bw * bh)
        bcnt = [0] * (bw * bh)
        half = COLUMN_W // 2
        cw = pw // COLUMN_W + 2
        ch = (ph + COLUMN_H - 1) // COLUMN_H
        csum = [[0] * (cw * ch), [0] * (cw * ch)]  # offset 0, offset COLUMN_W / 2
        ccnt = [[0] * (cw * ch), [0] * (cw * ch)]
        for y in range(ph):
            mrow = mid[y]
            prow = prows[y]
            brow = (y // BLOCK) * bw
            crow = (y // COLUMN_H) * cw
            csum0, csum1, ccnt0, ccnt1 = csum[0], csum[1], ccnt[0], ccnt[1]
            for x in range(pw):
                d0 = abs(mrow[3 * x] - prow[4 * x])
                d1 = abs(mrow[3 * x + 1] - prow[4 * x + 1])
                d2 = abs(mrow[3 * x + 2] - prow[4 * x + 2])
                s = d0 + d1 + d2
                total += s
                far += max(d0, d1, d2) > 48
                b = brow + x // BLOCK
                bsum[b] += s
                bcnt[b] += 3
                c = crow + x // COLUMN_W
                csum0[c] += s
                ccnt0[c] += 3
                c = crow + (x + half) // COLUMN_W
                csum1[c] += s
                ccnt1[c] += 3
        n = pw * ph
        mean, share = total / (3.0 * n), far / n
        means = [bsum[i] / bcnt[i] for i in range(bw * bh)]
        worst = max(range(bw * bh), key=lambda i: means[i])
        wx, wy = (worst % bw) * BLOCK, (worst // bw) * BLOCK
        over = sum(1 for m in means if m > MAX_BLOCK_MEAN)
        # the worst narrow block (blocks of at least half the full size: the edges of the picture)
        full = 3 * COLUMN_W * COLUMN_H
        cworst, cx, cy = 0.0, 0, 0
        for o in range(2):
            for i in range(cw * ch):
                if 2 * ccnt[o][i] >= full and csum[o][i] / ccnt[o][i] > cworst:
                    cworst = csum[o][i] / ccnt[o][i]
                    cx, cy = (i % cw) * COLUMN_W - o * half, (i // cw) * COLUMN_H
        print(f"middle against the plain picture: mean difference {mean:.2f}, {100.0 * share:.2f} % of the pixels by "
              f"more than 48; worst {BLOCK}x{BLOCK} block {means[worst]:.1f} at x {wx}, y {wy} "
              f"({100.0 * wx / pw:.0f} %, {100.0 * wy / ph:.0f} % of the picture); {over} blocks above "
              f"{MAX_BLOCK_MEAN}; worst {COLUMN_W}x{COLUMN_H} block {cworst:.1f} at x {max(0, cx)}, y {cy}")
        if len(argv) == 5:
            rows = []
            for y in range(ph):
                line = bytearray(4 * pw)
                for x in range(pw):
                    v = min(255, int(means[(y // BLOCK) * bw + x // BLOCK] * 4))
                    line[4 * x:4 * x + 4] = bytes((v, v, v, 255))
                rows.append(bytes(line))
            write_png(argv[4], pw, ph, rows)
        if mean > MAX_MEAN or share > MAX_FAR_SHARE:
            problems.append(f"the middle 16:9 area is not the 16:9 result screen (mean difference {mean:.2f} > "
                            f"{MAX_MEAN} or {100.0 * share:.2f} % > {100.0 * MAX_FAR_SHARE:.1f} % far off)")
        if means[worst] > MAX_BLOCK_MEAN:
            problems.append(f"{over} blocks of the middle 16:9 area differ from the 16:9 result screen (worst "
                            f"{means[worst]:.1f} > {MAX_BLOCK_MEAN} at x {wx}, y {wy}): part of the screen is drawn "
                            f"in another place or cut away")
        if cworst > MAX_COLUMN_MEAN:
            problems.append(f"a narrow {COLUMN_W}x{COLUMN_H} block of the middle 16:9 area differs from the 16:9 "
                            f"result screen ({cworst:.1f} > {MAX_COLUMN_MEAN} at x {max(0, cx)}, y {cy}): a thin "
                            f"line, e.g. a scissor box edge one frame buffer pixel off (a seam between two boxes)")
    for p in problems:
        print("FAILED: " + p)
    if not problems:
        print("ok: the result screen in its 16:9 layout in the middle of the wider picture")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
