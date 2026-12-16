#!/usr/bin/env python3
"""The ending movies of a scenario run (0.8.0, docs/STATUS.md "Checklist (phase 6)" EN-01): a POST_CHECK of
tests/scenarios/run_scenario.cmake (python -I check_endings.py <mode> ... <out.txt>; prints "check_endings: DIFF ..."
per difference, "check_endings: ok" and exit 0 when there is none).

  check_endings.py movies CODE,CODE,... [--sync] <out.txt>
      The movies movie/ending/<CODE>.sfd of the list each started exactly once, in this order, and each played to its
      end: the Sofdec player's "ended" line, or "stopped at frame F of N" with F = N - 1 (the movie mode fades out over
      the last frames and stops the player itself, movie.c; the profile module's B or the ending's START would stop it
      earlier); no other ending movie started.
      --sync: also the A/V sync of each of them, from the run's movie_sync.csv beside out.txt (--null-audio --movie-sync,
      docs/AUDIO.md "Checking movie A/V sync"): run_scenario.cmake MOVIE_SYNC's rules per movie (the right frame on 99 %
      of the presents or more, the mean offset within half a frame, a drift of the offset under 1 ms per minute), and
      the speed of the sound: the movie's audio time at the speaker against the clock of the presents (the slope of
      their difference) under 1 ms per minute. The drift rule holds only for movies of the NTSC frame rate (29.97 fps:
      two retraces a frame, the offset a constant phase); a movie of another rate (Queen Meteor's ending MAR.sfd is the
      disc's only ending movie of another rate: 30.00 fps with 48 kHz sound) cannot keep a constant phase on the
      59.94 Hz pictures: its offset sweeps over the frame's interval (a frame shown once every ~500 frames keeps the
      picture on the sound), which the slope reads as a drift of several ms per minute although the right frame is
      shown. For such a movie the drift is printed, not judged; the right-frame, mean-offset and sound-speed rules
      still apply.
  check_endings.py self-test
      The rules on made-up session logs.
"""
import os
import re
import sys

STARTED_RE = re.compile(r"^Sofdec: movie movie/ending/(\S+)\.sfd started \(\d+x\d+, (\d+) frames")


def check_movies(lines, codes):
    diffs = []
    notes = []
    started = []
    for line in lines:
        m = STARTED_RE.match(line)
        if m:
            started.append((m.group(1), int(m.group(2))))
    if [s[0] for s in started] != list(codes):
        diffs.append("the ending movies started: %s, expected %s (each once, in this order)" % (
            " ".join(s[0] for s in started) or "none", " ".join(codes)))
        return diffs, notes
    for code, total in started:
        ended = False
        stopped = []
        for line in lines:
            if line.startswith("Sofdec: movie movie/ending/%s.sfd ended" % code):
                ended = True
            m = re.match(r"^Sofdec: movie movie/ending/%s\.sfd stopped at frame (\d+) of (\d+)" % re.escape(code), line)
            if m:
                stopped.append((int(m.group(1)), int(m.group(2))))
        for frame, of in stopped:
            if of != total:
                diffs.append("movie/ending/%s.sfd: stopped at frame %d of %d, but it started with %d frames" % (
                    code, frame, of, total))
            elif frame >= of - 1:
                ended = True
            else:
                diffs.append("movie/ending/%s.sfd: stopped at frame %d of %d (not at its end)" % (code, frame, of))
        if not ended:
            diffs.append("movie/ending/%s.sfd: did not play to its end (no \"ended\" or last-frame \"stopped\" line)"
                         % code)
        elif not any(d.startswith("movie/ending/%s.sfd" % code) for d in diffs):
            notes.append("movie/ending/%s.sfd played to its end (%d frames)" % (code, total))
    return diffs, notes


SYNC_SUMMARY_RE = re.compile(r"^# Sofdec sync movie/ending/(\S+)\.sfd \(([^)]*)\): .*offset mean (-?[0-9.]+) ms .*"
                             r"right frame ([0-9.]+) %, drift (-?[0-9.]+) ms/min")
STARTED_RATE_RE = re.compile(r"^Sofdec: movie movie/ending/(\S+)\.sfd started \(\d+x\d+, \d+ frames at ([0-9.]+) fps")
NTSC_FPS = 29.97


def slope_per_minute(xs, ys):
    """The least-squares slope of ys over xs (both in ms), in ms per minute; None with fewer than two points."""
    n = len(xs)
    if n < 2:
        return None
    mx = sum(xs) / n
    my = sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx == 0:
        return None
    return sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx * 60000.0


