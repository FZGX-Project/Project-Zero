#!/usr/bin/env python3
"""Long-play stability check: runs the native game for a long time through repeated play and reports whether memory,
handles, threads, renderer resources, voices, streams, the game's heaps or the per-frame cost grow
(tools/perf/longplay_report.py judges each session's memory log).

usage:
  python -I tools/perf/longplay.py run --exe build/<dir>/src/app/ProjectZero.exe --data <data> --out <scratch folder>
         [--sessions attract,gp,menus,story] [--minutes 60] [--realtime] [--parallel 3] [--scale 1]
         [--renderer vulkan|opengl] [--args="--edge-smoothing msaa4 --post-smoothing smaa ..."] [--window hidden|none]
         [--timeout-minutes M] [--lldb PATH]
  python -I tools/perf/longplay.py scripts <folder> [--minutes 60]      (only writes the input scripts)
  python -I tools/perf/longplay.py rescan <out>/<session> ...           (the reports of finished sessions again)
  python -I tools/perf/longplay.py self-test <scratch folder>           (the scan of the output lines, --args)

Sessions (each a separate run from a fresh save folder, in a window never shown or headless: --window; input scripts
in src/app/input_script.h format, generated from tests/scenarios/boot_to_title.txt):
  attract  the title screen's attract loop (demo races on changing courses) for the whole time
  gp       Grand Prix cups one after the other ("!unlock-all", AX cup, novice, Blue Falcon; "!autopilot" drives every
           race, A pulsed between the races: results, standings, the cup's end, the ceremony, the notices, the mode
           select and the next cup - the menus remember the last choices); about 22 minutes of game time per cup;
           the game data is saved after every cup
  gpcups   the same through the five cups in turn (RUBY .. AX: 25 courses), one cup per run, run one after another
  menus    mode select -> OPTIONS -> back, PILOT PROFILES -> back, CUSTOMIZE -> back, again and again (a menu module
           loaded and released three times per cycle)
  story    all nine story chapters (NORMAL, after "!unlock-all") one after the other and again: the chapter's movie
           (skipped with A), mission screen, machine settings, the mission with A held, then the pause or fail menu ->
           Quit -> YES -> the chapter select
--minutes is game time (59.94 frames a second). Virtual time (default) runs several times faster than real time and
is deterministic; --realtime runs at the real pace (with --null-audio: the sound card path without sound).
--window (0.8.1): "hidden" (the default) runs each session in a window that is never shown (FZGX_HIDDEN_WINDOW=1,
--no-launcher, --null-audio, a settings.ini of a 640x480 window without vsync in its save folder), so that every
picture is presented to a swapchain as in a player's run; "none" runs it headless (--headless: no window, no present).
The graphics driver keeps the GPU times of every submission until the next present (P-850, docs/PROBLEMS.md: the
graphics driver of the test PC grows that list by about 16 bytes a frame, for the whole run, when nothing is presented), so a
headless session's process totals rise by a driver list that no player's run has. A window never shown is an
unattended run as --headless is (docs/DIAGNOSTICS.md "Crash and hang reports"): a crash, a fatal error or a hang writes
its report into <out>/<session>/save/reports and ends the program with its exit code, without a message box.
--timeout-minutes (0.8.1): the wall-clock limit of each session, by default three times its game time plus 10 minutes
(a 60-minute session: 190 minutes; virtual time runs faster than the game's pace); 0: none. A session still running at
its limit is stopped (its process ended by its PID), reported as failed ("timeout after N min": exit_code.txt gets
"timeout N") and the batch goes on with the next session. Before it is stopped, what it was doing is kept (Windows): a
minidump of the process, <out>/<session>/timeout.dmp (the crash handler's contents, docs/DIAGNOSTICS.md), and the
stacks of all its threads read from that dump by lldb (--lldb, by default the one on PATH), timeout_stacks.txt;
timeout.txt says what was written or why not, and the session's report repeats it.
--args (0.8.0) adds program arguments to every run (e.g. the graphics options of docs/SETTINGS.md); give it as
--args="..." (several --args add up; the text is split like a shell line). The options the program can confirm
(--edge-smoothing, --post-smoothing, --shadow-quality, --anisotropic, --texture-filter, --console-colour) are checked
in the run: the input script gets "!expect-...=VALUE" at frame 6000 and every 10 minutes after it (src/app/main.cpp:
the run ends with exit code 1 when the renderer does not run VALUE), and each check must print its "... in use:
VALUE" line; the others are listed as not checked.
Each session writes <out>/<session>/{mem.csv, perf.csv, out.txt, err.txt, run.json, exit_code.txt, dump/, save/}
(the tool empties <out>/<session> first: give each batch a new --out); the report of each
(tools/perf/longplay_report.py) is printed at the end and written to <out>/<session>/report.txt, after (0.8.0) the
run's lines of out.txt and err.txt: "fatal:", "error:", "[saves]", the renderer's errors (its real formats: "[opengl
error]", "render: OpenGL error", "render: Vulkan error", the Vulkan validation layer's "[vulkan error]", "... failed",
an edge or post-process smoothing that "is off:" or "is not available", a draw that "does not fit", and the warnings
of an EFB copy that "could not be read back" or of "unknown display list commands", ...), a renderer line on no list
("render other": looked at before it is called harmless), a failed option check, "render: warning" (also "[opengl
warning]", "[vulkan warning]") and "stall:" (a line that begins with it, whatever its stack names; counted, the first
40 of each kind shown), and every renderer line ("render:", "[opengl", "[vulkan") counted by its text. The exit code
is non-zero if a run failed
(exit code, "not decompiled yet", PANIC, a line of a failing kind: fatal, error, [saves] (a save the program had to
restore or could not write), render error, render other, option check; or an option check without its line) or the
report flags a growing value (our own values beyond their thresholds, the process totals beyond 64 MB per session or
8 MB in the last hour: longplay_report.py). "rescan" writes the reports of finished session folders again (after a
change of this tool or of longplay_report.py; the game is not run again).
"""
import argparse
import contextlib
import io
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time

