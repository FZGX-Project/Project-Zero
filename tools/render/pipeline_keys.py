"""Records the Vulkan GX pipeline keys the game uses and writes src/render/vulkan/pipeline_keys.inc (docs/RENDERER.md
"Pipelines"): the list the renderer's worker thread makes at start, before the game needs them.

  python -I tools/render/pipeline_keys.py record <build dir> [--data DIR] [--jobs 2] [--ctest-jobs 4] [--keys DIR]
  python -I tools/render/pipeline_keys.py write <keys dir>      (only the last step: the .inc from recorded files)

record runs, with FZGX_PIPELINE_KEYS_OUT=<keys dir>/<run>_%p.txt (the program then pre-builds nothing and appends every
pipeline key it makes, with the number of display copies so far, to that file):
  1. every game scenario of tools/render/vk_guard.py (its SCENARIOS with their command lines: boot, menus, time attack,
     Grand Prix, VS 2 and 4 players, story, movies, the game's wide screen, ultrawide 32:9 and 21:9 split screen, the
     in-game menu, unlocked frame rate at 240 pictures a second), --jobs at a time;
  2. every ctest of the build that runs the game with Vulkan (ctest -E "^render_|_gl": not the renderer's own test
     scenes, not the OpenGL runs), --ctest-jobs at a time (FZGX_DATA must name the extracted data);
then writes the .inc: each key once, ordered by the earliest display copy at which any run first needed it (so the
worker makes first what the game needs first). The keys are renderer state numbers (vk_pipelines.h), not disc data.
Check afterwards: ctest -R render_pipelines_prebuilt (a run in which the game thread must make no pipeline).
"""
import argparse
import concurrent.futures
import datetime
import glob
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
INC = os.path.join(REPO, "src", "render", "vulkan", "pipeline_keys.inc")
HEADER = os.path.join(REPO, "src", "render", "vulkan", "vk_pipelines.h")
sys.path.insert(0, HERE)
import vk_guard  # noqa: E402  (the scenarios and how they run)


def key_layout():
    with open(HEADER, encoding="utf-8") as f:
        m = re.search(r"kPipelineKeyLayout\s*=\s*(\d+)", f.read())
    if not m:
        raise SystemExit(f"no kPipelineKeyLayout in {HEADER}")
    return int(m.group(1))


def read_keys(folder):
    """{key: earliest display copy} of every recorded file, and the number of files."""
    first = {}
    files = sorted(glob.glob(os.path.join(folder, "*.txt")))  # one per program run that made a pipeline
    for path in files:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                parts = line.split()
                if len(parts) != 2:
                    continue
                try:
                    key, frames = int(parts[0], 16), int(parts[1])
                except ValueError:
                    continue
                if key >= 1 << 18:
                    continue
                first[key] = min(first.get(key, frames), frames)
    return first, len(files)


