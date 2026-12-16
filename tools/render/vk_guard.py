#!/usr/bin/env python3
"""No-regression check for the Vulkan renderer (docs/RENDERER.md "No-regression check for Vulkan").

Adding the OpenGL backend must not change anything while Vulkan is selected (the default): the same pictures byte for
byte, the same game, the same speed, and no change at all in the Vulkan backend, its shaders, the shared GX front end
and the game code. This tool checks the first three against a reference recorded from a build of the base commit, and
the last one with git.

usage:
  python -I tools/render/vk_guard.py record  <build dir> <out.json>        [options] [--known-file F]
  python -I tools/render/vk_guard.py compare <reference.json> <build dir>  [options] [--out cand.json] [--perf-band P]
                                                [--no-known] [--known-file F] [--write-differences F]
  python -I tools/render/vk_guard.py diff    <reference.json> <candidate.json>  (two records, nothing is run)
                                                [--no-known] [--known-file F] [--write-differences F]
  python -I tools/render/vk_guard.py protected <base commit> [--repo DIR]
  python -I tools/render/vk_guard.py pixdiff <a.png> <b.png>                       (pixels of two frame dumps)
  python -I tools/render/vk_guard.py list                                           (the scenarios)
options of record / compare:
  --data DIR       extracted game data (default: $FZGX_DATA)
  --jobs N         runs at the same time (default 4; the perf runs always run alone, after the others)
  --only A,B       only these scenarios (names of "list"; "perf" = the perf runs)   --skip A,B   all but these
  --no-perf        no perf runs                --perf-runs N   perf runs (default 3, the median counts)
  --exe-args "..." more arguments for every run of the program (e.g. --exe-args="--renderer opengl": a reference
                   recorded so requires OpenGL runs, a Vulkan reference Vulkan runs)
  --scratch DIR    run folders (default <build dir>/vk_guard_runs; the frame dumps are deleted once hashed)
  --keep           keep every run folder (frame dumps, saves, logs); compare keeps those of differing scenarios anyway

record: every scenario runs headless in virtual time (deterministic) from a fresh save folder, as its ctest does, with
frame dumps (--dump --dump-every N); the JSON record holds the SHA-256 of every dumped frame, of the mixed audio
output (--audio-out), of the memory card files and the renderer's statistics line of the last frame, plus the
frame dumps of tests/render/test_gx_scene (FZGX_TEST_DUMP) and test_gx_scene --wide, and the --perf-csv numbers of a
Grand Prix race with 30 machines (race frames 5000..11200 of grand_prix.txt, virtual time: the frame's wall time =
game + renderer CPU + GPU waits; three runs, the median of each value).
compare: records the build (to --out, default <build dir>/vk_guard_last.json) and compares it with the reference:
every hash must be identical (the first differing frames of each scenario are printed and its run folder is kept)
but the known differences (below), which are reported as "known" with their number (--no-known: compared too), and
no perf value slower than the noise band (--perf-band, default 10 %, 25 % for the p99 frame time, at least --perf-ms
0.05 ms; measured with the base build against itself: PERF_BAND_SCALE below, docs/RENDERER.md). A scenario the
reference does not hold (a new one, e.g. boot_logo before the 0.5.0 references) is run and recorded but not
compared. Exit code 0 = no regression, 1 = a picture / sound / save / statistics difference or a failed run, 2 = only
perf outside the band.
known differences: the list KNOWN_DIFFERENCES below (UI pages that differ on purpose, each with its reason) and, for
one run, the entries of --known-file FILE: a JSON list of {"scenario": NAME, "picture": P, "reason": TEXT} (more keys
are ignored), P = a picture's file name, "re:PATTERN" (pictures whose whole name matches), "[audio]" (the audio
output) or "[stats]" (the renderer statistics line); every entry needs a reason. A version's intended differences go
in such a file in the work folder, never in KNOWN_DIFFERENCES. The memory cards, the script's end, a test's summary,
missing or added pictures and failed runs stay strict. record --known-file checks the file and keeps its entries in
the record ("known_file": what the reference was recorded with); only compare and diff use them.
--write-differences FILE (compare / diff): writes every difference that is not in KNOWN_DIFFERENCES - each differing
picture by its name, "[audio]", "[stats]" - per scenario as a known file, one entry a line: an entry the
--known-file gave keeps its reason, the others have an empty one (fill them in before using the file).
protected: git diff --stat <base> of the working tree (and new untracked files) under the paths the OpenGL work must
not touch: src/render/vulkan/, src/render/shaders/, src/render/gx/, src/game/. Exit code 1 when anything changed.
"""
import argparse
import concurrent.futures
import datetime
import glob
import hashlib
import json
import os
import platform
import re
import shutil
import statistics
import struct
import subprocess
import sys
import time
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PROTECTED = ["src/render/vulkan/", "src/render/shaders/", "src/render/gx/", "src/game/"]
TOOL_VERSION = 1

