#!/usr/bin/env python3
"""Writes the pictures of a Windows icon file as the folder of PNG files that macOS' iconutil makes an .icns from.

    python3 -I tools/package/ico_to_iconset.py <icon.ico> <folder.iconset>

Every picture of the icon must be a PNG (tools/package/make_icon.ps1 writes them so). Sizes without a place in an
.icns file are left out.
"""
import os
import struct
import sys

# the .iconset file names per picture size in pixels (iconutil's fixed names; "@2x": for Retina displays)
NAMES = {
    16: ["icon_16x16.png"],
    32: ["icon_16x16@2x.png", "icon_32x32.png"],
    64: ["icon_32x32@2x.png"],
    128: ["icon_128x128.png"],
    256: ["icon_128x128@2x.png", "icon_256x256.png"],
}
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def main(icon, folder):
    with open(icon, "rb") as f:
        data = f.read()
    _, kind, count = struct.unpack_from("<HHH", data, 0)
    if kind != 1:
        sys.exit("%s: not an icon file" % icon)
    os.makedirs(folder)
    for i in range(count):
        width, _, _, _, _, _, size, offset = struct.unpack_from("<BBBBHHII", data, 6 + 16 * i)
        picture = data[offset:offset + size]
        if not picture.startswith(PNG_SIGNATURE):
            sys.exit("%s: picture %d is not a PNG" % (icon, i))
        for name in NAMES.get(width or 256, []):  # (a width of 0 means 256)
            with open(os.path.join(folder, name), "wb") as f:
                f.write(picture)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
