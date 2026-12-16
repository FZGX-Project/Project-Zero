#!/usr/bin/env python3
"""The rules checker of the mega testing: the Grand Prix (0.7.0), story mode, time attack and pilot points (0.8.0)
(docs/STATUS.md "Unlock conditions" and "Checklist (phase 6)").

A second implementation of what the game does after a Grand Prix, written from the original's code and tables (game.c
game_cup_rewards main_rel 0x2CBAC, game_is_diamond_cup_unlockable 0x4017C, game_is_master_class_unlockable 0x40224,
game_notice_setup / game_event_notice_update 0x2D524 / 0x2DB50, game_store_racer_result 0x2E928, game_race_result_exit
0x3C880, game_calc_total_ranking 0x3F2A0; the tables .rodata 0xDB38 race points, 0xDBE4 tickets, 0xDCD4 spare
machines, 0xDCDC machines, 0xDD2C / 0xDD34 parts; archive.c s_sel_cup_courses), never from a run's output. A
disagreement between this checker and the game is settled against the original's assembly (tools/decomp) before it
is recorded: the checker is fixed when it is wrong, never edited to fit a run (docs/PROBLEMS.md).

Modes (python -I tests/scenarios/check_rewards.py MODE ...):
  check [--won | --not-won | --game-over] [--end-label L] [--results-label L] OUT.txt
      the run's standard output (run_scenario.cmake's OUT/out.txt; POST_CHECK). Reads the progress before the cup
      ("unlocks before:" or "unlocks start:", "!unlocks"), after it ("unlocks end:"), the cup results ("results end:",
      "!results"), the session log's race starts, player 1's finishes, "spares start:" and a GAME OVER. Checks: the
      cup's courses in the original's order and the class of every race start; the spare machines of the class; each
      racer's race points by his placing (0 when disqualified), the totals, the total ranking by points with equal
      totals in race order; and the progress after the cup = the rules applied to the progress before it for player
      1's place and machine (after a GAME OVER: nothing given); since 0.8.0 also every racer's pilot points (placing,
      machines destroyed) in each print at a race's result ("!results=raceN", the pilot-points rules below).
      --won / --not-won / --game-over: how the cup must end.
      --parts-machine (0.8.0): player 1 drives a garage machine built from parts: no interview, no ending movie.
  expect --start "COMMANDS" --class C --cup K [--place P] [--machine M]
      prints the "# expect: unlocks before:" and "# expect: unlocks end:" lines of a scenario that starts from a new
      game data with the development commands COMMANDS ("!cup-cleared=C-K", "!part-available=N",
      "!unlock-master-class", "!unlock-diamond-cup", "!ax-course=N", "!tickets=N") and ends the cup C (novice ..
      master) K (ruby .. ax) in place P (default 1) with machine M (a machine id, for a Master win's ending movie).
  coverage DIR [--require N]
      every out.txt below DIR (a build's tests folder): which Grand Prix course was raced to the finish by player 1 in
      which class (the 25 courses x 4 classes); --require N fails below N pairs.
  self-test
      the checker against the exact progress lines of the six won-cup scripts that were checked against the original
      (tests/scenarios/grand_prix_cup.txt, unlock_gp_*.txt) and unit cases (every ticket bucket, the part rows, the
      ranking's ties, a GAME OVER); since 0.8.0 also the story rules against unlock_story_chapter8.txt's exact lines,
      the staff ghost limits against docs/STATUS.md's table, and the pilot point rules.
0.8.0 (the mega testing part 2; the rules from the decompiled code, compared with the original's assembly by the
tests that use them: story_rewards by the story tests; time_attack_rewards (game_record_time_attack 0x31C3C, its end
0x32018..0x32088; ghost_is_near_staff_time 0xF2338; the notices) and the pilot points (game_calc_pilot_points 0x2E3B4
and its three tables) by the ghost tests, both as the original):
  story-expect --start "COMMANDS" --level L --chapter C [--then L-C ...]
      the exact "# expect: unlocks before:" / "unlocks end:" lines of a story scenario that starts from a new game data
      with COMMANDS ("!story-unlock=D-C", "!story-cleared=D-C", "!part-available=N", "!tickets=N", ...) and clears
      chapter C (1..9) on L (normal, hard, vh), then the --then clears (story_mode.c story_next_init).
  story-check --level L --chapter C [--end-label L] OUT.txt
      the run's progress after the clear against the rules applied to its progress before it.
  staff-table
      every staff ghost's time and the time below which a time attack puts it on sale (ghost_is_near_staff_time).
  ta-check [--end-label L] OUT.txt
      a time attack session's "!unlocks=LABEL" prints, each against the one before it: after a time attack race the
      rules of game_record_time_attack (its course, player 1's finish time, the staff ghost beaten or not: the
      "!ghosts=LABEL" print after the goal, "staff result"), else a visit to the shop (staff ghosts bought for 25
      tickets each, seen / bought flags); the print LABEL L (default end) must come.
  pilot-points [--label L] PATH...
      every "!results" print with pilot points (0.8.0's tail) in the out.txt files below PATH: the points of the
      placing and of the machines destroyed of the race it belongs to (game_calc_pilot_points).
Exit code 0 when everything matches, 1 on a difference (each printed as "check_rewards: DIFF ..."), 2 on bad input.
"""

import argparse
import contextlib
import io
import os
import re
import sys
import tempfile

# ---- the original's tables ------------------------------------------------------------------------------------------

# .rodata 0xDB38: the race points by the placing (outside VS; game_store_racer_result)
RACE_POINTS = (100, 93, 87, 81, 76, 71, 66, 62, 58, 54, 50, 47, 44, 41, 38,
               35, 33, 31, 29, 27, 25, 23, 22, 21, 20, 19, 18, 17, 16, 15)
# .rodata 0xDBE4: tickets by class, cup (0 Ruby .. 4 AX) and player 1's total place bucket
# (1st, 2nd, 3rd, 4th-9th, 10th-19th, 20th-30th)
TICKETS = (
    ((15, 10, 9, 7, 6, 5), (15, 10, 9, 7, 6, 5), (17, 10, 10, 8, 7, 6), (20, 15, 12, 9, 8, 7), (20, 15, 12, 9, 8, 7)),
    ((20, 14, 12, 8, 7, 5), (20, 14, 12, 8, 7, 5), (24, 17, 15, 10, 8, 6), (30, 24, 20, 14, 12, 7),
     (30, 24, 20, 14, 12, 7)),
    ((30, 22, 20, 14, 12, 6), (30, 22, 20, 14, 12, 6), (35, 26, 24, 18, 15, 7), (42, 34, 30, 22, 20, 8),
     (42, 34, 30, 22, 20, 8)),
    ((40, 32, 30, 24, 20, 6), (40, 32, 30, 24, 20, 6), (46, 36, 33, 25, 22, 7), (55, 43, 40, 32, 28, 8),
     (55, 43, 40, 32, 28, 8)),
)
# .rodata 0xDCD4: the spare machines of a Grand Prix by class
SPARES = (5, 4, 3, 1)
# .rodata 0xDCDC: the machine of a Grand Prix by class and cup: (always, only when won); NONE: nothing, PARTS: the
# parts of UNLOCK_PARTS
NONE = "none"
PARTS = "parts"
CUP_UNLOCKS = (
    ((10, 11), (16, 17), (12, 19), (NONE, NONE), (NONE, NONE)),
    ((27, 9), (22, 20), (26, 21), (NONE, NONE), (NONE, NONE)),
    ((NONE, 24), (NONE, 15), (NONE, 29), (NONE, PARTS), (NONE, NONE)),
    ((NONE, NONE), (NONE, NONE), (NONE, NONE), (NONE, NONE), (NONE, NONE)),
)
# .rodata 0xDD2C: the parts of PARTS (Brave Eagle, Wonder Worm, Euros -01)
UNLOCK_PARTS = (0, 25, 50)
# .rodata 0xDD34: the parts of the reward levels 1..5
CUP_PARTS = ((6, 28, 54), (12, 41, 65), (18, 39, 58), (24, 47, 74), (23, 36, 60))
# archive.c s_sel_cup_courses: the courses of cups 1 Ruby .. 5 AX (the AX list's 6th, Sonic Oval 36, is never raced)
CUP_COURSES = {1: (1, 16, 26, 8, 5), 2: (14, 7, 11, 13, 3), 3: (15, 10, 29, 9, 27), 4: (24, 25, 17, 21, 28),
               5: (31, 32, 33, 34, 35)}
CUP_NAMES = {1: "Ruby Cup", 2: "Sapphire Cup", 3: "Emerald Cup", 4: "Diamond Cup", 5: "AX Cup"}
CUP_WORDS = {"ruby": 1, "sapphire": 2, "emerald": 3, "diamond": 4, "ax": 5}
CLASS_NAMES = ("Novice", "Standard", "Expert", "Master")
PILOT_NUM = 41        # MAIN_PILOT_NUM: the machines with an ending movie
# _prolog .data g_pilot_codes: the file names of the ending movies (movie/ending/<code>.sfd) by movie number
PILOT_CODES = ("DBN", "MTG", "JSM", "DSW", "BAB", "SGR", "PCO", "CFL", "OCT", "EAD", "JMC", "BLY", "KAL", "ZDA",
               "JLV", "BRX", "SKL", "AGS", "BST", "LEO", "SAR", "MAR", "GaS", "SNE", "MCH", "BFL", "JTK", "DRQ",
               "RBS", "DCL", "BSD", "DGE", "DBY", "DSG", "SPD", "DGR", "PRI", "LIL", "PJ", "QQQ", "PEX")
MOVIE_PILOT_FIRST = 30  # interview.c INTERVIEW_MOVIE_PILOT_FIRST: machine 30's movie is number 0
TICKETS_MAX = 99999   # PROGRESS_TICKETS_MAX
PLACING_DQ = "DQ"     # GAME_RACER_PLACING_DISQUALIFIED, as "!results" prints it
PLACING_RUNNING = "-"  # GAME_RACER_PLACING_RUNNING

# The progress of a new game data as "!unlocks" prints it (the game's defaults: car.c's pilot flags put pilots 0, 1, 3
# and 7..29 on sale, sel.c's part flags the parts below; the four starting machines 2, 4, 5, 6 are bought, "pilots
# unlocked 0000000000000074" in "!progress"). Only the "expect" mode starts from it; "check" reads the run's own.
NEW_GAME = ("cups 00 00 00 00 diamond 0 master 0 | story unlocked 8000 0000 0000 cleared 0000 0000 0000 available 0000 "
            "new 0000 | movies 00000000000 | staff " + "0" * 60 + " | parts avail 2022202500186200 0000000000000029 | "
            "pilots avail 000000003fffff8b | ax 00000000 ax_avail 00000000 | rewards 00000000 | tickets 0")
# the pilots a new game has bought (not printed by "!unlocks"; progress_is_pilot_available looks at both)
NEW_GAME_PILOTS_UNLOCKED = 0x74

UNLOCKS_RE = re.compile(
    r"cups ([0-9a-f]{2}) ([0-9a-f]{2}) ([0-9a-f]{2}) ([0-9a-f]{2}) diamond (\d+) master (\d+) \| (story [^|]*?) \| "
    r"movies ([0-9a-f]+) \| staff ([0-9a-f]+) \| parts avail ([0-9a-f]{16}) ([0-9a-f]{16}) \| pilots avail "
    r"([0-9a-f]{16}) \| ax ([0-9a-f]{8}) ax_avail ([0-9a-f]{8}) \| rewards ([0-9a-f]{8}) \| tickets (\d+)$")
# (0.8.0) the story part of an "!unlocks" line: the unlocked and cleared bit sets of Normal, Hard and Very Hard, then
# the chapters on sale and new (difficulty 0 only)
STORY_TEXT_RE = re.compile(
    r"^story unlocked ([0-9a-f]{4}) ([0-9a-f]{4}) ([0-9a-f]{4}) cleared ([0-9a-f]{4}) ([0-9a-f]{4}) ([0-9a-f]{4}) "
    r"available ([0-9a-f]{4}) new ([0-9a-f]{4})$")


