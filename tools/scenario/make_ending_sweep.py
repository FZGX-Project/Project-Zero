#!/usr/bin/env python3
"""Writes the interview and ending scenarios of 0.8.0 (docs/STATUS.md "Checklist (phase 6)" IV-02 and EN-01).

  make_ending_sweep.py sweep [--out DIR] [--only ID,ID,...]
      tests/scenarios/sweep/gp_ending_<NN>_<name>.txt for the 41 machines (NN the machine id): a Master-class Grand
      Prix (the Ruby cup, or the AX cup for the machines that ask the AX cup's Master questions) won with the machine,
      the winner ceremony, the interview with ONE question, the champion's ending movie with the staff roll's six
      photos, the title. The question asked is chosen by the plan below (one per win, the question index rotated over
      the machines, so that every question id 10-16 is asked: the common table's Master rows completely, the Ruby
      cup's 13-16 and the AX cup's 10-13 (interview.c s_questions); one question of each own table's Ruby Master row
      (pilot 3: 12, pilot 5: 13, pilot 29: 14, pilot 32: 12; interview.c's tables of pilots 3, 5, 29 and 32); the own
      tables' AX Master rows are not asked - they are the common row except pilot 3's {10, 11, 12, -1}).
  make_ending_sweep.py movies [--out DIR]
      tests/scenarios/ending_movies_1.txt .. _4.txt: every pilot's ending movie (41) from PILOT PROFILES, about ten a
      script (numbers 00-10, 11-20, 21-30, 40 down to 31).
  make_ending_sweep.py table
      prints the sweep plan: machine, name, pilot table, cup, question index, question, ending movie.
  make_ending_sweep.py check
      the scripts in tests/scenarios (ending_movies_*.txt, sweep/gp_ending_*.txt) are exactly what this program writes
      now, and no other gp_ending_*.txt is there ("make_ending_sweep: check ok", exit 0; ctest ending_sweep_scripts).

The machine select's cursor path (the machine map of sel.c s_car_map_full, the cursor starting on Blue Falcon) and the
list of PILOT PROFILES (profile.c profile_menu_init: Dark Schneider's pilot first, then 0..29, 31..40; the cursor
starting on No. 07) were checked with runs (docs/STATUS.md). Regenerating the scripts gives the template's expected
frames again: the "!wait-..." lines keep each run in step with the game whatever the machine (src/app/input_script.h).
The PILOT PROFILES scripts expect each wait at the frame the game reaches it (MOVIE_FRAMES: each ending movie's length
in the movie mode, measured), so their runs print every wait at +0; the sweep's scripts keep the template's frames.
"""
import argparse
import sys
import textwrap
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]

# machine ids 0..40 (archive.c / the session log's names)
MACHINE_NAMES = (
    "Red Gazelle", "White Cat", "Golden Fox", "Iron Tiger", "Fire Stingray", "Wild Goose", "Blue Falcon",
    "Deep Claw", "Great Star", "Little Wyvern", "Mad Wolf", "Super Piranha", "Death Anchor", "Astro Robin",
    "Big Fang", "Sonic Phantom", "Green Panther", "Hyper Speeder", "Space Angler", "King Meteor", "Queen Meteor",
    "Twin Noritta", "Night Thunder", "Wild Boar", "Blood Hawk", "Wonder Wasp", "Mighty Typhoon", "Mighty Hurricane",
    "Crazy Bear", "Black Bull", "Dark Schneider", "Fat Shark", "Cosmic Dolphin", "Pink Spider", "Magic Seagull",
    "Silver Rat", "Spark Moon", "Bunny Flash", "Groovy Taxi", "Rolling Turtle", "Rainbow Phoenix")
# _prolog.c g_pilot_codes: movie/ending/<code>.sfd by movie number
PILOT_CODES = ("DBN", "MTG", "JSM", "DSW", "BAB", "SGR", "PCO", "CFL", "OCT", "EAD", "JMC", "BLY", "KAL", "ZDA",
               "JLV", "BRX", "SKL", "AGS", "BST", "LEO", "SAR", "MAR", "GaS", "SNE", "MCH", "BFL", "JTK", "DRQ",
               "RBS", "DCL", "BSD", "DGE", "DBY", "DSG", "SPD", "DGR", "PRI", "LIL", "PJ", "QQQ", "PEX")
MOVIE_PILOT_FIRST = 30  # interview.c / profile.c: machine (pilot) 30's movie and profile number is 00

