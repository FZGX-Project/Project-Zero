/* The diagnostics' view of the game; see diag_game.h. Reads the game's globals and accessors only. */
#include "diag_game.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "dol/modules.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/enemy_ctrl.h"
#include "main/game_c.h"

#define DIAG_SCENES 16

typedef struct DiagScene {
    long frame;
    s16 mode;
    s16 submode;
} DiagScene;

static DiagScene s_diag_scenes[DIAG_SCENES]; /* the last scene changes (ring) */
static int s_diag_scene_count;
static s16 s_diag_mode = -2, s_diag_submode = -2;
static u8 s_diag_race_active;
static u8 s_diag_finished[4]; /* the player's machine completed the race's laps (logged) */
static u8 s_diag_out[4];      /* the player's machine is out of the race (logged) */
static s16 s_diag_player_car[4] = {-1, -1, -1, -1}; /* each player's machine (index), noted when the race starts */

/* What is kept of each player's race while it runs, for the line of a race left unfinished (Retry, Settings, Select
 * Course, Quit): the machine as it was last seen racing (race state SMD_GAME_RACE). Kept as a copy because the
 * machines may already be set up again (countdown) or gone (end of the race scene) when the line is written. */
typedef struct DiagPlayerRace {
    u8 raced;      /* the machine raced since the race or its countdown started (never in the title's races) */
    u8 replay;     /* in a replay */
    s16 machine;   /* Car.machine */
    s32 lap;       /* CarCourse.laps_done, the completed laps */
    s32 laps;      /* the race's laps */
    CarTime timer; /* CarCourse.race_time, the race timer */
    long frame;    /* the frame it was seen */
} DiagPlayerRace;

static DiagPlayerRace s_diag_player_race[4];
static s16 s_diag_race_state = -2; /* game.c's race state g_game_race_state (logged on change in a race scene) */
static long s_diag_race_start_frame = -1;
static long s_diag_frame;

static const char* mode_name(s32 mode) {
    const char* n = mode_get_name(mode);
    return n ? n : "?";
}

static const char* submode_name(s32 submode) {
    const char* n = submode_get_name(submode);
    return n ? n : "?";
}

const char* diag_game_scene(void) {
    static char buf[96];
    snprintf(buf, sizeof buf, "%s / %s", mode_name(g_game_mode), submode_name(g_game_submode));
    return buf;
}

/* The scene code (diag_game.h): mode, submode and race state as 16-bit fields, bit 48 a race runs. The game's
 * globals are read once each (volatile: the watchdog thread reads them while the game thread may write them; a
 * diagnostic, never a decision of the game). */
unsigned long long diag_game_scene_code(void) {
    const u16 mode = (u16)*(volatile s16*)&g_game_mode;
    const u16 submode = (u16)*(volatile s16*)&g_game_submode;
    const unsigned long long active = game_is_race_active() ? 1ull : 0ull;
    /* (the race state only during a race: game.c keeps the last one, or -1, outside races) */
    const u16 state = active ? (u16)*(volatile s16*)&g_game_race_state : (u16)0xFFFF;
    return (unsigned long long)mode | ((unsigned long long)submode << 16) | ((unsigned long long)state << 32) |
           (active << 48);
}

static s16 code_mode(unsigned long long code) { return (s16)(u16)(code & 0xFFFF); }
static s16 code_submode(unsigned long long code) { return (s16)(u16)((code >> 16) & 0xFFFF); }
static s16 code_state(unsigned long long code) { return (s16)(u16)((code >> 32) & 0xFFFF); }
static int code_active(unsigned long long code) { return (int)((code >> 48) & 1); }

int diag_game_scene_code_kind(unsigned long long code) {
    const s16 mode = code_mode(code);
    if (!code_active(code)) return 0;
    if (code_state(code) != SMD_GAME_RACE) return 1;
    /* the title screen's attract race and replays: they race, but nobody plays them */
    return mode == MD_TITLE || mode == MD_REPLAY ? 3 : 2;
}

unsigned long long diag_game_scene_code_settled(unsigned long long code, unsigned long long last) {
    if (code_mode(code) != -1 && code_submode(code) != -1) return code;
    return (code & ~0xFFFFFFFFull) | (last & 0xFFFFFFFFull);
}

static const char* mode_or_dash(s16 mode) { return mode == -1 ? "-" : mode_name(mode); }
static const char* submode_or_dash(s16 submode) { return submode == -1 ? "-" : submode_name(submode); }