# The scenarios: tests/scenarios and tests/app input scripts with the command lines of their ctests
# (tests/scenarios/run_scenario.cmake, tests/parity/check_ultrawide.cmake, tests/parity/check_framerate.cmake,
# tests/app/check_ingame_menu.cmake), dumping every `every`-th frame (from `start`) and the last one.
#   edit: "wide" = "2050 !wide-screen" before the first input line at frame 2000..2999 when the script has no
#         "!wide-screen" (as check_ultrawide.cmake); "menu_scale" = "# MENU-1" -> "!menu=menu_scale.txt" (as
#         check_ingame_menu.cmake's scale run)
SCENARIOS = [
    dict(name="boot_title", script="tests/scenarios/boot_to_title.txt", frames=5400, every=60,
         what="boot: logos, memory card prompt, save creation, name entry, title, attract race"),
    # 0.5.0: every one of the first frames, where the start-up logo is (no other scenario dumps a frame before 50);
    # compare ignores it until a reference holds it (the 0.5.0 references)
    dict(name="boot_logo", script="tests/scenarios/boot_to_title.txt", frames=24, every=1,
         what="boot: the Nintendo / SEGA logo (0.5.0)"),
    dict(name="menus_garage", script="tests/scenarios/customize_garage.txt", frames=11600, every=100,
         what="menus: garage (machine from parts, colours, emblem), emblem editor"),
    dict(name="menus_profiles", script="tests/scenarios/pilot_profiles.txt", frames=5500, every=50,
         what="menus: pilot profiles, pilot page, machine viewer"),
    dict(name="time_attack", script="tests/scenarios/title_to_race.txt", frames=14000, every=100,
         what="time attack race, result, record name, ghost save"),
    dict(name="grand_prix", script="tests/scenarios/grand_prix.txt", frames=22000, every=150,
         what="Grand Prix race with 30 machines, results, standings"),
    dict(name="versus_2p", script="tests/scenarios/versus_2p.txt", frames=16000, every=150,
         what="VS battle 2 players (split screen), winner ceremony"),
    dict(name="versus_4p", script="tests/scenarios/versus_4p.txt", frames=18000, every=150,
         what="VS battle 4 players (quarters), pauses, ceremony"),
    dict(name="story_chapter1", script="tests/scenarios/story_chapter1.txt", frames=21000, every=100,
         what="story: prologue and chapter 1 movies (Sofdec), chapter 1 mission"),
    dict(name="story_chapter8", script="tests/scenarios/story_chapter8.txt", frames=23000, every=200,
         what="story: chapter 8 movie, mission, MISSION CLEAR, the chapter's movie"),
    dict(name="movie_ending", script="tests/scenarios/movie_ending.txt", frames=6700, every=50,
         what="movie: a pilot's ending movie (Sofdec) from PILOT PROFILES"),
    dict(name="wide_screen", script="tests/scenarios/wide_screen.txt", frames=18500, every=150,
         what="the game's Wide Screen mode (16:9 presentation), Grand Prix race"),
    dict(name="ultrawide_gp", script="tests/scenarios/ultrawide_race.txt", frames=9100, every=100, edit="wide",
         args=["--aspect", "32:9", "--hud-spread", "100"],
         what="ultrawide 32:9, HUD at the edges, Grand Prix race (as parity_ultrawide)"),
    dict(name="ultrawide_vs4p", script="tests/scenarios/versus_4p.txt", frames=18000, every=200, edit="wide",
         args=["--aspect", "21:9", "--hud-spread", "50"],
         what="ultrawide 21:9 split screen, 4 players (as parity_ultrawide_versus_4p)"),
    dict(name="menu_overlay", script="tests/app/ingame_menu_race.txt", frames=5100, every=50, start=4300,
         edit="menu_scale", menu="tests/app/menu_scale.txt",
         what="in-game menu over a race: every page, internal scale 2x -> 3x (as app_ingame_menu)"),
    dict(name="menu_ultrawide", script="tests/app/ingame_menu_wide.txt", frames=6500, every=100,
         menu="tests/app/menu_wide.txt",
         what="in-game menu at the title sets 21:9, the game's Wide Screen, race (as app_ingame_menu_wide)"),
    dict(name="unlocked_240", script="tests/scenarios/title_to_race.txt", frames=6000, every=40, start=4300,
         args=["--frame-rate", "unlocked", "--frame-limit", "240"],
         what="unlocked frame rate, 240 pictures a second: interpolated pictures frame_<F>_<i> (time attack race)"),
    # 0.7.0: the end of a whole Grand Prix cup won (grand_prix_cup.txt, as ctest scenario_grand_prix_cup) from player
    # 1's fifth finish (expected at frame 77403) to the mode select (about frame 92100, "!end"): the last race's
    # results, the cup's total ranking, the winning ceremony, the pilot interview, the reward notices, with the sound
    # (5-8 minutes alone). No reference before the 0.7.0 working baselines holds it: compare records it, not compared;
    # once a reference holds it, grand_prix_cup.txt is frozen as the other scenarios' scripts are (its text's hash).
    dict(name="gp_cup_end", script="tests/scenarios/grand_prix_cup.txt", frames=112114, every=150, start=77400,
         what="Grand Prix cup end: last finish, total ranking, winning ceremony, interview, reward notices (0.7.0)"),
    # 0.8.0 (docs/STATUS.md "Checklist (phase 6)" EN-04): the ending and credit screens. story_ending: story chapter 9
    # won (story_chapter9.txt, as ctest scenario_story_chapter9) from the last lap (player 1 finishes about frame
    # 18560): MISSION CLEAR, the reward, the chapter's movie story09B, the staff credits beside the after movies of
    # chapters 1 to 8, the chapter select (about 70 s alone). gp_master_ending: a Master-class cup won
    # (gp_ending_captures.txt, as ctest scenario_gp_ending_captures; 3-7 minutes alone) over the staff roll after the
    # champion's ending movie: CAP01..CAP06 with the six race and interview photos, the notices. No reference before
    # 0.8.0's holds them: compare records them, not compared; once a reference holds them, their scripts are frozen as
    # the other scenarios' are (their text's hash).
    dict(name="story_ending", script="tests/scenarios/story_chapter9.txt", frames=35200, every=200, start=18500,
         what="story ending: chapter 9 won, MISSION CLEAR, movie story09B, the staff credits (0.8.0)"),
    dict(name="gp_master_ending", script="tests/scenarios/gp_ending_captures.txt", frames=78000, every=100,
         start=67500, what="Master-class ending: the staff roll's six photos CAP01..CAP06, the notices (0.8.0)"),
    dict(name="gx_scene", test="test_gx_scene", what="render test scenes (tests/render/test_gx_scene)"),
    dict(name="gx_scene_wide", test="test_gx_scene", test_args=["--wide"],
         what="render test scenes with the ultrawide EFB (test_gx_scene --wide)"),
]
PERF = dict(name="perf", script="tests/scenarios/grand_prix.txt", frames=11200, first=5000, last=11200)
# (since 0.6.0 the window holds one race capture's read-back: player 1 finishes at frame 11032 - grand_prix.txt's
# "11194" is the frame it was written for - and the capture is read back at picture 11097, about 2-3 ms once in the
# 6200 frames: below the band. To leave it out, end the window before the finish, e.g. last=11000, when references
# are recorded again.)
# (in virtual time the frame's wall time is all CPU work and GPU waits: --perf-csv's cpu_ms equals frame_ms)
PERF_KEYS = ["frame_ms_mean", "frame_ms_p50", "frame_ms_p99", "renderer_ms_mean", "gpu_ms_mean"]
# The noise band: the base build measured against itself three times (other builds running on the same
# machine) gave medians up to 5.0 % apart (frame mean; p50 3.7 %, renderer 5.7 %, GPU 2.3 %) and 14.9 % for p99, single
# runs up to 32 % slower; so --perf-band (default 10 %) for the means and p50, 2.5 times it for p99, at least
# --perf-ms (0.05 ms). Only slower counts (faster is no regression).
PERF_BAND_SCALE = {"frame_ms_p99": 2.5}
# Known differences from a reference recorded from an earlier commit:
# pictures that differ on purpose, each with its reason (docs/RENDERER.md "No-regression check for Vulkan"). The picture
# is a file name or a compiled pattern (re.fullmatch). compare / diff report a differing picture of this list as "known"
# (and how many were skipped) instead of a regression; every other picture, the sound, the cards, the statistics line
# and the script's end stay strict, and so does a known picture that is missing or added. --no-known counts them as
# differences again. Only UI pages belong here: never a game picture frame_<F>.png. The entries of 0.2.0 (interpolated
# pictures of unlocked_240), 0.2.1 (ultrawide_vs4p result screens) and 0.4.0 (menu_overlay's race pictures after its
# internal resolution 2x -> 3x and the statistics line of that run: the shadows drawn again) are gone: the v0.2.1 and
# v0.4.0 references hold them (the 0.4.0 ones hid real changes of those pictures against the v0.4.0 references). The
# picture "[audio]" stands for the audio output, "[stats]" for the statistics line. Since 0.5.0 a version's intended
# differences (e.g. the sound of the console's random detune) go in a --known-file of the work folder instead
# (RUN_KNOWN below, this run only), until references recorded from the accepted version hold them.
KNOWN_DIFFERENCES = [
    ("menu_overlay", "menu_graphics.png",
     "the in-game menu's Graphics page: its header shows the build's version text (version, commit, date), which "
     "differs for every commit"),
    ("menu_ultrawide", "menu_wide_graphics.png",
     "the in-game menu's Graphics page (as menu_overlay's menu_graphics.png): the build's version text in its header"),
]


