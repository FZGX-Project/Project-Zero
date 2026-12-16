#!/usr/bin/env python3
"""The game's own 4:3 setting wins over the ultrawide option (docs/WIDESCREEN.md "The game's Wide Screen option";
ctests ultrawide_game_4_3 and ultrawide_game_4_3_gl, driven by check_game_4_3.cmake).

usage: python -I check_game_4_3.py <screen.png> <plain.png> <aspect>

<screen.png> is a race picture of a run with --aspect <aspect> while the game is in its 4:3 screen mode, dumped with
--dump-screen <aspect> (the picture as a screen of that shape shows it); <plain.png> the same frame of the same
scenario without the ultrawide option (the game's own 4:3 picture). Checks:
  - the screen picture is as tall as the plain one and as wide as a screen of <aspect> at that height: the 4:3 picture
    was shown at 4:3 (a widened or stretched race would fill the screen and leave no bands);
  - its bands left and right of the middle 4:3 area are black;
  - the middle 4:3 area holds the race: not black, and close to the plain picture (rendered with the ultrawide
    option's wider EFB and narrowed, so edges differ a little; a doubled, shifted or stretched picture differs a lot).
Exit code 0 when every check holds, 1 otherwise (the reasons on standard output).
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "render"))
from compare_dumps import read_png  # noqa: E402  (plain Python PNG reader of the repository's tools)

# the middle against the plain picture: mean channel difference (0..255) and the share of pixels differing by more
# than 48 in a channel (measured 2026-11-03 at --scale 1, frame 4260 of title_to_race.txt: Vulkan 1.73 / 0.23 %,
# OpenGL 1.82 / 0.23 %; the same picture shifted by 8 pixels: 22.9 / 20 %, a doubled one: 64 / 57 %)
MAX_MEAN = 4.0
MAX_FAR_SHARE = 0.015


def aspect_value(text):
    if ":" in text:
        a, b = text.split(":", 1)
        return float(a) / float(b)
    return float(text)


def main(argv):
    if len(argv) != 4:
        print(__doc__)
        return 2
    sw, sh, srows = read_png(argv[1])
    pw, ph, prows = read_png(argv[2])
    aspect = aspect_value(argv[3])
    problems = []
    want_w = round(pw * aspect / (4.0 / 3.0))
    print(f"plain picture {pw} x {ph}, screen picture {sw} x {sh} (a {argv[3]} screen at this height: {want_w} x {ph})")
    if sh != ph or sw != want_w:
        problems.append(f"the screen picture is {sw} x {sh}, not {want_w} x {ph}: the race was not shown at 4:3 in the "
                        f"middle of the {argv[3]} screen")
    else:
        x0 = (sw - pw) // 2
        band_px = lit = 0
        for row in srows:
            for x in list(range(0, x0)) + list(range(x0 + pw, sw)):
                band_px += 1
                if max(row[4 * x], row[4 * x + 1], row[4 * x + 2]) > 0:
                    lit += 1
        print(f"bands: {x0} columns left, {sw - x0 - pw} right, {lit} of {band_px} pixels not black")
        if lit:
            problems.append(f"{lit} pixels of the bands left and right are not black")
        total = far = 0
        level = 0
        for srow, prow in zip(srows, prows):
            mid = srow[4 * x0:4 * (x0 + pw)]
            for i in range(0, 4 * pw, 4):
                d = [abs(mid[i + c] - prow[i + c]) for c in range(3)]
                total += d[0] + d[1] + d[2]
                far += max(d) > 48
                level += mid[i] + mid[i + 1] + mid[i + 2]
        n = pw * ph
        mean, share, bright = total / (3.0 * n), far / n, level / (3.0 * n)
        print(f"middle: mean level {bright:.1f}; against the plain picture: mean difference {mean:.2f}, "
              f"{100.0 * share:.2f} % of the pixels by more than 48")
        if bright < 16.0:
            problems.append(f"the middle 4:3 area is (nearly) black: mean level {bright:.1f}")
        if mean > MAX_MEAN or share > MAX_FAR_SHARE:
            problems.append(f"the middle 4:3 area is not the game's 4:3 race picture (mean difference {mean:.2f} > "
                            f"{MAX_MEAN} or {100.0 * share:.2f} % > {100.0 * MAX_FAR_SHARE:.1f} % far off)")
    for p in problems:
        print("FAILED: " + p)
    if not problems:
        print("ok: the game's 4:3 race shown at 4:3 with black bands on the wider screen")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
