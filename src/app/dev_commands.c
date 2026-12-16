/* Development commands of input scripts that change the game's state (main.cpp, "!name" words of
 * src/app/input_script.h). They exist only for test scenarios: the game never runs them, and a normal
 * start without --input cannot reach them. */
#include "main/_prolog.h"
#include "main/spline.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/archive.h"
#include "sel/sel.h"
#include "main/sound.h"
#include "main/ghost.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "dol/main.h"
#include "dol/main_data.h"
#include "dolphin/ar.h"
#include "dolphin/gx.h"
#include "dolphin/vi.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* "!unlock-all": everything the game unlocks by playing - all pilots and custom parts, every story
 * chapter on all three difficulties, the Diamond Cup, the Master class, the six AX courses (so the AX
 * cup), every pilot's ending movie (pilot profiles) and the most tickets. It changes only the game
 * progress in memory (g_game_progress), through the game's own progress functions, without the
 * "now unlocked" notices; the game saves it with its next save of the game data. Menus read the
 * progress when they open, so run it before entering the menu that should show the new items (for
 * example at the mode select, after the game data was loaded). */
void dev_unlock_all(void) {
    s16 i;
    u8 difficulty;
    u8 chapter;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        progress_unlock_pilot(i);
        progress_unlock_ending_movie(i);
    }
    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        progress_unlock_part(i);
    }
    for (difficulty = 0; difficulty < PROGRESS_STORY_DIFFICULTY_NUM; difficulty++) {
        for (chapter = 0; chapter < PROGRESS_STORY_CHAPTER_NUM; chapter++) {
            progress_unlock_story_chapter(difficulty, chapter);
        }
    }
    progress_unlock_diamond_cup();
    progress_clear_diamond_cup_notice();
    progress_unlock_master_class();
    progress_clear_master_class_notice();
    /* AX course n (0..5) bought: bit (0x80000000 >> n) of GameProgress.ax_courses (progress_is_ax_course_unlocked) */
    for (i = 0; i < 6; i++) {
        g_game_progress.ax_courses |= 0x80000000u >> i;
    }
    progress_set_tickets(PROGRESS_TICKETS_MAX);
}

/* "!tickets=N": sets the ticket count (the shop's currency, at most PROGRESS_TICKETS_MAX) to N, for scenarios that
 * buy in the F-ZERO shop without first winning the tickets in hours of races. Like "!unlock-all" it changes only
 * g_game_progress; the shop reads it when it opens. */
void dev_set_tickets(u32 tickets) { progress_set_tickets(tickets); }

/* "!unlock-diamond-cup": only the Diamond Cup of "!unlock-all" (normally won by playing the other three cups), without
 * its "now unlocked" notice; for scenarios that need its menus (e.g. its records page) but check nothing that depends
 * on how it was unlocked. */
void dev_unlock_diamond_cup(void) {
    progress_unlock_diamond_cup();
    progress_clear_diamond_cup_notice();
}

/* "!progress" / "!progress=LABEL": prints the part of the game progress the F-ZERO shop sells from (the button codes
 * of the shop top change it, customize.c customize_shop_apply_code): pilots / machines and custom parts sold
 * (available), bought (unlocked) and marked new, the AX courses bought and sold, the sound items (reward_flags) and
 * cover versions bought (bgm_unlocked), and the tickets. One line "progress[ LABEL]: ...", hexadecimal, for scenario
 * logs and their "# expect:" lines (tests/scenarios/run_scenario.cmake). */
void dev_print_progress(const char* label) {
    printf("progress%s%s: pilots avail %016llx unlocked %016llx new %016llx | parts avail %016llx %016llx "
           "unlocked %016llx %016llx new %016llx %016llx | ax %08x ax_avail %08x | rewards %08x bgm %08x | "
           "tickets %u\n",
           label[0] != '\0' ? " " : "", label, (unsigned long long)g_game_progress.pilots_available,
           (unsigned long long)g_game_progress.pilots_unlocked, (unsigned long long)g_game_progress.pilots_new,
           (unsigned long long)g_game_progress.parts_available[0],
           (unsigned long long)g_game_progress.parts_available[1],
           (unsigned long long)g_game_progress.parts_unlocked[0],
           (unsigned long long)g_game_progress.parts_unlocked[1], (unsigned long long)g_game_progress.parts_new[0],
           (unsigned long long)g_game_progress.parts_new[1], (unsigned)g_game_progress.ax_courses,
           (unsigned)g_game_progress.ax_courses_available, (unsigned)g_game_progress.reward_flags,
           (unsigned)g_game_progress.bgm_unlocked, (unsigned)g_game_progress.tickets);
    fflush(stdout);
}

/* "!music" / "!music=LABEL": prints which cover version the next race plays (archive.c sel_update_bgm_alt: Z on the
 * course screen of a Mute City / Big Blue course once "Sounds of MUTE CITY" / "Sounds of BIG BLUE" was bought in the
 * shop): one line "music[ LABEL]: cover mute city N big blue N" (1: the cover, sound.c secret_mc.adx /
 * secret_bb.adx). */
void dev_print_music(const char* label) {
    printf("music%s%s: cover mute city %u big blue %u\n", label[0] != '\0' ? " " : "", label,
           (unsigned)g_sel_bgm_alt_a, (unsigned)g_sel_bgm_alt_b);
    fflush(stdout);
}

/* "!records-panel" / "!records-panel=LABEL": prints whether the records screen (TIME ATTACK > RECORDS, sel.c
 * sel_record_update) shows the internet ranking password panel that the button code of the course's cup opens: one
 * line "records-panel[ LABEL]: N" (0 also outside the records screen). */
void dev_print_records_panel(const char* label) {
    const SelSceneWork* base = (const SelSceneWork*)g_race_setup.scene_work;
    u32 shown = 0;

    if (g_game_submode == SMD_SEL_RECORD && base != NULL) {
        shown = base->show_password;
    }
    printf("records-panel%s%s: %u\n", label[0] != '\0' ? " " : "", label, (unsigned)shown);
    fflush(stdout);
}

/* "!captions" / "!captions=LABEL": the caption option of the movies (spline.c progress_get_captions; Z toggles it while
 * a movie plays, movie.c movie_mpeg_update, and in the interviews): one line "captions[ LABEL]: N" (1: on). */
void dev_print_captions(const char* label) {
    printf("captions%s%s: %d\n", label[0] != '\0' ? " " : "", label, (int)progress_get_captions());
    fflush(stdout);
}

static Car* dev_wait_player1_car(s32* index);

/* Player 1's machine of the current race, NULL outside a race. */
static Car* dev_player1_car(void) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 i;

    if (cars == NULL || game_get_race_kind() == 0xFF) {
        return NULL;
    }
    for (i = 0; i < num; i++) {
      if (cars[i].player == 0) {
        return &cars[i];
      }
    }
    return NULL;
}

/* "!spares" / "!spares=LABEL": the spare machines of a Grand Prix (game.c game_get_spare_machines:
 * GameSettings.spare_machines, -1 outside a cup race), the machines player 1 destroyed in this race (Car.ko_count) and
 * the five-knock-out bonus of the race attempt (GameSettings.ko_bonus_count: knock-outs / 5 when the bonus was given,
 * game.c main_rel 0x32A40): one line "spares[ LABEL]: N ko K bonus B rivals R" (R: computer machines still in the race,
 * not CAR_FLAG_OUT_OF_RACE). */
void dev_print_spares(const char* label) {
    const Car* car = dev_player1_car();
    const Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 rivals = 0;
    s32 i;

    for (i = 0; cars != NULL && car != NULL && i < num; i++) {
        if ((cars[i].flags & CAR_FLAG_CPU) && !(cars[i].flags & CAR_FLAG_OUT_OF_RACE)) {
            rivals++;
        }
    }
    printf("spares%s%s: %d ko %d bonus %u rivals %d\n", label[0] != '\0' ? " " : "", label,
           (int)game_get_spare_machines(), car != NULL ? (int)car->ko_count : -1,
           (unsigned)g_game_settings.ko_bonus_count, (int)rivals);
    fflush(stdout);
}