def story_bit(chapter):
    """spline.c progress_story_bit: the bit of story chapter `chapter` (0 the prologue, 1..9) in a story bit set."""
    return 0x8000 >> chapter if 0 <= chapter < 32 else 0


# (0.8.0) the staff ghosts: archive.c s_sel_cup_courses, the courses of cups 1 Ruby .. 5 AX in their order (the AX
# list's 6th, Sonic Oval 36, has a staff ghost too); a course's byte of GameProgress.staff_ghost_flags is
# (cup - 1) * 6 + its place in the list (ghost.c ghost_staff_flags, through sel_cup_find_course: the first list that
# holds it). GHOST_STAFF_FLAG_* (ghost.h): 01 on sale, 02 seen in the shop, 04 bought, 08 beaten.
STAFF_COURSES = {1: (1, 16, 26, 8, 5), 2: (14, 7, 11, 13, 3), 3: (15, 10, 29, 9, 27), 4: (24, 25, 17, 21, 28),
                 5: (31, 32, 33, 34, 35, 36)}
STAFF_FLAG_AVAILABLE = 0x01
STAFF_FLAG_SEEN = 0x02
STAFF_FLAG_BOUGHT = 0x04
STAFF_FLAG_BEATEN = 0x08


def staff_slot(course):
    """(cup 1..5, place 0..5) of course `course` (a course id), as sel_cup_find_course finds it; ValueError for a course
    without a staff ghost."""
    for cup in range(1, 6):
        if course in STAFF_COURSES[cup]:
            return cup, STAFF_COURSES[cup].index(course)
    raise ValueError("course %s has no staff ghost (no course of the five cups)" % course)


def staff_byte(course):
    cup, index = staff_slot(course)
    return (cup - 1) * 6 + index


class Progress:
    """The part of GameProgress that "!unlocks" prints (src/app/dev_commands.c dev_print_unlocks)."""

    FIELDS = ("cups", "diamond", "master", "story", "movies", "staff", "parts", "pilots", "ax", "ax_avail", "rewards",
              "tickets")

    def __init__(self, text):
        m = UNLOCKS_RE.match(text.strip())
        if not m:
            raise ValueError("not an \"!unlocks\" line: " + text)
        g = m.groups()
        self.cups = [int(g[i], 16) for i in range(4)]
        self.diamond = int(g[4])
        self.master = int(g[5])
        self.story = g[6]
        self.movies = int(g[7], 16)
        self.staff = g[8]
        self.parts = int(g[9], 16) | (int(g[10], 16) << 64)  # part n: bit n (parts_available[0] = parts 0..63)
        self.pilots = int(g[11], 16)
        self.ax = int(g[12], 16)
        self.ax_avail = int(g[13], 16)
        self.rewards = int(g[14], 16)
        self.tickets = int(g[15])
        self.pilots_unlocked = NEW_GAME_PILOTS_UNLOCKED

    def copy(self):
        other = Progress(self.text())
        other.pilots_unlocked = self.pilots_unlocked
        return other

    def text(self):
        return ("cups %02x %02x %02x %02x diamond %u master %u | %s | movies %011x | staff %s | parts avail %016x "
                "%016x | pilots avail %016x | ax %08x ax_avail %08x | rewards %08x | tickets %u" % (
                    self.cups[0], self.cups[1], self.cups[2], self.cups[3], self.diamond, self.master, self.story,
                    self.movies, self.staff, self.parts & (2 ** 64 - 1), self.parts >> 64, self.pilots, self.ax,
                    self.ax_avail, self.rewards, self.tickets))

    # 0.8.0: the story bit sets (one bit per chapter, 0x8000 >> chapter: 0 the prologue, 1..9 the chapters) and the
    # staff ghosts' bytes (GHOST_STAFF_FLAG_*), as "!unlocks" prints them
    def story_get(self):
        """{"unlocked": [Normal, Hard, Very Hard], "cleared": [...], "available": A, "new": W} (story[0] only for the
        last two: the chapters on sale in the shop and shown as new)."""
        m = STORY_TEXT_RE.match(self.story)
        if not m:
            raise ValueError("not the story part of an \"!unlocks\" line: " + self.story)
        v = [int(x, 16) for x in m.groups()]
        return {"unlocked": v[0:3], "cleared": v[3:6], "available": v[6], "new": v[7]}

    def story_set(self, st):
        self.story = "story unlocked %04x %04x %04x cleared %04x %04x %04x available %04x new %04x" % (
            st["unlocked"][0], st["unlocked"][1], st["unlocked"][2], st["cleared"][0], st["cleared"][1],
            st["cleared"][2], st["available"], st["new"])

    def staff_flags(self, course):
        """The byte of GameProgress.staff_ghost_flags of course `course`'s staff ghost (GHOST_STAFF_FLAG_*)."""
        i = staff_byte(course)
        return int(self.staff[2 * i:2 * i + 2], 16)

    def set_staff_flags(self, course, flags):
        i = staff_byte(course)
        self.staff = self.staff[:2 * i] + "%02x" % (flags & 0xFF) + self.staff[2 * i + 2:]

    def field_text(self, name):
        if name == "cups":
            return " ".join("%02x" % c for c in self.cups)
        if name == "parts":
            return "%016x %016x" % (self.parts & (2 ** 64 - 1), self.parts >> 64)
        value = getattr(self, name)
        return "%x" % value if isinstance(value, int) and name not in ("diamond", "master", "tickets") else str(value)

    # the progress functions of spline.c, as game_cup_rewards and the notices use them
    def cup_cleared(self, cls, cup):          # progress_is_cup_cleared (cup 0-based)
        return (self.cups[cls] >> cup) & 1

    def part_available(self, part):           # progress_is_part_available
        return (self.parts >> part) & 1

    def pilot_available(self, pilot):         # progress_is_pilot_available: on sale or bought
        return ((self.pilots | self.pilots_unlocked) >> pilot) & 1

    def ax_course_available(self, course):    # progress_is_ax_course_available (0x80000000 >> course)
        return (self.ax_avail >> (31 - course)) & 1

    def apply_command(self, word):
        """A development command of a scenario's start ("!..." word, src/app/dev_commands.c, main.cpp)."""
        w = word.lstrip("!")
        m = re.fullmatch(r"cup-cleared=(\d)-(\d)", w)
        if m:
            self.cups[int(m.group(1))] |= 1 << int(m.group(2))
            return
        m = re.fullmatch(r"part-available=(\d+)", w)
        if m:
            self.parts |= 1 << int(m.group(1))
            return
        m = re.fullmatch(r"ax-course=(\d)", w)
        if m:
            self.ax |= 0x80000000 >> int(m.group(1))
            return
        m = re.fullmatch(r"tickets=(\d+)", w)
        if m:
            self.tickets = min(int(m.group(1)), TICKETS_MAX)
            return
        if w == "unlock-master-class":
            self.master = 1
            return
        if w == "unlock-diamond-cup":
            self.diamond = 1
            return
        # 0.8.0: "!story-unlock=D-C" (spline.c progress_unlock_story_chapter), "!story-cleared=D-C"
        # (progress_set_story_chapter_cleared), "!staff-ghost=COURSE" (ghost.c ghost_staff_set_available)
        m = re.fullmatch(r"story-(unlock|cleared)=(\d)-(\d)", w)
        if m:
            st = self.story_get()
            st["unlocked" if m.group(1) == "unlock" else "cleared"][int(m.group(2))] |= story_bit(int(m.group(3)))
            self.story_set(st)
            return
        m = re.fullmatch(r"staff-ghost=(\d+)", w)
        if m:
            self.set_staff_flags(int(m.group(1)), self.staff_flags(int(m.group(1))) | STAFF_FLAG_AVAILABLE)
            return
        if (w.startswith("unlocks") or w.startswith("progress") or w.startswith("results") or
                w.startswith("ghosts")):
            return  # prints
        raise ValueError("the checker does not model the start command !" + w)


def ticket_bucket(rank):
    """game_cup_rewards: player 1's place in the total ranking (0-based) -> the column of TICKETS."""
    if rank == 0:
        return 0
    if rank == 1:
        return 1
    if rank == 2:
        return 2
    if rank < 9:
        return 3
    if rank < 19:
        return 4
    return 5


def diamond_unlockable(p):
    """game_is_diamond_cup_unlockable: already unlocked, or each of the cups 0..2 won in class 1, 2 or 3."""
    if p.diamond:
        return True
    return all(p.cup_cleared(1, c) or p.cup_cleared(2, c) or p.cup_cleared(3, c) for c in range(3))


def master_unlockable(p):
    """game_is_master_class_unlockable: already unlocked, or the cups 0..2 won in class 2 (Expert)."""
    return bool(p.master) or all(p.cup_cleared(2, c) for c in range(3))


def cup_rewards(before, cls, cup, rank, machine):
    """The progress after a Grand Prix of class `cls` (0..3), cup `cup` (1 Ruby .. 5 AX) that player 1 ended in total
    place `rank` (0-based) with machine `machine`: game_cup_rewards, then the notices (game_event_notice_update /
    game_notice_setup put each item on sale and add the tickets; the Diamond cup and Master class notices of the
    ceremony / interview leave their flags at 1). Returns (progress, [what was given])."""
    p = before.copy()
    k = cup - 1
    given = []
    notice_pilots = []
    notice_parts = []
    notice_ax = []
    sound = None
    if rank == 0:
        p.cups[cls] |= 1 << k
        if diamond_unlockable(p) and not p.diamond:
            p.diamond = 1
            given.append("the Diamond cup")
        if cls == 2 and master_unlockable(p) and not p.master:
            p.master = 1
            given.append("the Master class")
        if cls == 3 and machine < PILOT_NUM and not (p.movies >> machine) & 1:
            p.movies |= 1 << machine
            given.append("the ending movie of machine %d" % machine)
        if k == 4 and not p.ax_course_available(0):
            notice_ax.append(0)
        n = 2
    else:
        n = 1
    found = False
    for i in range(n, 0, -1):
        unlock = CUP_UNLOCKS[cls][k][i - 1]
        if unlock == PARTS:
            found = False
            for part in UNLOCK_PARTS:
                if not p.part_available(part):
                    found = True
                    notice_parts.append(part)
            if found:
                break
        elif unlock != NONE and not p.pilot_available(unlock):
            found = True
            notice_pilots.append(unlock)
            break
    if not found:
        level = 1
        if rank == 0:
            if cls == 0:
                level = 2
            elif cls == 1:
                level = 4
            else:
                level = 5
                for i in range(3):
                    if k != i and not p.cup_cleared(2, i) and not p.cup_cleared(3, i):
                        level = 4
                        break
        elif cls > 0:
            level = 2
        for n_level in range(level, 0, -1):
            row = CUP_PARTS[2] if (level == 2 and rank == 0 and n_level == level) else CUP_PARTS[n_level - 1]
            parts_found = False
            for part in row:
                if not p.part_available(part):
                    parts_found = True
                    notice_parts.append(part)
                    if n_level != 5:
                        break
            if parts_found:
                break
    tickets = TICKETS[cls][k][ticket_bucket(rank)]
    if cls == 3 and all(p.cup_cleared(3, c) for c in range(4)):
        for course in range(1, 6):
            if not p.ax_course_available(course):
                notice_ax.append(course)
        sound = 1  # 'Sounds of BIG BLUE' (sound item 1)
    # the notices: the tickets, the sound item (while not had), the machines, the parts, the AX courses
    p.tickets = min(p.tickets + tickets, TICKETS_MAX)
    given.append("%d tickets" % tickets)
    if sound is not None and not (p.rewards >> (sound * 2)) & 1:
        p.rewards |= 0x80000000 >> (31 - sound * 2)
        given.append("Sounds of BIG BLUE")
    for pilot in notice_pilots:
        p.pilots |= 1 << pilot
        given.append("machine %d" % pilot)
    for part in notice_parts:
        p.parts |= 1 << part
        given.append("part %d" % part)
    for course in notice_ax:
        p.ax_avail |= 0x80000000 >> course
        given.append("AX course %d" % course)
    return p, given