# sel.c s_car_map_full: 6 rows x 19 columns (machine ids; 41..48 the garage slots, 54..57 special cells)
CAR_MAP = (
    (-1, -1, -1, -1, 41, 31, 32, 6, 2, 5, 4, 1, 33, 34, 45, -1, -1, -1, -1),
    (-1, -1, -1, -1, 42, 3, 7, 8, 9, 0, 10, 11, 12, 13, 46, -1, -1, -1, -1),
    (-1, -1, -1, -1, 43, 14, 15, 16, 17, 18, 19, 20, 21, 22, 47, -1, -1, -1, -1),
    (-1, -1, -1, -1, 44, 35, 36, 23, 24, 25, 26, 27, 37, 38, 48, -1, -1, -1, -1),
    (-1, -1, -1, -1, -1, 54, 55, 39, 28, 29, 30, 40, 56, 57, -1, -1, -1, -1, -1),
    (-1,) * 19,
)
CURSOR_START = 6  # sel.c s_default_machines[0]: Blue Falcon

# interview.c question tables (identical to the original's .data 0x62D38.. of fze.interview.rel): [cup][class][i],
# cups Ruby .. AX, classes Novice .. Master, -1 none. Only the Master rows (class 3) matter here.
MASTER_ROWS = {
    "default": ((13, 14, 15, 16), (13, 14, 15, 16), (13, 14, 15, 16), (13, 14, 15, 16), (10, 11, 12, 13)),
    5: ((13, 14, 15, 16), (13, 14, 15, 16), (13, 14, 15, 16), (13, 14, 15, 16), (10, 11, 12, 13)),
    3: ((12, 14, 15, 16), (12, 14, 15, 16), (12, 14, 15, 16), (12, 14, 15, 16), (10, 11, 12, -1)),
    29: ((13, 14, 15, 16), (13, 14, 15, 16), (13, 14, 15, 16), (13, 14, 15, 16), (10, 11, 12, 13)),
    32: ((12, 13, 15, 16), (12, 13, 15, 16), (12, 13, 15, 16), (12, 13, 15, 16), (10, 11, 12, 13)),
}
CUP_RUBY = 0
CUP_AX = 4
# the machines that win the AX cup (its Master row 10, 11, 12, 13), with the question index each asks
AX_PLAN = {31: 0, 33: 1, 35: 2, 38: 3}
# the pilots with their own question table win the Ruby cup and ask one question of their Ruby Master row (pilot 3:
# 12 and pilot 32: 12, which the default row does not have; pilot 5: 13 and pilot 29: 14, whose rows are the default's)
OWN_TABLE_PLAN = {3: 0, 5: 0, 29: 1, 32: 0}


def movie_number(machine):
    if machine == MOVIE_PILOT_FIRST:
        return 0
    return machine + 1 if machine < MOVIE_PILOT_FIRST else machine


def movie_code(machine):
    return PILOT_CODES[movie_number(machine)]


def slug(machine):
    return "%02d_%s" % (machine, MACHINE_NAMES[machine].lower().replace(" ", "_"))


def grid_pos(machine):
    for r, row in enumerate(CAR_MAP):
        if machine in row:
            return r, row.index(machine)
    raise KeyError(machine)


def cursor_presses(machine):
    """The presses from Blue Falcon to `machine`: DOWN to its row (column 7 holds a machine in rows 0-4), then LEFT or
    RIGHT along the row (rows 0-3: columns 5-13 all machines; row 4: columns 7-11)."""
    r0, c0 = grid_pos(CURSOR_START)
    r, c = grid_pos(machine)
    presses = ["DOWN"] * (r - r0)
    presses += ["RIGHT"] * (c - c0) if c >= c0 else ["LEFT"] * (c0 - c)
    return presses


def table_kind(machine):
    return machine if machine in (3, 5, 29, 32) else "default"


def sweep_plan():
    """(machine, cup, question index, question) per machine: the AX machines of AX_PLAN on the AX cup, the pilots
    with their own table as OWN_TABLE_PLAN, the others on the Ruby cup with the index rotated 0, 1, 2, 3, 0, ..."""
    plan = []
    k = 0
    for m in range(41):
        if m in AX_PLAN:
            cup, q = CUP_AX, AX_PLAN[m]
        elif m in OWN_TABLE_PLAN:
            cup, q = CUP_RUBY, OWN_TABLE_PLAN[m]
        else:
            cup, q = CUP_RUBY, k % 4
            k += 1
        question = MASTER_ROWS[table_kind(m)][cup][q]
        assert question > 0, (m, cup, q)
        plan.append((m, cup, q, question))
    return plan