void diag_game_scene_code_text(unsigned long long code, char* buf, size_t size) {
    if (size == 0) return;
    if (code_active(code) && code_state(code) >= 0) {
        snprintf(buf, size, "%s / %s, race state %s", mode_or_dash(code_mode(code)), submode_or_dash(code_submode(code)),
                 submode_name(code_state(code)));
    } else {
        snprintf(buf, size, "%s / %s", mode_or_dash(code_mode(code)), submode_or_dash(code_submode(code)));
    }
}

void diag_game_scene_code_change(unsigned long long before, unsigned long long after, char* buf, size_t size) {
    if (size == 0) return;
    buf[0] = '\0';
    if (before == after) return;
    if (code_mode(after) == -1) {
        snprintf(buf, size, "the next scene"); /* (between two modes: the next one's init has not begun) */
    } else if (code_mode(before) != code_mode(after) || code_submode(before) != code_submode(after)) {
        diag_game_scene_code_text(after, buf, size);
    } else if (!code_active(after)) {
        snprintf(buf, size, "no race");
    } else if (code_state(after) >= 0) {
        snprintf(buf, size, "race state %s", submode_name(code_state(after)));
    } else if (code_active(before)) {
        snprintf(buf, size, "race state -");
    } else {
        snprintf(buf, size, "a race");
    }
}

/* GameSettings.race_kind (sel.c: 0 versus, 1 Grand Prix, default time attack, 3 practice / one-player versus, 5 story
 * (story_mode.c), 6 a race that keeps no records: the title's attract race, replays, practice of hidden settings). */
static const char* race_kind_name(u8 kind) {
    switch (kind) {
        case 0: return "Versus";
        case 1: return "Grand Prix";
        case 2: return "Time Attack";
        case 3: return "Practice";
        case 5: return "Story";
        case 6: return "no records (attract race, replay, practice)";
        default: return "?";
    }
}

static const char* cup_name(u8 cup) {
    static const char* const names[] = {"-", "Ruby Cup", "Sapphire Cup", "Emerald Cup", "Diamond Cup", "AX Cup",
                                        "AX Cup (2)"};
    if (cup == 0xFF) return "single course";
    return cup < sizeof names / sizeof names[0] ? names[cup] : "cup ?";
}

static const char* class_name(u8 cls) {
    static const char* const names[] = {"Novice", "Standard", "Expert", "Master"};
    return cls < 4 ? names[cls] : "?";
}

static const char* course_name(u8 course) {
    const char* n = course < COURSE_NAME_NUM ? g_course_names[course][0] : NULL;
    return n ? n : "?";
}

static const char* machine_name(s32 machine, char* buf, size_t size) {
    char name[64];
    if (machine >= 0 && machine < SEL_MACHINE_NUM) {
        car_get_display_name((s16)machine, 0, name);
        snprintf(buf, size, "%s (machine %d)", name, (int)machine);
    } else {
        snprintf(buf, size, "custom machine %d", (int)machine);
    }
    return buf;
}

/* Appends printf output to buf (never past size). */
static void put(char* buf, size_t size, size_t* len, const char* fmt, ...) {
    va_list ap;
    int n;
    if (*len + 1 >= size) return;
    va_start(ap, fmt);
    n = vsnprintf(buf + *len, size - *len, fmt, ap);
    va_end(ap);
    if (n > 0) *len += (size_t)n < size - *len ? (size_t)n : size - *len - 1;
}

static void race_setup_text(char* buf, size_t size, size_t* len) {
    u8 kind = g_game_settings.race_kind;
    u8 cup = g_game_settings.cup;
    s8 racers = *car_debug_ptr_num();
    put(buf, size, len, "%s (kind %u), ", race_kind_name(kind), (unsigned)kind);
    if (cup != 0xFF) put(buf, size, len, "%s race %u, ", cup_name(cup), (unsigned)g_game_settings.cup_race + 1u);
    put(buf, size, len, "course %u \"%s\", %s class, %u laps, %u player(s), %d machines", (unsigned)game_get_course(),
        course_name(game_get_course()), class_name(game_get_class()), (unsigned)g_game_settings.laps,
        (unsigned)g_game_settings.players, (int)racers);
}

/* A race time as the game shows it: M'SS"mmm. */
static const char* time_text(const CarTime* time, char* buf, size_t size) {
    snprintf(buf, size, "%u'%02u\"%03u", (unsigned)time->min, (unsigned)time->sec, (unsigned)time->msec);
    return buf;
}