def git_head():
    try:
        return subprocess.run(["git", "-C", REPO, "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                              check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "?"


def write_inc(folder, ctests=None):
    """Writes the .inc from the recorded files of `folder` (`ctests`: how many ctests the recording ran, if known)."""
    first, nfiles = read_keys(folder)
    if not first:
        raise SystemExit(f"no keys recorded in {folder}")
    keys = sorted(first, key=lambda k: (first[k], k))
    layout = key_layout()
    nguard = len(glob.glob(os.path.join(folder, "vkguard_*.txt")))
    tests = f"the {ctests} ctests" if ctests else "the ctests"
    text = [
        "// The Vulkan GX pipeline keys the game uses (vk_pipelines.cpp kGameKeys; docs/RENDERER.md \"Pipelines\"): "
        "renderer",
        "// state numbers (vk_pipelines.h: topology, blend mode and factors, logic op, write masks, shader variant), "
        "our own",
        "// data - nothing from the disc. The worker thread makes them at start in this order (after the clear "
        "pipelines): the",
        "// earliest display copy at which a recorded run first needed each key.",
        f"// Made by tools/render/pipeline_keys.py on {datetime.date.today().isoformat()} at commit {git_head()} from "
        f"{nfiles} program runs: the {nguard} game scenarios of",
        "// tools/render/vk_guard.py (boot, menus, time attack, Grand Prix, VS 2 and 4 players, story, movies, wide "
        "screen,",
        f"// ultrawide, the in-game menu, unlocked frame rate) and the game runs of {tests} that "
        "`ctest -E \"^render_|_gl\"`",
        "// selects (the tests without the game write nothing), each with FZGX_PIPELINE_KEYS_OUT.",
        "// Record it again after a change of the key (kPipelineKeyLayout) or of",
        "// what the game draws: python -I tools/render/pipeline_keys.py record <build dir> (render_pipelines_prebuilt",
        "// fails when a key the game uses is missing; players' computers add such keys to their learned list).",
        f"static_assert(kPipelineKeyLayout == {layout}, \"pipeline_keys.inc was recorded with another key layout: "
        "record it again\");",
    ]
    lines = text + [
        "constexpr uint32_t kGameKeys[] = {",
    ]
    for i in range(0, len(keys), 8):
        lines.append("    " + " ".join(f"0x{k:05x}," for k in keys[i:i + 8]))
    lines.append("};")
    with open(INC, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"pipeline_keys: {len(keys)} keys from {nfiles} runs -> {INC}")


def record(args):
    build = os.path.abspath(args.build)
    data = args.data or os.environ.get("FZGX_DATA", "")
    if not data or not os.path.isdir(data):
        raise SystemExit("no game data: give --data or set FZGX_DATA")
    keys_dir = os.path.abspath(args.keys or os.path.join(build, "pipeline_keys"))
    shutil.rmtree(keys_dir, ignore_errors=True)
    os.makedirs(keys_dir)
    scratch = os.path.join(keys_dir, "runs")
    os.makedirs(scratch)
    t0 = time.time()
    failed = []
    ctests = None

    # 1. the vk_guard scenarios: vk_guard.run_scenario's command lines, its environment (no FZGX_ variables) plus ours
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("FZGX_")}
    env["FZGX_PIPELINE_KEYS_OUT"] = os.path.join(keys_dir, "vkguard_%p.txt")
    vk_guard.clean_env = lambda extra=None: dict(env, **(extra or {}))
    games = sorted((s for s in vk_guard.SCENARIOS if "test" not in s), key=lambda s: -s.get("frames", 0))
    print(f"pipeline_keys: {len(games)} vk_guard scenarios, {args.jobs} at a time", flush=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        runs = pool.map(lambda sc: (sc, vk_guard.run_scenario(sc, build, data, scratch, [], False)), games)
        for sc, r in runs:
            print(f"  {sc['name']}: {r['status']}, {r['seconds']} s", flush=True)
            if r["status"] != "ok":
                failed.append(sc["name"])

    # 2. the ctests that run the game with Vulkan
    if not args.no_ctest:
        env = dict(os.environ)
        env["FZGX_DATA"] = data
        env["FZGX_PIPELINE_KEYS_OUT"] = os.path.join(keys_dir, "ctest_%p.txt")
        print(f"pipeline_keys: ctest -E \"^render_|_gl\" -j {args.ctest_jobs}", flush=True)
        p = subprocess.run(["ctest", "--test-dir", build, "-E", "^render_|_gl", "-j", str(args.ctest_jobs),
                            "--output-on-failure"], env=env, capture_output=True, text=True)
        tail = "\n".join(p.stdout.splitlines()[-25:])
        print(tail, flush=True)
        if p.returncode != 0:
            failed.append("ctest")
        m = re.search(r"tests failed out of (\d+)", p.stdout)
        ctests = int(m.group(1)) if m else None
    shutil.rmtree(scratch, ignore_errors=True)
    print(f"pipeline_keys: recorded in {round(time.time() - t0)} s", flush=True)
    if failed:
        print("pipeline_keys: NOT ok: " + ", ".join(failed) + " (the .inc is written anyway; check the runs)")
    write_inc(keys_dir, ctests)
    return 1 if failed else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("record")
    p.add_argument("build")
    p.add_argument("--data")
    p.add_argument("--keys", help="folder for the recorded key files (default <build>/pipeline_keys)")
    p.add_argument("--jobs", type=int, default=2, help="vk_guard scenarios at a time")
    p.add_argument("--ctest-jobs", type=int, default=4)
    p.add_argument("--no-ctest", action="store_true", help="only the vk_guard scenarios")
    p = sub.add_parser("write")
    p.add_argument("keys")
    args = ap.parse_args()
    if args.cmd == "record":
        return record(args)
    write_inc(args.keys)
    return 0


if __name__ == "__main__":
    sys.exit(main())