BOOT = """700 A
710
1000 A
1010
1040 LEFT
1050
1080 A
1090
1150 LEFT
1160
1190 A
1200
1440 A
1450"""


def comment_block(prose, width=118):
    """`prose` as "# " comment lines of at most `width` columns."""
    return ["# " + line for line in textwrap.wrap(prose, width - 2, break_on_hyphens=False)]


class Script:
    def __init__(self):
        self.lines = []

    def add(self, frame, text=""):
        self.lines.append("%d%s" % (frame, (" " + text) if text else ""))

    def comment(self, text):
        self.lines.extend(comment_block(text))

    def press(self, frame, button, hold=10):
        self.add(frame, button)
        self.add(frame + hold)


def sweep_script(machine, cup, q, question):
    name = MACHINE_NAMES[machine]
    code = movie_code(machine)
    cup_name = "AX Cup" if cup == CUP_AX else "Ruby Cup"
    row = MASTER_ROWS[table_kind(machine)][cup]
    presses = cursor_presses(machine)
    words = []
    for p in presses:
        if not words or words[-1][0] != p:
            words.append([p, 0])
        words[-1][1] += 1
    path = ", ".join("%s x%d" % (p, n) for p, n in words) or "none (the cursor starts on it)"
    own = "pilot %d's own question table" % machine if machine in (3, 5, 29, 32) else "the question table s_questions"
    prose = (
        "The interview and the ending of %s (machine %d) after a Master-class Grand Prix won with it (0.8.0 sweep: "
        "docs/STATUS.md \"Checklist (phase 6)\" IV-02; written by tools/scenario/make_ending_sweep.py, do not edit by "
        "hand; ctest scenario_gp_ending_%s, label sweep, only with FZGX_SWEEP_TESTS=ON). boot_to_title.txt, then title "
        "-> START -> mode select, where \"!unlock-all\" opens every machine, the Master class, the Diamond cup and the "
        "AX courses (so the AX cup) -> GRAND PRIX -> DOWN x3: MASTER -> the %s -> machine select: %s -> %s. "
        "How player 1 wins: \"!autopilot\" (the computer drives his machine at the class's level), "
        "\"!pilot-resume\" (the pilot steers him over the line, then gives controller 1 back), \"!rivals-weak=1\" "
        "(the rivals have at most 1 energy and drop out at the first hit; the ranking, the points and the rewards stay "
        "the game's own); A pulsed 20 frames of every 300 through the menus until the winner ceremony. From the "
        "ceremony on A is not pressed (gp_ending_captures.txt): the ceremony ends by itself, the interview's question "
        "menu waits for its question: question index %d of the %s Master row of %s %s = question %d "
        "(interview.c interview_question; %s, about 1800 frames into the interview). "
        "ONE question per interview (interview.c: A sets the interview flag, state 6 -> 7 -> the closing): the game "
        "marks it in the progress (bit %d of pilot %d's interview word, \"!interviews\"). Then the reporter's comment "
        "on the answer stores the sixth photo, the Master path plays the champion's picture BMP%02d and ending movie "
        "movie/ending/%s.sfd (only START skips it, interview.c), the staff roll with the six photos on CAP01..CAP06 "
        "(\"!captures\"), the notices, the title. A is pulsed again after the movie mode (the notices). "
        "Checks: POST_CHECK tests/scenarios/check_rewards.py check --won (the cup's courses and class at every race "
        "start, the points, the rewards from the progress before the cup, the ending movie of the machine played to "
        "its end), the ceremony, the interview, the question's bit, the six photos, the movie, the title, the end." % (
            name, machine, slug(machine), cup_name, path, name, q, cup_name, own, tuple(row), question,
            ("DOWN x%d, then A once the menu waits" % q) if q else "A once the menu waits, on its first question",
            question - 1, machine, movie_number(machine), code))
    head = comment_block(prose) + [
        "# expect: script: scene=MD_WINNING",
        "# expect: script: scene=SMD_INT_INTERVIEW",
        "# expect: interviews before: " + " ".join(["0000"] * 41),
        "# expect: interviews end: " + " ".join(
            "%04x" % ((1 << (question - 1)) if i == machine else 0) for i in range(41)),
        "# expect: captures: count 6",
        "# expect-regex: Sofdec: movie movie/ending/%s\\.sfd started" % code,
        "# expect: script: scene=MD_TITLE",
        "# expect-not: race: state SMD_GAME_OVER",
        "# expect: script: end",
        "# frame  buttons",
    ]
    s = Script()
    s.lines.extend(BOOT.splitlines())
    s.comment("title -> mode select (cursor on GRAND PRIX): everything unlocked, the progress and the interview words")
    s.press(2100, "START")
    s.add(2300, "!unlock-all !unlocks=before !interviews=before")
    s.comment("GRAND PRIX -> the class popup (cursor on NOVICE): DOWN x3: MASTER -> the cup (cursor on RUBY CUP)%s" % (
        ": RIGHT x4: AX CUP" if cup == CUP_AX else ""))
    s.press(2400, "A")
    for f in (2450, 2490, 2530):
        s.press(f, "DOWN")
    s.press(2650, "A")
    if cup == CUP_AX:
        for f in (2900, 2940, 2980, 3020):
            s.press(f, "RIGHT")
        s.press(3050, "A")
    else:
        s.press(2900, "A")
    s.comment("machine select (cursor on Blue Falcon): %s -> %s; then the computer drives player 1, the pilot steers "
              "him over the line, the rivals have at most 1 energy -> cup intro -> course screen -> machine settings"
              % (path, name))
    f = 3260
    for p in presses:
        s.press(f, p)
        f += 40
    s.press(3600, "A")
    s.add(3610, "!autopilot !pilot-resume !rivals-weak=1")
    s.press(4320, "A")
    s.comment("A pressed 20 frames out of every 300 until the cup is won (ignored in the races, given back by "
              "\"!pilot-resume\" after each)")
    s.add(5020, "A:20/300")
    ax = cup == CUP_AX
    win = 72253 if ax else 55753
    s.comment("the cup won: the winner ceremony (expected at frame %d); from here on no A; the cup results" % win)
    s.add(win, "!wait-scene=MD_WINNING")
    s.add(win + 1)  # (the A pulses end: a line of commands only would keep them)
    s.add(win + 1, "!results=end")
    interview = win + 5163
    s.comment("the interview (expected at frame %d): the question menu waits from about 1310 frames on: %s" % (
        interview, ("DOWN x%d, then A" % q) if q else "A on its first question"))
    s.add(interview, "!wait-scene=SMD_INT_INTERVIEW")
    for i in range(q):
        s.press(interview + 1600 + 40 * i, "DOWN")
    s.press(interview + 1800, "A")
    capture = interview + 2397
    s.comment("the reporter's comment on the answer: the sixth photo (expected at frame %d)" % capture)
    s.add(capture, "!wait-capture=6")
    movie = interview + 3613
    s.comment("the movie mode (expected at frame %d): the champion's picture, the ending movie, the staff roll with "
              "CAP01..CAP06; the photos as the staff roll draws them" % movie)
    s.add(movie, "!wait-scene=MD_MOVIE !captures")
    menu = movie + 10728
    s.comment("the movie mode's end (expected at frame %d): the interview module's notices (A pulsed) and the "
              "title" % menu)
    s.add(menu, "!wait-scene=SMD_INT_MENU")
    s.add(menu + 100, "A:20/300")
    title = menu + 510
    s.add(title, "!wait-scene=MD_TITLE")
    s.add(title + 1)
    s.add(title + 1, "!unlocks=end !interviews=end !progress=end")
    s.add(title + 20, "!end")
    return "\n".join(head + s.lines) + "\n", title + 20


