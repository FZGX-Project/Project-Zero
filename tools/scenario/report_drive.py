#!/usr/bin/env python3
"""A drive a player recorded (a problem report, docs/DIAGNOSTICS.md "Problem reports") turned into a test that plays it
again exactly (0.8.0: the staff ghost beaten by a player's drive, story chapters the computer driver cannot clear).

The player starts the game with --input-history-minutes N (e.g. ProjectZero --input-history-minutes 10), drives, and
presses F12 after the race. The report folder then holds:
  session.log  the session log; for each race "race: countdown: presented frame P (the input script's numbering), frame
               counter F, seeds game G, computer drivers C, effects E" (0.7.0, diag_game.c), since 0.8.0 followed by
               "race: balance slider: P1 V" (each player's balance slider of the machine settings, 0..100), and the
               race's outcome ("race: P1 finished: ... finish time T (laps ...)", "race: P1 out of the race: ...", the
               race states)
  input.txt    the controllers' input of the last N minutes as an input script (src/app/input_script.h), frames in the
               same numbering (presented frames since the session's start); since 0.8.0 with the analog L / R
               triggers' travel ("trig L R" words; its header says so)
A test reaches the same race through its own menu lines (from a fresh game data, with the development commands it
needs), waits for the countdown ("!wait-countdown") and then plays the player's input from the countdown on, each line
at the same distance from the countdown as in the session. The game seeds its random numbers from the clock, so the
replay meets the race in the same state only when the three seeds and the frame counter are those of the session:
a race input (ProjectZero --race-input FILE, src/app/parity.cpp) pins the game's and the computer drivers' seeds until
race frame 0 and sets the effects' seed and the frame counter at race frame 0. Race frame 0 is the game frame right
after the countdown line was written (the line's seeds are those of race frame 0, the frame counter is one more:
checked on a state log in 0.8.0). The race input pins only the run's FIRST countdown (the title's
attract races do not count): a test plays one recorded drive.
The computer drivers' start: after the race input's last pin (the countdown's loading reads the controllers) and before
the countdown line, the rivals with a standing start draw their start delays and course marks from the computer
drivers' seed (enemy_ctrl.c: a plain LCG s * 1103515245 + 12345, seeded from the clock at the race start). The
countdown line shows the seed AFTER those n draws, so the race input pins LCG^-n(C) (the LCG can be inverted) and sets
C again at race frame 0 (sets act after the pins there), and the test expects its countdown line to show the
session's C. n depends only on the race (its rivals and the course's marks), not on the values drawn; measured in
0.8.0 (the same on Normal, Hard and Very Hard): story courses 37 (chapter 1) 0, 38 (chapter 2) 1, 39 (chapter 3) 66,
40 (chapter 4) 48, 41 (chapter 5) 0, 42 (chapter 6) 6, 43 (chapter 7) 87, 44 (chapter 8) 2, 45 (chapter 9) 0; a time
attack 0 (one machine). Other races: make --enemy-draws N; when it is wrong the test fails on that expect line and
"check" names the number of draws the replay made.
Story mode: a mission is a race with its own countdown. Its result state says whether it was cleared
(SMD_GAME_RACE_RESULT = MISSION CLEAR, SMD_GAME_FAIL_RESULT = MISSION FAILED), whether the machine crossed the goal or
not: a failed mission can have a finish line too (chapter 9 slower than the ghost, chapter 1 without every capsule,
chapter 7 not in the top places), and a cleared chapter 1 has its 3 laps and a finish line. So for a story race the
default race is the last one cleared, "make" expects the finish line (if any) AND the result state, "check" compares
both and "info" shows the result state. A mission cleared without crossing the goal has no finish line: its cut is the
result's frame.
What a report of a drive build before 0.8.0 (0.7.0, cb30fcc) lacks: the balance slider (the replay
drives with the slider the template's menus leave; the drives were asked with the slider in the middle) and the analog
triggers' travel (L / R count as pressed fully or not at all: a drive that half-pressed an analog L / R trigger plays
back differently). "info" and "check" say so.

Usage (python -I tools/scenario/report_drive.py MODE ...):
  info REPORT                 the races of the report's session log: countdown (presented frame, frame counter, seeds),
                              start line, outcome (with its result state), balance slider, the computer drivers' draws
                              before the countdown, whether input.txt covers the race; and what the report lacks
  make REPORT --template T --out SCRIPT --race-input FILE [--race N] [--cut finish|result|end] [--name TEXT]
       [--enemy-draws N]
                              writes the test script SCRIPT from the template T and the race input FILE (the pins). The
                              template is an input script with a marker line "#@drive E" (E: the frame at which the
                              test expects the countdown): the lines before it are copied (the menus up to the race),
                              the marker becomes "E !wait-countdown <the controllers at the countdown>" plus the
                              player's input lines from the countdown to the cut (default: the frame of the finish line,
                              else of the race's end) at E + their distance from the countdown, then a line that lets
                              go of every button; the template's lines after the marker are written "F+N words" (N
                              frames after the frame at which the test expects the race's finish or end) or "C+N words"
                              (after the cut) and get absolute frames. More markers "#@drive F+N" / "#@drive C+N"
                              play the drive again in a later race (e.g. the same staff ghost raced twice), its
                              countdown expected N frames after the expected finish / cut of the drive before; the
                              race input pins only the run's first countdown, so a later replay meets other seeds and
                              may end differently. A template line "#@balance F" becomes "F !balance=V" (V: player 1's
                              balance slider of the session; 50, the middle, when the report has none): put it where the
                              menus have not left the machine settings yet. Every menu line of the template before
                              "#@drive E" must apply BEFORE the countdown begins: the "!wait-countdown" starts checking
                              when the line before it applied, and a countdown already on then counts only after it went
                              off and on again - never, for the drive's race (the test ends "script: not finished ...
                              waiting for countdown"; E itself may be later: the wait fires early). The header gets "# expect:" lines: "race: P1 finished: ..." (up to the best
                              lap: the frames counted from the race scene's start depend on the menus) when the race
                              finished, a story race's result state, the countdown's computer-drivers seed, and a
                              "# expect-regex:" line of the balance slider (when the report has it; "P1 V[^0-9]", so
                              that "P1 5" does not pass on "P1 50"); plus a comment naming the report and the race.
                              --race N: the N-th countdown of the session log (1 = the first; default: the last race
                              inside input.txt with a finish line (a story race: cleared), else the last countdown
                              inside it). --enemy-draws N: the computer drivers' draws before the countdown line
                              (default: the table above; 0 for another race, with a warning when it has rivals).
  check REPORT OUT [--race N]  the finish line of a replay's output (a ctest's OUT/out.txt) against the report's:
                              exit 0 when they are the same up to the best lap, for a story race the replay ended in
                              the same result state (a story mission without a finish line: the result state only),
                              and, when the replay's output has countdown lines, one of them shows the session's
                              computer-drivers seed (else the generated test's countdown expect line fails too: check
                              names the draws to pass to make --enemy-draws); 1 otherwise. It also says what an older
                              report lacks.
  self-test                   the parsers and the conversion on made-up reports (no game run).
Never deletes anything. Exit code 2 on bad input."""