/* "!car" / "!car=LABEL": player 1's machine (also while the computer drives it: "!autopilot", after the goal): its
 * speed (Car.speed, km/h, as the HUD shows it), the lap and the distance into the lap (course units), its height
 * (Car.pos.y), whether it drives the wrong way (CarCourse.wrong_way: the blinking "REVERSE" sign) and its energy
 * (Car.energy): one line "car[ LABEL]: speed S lap L distance D height H wrong way W energy E" ("car[ LABEL]: -"
 * outside a race). For scenarios of driving techniques and race mishaps (docs/STATUS.md "Hidden features and
 * techniques"). */
void dev_print_car(const char* label) {
    s32 index = -1;
    const Car* car = dev_wait_player1_car(&index);

    if (car == NULL) {
        printf("car%s%s: -\n", label[0] != '\0' ? " " : "", label);
    } else {
        const CarCourse* course = car_get_course(index);

        printf("car%s%s: speed %.1f lap %d distance %.1f height %.1f wrong way %d energy %.1f\n",
               label[0] != '\0' ? " " : "", label, (double)car->speed, (int)car_get_lap(index),
               (double)car_get_lap_distance(index), (double)car->pos.y, course != NULL ? (int)course->wrong_way : 0,
               (double)car->energy);
    }
    fflush(stdout);
}

/* "!record" / "!record=LABEL": the time attack record of the race's course (game.c g_game_record: the ranking of 10
 * times, fastest first) and where the time of the last time attack is in it (GameSettings.results[0].time[0], the time
 * game_record_time_attack puts into the ranking at the goal; the name entry names it): one line "record[ LABEL]: best
 * M'SS"mmm (machine N) | last time attack M'SS"mmm: place P of 10" (place "-": not in the ranking; "record[ LABEL]: -"
 * without a record). For scenarios that check a new record (tests/scenarios/time_attack_ghost.txt). */
void dev_print_record(const char* label) {
    const ProgressRecord* record = g_game_record;
    const char* space = label[0] != '\0' ? " " : "";
    u32 time = g_game_settings.results[0].time[0];
    s32 place = -1;
    s32 i;

    if (record == NULL) {
        printf("record%s%s: -\n", space, label);
        fflush(stdout);
        return;
    }
    for (i = 0; i < PROGRESS_RECORD_RANK_NUM; i++) {
        if (record->ranking[i].time == time) {
            place = i + 1;
            break;
        }
    }
    printf("record%s%s: best %u'%02u\"%03u (machine %u) | last time attack %u'%02u\"%03u: place ", space, label,
           (unsigned)(record->ranking[0].time >> 20), (unsigned)((record->ranking[0].time >> 12) & 0xFF),
           (unsigned)(record->ranking[0].time & 0xFFF), (unsigned)record->ranking[0].machine, (unsigned)(time >> 20),
           (unsigned)((time >> 12) & 0xFF), (unsigned)(time & 0xFFF));
    if (place > 0) {
        printf("%d of %d\n", (int)place, (int)PROGRESS_RECORD_RANK_NUM);
    } else {
        printf("- of %d\n", (int)PROGRESS_RECORD_RANK_NUM);
    }
    fflush(stdout);
}

/* "!rivals-energy=N": every machine the computer drives (CAR_FLAG_CPU) gets N energy (Car.energy), for scenarios that
 * knock rivals out with attacks (game.c's bonus spare machine for five knock-outs in one race) without first wearing
 * down 29 machines; the knock-outs themselves still happen in the race (stcoli.c coli_car_ko_bonus). */
void dev_set_rivals_energy(u32 energy) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 i;

    if (cars == NULL) {
        return;
    }
    for (i = 0; i < num; i++) {
        if (cars[i].flags & CAR_FLAG_CPU) {
          cars[i].energy = (f32)energy;
        }
    }
}

/* "!standings" / "!standings=LABEL": the total ranking of the race's players or racers as game.c computes it for the
 * total ranking screens (game_calc_total_ranking: GameSettings.total_order; a VS battle ranks only the players, by
 * their points GameSettings.vs_points of the races since the battle began; a Grand Prix all racers by
 * GameRacerResult.points): one line "standings[ LABEL]: 1. P2 Golden Fox 10, 2. P1 Wild Goose 5" (place,
 * player - "COM" for a computer racer -, machine, points; "standings[ LABEL]: -" outside a race). For the result
 * checks of the VS scenarios (tests/scenarios/versus_*.txt). */
void dev_print_standings(const char* label) {
    const char* space = label[0] != '\0' ? " " : "";
    s32 versus = g_game_settings.race_kind == GAME_RACE_KIND_VS; /* a VS battle */
    s32 count = versus ? (s32)g_game_settings.players : (s32)g_game_settings.racers;
    char name[64];
    s32 rank;

    if (!game_is_race_active() || count <= 0) {
        printf("standings%s%s: -\n", space, label);
        fflush(stdout);
        return;
    }
    printf("standings%s%s: ", space, label);
    for (rank = 0; rank < count && rank < GAME_RACER_RESULT_NUM; rank++) {
        u8 racer = g_game_settings.total_order[rank];
        const GameRacerResult* result = racer < GAME_RACER_RESULT_NUM ? &g_game_settings.results[racer] : NULL;
        u32 points = versus && racer < 4 ? g_game_settings.vs_points[racer] : result != NULL ? result->points : 0;

        name[0] = '\0';
        if (result != NULL && result->machine < SEL_MACHINE_NUM) {
            car_get_display_name((s16)result->machine, 0, name);
        }
        if (racer < g_game_settings.players) {
            printf("%s%d. P%d %s %u", rank > 0 ? ", " : "", (int)rank + 1, (int)racer + 1, name, (unsigned)points);
        } else {
            printf("%s%d. COM %s %u", rank > 0 ? ", " : "", (int)rank + 1, name, (unsigned)points);
        }
    }
    printf("\n");
    fflush(stdout);
}

/* "!ko=N": player 1's knock-outs in the current race (Car.ko_count, at most 30), for scenarios that check what the game
 * does with them (game.c's bonus spare machine at five) without first knocking out that many rivals; the next knock-out
 * still happens in the race (stcoli.c coli_car_ko_bonus). */
void dev_set_ko(u32 count) {
    Car* car = dev_player1_car();

    if (car != NULL) {
      car->ko_count = (u8)(count > 30 ? 30 : count);
    }
}

/* "!bgm": the music stream player of the game (sound.c g_sound_streams->adxt[0]); main.cpp prints the file it plays. */
void* dev_music_player(void) { return g_sound_streams != NULL ? (void*)g_sound_streams->adxt[0] : NULL; }

/* "!autopilot" / "!autopilot-off": the computer drives player 1 through every race, the way scripts do it by hand
 * with the original's debug keys (car.c: "!debug-keys P2:X" after the start, "!debug-keys-return P2:X" on the final
 * straight - a machine the computer drives over the line does not finish the player's race, car.h
 * CAR_DEBUG_KEYS_RETURN_ONLY). main.cpp calls dev_autopilot_frame once per presented frame while it is on; the result
 * is a debug key mode (DEV_AUTOPILOT_KEYS) for which main.cpp presses X on controller 2 (CAR_DEBUG_KEYS_ON: hand
 * player 1's machine to the computer; CAR_DEBUG_KEYS_RETURN_ONLY: give it back; it asks again until the machine
 * changed hands) and DEV_AUTOPILOT_HOLD_A: hold A on controller 1. Player 1 gets his machine back less than
 * DEV_AUTOPILOT_RETURN_DISTANCE before the line of the final lap and accelerates (A) until he is over it; a machine
 * that is out of the race goes back to him at once. Lets a script run whole cups without timing each race's finish.
 * The original's debug keys are on for one frame at each press: get_line.c then prints player 1's position on the
 * course for that frame (game.c calls get_line_record while they are on). */
#define DEV_AUTOPILOT_RETURN_DISTANCE 400.0f
#define DEV_AUTOPILOT_KEYS 3
#define DEV_AUTOPILOT_HOLD_A 4

/* player 1's machine of the current race (index into the machines; -1: not known yet) */
static s32 s_dev_autopilot_car = -1;