# The entries of --known-file (scenario, picture or compiled pattern, reason), added to KNOWN_DIFFERENCES for this run
# only, and the indices of those that matched a difference (reported when some never did).
RUN_KNOWN = []
RUN_KNOWN_USED = set()
# The pictures that stand for the parts of a record that are no picture: only an entry naming them exactly matches
# (never a pattern, so "re:.*" cannot let the sound through).
SPECIAL_PICTURES = {"audio_sha256": "[audio]", "stats": "[stats]"}


def picture_matches(p, picture):
    if isinstance(p, re.Pattern):
        return picture not in SPECIAL_PICTURES.values() and bool(p.fullmatch(picture))
    return p == picture


def known_difference(scenario, picture, use_known=True, repo=True, run=True):
    """The reason of a known difference of this scenario's picture ("" = none): KNOWN_DIFFERENCES (repo) or the
    --known-file's entries (run)."""
    if not use_known:
        return ""
    if repo:
        for s, p, reason in KNOWN_DIFFERENCES:
            if s == scenario and picture_matches(p, picture):
                return reason
    if run:
        for i, (s, p, reason) in enumerate(RUN_KNOWN):
            if s == scenario and picture_matches(p, picture):
                RUN_KNOWN_USED.add(i)
                return reason
    return ""


def load_known_file(path):
    """Reads a --known-file (module docstring): returns its entries as (scenario, picture or pattern, reason) and the
    raw list; stops with a message on a malformed entry."""
    try:
        with open(path, encoding="utf-8") as f:
            raw = json.load(f)
    except (OSError, ValueError) as e:
        raise SystemExit(f"--known-file {path}: {e}")
    if not isinstance(raw, list):
        raise SystemExit(f"--known-file {path}: not a JSON list of {{scenario, picture, reason}}")
    names = {s["name"] for s in SCENARIOS}
    entries = []
    for i, e in enumerate(raw):
        where = f"--known-file {path}, entry {i + 1}"
        if not isinstance(e, dict) or not all(isinstance(e.get(k), str) for k in ("scenario", "picture", "reason")):
            raise SystemExit(f"{where}: needs the texts \"scenario\", \"picture\" and \"reason\": {e!r}")
        if e["scenario"] not in names:
            raise SystemExit(f"{where}: unknown scenario {e['scenario']!r} (python -I tools/render/vk_guard.py list)")
        if not e["reason"].strip():
            raise SystemExit(f"{where} ({e['scenario']}/{e['picture']}): the reason is empty (say why it differs)")
        picture = e["picture"]
        if picture.startswith("[") and picture not in SPECIAL_PICTURES.values():
            raise SystemExit(f"{where}: {picture!r}: of the parts that are no picture only "
                             + " and ".join(SPECIAL_PICTURES.values()) + " can be known")
        if picture.startswith("re:"):
            try:
                picture = re.compile(picture[3:])
            except re.error as err:
                raise SystemExit(f"{where}: bad pattern {e['picture']!r}: {err}")
        elif not picture:
            raise SystemExit(f"{where}: the picture is empty")
        entries.append((e["scenario"], picture, e["reason"]))
    return entries, raw


def report_unused_known(compared):
    """Prints the --known-file entries of the compared scenarios that matched no difference (information only)."""
    unused = [e for i, e in enumerate(RUN_KNOWN) if i not in RUN_KNOWN_USED and e[0] in compared]
    if unused:
        def text(p):
            return "re:" + p.pattern if isinstance(p, re.Pattern) else p
        print(f"known file: {len(unused)} entr{'y' if len(unused) == 1 else 'ies'} matched no difference (information"
              " only): " + ", ".join(f"{s}/{text(p)}" for s, p, _ in unused[:8]) + (", ..." if len(unused) > 8 else ""))