import argparse
import os
import re
import sys
import tempfile

LOG_RE = re.compile(r"^\S+\s+(-|\d+) \| (.*)$")
COUNTDOWN_RE = re.compile(
    r"race: countdown: presented frame (\d+) \(the input script's numbering\), frame counter (\d+), seeds game "
    r"0x([0-9a-f]+), computer drivers 0x([0-9a-f]+), effects 0x([0-9a-f]+)")
START_RE = re.compile(r"race: start: (.*)$")
STATE_RE = re.compile(r"race: state (SMD_GAME_\w+) \(was ([-\w]+)\)")
FINISH_RE = re.compile(r"race: P1 finished: (.*?, finish time \d+'\d\d\"\d\d\d \(laps [^;]*;)")
OUT_RE = re.compile(r"race: P1 (out of the race|did not finish): (.*)$")
END_RE = re.compile(r"race: end \(")
SLIDER_RE = re.compile(r"race: balance slider: (P\d \d+(?:, P\d \d+)*)")
WINDOW_RE = re.compile(r"input of presented frames (\d+) \.\. (\d+)")
TRIGGERS_HEADER = "trig L R"  # input.txt's header names the word since 0.8.0 (src/app/diag_util.cpp)
BALANCE_EXPECT = "# expect-regex: race: balance slider: P1 %d[^0-9]"  # the generated test's balance slider line
BUTTONS = ("A", "B", "X", "Y", "Z", "L", "R", "START", "UP", "DOWN", "LEFT", "RIGHT")

# enemy_ctrl.c's random numbers: s = s * 1103515245 + 12345 (mod 2^32); the multiplier is odd, so it can be inverted
LCG_MUL = 1103515245
LCG_ADD = 12345
LCG_MASK = 0xFFFFFFFF
LCG_INV = pow(LCG_MUL, -1, 1 << 32)
# the computer drivers' draws between the race input's last pin and the countdown line, by story course (measured
# 0.8.0 with a pinned seed on every chapter and difficulty: the same on Normal, Hard and Very Hard)
STORY_ENEMY_DRAWS = {37: 0, 38: 1, 39: 66, 40: 48, 41: 0, 42: 6, 43: 87, 44: 2, 45: 0}
DRAW_SEARCH = 100000  # check: how far it looks for the number of draws between two seeds


def lcg_forward(seed, n):
    for _ in range(n):
        seed = (seed * LCG_MUL + LCG_ADD) & LCG_MASK
    return seed


def lcg_back(seed, n):
    for _ in range(n):
        seed = ((seed - LCG_ADD) * LCG_INV) & LCG_MASK
    return seed


def lcg_steps(a, b, limit=DRAW_SEARCH):
    """The number of draws from seed a to seed b (0..limit), or None."""
    for k in range(limit + 1):
        if a == b:
            return k
        a = (a * LCG_MUL + LCG_ADD) & LCG_MASK
    return None


class Race:
    def __init__(self, index, frame, counter, seeds):
        self.index = index        # 1-based among the countdowns
        self.frame = frame        # presented frame of the countdown line
        self.counter = counter    # g_frame_counter on the countdown line
        self.seeds = seeds        # (game, computer drivers, effects)
        self.start = None         # the race's "race: start:" text (the last one before the countdown)
        self.slider = None        # {player 1..4: 0..100} from "race: balance slider:" (0.8.0 drive builds), else None
        self.finish = None        # "NAME (machine M), place a of b, finish time T (laps ...;" (up to the best lap)
        self.finish_frame = None
        self.out = None
        self.out_frame = None
        self.result_frame = None  # SMD_GAME_RACE_RESULT / SMD_GAME_FAIL_RESULT / SMD_GAME_OVER after the countdown
        self.result_state = None  # which of them (story mode: RACE_RESULT = MISSION CLEAR, FAIL_RESULT = FAILED)
        self.end_frame = None     # the next countdown, "race: end" or the last line of the log

    def is_story(self):
        return bool(self.start) and self.start.startswith("Story ")

    def course(self):
        m = re.search(r"\bcourse (\d+)", self.start or "")
        return int(m.group(1)) if m else None

    def rivals(self):
        """Machines beyond the players (None when the start line does not say)."""
        m = re.search(r"(\d+) player\(s\), (\d+) machines", self.start or "")
        return int(m.group(2)) - int(m.group(1)) if m else None

    def enemy_draws(self):
        """(n, how): the computer drivers' draws before the countdown line, from the table; n None when unknown."""
        if self.is_story() and self.course() in STORY_ENEMY_DRAWS:
            return STORY_ENEMY_DRAWS[self.course()], "story course %d" % self.course()
        if self.rivals() == 0:
            return 0, "no rivals"
        return None, "not measured for this race"

    def outcome(self):
        if self.finish:
            text = "finished: " + self.finish.rstrip(";")
        elif self.out:
            text = "P1 %s" % self.out
        else:
            text = "no finish line"
        if self.result_state:
            text += ", result %s" % self.result_state
            if self.is_story():
                text += " (%s)" % ("MISSION CLEAR" if self.result_state == "SMD_GAME_RACE_RESULT" else "MISSION FAILED")
        return text

    def good(self):
        """A drive worth replaying: a story mission cleared (its result state; a failed mission may have a finish line
        too), else player 1 finished."""
        if self.is_story():
            return self.result_state == "SMD_GAME_RACE_RESULT"
        return bool(self.finish) or self.result_state == "SMD_GAME_RACE_RESULT"


