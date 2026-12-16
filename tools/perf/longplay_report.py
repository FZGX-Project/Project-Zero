#!/usr/bin/env python3
"""Report of a long session: is anything growing?

usage: python -I tools/perf/longplay_report.py MEM_CSV [--perf-csv CSV] [--skip FRAMES] [--quiet]
                                               [--totals-from-minutes 15]
       python -I tools/perf/longplay_report.py --self-test FOLDER

MEM_CSV is written by `ProjectZero --mem-log FILE [--mem-every N]` (src/app/mem_log.h): a line every N presented frames
("tick") and at every change of the game's scene ("scene": mode, submode, race state). PERF_CSV by
`ProjectZero --perf-csv`.

The report shows
  1. the watched values over the session (process memory, handles, threads, renderer resources, voices, ARAM, stream
     players, the game's resident heap, events) at ten points in time, with minimum and maximum;
  2. the same values each time the session enters the same scene again (the most visited scenes): a leak shows up as
     a value that keeps rising from visit to visit, while caches that fill up and stay flat are fine;
  3. with --perf-csv: the mean game CPU time per frame of every visit of the most visited scenes (e.g. every race),
     to see whether the per-frame cost grows over the session;
  4. (0.8.0) the process totals: the process's private bytes, working set and committed address space include the
     graphics driver's memory (mem_log's private_mb, src/app/mem_log.cpp), which grows in steps of its own (one graphics
     driver: 4-11 MB at a time, about 35 MB in 3 hours). They are judged by the long-play
     rule: at most +64 MB over the session and +8 MB over its last hour. A total's level at a time is
     the MEDIAN of a 5-minute window (short dips, when a module or a movie is released and the next one loaded at a
     scene change, do not set it). The session's start level is the window that begins at --totals-from-minutes (15:
     after the first course load and the GPU memory allocator's spare block, a step of about +32 MB in the first
     minutes of every Grand Prix and story session that is warm-up, not growth), or at a fifth of a session shorter
     than five times that (a 25-minute session from minute 5, an hour from minute 12: most of a short session is
     judged); the session rule compares it with the last window, and the rise from the session's first window (after
     --skip) is shown only. The last-hour rule compares the window just before the last hour with the last one, for a
     session long enough to have that window after the start level (so a session of an hour is judged by the
     per-session limit only); a session too short to have a whole window at its start level before its last window
     starts at --skip. The region count is shown, not judged. A total beyond its limit is looked at region by region
     (FZGX_HEAP_HISTO) before it is called the program's;
  5. the summary: what grows, and how often the key scenes were entered (races started, results, fail results, the
     Grand Prix's end MD_WINNING, interviews, movies, story mode ...), to see that each session did its job.
Our own values (the C heap, the game's heaps, the renderer's and the sound's resources, handles, threads, game
contexts, events) are flagged GROWS when their last visits are clearly above the first half's maximum (thresholds
below); the exit code is 1 if anything is flagged or a process total is beyond its limit (so a script can use the
report as a check). --skip leaves out the first FRAMES frames (start-up) of the trends.
"""
import argparse
import collections
import contextlib
import csv
import io
import os
import sys

