#!/usr/bin/env python3
"""Compares two folders of frame dumps (ProjectZero --dump) picture by picture, e.g. the same deterministic scenario rendered
with Vulkan and with OpenGL (docs/RENDERER.md "OpenGL backend").

usage:
  python -I tools/render/compare_dumps.py <dir a> <dir b> [--diff-dir DIR] [--worst N] [--tolerance T] [--csv FILE]
                                         [--jobs N] [--max-over-share P]

Per frame (the PNG files both folders have): the share of pixels that differ in any of R, G, B; the share that differ
by more than the tolerance (default 8 of 255); the largest and the mean channel difference (over all pixels). With
--diff-dir, difference images of the N worst frames (default 5; worst = most pixels over the tolerance, then most
differing pixels): <name>.diff.png = |a - b| per channel times 8, and <name>.mask.png = white where the pixel differs
by more than the tolerance. Plain Python (no numpy / PIL): frames whose files are byte-identical are not decoded, the
others are compared by --jobs processes at a time (default: the number of processors). Exit code 0, 1 when there is
nothing to compare or a frame's size differs; with --max-over-share P, 2 when a frame has more than P % of its pixels
over the tolerance (tests/scenarios/compare_gl_runs.cmake: OpenGL and Vulkan pictures that may differ by rounding).
"""
import concurrent.futures
import os
import struct
import sys
import zlib