def read_log(path):
    """The races of a session log: [Race]."""
    races = []
    start = None
    last_frame = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LOG_RE.match(raw.rstrip("\n"))
            if not m:
                continue
            frame = int(m.group(1)) if m.group(1) != "-" else None
            text = m.group(2)
            if frame is not None:
                last_frame = frame
            cur = races[-1] if races else None
            ms = START_RE.match(text)
            if ms:
                start = ms.group(1)
                continue
            mc = COUNTDOWN_RE.search(text)
            if mc:
                if cur and cur.end_frame is None:
                    cur.end_frame = int(mc.group(1))
                race = Race(len(races) + 1, int(mc.group(1)), int(mc.group(2)),
                            tuple(int(mc.group(k), 16) for k in (3, 4, 5)))
                race.start = start
                races.append(race)
                continue
            if cur is None or cur.end_frame is not None:
                continue
            msl = SLIDER_RE.search(text)
            if msl and cur.slider is None:
                cur.slider = {int(p[1]): int(v) for p, v in (w.split() for w in msl.group(1).split(", "))}
                continue
            mf = FINISH_RE.search(text)
            if mf and not cur.finish and "(replay)" not in text:
                cur.finish = mf.group(1)
                cur.finish_frame = frame
                continue
            mo = OUT_RE.search(text)
            if mo and not cur.out and "(replay)" not in text:
                cur.out = "%s: %s" % (mo.group(1), mo.group(2))
                cur.out_frame = frame
                continue
            mt = STATE_RE.search(text)
            if mt and mt.group(1) in ("SMD_GAME_RACE_RESULT", "SMD_GAME_FAIL_RESULT", "SMD_GAME_OVER") and \
                    cur.result_frame is None:
                cur.result_frame = frame
                cur.result_state = mt.group(1)
                continue
            if END_RE.search(text):
                cur.end_frame = frame
    for race in races:
        if race.end_frame is None:
            race.end_frame = last_frame
    return races


def parse_words(words):
    """An input script line's words -> (port 0..3, state dict) or None for a line of commands only."""
    port = 0
    st = {"buttons": [], "stick": (0, 0), "cstick": (0, 0), "trig": None}
    k = 0
    seen = False
    while k < len(words):
        w = words[k]
        if w.startswith("!"):
            k += 1
            continue
        m = re.match(r"^P([1-4]):(.*)$", w)
        if m:
            port = int(m.group(1)) - 1
            w = m.group(2)
            seen = True
            if not w:
                k += 1
                continue
        if w in ("stick", "cstick", "trig"):
            st[w] = (int(words[k + 1]), int(words[k + 2]))
            seen = True
            k += 3
            continue
        if re.fullmatch(r"[A-Z]+(:\d+/\d+)?", w) and w.split(":")[0] in BUTTONS:
            st["buttons"].append(w)
            seen = True
            k += 1
            continue
        raise ValueError("unknown word %s" % w)
    commands_only = any(w.startswith("!") for w in words) and not seen
    return None if commands_only else (port, st)


def words_of(port, st):
    parts = list(st["buttons"])
    if st["stick"] != (0, 0):
        parts.append("stick %d %d" % st["stick"])
    if st["cstick"] != (0, 0):
        parts.append("cstick %d %d" % st["cstick"])
    if st.get("trig") is not None:
        parts.append("trig %d %d" % st["trig"])
    text = " ".join(parts)
    if port > 0:
        return "P%d:%s" % (port + 1, text if text else "stick 0 0")
    return text


def read_input(path):
    """input.txt -> (window start, window end, [(frame, port, state)], whether it keeps the analog triggers) in file
    order."""
    lines = []
    start = end = None
    triggers = False
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = WINDOW_RE.search(raw)
            if m and start is None:
                start, end = int(m.group(1)), int(m.group(2))
            if raw.startswith("#") and TRIGGERS_HEADER in raw:
                triggers = True
            text = raw.split("#", 1)[0].strip()
            if not text:
                continue
            words = text.split()
            frame = int(words[0])
            parsed = parse_words(words[1:])
            if parsed is None:
                continue
            lines.append((frame, parsed[0], parsed[1]))
    if start is None:
        start = lines[0][0] if lines else 0
        end = lines[-1][0] if lines else 0
    return start, end, lines, triggers


def covered(race, window):
    """input.txt holds the race from its countdown to its finish (else its result, its machine out of the race or its
    end): the report may be written after the race's end, the session log then goes on past input.txt's last frame."""
    return race.frame >= window[0] and cut_frame(race, "finish") <= window[1] + 1


def pick_race(races, window, number):
    if number:
        if not 1 <= number <= len(races):
            raise ValueError("the session log has %d countdowns, not %d" % (len(races), number))
        return races[number - 1]
    inside = [r for r in races if covered(r, window)]
    finished = [r for r in inside if r.good()]
    if finished:
        return finished[-1]
    if inside:
        return inside[-1]
    raise ValueError("no countdown of the session log lies inside input.txt's window %d .. %d (F12 too late after the "
                     "race, or a session without --input-history-minutes)" % window)


def cut_frame(race, how):
    if how == "finish" and race.finish_frame is not None:
        return race.finish_frame
    if how in ("finish", "result") and race.result_frame is not None:
        return race.result_frame
    if race.out_frame is not None and how != "end":
        return race.out_frame
    return race.end_frame


def drive_lines(race, inputs, expect_frame, cut):
    """The lines of the drive: the wait line with the controllers at the countdown, then every change up to the cut."""
    held = {}
    for frame, port, st in inputs:
        if frame <= race.frame:
            held[port] = st
    first = held.get(0, {"buttons": [], "stick": (0, 0), "cstick": (0, 0), "trig": None})
    out = [("%d !wait-countdown %s" % (expect_frame, words_of(0, first))).rstrip()]
    for port in sorted(p for p in held if p > 0):
        out.append("%d %s" % (expect_frame, words_of(port, held[port])))
    for frame, port, st in inputs:
        if race.frame < frame < cut:
            text = words_of(port, st)
            out.append(("%d %s" % (expect_frame + frame - race.frame, text)).rstrip())
    out.append("%d" % (expect_frame + cut - race.frame))
    for port in sorted(p for p in held if p > 0):
        out.append("%d P%d:stick 0 0" % (expect_frame + cut - race.frame, port + 1))
    return out


