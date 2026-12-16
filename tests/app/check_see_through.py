#!/usr/bin/env python3
"""The in-game menu turns mostly see-through while the Sharpening or Brightness slider is dragged
(docs/SETTINGS.md "Graphics"; ctest app_ingame_menu_picture, tests/app/check_menu_picture.cmake). The three pictures are
the menu's UI drawn over black (UI script "dump": render_overlay_rgba) before the slider is pressed, while it is held
and after it is let go. The menu's background covers most of the picture, so the median brightness (the largest of
R, G, B) of all pixels measures how much of it is drawn: while the slider is held it must be well under the one before
(at most 60 % of it), and after it is let go the same as before (within 2 levels).

usage: python -I tests/app/check_see_through.py <repository> <off.png> <on.png> <after.png>
"""
import os
import sys


def median_brightness(read_png, path):
    w, h, rows = read_png(path)
    counts = [0] * 256
    for row in rows:
        for i in range(0, len(row), 4):
            counts[max(row[i], row[i + 1], row[i + 2])] += 1
    half, seen = (w * h) // 2, 0
    for v in range(256):
        seen += counts[v]
        if seen > half:
            return w, h, v
    return w, h, 255


def main(argv):
    if len(argv) != 5:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(argv[1], "tools", "render"))
    from compare_dumps import read_png  # (plain Python PNG reader)

    names = ("before", "held", "after")
    values = {}
    for name, path in zip(names, argv[2:]):
        w, h, values[name] = median_brightness(read_png, path)
        print(f"{name}: {os.path.basename(path)} {w}x{h}, median brightness {values[name]}")
    ok = True
    if not values["held"] * 10 <= values["before"] * 6:
        print("FAILED: the menu is not see-through while the slider is held")
        ok = False
    if abs(values["after"] - values["before"]) > 2:
        print("FAILED: the menu does not cover the game as before once the slider is let go")
        ok = False
    if values["before"] < 8:
        print("FAILED: the menu's background is not seen in the picture")
        ok = False
    if ok:
        print("the in-game menu is mostly see-through while the slider is held, and as before once it is let go")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