# (0.8.0) the lines of a run's out.txt / err.txt written into its report: (kind, what marks it, fails the run). A line
# counts once, for the first kind it matches (classify_line). A line that begins with "stall:" is a stall line whatever
# its stack names (the stall catcher's stacks can name renderer functions). The renderer's lines (with "render:",
# "[opengl" or "[vulkan") are its warnings (shown; but a warning that a picture is lost, RENDER_WARNING_ERROR_MARKS,
# fails as an error), its errors (RENDER_ERROR_MARKS: they fail), its informational lines (RENDER_INFO_MARKS: listed
# with the other renderer lines only) and any other renderer line, which fails as "render other" until it has been
# looked at (a harmless new message is then added to RENDER_INFO_MARKS, an error to RENDER_ERROR_MARKS).
SCAN_KINDS = (("fatal", "\"fatal:\"", True),
              ("render warning", "\"render: warning\", \"[opengl warning]\", \"[vulkan warning]\"", False),
              ("render error", "a renderer line with an error text (RENDER_ERROR_MARKS), or a warning that a copy "
               "could not be read back or of unknown display list commands", True),
              ("error", "\"error:\"", True),
              ("saves", "\"[saves]\"", True),
              ("option check", "\"expect-... failed:\" (an option of --args the renderer does not run)", True),
              ("render other", "a renderer line on no list (neither an error nor a known informational line)", True),
              ("stall", "\"stall:\" (at the line's start: whatever its stack names)", False))
SCAN_SHOWN = 40  # lines shown per kind
# the renderer's error texts (src/render: gl_device.cpp "[opengl error]" from the driver's debug output, "render: OpenGL
# error 0x..."; vk_device.cpp "render: Vulkan error N", "... failed", "[vulkan error]" from the validation layer
# (FZGX_VK_VALIDATE=1); the edge / post-process smoothing that cannot run ("is off:", "is not available", "refused"); a
# dropped draw ("does not fit the vertex ring"); a lost device ...)
RENDER_ERROR_MARKS = ("[opengl error]", "[vulkan error]", "OpenGL error", "Vulkan error", " failed", "could not",
                      "cannot", "is off:", "does not fit", "refused", "not available", "does not compile",
                      "does not link", "not a complete", " lost", "skipped", "no OpenGL", "no Vulkan", "no context",
                      "no second context", "no presenter thread", "no window", "needed", "not installed",
                      "made to fail", "FZGX_FORCE")
RENDER_WARNING_MARKS = ("render: warning", "[opengl warning]", "[vulkan warning]",
                        "further driver messages are not shown")
# the renderer's warnings of a picture or draws lost (gx_texture.cpp: an EFB copy "could not be read back from the GPU",
# the game then reads the old picture; src/app/diag.cpp: "N unknown display list commands in the last second", draws
# lost): they fail the run as renderer errors
RENDER_WARNING_ERROR_MARKS = ("could not be read back", "unknown display list commands")
# the renderer's informational lines (what runs, what was made and how long it took, the read-backs of the captures;
# 0.9.1: gl_device.cpp's "render: OpenGL started in N ms: contexts ..., N shaders and N programs ..., the rest ...")
RENDER_INFO_MARKS = ("EFB copy read back to memory", "edge smoothing: MSAA ", "edge smoothing: supersampling ",
                     "edge smoothing: off", "asked for, the GPU offers", "asked for, OpenGL offers", " made in ",
                     "swapchain made", "swapchain rebuilt", "shadow pass", "draws in", "came from other threads",
                     "use the second context", "presenter thread swapped", "render: Vulkan device ",
                     "render: OpenGL started in ")


def is_render_line(line):
    return "render:" in line or "[opengl" in line or "[vulkan" in line


def classify_line(line):
    """The SCAN_KINDS kind of one output line, "render info" for an informational renderer line, or None."""
    if "fatal:" in line:
        return "fatal"
    if line.lstrip().startswith("stall:"):
        return "stall"  # its stack may name renderer functions (fzgx::render::...): still a stall, shown only
    render = is_render_line(line)
    if render and any(m in line for m in RENDER_WARNING_MARKS):
        return "render error" if any(m in line for m in RENDER_WARNING_ERROR_MARKS) else "render warning"
    if render and any(m in line for m in RENDER_ERROR_MARKS):
        return "render error"
    if "error:" in line:
        return "error"
    if "[saves]" in line:
        return "saves"
    if "expect-" in line and " failed: " in line:
        return "option check"
    if render:
        return "render info" if any(m in line for m in RENDER_INFO_MARKS) else "render other"
    if "stall:" in line:
        return "stall"
    return None


def scan_lines(texts):
    """{kind: [lines]} of the run's output texts (out.txt, err.txt) for each kind of SCAN_KINDS, plus "render" (every
    renderer line, whatever its kind; not a stall line whose stack names the renderer)."""
    found = {kind: [] for kind, _, _ in SCAN_KINDS}
    found["render"] = []
    for name, text in texts:
        for line in text.splitlines():
            kind = classify_line(line)
            if kind and kind != "render info":
                found[kind].append("%s: %s" % (name, line.rstrip()))
            if is_render_line(line) and kind != "stall":
                found["render"].append(line.rstrip())
    return found


def distinct_texts(lines):
    """[(count, text)] of `lines` with their numbers replaced by N, the most frequent first."""
    counts = {}
    for line in lines:
        key = re.sub(r"[0-9]+(\.[0-9]+)?", "N", line)
        counts[key] = counts.get(key, 0) + 1
    return sorted(((n, t) for t, n in counts.items()), key=lambda x: (-x[0], x[1]))


def scan_report(found):
    """(the report's text, the kinds that fail the run)."""
    lines = ["Lines of the run's out.txt / err.txt (tools/perf/longplay.py):"]
    failing = []
    for kind, mark, fails in SCAN_KINDS:
        n = len(found[kind])
        lines.append("  %s (%s): %d%s" % (kind, mark, n, " - FAILS THE RUN" if n and fails else ""))
        for line in found[kind][:SCAN_SHOWN]:
            lines.append("    " + line)
        if n > SCAN_SHOWN:
            lines.append("    ... %d more" % (n - SCAN_SHOWN))
        if n and fails:
            failing.append(kind)
    texts = distinct_texts(found.get("render", []))
    lines.append("  the renderer's lines (\"render:\", \"[opengl\"; numbers as N): %d, %d different" % (
        len(found.get("render", [])), len(texts)))
    for n, text in texts[:SCAN_SHOWN]:
        lines.append("    %6d x %s" % (n, text))
    if len(texts) > SCAN_SHOWN:
        lines.append("    ... %d more texts" % (len(texts) - SCAN_SHOWN))
    return "\n".join(lines) + "\n", failing


# (0.8.0) the options of --args that the run checks: "--option VALUE" -> the input script gets "!COMMAND=VALUE" at the
# check frames (main.cpp: the program prints "WHAT in use: MODE" and ends with exit code 1 when the renderer does not
# run VALUE), and every check must have printed its line. Options without such a command (--sharpening, --brightness,
# --scaling, --texture-sharpness) are listed as not checked.
OPTION_CHECKS = {"--edge-smoothing": ("expect-edge", "edge smoothing"),
                 "--post-smoothing": ("expect-post", "post-process smoothing"),
                 "--shadow-quality": ("expect-shadow", "shadow quality"),
                 "--anisotropic": ("expect-anisotropic", "anisotropic filtering"),
                 "--texture-filter": ("expect-texture-filter", "texture filter"),
                 "--console-colour": ("expect-console-colour", "console colours")}