void dev_autopilot_reset(void) { s_dev_autopilot_car = -1; }

s32 dev_autopilot_frame(void) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 laps = game_get_laps();
    s32 i;
    s32 final_straight;
    s32 out;
    Car* car;

    /* only in a race of the game mode or of the story mode (which runs its races with game.c, game_sub_start), not in
     * other scenes with machines (e.g. the winner ceremony) */
    if (laps == 0 || cars == NULL || (g_game_mode != MD_GAME && g_game_mode != MD_STORY) ||
        (g_game_race_state != SMD_GAME_RACE_START && g_game_race_state != SMD_GAME_RACE)) {
        dev_autopilot_reset();
        return 0;
    }
    if (s_dev_autopilot_car < 0 || s_dev_autopilot_car >= num) {
        s_dev_autopilot_car = -1;
        for (i = 0; i < num; i++) {
          if (cars[i].player == 0) {
            s_dev_autopilot_car = i;
            break;
          }
        }
        if (s_dev_autopilot_car < 0) {
            return 0;
        }
    }
    car = &cars[s_dev_autopilot_car];
    final_straight = car_get_lap(s_dev_autopilot_car) >= laps - 1 &&
                     car_get_lap_distance(s_dev_autopilot_car) >
                         car_get_lap_length(s_dev_autopilot_car) - DEV_AUTOPILOT_RETURN_DISTANCE;
    out = (car->flags & CAR_FLAG_OUT_OF_RACE) != 0; /* out of the race (game.c game_car_stopped) */
    if (car->player == 0) {
      /* player 1 drives: to the computer once the race runs (after the countdown, when the machine takes
       * controls) until the final straight, then over the line */
      if (!final_straight && car_get_lap(s_dev_autopilot_car) < laps && g_game_race_state == SMD_GAME_RACE &&
          !(car->flags & CAR_FLAG_NO_INPUT) && !out) {
        return CAR_DEBUG_KEYS_ON;
      }
      if (final_straight && car_get_lap(s_dev_autopilot_car) == laps - 1) {
        return DEV_AUTOPILOT_HOLD_A;
      }
      return 0;
    }
    if (car->player == -1 && (car->flags & CAR_FLAG_CPU) &&
        ((final_straight && car_get_lap(s_dev_autopilot_car) == laps - 1) || out)) {
      /* the computer drives it (the debug keys): back to player 1 on the final straight, or at once when the machine
       * is out of the race (fell off, destroyed): game.c counts only a player's machine as a player who stopped
       * racing, so the race of a machine without player never ends (no fail result) */
      return CAR_DEBUG_KEYS_RETURN_ONLY;
    }
    return 0;
}

/* ---- unlock conditions (docs/STATUS.md "Unlock conditions") ---------------------------------------------------- */

/* "!unlocks" / "!unlocks=LABEL": the part of the game progress that the Grand Prix, story mode and time attack rewards
 * change (game.c game_cup_rewards, game_notice_setup, game_record_time_attack; story_mode.c story_next_init): one line
 * "unlocks[ LABEL]: cups N S E M diamond D master M | story unlocked U0 U1 U2 cleared C0 C1 C2 available A new W |
 * movies MASK | staff FLAGS | parts avail P0 P1 | pilots avail Q | ax A ax_avail B | rewards R | tickets T" -
 * cups: GameProgressExtra.cups_cleared per class (Novice, Standard, Expert, Master; bit 1 << cup, Ruby = bit 0),
 * diamond / master: the PROGRESS_UNLOCK_* bits, story: the bit sets of the three difficulties (0x8000 >> chapter),
 * movies: bit n = pilot n's ending movie, staff: the 30 bytes GameProgress.staff_ghost_flags (GHOST_STAFF_FLAG_*, two
 * hexadecimal digits per course: cup 1 courses 1-6, cup 2 ...), the rest as in "!progress". */
void dev_print_unlocks(const char* label) {
    const GameProgressExtra* extra = &g_game_progress.extra;
    unsigned long long movies = 0;
    char staff[sizeof(g_game_progress.staff_ghost_flags) * 2 + 1];
    u32 i;

    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        if (extra->ending_movie[i] != 0) {
            movies |= 1ull << i;
        }
    }
    for (i = 0; i < sizeof(g_game_progress.staff_ghost_flags); i++) {
        snprintf(&staff[i * 2], 3, "%02x", (unsigned)g_game_progress.staff_ghost_flags[i]);
    }
    printf("unlocks%s%s: cups %02x %02x %02x %02x diamond %u master %u | story unlocked %04x %04x %04x cleared %04x "
           "%04x %04x available %04x new %04x | movies %011llx | staff %s | parts avail %016llx %016llx | pilots avail "
           "%016llx | ax %08x ax_avail %08x | rewards %08x | tickets %u\n",
           label[0] != '\0' ? " " : "", label, (unsigned)extra->cups_cleared[0], (unsigned)extra->cups_cleared[1],
           (unsigned)extra->cups_cleared[2], (unsigned)extra->cups_cleared[3], (unsigned)extra->diamond_cup,
           (unsigned)extra->master_class, (unsigned)g_game_progress.story[0].chapters_unlocked,
           (unsigned)g_game_progress.story[1].chapters_unlocked, (unsigned)g_game_progress.story[2].chapters_unlocked,
           (unsigned)g_game_progress.story[0].chapters_cleared, (unsigned)g_game_progress.story[1].chapters_cleared,
           (unsigned)g_game_progress.story[2].chapters_cleared, (unsigned)g_game_progress.story[0].chapters_available,
           (unsigned)g_game_progress.story[0].chapters_new, movies, staff,
           (unsigned long long)g_game_progress.parts_available[0],
           (unsigned long long)g_game_progress.parts_available[1],
           (unsigned long long)g_game_progress.pilots_available, (unsigned)g_game_progress.ax_courses,
           (unsigned)g_game_progress.ax_courses_available, (unsigned)g_game_progress.reward_flags,
           (unsigned)g_game_progress.tickets);
    fflush(stdout);
}

/* "!rivals-weak=N": while a race runs, the computer rivals (CAR_FLAG_NOT_PLAYER: not player 1's machine, also while
 * "!autopilot" lets the computer drive that one) have at most N energy (0: off); for scenarios that need player 1
 * (driven by "!autopilot") to win a Grand Prix in the higher classes, whose rivals the computer-driven player cannot
 * beat: weak rivals drop out at the first hit, the results and the rewards are then the game's own (game.c
 * game_calc_total_ranking, game_cup_rewards; docs/STATUS.md "Unlock conditions"). Since 0.8.0 also in the races of the
 * story mode (MD_STORY, which runs its races with game.c), so that a scenario can clear a chapter whose rivals the
 * computer-driven player cannot beat and check the chapter's rewards (story_mode.c story_next_init); such a scenario
 * says so in its header, as the Grand Prix ones do. */
static u32 s_dev_rivals_weak = 0;

static void dev_note_player_cars(void);

/* Called once per presented frame by main.cpp while an input script runs. */
void dev_frame(void) {
    Car* cars;
    s32 num;
    s32 i;

    dev_note_player_cars();
    if (s_dev_rivals_weak == 0 || (g_game_mode != MD_GAME && g_game_mode != MD_STORY) ||
        (g_game_race_state != SMD_GAME_RACE_START && g_game_race_state != SMD_GAME_RACE)) {
        return;
    }
    cars = car_get_cars_debug();
    num = *car_debug_ptr_num();
    for (i = 0; cars != NULL && i < num; i++) {
      if ((cars[i].flags & CAR_FLAG_NOT_PLAYER) && cars[i].energy > (f32)s_dev_rivals_weak) {
        cars[i].energy = (f32)s_dev_rivals_weak;
      }
    }
}

/* Reads "A-B" (two decimal numbers) after `prefix` in `command`; 1 on success. */
static s32 dev_parse_pair(const char* command, const char* prefix, u32* a, u32* b) {
    unsigned x;
    unsigned y;
    char end;
    size_t n = strlen(prefix);

    if (strncmp(command, prefix, n) != 0 || sscanf(command + n, "%u-%u%c", &x, &y, &end) != 2) {
        return 0;
    }
    *a = x;
    *b = y;
    return 1;
}