FPS = 59.94
# column -> (label, absolute tolerance, relative tolerance) for "GROWS" (value at the last visits above the maximum of
# the first half of the visits by more than both tolerances): OUR OWN values
WATCH = [
    ("heap_mb", "heap allocated MB", 8.0, 0.02),
    ("heap_commit_mb", "heap committed MB", 16.0, 0.03),
    ("handles", "handles", 12, 0.02),
    ("threads", "threads", 3, 0.0),
    ("contexts", "game contexts", 1, 0.0),
    ("events", "pending events", 16, 0.0),
    ("textures", "GPU textures", 64, 0.25),
    ("texture_cache", "texture cache", 64, 0.25),
    ("efb_copies", "EFB copies kept", 16, 0.25),
    ("displays", "display images", 1, 0.0),
    ("pipelines", "pipelines", 4, 0.0),
    ("samplers", "samplers", 24, 0.15),  # new courses and machines bring new combinations for a while
    ("pending_frees", "pending frees", 64, 0.5),
    ("gpu_mb", "GPU MB", 32.0, 0.10),
    ("gpu_allocations", "GPU allocations", 64, 0.25),
    ("gpu_block_mb", "GPU memory blocks MB", 64.0, 0.10),
    ("gpu_blocks", "GPU memory blocks", 4, 0.0),
    ("voices", "AX voices", 4, 0.0),
    ("aram_kb", "ARAM KB", 1, 0.0),
    ("aram_blocks", "ARAM blocks", 0, 0.0),
    ("adx_players", "ADX players", 0, 0.0),
    ("adx_open", "ADX open files", 0, 0.0),
    ("adx_buffer_kb", "ADX buffers KB", 256, 0.25),
    ("movie_players", "movie players", 0, 0.0),
    ("resident_cells", "resident heap blocks", 2, 0.0),
]
# shrinking (free memory): flagged when the last visits are clearly below the first half's minimum
WATCH_LOW = [
    ("resident_free_kb", "resident heap free KB", 16, 0.0),
    ("resident_largest_kb", "resident heap largest free KB", 16, 0.0),
    ("scene_free_kb", "scene heaps free KB", 64, 0.0),
]
# (0.8.0) the process totals: they include the graphics driver; judged by the totals rule (section 4), not by
# the visits (section 2 shows them); the region count is shown only
PROCESS_TOTALS = [
    ("private_mb", "private MB"),
    ("working_set_mb", "working set MB"),
    ("vm_private_mb", "private committed MB"),
    ("vm_mapped_mb", "mapped committed MB"),
]
PROCESS_COUNTS = [("vm_regions", "private memory regions")]
SESSION_LIMIT_MB = 64.0   # per session
LAST_HOUR_LIMIT_MB = 8.0  # in the last hour
WINDOW_MINUTES = 5.0      # the median of a window of this length is a total's level at that time
TOTALS_FROM_MINUTES = 15.0  # the session's start level: the window that begins here (after the warm-up)
MODES = ["ADV", "SEL", "GAME", "OPTION", "TEST", "CUSTOMIZE", "CARCOLCHG", "ACSETUP", "MOVIE", "STORY", "TITLE",
         "TESTMODE", "REPLAY", "PILOTPOINT", "WINNING", "PROFILE", "INTERVIEW", "ERRORDISP"]
RACE_STATES = {40: "race start", 41: "race", 42: "race result", 43: "fail result"}
# the scene visits counted in the summary: (column, value, label)
VISITS = [("race_state", 40, "race starts (countdowns)"), ("race_state", 41, "races (GO)"),
          ("race_state", 42, "race results"), ("race_state", 43, "fail results"),
          ("mode", 14, "MD_WINNING (a Grand Prix's end)"), ("mode", 16, "MD_INTERVIEW"), ("mode", 8, "MD_MOVIE"),
          ("mode", 9, "MD_STORY"), ("mode", 10, "MD_TITLE"), ("mode", 1, "MD_SEL"), ("mode", 3, "MD_OPTION"),
          ("mode", 5, "MD_CUSTOMIZE"), ("mode", 15, "MD_PROFILE"), ("mode", 12, "MD_REPLAY")]


