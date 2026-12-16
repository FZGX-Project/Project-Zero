#!/usr/bin/env python3
"""The race captures of the Master-class staff roll (0.6.0; docs/RENDERER.md "Copies read by the CPU",
docs/DIAGNOSTICS.md "Race captures"; ctests scenario_capture_store, _gl, _ultrawide, scenario_capture_staff_roll and
scenario_gp_ending_captures, driven by check_captures.cmake).

usage: python -I check_captures.py --log OUT.txt --dumps DIR --count N [--label LABEL] [--race] [--cap-screens]
                                   [--readback DIR2] [--report FILE]
       python -I check_captures.py --self-test DIR3

OUT.txt is the run's standard output, DIR its --dump folder: the frame dumps (frame_NNNNNN.png) and the pictures of the
captures that "!captures" wrote there (src/app/dev_commands.c: one line "captures[ LABEL]: count N", then per slot
"capture[ LABEL] S: mean M, std dev D, sha256 H, picture FILE"; the last "!captures" print with LABEL is used).
Checks:
  - the count is N, and every slot's picture is there;
  - every photo is a picture, not flat and not noise: its standard deviation (0..255) and its smoothness (the
    correlation of each texel with its right-hand neighbour: a photo of a race is smooth, memory that was never
    written - the leftover bytes of the heap - is not);
  - the photos differ from each other (the mean absolute difference of every pair of slots);
  - --race: the last slot is the race picture of the copy's frame: F is the frame of the run's last
    "[frame F] script: capture" line ("!wait-capture" fires in the frame of the store), and the frames F-3..F of DIR
    are reduced to the console's 320 x 224 grey (area average, the copy's intensity Y = 0.257 R + 0.504 G + 0.098 B
    + 16) and compared with the photo: the correlation over the centre (CENTRE of each side), and the share of 8 x 8
    blocks of the whole photo whose mean differs by at most BLOCK_TOL (the HUD sprites - "FINISH", the time - are
    drawn after the copy, so they are in the dump only). The dump of frame F itself must pass both thresholds (the
    photo is that picture without the HUD: measured) and fit better than the dumps of F-3..F-1, which are printed as
    context: a photo that fits an earlier frame best is a stale copy (it would pass both thresholds against that
    frame). Of a picture wider than 16:9 (an ultrawide run: the game's Wide Screen on and --aspect wider than 16:9)
    only the middle 16:9 part is reduced: the photo is the console's 16:9 view;
  - --cap-screens: each photo is drawn on its CAP screen of the staff roll (CAP01 = slot 0): in some frame dump of
    DIR the photo box of the 4:3 picture (native 296..615 x 112..335 of the 640 x 448 picture, a 320 x 224 sprite
    drawn 1:1, tinted sepia by the game) correlates with the slot, and the best frames of the slots come one after
    the other in slot order;
  - --readback DIR2: the FZGX_CAPTURE_DUMP folder of the run (copy_readback_NNN.png, docs/DIAGNOSTICS.md): slot S
    holds exactly what the read-back number S + 1 wrote into memory (every texel equal), so the ARAM slot the staff
    roll draws carries the read-back's bytes.
The thresholds below are set from the first runs with the read-back (the values each run measures are printed, and
--report writes them as JSON). Exit code 0 when every check holds, 1 otherwise (the reasons on standard output), 2 on
wrong arguments or missing files.
--self-test DIR3 (ctest scenario_check_captures_selftest, quick, CPU only, a few seconds): the --race check on made-up
frame dumps written into DIR3 (self_test below): the photo of the store frame passes, a photo of an earlier frame or
a run without the store frame's dump fails.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "render"))
from compare_dumps import read_png  # noqa: E402  (plain Python PNG tools of the repository)

WIDTH, HEIGHT = 320, 224  # a capture: GX_TF_I8 at half size of the 640 x 448 picture (game.c GAME_CAPTURE_*)
# Thresholds (None = measured and printed only), set from the first runs with the
# read-back (headless, internal scale 2, Vulkan; OpenGL and 21:9 alike), with the stub's values (without the
# read-back a slot keeps the leftover heap bytes or the zeros of the interview's buffer) for the wrong
# case:
# - std dev: the photos 25.8 .. 56.1 (capture_store 39.6, 21:9 38.4; the six of gp_ending_captures 36.8, 31.4, 49.3,
#   25.8, 56.1, 40.7); a slot of zeros 0 (the leftover heap bytes 77.4: noise, which the smoothness catches);
# - smoothness: the photos 0.934 .. 0.985; the leftover heap bytes 0.095;
# - pair difference: the six photos of a cup 24.9 (two dark races) .. 113.2; the stub's five race slots 0;
# - race correlation (centre, held down by the "FINISH" sprite the HUD draws over the middle after the copy): 0.519
#   (Vulkan, OpenGL), 0.510 (21:9) at frame F; frames F-1, F-2, F-3: 0.42, 0.36, 0.30; F-10: -0.01; F+5: 0.15; the
#   21:9 photo against the whole widened picture (no crop) 0.21, against its middle 4:3 0.21; the stub -0.05 .. -0.07;
# - race blocks: 0.893 (Vulkan, OpenGL), 0.898 (21:9) at frame F (median block difference 0.13 / 0.10); F-1 0.62,
#   F-2 0.50, F-3 0.43, F-10 0.26, F+5 0.35; the 21:9 photo against the whole widened picture 0.385, its middle 4:3
#   0.350; the stub 0.08 .. 0.10. Both are taken at frame F only: a photo one frame stale would
#   score about 0.52 / 0.89 against F-1 and pass there, but about 0.42 / 0.62 against F, and F-1 would fit it best;
# - CAP correlation: CAP01..CAP06 0.990 .. 0.999 (the photo box is drawn 1:1 and only tinted; the stub's box also
#   0.995, since it shows the slot whatever it holds: this check proves that the staff roll draws each slot in turn).
MIN_STD_DEV = 10.0         # each photo's standard deviation (0..255)
MIN_SMOOTHNESS = 0.7       # each photo's correlation of horizontal neighbours (-1..1)
MIN_PAIR_DIFF = 10.0       # mean absolute difference (0..255) of every pair of photos
MIN_RACE_CORRELATION = 0.4   # --race: correlation with the reduced race picture over the centre
MIN_RACE_BLOCK_SHARE = 0.75  # --race: share of 8 x 8 blocks within BLOCK_TOL of the reduced race picture
MIN_CAP_CORRELATION = 0.9    # --cap-screens: correlation of the photo box with the slot
CAP_MATCH = 0.5            # --cap-screens: a frame's box counts as a slot's photo from this correlation on
CENTRE = 0.6               # --race: the correlation is taken over the middle CENTRE of each side
BLOCK = 8                  # --race: block size in photo texels
BLOCK_TOL = 12.0           # --race: a block matches when its mean differs by at most this (0..255)
# The photo box of the staff roll in the 640 x 448 picture of the 4:3 game (measured on the 1280 x 896 dumps of
# unlock_gp_ending.txt: x 592..1231, y 224..671; the movie's 320 x 224 capture sprite, movie.c)
CAP_BOX = (296, 112, WIDTH, HEIGHT)


def grey_rows(path):
    """The picture as rows of grey values (the mean of R, G, B; 0..255 floats) and its size."""
    w, h, rows = read_png(path)
    return w, h, region(rows, 0, w, 0, h, False)


def region(rows, x0, x1, y0, y1, intensity):
    """The columns x0..x1-1 of the rows y0..y1-1 of RGBA rows as grey floats (0..255): the mean of R, G, B, or with
    `intensity` the GX copy's intensity Y (copy.frag)."""
    out = []
    for r in rows[y0:y1]:
        if intensity:
            out.append([min(255.0, 0.257 * r[4 * x] + 0.504 * r[4 * x + 1] + 0.098 * r[4 * x + 2] + 16.0)
                        for x in range(x0, x1)])
        else:
            out.append([(r[4 * x] + r[4 * x + 1] + r[4 * x + 2]) / 3.0 for x in range(x0, x1)])
    return out