def ending_movie_code(machine):
    """interview.c interview_start_ending_movie (interview 0x3F0): the champion's movie movie/ending/<code>.sfd, by
    interview_movie_number (machine 30 -> 0, machines below it -> machine + 1, the others unchanged)."""
    if machine == MOVIE_PILOT_FIRST:
        number = 0
    elif machine < MOVIE_PILOT_FIRST:
        number = machine + 1
    else:
        number = machine
    return PILOT_CODES[number] if number < len(PILOT_CODES) else None


def check_ending_movie(lines, machine, diffs, notes):
    """After a Master win the interview plays the winning machine's ending movie: it must be that movie, the only
    ending movie of the run, and it must play to its end (the player's "ended" line, or "stopped at frame F of N" with F
    the last frame: the movie mode fades out over the last frames and stops the player itself, movie.c; START would
    stop it earlier)."""
    code = ending_movie_code(machine)
    started = []
    for line in lines:
        m = re.match(r"^Sofdec: movie movie/ending/(\S+)\.sfd started \(\d+x\d+, (\d+) frames", line)
        if m:
            started.append((m.group(1), int(m.group(2))))
    if [s[0] for s in started] != [code]:
        diffs.append("ending movie: started %s, expected movie/ending/%s.sfd (machine %d) once" % (
            [s[0] for s in started], code, machine))
        return
    total = started[0][1]
    ended = False
    for line in lines:
        if line.startswith("Sofdec: movie movie/ending/%s.sfd ended" % code):
            ended = True
        m = re.match(r"^Sofdec: movie movie/ending/%s\.sfd stopped at frame (\d+) of (\d+)" % re.escape(code), line)
        if m and int(m.group(1)) >= int(m.group(2)) - 1:
            ended = True
        elif m:
            diffs.append("ending movie: movie/ending/%s.sfd stopped at frame %s of %s (not at its end)" % (
                code, m.group(1), m.group(2)))
    if not ended:
        diffs.append("ending movie: movie/ending/%s.sfd did not play to its end" % code)
    else:
        notes.append("ending movie: movie/ending/%s.sfd (machine %d) played to its end (%d frames)" % (
            code, machine, total))


def check_parts_machine(lines, machine, diffs, notes):
    """0.8.0 (the endings' tests): player 1 drives a garage machine built from parts (CustomMachine.flags 0x40000000;
    the session log names it "custom machine 50": a garage machine races as machine 50, while the machine select's
    garage cells are 41..48, sel.c sel_map_mark_custom_machines; a garage slot holding a stock F-ZERO machine races as
    that machine instead). After the winner ceremony such a champion gets the result board and the notices instead of
    the interview (winning.c winning_race_init sets s_parts_machine, the original's winning 0x3D04..0x3D4C;
    winning_leave goes to MD_INTERVIEW only while it is 0, winning 0xC20..0xC44), so there is no interview and no
    ending movie in any class (interview_start_ending_movie, which would read g_pilot_codes[50] past its 41 entries, is
    never reached); game_cup_rewards' progress_unlock_ending_movie(machine) does nothing for machine 41 or above
    (cup_rewards above)."""
    if machine < PILOT_NUM:
        diffs.append("--parts-machine: player 1's machine is %d, not a custom machine (41 or above)" % machine)
        return
    if any(re.match(r"^scene: MD_INTERVIEW", line) for line in lines):
        diffs.append("a garage machine built from parts got the interview (machine %d)" % machine)
    started = [line for line in lines if re.match(r"^Sofdec: movie movie/ending/", line)]
    if started:
        diffs.append("an ending movie for a garage machine built from parts: %s" % started[0])
    if not any(d.startswith(("a garage machine", "an ending movie for a garage")) for d in diffs):
        notes.append("garage machine %d built from parts: no interview, no ending movie" % machine)


def compare(expected, seen, diffs, what):
    for name in Progress.FIELDS:
        a = expected.field_text(name)
        b = seen.field_text(name)
        if a != b:
            diffs.append("%s %s: expected %s, seen %s" % (what, name, a, b))


# ---- reading a run --------------------------------------------------------------------------------------------------

# (0.8.0: the header ends with "| pilot bonus B" and each racer line with "| destroyed .. | pilot points .. | win ..
# target .. speed .. specials .." - the pilot points of the last race, PP-01; the lines of older runs have no tail)
RESULTS_HEAD_RE = re.compile(
    r"^results (\S+): kind (\d+) cup (\d+) race (\d+) of 5 class (\d+) racers (\d+) players (\d+) \| race order"
    r"((?: \d+)*) \| total order((?: \d+)*)(?: \| pilot bonus (\d+))?\s*$")
RESULTS_RACER_RE = re.compile(
    r"^results (\S+) racer (\d+): (P\d+|COM) machine (\d+) \"([^\"]*)\" \| placings((?: (?:\d+|DQ|-)){5}) \| "
    r"race points((?: \d+){5}) \| points (\d+) \| total place (\d+)"
    r"(?: \| destroyed((?: \d+){5}) \| pilot points((?: -?\d+){6}) \| win (\d+) target (\d+) speed (-?\d+) "
    r"specials (-?\d+))?\s*$")
RACE_START_RE = re.compile(
    r"race: state SMD_GAME_RACE_START \(was [^)]*\): Grand Prix \(kind 1\), ([A-Za-z]+ Cup) race (\d), course (\d+) "
    r"\"([^\"]*)\", ([A-Za-z]+) class")
# (0.8.0: a garage machine is named "custom machine 50", src/app/diag_game.c machine_name)
P1_FINISHED_RE = re.compile(r"race: P1 finished: (?:.* \(machine \d+\)|custom machine \d+), place (\d+) of (\d+)")


class Results:
    def __init__(self):
        self.head = None
        self.racers = {}


def read_results(lines, label):
    res = Results()
    for line in lines:
        m = RESULTS_HEAD_RE.match(line)
        if m and m.group(1) == label:
            res = Results()  # the last print of the label counts
            res.head = dict(kind=int(m.group(2)), cup=int(m.group(3)), race=int(m.group(4)), cls=int(m.group(5)),
                            racers=int(m.group(6)), players=int(m.group(7)),
                            race_order=[int(x) for x in m.group(8).split()],
                            total_order=[int(x) for x in m.group(9).split()],
                            pilot_bonus=int(m.group(10)) if m.group(10) is not None else None)
            continue
        m = RESULTS_RACER_RE.match(line)
        if m and m.group(1) == label and res.head is not None:
            res.racers[int(m.group(2))] = dict(who=m.group(3), machine=int(m.group(4)), name=m.group(5),
                                                placings=m.group(6).split(),
                                                race_points=[int(x) for x in m.group(7).split()],
                                                points=int(m.group(8)), total_place=int(m.group(9)))
            if m.group(10) is not None:  # 0.8.0's tail: the pilot points of the last race (PP-01)
                res.racers[int(m.group(2))].update(
                    destroyed=[int(x) for x in m.group(10).split()],
                    pilot_points=[int(x) for x in m.group(11).split()], win=int(m.group(12)),
                    target=int(m.group(13)), speed=int(m.group(14)), specials=int(m.group(15)))
    return res


def total_ranking(points, race_order):
    """game_calc_total_ranking outside VS: each racer's place = the racers with more points + the racers with as many
    points that stand before him in the race order (GameSettings.rank_order). Returns {racer: place (0-based)}."""
    ranks = {}
    for idx, racer in enumerate(race_order):
        rank = 0
        for j, other in enumerate(race_order):
            if j == idx:
                continue
            if points[racer] < points[other] or (points[racer] == points[other] and idx > j):
                rank += 1
        ranks[racer] = rank
    return ranks


def place_points(placing):
    """The race points of a placing ("1".."30") by the table (0 from the 31st on, as game_store_racer_result)."""
    place = int(placing) - 1
    return RACE_POINTS[place] if place < len(RACE_POINTS) else 0


def check_results(res, per_race, diffs, notes):
    """The race points, totals and total ranking of the cup's results `res` (the print after the cup); `per_race`:
    {race (0-based): the print at that race's result} where the script has one. Returns player 1's place (0-based) or
    None.

    The placings after the cup are not all the ones stored at each race's end: game_store_racer_result stores a
    finished racer's place and DQ for a racer out of the race (0 points), game_race_result_exit places the racers still
    running by the race order, and when the cup goes on to its next course (game_leave_course, inlined in the race
    exits; main_rel 0x3CB60..) every racer's placing of that race is overwritten by his place in the race order
    (GameSettings.rank_order), DQ included; the race points stay. So for a race with a print at its result (the first
    frame of SMD_GAME_RACE_RESULT: finished racers placed, DQ, the rest still running) the rule is strict for the racers
    placed or DQ there: DQ -> 0 points; placed -> the points of the final placing (and already in that print). A racer
    still running there may yet go out of the race before its exit (DQ, 0 points; seen in real runs), and the next
    course overwrites that DQ with a place, so for races 1-4 he can only be checked to have 0 or the points of the final
    placing. The last race's placings are not overwritten (the cup ends), so it is strict for every racer (a racer out
    after the print is DQ there). A race without a print can only be checked to give 0 or the points of the final
    placing."""
    head = res.head
    races = head["race"]
    if head["kind"] != 1:
        diffs.append("results: race kind %d, not a Grand Prix (1)" % head["kind"])
    if len(res.racers) != head["racers"] or sorted(head["race_order"]) != list(range(head["racers"])):
        diffs.append("results: %d racer lines, race order %s for %d racers" % (len(res.racers), head["race_order"],
                                                                            head["racers"]))
        return None
    strict = 0
    for race, at in sorted(per_race.items()):
        if at.head is None or len(at.racers) != head["racers"]:
            diffs.append("results race%d: no complete print at the race's result" % (race + 1))
            continue
        if at.head["race"] != race + 1:
            diffs.append("results race%d: printed in race %d" % (race + 1, at.head["race"]))
        for racer, r in sorted(at.racers.items()):
            placing = r["placings"][race]
            want = 0 if placing in (PLACING_DQ, PLACING_RUNNING) else place_points(placing)
            if r["race_points"][race] != want:
                diffs.append("results race%d: racer %d placing %s: race points %d at the result, expected %d" % (
                    race + 1, racer, placing, r["race_points"][race], want))
    expected_points = {}
    for racer, r in sorted(res.racers.items()):
        total = 0
        for race in range(races):
            placing = r["placings"][race]
            seen = r["race_points"][race]
            at = per_race.get(race)
            at_placing = at.racers[racer]["placings"][race] if at and racer in at.racers else None
            if placing == PLACING_RUNNING:
                diffs.append("results: racer %d still running in race %d after the cup" % (racer, race + 1))
                want = seen
            elif placing == PLACING_DQ or at_placing == PLACING_DQ:
                want = 0
                strict += 1
            elif at_placing == PLACING_RUNNING and race != races - 1:
                # running at the print: over the line or still running at the race's exit (the points of the final
                # placing), or out of the race after the print (0; the next course overwrote his DQ with a place)
                want = seen if seen in (0, place_points(placing)) else place_points(placing)
            elif at_placing is not None or race == races - 1:
                want = place_points(placing)
                strict += 1
                if at_placing not in (None, PLACING_RUNNING) and at.racers[racer]["race_points"][race] != want:
                    diffs.append("results: racer %d race %d: %d points at the result, %d for the final placing %s" % (
                        racer, race + 1, at.racers[racer]["race_points"][race], want, placing))
            else:
                want = seen if seen in (0, place_points(placing)) else place_points(placing)
            if seen != want:
                diffs.append("results: racer %d race %d placing %s%s: race points %d, expected %d" % (
                    racer, race + 1, placing, " (DQ at its result)" if at_placing == PLACING_DQ else "", seen, want))
            total += seen
        expected_points[racer] = total
        if r["points"] != total:
            diffs.append("results: racer %d points %d, expected %d (the sum of the race points)" % (racer, r["points"],
                                                                                               total))
    # each race's placings: distinct places
    for race in range(races):
        places = [r["placings"][race] for r in res.racers.values() if r["placings"][race] not in (PLACING_DQ,
                                                                                                 PLACING_RUNNING)]
        if len(places) != len(set(places)):
            diffs.append("results: race %d gives a place to two racers: %s" % (race + 1, sorted(places, key=int)))
    ranks = total_ranking(expected_points, head["race_order"])
    for racer, r in sorted(res.racers.items()):
        if r["total_place"] != ranks[racer] + 1:
            diffs.append("results: racer %d total place %d, expected %d (points %d)" % (
                racer, r["total_place"], ranks[racer] + 1, expected_points[racer]))
    want_order = [racer for racer, _ in sorted(ranks.items(), key=lambda item: item[1])]
    if head["total_order"] != want_order:
        diffs.append("results: total order %s, expected %s" % (head["total_order"], want_order))
    p1 = ranks.get(0)
    notes.append("results: %d racers, %d races (%d with a print at the result), race points (%d of %d strictly), "
                 "totals and the total ranking checked; player 1: %d points, place %d" % (
                     len(res.racers), races, len(per_race), strict, len(res.racers) * races,
                     expected_points.get(0, -1), (p1 if p1 is not None else -2) + 1))
    return p1