CHECK_FIRST = 6000    # the first check: a race (gp), a demo race (attract), a chapter (story), a menu (menus)
CHECK_EVERY = 36000   # then every 10 minutes of game time


def option_checks(args):
    """([(command, what, value)] of the checked options, [option] of the unchecked ones) of the program arguments."""
    checks, unchecked = [], []
    i = 0
    while i < len(args):
        opt, value = args[i], None
        if "=" in opt and opt.startswith("--"):
            opt, value = opt.split("=", 1)
        elif i + 1 < len(args) and not args[i + 1].startswith("--"):
            value = args[i + 1]
            i += 1
        i += 1
        if opt in OPTION_CHECKS and value:
            checks.append(OPTION_CHECKS[opt] + (value,))
        elif opt.startswith("--") and opt not in ("--renderer",):
            unchecked.append(opt + ("=" + value if value else ""))
    return checks, unchecked


def check_frames(frames):
    return list(range(CHECK_FIRST, frames - 600, CHECK_EVERY))


def add_checks(lines, checks, frames):
    """The script `lines` with a line "F !COMMAND=VALUE ..." at each check frame F, kept in frame order (a line with
    only commands leaves the controllers as they are, src/app/input_script.h)."""
    if not checks:
        return lines
    pending = [(f, "%d %s  # (longplay.py: the options of --args)" % (f, " ".join("!%s=%s" % (c, v) for c, _, v in checks)))
               for f in check_frames(frames)]
    out = []
    for line in lines:
        head = line.split("#", 1)[0].split()
        if head and head[0].isdigit():
            while pending and pending[0][0] < int(head[0]):
                out.append(pending.pop(0)[1])
        out.append(line)
    out += [text for _, text in pending]
    return out


def option_report(checks, unchecked, n_checks, out_text):
    """(the report's text, failing) of the option checks: each "WHAT in use: VALUE" line printed n_checks times."""
    if not checks and not unchecked:
        return "", False
    lines = ["Options of --args (checked with !expect-... at frame %d and every %d frames after it: %d checks):" % (
        CHECK_FIRST, CHECK_EVERY, n_checks)]
    bad = False
    for command, what, value in checks:
        seen = [ln for ln in out_text.splitlines() if ln.startswith(what + " in use: ")]
        right = [ln for ln in seen if ln == "%s in use: %s" % (what, value)]
        ok = len(right) == n_checks and len(seen) == n_checks
        bad = bad or not ok
        lines.append("  %s (!%s=%s): %d of %d checks printed \"%s in use: %s\"%s" % (
            what, command, value, len(right), n_checks, what, value,
            "" if ok else " - FAILS THE RUN (other lines: %s)" % (sorted(set(seen) - set(right)) or "none")))
    for opt in unchecked:
        lines.append("  %s: not checked (no !expect command for it)" % opt)
    return "\n".join(lines) + "\n", bad


def extra_args(values):
    """The program arguments of every --args value (split like a shell line, quotes kept together)."""
    out = []
    for value in values or []:
        out += shlex.split(value, posix=True)
    return out

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
BOOT = os.path.join(REPO, "tests", "scenarios", "boot_to_title.txt")
FPS = 60000.0 / 1001.0
CUPS = ["RUBY", "SAPPHIRE", "EMERALD", "DIAMOND", "AX"]


def boot_lines():
    with open(BOOT) as f:
        return [ln.rstrip("\n") for ln in f]


def script_attract(frames):
    return boot_lines() + ["# nothing pressed from here on: the title's attract loop (demo races) for %d frames" % frames]


def script_gp(frames, cup=4):
    lines = boot_lines() + [
        "# title -> START -> mode select (GRAND PRIX) -> !unlock-all -> GRAND PRIX -> NOVICE -> %s CUP" % CUPS[cup],
        "2100 START", "2110", "2300 !unlock-all", "2400 A", "2410", "2650 A", "2660"]
    t = 2900
    for _ in range(cup):
        lines += ["%d RIGHT" % t, "%d" % (t + 10)]
        t += 40
    lines += ["3050 A", "3060",
              "# machine select (Blue Falcon) -> the computer drives player 1 in every race",
              "3300 A", "3310 !autopilot", "4050 A", "4060", "4750 A", "4760",
              "# A pulsed 20 frames out of every 300 from now on: course intros, results, standings, 'Proceed to Next',",
              "# the cup's end, the ceremony, the notices, the mode select (GRAND PRIX), NOVICE, the same cup, the machine",
              "5400 A:20/300"]
    return lines


def script_menus(frames):
    lines = boot_lines() + ["# title -> mode select (GRAND PRIX) -> DOWN DOWN: CUSTOMIZE",
                            "2100 START", "2110", "2400 DOWN", "2410", "2440 DOWN", "2450"]
    t, c = 2600, 0
    seq = [(0, "RIGHT"), (10, ""), (40, "A"), (50, ""), (600, "B"), (610, ""),
           (1000, "RIGHT"), (1010, ""), (1040, "A"), (1050, ""), (1600, "B"), (1610, ""),
           (2000, "LEFT"), (2010, ""), (2040, "LEFT"), (2050, ""), (2080, "A"), (2090, ""), (2640, "B"), (2650, "")]
    while t + 3040 <= frames:
        c += 1
        lines.append("# cycle %d: OPTIONS in/out, PILOT PROFILES in/out, CUSTOMIZE in/out" % c)
        lines += [("%d %s" % (t + dt, b)).rstrip() for dt, b in seq]
        t += 3040
    return lines


def script_story(frames, pulse=6000, hold=1500):
    lines = boot_lines() + ["# title -> mode select: !unlock-all -> DOWN RIGHT: STORY -> chapter select (Prologue)",
                            "2100 START", "2110", "2300 !unlock-all", "2400 DOWN", "2410", "2450 RIGHT", "2460",
                            "2500 A", "2510"]
    t, loop = 2900, 0
    while True:
        loop += 1
        for c in range(1, 10):
            seq = []
            if c == 1 and loop > 1:  # back from chapter 9 to chapter 1
                for k in range(8):
                    seq += [(k * 40, "LEFT"), (k * 40 + 10, "")]
                base = 8 * 40 + 40
            else:
                seq += [(0, "RIGHT"), (10, "")]
                base = 40
            end = base + 200 + pulse + hold
            seq += [(base, "A"), (base + 10, ""), (base + 60, "A"), (base + 70, ""), (base + 200, "A:10/120"),
                    (base + 200 + pulse, "A"), (end, "START"), (end + 10, ""), (end + 100, "UP"), (end + 110, ""),
                    (end + 150, "A"), (end + 160, ""), (end + 300, "LEFT"), (end + 310, ""), (end + 350, "A"),
                    (end + 360, "")]
            if t + end + 960 > frames:
                return lines
            lines.append("# loop %d chapter %d: RIGHT -> A (NORMAL) -> A (movie) -> A pulsed (movie, mission screen, "
                         "machine settings, course intro) -> A held -> pause/fail menu: UP (Quit) A, LEFT A (YES)"
                         % (loop, c))
            lines += [("%d %s" % (t + dt, b)).rstrip() for dt, b in seq]
            t += end + 960