/* Reads one decimal number after `prefix` in `command`; 1 on success. */
static s32 dev_parse_number(const char* command, const char* prefix, u32* a) {
    unsigned x;
    char end;
    size_t n = strlen(prefix);

    if (strncmp(command, prefix, n) != 0 || sscanf(command + n, "%u%c", &x, &end) != 1) {
        return 0;
    }
    *a = x;
    return 1;
}

/* ---- the Grand Prix checks of the mega testing (0.7.0; docs/STATUS.md "Checklist (phase 6)") -------------------- */

/* "!ax-course=N": AX course N (0 Sonic Oval, 1 Screw Drive .. 5 Spiral) bought, as buying it in the F-ZERO shop does
 * (bit 0x80000000 >> N of GameProgress.ax_courses, progress_is_ax_course_unlocked; "!unlock-all" buys all six the same
 * way). The Grand Prix offers the AX cup once courses 1-5 are bought (spline.c progress_is_ax_cup_available, sel.c
 * sel_cup_is_open), so a scenario can open it without "!unlock-all", which puts every part on sale and would hide the
 * cup's part reward. Run it before the cup menu opens. */
static void dev_buy_ax_course(u32 course) { g_game_progress.ax_courses |= 0x80000000u >> course; }

/* The placing of a racer in one race as "!results" prints it: 1..30, "DQ" (disqualified: out of the race, no points)
 * or "-" (still running, or the race not run yet). */
static const char* dev_placing_text(u8 placing, char* buf, size_t size) {
    if (placing == GAME_RACER_PLACING_DISQUALIFIED) {
        return "DQ";
    }
    if (placing == GAME_RACER_PLACING_RUNNING) {
        return "-";
    }
    snprintf(buf, size, "%u", (unsigned)placing + 1u);
    return buf;
}

/* "!results" / "!results=LABEL": the cup results as game.c keeps them (GameSettings.results, game_store_racer_result,
 * game_race_result_exit, game_calc_total_ranking), for an independent check of the race points, the totals and the
 * total ranking (tests/scenarios/check_rewards.py). Reads only. One header line
 * "results[ LABEL]: kind K cup C race R of 5 class L racers N players P | race order I I ... | total order I I ..."
 * (K: GameSettings.race_kind, the race kind, 1 = Grand Prix; C: GameSettings.cup, 1 Ruby .. 5 AX, 255 a single
 * course; R: the race of the cup being run, GameSettings.cup_race + 1; L: the class, 0 Novice .. 3 Master; race order:
 * the racers (car indexes) by their place in the race, GameSettings.rank_order, by which equal totals are ordered;
 * total order: GameSettings.total_order, the last total ranking the game computed), then one line per racer
 * "results[ LABEL] racer I: P1|COM machine M "NAME" | placings A B C D E | race points A B C D E | points T | total place
 * K" (placings 1..30, DQ or -, per race of the cup; race points per race; points: GameRacerResult.points; total place:
 * GameRacerResult.prev_rank + 1). "results[ LABEL]: -" when no race was set up. Inside a cup race the last race's values
 * are complete only after its result (game_race_result_exit gives the racers still running their places); after the
 * cup (MD_WINNING, the notices, the mode select) they are what game_cup_rewards ranked by.
 * Since 0.8.0 (the pilot points, docs/STATUS.md "Checklist (phase 6)" PP-01) the header line ends with "| pilot bonus
 * B" (GameSettings.points_bonus: the placing, win and target pilot points are 1 + B / 4 times larger) and each racer
 * line with "| destroyed A B C D E | pilot points P0 P1 P2 P3 P4 P5 | win W target T speed S specials X": the machines
 * he destroyed per race (GameRacerResult.destroyed) and the pilot points of the LAST race game.c computed them for
 * (game_calc_pilot_points at the racer's result; game_create_cars clears them when it makes machines:
 * pilot_points[0..5] the placing, the machines destroyed, the time against the target, -, the safe driving, the
 * booster; win_points the win, target_points the target time beaten, speed_points the top speed, special_points the
 * specials; the s16 ones signed). */
static void dev_print_results(const char* label) {
    const char* sep = label[0] != '\0' ? " " : "";
    s32 racers = (s32)g_game_settings.racers;
    char name[64];
    char placing[8];
    s32 i;
    s32 r;

    if (racers <= 0 || racers > GAME_RACER_RESULT_NUM) {
        printf("results%s%s: -\n", sep, label);
        fflush(stdout);
        return;
    }
    printf("results%s%s: kind %u cup %u race %u of %d class %u racers %d players %u | race order", sep, label,
           (unsigned)g_game_settings.race_kind, (unsigned)g_game_settings.cup, (unsigned)g_game_settings.cup_race + 1u,
           (int)GAME_RACER_RACE_NUM, (unsigned)game_get_class(), (int)racers, (unsigned)g_game_settings.players);
    for (i = 0; i < racers; i++) {
        printf(" %u", (unsigned)g_game_settings.rank_order[i]);
    }
    printf(" | total order");
    for (i = 0; i < racers; i++) {
        printf(" %u", (unsigned)g_game_settings.total_order[i]);
    }
    printf(" | pilot bonus %u\n", (unsigned)g_game_settings.points_bonus);
    for (i = 0; i < racers; i++) {
        const GameRacerResult* result = &g_game_settings.results[i];

        name[0] = '\0';
        if (result->machine < SEL_MACHINE_NUM) {
            car_get_display_name((s16)result->machine, 0, name);
        }
        if (i < (s32)g_game_settings.players) {
            printf("results%s%s racer %d: P%d machine %u \"%s\" | placings", sep, label, (int)i, (int)i + 1,
                   (unsigned)result->machine, name);
        } else {
            printf("results%s%s racer %d: COM machine %u \"%s\" | placings", sep, label, (int)i,
                   (unsigned)result->machine, name);
        }
        for (r = 0; r < GAME_RACER_RACE_NUM; r++) {
            printf(" %s", dev_placing_text(result->placing[r], placing, sizeof placing));
        }
        printf(" | race points");
        for (r = 0; r < GAME_RACER_RACE_NUM; r++) {
            printf(" %u", (unsigned)result->race_points[r]);
        }
        printf(" | points %u | total place %u | destroyed", (unsigned)result->points, (unsigned)result->prev_rank + 1u);
        for (r = 0; r < GAME_RACER_RACE_NUM; r++) {
            printf(" %u", (unsigned)result->destroyed[r]);
        }
        printf(" | pilot points");
        for (r = 0; r < 6; r++) {
            printf(" %d", (int)(s16)result->pilot_points[r]);
        }
        printf(" | win %u target %u speed %d specials %d\n", (unsigned)result->win_points,
               (unsigned)result->target_points, (int)(s16)result->speed_points, (int)(s16)result->special_points);
    }
    fflush(stdout);
}

/* ---- the race captures of the Master-class staff roll (0.6.0; docs/DIAGNOSTICS.md "Race captures") -------------- */

/* A capture is a copy of the race picture at half size, 320 x 224 GX_TF_I8 texels in the GX tile layout (blocks of
 * 8 x 4 texels, 71680 bytes), that game.c game_event_capture_store reads back from the GPU (GXPortCopyToMemory) and
 * sends to ARAM, slot after slot from 0xF24000 (game_get_capture_aram_addr: the next slot); the ending movie's
 * CAP01..CAP06 screens draw slots 0..5 when the slot is below the count (movie.c). */
#define DEV_CAPTURE_WIDTH 320
#define DEV_CAPTURE_HEIGHT 224

/* main.cpp: writes `grey` (width x height bytes, one per pixel, as an RGB picture) as the PNG file `name` of the
 * --dump folder (else the save folder); 1 when it was written. */
s32 dev_write_grey_png(const char* name, const u8* grey, s32 width, s32 height);

/* SHA-256 (FIPS 180-4) of `size` bytes as 64 hexadecimal digits, so that a slot's bytes can be checked with any
 * SHA-256 tool (Python's hashlib.sha256 of the slot's 71680 bytes). */
static const u32 s_dev_sha256_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
    0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
    0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
    0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2};