def reduce_rect(rgba, fx0, fx1, fy0, fy1, intensity):
    """Area average of the rectangle [fx0, fx1) x [fy0, fy1) (pixels, fractions allowed) of RGBA rows to 320 x 224
    grey."""
    ix0, iy0 = int(fx0), int(fy0)
    ix1, iy1 = int(-(-fx1 // 1)), int(-(-fy1 // 1))
    rows = region(rgba, ix0, ix1, iy0, iy1, intensity)
    return reduce(rows, fx0 - ix0, fx1 - ix0, fy0 - iy0, fy1 - iy0)


def weights(src0, src1, n):
    """Area weights of the n output cells over the source range [src0, src1): per cell a list of (index, weight)."""
    step = (src1 - src0) / n
    cells = []
    for i in range(n):
        a = src0 + i * step
        b = a + step
        taps = []
        k = int(a)
        while k < b:
            cover = min(b, k + 1) - max(a, k)
            if cover > 1e-9:
                taps.append((k, cover / step))
            k += 1
        cells.append(taps)
    return cells


def reduce(rows, x0, x1, y0, y1, w=WIDTH, h=HEIGHT):
    """Area average of the rectangle [x0, x1) x [y0, y1) of rows (floats) to w x h."""
    wx = weights(x0, x1, w)
    wy = weights(y0, y1, h)
    tmp = {}
    out = []
    for taps in wy:
        line = [0.0] * w
        for k, f in taps:
            if k not in tmp:
                r = rows[k]
                tmp[k] = [sum(r[i] * c for i, c in t) for t in wx]
            r = tmp[k]
            for x in range(w):
                line[x] += r[x] * f
        out.append(line)
    return out


def stats(values):
    n = len(values)
    mean = sum(values) / n
    var = sum((v - mean) ** 2 for v in values) / n
    return mean, var ** 0.5


def correlation(a, b):
    n = len(a)
    ma, mb = sum(a) / n, sum(b) / n
    sab = saa = sbb = 0.0
    for x, y in zip(a, b):
        dx, dy = x - ma, y - mb
        sab += dx * dy
        saa += dx * dx
        sbb += dy * dy
    if saa <= 0.0 or sbb <= 0.0:
        return 0.0
    return sab / (saa * sbb) ** 0.5


def smoothness(rows):
    a, b = [], []
    for r in rows:
        a.extend(r[:-1])
        b.extend(r[1:])
    return correlation(a, b)


def centre(rows, fraction):
    h, w = len(rows), len(rows[0])
    mx, my = int(round(w * (1 - fraction) / 2)), int(round(h * (1 - fraction) / 2))
    return [v for r in rows[my:h - my] for v in r[mx:w - mx]]


def block_share(photo, other, tol):
    """The share of BLOCK x BLOCK blocks whose means differ by at most tol, and the median of the differences."""
    diffs = []
    for by in range(0, HEIGHT, BLOCK):
        for bx in range(0, WIDTH, BLOCK):
            sa = sb = 0.0
            for y in range(by, by + BLOCK):
                sa += sum(photo[y][bx:bx + BLOCK])
                sb += sum(other[y][bx:bx + BLOCK])
            diffs.append(abs(sa - sb) / (BLOCK * BLOCK))
    diffs.sort()
    return sum(1 for d in diffs if d <= tol) / len(diffs), diffs[len(diffs) // 2]


def check(value, minimum, what, failures, measured, key):
    measured[key] = round(value, 4)
    if minimum is None:
        return f"{value:.3f} (threshold not set yet)"
    if value < minimum:
        failures.append(f"{what}: {value:.3f} is below {minimum}")
        return f"{value:.3f} < {minimum}: FAIL"
    return f"{value:.3f} >= {minimum}"


def self_test(folder):
    """--self-test DIR: the --race check on made-up frame dumps written into DIR (no game material): a smooth grey
    pattern that moves from frame to frame, dumps of the frames F-3..F of a store at frame F (640 x 448, the 4:3
    picture at scale 1) and a photo made from one of them as the check reduces it. The photo of frame F must pass; a
    photo of F-1 or F-3 (a stale copy: the read-back handing back the copy of an earlier frame) and a run without the
    dump of frame F must fail. Each case has a folder of its own in DIR (written again by every run). Exit code 0 when
    every case comes out so, 1 otherwise."""
    import contextlib
    import io
    import math
    from compare_dumps import write_png  # noqa: E402

    os.makedirs(folder, exist_ok=True)
    store, w, h = 1003, 640, 448

    def picture(f):
        # separable sums of sines, so a pixel costs a few multiply-adds; the pattern moves 14 and 6 / 9 pixels a frame,
        # so neighbouring frames correlate only partly, as the race pictures around a capture do
        sx = [math.sin((x + 14 * f) / 37.0) for x in range(w)]
        cy = [math.cos((y - 6 * f) / 29.0) for y in range(h)]
        sa = [math.sin(0.7 * x / 53.0) for x in range(w)]
        ca = [math.cos(0.7 * x / 53.0) for x in range(w)]
        sb = [math.sin((0.5 * y - 9 * f) / 53.0) for y in range(h)]
        cb = [math.cos((0.5 * y - 9 * f) / 53.0) for y in range(h)]
        rows = []
        for y in range(h):
            row = bytearray()
            for x in range(w):
                v = int(128 + 60 * sx[x] * cy[y] + 40 * (sa[x] * cb[y] + ca[x] * sb[y]))
                row += bytes((v, v, v, 255))
            rows.append(bytes(row))
        return rows

    frames = {f: picture(f) for f in range(store - 3, store + 1)}
    failures = 0
    for name, photo_of, dumps, sub in (
            ("the photo of the store frame", store, range(store - 3, store + 1), "store"),
            ("a photo one frame stale", store - 1, range(store - 3, store + 1), "stale1"),
            ("a photo three frames stale", store - 3, range(store - 3, store + 1), "stale3"),
            ("no dump of the store frame (a photo one frame stale)", store - 1, range(store - 3, store), "nodump")):
        case = os.path.join(folder, sub)
        os.makedirs(case, exist_ok=True)
        for f in dumps:
            write_png(os.path.join(case, "frame_%06d.png" % f), w, h, frames[f])
        small = reduce_rect(frames[photo_of], 0.0, float(w), 0.0, float(h), True)
        write_png(os.path.join(case, "capture_0.png"), WIDTH, HEIGHT,
                  [bytes(c for v in r for c in (int(round(v)),) * 3 + (255,)) for r in small])
        log = os.path.join(case, "out.txt")
        with open(log, "w") as f:
            f.write("captures: count 1\ncapture 0: mean 0.00, std dev 0.00, sha256 %s, picture capture_0.png\n"
                    "[frame %d] script: capture (expected at frame %d: +0)\n" % ("0" * 64, store, store))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = main(["check_captures.py", "--log", log, "--dumps", case, "--count", "1", "--race"])
        want = 0 if photo_of == store and store in dumps else 1
        ok = rc == want
        failures += not ok
        print(f"check_captures self-test: {name}: exit {rc} ({'as expected' if ok else 'WRONG'}, expected {want})")
        print("  " + out.getvalue().rstrip().replace("\n", "\n  "))
    print(f"check_captures self-test: {'ok' if not failures else 'failed'}")
    return 1 if failures else 0


def main(argv):
    if len(argv) == 3 and argv[1] == "--self-test":
        return self_test(argv[2])
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--log", required=True)
    ap.add_argument("--dumps", required=True)
    ap.add_argument("--count", type=int, required=True)
    ap.add_argument("--label", default="")
    ap.add_argument("--race", action="store_true")
    ap.add_argument("--cap-screens", action="store_true")
    ap.add_argument("--readback")
    ap.add_argument("--report")
    args = ap.parse_args(argv[1:])
    with open(args.log, encoding="utf-8", errors="replace") as f:
        log = f.read()
    label = re.escape(" " + args.label) if args.label else ""
    prints = list(re.finditer(r"^captures%s: count (\d+)$" % label, log, re.M))
    if not prints:
        print(f"check_captures: no \"captures{' ' + args.label if args.label else ''}: count\" line in {args.log}")
        return 2
    last = prints[-1]
    count = int(last.group(1))
    failures = []
    measured = {"count": count}
    if count != args.count:
        failures.append(f"count {count}, expected {args.count}")
    slots = {}
    for m in re.finditer(r"^capture%s (\d+): mean ([0-9.]+), std dev ([0-9.]+), sha256 ([0-9a-f]{64}), picture (\S+)$"
                         % label, log[last.end():], re.M):
        slot = int(m.group(1))
        if slot in slots:
            break  # the next "!captures" print
        slots[slot] = {"mean": float(m.group(2)), "std": float(m.group(3)), "sha256": m.group(4),
                       "picture": m.group(5)}
    photos = {}
    for slot in range(count):
        if slot not in slots or slots[slot]["picture"] == "-":
            failures.append(f"slot {slot}: no picture written")
            continue
        path = os.path.join(args.dumps, slots[slot]["picture"])
        if not os.path.exists(path):
            failures.append(f"slot {slot}: {path} is missing")
            continue
        w, h, rows = grey_rows(path)
        if (w, h) != (WIDTH, HEIGHT):
            failures.append(f"slot {slot}: {path} is {w} x {h}, not {WIDTH} x {HEIGHT}")
            continue
        photos[slot] = rows
        flat = [v for r in rows for v in r]
        mean, std = stats(flat)
        smooth = smoothness(rows)
        std_text = check(std, MIN_STD_DEV, f"slot {slot} std dev", failures, measured, f"slot{slot}_std")
        smooth_text = check(smooth, MIN_SMOOTHNESS, f"slot {slot} smoothness", failures, measured, f"slot{slot}_smooth")
        print(f"check_captures: slot {slot}: mean {mean:.2f}, std dev {std_text}, smoothness {smooth_text}, "
              f"sha256 {slots[slot]['sha256'][:16]}")
    keys = sorted(photos)
    for i, a in enumerate(keys):
        for b in keys[i + 1:]:
            d = sum(abs(x - y) for ra, rb in zip(photos[a], photos[b]) for x, y in zip(ra, rb)) / (WIDTH * HEIGHT)
            print(f"check_captures: slots {a} and {b}: mean difference "
                  f"{check(d, MIN_PAIR_DIFF, f'slots {a} and {b} difference', failures, measured, f'pair{a}{b}')}")
    if args.race:
        stores = re.findall(r"^\[frame (\d+)\] script: capture(?:=\d+)? \(", log, re.M)
        slot = count - 1
        if not stores:
            failures.append("--race: no \"script: capture\" line (\"!wait-capture\") in the log")
        elif slot not in photos:
            failures.append(f"--race: no picture of slot {slot}")
        else:
            store = int(stores[-1])
            seen = {}  # frame -> (correlation, block share)
            for frame in range(store - 3, store + 1):
                path = os.path.join(args.dumps, "frame_%06d.png" % frame)
                if not os.path.exists(path):
                    print(f"check_captures: race frame {frame}: no dump")
                    continue
                w, h, rgba = read_png(path)
                # the dump's display aspect: its pixels have the EFB's shape (640 x 448 for a 4:3 picture)
                aspect = (w / h) * (448.0 / 640.0) * (4.0 / 3.0)
                k = max(1.0, aspect / (16.0 / 9.0))
                x0 = (w - w / k) / 2.0
                small = reduce_rect(rgba, x0, w - x0, 0.0, float(h), True)
                corr = correlation(centre(photos[slot], CENTRE), centre(small, CENTRE))
                share, median = block_share(photos[slot], small, BLOCK_TOL)
                print(f"check_captures: race frame {frame} ({w} x {h}, middle 1/{k:.3f}): correlation {corr:.3f}, "
                      f"blocks within {BLOCK_TOL:g}: {share:.3f}, median block difference {median:.2f}")
                seen[frame] = (corr, share)
            if store not in seen:
                failures.append(f"--race: no frame dump of the store frame {store} (move the dump window, "
                                f"check_captures.cmake DUMP_FROM)")
            else:
                # only the dump of the store frame counts; the three before it are context (a photo that fits one
                # of them better is a stale copy)
                best = max(seen, key=lambda frame: seen[frame][0])
                measured["race_frame_offset"] = best - store
                corr_text = check(seen[store][0], MIN_RACE_CORRELATION, "race correlation", failures, measured,
                                  "race_corr")
                blocks_text = check(seen[store][1], MIN_RACE_BLOCK_SHARE, "race blocks", failures, measured,
                                    "race_blocks")
                print(f"check_captures: race frame {store} (the store frame): correlation {corr_text}, blocks "
                      f"{blocks_text}; best correlation: frame {best} (store frame {best - store:+d})")
                if best != store:
                    failures.append(f"--race: the photo fits the dump of frame {best} better than that of the store "
                                    f"frame {store}: a copy {store - best} frame(s) old")
    if args.cap_screens:
        frames = sorted(int(m.group(1)) for m in
                        (re.match(r"frame_(\d+)\.png$", n) for n in os.listdir(args.dumps)) if m)
        # each frame showing a box counts for the slot it is most like; per slot its best such frame
        best = {slot: (None, -2.0) for slot in photos}
        flats = {slot: [v for r in photo for v in r] for slot, photo in photos.items()}
        for frame in frames:
            w, h, rgba = read_png(os.path.join(args.dumps, "frame_%06d.png" % frame))
            sx, sy = w / 640.0, h / 448.0
            bx, by, bw, bh = CAP_BOX
            box = reduce_rect(rgba, bx * sx, (bx + bw) * sx, by * sy, (by + bh) * sy, False)
            flat = [v for r in box for v in r]
            if stats(flat)[1] < 1.0:
                continue  # no photo (a WAIT, the fades' black)
            corr = {slot: correlation(flat, f) for slot, f in flats.items()}
            slot = max(corr, key=corr.get)
            if corr[slot] >= CAP_MATCH and corr[slot] > best[slot][1]:
                best[slot] = (frame, corr[slot])
        # (with MIN_CAP_CORRELATION None the findings below are printed only, not failures: without the read-back
        # the slots hold the same leftover bytes or zeros, which no frame can tell apart)
        problems = failures if MIN_CAP_CORRELATION is not None else []
        previous = -1
        for slot in sorted(best):
            frame, corr = best[slot]
            name = f"CAP{slot + 1:02d}"
            if frame is None:
                problems.append(f"--cap-screens: slot {slot}: no frame shows it in the photo box")
                print(f"check_captures: {name} (slot {slot}): no frame shows it in the photo box")
                continue
            corr_text = check(corr, MIN_CAP_CORRELATION, f"{name} correlation", failures, measured, f"cap{slot}_corr")
            print(f"check_captures: {name} (slot {slot}) best in frame {frame}: correlation {corr_text}")
            measured[f"cap{slot}_frame"] = frame
            if frame <= previous:
                problems.append(f"--cap-screens: slot {slot} is shown best in frame {frame}, not after the slot "
                                f"before it (frame {previous})")
                print(f"check_captures: {name} is shown best before the slot before it")
            previous = frame
    if args.readback:
        for slot in sorted(photos):
            path = os.path.join(args.readback, "copy_readback_%03d.png" % (slot + 1))
            if not os.path.exists(path):
                failures.append(f"--readback: slot {slot}: {path} is missing")
                continue
            w, h, rows = grey_rows(path)
            same = (w, h) == (WIDTH, HEIGHT) and rows == photos[slot]
            measured[f"slot{slot}_is_readback"] = same
            print(f"check_captures: slot {slot} {'equals' if same else 'DIFFERS from'} {os.path.basename(path)}")
            if not same:
                failures.append(f"--readback: slot {slot} is not what read-back {slot + 1} wrote")
    if args.report:
        with open(args.report, "w") as f:
            json.dump(measured, f, indent=1, sort_keys=True)
    for text in failures:
        print(f"check_captures: FAILED: {text}")
    print(f"check_captures: {'ok' if not failures else 'failed'} ({count} capture(s))")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