def write_script(path, lines):
    with open(path, "w") as f:
        f.write("# generated by tools/perf/longplay.py\n" + "\n".join(lines) + "\n")


def sessions_for(names, frames):
    out = []
    for n in names:
        if n == "attract":
            out.append(("attract", script_attract(frames), frames))
        elif n == "gp":
            out.append(("gp", script_gp(frames), frames))
        elif n == "gpcups":
            per = max(90000, frames // 5)
            for i, cup in enumerate(CUPS):
                out.append(("gp_" + cup.lower(), script_gp(per, i), per))
        elif n == "menus":
            out.append(("menus", script_menus(frames), frames))
        elif n == "story":
            out.append(("story", script_story(frames), frames))
        else:
            raise SystemExit("unknown session %s" % n)
    return out


def parser():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sp = sub.add_parser("scripts")
    sp.add_argument("folder")
    sp.add_argument("--sessions", default="attract,gp,menus,story")
    sp.add_argument("--minutes", type=float, default=60)
    rp = sub.add_parser("run")
    rp.add_argument("--exe", required=True)
    rp.add_argument("--data", required=True)
    rp.add_argument("--out", required=True)
    rp.add_argument("--sessions", default="attract,gp,menus,story")
    rp.add_argument("--minutes", type=float, default=60)
    rp.add_argument("--realtime", action="store_true")
    rp.add_argument("--parallel", type=int, default=3)
    rp.add_argument("--scale", type=int, default=1)
    rp.add_argument("--dump-every", type=int, default=6000)
    rp.add_argument("--renderer", choices=["vulkan", "opengl"], help="ProjectZero --renderer (default: its own, Vulkan)")
    rp.add_argument("--args", action="append", default=[],
                    help="more ProjectZero arguments for every run, as --args=\"...\" (split like a shell line)")
    rp.add_argument("--window", choices=["hidden", "none"], default="hidden",
                    help="hidden (default): a window never shown, every picture presented as in a player's run, "
                         "unattended as headless (a crash, fatal error or hang ends with its report, no message box); "
                         "none: headless (no present: the driver's list of P-850 grows)")
    rp.add_argument("--timeout-minutes", type=float, default=None,
                    help="each session's wall-clock limit in minutes (default: three times its game time plus 10; "
                         "0: none); a session still running then is stopped and fails (\"timeout after N min\")")
    rp.add_argument("--lldb", default=None,
                    help="the lldb that reads the stacks out of a stopped session's minidump (default: lldb on PATH)")
    cp = sub.add_parser("rescan", help="the report of finished session folders again (after a change of this tool)")
    cp.add_argument("folders", nargs="+")
    tp = sub.add_parser("self-test")
    tp.add_argument("folder")
    tp.add_argument("--lldb", default=None,
                    help="as for run (default: lldb on PATH; without one the stacks are not checked)")
    return ap


# (0.8.1) --window hidden: the settings of the session's window (its save folder's settings.ini; the window is never
# shown: FZGX_HIDDEN_WINDOW=1): windowed 640x480, no vsync (MAILBOX or immediate: a present never waits for the
# display, so that virtual time keeps its pace), the internal scale of --scale
HIDDEN_WINDOW_SETTINGS = ("[graphics]\nwindow_mode = windowed\nwindow_width = 640\nwindow_height = 480\n"
                          "internal_scale = %d\nvsync = 0\n")


def run_command(a, d, n, script):
    """The program's command line of one session run in folder `d` (`n` frames, input script `script`)."""
    window = getattr(a, "window", "none")
    cmd = [a.exe, "--data", a.data, "--save", os.path.join(d, "save")]
    cmd += ["--no-launcher"] if window == "hidden" else ["--headless"]
    cmd += ["--scale", str(a.scale),
            "--frames", str(n), "--input", script, "--dump", os.path.join(d, "dump"), "--dump-every",
            str(a.dump_every), "--perf-csv", os.path.join(d, "perf.csv"), "--mem-log", os.path.join(d, "mem.csv"),
            "--mem-every", "1200"]
    if a.realtime:
        cmd += ["--null-audio"]
    else:
        cmd += ["--virtual-time"] + (["--null-audio"] if window == "hidden" else [])
    if a.renderer:
        cmd += ["--renderer", a.renderer]
    return cmd + extra_args(a.args)


def session_limit_minutes(a, frames):
    """The wall-clock limit of one session run of `frames` frames, in minutes (0: none): --timeout-minutes, else three
    times its game time plus 10 minutes (virtual time runs faster than the game's pace, --realtime at it)."""
    limit = getattr(a, "timeout_minutes", None)
    if limit is not None:
        return max(0.0, limit)
    return 3 * frames / FPS / 60 + 10


# (0.8.1) the minidump of a session stopped at its limit has the crash handler's contents (src/app/crash.cpp: data
# segments, indirectly referenced memory, thread information, unloaded modules, the process's thread data; memory that
# cannot be read is left out)
MINIDUMP_TYPE = 0x00000001 | 0x00000040 | 0x00001000 | 0x00000020 | 0x00000100 | 0x00020000
LLDB_SECONDS = 120  # lldb's limit for reading the stacks out of that minidump


def write_minidump(pid, path):
    """Writes a minidump of the running process `pid` to `path` (Windows: MiniDumpWriteDump of dbghelp.dll). Returns
    "" when it was written, else why not."""
    if os.name != "nt":
        return "only on Windows"
    import ctypes
    import msvcrt
    from ctypes import wintypes
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    dbghelp = ctypes.WinDLL("dbghelp", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    dbghelp.MiniDumpWriteDump.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.HANDLE, wintypes.DWORD,
                                          ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    dbghelp.MiniDumpWriteDump.restype = wintypes.BOOL
    # PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_DUP_HANDLE
    process = kernel32.OpenProcess(0x0400 | 0x0010 | 0x0040, False, pid)
    if not process:
        return "OpenProcess: error %d" % ctypes.get_last_error()
    try:
        with open(path, "wb") as f:
            ok = dbghelp.MiniDumpWriteDump(process, pid, msvcrt.get_osfhandle(f.fileno()), MINIDUMP_TYPE, None, None,
                                           None)
            error = ctypes.get_last_error()
    finally:
        kernel32.CloseHandle(process)
    return "" if ok else "MiniDumpWriteDump: error 0x%08x" % (error & 0xFFFFFFFF)


def capture_stuck(p, folder, exe=None, lldb=None):
    """What a session's process (subprocess.Popen `p`) was doing, kept before it is stopped at its limit: a minidump of
    it, <folder>/timeout.dmp (Windows), and the stacks of all its threads read from that dump by `lldb` ("thread
    backtrace all", with the program `exe` for its symbols), <folder>/timeout_stacks.txt. <folder>/timeout.txt says
    what was written or why not (the session's report repeats it). Returns its lines."""
    notes = []
    dump = os.path.join(folder, "timeout.dmp")
    t0 = time.time()
    why = write_minidump(p.pid, dump)
    if why:
        notes += ["minidump: none (%s)" % why, "stacks: none (no minidump)"]
    else:
        notes.append("minidump: timeout.dmp (%.1f MB, %.1f s)" % (os.path.getsize(dump) / 2**20, time.time() - t0))
        if not lldb:
            notes.append("stacks: none (no lldb: lldb -b -c timeout.dmp <program> -o \"thread backtrace all\")")
        else:
            cmd = [lldb, "-b", "-c", dump] + ([exe] if exe else []) + ["-o", "thread backtrace all"]
            try:
                r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=LLDB_SECONDS)
            except subprocess.TimeoutExpired:
                notes.append("stacks: none (lldb did not finish in %d s)" % LLDB_SECONDS)
            except OSError as e:
                notes.append("stacks: none (lldb: %s)" % e)
            else:
                text = r.stdout + r.stderr
                with open(os.path.join(folder, "timeout_stacks.txt"), "w") as f:
                    f.write(text)
                threads = len(re.findall(r"^[ *]*thread #\d+", text, re.M))
                notes.append("stacks: timeout_stacks.txt (%d threads; lldb exit %d)" % (threads, r.returncode))
    with open(os.path.join(folder, "timeout.txt"), "w") as f:
        f.write("".join(line + "\n" for line in notes))
    for line in notes:
        print("timeout: " + line, flush=True)
    return notes


def stop_if_over(p, started, limit_minutes, now=None, folder=None, exe=None, lldb=None):
    """Stops a session's process (subprocess.Popen `p`, started at time.time() `started`) by its PID when it has run
    longer than `limit_minutes` of wall-clock time (0: no limit). The program ends a crash, fatal error or hang itself
    (an unattended run writes its report and exits): this is the guard against what would still keep it running (a
    message box nobody can click, a hang the watchdog does not see). With `folder` its state is kept first
    (capture_stuck: minidump and stacks; `exe` the program, `lldb` the debugger). True when it was stopped."""
    if not limit_minutes or (time.time() if now is None else now) - started <= limit_minutes * 60:
        return False
    print("timeout: PID %d still running after %g min (the session's limit)" % (p.pid, limit_minutes), flush=True)
    if folder:
        capture_stuck(p, folder, exe, lldb)
    p.kill()  # (TerminateProcess / SIGKILL of that PID)
    try:
        p.wait(timeout=60)
    except subprocess.TimeoutExpired:
        pass
    print("timeout: PID %d stopped" % p.pid, flush=True)
    return True


def run_env(a, d):
    """The environment of one session run in folder `d`; with --window hidden also writes its save/settings.ini."""
    env = dict(os.environ)
    if getattr(a, "window", "none") == "hidden":
        os.makedirs(os.path.join(d, "save"), exist_ok=True)
        with open(os.path.join(d, "save", "settings.ini"), "w") as f:
            f.write(HIDDEN_WINDOW_SETTINGS % a.scale)
        env["FZGX_HIDDEN_WINDOW"] = "1"
    return env


def stuck_state_diffs(folder, lldb):
    """The self-test's check of what capture_stuck kept in `folder` of a stopped process (a sleeping Python): on
    Windows a minidump, and with `lldb` the stacks of its threads read from it. Returns the differences."""
    try:
        with open(os.path.join(folder, "timeout.txt")) as f:
            kept = f.read()
    except OSError:
        return ["%s: no timeout.txt" % folder]
    if os.name != "nt":
        return [] if kept.startswith("minidump: none (only on Windows)\n") else ["%s: timeout.txt %r" % (folder, kept)]
    diffs = []
    head = b""
    if os.path.exists(os.path.join(folder, "timeout.dmp")):
        with open(os.path.join(folder, "timeout.dmp"), "rb") as f:
            head = f.read(4)
    if not kept.startswith("minidump: timeout.dmp (") or head != b"MDMP":
        diffs.append("%s: no minidump (timeout.txt %r)" % (folder, kept))
    if not lldb:
        if "\nstacks: none (no lldb: " not in kept:
            diffs.append("%s: without lldb, timeout.txt %r" % (folder, kept))
        return diffs
    stacks = ""
    if os.path.exists(os.path.join(folder, "timeout_stacks.txt")):
        with open(os.path.join(folder, "timeout_stacks.txt"), errors="replace") as f:
            stacks = f.read()
    threads = re.search(r"\nstacks: timeout_stacks\.txt \((\d+) threads; lldb exit 0\)\n", kept)
    if not threads or int(threads.group(1)) < 1 or not re.search(r"frame #0: 0x[0-9a-fA-F]+ \S+`", stacks):
        diffs.append("%s: stacks (timeout.txt %r): %r" % (folder, kept, stacks[:600]))
    return diffs


def self_test(folder, lldb=None):
    """The scan of a run's output lines and --args, on made-up text (no game run); the time limit with real processes
    (`lldb`: the debugger that reads a stopped one's stacks, None: not checked)."""
    os.makedirs(folder, exist_ok=True)
    failures = []
    out = ("scene: MD_TITLE\nrace: start: Grand Prix (kind 1)\nrender: warning: an EFB copy (640x480 RGBA8) could "
           "not ...\n[saves] -> restored the backup\nrace: P1 finished: x\n"
           # the renderer's informational lines (listed, no kind)
           "render: edge smoothing: MSAA 4x\nrender: EFB copy read back to memory: 160x120 RGBA8 from 1280x960, the "
           "whole picture, picture 123, 1.0 ms\nrender: shadow pass (very high) at 4x the internal resolution: a "
           "2560x1920 target\nedge smoothing in use: msaa4\n")
    # the renderer's real error formats (src/render/gl/gl_device.cpp, gl_draw.cpp, gl_msaa.cpp, gl_postaa.cpp,
    # vulkan/vk_device.cpp, vk_pipelines.cpp, vk_draw.cpp, vk_msaa.cpp, vk_postaa.cpp)
    render_errors = ["[opengl error] GL_INVALID_OPERATION error generated.",
                     "render: OpenGL error 0x0502 (found at the end of: the draw batch)",
                     "render: Vulkan error -4 at vk_device.cpp:400 (vkQueueSubmit(...))",
                     "render: buffer allocation of 1048576 bytes failed",
                     "render: pipeline creation failed (key 0000abcd, one sample)",
                     "render: edge smoothing (4 samples) is off: its EFB could not be made",
                     "render: post-process smoothing: SMAA is not available (its textures could not be made)",
                     "render: OpenGL: SMAA is not available (its textures could not be made)",
                     "render: draw of 70000 vertices does not fit the vertex ring",
                     "render: edge smoothing: the driver refused a multisampled EFB",
                     "render: error: the GPU device was lost (driver crash or reset); the picture stops",
                     # (0.8.0 release) the Vulkan validation layer (vk_device.cpp debug_cb, FZGX_VK_VALIDATE=1) and the
                     # warnings of a lost picture or lost draws (gx_texture.cpp, src/app/diag.cpp)
                     "[vulkan error] Validation Error: [ VUID-vkCmdDraw-None-08600 ] Object 0: handle = 0x1",
                     "render: warning: an EFB copy (640x480 RGBA8) could not be read back from the GPU; its memory "
                     "keeps the old picture",
                     "render: warning: 1200 unknown display list commands in the last second (total 5000)"]
    # (0.8.0 release) a stall line whose stack names renderer functions (and " lost"): still a stall, no renderer line
    stall_stack = ("stall: 312 ms without a game picture (after frame 100, scene MD_GAME) while in a race | stack: "
                   "fzgx::render::vk::VkBackend::end_frame()+0x1a4 <- av_swap_buffers+0x4d (time lost)")
    err = ("stall: 312 ms without a game picture\nfatal: crash: EXCEPTION_ACCESS_VIOLATION\ncard: error: x\n" +
           "\n".join(render_errors) + "\n[opengl warning] a performance message\nrender: a message on no list\n"
           "render: post-process smoothing: SMAA's 3 pipelines and 2 textures made in 1.2 ms on the pipeline worker "
           "thread\nexpect-edge=msaa4 failed: the renderer runs off\n[vulkan warning] Validation Performance "
           "Warning: x\n" + stall_stack + "\n")
    found = scan_lines([("out.txt", out), ("err.txt", err)])
    counts = {kind: len(lines) for kind, lines in found.items() if kind != "render"}
    want = {"fatal": 1, "error": 1, "saves": 1, "render warning": 3, "render error": len(render_errors),
            "option check": 1, "render other": 1, "stall": 2}
    if counts != want:
        failures.append("scan counts %s, expected %s" % (counts, want))
    if len(found["render"]) != len(render_errors) + 8:
        failures.append("renderer lines %d, expected %d" % (len(found["render"]), len(render_errors) + 8))
    # (0.9.1) the OpenGL start's line (gl_device.cpp GlBackend::init): informational
    gl_started = ("render: OpenGL started in 6702 ms: contexts 380 ms, 8 shaders and 9 programs 6150 ms, the rest "
                  "172 ms")
    for line, kind in ((stall_stack, "stall"), (render_errors[-3], "render error"),
                       ("[vulkan warning] Validation Performance Warning: x", "render warning"),
                       (gl_started, "render info")):
        if classify_line(line) != kind:
            failures.append("%r is %s, expected %s" % (line, classify_line(line), kind))
    text, failing = scan_report(found)
    if sorted(failing) != ["error", "fatal", "option check", "render error", "render other", "saves"] or \
            "FAILS THE RUN" not in text or "1 x render: edge smoothing: MSAA Nx" not in text:
        failures.append("failing kinds %s" % failing)
    _, failing = scan_report(scan_lines([("out.txt", "race: start\nrender: warning: x\nrender: edge smoothing: off\n"
                                          "render: swapchain made (for the window): 1280x960\n" + gl_started + "\n"),
                                         ("err.txt", "stall: 1\n[opengl warning] x\n[vulkan warning] x\n" +
                                          stall_stack + "\n")]))
    if failing:
        failures.append("warnings, informational lines and stalls fail the run: %s" % failing)
    # the options of --args: the checks in the script and their lines in the run's output
    checks, unchecked = option_checks(["--edge-smoothing", "msaa4", "--post-smoothing=smaa", "--shadow-quality",
                                       "very_high", "--anisotropic", "16x", "--sharpening", "50", "--console-colour",
                                       "on", "--brightness", "-10"])
    if [c for c, _, _ in checks] != ["expect-edge", "expect-post", "expect-shadow", "expect-anisotropic",
                                     "expect-console-colour"] or unchecked != ["--sharpening=50", "--brightness=-10"]:
        failures.append("option checks %s, unchecked %s" % (checks, unchecked))
    script = add_checks(["0", "# x", "5400 A:20/300", "50000 B", "50010"], checks[:2], 100000)
    frames_seen = [int(ln.split()[0]) for ln in script if ln.split() and ln.split()[0].isdigit()]
    if frames_seen != sorted(frames_seen) or len(script) != 8 or \
            script[3] != "6000 !expect-edge=msaa4 !expect-post=smaa  # (longplay.py: the options of --args)":
        failures.append("script with checks %s" % script)
    right = "edge smoothing in use: msaa4\npost-process smoothing in use: smaa\n"
    if option_report(checks[:2], [], 3, right * 3)[1] or not option_report(checks[:2], [], 3, right * 2)[1] or \
            not option_report(checks[:1], [], 1, "edge smoothing in use: off\n")[1]:
        failures.append("option report")
    a = parser().parse_args(["run", "--exe", "x.exe", "--data", "d", "--out", folder, "--renderer", "opengl",
                             "--args=--edge-smoothing msaa4 --post-smoothing smaa", "--args=--sharpening 50"])
    cmd = run_command(a, os.path.join(folder, "gp"), 1000, "in.txt")
    tail = ["--renderer", "opengl", "--edge-smoothing", "msaa4", "--post-smoothing", "smaa", "--sharpening", "50"]
    if cmd[-len(tail):] != tail or "--virtual-time" not in cmd:
        failures.append("command line %s" % cmd)
    # (0.8.1) --window: hidden (the default) presents to a window never shown, none runs headless
    if a.window != "hidden" or "--headless" in cmd or "--no-launcher" not in cmd or "--null-audio" not in cmd:
        failures.append("hidden window command line %s" % cmd)
    env = run_env(a, os.path.join(folder, "gp"))
    with open(os.path.join(folder, "gp", "save", "settings.ini")) as f:
        ini = f.read()
    if env.get("FZGX_HIDDEN_WINDOW") != "1" or "vsync = 0" not in ini or "internal_scale = 1" not in ini:
        failures.append("hidden window settings %r, FZGX_HIDDEN_WINDOW %r" % (ini, env.get("FZGX_HIDDEN_WINDOW")))
    a = parser().parse_args(["run", "--exe", "x.exe", "--data", "d", "--out", folder, "--window", "none"])
    cmd = run_command(a, os.path.join(folder, "attract"), 1000, "in.txt")
    env_none = run_env(a, os.path.join(folder, "attract"))
    if "--headless" not in cmd or "--no-launcher" in cmd or "--null-audio" in cmd or \
            env_none.get("FZGX_HIDDEN_WINDOW") != os.environ.get("FZGX_HIDDEN_WINDOW"):
        failures.append("headless command line %s" % cmd)
    # (0.8.1) the session's wall-clock limit: three times its game time plus 10 minutes, or --timeout-minutes (0: none);
    # a process still running at its limit is stopped by its PID, the session fails as "timeout after N min" (also in
    # "rescan")
    a = parser().parse_args(["run", "--exe", "x.exe", "--data", "d", "--out", folder, "--minutes", "60"])
    frames = int(a.minutes * 60 * FPS)
    if abs(session_limit_minutes(a, frames) - 190) > 0.01:
        failures.append("default limit of a 60-minute session %g min, expected 190" % session_limit_minutes(a, frames))
    for value, want in (("5", 5), ("0.5", 0.5), ("0", 0)):
        a = parser().parse_args(["run", "--exe", "x.exe", "--data", "d", "--out", folder, "--timeout-minutes", value])
        if session_limit_minutes(a, frames) != want:
            failures.append("--timeout-minutes %s: limit %g" % (value, session_limit_minutes(a, frames)))
    # before it is stopped, the process's state is kept in the session's folder: a minidump (Windows) and, with lldb,
    # the stacks of its threads read from it; timeout.txt says what was written
    stuck = os.path.join(folder, "stuck")
    shutil.rmtree(stuck, ignore_errors=True)  # (this test's own output of an earlier run)
    os.makedirs(stuck)
    sleeper = subprocess.Popen([sys.executable, "-I", "-c", "import time; time.sleep(300)"])
    try:
        log = io.StringIO()
        with contextlib.redirect_stdout(log):
            within = stop_if_over(sleeper, time.time() - 50, 1, folder=stuck, exe=sys.executable, lldb=lldb)
            no_limit = stop_if_over(sleeper, time.time() - 9000, 0, folder=stuck, exe=sys.executable, lldb=lldb)
            if within or no_limit or sleeper.poll() is not None or os.path.exists(os.path.join(stuck, "timeout.txt")):
                failures.append("a process within its limit (or without one) was stopped")
            over = stop_if_over(sleeper, time.time() - 70, 1, folder=stuck, exe=sys.executable, lldb=lldb)
        if not over or sleeper.poll() is None or "PID %d still running after 1 min" % sleeper.pid not in log.getvalue():
            failures.append("a process over its limit: stopped %s, exit %s, %r" % (over, sleeper.poll(),
                                                                                  log.getvalue()))
    finally:
        if sleeper.poll() is None:
            sleeper.kill()
            sleeper.wait()
    failures += stuck_state_diffs(stuck, lldb)
    # the batch goes on after a session stopped at its limit: with --parallel 1 the second session starts only after
    # the first one was stopped (its exit_code.txt written), ends by itself and passes
    batch = os.path.join(folder, "batch")
    a = parser().parse_args(["run", "--exe", sys.executable, "--data", "d", "--out", batch, "--parallel", "1",
                             "--window", "none", "--timeout-minutes", "0.02"] + (["--lldb", lldb] if lldb else []))
    started = []

    def launch(name, cmd, **kw):
        started.append((name, os.path.exists(os.path.join(batch, "attract", "exit_code.txt"))))
        code = "import time; time.sleep(300)" if name == "attract" else "pass"
        return subprocess.Popen([sys.executable, "-I", "-c", code], **kw)

    log = io.StringIO()
    with contextlib.redirect_stdout(log):
        labels = run_batch(a, [("attract", ["0"], 600), ("menus", ["0"], 600)], launch, poll_seconds=0.2)
    codes = {}
    for name in ("attract", "menus"):
        with open(os.path.join(batch, name, "exit_code.txt")) as f:
            codes[name] = f.read().split()
    if started != [("attract", False), ("menus", True)] or codes["attract"][2:] != ["timeout", "0.02"] or \
            len(codes["menus"]) != 2 or codes["menus"][0] != "0" or "attract (timeout after 0.02 min)" not in labels \
            or "menus" in labels:
        failures.append("batch after a timeout: started %s, exit codes %s, labels %s" % (started, codes, labels))
    failures += stuck_state_diffs(os.path.join(batch, "attract"), lldb)
    d = os.path.join(folder, "timeout")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "run.json"), "w") as f:
        json.dump({"session": "gp", "frames": 3600, "args": []}, f)
    for name in ("out.txt", "err.txt"):
        with open(os.path.join(d, name), "w") as f:
            f.write("scene: MD_TITLE\n")
    with open(os.path.join(d, "exit_code.txt"), "w") as f:
        f.write("1 60 timeout 1\n")
    with open(os.path.join(d, "timeout.txt"), "w") as f:
        f.write("minidump: timeout.dmp (7.0 MB, 0.4 s)\nstacks: timeout_stacks.txt (31 threads; lldb exit 0)\n")
    log = io.StringIO()
    with contextlib.redirect_stdout(log):
        labels = session_report(d, 1, 60, 1)
        rescanned = rescan([d])
    with open(os.path.join(d, "report.txt")) as f:
        report_text = f.read()
    if "gp (timeout after 1 min)" not in labels or rescanned != 1 or "stopped: timeout after 1 min" not in report_text \
            or "(timeout after 1 min: stopped)" not in log.getvalue() or \
            "\n  minidump: timeout.dmp (7.0 MB, 0.4 s)\n  stacks: timeout_stacks.txt (31 threads" not in report_text:
        failures.append("timeout report: labels %s, rescan %s, report %r" % (labels, rescanned, report_text[:300]))
    for failure in failures:
        print("longplay: self-test DIFF " + failure)
    if failures:
        print("longplay: self-test: %d failures" % len(failures))
        return 1
    print("longplay: self-test ok")
    return 0