def write_differences(path, found):
    """Writes the differences found [(scenario, picture)] that KNOWN_DIFFERENCES does not hold as a known file (one
    entry a line; the --known-file's reason or an empty one)."""
    entries = []
    for scenario, picture in found:
        if known_difference(scenario, picture, run=False):
            continue
        entries.append(dict(scenario=scenario, picture=picture, reason=known_difference(scenario, picture, repo=False)))
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("[\n" + ",\n".join(" " + json.dumps(e, ensure_ascii=False) for e in entries) + ("\n" if entries else "")
                + "]\n")
    empty = sum(1 for e in entries if not e["reason"])
    print(f"differences written: {path} ({len(entries)} entr{'y' if len(entries) == 1 else 'ies'}"
          + (f", {empty} without a reason: fill them in before using it as --known-file" if empty else "") + ")")


def print_known(known, indent="    "):
    """Prints known differences [(picture, reason)]: each picture with its reason, or for a reason shared by more than
    three pictures (a pattern) the reason once with their number and the first ones."""
    by_reason = {}
    for f, why in known:
        by_reason.setdefault(why, []).append(f)
    for why, pics in by_reason.items():
        if len(pics) <= 3:
            for f in pics:
                print(f"{indent}known: {f}: {why}")
        else:
            print(f"{indent}known: {len(pics)} pictures ({', '.join(pics[:3])}, ...): {why}")


EXE = ".exe" if os.name == "nt" else ""


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def clean_env(extra=None):
    """The environment without the program's development variables (FZGX_ASPECT, FZGX_HUD_SPREAD, ... would change
    the pictures), plus `extra`."""
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("FZGX_")}
    env.update(extra or {})
    return env


def edit_script(sc, text):
    if sc.get("edit") == "wide" and "!wide-screen" not in text:
        m = re.search(r"\n2[0-9][0-9][0-9] [^\n]*", text)
        if not m:
            raise SystemExit(f"{sc['script']}: no input line at frame 2000..2999 to put \"!wide-screen\" before")
        text = text[:m.start()] + "\n2050 !wide-screen" + text[m.start():]
    if sc.get("edit") == "menu_scale":
        if "# MENU-1" not in text:
            raise SystemExit(f"{sc['script']}: no \"# MENU-1\" line")
        text = text.replace("# MENU-1", "!menu=menu_scale.txt")
    return text


def tool_path(build, sub, name):
    for p in (os.path.join(build, sub, name + EXE), os.path.join(build, sub, name)):
        if os.path.isfile(p):
            return p
    raise SystemExit(f"{name} not found in {os.path.join(build, sub)} (build it first)")


# The program: ProjectZero(.exe) since 0.1.9, fzgx(.exe) in the builds before (e.g. a reference of an older commit).
PROGRAM_NAMES = ("ProjectZero", "fzgx")


def program_path(build):
    folder = os.path.join(build, "src", "app")
    for name in PROGRAM_NAMES:
        for p in (os.path.join(folder, name + EXE), os.path.join(folder, name)):
            if os.path.isfile(p):
                return p
    raise SystemExit(f"{' / '.join(n + EXE for n in PROGRAM_NAMES)} not found in {folder} (build it first)")


def hash_dir(folder, pattern="*.png"):
    return {os.path.basename(p): sha256_file(p) for p in sorted(glob.glob(os.path.join(folder, pattern)))}


