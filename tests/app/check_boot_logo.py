#!/usr/bin/env python3
"""The start-up logo (the Nintendo / SEGA screen, main.dol .data 0x80095EC0, read from the user's sys/main.dol by
src/app/dol_assets.cpp) on screen, and how long it stays (VIHoldBootLogo, src/app/boot_logo_hold.h
kBootLogoHoldRetraces).

usage: python -I tests/app/check_boot_logo.py <ProjectZero> <repository> <output folder> logo|hold

Needs FZGX_DATA (the extracted data folder); without it: "boot logo test skipped".

logo (ctest app_boot_logo, about 3 s): a headless virtual-time run of 12 frames, every presented picture dumped at the
    internal resolution 1 (640 wide; 448 lines: the game's NTSC frame buffer, its 480-line picture scaled down by the
    display copy, as on the console): frame 1 is black, and some frame of 2..12 shows the logo: bright pixels in the
    band of "Nintendo" (texels y 96-195, x 108-531) and in the band of "SEGA" (texels y 256-383, x 132-507), their rows
    scaled to the picture's lines, black everywhere else (4 pixels around the bands allowed for the filtering).
hold (ctest app_boot_logo_hold, about 12 s): the run above (40 frames) gives the port's own span: the presented pictures
    from the first logo picture up to the first different one; its output says that a headless run holds the logo 0
    retraces. A second run in real time in a hidden window (the stall catcher runs there) with --boot-logo-hold N
    (N = kBootLogoHoldRetraces of src/app/boot_logo_hold.h, the hold of a player's run; 30 if that is 0) must show the
    logo the port's span + N pictures (+-1), then another picture, and later a picture that is neither black nor the
    logo (the AV logo); its session log says the hold and its reason, has the stall catcher's start line and no
    "stall:" line (the held pictures are presented one a retrace, so no stall is seen). A third run, headless in virtual
    time, gets the hold only from its input script's line "0 !boot-logo-hold=N" (the line a problem report's input.txt
    starts with, so that it is played again with the session's hold): the logo again stays the port's span + N
    pictures, and the output names the script as the reason.
"""
import os
import re
import subprocess
import sys

BANDS = ((108, 96, 531, 195), (132, 256, 507, 383))  # x0, y0, x1, y1 (inclusive) in the 640x480 logo texture
MARGIN = 4
BRIGHT = 48  # a lit pixel of the logo (largest of R, G, B)
DARK = 16  # black (largest of R, G, B at most this)


def dumps(folder, frames):
    """frame number -> path of the frame_NNNNNN.png dumps 1..`frames` in `folder` (a run of `frames` frames dumping
    every one has just written all of them: older dumps of an earlier run of the test are overwritten or ignored)."""
    out = {}
    for name in os.listdir(folder):
        m = re.fullmatch(r"frame_(\d+)\.png", name)
        if m and 1 <= int(m.group(1)) <= frames:
            out[int(m.group(1))] = os.path.join(folder, name)
    return out