def num(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def scene_name(row):
    m, s, r = int(row["mode"]), int(row["submode"]), int(row["race_state"])
    name = MODES[m] if 0 <= m < len(MODES) else str(m)
    name += "/%d" % s
    if m == 2 and r in RACE_STATES:
        name += " " + RACE_STATES[r]
    return name


def grows(values, abs_tol, rel_tol, low=False):
    if len(values) < 4:
        return False
    half = values[: len(values) // 2]
    tail = values[-max(1, len(values) // 4):]
    if low:
        ref = min(half)
        return max(tail) < ref - max(abs_tol, abs(ref) * rel_tol)
    ref = max(half)
    return min(tail) > ref + max(abs_tol, abs(ref) * rel_tol)


def fmt(v):
    if v is None:
        return "-"
    return ("%.1f" % v) if abs(v - round(v)) > 1e-6 else "%d" % round(v)


def window_level(rows, col, first, last):
    """The level of `col` in the rows with first <= frame < last: their median (None when there is none). A median, so
    that the short dips at scene changes (a module or movie released before the next one is loaded) do not set it."""
    vals = sorted(num(r[col]) for r in rows if first <= int(r["frame"]) < last and num(r.get(col)) is not None)
    if not vals:
        return None
    n = len(vals)
    return vals[n // 2] if n % 2 else (vals[n // 2 - 1] + vals[n // 2]) / 2.0


def totals_start_frame(skip, last_frame, win, from_frame):
    """The first frame of the window that gives the session's start level: `from_frame` (after the warm-up) or, in a
    shorter session, a fifth of it (so that a session of 25 or 60 minutes is judged over most of its length, not over
    its last 5 or 40 minutes), or `skip` for a session too short to have a whole window there before its last
    window."""
    start = max(skip, min(from_frame, int(0.2 * last_frame)))
    return start if start + win <= last_frame + 1 - win else skip


def process_totals(rows, skip, last_frame, session_limit, hour_limit, window_minutes, from_minutes):
    """(lines, flagged) of section 4: each total's level (the median of a window) at the session's first window (after
    `skip`; shown only), at the start level's window (from `from_minutes`), an hour before the end and at the end; its
    rise over the session (start level -> end) and over the last hour against the limits."""
    win = int(window_minutes * 60 * FPS)
    hour = int(60 * 60 * FPS)
    lines = []
    flagged = []
    from_frame = int(from_minutes * 60 * FPS)
    start_frame = totals_start_frame(skip, last_frame, win, from_frame)
    hour_start = last_frame + 1 - hour
    has_hour = hour_start - win >= start_frame
    lines.append("  (the start level: the window of frames %d-%d, minutes %.1f-%.1f%s)" % (
        start_frame, start_frame + win - 1, start_frame / FPS / 60, (start_frame + win) / FPS / 60,
        "; the session is too short for the %g-minute start%s" % (
            from_minutes, ": a fifth of the session" if start_frame > skip else "")
        if start_frame < from_frame and from_frame > skip else ""))
    for col, label in PROCESS_TOTALS + PROCESS_COUNTS:
        if not rows or col not in rows[0]:
            continue
        first = window_level(rows, col, skip, skip + win)
        start = window_level(rows, col, start_frame, start_frame + win)
        end = window_level(rows, col, last_frame + 1 - win, last_frame + 1)
        before_hour = window_level(rows, col, hour_start - win, hour_start) if has_hour else None
        if start is None or end is None:
            continue
        rise = end - start
        hour_rise = end - before_hour if before_hour is not None else None
        judged = (col, label) in PROCESS_TOTALS
        bad = []
        if judged and rise > session_limit:
            bad.append("session +%s > %s" % (fmt(rise), fmt(session_limit)))
        if judged and hour_rise is not None and hour_rise > hour_limit:
            bad.append("last hour +%s > %s" % (fmt(hour_rise), fmt(hour_limit)))
        lines.append("  %-30s start %9s  end %9s  session %+9.1f%s  last hour %s  from the first window %s%s" % (
            label, fmt(start), fmt(end), rise, " (limit %s)" % fmt(session_limit) if judged else " (shown only)",
            ("%+.1f" % hour_rise) if hour_rise is not None else "- (no window an hour before the end after the start)",
            ("%+.1f (shown only)" % (end - first)) if first is not None else "-",
            "  BEYOND THE LIMIT: " + ", ".join(bad) if bad else ""))
        if bad:
            flagged.append("process total %s: %s (start %s, end %s)" % (label, ", ".join(bad), fmt(start), fmt(end)))
    return lines, flagged


def visit_counts(rows):
    """{label: entries} of the VISITS scenes over the whole session (an entry: the value changes to it)."""
    counts = collections.OrderedDict((label, 0) for _, _, label in VISITS)
    prev = {}
    for r in rows:
        for col, value, label in VISITS:
            v = r.get(col)
            if v is None or not v.lstrip("-").isdigit():
                continue
            v = int(v)
            if v == value and prev.get(col) != value:
                counts[label] += 1
        for col in ("mode", "race_state"):
            v = r.get(col)
            if v is not None and v.lstrip("-").isdigit():
                prev[col] = int(v)
    return counts


def report(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mem_csv")
    ap.add_argument("--perf-csv")
    ap.add_argument("--skip", type=int, default=3000)
    ap.add_argument("--scenes", type=int, default=6, help="how many of the most visited scenes to show")
    ap.add_argument("--quiet", action="store_true", help="only the summary and the flagged values")
    ap.add_argument("--session-limit-mb", type=float, default=SESSION_LIMIT_MB,
                    help="process totals: the most they may rise over the session (default 64)")
    ap.add_argument("--last-hour-limit-mb", type=float, default=LAST_HOUR_LIMIT_MB,
                    help="process totals: the most they may rise over the last hour (default 8)")
    ap.add_argument("--totals-from-minutes", type=float, default=TOTALS_FROM_MINUTES,
                    help="process totals: the session's start level is the window that begins here (default 15: "
                         "after the warm-up; the rise from the first window is shown only)")
    a = ap.parse_args(argv)

    with open(a.mem_csv, newline="") as f:
        rows = [r for r in csv.DictReader(f) if r.get("frame", "").isdigit()]
    if not rows:
        print("no data")
        return 2
    last_frame = int(rows[-1]["frame"])
    print("%s: %d lines, frames 1-%d (%.1f minutes of game time)" % (a.mem_csv, len(rows), last_frame,
                                                                       last_frame / FPS / 60))
    flagged = []
    total_cols = {col for col, _ in PROCESS_TOTALS + PROCESS_COUNTS}

    # 1. over time
    trend = [r for r in rows if int(r["frame"]) >= a.skip]
    if trend and not a.quiet:
        idx = sorted({round(i * (len(trend) - 1) / 9) for i in range(10)})
        print("\n1. Over the session (after frame %d):" % a.skip)
        print("  %-30s %s   min / max" % ("frame", " ".join("%9s" % trend[i]["frame"] for i in idx)))
        for col, label in [(c, l) for c, l in PROCESS_TOTALS + PROCESS_COUNTS] + \
                [(c, l) for c, l, _, _ in WATCH + WATCH_LOW]:
            if col not in trend[0]:
                continue
            vals = [num(r[col]) for r in trend]
            pts = " ".join("%9s" % fmt(vals[i]) for i in idx)
            present = [v for v in vals if v is not None]
            if not present:
                continue
            print("  %-30s %s   %s / %s%s" % (label, pts, fmt(min(present)), fmt(max(present)),
                                             "   (process total)" if col in total_cols else ""))

    # 2. same scene, visit by visit
    visits = collections.defaultdict(list)  # scene -> rows at entering it
    for r in rows:
        if r["why"] == "scene" and int(r["frame"]) >= a.skip:
            visits[scene_name(r)].append(r)
    top = sorted(visits.items(), key=lambda kv: -len(kv[1]))[: a.scenes]
    print("\n2. Each time a scene is entered again (first visit -> last visit, GROWS = keeps rising; the process "
          "totals are judged in 4.):")
    for scene, vs in top:
        if len(vs) < 2:
            continue
        print("  %s: %d visits, frames %s .. %s" % (scene, len(vs), vs[0]["frame"], vs[-1]["frame"]))
        entries = [(c, l, None, None) for c, l in PROCESS_TOTALS + PROCESS_COUNTS] + WATCH + WATCH_LOW
        for col, label, at, rt in entries:
            if col not in vs[0]:
                continue
            vals = [num(r[col]) for r in vs]
            if any(v is None for v in vals):
                continue
            if col in total_cols:
                if not a.quiet and vals[0] != vals[-1]:
                    print("    %-30s %10s -> %-10s (min %s, max %s)  (process total)" % (
                        label, fmt(vals[0]), fmt(vals[-1]), fmt(min(vals)), fmt(max(vals))))
                continue
            low = (col, label, at, rt) in WATCH_LOW
            g = grows(vals, at, rt, low)
            if g:
                flagged.append("%s: %s %s -> %s over %d visits" % (scene, label, fmt(vals[0]), fmt(vals[-1]), len(vals)))
            if g or (not a.quiet and vals[0] != vals[-1]):
                print("    %-30s %10s -> %-10s (min %s, max %s)%s" % (label, fmt(vals[0]), fmt(vals[-1]), fmt(min(vals)),
                                                                     fmt(max(vals)), "  GROWS" if g else ""))

    # 3. per-frame cost by visit
    if a.perf_csv:
        cpu = {}
        with open(a.perf_csv, newline="") as f:
            for r in csv.DictReader(f):
                try:
                    cpu[int(r["frame"])] = float(r["cpu_ms"])
                except (KeyError, ValueError):
                    pass
        # scene intervals: from a scene line to the next scene line
        scene_rows = [r for r in rows if r["why"] == "scene"]
        per_scene = collections.defaultdict(list)  # scene -> [(start, end, mean, p99, frames)]
        for i, r in enumerate(scene_rows):
            start = int(r["frame"])
            end = int(scene_rows[i + 1]["frame"]) if i + 1 < len(scene_rows) else last_frame + 1
            if start < a.skip or end - start < 120:
                continue
            vals = sorted(cpu[k] for k in range(start + 30, end) if k in cpu)  # without the scene's first frames
            if not vals:
                continue
            per_scene[scene_name(r)].append((start, end, sum(vals) / len(vals), vals[int(0.99 * (len(vals) - 1))],
                                             len(vals)))
        top = sorted(per_scene.items(), key=lambda kv: -sum(x[4] for x in kv[1]))[: a.scenes]
        print("\n3. Game CPU ms per frame, each visit of the busiest scenes (mean / p99):")
        for scene, vs in top:
            means = [v[2] for v in vs]
            # the per-frame cost varies with what is on the screen and with other programs using the machine: compare
            # the medians of the first half and of the last quarter of the visits
            g = False
            if len(means) >= 4:
                first = sorted(means[: len(means) // 2])
                last = sorted(means[-max(1, len(means) // 4):])
                m1, m2 = first[len(first) // 2], last[len(last) // 2]
                g = m2 > m1 + max(0.5, 0.25 * m1)
            if g:
                flagged.append("%s: CPU per frame %.2f -> %.2f ms over %d visits" % (scene, means[0], means[-1],
                                                                                      len(means)))
            shown = vs if len(vs) <= 12 else vs[:6] + vs[-6:]
            print("  %s: %d visits%s" % (scene, len(vs), "  GROWS" if g else ""))
            print("    " + "  ".join("%d:%.2f/%.2f" % (v[0], v[2], v[3]) for v in shown))
        allv = [cpu[k] for k in sorted(cpu) if k >= a.skip]
        if allv:
            n = len(allv)
            parts = 6
            print("  whole session in %d parts: %s" % (parts, "  ".join(
                "%.2f" % (sum(allv[i * n // parts:(i + 1) * n // parts]) / max(1, (i + 1) * n // parts - i * n // parts))
                for i in range(parts))))

    # 4. the process totals (the driver included)
    lines, total_flags = process_totals(rows, a.skip, last_frame, a.session_limit_mb, a.last_hour_limit_mb,
                                        WINDOW_MINUTES, a.totals_from_minutes)
    print("\n4. Process totals (they include the graphics driver; at most +%s MB over the session, from the start "
          "level at %g min (a fifth of a shorter session), and +%s MB over the last hour; levels = the median of "
          "%g-minute windows):" % (
              fmt(a.session_limit_mb), a.totals_from_minutes, fmt(a.last_hour_limit_mb), WINDOW_MINUTES))
    for line in lines:
        print(line)
    flagged += total_flags

    # 5. the summary
    counts = visit_counts(rows)
    print("\nVisits (scene entries over the whole session): %s" % ", ".join(
        "%s %d" % (label, n) for label, n in counts.items() if n))
    print("Summary: %s" % ("nothing grows" if not flagged else "%d value(s) grow:" % len(flagged)))
    for f in flagged:
        print("  " + f)
    return 1 if flagged else 0


# ---- --self-test: made-up memory logs (no game run) -----------------------------------------------------------------

HEADER = ("frame,why,mode,submode,race_state,private_mb,working_set_mb,heap_mb,heap_commit_mb,vm_private_mb,"
          "vm_mapped_mb,vm_regions,handles,threads,contexts,events,textures,texture_cache,efb_copies,displays,"
          "pipelines,samplers,pending_frees,gpu_mb,gpu_allocations,gpu_block_mb,gpu_blocks,voices,voices_running,aram_kb,"
          "aram_blocks,adx_players,adx_open,adx_playing,adx_buffer_kb,movie_players,resident_free_kb,"
          "resident_largest_kb,resident_cells,heaps,scene_free_kb,scene_cells,heap_detail")


def write_session(path, minutes, private_at, heap_at=None, scene_dip_at=None):
    """A made-up session: a race every 3 minutes (countdown, GO, result, back to the menu), a tick every 1200 frames;
    private_at(frame) / heap_at(frame) give the private MB / heap MB at a frame, the rest is flat; scene_dip_at(frame)
    MB less on the scene lines (a module or movie released at a scene change)."""
    cols = HEADER.split(",")
    last = int(minutes * 60 * FPS)
    rows = []
    race_every = int(3 * 60 * FPS)
    events = []
    for start in range(3000, last - 2000, race_every):
        events += [(start, 2, 40), (start + 300, 2, 41), (start + 5000, 2, 42), (start + 5600, 1, -1)]
    events.sort()
    frames = sorted(set(list(range(0, last + 1, 1200)) + [e[0] for e in events]))
    state = (1, -1)
    ev = {e[0]: (e[1], e[2]) for e in events}
    for frame in frames:
        why = "tick"
        if frame in ev:
            state = ev[frame]
            why = "scene"
        values = {c: "0" for c in cols}
        private = private_at(frame) - (scene_dip_at(frame) if scene_dip_at and why == "scene" else 0.0)
        values.update(frame=str(frame), why=why, mode=str(state[0]), submode="0", race_state=str(state[1]),
                      private_mb="%.1f" % private, working_set_mb="300", heap_mb="%.1f" % (
                          heap_at(frame) if heap_at else 280.0), heap_commit_mb="290", vm_private_mb="%.1f" % (
                          private + 20), vm_mapped_mb="100", vm_regions="500", handles="340", threads="14",
                      contexts="1", textures="900", texture_cache="800", efb_copies="40", displays="1",
                      pipelines="60", samplers="80", gpu_mb="120", gpu_allocations="300", gpu_block_mb="256",
                      gpu_blocks="8", voices="20", aram_kb="7000", aram_blocks="40", adx_players="1",
                      adx_buffer_kb="512", resident_free_kb="3", resident_largest_kb="3", resident_cells="26",
                      scene_free_kb="1000", heap_detail="-")
        rows.append(",".join(values[c] for c in cols))
    with open(path, "w", newline="\n") as f:
        f.write(HEADER + "\n" + "\n".join(rows) + "\n")
    return len([e for e in events if e[2] == 41])


def self_test(folder):
    os.makedirs(folder, exist_ok=True)
    hour = 60 * 60 * FPS
    # (name, minutes, private MB at a frame, heap MB at a frame, MB less on the scene lines (or None), expected exit
    # code, text the report must contain)
    cases = [
        ("flat", 180, lambda f: 400.0, None, None, 0, "nothing grows"),
        ("driver_steps", 180, lambda f: 400.0 + (11 if f > 0.3 * hour else 0) + (24 if f > 1.2 * hour else 0),
         None, None, 0, "nothing grows"),
        # the warm-up: +32 MB (the first course, the GPU allocator's spare block) in the first 10 minutes, then the
        # driver's 35 MB: +67 from the first window (shown only), +35 from the 15-minute start level
        ("warmup_step", 180, lambda f: 400.0 + (32 if f > hour / 10 else 0) + (11 if f > 0.5 * hour else 0) +
         (24 if f > 1.2 * hour else 0), None, None, 0, "from the first window +67.0 (shown only)"),
        # short dips at the scene lines until 40 minutes (a movie's module released and loaded again), the level +12 MB
        # at 50 minutes: the window medians see +12, not the dips
        ("scene_dips", 180, lambda f: 400.0 + (12 if f > hour * 5 / 6 else 0), None,
         lambda f: 70.0 if f < hour * 2 / 3 else 0.0, 0, "session     +12.0"),
        ("session_beyond", 180, lambda f: 400.0 + 90.0 * f / (3 * hour), None, None, 1, "session +"),
        ("last_hour_beyond", 180, lambda f: 400.0 + (10 if f > 2.5 * hour else 0), None, None, 1, "last hour +10"),
        ("one_hour", 60, lambda f: 400.0 + (10 if f > 0.3 * hour else 0), None, None, 0,
         "no window an hour before the end"),
        ("one_hour_beyond", 60, lambda f: 400.0 + (70 if f > 0.4 * hour else 0), None, None, 1, "session +70 > 64"),
        ("short_session", 20, lambda f: 400.0, None, None, 0, "too short for the 15-minute start: a fifth"),
        # (0.8.0 release) sessions shorter than 75 minutes start at a fifth of their length, so steady growth beyond the
        # session rule fails: a gpcups session (90000 frames, 25 minutes) growing by 150 MB (judged from minute 5, not
        # over its last two windows), an hour growing by 90 MB (judged from minute 12, not over its last 40 minutes)
        ("cup_steady", 90000 / 60.0 / FPS, lambda f: 400.0 + 150.0 * f / 90000.0, None, None, 1, "> 64"),
        ("hour_steady", 60, lambda f: 400.0 + 90.0 * f / hour, None, None, 1, "> 64"),
        ("own_heap", 180, lambda f: 400.0, lambda f: 280.0 + 48.0 * f / (3 * hour), None, 1, "heap allocated MB"),
    ]
    failed = 0
    for name, minutes, private_at, heap_at, scene_dip_at, want_code, want_text in cases:
        path = os.path.join(folder, name + ".csv")
        races = write_session(path, minutes, private_at, heap_at, scene_dip_at)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = report([path, "--quiet"])
        text = out.getvalue()
        ok = code == want_code and want_text in text and ("races (GO) %d" % races) in text
        print("self-test %-18s %s" % (name, "ok" if ok else "FAILED (exit %d, expected %d and \"%s\" and %d races):\n%s"
                                      % (code, want_code, want_text, races, text)))
        failed += 0 if ok else 1
    if failed:
        print("longplay_report: self-test: %d of %d cases failed" % (failed, len(cases)))
        return 1
    print("longplay_report: self-test ok (%d cases)" % len(cases))
    return 0


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--self-test":
        return self_test(sys.argv[2])
    return report(sys.argv[1:])


if __name__ == "__main__":
    sys.exit(main())