/* One line per player machine: place, lap, race timer (CarCourse.race_time, the time the HUD counts up), speed,
 * energy. */
static void players_text(char* buf, size_t size, size_t* len) {
    s8 racers = *car_debug_ptr_num();
    s32 i;
    char name[96];
    for (i = 0; i < racers && i < 32; i++) {
        Car* car = car_get(i);
        CarCourse* course = car_get_course(i);
        s32 laps = (s32)g_game_settings.laps;
        s32 lap;
        if (car == NULL || course == NULL || car->player < 0) continue;
        lap = course->laps_done + 1 < laps ? course->laps_done + 1 : laps;
        put(buf, size, len,
            "  P%d %s: place %u of %d, lap %d of %d%s, race timer %u'%02u\"%03u, speed %.1f km/h, energy %.1f%s\n",
            car->player + 1, machine_name(car->machine, name, sizeof name), (unsigned)course->rank + 1u, (int)racers,
            (int)lap, (int)laps, course->laps_done >= laps && laps > 0 ? " (finished)" : "",
            (unsigned)course->race_time.min, (unsigned)course->race_time.sec, (unsigned)course->race_time.msec,
            (double)car->speed, (double)car->energy, (car->flags & CAR_FLAG_CPU) ? " (the computer drives)" : "");
    }
}

/* Notes each player's machine (Car.player = player) when a race starts or starts again (its countdown) and forgets
 * what was logged of the last one. */
static void note_player_cars(void) {
    s8 racers = *car_debug_ptr_num();
    s32 i;
    memset(s_diag_finished, 0, sizeof s_diag_finished);
    memset(s_diag_out, 0, sizeof s_diag_out);
    memset(s_diag_player_race, 0, sizeof s_diag_player_race);
    for (i = 0; i < 4; i++) {
        s_diag_player_car[i] = -1;
    }
    for (i = 0; i < racers && i < 32; i++) {
        Car* car = car_get(i);
        if (car != NULL && car->player >= 0 && car->player < 4) {
            s_diag_player_car[car->player] = (s16)i;
        }
    }
}

/* " (replay)" on the players' race lines of a replay (it shows a recorded race again). */
static const char* replay_tag(void) { return g_game_mode == MD_REPLAY ? " (replay)" : ""; }

static long frames_after_start(long frame) {
    return s_diag_race_start_frame >= 0 ? frame - s_diag_race_start_frame : 0L;
}

/* The line of a player's machine that completed the race. The finish time is CarCourse.total_time: the lap times as
 * the game shows them (each truncated to whole milliseconds by car.c car_time_split) added up with carries
 * (car_time_add). It is the time of the TIME screen's TOTAL, the story's CLEAR TIME, the results table, the ranking
 * and the record (game.c game_copy_player_times, game_store_racer_result). The race timer race_time the HUD counts up
 * is that plus the next lap's part of the crossing frame, 0 to 16 ms more. Then the completed laps in the order of
 * the TIME screen (lap 1 first; CarCourse.lap_times[1] holds the last completed lap and only the last 8 are kept,
 * sel_static_disp.c sel_time_disp_laps) and the best lap (CarCourse.best_lap, 0-based). */
static void log_finished(s32 player, const Car* car, const CarCourse* course, s32 racers, long frame) {
    char line[512];
    char name[96];
    char t[16];
    size_t len = 0;
    s32 done = course->laps_done; /* completed laps: the race's laps, unless the race was ended for the machine */
    s32 k;
    put(line, sizeof line, &len, "race: P%d finished: %s, place %u of %d, finish time %s (", player + 1,
        machine_name(car->machine, name, sizeof name), (unsigned)course->rank + 1u, (int)racers,
        time_text(&course->total_time, t, sizeof t));
    if (done >= 1) {
        put(line, sizeof line, &len, "%s", done > 8 ? "last 8 laps" : "laps");
        for (k = done > 8 ? done - 7 : 1; k <= done; k++) {
          put(line, sizeof line, &len, " %s", time_text(&course->lap_times[done - k + 1], t, sizeof t));
        }
        put(line, sizeof line, &len, ", best lap %u; ", (unsigned)course->best_lap + 1u);
    }
    put(line, sizeof line, &len, "%ld frames after the start)%s\n", frames_after_start(frame), replay_tag());
    printf("%s", line);
}

/* Keeps what the line of a race left unfinished needs while player `player`'s machine races (race state
 * SMD_GAME_RACE). Not in the title's attract race and demos: nobody plays them. */