def race_input_text(race, report, draws):
    game, cpu, effects = race.seeds
    pre = lcg_back(cpu, draws)
    return ("# Race input of a recorded drive (tools/scenario/report_drive.py; ProjectZero --race-input): the seeds and\n"
            "# the frame counter of race frame 0 of race %d of %s (its countdown line: presented frame %d, frame\n"
            "# counter %d; race frame 0 is the next game frame, one count further). The computer drivers draw %d\n"
            "# times after the last pin and before the countdown line: their seed is pinned %d draws back from the\n"
            "# line's (0x%08x) and set to the line's again at race frame 0.\n"
            "0 pin rand_seed 0x%08x\n0 pin enemy_rand_seed 0x%08x\n0 set enemy_rand_seed 0x%08x\n"
            "0 set effect_rand_seed 0x%08x\n0 set frame_counter %d\n" % (
                race.index, os.path.basename(os.path.normpath(report)), race.frame, race.counter, draws, draws, cpu,
                game, pre, cpu, effects, race.counter + 1))


def load_report(report):
    races = read_log(os.path.join(report, "session.log"))
    window_start, window_end, inputs, triggers = read_input(os.path.join(report, "input.txt"))
    return races, (window_start, window_end), inputs, triggers


def lacks(race, triggers):
    """What the report cannot tell about this race (a drive build before 0.8.0)."""
    out = []
    if race.slider is None:
        out.append("no balance slider (a drive build before 0.8.0): the replay drives with the slider the template's "
                   "menus leave (#@balance: the middle, 50); a drive with the slider moved plays back differently")
    if not triggers:
        out.append("no analog trigger travel (a drive build before 0.8.0): L / R count as pressed fully or not at all; "
                   "a drive that half-pressed an analog L / R trigger (the gamepad's L2 / R2) plays back differently")
    return out


def slider_text(race):
    if race.slider is None:
        return "balance slider not in the report"
    return "balance slider " + ", ".join("P%d %d" % (p, v) for p, v in sorted(race.slider.items()))


def run_info(args):
    races, window, _, triggers = load_report(args.report)
    print("input.txt: presented frames %d .. %d%s" % (window[0], window[1], "" if triggers else
                                                       " (no analog trigger travel: a drive build before 0.8.0)"))
    for r in races:
        inside = covered(r, window)
        draws, how = r.enemy_draws()
        print("race %d: countdown at frame %d (frame counter %d, seeds game 0x%08x, computer drivers 0x%08x, effects "
              "0x%08x), %s | %s | %s | computer drivers' draws before the countdown: %s | %s" % (
                  r.index, r.frame, r.counter, r.seeds[0], r.seeds[1], r.seeds[2], r.start or "-", r.outcome(),
                  slider_text(r), "%d (%s)" % (draws, how) if draws is not None else "unknown (%s: make --enemy-draws N)"
                  % how, "inside input.txt" if inside else "NOT covered by input.txt"))
    picked = None
    try:
        picked = pick_race(races, window, None)
    except ValueError:
        pass
    if picked is not None:
        print("make would take race %d (%s)" % (picked.index, picked.outcome()))
        if picked.is_story() or (picked.start or "").startswith("Time Attack"):
            print("note: the balance slider of the machine settings changes the machine: the test's template must leave "
                  "it as the player had it (%s)" % slider_text(picked))
        for text in lacks(picked, triggers):
            print("note: this report has %s" % text)
    return 0


def run_make(args):
    races, window, inputs, triggers = load_report(args.report)
    race = pick_race(races, window, args.race)
    if race.frame < window[0]:
        print("report_drive: race %d's countdown (frame %d) is before input.txt's window %d .. %d" % (
            race.index, race.frame, *window))
        return 2
    draws, how = race.enemy_draws()
    if args.enemy_draws is not None:
        draws, how = args.enemy_draws, "--enemy-draws"
    elif draws is None:
        print("report_drive: warning: race %d has %s rivals and the computer drivers' draws before its countdown are %s:"
              " 0 assumed (the test's countdown expect line shows whether that holds; check names the right number)" % (
                  race.index, race.rivals(), how))
        draws, how = 0, "assumed"
    cut = cut_frame(race, args.cut)
    with open(args.template, encoding="utf-8") as f:
        template = f.read().splitlines()
    marker = [i for i, line in enumerate(template) if line.startswith("#@drive")]
    if not marker or not re.fullmatch(r"#@drive \d+", template[marker[0]].strip()) or any(
            not re.fullmatch(r"#@drive [FC]\+\d+", template[i].strip()) for i in marker[1:]):
        print("report_drive: the template needs one \"#@drive E\" line (E: a frame), then optionally more "
              "\"#@drive F+N\" / \"#@drive C+N\" lines (the drive again, N frames after the expected finish / cut "
              "of the drive before)")
        return 2
    balance_lines = [line for line in template if line.startswith("#@balance")]
    if any(not re.fullmatch(r"#@balance \d+", line.strip()) for line in balance_lines):
        print("report_drive: a \"#@balance F\" line needs a frame F")
        return 2
    slider = race.slider.get(1) if race.slider else None
    head = []
    report_name = os.path.basename(os.path.normpath(args.report))
    head.append("# The drive of race %d of the problem report %s%s (tools/scenario/report_drive.py): %s; its "
                "countdown met the input at presented frame %d (frame counter %d), the race input %s pins its seeds "
                "(the computer drivers' %d draws before the countdown: %s)." % (
                    race.index, report_name, " (%s)" % args.name if args.name else "", race.start or "-", race.frame,
                    race.counter, os.path.basename(args.race_input), draws, how))
    for text in lacks(race, triggers):
        head.append("# The report has " + text + ".")
    if race.finish:
        head.append("# expect: race: P1 finished: " + race.finish)
    if race.result_state and (race.is_story() or not race.finish):
        head.append("# expect: race: state %s (was SMD_GAME_RACE)" % race.result_state)
    head.append("# expect: computer drivers 0x%08x, effects" % race.seeds[1])
    if slider is not None:
        # a regular expression with the number's end: a plain "# expect:" is a substring, and "P1 5" would pass on
        # the replay's "P1 50" (run_scenario.cmake matches "# expect:" with string(FIND))
        head.append(BALANCE_EXPECT % slider)
    body = []
    finish_expected = cut_expected = None
    for line in template:
        m = re.match(r"^#@drive (?:(\d+)|([FC])\+(\d+))\s*$", line)
        if m:
            # the drive (again): its countdown expected at E (or N frames after the expected finish / cut of the drive
            # before); the race input pins only the first countdown of the run, a later one meets free seeds
            if m.group(1):
                expect_frame = int(m.group(1))
            else:
                expect_frame = (finish_expected if m.group(2) == "F" else cut_expected) + int(m.group(3))
            body += drive_lines(race, inputs, expect_frame, cut)
            finish_expected = expect_frame + ((race.finish_frame or cut) - race.frame)
            cut_expected = expect_frame + cut - race.frame
            continue
        m = re.match(r"^#@balance (\d+)\s*$", line)
        if m:
            body.append("%s !balance=%d" % (m.group(1), slider if slider is not None else 50))
            continue
        m = re.match(r"^([FC])\+(\d+)(\s.*)?$", line)
        if m and finish_expected is not None:
            base = finish_expected if m.group(1) == "F" else cut_expected
            body.append(("%d%s" % (base + int(m.group(2)), m.group(3) or "")).rstrip())
        else:
            body.append(line)
    if slider is not None and slider != 50 and not balance_lines:
        print("report_drive: warning: the session's balance slider was %d, and the template has no \"#@balance F\" "
              "line: the test drives with the slider its menus leave (the test fails on its balance expect line)" %
              slider)
    # the header comments of the template first, then the generated ones
    lead = 0
    while lead < len(body) and body[lead].startswith("#") and not body[lead].startswith("# frame"):
        lead += 1
    out = body[:lead] + head + body[lead:]
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    with open(args.race_input, "w", encoding="utf-8", newline="\n") as f:
        f.write(race_input_text(race, args.report, draws))
    print("report_drive: race %d (countdown at frame %d, %s) -> %s (%d drive lines%s, cut at frame %d) and %s" % (
        race.index, race.frame, race.outcome(), args.out, len(drive_lines(race, inputs, 0, cut)),
        " x %d" % len(marker) if len(marker) > 1 else "", cut, args.race_input))
    return 0


