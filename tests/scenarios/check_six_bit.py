#!/usr/bin/env python3
"""Console colours (docs/RENDERER.md "Console colours"; tests/scenarios/check_console_colour.cmake): every colour
channel of every pixel of the given pictures (frame dumps, PNG) must be one of the 64 values a 6-bit channel reads back
as, (q << 2) | (q >> 4). Prints per picture how many are not; exit code 1 when any picture has such a value.

usage: python -I tests/scenarios/check_six_bit.py <repository> <picture.png> ...
"""
import os
import sys


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(argv[1], "tools", "render"))
    from compare_dumps import read_png  # (plain Python PNG reader)

    six = bytearray(256)
    for q in range(64):
        six[(q << 2) | (q >> 4)] = 1
    bad_pictures = 0
    for path in argv[2:]:
        w, h, rows = read_png(path)
        off = 0
        for row in rows:
            for i in range(0, len(row), 4):
                off += (not six[row[i]]) + (not six[row[i + 1]]) + (not six[row[i + 2]])
        print(f"{os.path.basename(path)}: {w}x{h}, {off} channel values off the 64 six-bit values")
        bad_pictures += off > 0
    return 1 if bad_pictures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