static void keep_player_race(s32 player, const Car* car, const CarCourse* course, long frame) {
    DiagPlayerRace* pr = &s_diag_player_race[player];
    if (g_game_mode == MD_TITLE) return;
    pr->raced = 1;
    pr->replay = g_game_mode == MD_REPLAY;
    pr->machine = car->machine;
    pr->lap = course->laps_done;
    pr->laps = (s32)g_game_settings.laps;
    pr->timer = course->race_time;
    pr->frame = frame;
}

/* The line of each player's machine that raced since the race or its countdown started but neither completed the
 * race nor went out of it: the race was left (Retry, Settings, Select Course, Quit, the end of the race scene).
 * Written when a new countdown starts or the race scene ends, from what was kept while the machine raced (the frame
 * is the last one it raced); then forgotten. */
static void log_unfinished(void) {
    s32 p;
    for (p = 0; p < 4; p++) {
        const DiagPlayerRace* pr = &s_diag_player_race[p];
        char name[96];
        char t[16];
        s32 lap = pr->lap + 1 < pr->laps ? pr->lap + 1 : pr->laps; /* (as in players_text) */
        if (!pr->raced || s_diag_finished[p] || s_diag_out[p]) {
            continue;
        }
        printf("race: P%d did not finish: %s, lap %d of %d, no finish time (race timer %s; the race was left %ld "
               "frames after the start)%s\n",
               p + 1, machine_name(pr->machine, name, sizeof name), (int)lap, (int)pr->laps,
               time_text(&pr->timer, t, sizeof t), frames_after_start(pr->frame), pr->replay ? " (replay)" : "");
    }
    memset(s_diag_player_race, 0, sizeof s_diag_player_race);
}

static void module_loaded(const char* file_name) { printf("module: %s loaded\n", file_name ? file_name : "?"); }

void diag_game_install(void) { modules_set_load_observer(module_loaded); }