def countdown_note(race, text):
    """A line about the replay's first countdown with another computer-drivers seed than the session's, or None."""
    seeds = [int(m.group(4), 16) for m in COUNTDOWN_RE.finditer(text)]
    want = race.seeds[1]
    if not seeds or want in seeds:
        return None
    for got in seeds:
        more = lcg_steps(want, got)
        if more is not None:
            return ("the replay's countdown showed the computer drivers' seed 0x%08x, %d draws after the session's "
                    "0x%08x: make --enemy-draws with %d MORE than the race input assumed" % (got, more, want, more))
        fewer = lcg_steps(got, want)
        if fewer is not None:
            return ("the replay's countdown showed the computer drivers' seed 0x%08x, %d draws before the session's "
                    "0x%08x: make --enemy-draws with %d FEWER than the race input assumed" % (got, fewer, want, fewer))
    return ("no countdown of the replay showed the session's computer drivers' seed 0x%08x (seen: %s): the race input "
            "did not reach that race, or another number of draws" % (want, ", ".join("0x%08x" % s for s in seeds)))


def run_check(args):
    races, window, _, triggers = load_report(args.report)
    race = pick_race(races, window, args.race)
    if not race.finish and not race.result_state:
        print("report_drive: race %d of the report has no finish line and no result" % race.index)
        return 2
    with open(args.out_txt, encoding="utf-8", errors="replace") as f:
        text = f.read()
    diffs = []
    if race.finish:
        seen = [m.group(1) for m in FINISH_RE.finditer(text)]
        if race.finish not in seen:
            diffs.append("the recorded drive finished \"%s\", the replay %s" % (
                race.finish.rstrip(";"), "; ".join('"%s"' % s.rstrip(";") for s in seen) if seen else
                "did not finish"))
    if race.result_state and (race.is_story() or not race.finish):
        if "race: state %s (was SMD_GAME_RACE)" % race.result_state not in text:
            diffs.append("the recorded drive ended in %s, the replay did not" % race.result_state)
    note = countdown_note(race, text)
    if note:
        # the generated test expects the session's seed on its countdown line: it fails there, so check fails too
        diffs.append(note + " (the generated test's countdown expect line fails)")
    if diffs:
        for d in diffs:
            print("report_drive: DIFF " + d)
        for d in lacks(race, triggers):
            print("report_drive: note: the report has %s" % d)
        return 1
    if race.finish:
        print("report_drive: the replay finished as the recorded drive: %s%s" % (
            race.finish.rstrip(";"), ", %s" % race.result_state if race.is_story() and race.result_state else ""))
    else:
        print("report_drive: the replay ended in %s as the recorded drive" % race.result_state)
    return 0