def run_check(args):
    try:
        with open(args.out, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    except OSError as e:
        print("check_rewards: cannot read %s: %s" % (args.out, e))
        return 2
    diffs = []
    notes = []
    before = None
    end = None
    for line in lines:
        m = re.match(r"^unlocks (before|start): (.*)$", line)
        if m and before is None:
            before = Progress(m.group(2))
        m = re.match(r"^unlocks %s: (.*)$" % re.escape(args.end_label), line)
        if m:
            end = Progress(m.group(1))
    game_over = any(line.startswith("race: state SMD_GAME_OVER") for line in lines)
    res = read_results(lines, args.results_label)
    if before is None or end is None:
        print("check_rewards: the run printed no \"unlocks before:\" / \"unlocks start:\" or no \"unlocks %s:\" line"
              % args.end_label)
        return 2
    # the race starts: the cup's courses in order, one class
    starts = []
    for line in lines:
        m = RACE_START_RE.search(line)
        if m:
            starts.append((m.group(1), int(m.group(2)), int(m.group(3)), m.group(4), m.group(5)))
    if not starts:
        print("check_rewards: the run started no Grand Prix race")
        return 2
    cup_name = starts[0][0]
    cup = {v: k for k, v in CUP_NAMES.items()}.get(cup_name)
    cls_name = starts[0][4]
    cls = CLASS_NAMES.index(cls_name) if cls_name in CLASS_NAMES else None
    if cup is None or cls is None:
        print("check_rewards: unknown cup or class: %s, %s" % (cup_name, cls_name))
        return 2
    last_race = 0
    for name, race, course, course_name, class_name in starts:
        if name != cup_name or class_name != cls_name:
            diffs.append("race start: %s race %d, %s class (the cup began as %s, %s class)" % (name, race, class_name,
                                                                                              cup_name, cls_name))
        if race < 1 or race > 5 or course != CUP_COURSES[cup][race - 1]:
            diffs.append("race start: %s race %d is course %d \"%s\", the original's list has %s" % (
                name, race, course, course_name, CUP_COURSES[cup][race - 1] if 1 <= race <= 5 else "none"))
        if race != last_race and race != last_race + 1:
            diffs.append("race start: %s race %d after race %d" % (name, race, last_race))
        last_race = race
    notes.append("race starts: %d (%s, %s class, races 1..%d; a race raced again counts twice)" % (
        len(starts), cup_name, cls_name, last_race))
    # player 1 over the line in each race (the last start of a race must end with his finish)
    finishes = [line for line in lines if P1_FINISHED_RE.search(line)]
    if not game_over and last_race != 5:
        diffs.append("the cup ended at race %d without a GAME OVER" % last_race)
    for line in lines:
        m = re.match(r"^spares start: (\d+) ", line)
        if m and int(m.group(1)) != SPARES[cls]:
            diffs.append("spares start: %s, expected %d for the %s class" % (m.group(1), SPARES[cls], cls_name))
    # the rewards
    if game_over:
        if args.won or args.not_won:
            diffs.append("the cup ended with a GAME OVER")
        expected = before.copy()
        compare(expected, end, diffs, "unlocks %s (after a GAME OVER: nothing given)" % args.end_label)
        notes.append("GAME OVER: the progress after it equals the progress before the cup")
    else:
        if args.game_over:
            diffs.append("no GAME OVER")
        if res.head is None:
            print("check_rewards: no \"results %s:\" print after the cup (\"!results=%s\")" % (args.results_label,
                                                                                               args.results_label))
            return 2
        if res.head["cup"] != cup or res.head["cls"] != cls:
            diffs.append("results: cup %d class %d, the race starts say %d / %d" % (res.head["cup"], res.head["cls"],
                                                                                 cup, cls))
        if res.head["race"] != 5:
            diffs.append("results: printed at race %d, not after the cup's fifth race" % res.head["race"])
        per_race = {}
        for race in range(5):
            at = read_results(lines, "race%d" % (race + 1))
            if at.head is not None:
                per_race[race] = at
        rank = check_results(res, per_race, diffs, notes)
        # (0.8.0, PP-01) the pilot points of every racer placed or out of the race at each race's result print
        for race, at in sorted(per_race.items()):
            if at.head is not None and any("pilot_points" in r for r in at.racers.values()):
                check_pilot_points(at, race, diffs, notes, "results race%d" % (race + 1))
        if rank is None:
            rank = res.racers.get(0, {}).get("total_place", 0) - 1
        machine = res.racers.get(0, {}).get("machine", -1)
        if args.won and rank != 0:
            diffs.append("the cup is not won: player 1 is %d. of the total ranking" % (rank + 1))
        if args.not_won and rank == 0:
            diffs.append("the cup is won (expected: not won)")
        if len(finishes) < 5:
            diffs.append("player 1 finished %d races, not 5" % len(finishes))
        expected, given = cup_rewards(before, cls, cup, rank, machine)
        compare(expected, end, diffs, "unlocks %s" % args.end_label)
        notes.append("rewards for place %d (%s, %s class, machine %d): %s" % (rank + 1, cup_name, cls_name, machine,
                                                                             ", ".join(given)))
        if args.parts_machine:
            check_parts_machine(lines, machine, diffs, notes)
        elif cls == 3 and rank == 0:
            check_ending_movie(lines, machine, diffs, notes)
        elif any(re.match(r"^Sofdec: movie movie/ending/", line) for line in lines):
            diffs.append("an ending movie after a cup not won on Master")
    for note in notes:
        print("check_rewards: " + note)
    for diff in diffs:
        print("check_rewards: DIFF " + diff)
    if diffs:
        print("check_rewards: %d differences" % len(diffs))
        return 1
    print("check_rewards: ok")
    return 0


# ---- story mode (0.8.0; ST-01..ST-12) -------------------------------------------------------------------------------
# From the decompiled story_mode.c story_next_init (@orig story 0x1710) and game.c's notices (game_notice_start 0x2D0..,
# game_event_notice_update / game_notice_setup 0x2DB50 / 0x2D524). Compared with the original's assembly by the story
# tests (0.8.0): story_next_init (the story module's function at 0x1710) step by step - a first clear only, the tickets
# added, the chapter cleared, the next difficulty unlocked below Very Hard; Normal: chapter + 1 on sale (the notice only
# while it is not), chapter 9 machine 30 when not available; Hard: the parts not available, +10 tickets when none,
# machine 34 put on sale whenever every chapter 1..9 is cleared on Hard; Very Hard: the pilot when not available, else
# +20 tickets - and the tables from the story module's .rodata (tickets 0x530, parts 0x568, pilots 0x5A0): the same.
# Each reward is one notice held until A (game_event_notice_update): a scenario presses A once per notice.

STORY_LEVELS = ("Normal", "Hard", "Very Hard")
STORY_CHAPTERS = 9  # chapters 1..9 (0 is the prologue, cleared when its movie was watched)
# story .rodata (local copies 0x530 .. 0x5B3 in story_next_init): the first-clear tickets per chapter 1..9 and
# difficulty; the three custom parts of a Hard clear; the pilot of a Very Hard clear
STORY_TICKETS = ((15, 25, 35), (15, 25, 35), (15, 25, 35), (20, 25, 35), (20, 25, 35), (25, 30, 40), (25, 30, 40),
                 (30, 35, 45), (30, 35, 45))
STORY_PARTS = ((31, 16, 71), (29, 10, 72), (30, 3, 66), (35, 2, 59), (42, 7, 55), (33, 21, 63), (27, 5, 51),
               (40, 15, 68), (43, 4, 56))
STORY_PILOTS = (40, 36, 39, 31, 32, 35, 33, 37, 38)
STORY_PILOT_CH9_NORMAL = 30  # STORY_PILOT_CH9_LEVEL0: chapter 9 cleared on Normal (Dark Schneider's machine)
STORY_PILOT_ALL_HARD = 34    # STORY_PILOT_ALL_LEVEL1: every chapter cleared on Hard (Magic Seagull)
STORY_HARD_ALL_PARTS_TICKETS = 10  # a Hard clear whose three parts were all on sale already
STORY_VERY_HARD_PILOT_TICKETS = 20  # a Very Hard clear whose pilot was on sale already


def story_rewards(before, level, chapter):
    """The progress after story chapter `chapter` (1..9; 0 the prologue) was cleared on `level` (0 Normal, 1 Hard,
    2 Very Hard): story_next_init, then the notices. Returns (progress, [what was given]).

    The prologue (chapter 0) only unlocks chapter 1 on Normal. A clear that is not the first on its difficulty gives
    nothing. A first clear: its tickets; the chapter cleared on the difficulty; unlocked on the next difficulty
    (Normal, Hard); Normal: chapter + 1 on sale and new in the shop (chapters 1-8; the notice shows only while it is not
    on sale), chapter 9 the pilot 30 (when not on sale or bought); Hard: the chapter's three parts not on sale yet,
    10 tickets more when all three were on sale already, and once every chapter 1..9 is cleared on Hard (this one
    included) the pilot 34 (put on sale whether it was or not); Very Hard: the chapter's pilot, 20 tickets more when
    he was on sale or bought already."""
    p = before.copy()
    st = p.story_get()
    given = []
    if chapter == 0:
        st["unlocked"][0] |= story_bit(1)
        p.story_set(st)
        return p, ["chapter 1 unlocked on Normal"]
    if st["cleared"][level] & story_bit(chapter):
        return p, ["nothing (not the first clear on %s)" % STORY_LEVELS[level]]
    tickets = STORY_TICKETS[chapter - 1][level]
    st["cleared"][level] |= story_bit(chapter)
    if level < 2:
        st["unlocked"][level + 1] |= story_bit(chapter)
        given.append("chapter %d unlocked on %s" % (chapter, STORY_LEVELS[level + 1]))
    pilots = []
    parts = []
    if level == 0:
        if chapter < 9:
            nxt = story_bit(chapter + 1)
            if not st["available"] & nxt:  # game_event_notice_update: the story notice only while not on sale
                st["available"] |= nxt
                st["new"] |= nxt
                given.append("chapter %d on sale" % (chapter + 1))
        elif not p.pilot_available(STORY_PILOT_CH9_NORMAL):
            pilots.append(STORY_PILOT_CH9_NORMAL)
    elif level == 1:
        for part in STORY_PARTS[chapter - 1]:
            if not p.part_available(part):
                parts.append(part)
        if not parts:
            tickets += STORY_HARD_ALL_PARTS_TICKETS
        if all(st["cleared"][1] & story_bit(c) for c in range(1, STORY_CHAPTERS + 1)):
            pilots.append(STORY_PILOT_ALL_HARD)
    else:
        pilot = STORY_PILOTS[chapter - 1]
        if not p.pilot_available(pilot):
            pilots.append(pilot)
        else:
            tickets += STORY_VERY_HARD_PILOT_TICKETS
    p.story_set(st)
    p.tickets = min(p.tickets + tickets, TICKETS_MAX)
    given.insert(0, "%d tickets" % tickets)
    for pilot in pilots:
        p.pilots |= 1 << pilot
        given.append("machine %d" % pilot)
    for part in parts:
        p.parts |= 1 << part
        given.append("part %d" % part)
    return p, given


def run_story_expect(args):
    """story-expect: the "# expect: unlocks before:" / "unlocks end:" lines of a story scenario that starts from a new
    game data with the commands --start and clears --chapter on --level (one clear; chain several with --then)."""
    try:
        before = Progress(NEW_GAME)
        for word in args.start.split():
            before.apply_command(word)
        end = before
        given = []
        for step in [(args.level, args.chapter)] + [tuple(x.split("-")) for x in args.then]:
            end, g = story_rewards(end, parse_story_level(step[0]), int(step[1]))
            given += g
    except ValueError as e:
        print("check_rewards: %s" % e)
        return 2
    print("# expect: unlocks before: " + before.text())
    print("# expect: unlocks end: " + end.text())
    print("# (given: %s)" % ", ".join(given))
    return 0


def parse_story_level(word):
    names = [n.lower() for n in STORY_LEVELS] + ["very-hard", "vh", "n", "h"]
    w = str(word).lower()
    if w in ("normal", "n"):
        return 0
    if w in ("hard", "h"):
        return 1
    if w in ("very hard", "very-hard", "vh"):
        return 2
    if w.isdigit() and int(w) < 3:
        return int(w)
    raise ValueError("unknown story difficulty %s (%s)" % (word, ", ".join(names)))


def run_story_check(args):
    """story-check: the progress before the clear ("unlocks before:" / "unlocks start:") and after it ("unlocks
    <end-label>:") of the run's standard output against story_rewards for --chapter on --level. (The story tests add the
    run's other rules: the mission's clear line, the result, the after movie played to its end.)"""
    try:
        with open(args.out, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    except OSError as e:
        print("check_rewards: cannot read %s: %s" % (args.out, e))
        return 2
    before = None
    end = None
    for line in lines:
        m = re.match(r"^unlocks (before|start): (.*)$", line)
        if m and before is None:
            before = Progress(m.group(2))
        m = re.match(r"^unlocks %s: (.*)$" % re.escape(args.end_label), line)
        if m:
            end = Progress(m.group(1))
    if before is None or end is None:
        print("check_rewards: the run printed no \"unlocks before:\" / \"unlocks start:\" or no \"unlocks %s:\" line"
              % args.end_label)
        return 2
    level = parse_story_level(args.level)
    expected, given = story_rewards(before, level, args.chapter)
    diffs = []
    compare(expected, end, diffs, "unlocks %s" % args.end_label)
    print("check_rewards: story chapter %d on %s: %s" % (args.chapter, STORY_LEVELS[level], ", ".join(given)))
    for diff in diffs:
        print("check_rewards: DIFF " + diff)
    if diffs:
        print("check_rewards: %d differences" % len(diffs))
        return 1
    print("check_rewards: ok")
    return 0


def story_self_test(failures):
    """The story rules against the exact progress lines of tests/scenarios/unlock_story_chapter8.txt (chapter 8 on
    Normal, Hard and Very Hard; checked against the rules of docs/STATUS.md "Unlock conditions" in 0.7.0, X-03) and
    tests/scenarios/dev_commands_v080.txt (the start commands); unit cases of the special rules. Returns the number of
    checks."""
    here = os.path.dirname(os.path.abspath(__file__))
    checks = 0
    with open(os.path.join(here, "unlock_story_chapter8.txt"), encoding="utf-8") as f:
        text = f.read()
    lines = {m.group(1): m.group(2).strip() for m in
             re.finditer(r"^# expect: unlocks (before|normal|hard|end): (.*)$", text, re.M)}
    if len(lines) != 4:
        failures.append("unlock_story_chapter8.txt: no exact unlocks lines before / normal / hard / end")
    else:
        p = Progress(lines["before"])
        for level, label in ((0, "normal"), (1, "hard"), (2, "end")):
            p, _ = story_rewards(p, level, 8)
            checks += 1
            if p.text() != lines[label]:
                failures.append("story chapter 8 on %s: computed %s, the script has %s" % (STORY_LEVELS[level],
                                                                                         p.text(), lines[label]))
    with open(os.path.join(here, "dev_commands_v080.txt"), encoding="utf-8") as f:
        text = f.read()
    after = re.search(r"^# expect: unlocks after: (.*)$", text, re.M)
    words = " ".join(re.findall(r"^2300 (.*)$", text, re.M)).split()
    p = Progress(NEW_GAME)
    for word in words:
        p.apply_command(word)
    checks += 1
    if not after or p.text() != after.group(1).strip():
        failures.append("dev_commands_v080.txt: the start commands give %s, the script has %s" % (
            p.text(), after.group(1).strip() if after else "no \"unlocks after:\" line"))
    # unit cases: (start commands, pilots on sale before, [(level, chapter)...], tickets given, pilots added, parts
    # added, the story text after or None); a new game data has pilots 0, 1, 3, 7..29 on sale and 2, 4, 5, 6 bought
    cases = (
        ("", 0, [(0, 1)], 15, [], [], "story unlocked 8000 4000 0000 cleared 4000 0000 0000 available 2000 new 2000"),
        ("", 0, [(0, 1), (0, 1)], 15, [], [], None),                 # a second clear gives nothing
        ("", 0, [(0, 9)], 30, [30], [], None),                       # chapter 9 on Normal: Dark Schneider's machine
        ("", 1 << 30, [(0, 9)], 30, [], [], None),                   # ... not again when on sale
        ("!story-cleared=1-1 !story-cleared=1-2 !story-cleared=1-3 !story-cleared=1-4 !story-cleared=1-5 "
         "!story-cleared=1-6 !story-cleared=1-7 !story-cleared=1-8", 0, [(1, 9)], 35, [34], [4, 43, 56], None),
        ("!story-cleared=1-1", 0, [(1, 9)], 35, [], [4, 43, 56], None),  # not every chapter on Hard: no Magic Seagull
        ("!part-available=31 !part-available=16 !part-available=71", 0, [(1, 1)], 35, [], [], None),  # parts had: +10
        ("!part-available=31", 0, [(1, 1)], 25, [], [16, 71], None),  # one of the three had: the other two, no +10
        ("", 0, [(2, 4)], 35, [31], [], None),                       # Very Hard chapter 4: pilot 31
        ("", 1 << 31, [(2, 4)], 55, [], [], None),                   # ... on sale already: 20 tickets more
        ("", 0, [(2, 1)], 35, [40], [], None),                       # Very Hard chapter 1: pilot 40
        ("!story-unlock=0-2", 0, [(0, 1)], 15, [], [],
         "story unlocked a000 4000 0000 cleared 4000 0000 0000 available 2000 new 2000"),
        ("", 0, [(0, 0)], 0, [], [], "story unlocked c000 0000 0000 cleared 0000 0000 0000 available 0000 new 0000"),
    )
    for start, on_sale, steps, tickets, pilots, parts, story in cases:
        before = Progress(NEW_GAME)
        for word in start.split():
            before.apply_command(word)
        before.pilots |= on_sale
        end = before
        for level, chapter in steps:
            end, _ = story_rewards(end, level, chapter)
        checks += 1
        added_pilots = sorted(n for n in range(64) if (end.pilots >> n) & 1 and not (before.pilots >> n) & 1)
        added_parts = sorted(n for n in range(75) if (end.parts >> n) & 1 and not (before.parts >> n) & 1)
        if (end.tickets - before.tickets, added_pilots, added_parts) != (tickets, pilots, sorted(parts)):
            failures.append("story '%s' %s: tickets %d pilots %s parts %s, expected %d %s %s" % (
                start, steps, end.tickets - before.tickets, added_pilots, added_parts, tickets, pilots,
                sorted(parts)))
        if story is not None and end.story != story:
            failures.append("story '%s' %s: %s, expected %s" % (start, steps, end.story, story))
    return checks


# ---- time attack and the staff ghosts (0.8.0: SG-01..SG-04) ----------------------------------------------------------
# From the decompiled game.c game_record_time_attack (its end: the staff ghost beaten, the time within 10 s; main_rel
# 0x31C3C), ghost.c ghost_is_near_staff_time (0xF2338) and the notices; checked against the original's assembly
# (main_rel 0x31C3C, 0xF2338).

# ghost.c s_staff_ghost_times (main_rel .data): the staff ghost's time per cup 1..5 and course of the cup (packed
# min << 20 | sec << 12 | msec; the cups' sixth entries are 0 except the AX cup's Sonic Oval)
STAFF_TIMES = {1: (0x0003B3C4, 0x000382B3, 0x001382E7, 0x0013B38B, 0x0020F129),
               2: (0x0010714B, 0x002192B1, 0x001230A9, 0x0021A322, 0x0011A225),
               3: (0x0022838D, 0x00218381, 0x0023B075, 0x00232128, 0x00232328),
               4: (0x0023A28A, 0x00209351, 0x00206394, 0x0023B04C, 0x0020310C),
               5: (0x001062B2, 0x001260B2, 0x00206345, 0x00312110, 0x003322E4, 0x0002E37D)}
TA_TICKETS_NEAR = 10    # a time within 10 s of the staff time, the first time (the staff ghost goes on sale)
TA_TICKETS_BEATEN = 25  # the staff ghost beaten, the first time


def pack_time(minutes, seconds, msec):
    return (minutes << 20) | (seconds << 12) | msec


def time_text(packed):
    return "%u'%02u\"%03u" % (packed >> 20, (packed >> 12) & 0xFF, packed & 0xFFF)


def parse_time(text):
    """"M'SS\"mmm" (the session log, "!record", "!ghosts") -> the packed time."""
    m = re.fullmatch(r"(\d+)'(\d\d)\"(\d\d\d)", text.strip())
    if not m:
        raise ValueError("not a time M'SS\"mmm: %s" % text)
    return pack_time(int(m.group(1)), int(m.group(2)), int(m.group(3)))


def staff_time(course):
    cup, index = staff_slot(course)
    return STAFF_TIMES[cup][index]


def staff_limit(course):
    """ghost_is_near_staff_time: the staff time with 10 added to its seconds, carried into the minutes only ABOVE 60
    (so a staff time of M'50"x gives M'60"x: every time below (M+1)'00"000 counts); a time counts when it is BELOW
    this packed value."""
    staff = staff_time(course)
    sec = ((staff >> 12) & 0xFF) + 10
    minutes = (staff >> 20) & 0xFF
    if sec > 60:
        sec -= 60
        minutes += 1
    return pack_time(minutes, sec, staff & 0xFFF)


def staff_limit_text(course):
    """The first time that does NOT count, as docs/STATUS.md's table writes it ("on sale below")."""
    limit = staff_limit(course)
    if (limit >> 12) & 0xFF == 60:
        return time_text(pack_time((limit >> 20) + 1, 0, 0))
    return time_text(limit)


def near_staff_time(course, time):
    return staff_limit(course) > time


def time_attack_rewards(before, course, time, staff_beaten):
    """The progress after a time attack on `course` finished in `time` (packed), `staff_beaten`: the race beat the
    staff ghost (ghost_get_staff_result, "!ghosts" "staff result 1"). game_record_time_attack: the staff ghost beaten
    the first time -> flag 08 and 25 tickets; a time within 10 s of the staff time while the ghost is not on sale ->
    10 tickets (the notice's ticket count is SET to 10, after the 25) and the staff ghost notice puts it on sale (flag
    01). Returns (progress, [what was given])."""
    p = before.copy()
    given = []
    tickets = 0
    flags = p.staff_flags(course)
    if staff_beaten and not flags & STAFF_FLAG_BEATEN:
        tickets = TA_TICKETS_BEATEN
        flags |= STAFF_FLAG_BEATEN
        given.append("staff ghost beaten")
    if near_staff_time(course, time) and not flags & STAFF_FLAG_AVAILABLE:
        tickets = TA_TICKETS_NEAR
        flags |= STAFF_FLAG_AVAILABLE
        given.append("staff ghost on sale")
    p.set_staff_flags(course, flags)
    p.tickets = min(p.tickets + tickets, TICKETS_MAX)
    given.insert(0, "%d tickets" % tickets)
    return p, given


def run_staff_table(_args):
    """staff-table: every staff ghost's course, time and the time below which a time attack puts it on sale (SG-04)."""
    print("| cup | course | staff time | on sale below |")
    print("|---|---|---|---|")
    for cup in range(1, 6):
        for course in STAFF_COURSES[cup]:
            print("| %s | %d | %s | %s |" % (CUP_NAMES[cup], course, time_text(staff_time(course)),
                                            staff_limit_text(course)))
    return 0


TA_START_RE = re.compile(r"race: start: Time Attack \(kind 2\), course (\d+) ")
TA_FINISH_RE = re.compile(r"race: P1 finished: .*, finish time (\d+'\d\d\"\d\d\d) \(")
GHOSTS_RE = re.compile(r"^ghosts (\S+): count (\d+) .*\| staff result (\S+) \| course (\d+) ")
UNLOCKS_LINE_RE = re.compile(r"^unlocks (\S+): (.*)$")
SHOP_PRICE_GHOST = 25  # spline.c s_shop_items (main_rel .rodata 0x6E38): every staff ghost (items 16..41) costs 25


def shop_ghost_purchases(before, after, diffs, what):
    """A visit to the F-ZERO shop between two "!unlocks" prints without a race: only staff ghosts are bought (the
    scripts of the ghost tests): each staff byte may only gain 02 (seen: the shop shows it, shop_item_clear_new / _all_
    new) on a ghost on sale, or 02 | 04 (bought, shop_item_unlock) on a ghost on sale; the tickets drop by 25 for each
    one bought; nothing else changes. Returns the courses bought."""
    bought = []
    for cup in range(1, 6):
        for course in STAFF_COURSES[cup]:
            a, b = before.staff_flags(course), after.staff_flags(course)
            if a == b:
                continue
            gained = b & ~a
            if b & a != a or gained & ~(STAFF_FLAG_SEEN | STAFF_FLAG_BOUGHT) or not a & STAFF_FLAG_AVAILABLE:
                diffs.append("%s: staff ghost of course %d %02x -> %02x (the shop only marks a ghost on sale seen "
                             "(02) or bought (04))" % (what, course, a, b))
            if gained & STAFF_FLAG_BOUGHT:
                bought.append(course)
    expected = before.copy()
    expected.staff = after.staff
    expected.tickets = before.tickets - SHOP_PRICE_GHOST * len(bought)
    if expected.tickets < 0:
        diffs.append("%s: %d staff ghosts bought with %d tickets" % (what, len(bought), before.tickets))
    compare(expected, after, diffs, what)
    return bought


def run_ta_check(args):
    """ta-check: a time attack session ("!unlocks=LABEL" prints in order) against the rules. From the first "unlocks
    before:" / "unlocks start:" print on, each later "!unlocks" print is checked against the progress of the print
    before it: after a time attack race (the session log's "race: start: Time Attack (kind 2), course C" and player
    1's finish) time_attack_rewards of its course, finish time and staff ghost result ("!ghosts=LABEL" after the goal:
    "staff result 1" = beaten; without such a print the race had no staff ghost); without a race in between, a visit
    to the shop (shop_ghost_purchases: staff ghosts bought for 25 tickets each). A race that did not finish (out of
    the race) gives nothing. --end-label: the print that must come last (it must exist)."""
    try:
        with open(args.out, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    except OSError as e:
        print("check_rewards: cannot read %s: %s" % (args.out, e))
        return 2
    diffs = []
    notes = []
    cur = None
    race = None  # {"course": C, "time": packed or None, "beaten": 0/1}
    seen_end = False
    for line in lines:
        m = UNLOCKS_LINE_RE.match(line)
        if m:
            label = m.group(1)
            try:
                seen = Progress(m.group(2))
            except ValueError:
                continue
            if cur is None:
                if label in ("before", "start"):
                    cur = seen
                continue
            what = "unlocks %s" % label
            if race is not None:
                if race["time"] is None:
                    expected, given = cur.copy(), ["no finish: nothing"]
                else:
                    expected, given = time_attack_rewards(cur, race["course"], race["time"], race["beaten"] == 1)
                compare(expected, seen, diffs, what)
                notes.append("%s: time attack course %d, %s (staff %s, on sale below %s), staff ghost %s: %s" % (
                    what, race["course"], time_text(race["time"]) if race["time"] is not None else "no finish",
                    time_text(staff_time(race["course"])), staff_limit_text(race["course"]),
                    {0: "not in the race", 1: "beaten", 3: "not beaten"}.get(race["beaten"], "?"), ", ".join(given)))
                race = None
            elif seen.text() != cur.text():
                bought = shop_ghost_purchases(cur, seen, diffs, what)
                notes.append("%s: shop: staff ghosts bought %s (%d tickets)" % (
                    what, " ".join(str(c) for c in bought) or "none", SHOP_PRICE_GHOST * len(bought)))
            cur = seen
            if label == args.end_label:
                seen_end = True
            continue
        m = TA_START_RE.search(line)
        if m and cur is not None:
            if race is not None and race["time"] is not None:
                diffs.append("a time attack race on course %d without an \"!unlocks\" print after it" % race["course"])
            race = {"course": int(m.group(1)), "time": None, "beaten": 0}
            continue
        m = TA_FINISH_RE.search(line)
        if m and race is not None and "(replay)" not in line and race["time"] is None:
            race["time"] = parse_time(m.group(1))
            continue
        m = GHOSTS_RE.match(line)
        if m and race is not None and race["time"] is not None and m.group(3) != "-":
            race["beaten"] = int(m.group(3))
    if cur is None or not seen_end:
        print("check_rewards: the run printed no progress before (\"unlocks before:\") or no \"unlocks %s:\"" %
              args.end_label)
        return 2
    for note in notes:
        print("check_rewards: " + note)
    for diff in diffs:
        print("check_rewards: DIFF " + diff)
    if diffs:
        print("check_rewards: %d differences" % len(diffs))
        return 1
    print("check_rewards: ok")
    return 0


def time_attack_self_test(failures):
    """The staff limits against docs/STATUS.md's table "Staff ghost times" (all 26, the carry quirk of the three 50-s
    staff times included) and unit cases of the rewards. Returns the number of checks."""
    checks = 0
    status = {1: ("1'09\"964", "1'06\"691", "2'06\"743", "2'09\"907", "2'25\"297"),
              2: ("1'17\"331", "2'35\"689", "1'45\"169", "2'36\"802", "1'36\"549"),
              3: ("2'50\"909", "2'34\"897", "3'09\"117", "3'00\"000", "3'00\"000"),
              4: ("3'08\"650", "2'19\"849", "2'16\"916", "3'09\"076", "2'13\"268"),
              5: ("1'16\"690", "1'48\"178", "2'16\"837", "3'28\"272", "4'00\"000", "0'56\"893")}
    for cup in range(1, 6):
        for i, course in enumerate(STAFF_COURSES[cup]):
            checks += 1
            if staff_limit_text(course) != status[cup][i]:
                failures.append("staff limit of course %d: %s, docs/STATUS.md %s" % (course, staff_limit_text(course),
                                                                                  status[cup][i]))
    # Half Pipe (course 9, staff 2'50"296): 2'59"999 counts, 3'00"000 does not (the quirk), 2'60"295 is no real time
    for t, want in (("2'59\"999", True), ("3'00\"000", False), ("3'00\"200", False)):
        checks += 1
        if near_staff_time(9, parse_time(t)) != want:
            failures.append("Half Pipe %s: near %s" % (t, not want))
    new = Progress(NEW_GAME)
    # unlock_staff_ghost.txt: Twist Road 1'08"934 at the master level -> on sale, 10 tickets
    p, _ = time_attack_rewards(new, 1, parse_time("1'08\"934"), False)
    checks += 1
    if p.staff_flags(1) != 0x01 or p.tickets != 10 or p.staff[2:] != new.staff[2:]:
        failures.append("time attack Twist Road 1'08\"934: staff %s tickets %d" % (p.staff, p.tickets))
    # the same time again: nothing more
    q, _ = time_attack_rewards(p, 1, parse_time("1'08\"934"), False)
    checks += 1
    if q.text() != p.text():
        failures.append("time attack again: %s" % q.text())
    # too slow: nothing
    q, _ = time_attack_rewards(new, 1, parse_time("1'09\"964"), False)
    checks += 1
    if q.text() != new.text():
        failures.append("time attack Twist Road 1'09\"964 (not below the limit): %s" % q.text())
    # a bought ghost (07) beaten: 25 tickets once, flag 08
    p = new.copy()
    p.set_staff_flags(1, 0x07)
    q, _ = time_attack_rewards(p, 1, parse_time("0'58\"000"), True)
    r, _ = time_attack_rewards(q, 1, parse_time("0'57\"000"), True)
    checks += 1
    if q.staff_flags(1) != 0x0F or q.tickets != 25 or r.tickets != 25:
        failures.append("staff ghost beaten: flags %02x tickets %d, again %d" % (q.staff_flags(1), q.tickets,
                                                                                r.tickets))
    # beaten and within 10 s while not on sale yet: the 10 overwrites the 25 (game_record_time_attack's order)
    q, _ = time_attack_rewards(new, 1, parse_time("0'58\"000"), True)
    checks += 1
    if q.staff_flags(1) != 0x09 or q.tickets != 10:
        failures.append("beaten while not on sale: flags %02x tickets %d" % (q.staff_flags(1), q.tickets))
    # a whole session (ta-check): the shop (one ghost bought for 25), a race not beating the ghost, a race beating it,
    # a race beating it again
    def session(tickets_after_shop, end_tickets, end_flags):
        a = new.copy()
        a.set_staff_flags(1, 0x01)
        a.tickets = 130
        b = a.copy()
        b.set_staff_flags(1, 0x07)
        b.tickets = tickets_after_shop
        c = b.copy()
        c.set_staff_flags(1, end_flags)
        c.tickets = end_tickets
        fin = ("race: P1 finished: Blue Falcon (machine 6), place 1 of 1, finish time %s (laps 0'20\"000 0'20\"000 "
               "0'20\"000, best lap 1; 3600 frames after the start)")
        start = "race: start: Time Attack (kind 2), course 1 \"Twist Road\", Novice class, 3 laps, 1 player(s)"
        ghosts = "ghosts goal%d: count 1 visible 1 plates STAFF | result %d | staff result %d | course 1 staff 07 time x"
        return ["unlocks before: " + a.text(), "unlocks bought: " + b.text(),
                start, fin % "1'05\"000", ghosts % (1, 3, 3), "unlocks ta1: " + b.text(),
                start, fin % "0'58\"000", ghosts % (2, 1, 1), "unlocks ta2: " + c.text(),
                start, fin % "0'57\"000", ghosts % (3, 1, 1), "unlocks end: " + c.text()]
    # (good; the shop took 30; the beaten race paid 30; the beaten flag missing)
    for case, want in (((105, 130, 0x0F), 0), ((100, 125, 0x0F), 1), ((105, 135, 0x0F), 1), ((105, 130, 0x07), 1)):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "out.txt")
            with open(path, "w", encoding="utf-8") as f:
                f.write("\n".join(session(*case)) + "\n")
            with contextlib.redirect_stdout(io.StringIO()):
                rc = run_ta_check(argparse.Namespace(out=path, end_label="end"))
        checks += 1
        if rc != want:
            failures.append("ta-check of a made-up session %s: exit %d, expected %d" % (case, rc, want))
    return checks


# ---- pilot points (0.8.0, PP-01) ------------------------------------------------------------------------------------
# game.c game_calc_pilot_points (main_rel 0x2E3B4), run by game_store_racer_result at each racer's result; "!results"
# prints the pilot points of the last race (src/app/dev_commands.c dev_print_results). The rules of pilot_points[0] (the
# placing) and pilot_points[1] (the machines destroyed); the others (the time against the target, the booster, the safe
# driving, the win, the specials) need values the print does not show. Compared with the original's assembly (0.8.0's
# ghost tests): the placing byte 0xFE (DQ) / 0xFF (running) -> 0 in race kind 2, else 100; kind 0 with at most 4
# machines (GameSettings.racers) -> 500 for the winner of 2 players, else the VS table at (4 - players) + placing;
# kinds 0 (more machines), 1 and 6 -> fctiwz((1 + 0.25 * points_bonus) * the cup table); kind 2 -> 0; other kinds ->
# 100; pilot_points[1] = the destroy table at GameRacerResult.destroyed[race] (no bound). The tables are the original's
# word for word: .rodata 0xDB58 s_game_cup_place_points (30 x u16), 0xDB94 s_game_vs_place_points (4), 0xDB9C
# s_game_destroy_points (31 used)
PP_CUP_PLACE = (2500, 2000, 1600, 1200, 1000, 800, 700, 600, 500, 400, 390, 380, 370, 360, 350,
                340, 330, 320, 310, 300, 290, 280, 270, 260, 250, 240, 230, 220, 210, 200)
PP_VS_PLACE = (1500, 1000, 500, 300)
PP_DESTROY = (0, 200, 300, 400, 500, 600, 800, 900, 1000, 1100, 1200, 1400, 1500, 1600, 1700, 1800,
              2000, 2200, 2400, 2600, 2800, 4000, 4200, 4400, 4600, 4800, 6800, 7000, 7200, 7400, 10000)


def pilot_points_placing(kind, placing, players, racers, bonus):
    """pilot_points[0]: `placing` "1".."30", "DQ" or "-" (not placed), the race kind (GameSettings.race_kind), the
    players (GameSettings.players), the racers (GameSettings.racers) and the pilot bonus (points_bonus)."""
    if placing in (PLACING_DQ, PLACING_RUNNING):
        return 0 if kind == 2 else 100
    place = int(placing) - 1
    if kind == 0 and racers <= 4:
        if place == 0 and players == 2:
            return 500
        return PP_VS_PLACE[(4 - players) + place]
    if kind in (0, 1, 6):
        return int((1.0 + 0.25 * bonus) * PP_CUP_PLACE[place])
    if kind == 2:
        return 0
    return 100


def check_pilot_points(res, race, diffs, notes, what):
    """The pilot points of race `race` (0-based) in the print `res` (a "!results" print with the 0.8.0 tail):
    pilot_points[0] and [1] of every racer placed or out of the race in it; a racer still running ("-") is not judged.
    Returns the number of racers checked."""
    head = res.head
    checked = 0
    for racer, r in sorted(res.racers.items()):
        if "pilot_points" not in r:
            diffs.append("%s racer %d: no pilot points in the print (a run before 0.8.0?)" % (what, racer))
            continue
        placing = r["placings"][race]
        if placing == PLACING_RUNNING:
            continue
        want0 = pilot_points_placing(head["kind"], placing, head["players"], head["racers"], head["pilot_bonus"] or 0)
        want1 = PP_DESTROY[min(r["destroyed"][race], 30)]
        checked += 1
        if r["pilot_points"][0] != want0:
            diffs.append("%s racer %d placing %s: pilot points for the placing %d, expected %d" % (
                what, racer, placing, r["pilot_points"][0], want0))
        if r["pilot_points"][1] != want1:
            diffs.append("%s racer %d: pilot points for %d machines destroyed %d, expected %d" % (
                what, racer, r["destroyed"][race], r["pilot_points"][1], want1))
    notes.append("%s: race %d, %d racers' pilot points (placing, machines destroyed) checked" % (what, race + 1,
                                                                                                  checked))
    return checked


def run_pilot_points(args):
    """pilot-points PATH...: every "!results" print with pilot points (0.8.0) in the out.txt files below each PATH (a
    file or a build's tests folder): the rule of the placing and of the machines destroyed for the race the print
    belongs to: its "race R", or --race R. The race counter moves on when a race's result ends, so a print made
    after that (the standings, the next course's intro) still holds the last race's points under the next race's
    number: such a print needs --race (a one-off run of 0.8.0's scaffold: the prints at the result of race 1 of the
    Ruby cup matched the rules for every racer placed, 67 racer lines; one made after the counter moved did not match
    "race 2"). The ghost tests decide which prints of which tests are judged (the GP long tests: "!results=raceN" at
    each race's result, "!results=end" after the cup)."""
    diffs = []
    notes = []
    files = []
    for path in args.paths:
        if os.path.isdir(path):
            for root, _, names in os.walk(path):
                if "out.txt" in names:
                    files.append(os.path.join(root, "out.txt"))
        else:
            files.append(path)
    prints = 0
    for path in sorted(files):
        with open(path, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
        labels = []
        for line in lines:
            m = RESULTS_HEAD_RE.match(line)
            if m and m.group(10) is not None and m.group(1) not in labels:
                labels.append(m.group(1))
        for label in labels:
            if args.label and label != args.label:
                continue
            res = read_results(lines, label)
            if res.head is None:
                continue
            prints += 1
            race = (args.race if args.race else res.head["race"]) - 1
            check_pilot_points(res, race, diffs, notes, "%s results %s" % (path, label))
    for note in notes:
        print("check_rewards: " + note)
    for diff in diffs:
        print("check_rewards: DIFF " + diff)
    if not prints:
        print("check_rewards: no \"!results\" print with pilot points found")
        return 2
    if diffs:
        print("check_rewards: %d differences" % len(diffs))
        return 1
    print("check_rewards: ok (%d prints)" % prints)
    return 0


def pilot_points_self_test(failures):
    """The pilot point rules on made-up prints (the tail of 0.8.0's "!results") and the print's round trip. Returns the
    number of checks."""
    checks = 0
    lines = [
        "results end: kind 1 cup 1 race 5 of 5 class 0 racers 3 players 1 | race order 0 2 1 | total order 0 2 1 | "
        "pilot bonus 0",
        "results end racer 0: P1 machine 4 \"A\" | placings 1 1 1 1 1 | race points 100 100 100 100 100 | points 500 | "
        "total place 1 | destroyed 0 0 0 0 2 | pilot points 2500 300 0 0 1000 500 | win 10000 target 0 speed 0 "
        "specials 1000",
        "results end racer 1: COM machine 0 \"B\" | placings 3 3 3 3 DQ | race points 87 87 87 87 0 | points 348 | "
        "total place 3 | destroyed 0 0 0 0 0 | pilot points 100 0 0 0 0 0 | win 0 target 0 speed 0 specials 0",
        "results end racer 2: COM machine 1 \"C\" | placings 2 2 2 2 2 | race points 93 93 93 93 93 | points 465 | "
        "total place 2 | destroyed 0 0 0 0 30 | pilot points 2000 10000 0 0 -1000 0 | win 0 target 0 speed 0 "
        "specials 0"]
    res = read_results(lines, "end")
    checks += 1
    if res.head is None or len(res.racers) != 3 or res.racers[2].get("pilot_points", [None])[4] != -1000:
        failures.append("pilot points: the 0.8.0 print does not parse")
        return checks
    diffs = []
    check_pilot_points(res, 4, diffs, [], "made-up")
    checks += 1
    if diffs:
        failures.append("pilot points: a right print gives %s" % diffs)
    bad = [line.replace("pilot points 2000 10000", "pilot points 2000 7400") for line in lines]
    diffs = []
    check_pilot_points(read_results(bad, "end"), 4, diffs, [], "made-up")
    checks += 1
    if len(diffs) != 1:
        failures.append("pilot points: a wrong destroy value gives %s" % diffs)
    # the bonus: 1 + 1/4 per step (2500 -> 3125 with bonus 1), VS with 2 players (500 for the winner)
    for args, want in (((1, "1", 1, 30, 1), 3125), ((0, "1", 2, 2, 0), 500), ((0, "2", 2, 2, 0), 300),
                       ((0, "1", 4, 4, 0), 1500), ((0, "4", 4, 4, 0), 300), ((2, "1", 1, 1, 0), 0),
                       ((2, "DQ", 1, 1, 0), 0), ((6, "30", 1, 30, 0), 200)):
        checks += 1
        if pilot_points_placing(*args) != want:
            failures.append("pilot points placing %s: %d, expected %d" % (args, pilot_points_placing(*args), want))
    # an older print (0.7.0, no tail) still parses for the Grand Prix check
    old = [line.split(" | pilot bonus")[0].split(" | destroyed")[0] for line in lines]
    res = read_results(old, "end")
    checks += 1
    if res.head is None or len(res.racers) != 3 or "pilot_points" in res.racers[0]:
        failures.append("pilot points: a 0.7.0 print no longer parses")
    return checks


# ---- expect, coverage, self-test ------------------------------------------------------------------------------------

def parse_class(word):
    names = [c.lower() for c in CLASS_NAMES]
    if word.lower() in names:
        return names.index(word.lower())
    return int(word)


def parse_cup(word):
    if word.lower() in CUP_WORDS:
        return CUP_WORDS[word.lower()]
    return int(word)


def expect_lines(start, cls, cup, place, machine):
    before = Progress(NEW_GAME)
    for word in start.split():
        before.apply_command(word)
    end, given = cup_rewards(before, cls, cup, place - 1, machine)
    return before, end, given


def run_expect(args):
    try:
        before, end, given = expect_lines(args.start, parse_class(args.cls), parse_cup(args.cup), args.place,
                                          args.machine)
    except ValueError as e:
        print("check_rewards: %s" % e)
        return 2
    print("# expect: unlocks before: " + before.text())
    print("# expect: unlocks end: " + end.text())
    print("# (given: %s)" % ", ".join(given))
    return 0


def course_names_from(lines, names):
    for line in lines:
        m = RACE_START_RE.search(line)
        if m:
            names[int(m.group(3))] = m.group(4)


def run_coverage(args):
    pairs = {}
    names = {}
    for root, _, files in os.walk(args.dir):
        if "out.txt" not in files:
            continue
        path = os.path.join(root, "out.txt")
        with open(path, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
        course_names_from(lines, names)
        test = os.path.relpath(root, args.dir)
        current = None
        for line in lines:
            m = RACE_START_RE.search(line)
            if m:
                current = (int(m.group(3)), m.group(5))
                continue
            if line.startswith("race: start:") and "Grand Prix (kind 1)" not in line:
                current = None
            if current and P1_FINISHED_RE.search(line) and "(replay)" not in line:
                pairs.setdefault(current, set()).add(test)
    print("Grand Prix courses raced to the finish by player 1, by class (tests under %s):" % args.dir)
    print("| cup | course | " + " | ".join(CLASS_NAMES) + " |")
    print("|---|---|---|---|---|---|")
    covered = 0
    for cup in range(1, 6):
        for course in CUP_COURSES[cup]:
            cells = []
            for cls_name in CLASS_NAMES:
                tests = sorted(pairs.get((course, cls_name), ()))
                if tests:
                    covered += 1
                    cells.append(tests[0] + (" (+%d)" % (len(tests) - 1) if len(tests) > 1 else ""))
                else:
                    cells.append("-")
            print("| %s | %d %s | %s |" % (CUP_NAMES[cup], course, names.get(course, "?"), " | ".join(cells)))
    print("check_rewards: coverage %d of 100 (course, class) pairs" % covered)
    if args.require is not None and covered < args.require:
        print("check_rewards: DIFF coverage %d below the required %d" % (covered, args.require))
        return 1
    return 0


# The six won cups whose exact progress lines were checked against the original (docs/STATUS.md "Unlock
# conditions"): script, class, cup, machine (all won with Fire Stingray, machine 4).
SELF_TEST_SCRIPTS = (("grand_prix_cup.txt", 0, 1, 4), ("unlock_gp_novice.txt", 0, 1, 4),
                     ("unlock_gp_novice_sixth.txt", 0, 1, 4), ("unlock_gp_diamond.txt", 1, 1, 4),
                     ("unlock_gp_master_class.txt", 2, 1, 4), ("unlock_gp_ending.txt", 3, 1, 4))


def run_self_test(_args):
    here = os.path.dirname(os.path.abspath(__file__))
    failures = []
    checks = 0
    for script, cls, cup, machine in SELF_TEST_SCRIPTS:
        with open(os.path.join(here, script), encoding="utf-8") as f:
            text = f.read()
        b = re.search(r"^# expect: unlocks (?:before|start): (.*)$", text, re.M)
        e = re.search(r"^# expect: unlocks end: (.*)$", text, re.M)
        if not b or not e:
            failures.append("%s: no exact unlocks lines" % script)
            continue
        end, _ = cup_rewards(Progress(b.group(1)), cls, cup, 0, machine)
        checks += 1
        if end.text() != e.group(1).strip():
            failures.append("%s: computed %s, the script has %s" % (script, end.text(), e.group(1).strip()))
    # every ticket bucket of every class and cup
    for rank, bucket in ((0, 0), (1, 1), (2, 2), (3, 3), (8, 3), (9, 4), (18, 4), (19, 5), (29, 5)):
        checks += 1
        if ticket_bucket(rank) != bucket:
            failures.append("ticket bucket of place %d: %d, expected %d" % (rank + 1, ticket_bucket(rank), bucket))
        for cls in range(4):
            for cup in range(1, 6):
                end, _ = cup_rewards(Progress(NEW_GAME), cls, cup, rank, 4)
                checks += 1
                if end.tickets != TICKETS[cls][cup - 1][bucket]:
                    failures.append("tickets class %d cup %d place %d: %d" % (cls, cup, rank + 1, end.tickets))
    new = Progress(NEW_GAME)
    # unit cases of the part rows and the special rules (start commands, class, cup, place, machine, expected parts
    # added, other expectations)
    cases = (
        ("", 0, 1, 1, 4, [18], {}),                                 # Novice win: Rapid Barrel
        ("!part-available=18 !part-available=39 !part-available=58", 0, 4, 1, 4, [6], {}),  # the second row
        ("", 0, 2, 2, 4, [6], {}),                                  # Novice not won: Valiant Jaguar
        ("", 1, 2, 1, 4, [24], {}),                                 # Standard win: Liberty Manta
        ("!part-available=24 !part-available=47 !part-available=74", 1, 1, 1, 4, [18], {}),  # then Rapid Barrel's row
        ("", 1, 1, 5, 4, [12], {}),                                 # Standard not won: Big Tyrant
        ("", 2, 4, 1, 4, [0, 25, 50], {}),                          # Expert Diamond: Brave Eagle set
        ("!part-available=0 !part-available=25 !part-available=50", 2, 4, 1, 4, [24], {}),  # set on sale: level 4
        ("", 3, 4, 1, 6, [24], {"movies": 1 << 6}),                 # Master Diamond: no Brave Eagle set
        ("!cup-cleared=2-0 !cup-cleared=2-1 !cup-cleared=2-2", 2, 4, 1, 4, [0, 25, 50], {"master": 1}),
        ("!cup-cleared=3-0 !cup-cleared=3-1 !cup-cleared=3-2", 2, 4, 1, 4, [0, 25, 50], {"master": 0}),
        ("!cup-cleared=2-1 !cup-cleared=3-2", 3, 1, 1, 2, [23, 36, 60], {"diamond": 1, "movies": 1 << 2}),  # level 5
        ("!cup-cleared=1-0 !cup-cleared=2-1", 3, 3, 1, 2, [24], {"diamond": 1}),           # mixed classes
        ("", 0, 5, 1, 4, [18], {"ax_avail": 0x80000000}),           # AX win: Sonic Oval
        ("", 0, 5, 4, 4, [6], {"ax_avail": 0}),                     # AX not won: no Sonic Oval
        ("!cup-cleared=3-0 !cup-cleared=3-1 !cup-cleared=3-2 !cup-cleared=3-3", 3, 1, 7, 4, [12],
         {"ax_avail": 0x7C000000, "rewards": 4, "movies": 0, "diamond": 0}),  # Master not won after the four
        ("!cup-cleared=3-1 !cup-cleared=3-2 !cup-cleared=3-3", 3, 1, 2, 4, [12],
         {"ax_avail": 0, "rewards": 0}),                            # the four not complete without the win
    )
    for start, cls, cup, place, machine, parts, other in cases:
        before = Progress(NEW_GAME)
        for word in start.split():
            before.apply_command(word)
        end, _ = cup_rewards(before, cls, cup, place - 1, machine)
        added = sorted(n for n in range(75) if (end.parts >> n) & 1 and not (before.parts >> n) & 1)
        checks += 1
        if added != sorted(parts):
            failures.append("parts of '%s' class %d cup %d place %d: %s, expected %s" % (start, cls, cup, place,
                                                                                         added, parts))
        for name, value in other.items():
            checks += 1
            if getattr(end, name) != value:
                failures.append("%s of '%s' class %d cup %d place %d: %s, expected %s" % (
                    name, start, cls, cup, place, getattr(end, name), value))
    # the ranking: more points first, equal points in race order
    checks += 1
    ranks = total_ranking({0: 100, 1: 100, 2: 193, 3: 0}, [1, 0, 2, 3])
    if ranks != {2: 0, 1: 1, 0: 2, 3: 3}:
        failures.append("total ranking with a tie: %s" % ranks)
    # the champion's ending movie by machine (Fire Stingray 4: SGR, Blue Falcon 6: CFL, Golden Fox 2: DSW, Wild Goose
    # 5: PCO, Dark Schneider's machine 30: DBN, machine 40: PEX)
    for machine, code in ((4, "SGR"), (6, "CFL"), (2, "DSW"), (5, "PCO"), (30, "DBN"), (40, "PEX"), (0, "MTG")):
        checks += 1
        if ending_movie_code(machine) != code:
            failures.append("ending movie of machine %d: %s, expected %s" % (machine, ending_movie_code(machine), code))
    # the results rules on a made-up cup of 3 racers: race 1 overwritten by the next course (racer 2 was DQ there, now
    # placed 2nd with 0 points), its print at the result says DQ; race 2 the last race (DQ kept)
    fake = ["results race1: kind 1 cup 1 race 1 of 5 class 0 racers 3 players 1 | race order 0 2 1 | total order 0 2 1",
            "results race1 racer 0: P1 machine 4 \"A\" | placings 1 - - - - | race points 100 0 0 0 0 | points 100 | "
            "total place 1",
            "results race1 racer 1: COM machine 0 \"B\" | placings - - - - - | race points 0 0 0 0 0 | points 0 | "
            "total place 3",
            "results race1 racer 2: COM machine 1 \"C\" | placings DQ - - - - | race points 0 0 0 0 0 | points 0 | "
            "total place 2",
            "results end: kind 1 cup 1 race 2 of 5 class 0 racers 3 players 1 | race order 1 0 2 | total order 0 1 2",
            "results end racer 0: P1 machine 4 \"A\" | placings 1 2 - - - | race points 100 93 0 0 0 | points 193 | "
            "total place 1",
            "results end racer 1: COM machine 0 \"B\" | placings 3 1 - - - | race points 87 100 0 0 0 | points 187 | "
            "total place 2",
            "results end racer 2: COM machine 1 \"C\" | placings 2 DQ - - - | race points 0 0 0 0 0 | points 0 | "
            "total place 3"]
    # (the change to the print after the cup, whether the checker must find a difference)
    variants = ((None, None, False),
                ("placings 2 DQ - - - | race points 0 0", "placings 2 DQ - - - | race points 93 0", True),
                ("placings 3 1 - - - | race points 87 100 0 0 0 | points 187",
                 "placings 3 1 - - - | race points 87 93 0 0 0 | points 180", True),
                # racer 1, still running at race 1's print, went out of the race after it (0 points), and race 2
                # overwrote his DQ with his place in the race order (3): the game's own result, no difference
                ("placings 3 1 - - - | race points 87 100 0 0 0 | points 187",
                 "placings 3 1 - - - | race points 0 100 0 0 0 | points 100", False),
                # ... but neither 0 nor the points of that place: a difference
                ("placings 3 1 - - - | race points 87 100 0 0 0 | points 187",
                 "placings 3 1 - - - | race points 50 100 0 0 0 | points 150", True))
    for case, (bad_old, bad_new, want_diffs) in enumerate(variants):
        lines = [line.replace(bad_old, bad_new) if bad_old and line.startswith("results end") else line
                 for line in fake]
        diffs = []
        per_race = {0: read_results(lines, "race1")}
        check_results(read_results(lines, "end"), per_race, diffs, [])
        checks += 1
        if (len(diffs) > 0) != want_diffs:
            failures.append("results rules, case %d (%s): %s" % (case, "a difference expected" if want_diffs else
                                                                  "no difference expected", diffs))
    # the "!unlocks" text round trip
    checks += 1
    if new.text() != NEW_GAME:
        failures.append("the progress text: %s" % new.text())
    # 0.8.0: the story, time attack and pilot point rules (each area extends its own function)
    checks += story_self_test(failures)
    checks += time_attack_self_test(failures)
    checks += pilot_points_self_test(failures)
    for failure in failures:
        print("check_rewards: self-test DIFF " + failure)
    if failures:
        print("check_rewards: self-test: %d of %d checks failed" % (len(failures), checks))
        return 1
    print("check_rewards: self-test ok (%d checks)" % checks)
    return 0


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="mode", required=True)
    c = sub.add_parser("check")
    c.add_argument("--won", action="store_true")
    c.add_argument("--not-won", action="store_true")
    c.add_argument("--game-over", action="store_true")
    c.add_argument("--end-label", default="end")
    c.add_argument("--results-label", default="end")
    c.add_argument("--parts-machine", action="store_true",
                   help="player 1 drives a garage machine built from parts (0.8.0, check_parts_machine)")
    c.add_argument("out")
    e = sub.add_parser("expect")
    e.add_argument("--start", default="")
    e.add_argument("--class", dest="cls", required=True)
    e.add_argument("--cup", required=True)
    e.add_argument("--place", type=int, default=1)
    e.add_argument("--machine", type=int, default=4)
    v = sub.add_parser("coverage")
    v.add_argument("dir")
    v.add_argument("--require", type=int)
    sub.add_parser("self-test")
    # 0.8.0: story mode, time attack and staff ghosts, pilot points
    se = sub.add_parser("story-expect")
    se.add_argument("--start", default="")
    se.add_argument("--level", required=True)
    se.add_argument("--chapter", type=int, required=True)
    se.add_argument("--then", action="append", default=[], help="LEVEL-CHAPTER: a further clear after the first")
    sc = sub.add_parser("story-check")
    sc.add_argument("--level", required=True)
    sc.add_argument("--chapter", type=int, required=True)
    sc.add_argument("--end-label", default="end")
    sc.add_argument("out")
    sub.add_parser("staff-table")
    tc = sub.add_parser("ta-check")
    tc.add_argument("--end-label", default="end")
    tc.add_argument("out")
    pp = sub.add_parser("pilot-points")
    pp.add_argument("--label")
    pp.add_argument("--race", type=int, help="the race (1..5) the prints' pilot points belong to (default: theirs)")
    pp.add_argument("paths", nargs="+")
    args = parser.parse_args(argv)
    if args.mode == "check":
        return run_check(args)
    if args.mode == "expect":
        return run_expect(args)
    if args.mode == "coverage":
        return run_coverage(args)
    if args.mode == "story-expect":
        return run_story_expect(args)
    if args.mode == "story-check":
        return run_story_check(args)
    if args.mode == "staff-table":
        return run_staff_table(args)
    if args.mode == "ta-check":
        return run_ta_check(args)
    if args.mode == "pilot-points":
        return run_pilot_points(args)
    return run_self_test(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