def main():
    a = parser().parse_args()
    if a.cmd == "self-test":
        return self_test(a.folder, a.lldb or shutil.which("lldb"))
    if a.cmd == "rescan":
        return rescan(a.folders)

    frames = int(a.minutes * 60 * FPS)
    sessions = sessions_for(a.sessions.split(","), frames)
    if a.cmd == "scripts":
        os.makedirs(a.folder, exist_ok=True)
        for name, lines, n in sessions:
            write_script(os.path.join(a.folder, name + ".txt"), lines)
            print("%s.txt: %d frames" % (name, n))
        return 0

    os.makedirs(a.out, exist_ok=True)
    failed = run_batch(a, sessions)
    print("long-play check: %s" % ("all sessions ran, nothing grows" if not failed else
                                   "problems: " + ", ".join(failed)))
    return 1 if failed else 0


def run_batch(a, sessions, launch=None, poll_seconds=5):
    """Runs `sessions` ((name, input script lines, frames) each), `a.parallel` at a time, each in its new folder
    <a.out>/<name>, started by launch(name, command, stdout=, stderr=, env=) (default: subprocess.Popen of the command).
    Every `poll_seconds` a finished session gets its exit_code.txt and report, and one still running at its limit is
    stopped (stop_if_over: its minidump and stacks first) and fails; the batch goes on. Returns the failure labels."""
    launch = launch or (lambda name, cmd, **kw: subprocess.Popen(cmd, **kw))
    lldb = getattr(a, "lldb", None) or shutil.which("lldb")
    args = extra_args(a.args)
    checks, _ = option_checks(args)
    pending = list(sessions)
    running = []
    failed = []
    while pending or running:
        while pending and len(running) < a.parallel:
            name, lines, n = pending.pop(0)
            d = os.path.join(a.out, name)
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(d)
            script = os.path.join(d, "input.txt")
            write_script(script, add_checks(lines, checks, n))
            cmd = run_command(a, d, n, script)
            env = run_env(a, d)
            limit = session_limit_minutes(a, n)
            with open(os.path.join(d, "run.json"), "w") as f:  # (for "rescan")
                json.dump({"session": name, "frames": n, "args": args, "command": cmd, "window": a.window,
                           "timeout_minutes": limit, "started": time.strftime("%Y-%m-%d %H:%M:%S")}, f, indent=1)
            out = open(os.path.join(d, "out.txt"), "w")
            err = open(os.path.join(d, "err.txt"), "w")
            print("start %s: %d frames (%.0f min of game time; limit %s)" % (
                name, n, n / FPS / 60, "%g min" % limit if limit else "none"), flush=True)
            running.append((name, d, launch(name, cmd, stdout=out, stderr=err, env=env), time.time(), out, err,
                            limit))
        time.sleep(poll_seconds)
        for r in list(running):
            name, d, p, t0, out, err, limit = r
            timed_out = False
            if p.poll() is None:
                if not stop_if_over(p, t0, limit, folder=d, exe=a.exe, lldb=lldb):
                    continue
                timed_out = True
            running.remove(r)
            out.close()
            err.close()
            code = p.returncode if p.returncode is not None else -1
            seconds = time.time() - t0
            with open(os.path.join(d, "exit_code.txt"), "w") as f:
                f.write("%d %.0f%s\n" % (code, seconds, " timeout %g" % limit if timed_out else ""))
            failed += session_report(d, code, seconds, limit if timed_out else 0)
    return failed