def check_sync(lines, csv_lines, codes):
    """The A/V sync of the ending movies `codes` (the --sync rules above); `lines` the run's out.txt, `csv_lines` its
    movie_sync.csv (host_ms,movie,frame,audio_s,offset_ms,right_frame,output_latency_ms,clock)."""
    diffs = []
    notes = []
    rates = {}
    for line in lines:
        m = STARTED_RATE_RE.match(line)
        if m:
            rates[m.group(1)] = float(m.group(2))
    summaries = {}
    presents = {}
    for line in csv_lines:
        m = SYNC_SUMMARY_RE.match(line)
        if m:
            summaries[m.group(1)] = (m.group(2), float(m.group(3)), float(m.group(4)), float(m.group(5)))
            continue
        if not line or line.startswith("#"):
            continue
        parts = line.split(",")
        if len(parts) < 8 or not parts[1].startswith("movie/ending/") or not parts[1].endswith(".sfd"):
            continue
        try:
            host, audio = float(parts[0]), float(parts[3]) * 1000.0
        except ValueError:
            continue
        # the presents on the audio clock after the first half second (the start's frame 0 waits for the sound)
        if parts[7] == "audio" and audio >= 500.0:
            presents.setdefault(parts[1][len("movie/ending/"):-len(".sfd")], []).append((host, audio - host))
    for code in codes:
        name = "movie/ending/%s.sfd" % code
        if code not in summaries:
            diffs.append("%s: no A/V sync summary in movie_sync.csv" % name)
            continue
        clock, mean, right, drift = summaries[code]
        fps = rates.get(code)
        bad = []
        if right < 99.0:
            bad.append("the right frame on %.1f %% of the presents (at least 99 %%)" % right)
        if mean < -17.0 or mean > 17.0:
            bad.append("mean offset %.1f ms (within 17 ms)" % mean)
        ntsc = fps is not None and abs(fps - NTSC_FPS) < 0.005
        if ntsc and (drift < -1.0 or drift > 1.0):
            bad.append("drift %.2f ms/min (under 1)" % drift)
        pts = presents.get(code, [])
        speed = slope_per_minute([p[0] for p in pts], [p[1] for p in pts])
        if speed is None:
            bad.append("no presents on the audio clock to measure the sound's speed")
        elif speed < -1.0 or speed > 1.0:
            bad.append("the sound runs %+.2f ms per minute against the clock (under 1)" % speed)
        if bad:
            diffs.append("%s: out of sync: %s" % (name, "; ".join(bad)))
            continue
        rate = "%.2f fps" % fps if fps is not None else "frame rate not logged"
        if ntsc:
            notes.append("%s in sync (%s, %s): right frame %.1f %%, mean %.1f ms, drift %.2f ms/min, sound "
                         "%+.3f ms/min" % (name, clock, rate, right, mean, drift, speed))
        else:
            notes.append("%s in sync (%s, %s, not the NTSC rate: the drift %.2f ms/min is the phase sweep over "
                         "the 59.94 Hz pictures, not judged): right frame %.1f %%, mean %.1f ms, sound %+.3f ms/min" % (
                             name, clock, rate, drift, right, mean, speed))
    return diffs, notes


def report(diffs, notes):
    for note in notes:
        print("check_endings: " + note)
    for diff in diffs:
        print("check_endings: DIFF " + diff)
    if diffs:
        print("check_endings: %d differences" % len(diffs))
        return 1
    print("check_endings: ok")
    return 0