def read_png(path):
    """RGBA8 rows (list of bytes) of an 8-bit RGB / RGBA PNG."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, idat, w = 8, [], 0
    h = depth = ctype = interlace = 0
    while pos < len(data):
        (n,) = struct.unpack(">I", data[pos:pos + 4])
        kind = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    if depth != 8 or ctype not in (2, 6) or interlace:
        raise ValueError(f"{path}: only 8-bit RGB / RGBA PNGs without interlacing")
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(b"".join(idat))
    stride = w * bpp
    rows, prev = [], bytes(stride)
    for y in range(h):
        off = y * (stride + 1)
        ft, line = raw[off], bytearray(raw[off + 1:off + 1 + stride])
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b, c = prev[i], prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 255
        prev = bytes(line)
        if bpp == 3:  # -> RGBA
            rgba = bytearray(w * 4)
            rgba[0::4], rgba[1::4], rgba[2::4] = prev[0::3], prev[1::3], prev[2::3]
            rgba[3::4] = b"\xff" * w
            rows.append(bytes(rgba))
        else:
            rows.append(prev)
    return w, h, rows


def write_png(path, w, h, rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + r for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def compare(a, b, tol, want_images):
    """Statistics of two pictures of the same size (RGB; alpha ignored) and, if asked, the difference images."""
    w, h, ra = a
    _, _, rb = b
    differ = over = 0
    maxd = 0
    total = 0
    diff_rows, mask_rows = [], []
    blank = bytes([0, 0, 0, 255]) * w
    for y in range(h):
        la, lb = ra[y], rb[y]
        if la == lb:
            if want_images:
                diff_rows.append(blank)
                mask_rows.append(blank)
            continue
        d = [abs(x - z) for x, z in zip(la, lb)]
        d[3::4] = [0] * w
        total += sum(d)
        m = max(d)
        maxd = max(maxd, m)
        px = [max(d[i], d[i + 1], d[i + 2]) for i in range(0, 4 * w, 4)]
        differ += sum(1 for v in px if v)
        over += sum(1 for v in px if v > tol)
        if want_images:
            dr = bytearray(min(255, v * 8) for v in d)
            dr[3::4] = b"\xff" * w
            diff_rows.append(bytes(dr))
            mr = bytearray(blank)
            for i, v in enumerate(px):
                if v > tol:
                    mr[4 * i:4 * i + 3] = b"\xff\xff\xff"
            mask_rows.append(bytes(mr))
    n = w * h
    return {
        "differ": differ / n,
        "over": over / n,
        "max": maxd,
        "mean": total / (n * 3),
        "diff_rows": diff_rows,
        "mask_rows": mask_rows,
    }


def compare_files(da, db, name, tol):
    """One frame of both folders: its statistics (without the difference rows), or a size message."""
    pa, pb = os.path.join(da, name), os.path.join(db, name)
    with open(pa, "rb") as fa, open(pb, "rb") as fb:
        if fa.read() == fb.read():  # the same file: the same picture (no decoding)
            return {"differ": 0.0, "over": 0.0, "max": 0, "mean": 0.0, "name": name, "size": None}
    a, b = read_png(pa), read_png(pb)
    if a[:2] != b[:2]:
        return f"{name}: sizes differ ({a[0]}x{a[1]} / {b[0]}x{b[1]})"
    r = compare(a, b, tol, False)
    del r["diff_rows"], r["mask_rows"]
    r["name"], r["size"] = name, a[:2]
    return r


def main(argv):
    args = [a for a in argv[1:]]
    opts = {"--diff-dir": None, "--worst": "5", "--tolerance": "8", "--csv": None, "--jobs": str(os.cpu_count() or 4),
            "--max-over-share": None}
    pos = []
    i = 0
    while i < len(args):
        if args[i] in opts and i + 1 < len(args):
            opts[args[i]] = args[i + 1]
            i += 2
        elif args[i] in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            pos.append(args[i])
            i += 1
    if len(pos) != 2:
        print(__doc__)
        return 1
    da, db = pos
    tol, worst = int(opts["--tolerance"]), int(opts["--worst"])
    pngs = [set(n for n in os.listdir(d) if n.endswith(".png")) for d in (da, db)]
    names = sorted(pngs[0] & pngs[1])
    if not names:
        print(f"no frame dumps in both {da} and {db}")
        return 1
    results, bad = [], 0
    with concurrent.futures.ProcessPoolExecutor(max_workers=max(1, int(opts["--jobs"]))) as pool:
        for r in pool.map(compare_files, [da] * len(names), [db] * len(names), names, [tol] * len(names)):
            if isinstance(r, str):
                print(r)
                bad += 1
            else:
                results.append(r)
    print(f"{'frame':28} {'differ %':>9} {'>' + str(tol) + ' %':>8} {'max':>4} {'mean':>7}")
    for r in results:
        print(f"{r['name']:28} {100 * r['differ']:9.3f} {100 * r['over']:8.3f} {r['max']:4d} {r['mean']:7.3f}")
    if results:
        n = len(results)
        same = sum(1 for r in results if r["differ"] == 0)
        print(f"{n} frames: {same} identical; mean share differing {100 * sum(r['differ'] for r in results) / n:.3f} %,"
              f" over the tolerance {100 * sum(r['over'] for r in results) / n:.3f} %;"
              f" largest difference {max(r['max'] for r in results)}")
    if opts["--csv"]:
        with open(opts["--csv"], "w") as f:
            f.write("frame,differ,over_tolerance,max,mean\n")
            for r in results:
                f.write(f"{r['name']},{r['differ']:.6f},{r['over']:.6f},{r['max']},{r['mean']:.4f}\n")
    if opts["--diff-dir"] and results:
        os.makedirs(opts["--diff-dir"], exist_ok=True)
        ranked = sorted(results, key=lambda r: (r["over"], r["differ"]), reverse=True)[:worst]
        for r in ranked:
            if r["differ"] == 0:
                continue
            name = r["name"]
            a, b = read_png(os.path.join(da, name)), read_png(os.path.join(db, name))
            full = compare(a, b, tol, True)
            w, h = a[:2]
            stem = os.path.join(opts["--diff-dir"], name[:-4])
            write_png(stem + ".diff.png", w, h, full["diff_rows"])
            write_png(stem + ".mask.png", w, h, full["mask_rows"])
            print(f"wrote {stem}.diff.png / .mask.png")
    if bad:
        return 1
    if opts["--max-over-share"] is not None:
        limit = float(opts["--max-over-share"])
        too_far = [r["name"] for r in results if 100 * r["over"] > limit]
        if too_far:
            print(f"more than {limit} % of the pixels differ by more than {tol} levels in: {' '.join(too_far)}")
            return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