def session_report(d, returncode, seconds, timeout=0):
    """Writes <d>/report.txt of a finished session folder (run.json, out.txt, err.txt, mem.csv, perf.csv) and prints
    it; returns the failure labels ([] when the session passed). `timeout`: the session was stopped at its wall-clock
    limit of that many minutes (it fails)."""
    with open(os.path.join(d, "run.json")) as f:
        run = json.load(f)
    name, args, n = run["session"], run["args"], run["frames"]
    with open(os.path.join(d, "err.txt"), errors="replace") as f:
        e = f.read()
    with open(os.path.join(d, "out.txt"), errors="replace") as f:
        o = f.read()
    scan_text, failing = scan_report(scan_lines([("out.txt", o), ("err.txt", e)]))
    checks, unchecked = option_checks(args)
    opt_text, opt_bad = option_report(checks, unchecked, len(check_frames(n)) if checks else 0, o)
    if opt_bad:
        failing.append("option checks")
    bad = bool(timeout) or returncode != 0 or "not decompiled yet" in e or "PANIC" in e or bool(failing)
    stopped = "timeout after %g min" % timeout if timeout else ""
    print("end %s: exit %d after %.0f s%s%s%s" % (name, returncode, seconds, " FAILED" if bad else "",
                                                  " (%s: stopped)" % stopped if stopped else "",
                                                  " (lines: %s)" % ", ".join(failing) if failing else ""), flush=True)
    rep = subprocess.run([sys.executable, "-I", os.path.join(HERE, "longplay_report.py"), os.path.join(d, "mem.csv"),
                          "--perf-csv", os.path.join(d, "perf.csv")], capture_output=True, text=True)
    head = "session %s: exit code %d%s; extra program arguments: %s\n" % (
        name, returncode, "; stopped: %s (the session's wall-clock limit)" % stopped if stopped else "",
        " ".join(args) or "none")
    if stopped:  # what it was doing then (capture_stuck)
        try:
            with open(os.path.join(d, "timeout.txt"), errors="replace") as f:
                kept = f.read().splitlines()
        except OSError:
            kept = ["minidump: none (no timeout.txt: stopped without its state)"]
        head += "".join("  %s\n" % line for line in kept)
    with open(os.path.join(d, "report.txt"), "w") as f:
        f.write(head + scan_text + opt_text + "\n" + rep.stdout + rep.stderr)
    print(scan_text + opt_text)
    print(rep.stdout)
    out = [name + (" (%s)" % stopped if stopped else "")] if bad else []
    if rep.returncode != 0:
        out.append(name + " (grows)")
    return out


def rescan(folders):
    """The reports of finished session folders again (their exit code from exit_code.txt)."""
    failed = []
    for d in folders:
        with open(os.path.join(d, "exit_code.txt")) as f:
            parts = f.read().split()  # "CODE SECONDS" [+ "timeout MINUTES": stopped at its limit]
        timeout = float(parts[3]) if len(parts) >= 4 and parts[2] == "timeout" else 0
        failed += session_report(d, int(parts[0]), float(parts[1]), timeout)
    print("long-play check (rescan): %s" % ("all sessions ran, nothing grows" if not failed else
                                            "problems: " + ", ".join(failed)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