def run_scenario(sc, build, data, scratch, exe_args, keep):
    """Runs one scenario; returns its record."""
    out = os.path.join(scratch, sc["name"])
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    dump = os.path.join(out, "dump")
    rec = dict(what=sc["what"])
    t0 = time.time()
    if "test" in sc:
        exe = tool_path(build, os.path.join("tests", "render"), sc["test"])
        os.makedirs(dump)
        cmd = [exe] + sc.get("test_args", [])
        env = clean_env({"FZGX_TEST_DUMP": dump})
        timeout = 600
    else:
        exe = program_path(build)
        with open(os.path.join(REPO, sc["script"]), encoding="utf-8", newline="") as f:
            text = edit_script(sc, f.read())
        script = os.path.join(out, os.path.basename(sc["script"]))
        with open(script, "w", encoding="utf-8", newline="") as f:
            f.write(text)
        inputs = text
        if sc.get("menu"):  # the in-game menu's UI script, next to the input script (main.cpp "!menu=FILE")
            shutil.copy(os.path.join(REPO, sc["menu"]), out)
            with open(os.path.join(REPO, sc["menu"]), encoding="utf-8", newline="") as f:
                inputs += "\n--- menu ---\n" + f.read()
        rec["script_sha256"] = sha256_bytes(inputs.encode("utf-8"))
        cmd = [exe, "--data", data, "--save", os.path.join(out, "save"), "--headless", "--virtual-time",
               "--frames", str(sc["frames"]), "--input", script, "--dump", dump, "--dump-every", str(sc["every"])]
        if sc.get("start"):
            cmd += ["--dump-from", str(sc["start"])]
        cmd += ["--audio-out", os.path.join(out, "audio.wav")] + sc.get("args", []) + exe_args
        env = clean_env()
        timeout = max(300, sc["frames"] // 25)
    rec["command"] = [os.path.relpath(c, scratch) if os.path.isabs(c) and c.startswith(scratch) else c
                      for c in cmd[1:]]
    try:
        p = subprocess.run(cmd, cwd=out, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        rc, text = p.returncode, p.stdout.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        rc, text = "timeout", (e.stdout or b"").decode("utf-8", "replace")
    rec["seconds"] = round(time.time() - t0, 1)
    with open(os.path.join(out, "output.txt"), "w", encoding="utf-8") as f:
        f.write(text)
    if "test" in sc and rc == 77:
        rec["status"] = "skipped (no Vulkan 1.3 device)"
    elif rc != 0 or re.search(r"not decompiled yet|PANIC", text):
        rec["status"] = f"failed (exit {rc})"
        rec["output_tail"] = text[-3000:]
    else:
        rec["status"] = "ok"
    rec["frames"] = hash_dir(dump)
    for line in text.splitlines():  # which device / API ran (informational)
        if line.startswith(("gpu:", "rendering:", "renderer:")):
            rec.setdefault("device", []).append(line.strip())
    if "test" not in sc:
        stats = [l for l in text.splitlines() if l.startswith("[frame ")]
        rec["stats"] = stats[-1].strip() if stats else ""
        wav = os.path.join(out, "audio.wav")
        rec["audio_sha256"] = sha256_file(wav) if os.path.isfile(wav) else ""
        rec["cards"] = hash_dir(os.path.join(out, "save", "card_a"), "*")
        rec["script_end"] = "script: end" in text
    else:
        m = re.findall(r"^[0-9]+ checks, [0-9]+ failures.*$", text, re.M)  # with the renderer's statistics
        rec["summary"] = m[-1].strip() if m else ""
    if not keep:
        shutil.rmtree(dump, ignore_errors=True)
    return rec


def perf_values(csv_path, first, last):
    rows = []
    with open(csv_path, encoding="utf-8") as f:
        head = f.readline().strip().split(",")
        for line in f:
            v = line.strip().split(",")
            if len(v) != len(head):
                continue
            r = dict(zip(head, v))
            if first <= int(r["frame"]) <= last:
                rows.append(r)
    if not rows:
        raise RuntimeError(f"{csv_path}: no frames {first}..{last}")

    def col(name):
        return [float(r[name]) for r in rows]

    def pct(values, q):
        s = sorted(values)
        return s[min(len(s) - 1, int(q * (len(s) - 1) + 0.5))]

    stages = ["vertices_ms", "draws_ms", "textures_ms", "copies_ms", "readback_ms", "present_ms"]
    renderer = [sum(float(r[s]) for s in stages) for r in rows]
    frame, cpu, gpu = col("frame_ms"), col("cpu_ms"), col("gpu_ms")
    return dict(frames=len(rows), frame_ms_mean=statistics.fmean(frame), frame_ms_p50=pct(frame, 0.5),
                frame_ms_p99=pct(frame, 0.99), cpu_ms_mean=statistics.fmean(cpu), cpu_ms_p50=pct(cpu, 0.5),
                renderer_ms_mean=statistics.fmean(renderer), gpu_ms_mean=statistics.fmean(gpu))


def run_perf(build, data, scratch, exe_args, runs, keep):
    exe = program_path(build)
    results = []
    for i in range(runs):
        out = os.path.join(scratch, f"perf{i + 1}")
        shutil.rmtree(out, ignore_errors=True)
        os.makedirs(out)
        csv = os.path.join(out, "perf.csv")
        cmd = [exe, "--data", data, "--save", os.path.join(out, "save"), "--headless", "--virtual-time",
               "--frames", str(PERF["frames"]), "--input", os.path.join(REPO, PERF["script"]), "--perf",
               "--perf-csv", csv] + exe_args
        t0 = time.time()
        p = subprocess.run(cmd, cwd=out, env=clean_env(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=1200)
        if p.returncode != 0:
            raise RuntimeError(f"perf run {i + 1} failed (exit {p.returncode}):\n"
                               + p.stdout.decode("utf-8", "replace")[-2000:])
        v = perf_values(csv, PERF["first"], PERF["last"])
        v["seconds"] = round(time.time() - t0, 1)
        results.append(v)
        print(f"  perf run {i + 1}: " + ", ".join(f"{k} {v[k]:.3f}" for k in PERF_KEYS), flush=True)
        if not keep:
            shutil.rmtree(out, ignore_errors=True)
    median = {k: statistics.median(r[k] for r in results) for k in PERF_KEYS}
    return dict(what=f"{PERF['script']} race frames {PERF['first']}..{PERF['last']}, headless, virtual time, "
                     "--perf-csv (median of the runs)", runs=results, median=median)


def git_info(build):
    """The commit of the build's source folder (CMakeCache.txt's CMAKE_HOME_DIRECTORY)."""
    src = ""
    try:
        with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("CMAKE_HOME_DIRECTORY:"):
                    src = line.split("=", 1)[1].strip()
    except OSError:
        return {}
    info = dict(source=src)
    try:
        info["commit"] = subprocess.run(["git", "-C", src, "rev-parse", "HEAD"], capture_output=True,
                                        text=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", src, "status", "--porcelain", "--untracked-files=no"],
                               capture_output=True, text=True).stdout.strip()
        info["changed_files"] = len(dirty.splitlines()) if dirty else 0
    except OSError:
        pass
    return info


def selected(args):
    only = set(filter(None, (args.only or "").split(",")))
    skip = set(filter(None, (args.skip or "").split(",")))
    names = [s["name"] for s in SCENARIOS] + ["perf"]
    for n in only | skip:
        if n not in names:
            raise SystemExit(f"unknown scenario {n} (python -I tools/render/vk_guard.py list)")
    scen = [s for s in SCENARIOS if (not only or s["name"] in only) and s["name"] not in skip]
    perf = not args.no_perf and (not only or "perf" in only) and "perf" not in skip
    return scen, perf


def record(args, build, cleanup=True):
    """Runs the scenarios (and perf) of `build`; returns the record. cleanup: delete the run folders of the
    scenarios that ran ok (compare deletes those that also matched the reference)."""
    build = os.path.abspath(build)
    data = args.data or os.environ.get("FZGX_DATA", "")
    if not data or not os.path.isdir(data):
        raise SystemExit("no game data: give --data or set FZGX_DATA")
    scratch = os.path.abspath(args.scratch or os.path.join(build, "vk_guard_runs"))
    os.makedirs(scratch, exist_ok=True)
    exe_args = (args.exe_args or "").split()
    scen, perf = selected(args)
    exe = program_path(build)
    rec = dict(tool=f"vk_guard {TOOL_VERSION}", created=datetime.datetime.now().isoformat(timespec="seconds"),
               build=build, exe_sha256=sha256_file(exe), git=git_info(build), host=platform.node(),
               exe_args=exe_args, scenarios={})
    if getattr(args, "known_file_raw", None) is not None:  # the intended differences it was recorded with
        rec["known_file"] = dict(path=os.path.abspath(args.known_file), entries=args.known_file_raw)
    print(f"vk_guard: {len(scen)} scenarios{' + perf' if perf else ''} of {build} ({args.jobs} at a time)",
          flush=True)
    t0 = time.time()
    order = sorted(scen, key=lambda s: -s.get("frames", 30000))  # the longest first
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = {pool.submit(run_scenario, s, build, data, scratch, exe_args, args.keep): s for s in order}
        for fut in concurrent.futures.as_completed(futures):
            s = futures[fut]
            r = fut.result()
            rec["scenarios"][s["name"]] = r
            print(f"  {s['name']}: {r['status']}, {len(r['frames'])} frames, {r['seconds']} s", flush=True)
    rec["scenarios"] = {s["name"]: rec["scenarios"][s["name"]] for s in scen}  # the list's order
    if cleanup and not args.keep:
        for name, r in rec["scenarios"].items():
            if r["status"] == "ok":
                shutil.rmtree(os.path.join(scratch, name), ignore_errors=True)
    if perf:
        print(f"  perf: {args.perf_runs} runs of {PERF['script']} (alone)", flush=True)
        rec["perf"] = run_perf(build, data, scratch, exe_args, args.perf_runs, args.keep)
    rec["seconds"] = round(time.time() - t0, 1)
    return rec


def write_json(rec, path):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(rec, f, indent=1, sort_keys=False)
        f.write("\n")


def uses_opengl(scenario):
    """Whether a scenario's run used OpenGL (its "gpu:" / "rendering:" lines name it)."""
    return any("opengl" in line.lower() for line in scenario.get("device", []))


def diff_records(ref, cand, band_pct, band_ms, only=None, use_known=True, known_out=None, found_out=None):
    """Prints the differences; returns (hash_problems, perf_problems). Known differences (KNOWN_DIFFERENCES and the
    --known-file's entries) are printed as such and appended to known_out as (scenario, picture, reason); every
    difference a known file could hold (a differing picture, "[audio]", "[stats]"; known or not) is appended to
    found_out as (scenario, picture)."""
    bad = 0
    known_all = [] if known_out is None else known_out
    found = [] if found_out is None else found_out
    names = [n for n in ref["scenarios"] if only is None or n in only]
    for name in names:
        r = ref["scenarios"][name]
        c = cand["scenarios"].get(name)
        if c is None:
            print(f"{name}: not run")
            bad += 1
            continue
        problems = []
        if r["status"] != "ok":
            problems.append(f"the reference run was not ok ({r['status']})")
        if c["status"] != "ok":
            problems.append(f"run {c['status']}" + ("\n" + c.get("output_tail", "") if "output_tail" in c else ""))
        # the graphics API must be the reference's: Vulkan (a run that fell back to OpenGL fails), or OpenGL for a
        # reference recorded with --exe-args="--renderer opengl"
        if uses_opengl(c) != uses_opengl(r):
            problems.append(f"the candidate did not run {'OpenGL' if uses_opengl(r) else 'Vulkan'} as the reference "
                            "did: " + "; ".join(c.get("device", [])))
        if r.get("script_sha256") != c.get("script_sha256"):
            problems.append("the input script changed since the reference was recorded (re-record the reference "
                            "from the base build with the same scripts)")
        rf, cf = r["frames"], c["frames"]
        same = [f for f in rf if cf.get(f) == rf[f]]
        differ = sorted(f for f in rf if f in cf and cf[f] != rf[f])
        found.extend((name, f) for f in differ)
        known = [(f, known_difference(name, f, use_known)) for f in differ if known_difference(name, f, use_known)]
        differ = [f for f in differ if not known_difference(name, f, use_known)]
        known_all.extend((name, f, why) for f, why in known)
        missing = sorted(f for f in rf if f not in cf)
        extra = sorted(f for f in cf if f not in rf)
        if differ:
            problems.append(f"{len(differ)} of {len(rf)} frames differ, first: " + ", ".join(differ[:8]))
        if missing:
            problems.append(f"{len(missing)} frames missing, first: " + ", ".join(missing[:8]))
        if extra:
            problems.append(f"{len(extra)} frames more than the reference, first: " + ", ".join(extra[:8]))
        if not rf and r["status"] == "ok":
            problems.append("the reference has no frames")
        for key, what in (("audio_sha256", "the audio output"), ("stats", "the renderer statistics line"),
                          ("summary", "the test's summary"), ("script_end", "reaching the script's end")):
            if key in r and r.get(key) != c.get(key):
                special = SPECIAL_PICTURES.get(key)  # "[audio]" / "[stats]" (the summary and the script's end: strict)
                if special:
                    found.append((name, special))
                why = known_difference(name, special, use_known) if special else ""
                if why:  # (a known difference of the sound or the statistics line: the picture "[audio]" / "[stats]")
                    known.append((special, why))
                    known_all.append((name, special, why))
                    continue
                problems.append(f"{what} differs" + (f": {r[key]!r} -> {c.get(key)!r}" if key != "audio_sha256"
                                                      else ""))
        if r.get("cards", {}) != c.get("cards", {}):
            keys = sorted(set(r.get("cards", {})) | set(c.get("cards", {})))
            problems.append("memory card files differ: " + ", ".join(
                k for k in keys if r.get("cards", {}).get(k) != c.get("cards", {}).get(k)))
        if problems:
            bad += 1
            print(f"{name}: DIFFERENT ({len(same)} of {len(rf)} frames identical"
                  + (f", {len(known)} known difference(s)" if known else "") + ")")
            for p in problems:
                print("    " + p.replace("\n", "\n    "))
        elif known:
            print(f"{name}: ok ({len(same)} of {len(rf)} frames identical, {len(known)} known difference(s))")
        else:
            print(f"{name}: ok ({len(rf)} frames identical)")
        print_known(known)
    # scenarios the reference does not hold (new ones, e.g. boot_logo before the 0.5.0 references): recorded in the
    # candidate, not compared; only a failed run counts
    for name, c in cand["scenarios"].items():
        if name in ref["scenarios"] or not (only is None or name in only):
            continue
        if c["status"] != "ok":
            bad += 1
            print(f"{name}: not in the reference, and its run {c['status']}"
                  + ("\n    " + c["output_tail"].replace("\n", "\n    ") if "output_tail" in c else ""))
        else:
            print(f"{name}: not in the reference (a new scenario: recorded, not compared; {len(c['frames'])} frames)")
    perf_bad = 0
    if "perf" in ref and "perf" in cand and (only is None or "perf" in only):
        print(f"perf ({ref['perf']['what']}); slower by at most the band or {band_ms:g} ms:")
        for k in PERF_KEYS:
            a, b = ref["perf"]["median"][k], cand["perf"]["median"][k]
            d = b - a
            rel = 100.0 * d / a if a else 0.0
            band = band_pct * PERF_BAND_SCALE.get(k, 1.0)
            ok = d <= max(band_ms, a * band / 100.0)  # only slower counts (faster is no regression)
            perf_bad += not ok
            print(f"    {k:18s} {a:8.3f} -> {b:8.3f} ms  ({rel:+6.2f} %, band {band:g} %)"
                  + ("" if ok else "  OUTSIDE THE BAND"))
    elif "perf" in ref and (only is None or "perf" in only):
        print("perf: not run")
    return bad, perf_bad


def cmd_compare(args):
    with open(args.reference, encoding="utf-8") as f:
        ref = json.load(f)
    cand = record(args, args.build, cleanup=False)
    out = args.out or os.path.join(os.path.abspath(args.build), "vk_guard_last.json")
    write_json(cand, out)
    print(f"candidate record: {out}")
    for line in sorted(set(sum((s.get("device", []) for s in cand["scenarios"].values()), []))):
        print(f"  {line}")
    scen, perf = selected(args)
    known, found = [], []
    compared = set(s["name"] for s in scen)
    bad, perf_bad = diff_records(ref, cand, args.perf_band, args.perf_ms,
                                 only=compared | ({"perf"} if perf else set()),
                                 use_known=not args.no_known, known_out=known, found_out=found)
    if not args.no_known:
        report_unused_known(compared & set(ref["scenarios"]))
    if args.write_differences:
        write_differences(args.write_differences, found)
    scratch = os.path.abspath(args.scratch or os.path.join(os.path.abspath(args.build), "vk_guard_runs"))
    if not args.keep:  # keep the run folders of differing scenarios (their frame dumps are already gone)
        use_known = not args.no_known

        def same_or_known(name, r, c, key):  # the sound, statistics line, summary, script end, cards
            special = SPECIAL_PICTURES.get(key)
            return r.get(key) == c.get(key) or bool(special and known_difference(name, special, use_known))

        for s in scen:
            name = s["name"]
            r, c = ref["scenarios"].get(name), cand["scenarios"].get(name)
            if r is None and c and c["status"] == "ok":  # (not in the reference: not compared)
                shutil.rmtree(os.path.join(scratch, name), ignore_errors=True)
                continue
            if not (r and c and c["status"] == "ok" and set(r["frames"]) == set(c["frames"])):
                continue
            # (a scenario whose sound alone differs keeps its folder too: its audio.wav, for a look)
            if all(same_or_known(name, r, c, k) for k in ("audio_sha256", "stats", "summary", "script_end", "cards")) \
                    and all(r["frames"][f] == c["frames"][f] or known_difference(name, f, use_known)
                            for f in r["frames"]):
                shutil.rmtree(os.path.join(scratch, name), ignore_errors=True)
    return summary(bad, perf_bad, scratch, known, perf_checked=perf and "perf" in ref)


def known_counts_text(known):
    """'scenario/picture' for a scenario with one known difference, else 'scenario: N pictures (+ [audio])'."""
    counts = {}
    for s, p, _ in known:
        counts.setdefault(s, []).append(p)
    parts = []
    for s, ps in counts.items():
        if len(ps) == 1:
            parts.append(f"{s}/{ps[0]}")
            continue
        special = [p for p in ps if p in SPECIAL_PICTURES.values()]
        pictures = len(ps) - len(special)
        parts.append(f"{s}: {pictures} picture{'' if pictures == 1 else 's'}" + "".join(" + " + p for p in special))
    return ", ".join(parts)


def summary(bad, perf_bad, scratch=None, known=(), perf_checked=True):
    if known:
        print(f"vk_guard: {len(known)} known difference(s) skipped (KNOWN_DIFFERENCES"
              + (" and the known file" if RUN_KNOWN else "") + ": " + known_counts_text(known)
              + "); every other hash is compared strictly")
    if bad:
        print(f"vk_guard: REGRESSION: {bad} scenario(s) differ from the reference"
              + (f" (run folders in {scratch}; frame dumps: run again with --only NAME --keep, and the base build "
                 "with record --only NAME --keep)" if scratch else ""))
        return 1
    if perf_bad:
        print(f"vk_guard: pictures identical; {perf_bad} perf value(s) outside the noise band (run again on a quiet "
              "machine before calling it a regression)")
        return 2
    but = f" but the {len(known)} known difference(s)" if known else ""
    perf_text = "perf within the band" if perf_checked else "perf not compared"
    print(f"vk_guard: no regression (every hash identical{but}, {perf_text})")
    return 0


def cmd_diff(args):
    with open(args.reference, encoding="utf-8") as f:
        ref = json.load(f)
    with open(args.candidate, encoding="utf-8") as f:
        cand = json.load(f)
    known, found = [], []
    bad, perf_bad = diff_records(ref, cand, args.perf_band, args.perf_ms, use_known=not args.no_known, known_out=known,
                                 found_out=found)
    if not args.no_known:
        report_unused_known(set(ref["scenarios"]) & set(cand["scenarios"]))
    if args.write_differences:
        write_differences(args.write_differences, found)
    return summary(bad, perf_bad, known=known, perf_checked="perf" in ref and "perf" in cand)


def cmd_protected(args):
    repo = os.path.abspath(args.repo)
    diff = subprocess.run(["git", "-C", repo, "diff", "--stat=200", args.base, "--"] + PROTECTED,
                          capture_output=True, text=True)
    if diff.returncode != 0:
        print(diff.stderr.strip())
        return 1
    names = subprocess.run(["git", "-C", repo, "diff", "--name-only", args.base, "--"] + PROTECTED,
                           capture_output=True, text=True).stdout.split()
    untracked = subprocess.run(["git", "-C", repo, "ls-files", "--others", "--exclude-standard", "--"] + PROTECTED,
                               capture_output=True, text=True).stdout.split()
    if not names and not untracked:
        print(f"protected: nothing changed since {args.base} under " + ", ".join(PROTECTED))
        return 0
    print(f"protected: CHANGED since {args.base} (must stay as they are: " + ", ".join(PROTECTED) + "):")
    if diff.stdout.strip():
        print(diff.stdout.rstrip())
    for n in untracked:
        print(f" {n} (new, untracked)")
    return 1


def png_pixels(path):
    """(width, height, RGBA bytes) of a PNG of src/render/png.cpp (8-bit RGBA, no interlace)."""
    with open(path, "rb") as f:
        data = f.read()
    pos, idat = 8, []
    w = h = 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, color = struct.unpack(">IIBB", body[:10])
            if depth != 8 or color != 6:
                raise SystemExit(f"{path}: not 8-bit RGBA")
        elif kind == b"IDAT":
            idat.append(body)
        pos += 12 + n
    raw = zlib.decompress(b"".join(idat))
    stride = w * 4
    out = bytearray(h * stride)
    prev = bytearray(stride)
    for y in range(h):
        ft = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if ft == 1:
            for i in range(4, stride):
                line[i] = (line[i] + line[i - 4]) & 255
        elif ft == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif ft == 3:
            for i in range(stride):
                left = line[i - 4] if i >= 4 else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - 4] if i >= 4 else 0
                b = prev[i]
                c = prev[i - 4] if i >= 4 else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, bytes(out)


def cmd_pixdiff(args):
    wa, ha, a = png_pixels(args.a)
    wb, hb, b = png_pixels(args.b)
    if (wa, ha) != (wb, hb):
        print(f"sizes differ: {wa}x{ha} and {wb}x{hb}")
        return 1
    if a == b:
        print(f"same pixels ({wa}x{ha}; only the PNG encoding differs)" if sha256_file(args.a) != sha256_file(args.b)
              else f"identical ({wa}x{ha})")
        return 0
    n, most, first = 0, 0, None
    for i in range(0, len(a), 4):
        if a[i:i + 4] != b[i:i + 4]:
            n += 1
            most = max(most, max(abs(a[i + k] - b[i + k]) for k in range(4)))
            if first is None:
                first = ((i // 4) % wa, (i // 4) // wa)
    print(f"{n} of {wa * ha} pixels differ, by up to {most} levels; first at {first}")
    return 1


def cmd_list(_args):
    for s in SCENARIOS:
        where = s.get("script") or (s["test"] + " " + " ".join(s.get("test_args", [])))
        frames = f"{s['frames']} frames, every {s['every']}" + (f" from {s['start']}" if s.get("start") else "") \
            if "frames" in s else "every checked frame"
        print(f"{s['name']:16s} {where} ({frames}{', ' + ' '.join(s['args']) if s.get('args') else ''})\n"
              f"{'':16s} {s['what']}")
    print(f"{'perf':16s} {PERF['script']} race frames {PERF['first']}..{PERF['last']} (--perf-csv, median of 3)")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n", 2)[2])
    sub = ap.add_subparsers(dest="cmd", required=True)

    def run_options(p):
        p.add_argument("--data")
        p.add_argument("--jobs", type=int, default=4)
        p.add_argument("--only")
        p.add_argument("--skip")
        p.add_argument("--no-perf", action="store_true")
        p.add_argument("--perf-runs", type=int, default=3)
        p.add_argument("--exe-args")
        p.add_argument("--scratch")
        p.add_argument("--keep", action="store_true")

    def band_options(p):
        p.add_argument("--perf-band", type=float, default=10.0, help="percent (default 10; p99: 2.5 times it)")
        p.add_argument("--perf-ms", type=float, default=0.05, help="absolute floor in ms (default 0.05)")
        p.add_argument("--no-known", action="store_true",
                       help="count the known differences (KNOWN_DIFFERENCES and --known-file) as differences too")
        p.add_argument("--write-differences", metavar="FILE",
                       help="write every difference not in KNOWN_DIFFERENCES as a known file (empty reasons)")

    def known_option(p):
        p.add_argument("--known-file", metavar="FILE",
                       help="a JSON list of {scenario, picture, reason}: more known differences for this run")

    p = sub.add_parser("record")
    p.add_argument("build")
    p.add_argument("out")
    run_options(p)
    known_option(p)
    p = sub.add_parser("compare")
    p.add_argument("reference")
    p.add_argument("build")
    p.add_argument("--out")
    run_options(p)
    band_options(p)
    known_option(p)
    p = sub.add_parser("diff")
    p.add_argument("reference")
    p.add_argument("candidate")
    band_options(p)
    known_option(p)
    p = sub.add_parser("protected")
    p.add_argument("base")
    p.add_argument("--repo", default=REPO)
    p = sub.add_parser("pixdiff")
    p.add_argument("a")
    p.add_argument("b")
    sub.add_parser("list")
    args = ap.parse_args()
    if getattr(args, "known_file", None):
        entries, args.known_file_raw = load_known_file(args.known_file)
        RUN_KNOWN.extend(entries)
        print(f"known file: {args.known_file} ({len(entries)} entr{'y' if len(entries) == 1 else 'ies'})", flush=True)
    if args.cmd == "record":
        rec = record(args, args.build)
        write_json(rec, args.out)
        failed = [n for n, s in rec["scenarios"].items() if s["status"] != "ok"]
        print(f"vk_guard: recorded {args.out} in {rec['seconds']} s"
              + (f"; NOT ok: {', '.join(failed)}" if failed else ""))
        return 1 if failed else 0
    return dict(compare=cmd_compare, diff=cmd_diff, protected=cmd_protected, pixdiff=cmd_pixdiff,
                list=cmd_list)[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