def look(read_png, path):
    """(width, height, lit pixels per band, bright pixels outside the bands and their margin, brightest level)."""
    w, h, rows = read_png(path)
    lit = [0, 0]
    outside = 0
    brightest = 0
    # the bands' rows in the picture (the display copy scales the 480 lines of the picture to the frame buffer's h)
    bands = [(x0, y0 * h // 480, x1, ((y1 + 1) * h + 479) // 480 - 1) for x0, y0, x1, y1 in BANDS]
    for y, row in enumerate(rows):
        for x in range(w):
            v = max(row[4 * x], row[4 * x + 1], row[4 * x + 2])
            if v <= DARK:
                continue
            brightest = max(brightest, v)
            near = False
            for i, (x0, y0, x1, y1) in enumerate(bands):
                if x0 <= x <= x1 and y0 <= y <= y1:
                    if v >= BRIGHT:
                        lit[i] += 1
                    near = True
                elif x0 - MARGIN <= x <= x1 + MARGIN and y0 - MARGIN <= y <= y1 + MARGIN:
                    near = True
            if not near:
                outside += 1
    return w, h, lit, outside, brightest


def logo_seen(w, h, lit, outside):
    return w == 640 and h in (448, 480) and lit[0] > 1000 and lit[1] > 1000 and outside == 0


def is_logo(read_png, path):
    w, h, lit, outside, _ = look(read_png, path)
    return logo_seen(w, h, lit, outside)


def run(cmd, env=None, timeout=120):
    e = dict(os.environ)
    if env:
        e.update(env)
    p = subprocess.run(cmd, env=e, capture_output=True, text=True, encoding="utf-8", errors="replace",
                       timeout=timeout)
    if p.returncode != 0:
        print(p.stdout)
        print(p.stderr)
        raise SystemExit(f"FAILED: the run ended with exit code {p.returncode}: {' '.join(cmd)}")
    return p.stdout + p.stderr


def hold_line(retraces, why):
    """The line main.cpp writes into the session log (and to the output) about the start-up logo's hold."""
    return f"start-up logo: held {retraces} more retraces after the game's own logo frames ({why})"


def headless_run(exe, data, out, name, frames, extra=(), expect_line=None):
    save, dump = os.path.join(out, name + "_save"), os.path.join(out, name)
    for d in (save, dump):
        os.makedirs(d, exist_ok=True)
    text = run([exe, "--data", data, "--save", save, "--headless", "--virtual-time", "--scale", "1", "--frames",
                str(frames), "--dump", dump, "--dump-every", "1"] + list(extra))
    if "data: sys/main.dol: the start-up logo and the synthesized sound waves read" not in text:
        print(text)
        raise SystemExit("FAILED: no session line saying main.dol's logo was read")
    if expect_line is not None and expect_line not in text:
        print(text)
        raise SystemExit(f"FAILED: no line '{expect_line}' in the output of the run '{name}'")
    return dumps(dump, frames)


def logo_span(read_png, frames):
    """(first logo frame, pictures identical to it from there on, the first different frame) or None."""
    first = next((n for n in sorted(frames) if is_logo(read_png, frames[n])), None)
    if first is None:
        return None
    with open(frames[first], "rb") as f:
        logo = f.read()  # (the PNG writer is deterministic: the same picture gives the same file)
    n = first
    while n + 1 in frames:
        with open(frames[n + 1], "rb") as f:
            if f.read() != logo:
                break
        n += 1
    return first, n - first + 1, (n + 1 if n + 1 in frames else None)


def main(argv):
    if len(argv) != 5 or argv[4] not in ("logo", "hold"):
        print(__doc__)
        return 2
    exe, repo, out, mode = argv[1:5]
    data = os.environ.get("FZGX_DATA", "")
    if not data or not os.path.isfile(os.path.join(data, "sys", "main.dol")):
        print("boot logo test skipped: FZGX_DATA not set to a data folder")
        return 0
    sys.path.insert(0, os.path.join(repo, "tools", "render"))
    from compare_dumps import read_png  # (plain Python PNG reader)

    os.makedirs(out, exist_ok=True)
    if mode == "logo":
        frames = headless_run(exe, data, out, "logo", 12)
        if 1 not in frames:
            raise SystemExit("FAILED: no frame 1 dumped")
        w, h, lit, outside, brightest = look(read_png, frames[1])
        print(f"frame 1: {w}x{h}, brightest level {brightest}")
        if w != 640 or h not in (448, 480) or brightest > DARK:
            raise SystemExit("FAILED: frame 1 is not a black 640x448 (or 640x480) picture")
        for n in range(2, 13):
            if n in frames:
                w, h, lit, outside, brightest = look(read_png, frames[n])
                print(f"frame {n}: lit pixels Nintendo {lit[0]}, SEGA {lit[1]}; bright pixels elsewhere {outside}")
                if logo_seen(w, h, lit, outside):
                    print(f"the start-up logo is on screen at frame {n}")
                    return 0
        raise SystemExit("FAILED: no frame of 2..12 shows the logo in its two bands on black")

    # hold: the port's own span, then a real-time run with the hold
    text = open(os.path.join(repo, "src", "app", "boot_logo_hold.h"), encoding="utf-8").read()
    m = re.search(r"constexpr long kBootLogoHoldRetraces = (\d+);", text)
    if not m:
        raise SystemExit("FAILED: kBootLogoHoldRetraces not found in src/app/boot_logo_hold.h")
    hold = int(m.group(1)) or 30
    plain = logo_span(read_png, headless_run(exe, data, out, "plain", 40, expect_line=hold_line(0, "a headless run")))
    if plain is None or plain[2] is None:
        raise SystemExit(f"FAILED: the logo or its end is not in the 40 frames of the run without a hold ({plain})")
    first, span, after = plain
    print(f"without a hold: the logo from frame {first}, {span} pictures, a different one at frame {after}")

    save, dump = os.path.join(out, "held_save"), os.path.join(out, "held")
    for d in (save, dump):
        os.makedirs(d, exist_ok=True)
    logs = os.path.join(save, "logs")
    logs_before = set(os.listdir(logs)) if os.path.isdir(logs) else set()  # (earlier runs of this test)
    frames_needed = first + span + hold + 40
    run([exe, "--data", data, "--save", save, "--null-audio", "--scale", "1", "--frames", str(frames_needed),
         "--dump", dump, "--dump-every", "1", "--boot-logo-hold", str(hold)],
        env={"FZGX_HIDDEN_WINDOW": "1"}, timeout=120)
    frames = dumps(dump, frames_needed)
    held = logo_span(read_png, frames)
    if held is None or held[2] is None:
        raise SystemExit(f"FAILED: the logo or its end is not in the run with the hold ({held})")
    h_first, h_span, h_after = held
    print(f"with --boot-logo-hold {hold} (real time, hidden window): the logo from frame {h_first}, {h_span} pictures, "
          f"a different one at frame {h_after}")
    ok = True
    if abs(h_span - (span + hold)) > 1:
        print(f"FAILED: the logo stayed {h_span} pictures, expected {span} + {hold} = {span + hold} (+-1)")
        ok = False
    later = None
    for n in sorted(k for k in frames if k >= h_after):
        w, h, lit, outside, brightest = look(read_png, frames[n])
        if brightest > DARK and outside > 1000:
            later = n
            break
        if n > h_after + 30:
            break
    if later is None:
        print("FAILED: no picture after the logo shows something else (the AV logo)")
        ok = False
    else:
        print(f"frame {later}: the next screen (the AV logo)")
    # the hold from an input script's "!boot-logo-hold=N" (a problem report's input.txt), headless in virtual time
    script = os.path.join(out, "hold_script.txt")
    with open(script, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"# check_boot_logo.py: the start-up logo's hold from the script alone\n0 !boot-logo-hold={hold}\n")
    scripted = logo_span(read_png, headless_run(exe, data, out, "scripted", frames_needed, ["--input", script],
                                                hold_line(hold, "the input script's !boot-logo-hold")))
    if scripted is None or scripted[2] is None:
        print(f"FAILED: the logo or its end is not in the run with the script's hold ({scripted})")
        ok = False
    else:
        print(f"with the script line '0 !boot-logo-hold={hold}' (headless, virtual time): the logo from frame "
              f"{scripted[0]}, {scripted[1]} pictures, a different one at frame {scripted[2]}")
        if abs(scripted[1] - (span + hold)) > 1:
            print(f"FAILED: the logo stayed {scripted[1]} pictures, expected {span} + {hold} = {span + hold} (+-1)")
            ok = False
    logs_now = os.listdir(logs) if os.path.isdir(logs) else []
    logs_found = [os.path.join(logs, f) for f in logs_now if f not in logs_before and f.endswith(".log")]
    if len(logs_found) != 1:
        print(f"FAILED: expected one new session log in {logs}, found {len(logs_found)}")
        ok = False
    else:
        log = open(logs_found[0], encoding="utf-8", errors="replace").read()
        if hold_line(hold, "--boot-logo-hold") not in log:
            print(f"FAILED: the session log has no line '{hold_line(hold, '--boot-logo-hold')}'")
            ok = False
        if "stall catcher: not on this system yet" in log:
            print("(the stall catcher is not on this system: its part is skipped)")
        elif "stall catcher: looks at the game thread" not in log:
            print("FAILED: the session log has no stall catcher start line")
            ok = False
        else:
            stalls = [line for line in log.splitlines() if "stall: " in line]
            for line in stalls:
                print("FAILED: " + line)
            ok = ok and not stalls
    if ok:
        print(f"the logo stays the port's {span} pictures + the hold's {hold} (option or script), then the game goes "
              f"on; no stall")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