# ---- the ending movies in PILOT PROFILES ----------------------------------------------------------------------------

MOVIE_GROUPS = (list(range(0, 11)), list(range(11, 21)), list(range(21, 31)), list(range(40, 30, -1)))
PROFILE_START = 7  # the list's cursor starts on No. 07 (profile.c PROFILE_PILOT_DEFAULT: Captain Falcon)
PROFILE_COUNT = 41
# Frames from the movie mode's start (the wait for MD_MOVIE) to the pilot's page again (the wait for
# SMD_DRIVER_PROFILE): the picture, the movie and the fades; measured from the scripts' runs (the first value they
# printed for each movie), so that every wait of the scripts is expected at the frame the game reaches it.
MOVIE_FRAMES = {
    "DBN": 2424, "MTG": 2425, "JSM": 2422, "DSW": 2124, "BAB": 2424, "SGR": 2425, "PCO": 2424, "CFL": 2274,
    "OCT": 2425, "EAD": 2425, "JMC": 2404, "BLY": 2485, "KAL": 2425, "ZDA": 2424, "JLV": 2425, "BRX": 2425,
    "SKL": 2285, "AGS": 2185, "BST": 2424, "LEO": 2425, "SAR": 2424, "MAR": 2420, "GaS": 2263, "SNE": 2425,
    "MCH": 2425, "BFL": 2109, "JTK": 2412, "DRQ": 2424, "RBS": 2150, "DCL": 2424, "BSD": 2425, "PEX": 2424,
    "QQQ": 2424, "PJ": 2405, "LIL": 2190, "PRI": 2444, "DGR": 2139, "SPD": 2425, "DSG": 2425, "DBY": 2425,
    "DGE": 2136,
}