void diag_game_frame(long frame) {
    s_diag_frame = frame;
    /* a scene: mode and submode set (-1 between two of them, while the game changes over) */
    if ((g_game_mode != s_diag_mode || g_game_submode != s_diag_submode) && g_game_mode != -1 && g_game_submode != -1) {
        DiagScene* sc = &s_diag_scenes[s_diag_scene_count++ % DIAG_SCENES];
        printf("scene: %s / %s (was %s / %s)\n", mode_name(g_game_mode), submode_name(g_game_submode),
               s_diag_mode == -2 ? "-" : mode_name(s_diag_mode), s_diag_submode == -2 ? "-" : submode_name(s_diag_submode));
        s_diag_mode = g_game_mode;
        s_diag_submode = g_game_submode;
        sc->frame = frame;
        sc->mode = s_diag_mode;
        sc->submode = s_diag_submode;
    }
    if (game_is_race_active() != s_diag_race_active) {
        s_diag_race_active = game_is_race_active();
        if (s_diag_race_active) {
            char buf[1024];
            size_t len = 0;
            s_diag_race_start_frame = frame;
            note_player_cars();
            race_setup_text(buf, sizeof buf, &len);
            put(buf, sizeof buf, &len, "\n");
            players_text(buf, sizeof buf, &len);
            printf("race: start: %s", buf);
        } else {
            log_unfinished();
            printf("race: end (%ld frames after its start)\n", s_diag_race_start_frame >= 0 ? frame - s_diag_race_start_frame : 0L);
            s_diag_race_start_frame = -1;
            s_diag_race_state = -2;
        }
    }
    if (s_diag_race_active && g_game_race_state != s_diag_race_state && g_game_race_state != -1) {
        /* game.c's race state: the countdown (also of a race started again: Retry, Settings), the race, the result of
         * a finished or of a failed race, GAME OVER, ... */
        if (g_game_race_state == SMD_GAME_RACE_START) {
            log_unfinished(); /* the race before this countdown (Retry, Settings) */
        }
        printf("race: state %s (was %s)", submode_name(g_game_race_state),
               s_diag_race_state < 0 ? "-" : submode_name(s_diag_race_state));
        if (g_game_race_state == SMD_GAME_RACE_START) {
            /* which race: the next one of a cup, or the same one again */
            char buf[512];
            size_t len = 0;
            race_setup_text(buf, sizeof buf, &len);
            printf(": %s", buf);
            note_player_cars();
        }
        printf("\n");
        if (g_game_race_state == SMD_GAME_RACE_START) {
            /* Where the countdown meets the input: the presented frame `frame` in an input script's numbering (it
             * counts from the session's start, the start-up logo's held retraces included, as a problem report's
             * input.txt does), the game's frame counter and the three random seeds (game, computer drivers,
             * effects). A drive a player recorded (a problem report's input.txt) is replayed exactly when the
             * replay prints this line with the same values (docs/DIAGNOSTICS.md). Reads only. */
            printf("race: countdown: presented frame %ld (the input script's numbering), frame counter %ld, seeds "
                   "game 0x%08lx, computer drivers 0x%08lx, effects 0x%08lx\n",
                   frame, (long)g_frame_counter, (unsigned long)g_rand_seed, (unsigned long)enemy_get_rand_seed(),
                   (unsigned long)effect_get_rand_seed());
            /* 0.8.0: each player's balance slider of the machine settings (0..100, what the race's machines were made
             * with: game_get_racer_slider), so a recorded drive's test can set it too (tools/scenario/report_drive.py,
             * "!balance=N"). Reads only. Built first and written with one printf, as the countdown line: stdout is
             * unbuffered (the session log's pipe), so another thread's line cannot land inside it. */
            if (g_game_settings.players > 0) {
                char line[96];
                size_t len = 0;
                u8 p;
                line[0] = '\0';
                put(line, sizeof line, &len, "race: balance slider:");
                for (p = 0; p < g_game_settings.players && p < 4; p++) {
                    put(line, sizeof line, &len, "%s P%u %u", p > 0 ? "," : "", (unsigned)p + 1u,
                        (unsigned)game_get_racer_slider(p));
                }
                printf("%s\n", line);
            }
        }
        s_diag_race_state = g_game_race_state;
    }
    if (s_diag_race_active) {
        /* a player's machine that completed the laps of the race (at the goal game.c hands it to the computer:
         * Car.player is -1 from then on, sometimes from the frame of the last lap on, so the machine noted at the
         * start is watched; CAR_FLAG_FINISHED marks the goal) or that is out of the race (CAR_FLAG_OUT_OF_RACE:
         * retired, destroyed) */
        s8 racers = *car_debug_ptr_num();
        s32 p;
        for (p = 0; p < 4; p++) {
            s32 i = s_diag_player_car[p];
            Car* car = i >= 0 && i < racers ? car_get(i) : NULL;
            CarCourse* course = car != NULL ? car_get_course(i) : NULL;
            char name[96];
            char t[16];
            if (course == NULL || g_game_settings.laps == 0) {
                continue;
            }
            if (!s_diag_finished[p] &&
                (course->laps_done >= (s32)g_game_settings.laps || (car->flags & CAR_FLAG_FINISHED))) {
                s_diag_finished[p] = 1;
                log_finished(p, car, course, racers, frame);
            }
            if (!s_diag_out[p] && !s_diag_finished[p] && (car->flags & CAR_FLAG_OUT_OF_RACE)) {
                /* (the results table says DISQUALIFIED: no finish time) */
                s_diag_out[p] = 1;
                printf(
                    "race: P%d out of the race: %s, lap %d, no finish time (race timer %s; %ld frames after the "
                    "start)%s\n",
                    p + 1, machine_name(car->machine, name, sizeof name), (int)course->laps_done + 1,
                    time_text(&course->race_time, t, sizeof t), frames_after_start(frame), replay_tag());
            }
            if (g_game_race_state == SMD_GAME_RACE) {
                keep_player_race(p, car, course, frame);
            }
        }
    }
}

size_t diag_game_summary(char* buf, size_t size) {
    size_t len = 0;
    int i, first;
    if (size == 0) return 0;
    buf[0] = '\0';
    put(buf, size, &len, "scene: %s\n", diag_game_scene());
    if (game_is_race_active()) {
        put(buf, size, &len, "race: ");
        race_setup_text(buf, size, &len);
        put(buf, size, &len, "; running for %ld frames\n", s_diag_race_start_frame >= 0 ? s_diag_frame - s_diag_race_start_frame : 0L);
        players_text(buf, size, &len);
    } else {
        put(buf, size, &len, "race: none running\n");
    }
    put(buf, size, &len, "the last scene changes:\n");
    first = s_diag_scene_count > DIAG_SCENES ? s_diag_scene_count - DIAG_SCENES : 0;
    for (i = first; i < s_diag_scene_count; i++) {
        const DiagScene* sc = &s_diag_scenes[i % DIAG_SCENES];
        put(buf, size, &len, "  frame %ld: %s / %s\n", sc->frame, mode_name(sc->mode), submode_name(sc->submode));
    }
    return len;
}