def self_test():
    failures = []
    log = ["Sofdec: movie movie/ending/DBN.sfd started (320x240, 900 frames at 29.97 fps, audio 24000 Hz x2)",
           "Sofdec: movie movie/ending/DBN.sfd stopped at frame 899 of 900",
           "Sofdec: movie movie/ending/MTG.sfd started (320x240, 1000 frames at 29.97 fps, audio 24000 Hz x2)",
           "Sofdec: movie movie/ending/MTG.sfd ended (1000 frames)"]
    cases = [
        ("both to the end", log, ["DBN", "MTG"], 0),
        ("wrong order", log, ["MTG", "DBN"], 1),
        ("one missing", log, ["DBN", "MTG", "JSM"], 1),
        ("one more", log, ["DBN"], 1),
        ("stopped early", [log[0], "Sofdec: movie movie/ending/DBN.sfd stopped at frame 500 of 900"], ["DBN"], 1),
        ("no end line", [log[0]], ["DBN"], 1),
        ("started twice", [log[0], log[1], log[0], log[1]], ["DBN"], 1),
    ]
    for name, lines, codes, want in cases:
        diffs, _ = check_movies(lines, codes)
        if (len(diffs) > 0) != (want > 0):
            failures.append("%s: %s" % (name, diffs or "no difference"))

    # --sync: a 29.97 fps movie in phase, drifting, with wrong frames, late; a 30.00 fps movie whose offset sweeps, the
    # same with its sound 90 ms a minute slow; a movie without its summary line
    def csv(code, n, offset0, sweep, speed=0.0):
        rows = []
        for k in range(n):
            host = 1000.0 + k * 16.683
            audio = (k * 16.683 + 600.0 + speed * k * 16.683 / 60000.0) / 1000.0
            rows.append("%.3f,movie/ending/%s.sfd,%d,%.4f,%.2f,1,64.4,audio" % (
                host, code, k // 2, audio, offset0 + sweep * k / n))
        return rows

    def summary(code, mean, right, drift):
        return ("# Sofdec sync movie/ending/%s.sfd (audio clock): 2000 presents, frames 0..999 of 1000, offset mean "
                "%.1f ms (min -16.7, max 16.7; > 0 = picture late), right frame %.1f %%, drift %.2f ms/min, first "
                "sound 50 ms after the first picture, last new frame 17 ms before the stop" % (code, mean, right, drift))

    def started(code, fps):
        return "Sofdec: movie movie/ending/%s.sfd started (320x240, 1000 frames at %s fps, audio 24000 Hz x2)" % (
            code, fps)

    sync_cases = [
        ("in sync", [started("DBN", "29.97")], csv("DBN", 2000, -7.7, 0.0) + [summary("DBN", -7.7, 100.0, 0.11)],
         ["DBN"], 0),
        ("drifting", [started("DBN", "29.97")], csv("DBN", 2000, -7.7, 0.0) + [summary("DBN", -7.7, 100.0, 1.6)],
         ["DBN"], 1),
        ("wrong frames", [started("DBN", "29.97")], csv("DBN", 2000, -7.7, 0.0) + [summary("DBN", -7.7, 97.0, 0.1)],
         ["DBN"], 1),
        ("late picture", [started("DBN", "29.97")], csv("DBN", 2000, 20.0, 0.0) + [summary("DBN", 20.0, 100.0, 0.1)],
         ["DBN"], 1),
        ("30 fps sweep", [started("MAR", "30.00")], csv("MAR", 2000, -16.0, 32.0) + [summary("MAR", -0.1, 99.9, -4.7)],
         ["MAR"], 0),
        ("30 fps, slow sound", [started("MAR", "30.00")],
         csv("MAR", 2000, -16.0, 32.0, speed=-90.0) + [summary("MAR", -0.1, 99.9, -4.7)], ["MAR"], 1),
        ("no summary", [started("DBN", "29.97")], csv("DBN", 2000, -7.7, 0.0), ["DBN"], 1),
    ]
    for name, lines, csv_lines, codes, want in sync_cases:
        diffs, _ = check_sync(lines, csv_lines, codes)
        if (len(diffs) > 0) != (want > 0):
            failures.append("sync %s: %s" % (name, diffs or "no difference"))
    for f in failures:
        print("check_endings: self-test FAILED: " + f)
    if failures:
        return 1
    print("check_endings: self-test ok (%d cases)" % (len(cases) + len(sync_cases)))
    return 0


def main(argv):
    if argv[:1] == ["self-test"]:
        return self_test()
    if len(argv) in (3, 4) and argv[0] == "movies" and (len(argv) == 3 or argv[2] == "--sync"):
        out = argv[-1]
        codes = [c for c in argv[1].split(",") if c]
        try:
            with open(out, encoding="utf-8", errors="replace") as f:
                lines = f.read().splitlines()
            csv_lines = []
            if len(argv) == 4:
                with open(os.path.join(os.path.dirname(os.path.abspath(out)), "movie_sync.csv"), encoding="utf-8",
                          errors="replace") as f:
                    csv_lines = f.read().splitlines()
        except OSError as e:
            print("check_endings: cannot read %s" % e)
            return 2
        diffs, notes = check_movies(lines, codes)
        if len(argv) == 4:
            sync_diffs, sync_notes = check_sync(lines, csv_lines, codes)
            diffs += sync_diffs
            notes += sync_notes
        return report(diffs, notes)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