def run_self_test(_args):
    failures = []
    with tempfile.TemporaryDirectory() as tmp:
        report = os.path.join(tmp, "report-20261111-000000")
        os.makedirs(report)
        with open(os.path.join(report, "session.log"), "w", encoding="utf-8") as f:
            f.write("Project Zero x - session log\ntime         frame   | text\n"
                    "10:00:00.000    1446 | race: countdown: presented frame 1446 (the input script's numbering), "
                    "frame counter 1439, seeds game 0x00000001, computer drivers 0x00000002, effects 0x00000003\n"
                    "10:00:01.000    2117 | race: end (671 frames after its start)\n"
                    "10:00:02.000    5000 | race: start: Time Attack (kind 2), course 1 \"Twist Road\", Novice class, 3 "
                    "laps, 1 player(s), 1 machines\n"
                    "10:00:03.000    5261 | race: state SMD_GAME_RACE_START (was SMD_GAME_COURSE_VIEW): x\n"
                    "10:00:03.000    5261 | race: countdown: presented frame 5261 (the input script's numbering), "
                    "frame counter 5249, seeds game 0x7fa2d08c, computer drivers 0x9cace7e6, effects 0xb8e06081\n"
                    "10:00:04.000    5300 | race: P1 did not finish: Blue Falcon (machine 6), lap 1 of 3\n"
                    "10:00:05.000    5400 | race: state SMD_GAME_RACE_START (was SMD_GAME_RACE): x\n"
                    "10:00:05.000    5400 | race: countdown: presented frame 5400 (the input script's numbering), "
                    "frame counter 5388, seeds game 0x00000010, computer drivers 0x00000020, effects 0x00000030\n"
                    "10:00:06.000    9000 | race: P1 finished: Blue Falcon (machine 6), place 1 of 1, finish time "
                    "0'58\"500 (laps 0'20\"000 0'19\"000 0'19\"500, best lap 2; 3740 frames after the start)\n"
                    "10:00:06.000    9050 | race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)\n")
        with open(os.path.join(report, "input.txt"), "w", encoding="utf-8") as f:
            f.write("# Project Zero problem report: the controllers' input of presented frames 3000 .. 9999 (one\n"
                    "0 !boot-logo-hold=40\n# the state at the window's start\n3000 A\n5390 A stick 10 0\n"
                    "5401 A stick 20 0\n6000 A R\n8999 A\n9020\n9030 B\n")
        template = os.path.join(tmp, "t.txt")
        with open(template, "w", encoding="utf-8") as f:
            f.write("# header\n# frame  buttons\n100 A\n110\n#@drive 6000\nF+0 !wait-finish\nF+60 !end\n")
        races = read_log(os.path.join(report, "session.log"))
        if [r.frame for r in races] != [1446, 5261, 5400] or races[1].end_frame != 5400 or \
                races[2].finish_frame != 9000 or races[2].result_frame != 9050:
            failures.append("session log: %s" % [(r.frame, r.end_frame, r.finish_frame) for r in races])
        if races[2].enemy_draws()[0] != 0 or races[2].slider is not None:
            failures.append("time attack: draws %s, slider %s" % (races[2].enemy_draws(), races[2].slider))
        out = os.path.join(tmp, "s.txt")
        race_input = os.path.join(tmp, "s.race.txt")
        ns = argparse.Namespace(report=report, template=template, out=out, race_input=race_input, race=None,
                                cut="finish", name=None, enemy_draws=None)
        if run_make(ns) != 0:
            failures.append("make failed")
        else:
            text = open(out, encoding="utf-8").read().splitlines()
            want = ["# header", "# The drive of race 3", "# The report has no balance slider",
                    "# The report has no analog trigger travel", "# expect: race: P1 finished: Blue Falcon (machine 6), "
                    "place 1 of 1, finish time 0'58\"500 (laps 0'20\"000 0'19\"000 0'19\"500, best lap 2;",
                    "# expect: computer drivers 0x00000020, effects", "# frame  buttons",
                    "100 A", "110", "6000 !wait-countdown A stick 10 0", "6001 A stick 20 0", "6600 A R",
                    "9599 A", "9600", "9600 !wait-finish", "9660 !end"]
            if len(text) != len(want) or any(not g.startswith(w) for g, w in zip(text, want)):
                failures.append("script:\n%s" % "\n".join(text))
            pins = open(race_input, encoding="utf-8").read()
            for need in ("0 pin rand_seed 0x00000010", "0 pin enemy_rand_seed 0x00000020",
                         "0 set enemy_rand_seed 0x00000020", "0 set effect_rand_seed 0x00000030",
                         "0 set frame_counter 5389"):
                if need not in pins:
                    failures.append("race input lacks %s" % need)
        replay = os.path.join(tmp, "out.txt")
        with open(replay, "w", encoding="utf-8") as f:
            f.write("race: P1 finished: Blue Falcon (machine 6), place 1 of 1, finish time 0'58\"500 (laps 0'20\"000 "
                    "0'19\"000 0'19\"500, best lap 2; 3650 frames after the start)\n")
        template2 = os.path.join(tmp, "t2.txt")
        with open(template2, "w", encoding="utf-8") as f:
            f.write("# frame  buttons\n#@drive 6000\nF+0 !wait-finish\n#@drive F+1000\nF+0 !wait-finish\nF+60 !end\n")
        out2 = os.path.join(tmp, "s2.txt")
        ns2 = argparse.Namespace(report=report, template=template2, out=out2, race_input=race_input, race=None,
                                 cut="finish", name=None, enemy_draws=None)
        if run_make(ns2) != 0:
            failures.append("make with two markers failed")
        else:
            text = [line for line in open(out2, encoding="utf-8").read().splitlines() if not line.startswith("#")]
            want = ["6000 !wait-countdown A stick 10 0", "6001 A stick 20 0", "6600 A R", "9599 A", "9600",
                    "9600 !wait-finish", "10600 !wait-countdown A stick 10 0", "10601 A stick 20 0", "11200 A R",
                    "14199 A", "14200", "14200 !wait-finish", "14260 !end"]
            if text != want:
                failures.append("script with two markers:\n%s" % "\n".join(text))
        with open(template2, "w", encoding="utf-8") as f:
            f.write("# frame  buttons\n#@drive F+10\n")
        if run_make(ns2) != 2:
            failures.append("a first marker relative to nothing was accepted")
        if run_check(argparse.Namespace(report=report, out_txt=replay, race=None)) != 0:
            failures.append("check of the same finish failed")
        with open(replay, "w", encoding="utf-8") as f:
            f.write("race: P1 finished: Blue Falcon (machine 6), place 1 of 1, finish time 0'58\"501 (laps 0'20\"000 "
                    "0'19\"000 0'19\"501, best lap 2; 3650 frames after the start)\n")
        if run_check(argparse.Namespace(report=report, out_txt=replay, race=None)) != 1:
            failures.append("check of a different finish passed")
        try:
            pick_race(races, (6000, 9999), None)
            failures.append("a countdown before the window was accepted")
        except ValueError:
            pass
        # the LCG: back and forward again, and the steps between two seeds
        if lcg_forward(lcg_back(0x7cdc65b1, 6), 6) != 0x7cdc65b1 or lcg_forward(0x9abcdef0, 1) != 0xcbf83c69 or \
                lcg_steps(0x9abcdef0, 0xd9d783fa) != 6 or lcg_back(0x7cdc65b1, 6) != 0x90e0321f:
            failures.append("LCG: back %08x, steps %s" % (lcg_back(0x7cdc65b1, 6), lcg_steps(0x9abcdef0, 0xd9d783fa)))
        # a story report: a failed try, Retry, the mission cleared without crossing the goal (no finish line), then
        # the movie
        story = os.path.join(tmp, "report-20261111-000001")
        os.makedirs(story)
        with open(os.path.join(story, "session.log"), "w", encoding="utf-8") as f:
            f.write("Project Zero x - session log\ntime         frame   | text\n"
                    "10:00:00.000    3000 | race: start: Story (kind 5), course 41 \"---\", ? class, 1 laps, 1 "
                    "player(s), 1 machines\n"
                    "10:00:00.000    3100 | race: countdown: presented frame 3100 (the input script's numbering), "
                    "frame counter 3090, seeds game 0x00000001, computer drivers 0x00000002, effects 0x00000003\n"
                    "10:00:01.000    5000 | race: state SMD_GAME_FAIL_RESULT (was SMD_GAME_RACE)\n"
                    "10:00:02.000    5600 | race: countdown: presented frame 5600 (the input script's numbering), "
                    "frame counter 5590, seeds game 0x00000004, computer drivers 0x00000005, effects 0x00000006\n"
                    "10:00:03.000    8000 | race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)\n"
                    "10:00:04.000    8400 | race: end (5400 frames after its start)\n"
                    "10:00:05.000    9900 | scene: MD_MOVIE / - (was MD_GAME / -)\n")
        with open(os.path.join(story, "input.txt"), "w", encoding="utf-8") as f:
            f.write("# Project Zero problem report: the controllers' input of presented frames 2000 .. 9990 (one\n"
                    "2000 A\n5650 A stick 30 0\n7990 A\n8100\n")
        sraces = read_log(os.path.join(story, "session.log"))
        chosen = pick_race(sraces, (2000, 9990), None)
        if chosen.index != 2 or chosen.result_state != "SMD_GAME_RACE_RESULT" or chosen.result_frame != 8000 or \
                sraces[0].result_state != "SMD_GAME_FAIL_RESULT" or not chosen.good() or sraces[0].good():
            failures.append("story races: %s" % [(r.index, r.result_state, r.result_frame) for r in sraces])
        out3 = os.path.join(tmp, "s3.txt")
        ns3 = argparse.Namespace(report=story, template=template, out=out3, race_input=race_input, race=None,
                                 cut="finish", name=None, enemy_draws=None)
        if run_make(ns3) != 0:
            failures.append("make of a story report failed")
        else:
            text = open(out3, encoding="utf-8").read().splitlines()
            for need in ("# expect: race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)",
                         "6000 !wait-countdown A", "6050 A stick 30 0", "8390 A", "8400", "8400 !wait-finish"):
                if need not in text:
                    failures.append("story script lacks \"%s\":\n%s" % (need, "\n".join(text)))
        with open(replay, "w", encoding="utf-8") as f:
            f.write("race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)\n")
        if run_check(argparse.Namespace(report=story, out_txt=replay, race=None)) != 0:
            failures.append("check of a story mission cleared failed")
        with open(replay, "w", encoding="utf-8") as f:
            f.write("race: state SMD_GAME_FAIL_RESULT (was SMD_GAME_RACE)\n")
        if run_check(argparse.Namespace(report=story, out_txt=replay, race=None)) != 1:
            failures.append("check of a story mission failed in the replay passed")
        # a story report of a 0.8.0 drive build: chapter 2 (one rival, 1 draw before the countdown), a try that
        # finished but FAILED the mission (finish line + FAIL_RESULT), then a cleared one; the balance slider and the
        # analog triggers in the report
        story2 = os.path.join(tmp, "report-20261111-000002")
        os.makedirs(story2)
        with open(os.path.join(story2, "session.log"), "w", encoding="utf-8") as f:
            f.write("Project Zero x - session log\ntime         frame   | text\n"
                    "10:00:00.000    3000 | race: start: Story (kind 5), course 38 \"---\", ? class, 1 laps, 1 "
                    "player(s), 2 machines\n"
                    "10:00:00.000    3100 | race: countdown: presented frame 3100 (the input script's numbering), "
                    "frame counter 3090, seeds game 0x00000001, computer drivers 0x00000002, effects 0x00000003\n"
                    "10:00:00.000    3100 | race: balance slider: P1 30\n"
                    "10:00:01.000    4900 | race: P1 finished: Blue Falcon (machine 6), place 2 of 2, finish time "
                    "0'30\"000 (laps 0'30\"000, best lap 1; 1700 frames after the start)\n"
                    "10:00:01.000    5000 | race: state SMD_GAME_FAIL_RESULT (was SMD_GAME_RACE)\n"
                    "10:00:02.000    5600 | race: countdown: presented frame 5600 (the input script's numbering), "
                    "frame counter 5590, seeds game 0x00000004, computer drivers 0x7cdc65b1, effects 0x00000006\n"
                    "10:00:02.000    5600 | race: balance slider: P1 30\n"
                    "10:00:03.000    7900 | race: P1 finished: Blue Falcon (machine 6), place 1 of 2, finish time "
                    "0'29\"000 (laps 0'29\"000, best lap 1; 1650 frames after the start)\n"
                    "10:00:03.000    8000 | race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)\n"
                    "10:00:04.000    8400 | race: end (5400 frames after its start)\n")
        with open(os.path.join(story2, "input.txt"), "w", encoding="utf-8") as f:
            f.write("# Project Zero problem report: the controllers' input of presented frames 2000 .. 9990 (one\n"
                    "# The analog L and R triggers: \"trig L R\" (0..255) where they are not what the buttons say\n"
                    "2000 A\n5650 A stick 30 0 trig 120 0\n5652 A L stick 30 0\n7990 A\n8100\n")
        s2races = read_log(os.path.join(story2, "session.log"))
        if [r.good() for r in s2races] != [False, True] or s2races[0].finish is None or \
                s2races[1].slider != {1: 30} or s2races[1].enemy_draws()[0] != 1 or \
                "MISSION FAILED" not in s2races[0].outcome():
            failures.append("story with a finish line: %s" % [(r.index, r.good(), r.slider, r.outcome())
                                                              for r in s2races])
        template3 = os.path.join(tmp, "t3.txt")
        with open(template3, "w", encoding="utf-8") as f:
            f.write("# header\n# frame  buttons\n100 A\n110\n#@balance 2300\n#@drive 6000\nC+0 !wait-scene=x\n")
        out4 = os.path.join(tmp, "s4.txt")
        race_input4 = os.path.join(tmp, "s4.race.txt")
        ns4 = argparse.Namespace(report=story2, template=template3, out=out4, race_input=race_input4, race=None,
                                 cut="finish", name=None, enemy_draws=None)
        if run_make(ns4) != 0:
            failures.append("make of a 0.8.0 story report failed")
        else:
            text = open(out4, encoding="utf-8").read().splitlines()
            for need in ("# expect: race: P1 finished: Blue Falcon (machine 6), place 1 of 2, finish time 0'29\"000 "
                         "(laps 0'29\"000, best lap 1;", "# expect: race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)",
                         "# expect: computer drivers 0x7cdc65b1, effects",
                         "# expect-regex: race: balance slider: P1 30[^0-9]",
                         "2300 !balance=30", "6050 A stick 30 0 trig 120 0", "6052 A L stick 30 0"):
                if need not in text:
                    failures.append("0.8.0 story script lacks \"%s\":\n%s" % (need, "\n".join(text)))
            if any(line.startswith("# The report has") for line in text):
                failures.append("a 0.8.0 report said to lack something:\n%s" % "\n".join(text))
            pins = open(race_input4, encoding="utf-8").read()
            for need in ("0 pin enemy_rand_seed 0x%08x" % lcg_back(0x7cdc65b1, 1), "0 set enemy_rand_seed 0x7cdc65b1"):
                if need not in pins:
                    failures.append("story race input lacks %s:\n%s" % (need, pins))
        # the balance expect line takes the number whole: P1 30 / P1 5 not for a replay's P1 300 / P1 50 (the CMake
        # regular expression of run_scenario.cmake reads this pattern as Python's re does)
        for value, right, wrong in ((30, "P1 30\n", "P1 300\n"), (5, "P1 5\n", "P1 50\n"),
                                    (5, "P1 5, P2 50\n", "P1 55, P2 5\n")):
            pattern = (BALANCE_EXPECT % value)[len("# expect-regex: "):]
            if not re.search(pattern, "race: balance slider: " + right) or \
                    re.search(pattern, "race: balance slider: " + wrong):
                failures.append("the balance expect line %r against %r / %r" % (pattern, right, wrong))
        # check: the finish line alone is not enough for a story race (the replay finished but failed the mission)
        with open(replay, "w", encoding="utf-8") as f:
            f.write("race: countdown: presented frame 6000 (the input script's numbering), frame counter 1, seeds game "
                    "0x00000009, computer drivers 0x7cdc65b1, effects 0x00000009\n"
                    "race: P1 finished: Blue Falcon (machine 6), place 1 of 2, finish time 0'29\"000 (laps 0'29\"000, "
                    "best lap 1; 1600 frames after the start)\nrace: state SMD_GAME_FAIL_RESULT (was SMD_GAME_RACE)\n")
        if run_check(argparse.Namespace(report=story2, out_txt=replay, race=None)) != 1:
            failures.append("check of a story replay that finished but failed the mission passed")
        with open(replay, "a", encoding="utf-8") as f:
            f.write("race: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)\n")
        if run_check(argparse.Namespace(report=story2, out_txt=replay, race=None)) != 0:
            failures.append("check of a story replay cleared with the same finish failed")
        # the same finish and result, but the countdown showed another computer-drivers seed: the generated test
        # fails on its countdown expect line, so check fails too
        with open(replay, "w", encoding="utf-8") as f:
            f.write("race: countdown: presented frame 6000 (the input script's numbering), frame counter 1, seeds game "
                    "0x00000009, computer drivers 0x%08x, effects 0x00000009\n"
                    "race: P1 finished: Blue Falcon (machine 6), place 1 of 2, finish time 0'29\"000 (laps 0'29\"000, "
                    "best lap 1; 1600 frames after the start)\nrace: state SMD_GAME_RACE_RESULT (was SMD_GAME_RACE)\n"
                    % lcg_forward(0x7cdc65b1, 5))
        if run_check(argparse.Namespace(report=story2, out_txt=replay, race=None)) != 1:
            failures.append("check of a replay with the same finish but another countdown seed passed")
        # check names the draws when the replay's countdown shows another computer-drivers seed
        if "6 MORE" not in (countdown_note(s2races[1], "race: countdown: presented frame 1 (the input script's "
                                           "numbering), frame counter 1, seeds game 0x00000001, computer drivers "
                                           "0x%08x, effects 0x00000001\n" % lcg_forward(0x7cdc65b1, 6)) or ""):
            failures.append("check does not name 6 more draws")
        if "2 FEWER" not in (countdown_note(s2races[1], "race: countdown: presented frame 1 (the input script's "
                                            "numbering), frame counter 1, seeds game 0x00000001, computer drivers "
                                            "0x%08x, effects 0x00000001\n" % lcg_back(0x7cdc65b1, 2)) or ""):
            failures.append("check does not name 2 fewer draws")
        # --enemy-draws overrides the table
        ns4.enemy_draws = 5
        if run_make(ns4) != 0 or "0 pin enemy_rand_seed 0x%08x" % lcg_back(0x7cdc65b1, 5) not in open(
                race_input4, encoding="utf-8").read():
            failures.append("--enemy-draws 5 was not used")
    for failure in failures:
        print("report_drive: SELF-TEST FAILED: " + failure)
    print("report_drive: self-test %s" % ("failed" if failures else "ok"))
    return 1 if failures else 0


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    p = sub.add_parser("info")
    p.add_argument("report")
    p = sub.add_parser("make")
    p.add_argument("report")
    p.add_argument("--template", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--race-input", required=True)
    p.add_argument("--race", type=int)
    p.add_argument("--cut", choices=("finish", "result", "end"), default="finish")
    p.add_argument("--name")
    p.add_argument("--enemy-draws", type=int)
    p = sub.add_parser("check")
    p.add_argument("report")
    p.add_argument("out_txt")
    p.add_argument("--race", type=int)
    sub.add_parser("self-test")
    args = parser.parse_args(argv)
    try:
        return {"info": run_info, "make": run_make, "check": run_check, "self-test": run_self_test}[args.mode](args)
    except (OSError, ValueError) as e:
        print("report_drive: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