def profile_presses(frm, to):
    """LEFT / RIGHT presses on the character list (it wraps around) from number `frm` to number `to`: the shorter
    way."""
    right = (to - frm) % PROFILE_COUNT
    left = (frm - to) % PROFILE_COUNT
    return ["RIGHT"] * right if right <= left else ["LEFT"] * left


def pilot_of_number(n):
    """The pilot (machine id) whose profile / movie number is n."""
    if n == 0:
        return MOVIE_PILOT_FIRST
    return n - 1 if n <= MOVIE_PILOT_FIRST else n


def movies_script(index, numbers):
    codes = [PILOT_CODES[n] for n in numbers]
    prose = (
        "Every pilot's ending movie, part %d of 4: the pilots No. %02d to %02d of PILOT PROFILES (0.8.0: "
        "docs/STATUS.md \"Checklist (phase 6)\" EN-01; written by tools/scenario/make_ending_sweep.py movies; ctest "
        "scenario_ending_movies_%d, long, A/V sync). boot_to_title.txt, then title -> START -> mode select, where "
        "\"!unlock-all\" unlocks every pilot and every pilot's ending movie (normally a Master-class Grand Prix won "
        "with the pilot) -> DOWN DOWN RIGHT RIGHT: PILOT PROFILES -> the character list (Dark Schneider's pilot first "
        "as No. 00, the cursor on No. 07; it wraps around) -> for each pilot: LEFT / RIGHT to him -> A: his page -> Y: "
        "the profile module starts the movie mode with his picture BMPnn (5 s) and movie/ending/<code>.sfd (the movie "
        "skips only on B, which is not pressed) -> back on his page -> B: the character list. At the end B: mode "
        "select. The movies, in this order: %s. Run with --null-audio --movie-sync: every movie's picture must follow "
        "its sound at the speaker (docs/AUDIO.md \"Checking movie A/V sync\"). POST_CHECK "
        "tests/scenarios/check_endings.py movies --sync: each movie started once, in this order, and played to its "
        "end (the movie mode stops the player itself at the last frame: \"stopped at frame N-1 of N\"), no other "
        "movie, and each movie in sync (run_scenario.cmake MOVIE_SYNC's rules and the sound's speed; %s)." % (
            index, numbers[0], numbers[-1], index, ", ".join("No. %02d %s" % (n, PILOT_CODES[n]) for n in numbers),
            "MAR.sfd is the disc's only ending movie at 30.00 fps: its offset sweeps over the frame on the 59.94 Hz "
            "pictures by design, so its drift is not judged and this part runs without MOVIE_SYNC, "
            "tests/cmake/v080_endings.cmake" if any(PILOT_CODES[n] == "MAR" for n in numbers) else
            "the ctest runs MOVIE_SYNC as well"))
    head = comment_block(prose)
    for code in codes:
        head.append("# expect-regex: Sofdec: movie movie/ending/%s\\.sfd started" % code)
    head += ["# expect: script: scene=SMD_SEL_MODE", "# expect: script: end", "# frame  buttons"]
    s = Script()
    s.lines.extend(BOOT.splitlines())
    s.comment("title -> mode select (cursor on GRAND PRIX); everything unlocked; DOWN DOWN RIGHT RIGHT: PILOT PROFILES")
    s.press(2100, "START")
    s.add(2300, "!unlock-all")
    for f, b in ((2400, "DOWN"), (2440, "DOWN"), (2480, "RIGHT"), (2520, "RIGHT"), (2600, "A")):
        s.press(f, b)
    # the expected frames of the waits are where the game reaches them (the character list 63 frames after the A,
    # a page 18 frames after its A, the movie mode 20 frames after the Y, the list 18 frames after the B)
    f = 2663
    s.add(f, "!wait-scene=SMD_PROFILE_MENU")
    cur = PROFILE_START
    for n in numbers:
        f += 200
        presses = profile_presses(cur, n)
        s.comment("No. %02d %s (%s): %s -> A: his page -> Y: the movie" % (
            n, MACHINE_NAMES[pilot_of_number(n)], PILOT_CODES[n],
            ("%s x%d" % (presses[0], len(presses))) if presses else "the cursor is on him"))
        for p in presses:
            s.press(f, p)
            f += 40
        cur = n
        f += 60
        s.press(f, "A")
        f += 18
        s.add(f, "!wait-scene=SMD_DRIVER_PROFILE")
        f += 360
        s.press(f, "Y")
        f += 20
        s.add(f, "!wait-scene=MD_MOVIE")
        f += MOVIE_FRAMES[PILOT_CODES[n]]
        s.comment("after the movie: his page -> B: the character list")
        s.add(f, "!wait-scene=SMD_DRIVER_PROFILE")
        f += 300
        s.press(f, "B")
        f += 18
        s.add(f, "!wait-scene=SMD_PROFILE_MENU")
    s.comment("B: mode select; the end")
    f += 200
    s.press(f, "B")
    f += 20
    s.add(f, "!wait-scene=SMD_SEL_MODE")
    s.add(f + 20, "!end")
    return "\n".join(head + s.lines) + "\n", f + 20


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("mode", choices=("sweep", "movies", "table", "check"))
    ap.add_argument("--out", help="the folder (default tests/scenarios/sweep, tests/scenarios)")
    ap.add_argument("--only", help="machine ids (sweep): ID,ID,...")
    args = ap.parse_args(argv)
    if args.mode == "check":
        scenarios = REPO / "tests" / "scenarios"
        want = {}
        for m, cup, q, question in sweep_plan():
            want[scenarios / "sweep" / ("gp_ending_%s.txt" % slug(m))] = sweep_script(m, cup, q, question)[0]
        for i, numbers in enumerate(MOVIE_GROUPS, 1):
            want[scenarios / ("ending_movies_%d.txt" % i)] = movies_script(i, numbers)[0]
        bad = []
        for path, text in sorted(want.items()):
            try:
                have = path.read_text(encoding="utf-8")
            except OSError:
                have = None
            if have != text:
                bad.append("%s: %s" % (path.relative_to(REPO).as_posix(),
                                       "missing" if have is None else "not what make_ending_sweep.py writes"))
        for path in sorted((scenarios / "sweep").glob("gp_ending_*.txt")):
            if path not in want:
                bad.append("%s: not written by make_ending_sweep.py" % path.relative_to(REPO).as_posix())
        for line in bad:
            print("make_ending_sweep: DIFF " + line)
        if bad:
            print("make_ending_sweep: %d scripts differ (write them again: make_ending_sweep.py sweep / movies)" %
                  len(bad))
            return 1
        print("make_ending_sweep: check ok (%d scripts)" % len(want))
        return 0
    if args.mode == "table":
        for m, cup, q, question in sweep_plan():
            print("%2d %-16s table %-7s %-8s index %d question %2d movie %s" % (
                m, MACHINE_NAMES[m], table_kind(m), "AX Cup" if cup == CUP_AX else "Ruby Cup", q, question,
                movie_code(m)))
        asked = {}
        for m, cup, q, question in sweep_plan():
            asked.setdefault((table_kind(m), cup), set()).add(q)
        for key in sorted(asked, key=str):
            print("table %s cup %d: indexes asked %s" % (key[0], key[1], sorted(asked[key])))
        return 0
    if args.mode == "sweep":
        out = Path(args.out) if args.out else REPO / "tests" / "scenarios" / "sweep"
        only = {int(x) for x in args.only.split(",")} if args.only else None
        for m, cup, q, question in sweep_plan():
            if only is not None and m not in only:
                continue
            text, end = sweep_script(m, cup, q, question)
            path = out / ("gp_ending_%s.txt" % slug(m))
            path.write_text(text, encoding="utf-8", newline="\n")
            print("%s (end %d)" % (path, end))
        return 0
    out = Path(args.out) if args.out else REPO / "tests" / "scenarios"
    for i, numbers in enumerate(MOVIE_GROUPS, 1):
        text, end = movies_script(i, numbers)
        path = out / ("ending_movies_%d.txt" % i)
        path.write_text(text, encoding="utf-8", newline="\n")
        print("%s (end %d)" % (path, end))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