static u32 dev_ror(u32 x, u32 n) { return (x >> n) | (x << (32 - n)); }

/* One 64-byte block into the state `h`. */
static void dev_sha256_block(u32 h[8], const u8* p) {
    u32 w[64];
    u32 v[8];
    u32 t1;
    u32 t2;
    s32 i;

    for (i = 0; i < 16; i++) {
        w[i] = ((u32)p[4 * i] << 24) | ((u32)p[4 * i + 1] << 16) | ((u32)p[4 * i + 2] << 8) | (u32)p[4 * i + 3];
    }
    for (i = 16; i < 64; i++) {
        w[i] = w[i - 16] + (dev_ror(w[i - 15], 7) ^ dev_ror(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
               (dev_ror(w[i - 2], 17) ^ dev_ror(w[i - 2], 19) ^ (w[i - 2] >> 10));
    }
    memcpy(v, h, sizeof v);
    for (i = 0; i < 64; i++) {
        t1 = v[7] + (dev_ror(v[4], 6) ^ dev_ror(v[4], 11) ^ dev_ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) +
             s_dev_sha256_k[i] + w[i];
        t2 = (dev_ror(v[0], 2) ^ dev_ror(v[0], 13) ^ dev_ror(v[0], 22)) +
             ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(&v[1], &v[0], 7 * sizeof v[0]);
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (i = 0; i < 8; i++) {
        h[i] += v[i];
    }
}

static void dev_sha256_hex(const u8* data, u32 size, char hex[65]) {
    u32 h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned long long bits = (unsigned long long)size * 8u;
    u8 tail[128];
    u32 full = size & ~63u;
    u32 rest = size - full;
    u32 n = rest + 1 + 8 <= 64 ? 64 : 128;
    u32 i;

    for (i = 0; i < full; i += 64) {
        dev_sha256_block(h, data + i);
    }
    memset(tail, 0, sizeof tail);
    memcpy(tail, data + full, rest);
    tail[rest] = 0x80; /* the padding: a 1 bit, zeros, the length in bits (big-endian) */
    for (i = 0; i < 8; i++) {
        tail[n - 1 - i] = (u8)(bits >> (8 * i));
    }
    dev_sha256_block(h, tail);
    if (n == 128) {
        dev_sha256_block(h, tail + 64);
    }
    for (i = 0; i < 8; i++) {
        snprintf(&hex[8 * i], 9, "%08x", (unsigned)h[i]);
    }
}

/* "!captures" / "!captures=LABEL": the race captures the staff roll would show now: one line "captures[ LABEL]:
 * count N" (game_get_capture_count: how many CAP screens show a photo), then per slot S < N (read from ARAM through
 * the AR port's host buffer, ARGetHostBuffer) one line "capture[ LABEL] S: mean M, std dev D, sha256 H, picture
 * capture[_LABEL]_S.png" - the mean and the standard deviation of its 320 x 224 texels (0..255; a flat picture, such
 * as a capture that was never written, has a small one), the SHA-256 of its 71680 bytes - and the slot as a grey
 * picture (untiled) in the --dump folder (else the save folder; "picture -" when it cannot be written). The count
 * goes back to 0 when a race starts (game.c game_init), the slots stay. */
void dev_print_captures(const char* label) {
    static u8 grey[DEV_CAPTURE_WIDTH * DEV_CAPTURE_HEIGHT];
    const u32 size = (GXGetTexBufferSize(DEV_CAPTURE_WIDTH, DEV_CAPTURE_HEIGHT, GX_TF_I8, GX_FALSE, 0) + 31) & ~31u;
    const u32 count = game_get_capture_count();
    const u32 base = game_get_capture_aram_addr() - count * size; /* slot 0 */
    const char* sep = label[0] != '\0' ? " " : "";
    char name[96];
    char hex[65];
    u32 slot;
    u32 i;

    printf("captures%s%s: count %u\n", sep, label, (unsigned)count);
    for (slot = 0; slot < count; slot++) {
        const u8* texels = ARGetHostBuffer() + base + slot * size;
        double sum = 0.0;
        double squares = 0.0;
        double mean;
        u32 x;
        u32 y;

        for (i = 0; i < DEV_CAPTURE_WIDTH * DEV_CAPTURE_HEIGHT; i++) {
            sum += texels[i];
            squares += (double)texels[i] * texels[i];
        }
        mean = sum / (DEV_CAPTURE_WIDTH * DEV_CAPTURE_HEIGHT);
        /* I8 tiles: blocks of 8 x 4 texels, row by row inside a block, blocks row by row */
        for (y = 0; y < DEV_CAPTURE_HEIGHT; y++) {
            for (x = 0; x < DEV_CAPTURE_WIDTH; x++) {
                grey[y * DEV_CAPTURE_WIDTH + x] =
                    texels[((y / 4) * (DEV_CAPTURE_WIDTH / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8];
            }
        }
        dev_sha256_hex(texels, DEV_CAPTURE_WIDTH * DEV_CAPTURE_HEIGHT, hex);
        snprintf(name, sizeof name, "capture%s%s_%u.png", label[0] != '\0' ? "_" : "", label, (unsigned)slot);
        if (!dev_write_grey_png(name, grey, DEV_CAPTURE_WIDTH, DEV_CAPTURE_HEIGHT)) {
            strcpy(name, "-");
        }
        printf("capture%s%s %u: mean %.2f, std dev %.2f, sha256 %s, picture %s\n", sep, label, (unsigned)slot, mean,
               sqrt(fmax(0.0, squares / (DEV_CAPTURE_WIDTH * DEV_CAPTURE_HEIGHT) - mean * mean)), hex, name);
    }
    fflush(stdout);
}

/* "!staff-roll": the staff roll of the Master-class ending without the champion's picture and ending movie, for short
 * scenarios that check the photos on its CAP screens without winning a Master-class cup first
 * (tests/scenarios/capture_staff_roll.txt): the movie mode (fze.movie.rel) with the ending's script from the staff
 * names on (STRL; then CAP01..CAP06, 900 frames each with 200 between, each the capture of ARAM slot 0..5, drawn only
 * when the slot is below the count) and the ending's player settings, as interview.c interview_start_ending_movie
 * writes them; the mode changes at the end of the frame. The movie mode goes back to the mode it came from at the
 * script's end ("STRLWAIT": when the staff names have scrolled by). */
static void dev_start_staff_roll(void) {
    static const char* const script[] = {"STRL",       "WAIT_0200", "CAP01_0900", "WAIT_0200", "CAP02_0900",
                                         "WAIT_0200",  "CAP03_0900", "WAIT_0200", "CAP04_0900", "WAIT_0200",
                                         "CAP05_0900", "WAIT_0200", "CAP06_0900", "STRLWAIT",  "end"};
    u32 i;

    for (i = 0; i < sizeof script / sizeof script[0]; i++) {
        strcpy(g_movie_script[i], script[i]);
    }
    g_main_state.movie_language = (u8)g_language;
    g_main_state.movie_ruby = 1;
    g_main_state.movie_background = 0;
    g_main_state.movie_mode = 1;
    g_main_state.movie_width = 320;
    g_main_state.movie_height = 240;
    g_main_state.movie_x = 136;
    g_main_state.movie_y = 0;
    g_main_state.movie_scale_x = 1.0f;
    g_main_state.movie_scale_y = 1.0f;
    g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_START;
    g_main_state.movie_overlay = 0;
    g_main_state.movie_pad = -1;
    g_main_state.movie_volume = -1;
    g_main_state.movie_skip_button = 0;
    g_game_next_mode = MD_MOVIE;
}

/* "!interviews[=LABEL]" (0.8.0, the interview checks): the questions each pilot was asked in the winners' interviews,
 * as the game keeps them in the progress (GameProgressExtra.interview_flags; interview.c sets bit Q - 1 of the
 * champion's pilot when A asks question Q at the question menu, spline.c progress_set_interview_flag): one line
 * "interviews[ LABEL]: W0 W1 .. W40", the words of pilots 0..40 in hexadecimal, for the "# expect:" lines of the
 * interview scenarios (tests/scenarios/sweep/gp_ending_*.txt). */
static void dev_print_interviews(const char* label) {
    const GameProgressExtra* extra = &g_game_progress.extra;
    s32 i;

    printf("interviews%s%s:", label[0] != '\0' ? " " : "", label);
    for (i = 0; i < MAIN_PILOT_NUM; i++) {
        printf(" %04x", (unsigned)extra->interview_flags[i]);
    }
    printf("\n");
    fflush(stdout);
}

/* ---- story mode, staff ghosts and pilot points (0.8.0, the mega testing part 2; docs/STATUS.md "Checklist") ---- */

/* The cup (1..5: Ruby .. AX) and the place in it (0..5) of course `course` (a course id), as ghost.c's staff ghost
 * functions find it (archive.c sel_cup_find_course: the first cup list that holds it; its byte of
 * GameProgress.staff_ghost_flags is (cup - 1) * 6 + index); 0 when the course has no staff ghost (no course of the five
 * cups). */
static s32 dev_staff_ghost_slot(u32 course, s16* cup, s16* index) {
    if (course > 0x7FFF) {
        return 0;
    }
    sel_cup_find_course((s16)course, cup, index);
    return *cup >= 1 && *cup <= 5 && *index >= 0 && *index < 6 && ghost_get_staff_time((u32)*cup, (u32)*index) != 0;
}

/* "!story-cleared=DIFFICULTY-CHAPTER": story chapter CHAPTER (1..9; 0 the prologue) marked cleared on DIFFICULTY (0
 * Normal, 1 Hard, 2 Very Hard), the bit a first clear sets (spline.c progress_set_story_chapter_cleared, story_mode.c
 * story_next_init), WITHOUT that clear's rewards (tickets, the next difficulty, parts, pilots): for scenarios whose
 * rule looks at the other chapters (Magic Seagull: every chapter cleared on Hard) and that play only the last clear.
 * Like "!story-unlock" it changes only g_game_progress; the chapter select reads it when it opens. */
static void dev_story_cleared(u32 difficulty, u32 chapter) {
    progress_set_story_chapter_cleared((u8)difficulty, (u8)chapter);
}

/* "!staff-ghost=COURSE": the staff ghost of course COURSE (a course id of the five cups: Ruby 1 16 26 8 5, Sapphire
 * 14 7 11 13 3, Emerald 15 10 29 9 27, Diamond 24 25 17 21 28, AX 31 32 33 34 35 36) put on sale in the F-ZERO shop,
 * the flag a time attack within 10 s of the staff time sets (ghost.c ghost_staff_set_available through game.c's
 * notice), WITHOUT that notice and its 10 tickets: for scenarios that buy, choose and race staff ghosts the
 * computer-driven player cannot unlock. Run it before the shop opens. */
static void dev_staff_ghost(u32 course) { ghost_staff_set_available((s16)course); }

/* "!ghosts" / "!ghosts=LABEL": the ghosts of the current race (ghost.c; reads only): one line "ghosts[ LABEL]: count N
 * visible V plates P ... | result R | staff result S | course C staff FF time M'SS"mmm" - count: the ghosts raced
 * against (ghost_get_count: the chosen card ghosts, the staff ghost, or the story ghost; 0 outside a race with ghosts),
 * visible: shown with burners and name plates (ghost_get_visible), plates: each ghost's name plate ("STAFF" for the
 * staff ghost, "G1".., ghost_get_plate_text; "-" without ghosts), result: the race against the ghosts as the game
 * judges it at the goal (ghost_get_result: 1 faster than all of them, 3 not, 0 none; in story mode the player's time
 * against the story ghost's; "-" without ghosts), staff result: 1 when the last race beat the staff ghost
 * (ghost_get_staff_result, the 25 tickets of game.c), course: the race's course (game_get_course: the time attack's
 * course, whose staff ghost game.c's rewards look at; in a cup the course of the race being run; the last race's
 * outside a race), its staff ghost's byte of GameProgress.staff_ghost_flags (GHOST_STAFF_FLAG_*: 01 on sale, 02 seen,
 * 04 bought, 08 beaten) and the staff time ("staff - time -" for a course without a staff ghost, e.g. a story
 * course). The story ghost's file is named by the game's own line "StoryGhost : story_ghost/<file> <entry>" (ghost.c
 * ghost_race_init) when a story race loads it.
 * (ghost_get_plate_text writes the text into the plate buffer that car_marker.c fills the same way before each use.) */
static void dev_print_ghosts(const char* label) {
    const char* sep = label[0] != '\0' ? " " : "";
    s32 count = ghost_get_count();
    u32 course = (u32)game_get_course();
    s16 cup = -1;
    s16 index = -1;
    s32 i;

    printf("ghosts%s%s: count %d visible %d plates", sep, label, (int)count, (int)ghost_get_visible());
    if (count <= 0) {
        printf(" -");
    }
    for (i = 0; i < count && i < GHOST_NUM; i++) {
        printf(" %s", ghost_get_plate_text(i));
    }
    if (count > 0) {
        printf(" | result %u", (unsigned)ghost_get_result());
    } else {
        printf(" | result -");
    }
    printf(" | staff result %u | course %u", (unsigned)ghost_get_staff_result(), (unsigned)course);
    if (dev_staff_ghost_slot(course, &cup, &index)) {
        u32 time = ghost_get_staff_time((u32)cup, (u32)index);

        printf(" staff %02x time %u'%02u\"%03u\n", (unsigned)g_game_progress.staff_ghost_flags[(cup - 1) * 6 + index],
               (unsigned)(time >> 20), (unsigned)((time >> 12) & 0xFF), (unsigned)(time & 0xFFF));
    } else {
        printf(" staff - time -\n");
    }
    fflush(stdout);
}

/* Whether `label` (after "name=") is a label of the print commands: letters, digits, '-' and '_' (main.cpp). */
static s32 dev_is_label(const char* label) {
    const char* p;

    if (label[0] == '\0') {
        return 0;
    }
    for (p = label; *p != '\0'; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
              *p == '_')) {
            return 0;
        }
    }
    return 1;
}

/* The development commands of the unlock checks (main.cpp asks with run 0 while it loads a script: is `command`
 * known?), each a state the game reaches only after hours of play; the condition a scenario checks is then met by
 * playing:
 * "!unlocks[=LABEL]" prints the progress (dev_print_unlocks); "!cup-cleared=CLASS-CUP" marks Grand Prix cup CUP
 * (0 Ruby, 1 Sapphire, 2 Emerald, 3 Diamond, 4 AX) won in class CLASS (0 Novice .. 3 Master) as the game does after a
 * win (spline.c progress_set_cup_cleared); "!part-available=N" puts custom part N (0..74) on sale in the shop
 * (progress_make_part_available, as a reward does); "!unlock-master-class" unlocks the Master class without its notice;
 * "!story-unlock=DIFFICULTY-CHAPTER" makes story chapter CHAPTER (1..9) playable on DIFFICULTY (0 Normal, 1 Hard,
 * 2 Very Hard; spline.c progress_unlock_story_chapter, as buying a chapter in the shop or clearing it on the difficulty
 * below does); "!rivals-weak=N" (dev_frame). Also "!captures[=LABEL]", the race captures of the staff roll
 * (dev_print_captures), and "!staff-roll", the staff roll itself (dev_start_staff_roll); "!results[=LABEL]", the cup
 * results (dev_print_results), and "!ax-course=N", AX course N (0..5) bought (dev_buy_ax_course); since 0.8.0
 * "!story-cleared=DIFFICULTY-CHAPTER" (dev_story_cleared), "!staff-ghost=COURSE" (dev_staff_ghost) and
 * "!ghosts[=LABEL]" (dev_print_ghosts), and "!rivals-weak=N" also in story races; "!balance=N" (0.8.0) sets
 * controller 1's balance slider of the machine settings (RaceSetup.slider[0], 0..100; 50 = the middle, the value of a
 * new game data): player 1's when controller 1 plays (the session log's P1 is the first player, game_set_players
 * takes it from the first port with a machine; a drive on another controller needs its own template), as the menus
 * would leave it, so a recorded drive's test plays with the slider the player had (tools/scenario/report_drive.py
 * "#@balance", the session log's "race: balance slider:" line). Run it after the boot's game data step (the memory
 * card load or a new game data: memcard.c copies the saved sliders over an earlier value; measured: "10 !balance=45"
 * -> P1 50) and before the menus leave the machine settings (the race's players take the slider then). The menus also
 * set a port's slider back to 50 when its machine is not on the machine map (sel.c sel_check_machines) and in the AX
 * and first-configuration flows; the value is saved with the game data like the menu's slider. */
s32 dev_command(const char* command, s32 run) {
    u32 a;
    u32 b;
    s16 cup;
    s16 index;

    if (dev_parse_pair(command, "story-cleared=", &a, &b)) {
        if (a >= PROGRESS_STORY_DIFFICULTY_NUM || b >= PROGRESS_STORY_CHAPTER_NUM) {
            return 0;
        }
        if (run) {
            dev_story_cleared(a, b);
        }
        return 1;
    }
    if (dev_parse_number(command, "staff-ghost=", &a)) {
        if (!dev_staff_ghost_slot(a, &cup, &index)) {
            return 0;
        }
        if (run) {
            dev_staff_ghost(a);
        }
        return 1;
    }
    if (strcmp(command, "ghosts") == 0 || (strncmp(command, "ghosts=", 7) == 0 && dev_is_label(command + 7))) {
        if (run) {
            dev_print_ghosts(command[6] == '=' ? command + 7 : "");
        }
        return 1;
    }

    if (strcmp(command, "unlocks") == 0 || strncmp(command, "unlocks=", 8) == 0) {
        if (run) {
            dev_print_unlocks(command[7] == '=' ? command + 8 : "");
        }
        return 1;
    }
    if (strcmp(command, "captures") == 0 || (strncmp(command, "captures=", 9) == 0 && dev_is_label(command + 9))) {
        if (run) {
            dev_print_captures(command[8] == '=' ? command + 9 : "");
        }
        return 1;
    }
    if (strcmp(command, "staff-roll") == 0) {
        if (run) {
            dev_start_staff_roll();
        }
        return 1;
    }
    if (strcmp(command, "interviews") == 0 ||
        (strncmp(command, "interviews=", 11) == 0 && dev_is_label(command + 11))) {
        if (run) {
            dev_print_interviews(command[10] == '=' ? command + 11 : "");
        }
        return 1;
    }
    if (strcmp(command, "results") == 0 || (strncmp(command, "results=", 8) == 0 && dev_is_label(command + 8))) {
        if (run) {
            dev_print_results(command[7] == '=' ? command + 8 : "");
        }
        return 1;
    }
    if (dev_parse_number(command, "ax-course=", &a)) {
        if (a > 5) {
            return 0;
        }
        if (run) {
            dev_buy_ax_course(a);
        }
        return 1;
    }
    if (dev_parse_pair(command, "cup-cleared=", &a, &b)) {
        if (a >= PROGRESS_GP_DIFFICULTY_NUM || b >= 5) {
            return 0;
        }
        if (run) {
            progress_set_cup_cleared((u8)a, (u8)b);
        }
        return 1;
    }
    if (dev_parse_number(command, "part-available=", &a)) {
        if (a >= PROGRESS_PART_NUM) {
            return 0;
        }
        if (run) {
            progress_make_part_available((s16)a);
        }
        return 1;
    }
    if (dev_parse_pair(command, "story-unlock=", &a, &b)) {
        if (a >= PROGRESS_STORY_DIFFICULTY_NUM || b >= PROGRESS_STORY_CHAPTER_NUM) {
            return 0;
        }
        if (run) {
            progress_unlock_story_chapter((u8)a, (u8)b);
        }
        return 1;
    }
    if (strcmp(command, "unlock-master-class") == 0) {
        if (run) {
            progress_unlock_master_class();
            progress_clear_master_class_notice();
        }
        return 1;
    }
    if (dev_parse_number(command, "rivals-weak=", &a)) {
        if (run) {
            s_dev_rivals_weak = a;
        }
        return 1;
    }
    if (dev_parse_number(command, "balance=", &a)) {
        if (a > 100) {
            return 0;
        }
        if (run) {
            g_race_setup.slider[0] = (u8)a;
        }
        return 1;
    }
    /* "!wide-screen": the game's Wide Screen mode (OPTIONS > Screen Mode) without the menu, for the ultrawide checks
     * (docs/WIDESCREEN.md): the screen mode word, the flag kept across a reset and the presentation aspect, as
     * init_system sets them (screen modes 0 and 1 configure the video the same way); cameras made later (the next
     * race) take the 16:9 aspect. Run it at the title, before any race. */
    if (strcmp(command, "wide-screen") == 0) {
        if (run) {
            g_prog_screen_mode = PROG_SCREEN_16_9;
            g_reboot_flags[REBOOT_FLAG_WIDE_SCREEN] = 1;
            VISetDisplayAspect(prog_get_aspect());
        }
        return 1;
    }
    return 0;
}

/* ---- game events of "!wait-EVENT" (src/app/input_script.h) ---------------------------------------------------------- */

/* Player 1's machine of the current race, also while the computer drives it (the debug keys of "!autopilot", or after
 * the goal: Car.player is -1 then; a player's machine never has CAR_FLAG_NOT_PLAYER and keeps its screen
 * Car.camera_index); NULL outside a race. */
static Car* dev_wait_player1_car(s32* index) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 i;

    if (cars == NULL || !game_is_race_active()) {
        return NULL;
    }
    for (i = 0; i < num; i++) {
      if (cars[i].player == 0 ||
          (cars[i].player == -1 && cars[i].camera_index == 0 && !(cars[i].flags & CAR_FLAG_NOT_PLAYER))) {
        *index = i;
        return &cars[i];
      }
    }
    return NULL;
}

/* "!wait-EVENT": has EVENT happened? poll 0: does EVENT exist (while the script loads); 1: the first frame of the wait;
 * 2: the frames after it. Events:
 * - "countdown" / "race": a race's start countdown begins / the race runs (game.c's race state g_game_race_state
 *   becomes SMD_GAME_RACE_START / SMD_GAME_RACE; also when a race starts again after Retry or Settings, and in
 *   replays). These two wait for the change: a state that was already on at the first frame of the wait counts only
 *   after it went off and on again.
 * - "finish": player 1's machine reached the goal of the race (CAR_FLAG_FINISHED; the session log's "race: P1
 *   finished" line), counted in the race and its result (race states SMD_GAME_RACE, SMD_GAME_RACE_RESULT: until the
 *   next countdown the machines keep the last race's flags).
 * - "out": player 1's machine is out of the race (CAR_FLAG_OUT_OF_RACE: retired after a fall, destroyed), counted in
 *   the race, its failed result and GAME OVER.
 * - "ko=N": player 1 knocked out N rivals or more in this race (Car.ko_count, "!spares" prints it).
 * - "at=LAP-DISTANCE": player 1's machine (whoever drives it) reaches DISTANCE course units into lap LAP (0: the
 *   first; "!car" prints both) or a later lap while the race runs, after it was seen before that point during the wait
 *   (on the grid a machine is in lap 0 near the end of the lap: a wait from before GO counts only after the line).
 * - "scene=NAME": the game's mode or submode is NAME (the session log's "scene:" names, e.g. SMD_SEL_MODE or MD_SEL),
 *   or in a race scene game.c's race state is (e.g. SMD_GAME_FAIL_RESULT, SMD_GAME_OVER: the "race: state" lines).
 * - "finish=N" / "out=N": the same for player N's machine (1..4; "finish=1" also counts a machine whose laps are done,
 *   like the session log's "race: PN finished" line - the computer drives a machine of the debug keys over the line).
 * - "EVENT1|EVENT2": either event (e.g. "at=0-11000|out": a point of the course, or the machine out of the race before
 *   it); at most one of "countdown", "race" and "at=" in one wait (they share the state s_dev_wait_armed).
 * - "finish-all": every player's machine (GameSettings.players players) reached the goal or is out of the race (a VS
 *   battle driven by the debug keys: the computer drives the players' machines over the line, a machine without
 *   player does not end the race, so "!debug-keys-return" hands them back when all are over the line).
 * - "capture": the count of the race captures in ARAM (game_get_capture_count, "!captures") grew: the game stored a
 *   capture (game.c game_event_capture_store: in a cup race within 5 s of player 1's finish, from a random moment of
 *   the first 2.5 s on, once the machine is a good size on the screen - capture_store.txt: 65 frames after it; in the
 *   winner's interview after the reporter's comment). It waits for the growth from the count of the wait's first
 *   frame (and from a smaller count when a race start clears it). "capture=N": the count is N or more (1..6). */
static s32 s_dev_wait_armed;
/* "!wait-capture": the count it grows from */
static u32 s_dev_wait_captures;

/* s_dev_player_car[p]: the machine (index) of player p + 1 in the current race, noted every frame while its player
 * drives it (Car.player == p; when the computer drives it - the debug keys, after the goal - Car.player is -1 and the
 * note stays); -1: none, outside a race. dev_frame keeps it. */
static s16 s_dev_player_car[4] = {-1, -1, -1, -1};

static void dev_note_player_cars(void) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 i;

    if (cars == NULL || !game_is_race_active()) {
        for (i = 0; i < 4; i++) {
            s_dev_player_car[i] = -1;
        }
        return;
    }
    for (i = 0; i < num; i++) {
      if (cars[i].player >= 0 && cars[i].player < 4) {
        s_dev_player_car[cars[i].player] = (s16)i;
      }
    }
}

/* Player `player` + 1's machine of the current race, also while the computer drives it; NULL outside a race. */
static Car* dev_wait_player_car(s32 player, s32* index) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 i;

    if (player == 0) {
        return dev_wait_player1_car(index);
    }
    if (cars == NULL || !game_is_race_active() || player < 0 || player >= 4) {
        return NULL;
    }
    for (i = 0; i < num; i++) {
      if (cars[i].player == player) {
        *index = i;
        return &cars[i];
      }
    }
    i = s_dev_player_car[player];
    if (i >= 0 && i < num && !(cars[i].flags & CAR_FLAG_NOT_PLAYER)) {
        *index = i;
        return &cars[i];
    }
    return NULL;
}

/* Whether player `player` + 1's machine reached the goal (CAR_FLAG_FINISHED or its laps done: the session log's
 * "finished") / is out of the race (CAR_FLAG_OUT_OF_RACE), counted in the race and its result screens. */
static s32 dev_player_finished(s32 player, s32 out) {
    s32 index = -1;
    Car* car = dev_wait_player_car(player, &index);
    const CarCourse* course;

    if (car == NULL || game_get_laps() == 0) {
        return 0;
    }
    if (out) {
        return (car->flags & CAR_FLAG_OUT_OF_RACE) != 0 &&
               (g_game_race_state == SMD_GAME_RACE || g_game_race_state == SMD_GAME_RACE_RESULT ||
                g_game_race_state == SMD_GAME_FAIL_RESULT || g_game_race_state == SMD_GAME_OVER);
    }
    course = car_get_course(index);
    return ((car->flags & CAR_FLAG_FINISHED) != 0 || (course != NULL && course->laps_done >= game_get_laps())) &&
           (g_game_race_state == SMD_GAME_RACE || g_game_race_state == SMD_GAME_RACE_RESULT);
}

s32 dev_wait_event(const char* event, s32 poll) {
    u32 a;
    u32 b;
    s32 index = -1;
    Car* car;
    const char* bar = strchr(event, '|');

    if (bar != NULL) {
        /* "EVENT1|EVENT2": either (every part is asked each frame, so that each keeps its own state) */
        char first[64];
        size_t n = (size_t)(bar - event);
        s32 x;
        s32 y;

        if (n == 0 || n >= sizeof first) {
            return 0;
        }
        memcpy(first, event, n);
        first[n] = '\0';
        x = dev_wait_event(first, poll);
        y = dev_wait_event(bar + 1, poll);
        return poll == 0 ? (x && y) : (x || y);
    }
    if (dev_parse_number(event, "finish=", &a) || dev_parse_number(event, "out=", &a)) {
        if (poll == 0) {
            return a >= 1 && a <= 4;
        }
        return dev_player_finished((s32)a - 1, event[0] == 'o');
    }
    if (strcmp(event, "finish-all") == 0) {
        s32 players = (s32)g_game_settings.players;
        s32 p;

        if (poll == 0) {
            return 1;
        }
        if (players <= 0 || players > 4 || !game_is_race_active()) {
            return 0;
        }
        for (p = 0; p < players; p++) {
            if (!dev_player_finished(p, 0) && !dev_player_finished(p, 1)) {
                return 0;
            }
        }
        return 1;
    }

    if (strcmp(event, "countdown") == 0 || strcmp(event, "race") == 0) {
        s16 state = event[0] == 'c' ? SMD_GAME_RACE_START : SMD_GAME_RACE;
        s32 on = game_is_race_active() && g_game_race_state == state;

        if (poll == 0) {
            return 1;
        }
        if (poll == 1) {
            s_dev_wait_armed = !on;
            return 0;
        }
        if (!on) {
            s_dev_wait_armed = 1;
        }
        return s_dev_wait_armed && on;
    }
    if (strcmp(event, "finish") == 0 || strcmp(event, "out") == 0) {
        if (poll == 0) {
            return 1;
        }
        car = dev_wait_player1_car(&index);
        if (car == NULL) {
            return 0;
        }
        /* only from the race on: until the next race's countdown the machines of the last race keep their flags */
        if (event[0] == 'f') {
            return game_get_laps() != 0 && (car->flags & CAR_FLAG_FINISHED) != 0 &&
                   (g_game_race_state == SMD_GAME_RACE || g_game_race_state == SMD_GAME_RACE_RESULT);
        }
        return (car->flags & CAR_FLAG_OUT_OF_RACE) != 0 &&
               (g_game_race_state == SMD_GAME_RACE || g_game_race_state == SMD_GAME_FAIL_RESULT ||
                g_game_race_state == SMD_GAME_OVER);
    }
    if (dev_parse_number(event, "ko=", &a)) {
        if (poll == 0) {
            return 1;
        }
        car = dev_wait_player1_car(&index);
        return car != NULL && g_game_race_state == SMD_GAME_RACE && car->ko_count >= a;
    }
    if (dev_parse_pair(event, "at=", &a, &b)) {
        s32 lap;
        s32 reached;

        if (poll == 0) {
            return 1;
        }
        if (poll == 1) {
            s_dev_wait_armed = 0;
        }
        car = dev_wait_player1_car(&index);
        if (car == NULL || g_game_race_state != SMD_GAME_RACE) {
            return 0;
        }
        /* on the grid (and until it crosses the line) a machine is in lap 0 near the end of the lap: the point counts
         * only after the machine was seen before it */
        lap = car_get_lap(index);
        reached = lap > (s32)a || (lap == (s32)a && car_get_lap_distance(index) >= (f32)b);
        if (!reached) {
            s_dev_wait_armed = 1;
        }
        return s_dev_wait_armed && reached;
    }
    if (strcmp(event, "capture") == 0) {
        u32 count = game_get_capture_count();

        if (poll == 0) {
            return 1;
        }
        if (poll == 1 || count < s_dev_wait_captures) {
            s_dev_wait_captures = count;
            return 0;
        }
        return count > s_dev_wait_captures;
    }
    if (dev_parse_number(event, "capture=", &a)) {
        if (poll == 0) {
            return a >= 1 && a <= 6;
        }
        return game_get_capture_count() >= a;
    }
    if (strncmp(event, "scene=", 6) == 0) {
        const char* name = event + 6;
        const char* mode = mode_get_name(g_game_mode);
        const char* submode = submode_get_name(g_game_submode);
        const char* state =
            game_is_race_active() && g_game_race_state != -1 ? submode_get_name(g_game_race_state) : NULL;

        if (poll == 0) {
            return name[0] != '\0';
        }
        return (mode != NULL && strcmp(mode, name) == 0) || (submode != NULL && strcmp(submode, name) == 0) ||
               (state != NULL && strcmp(state, name) == 0);
    }
    return 0;
}
