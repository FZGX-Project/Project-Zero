/* ranking.c - time attack ranking of a course, CRC-16, arcade set-up mode stubs, steering wheel
 * force feedback, staff roll, background 19, bitmap pools and record codes (main.rel unit "ranking",
 * see ranking.h). */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "main/ranking.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/game_c.h"
#include "main/sound.h"
#include "main/bitmap.h"
#include "main/font.h"
#include "main/ax_data.h"
#include "main/background.h"
#include "main/car.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/stcoli.h"
#include "main/spline.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "dol/steering.h"
#include "main/camera.h"
/* clang-format on */

/* ---- ranking.c .bss ----
 * s_ranking_entries is the start of one block that the code addresses from its start: 0x000
 * s_ranking_entries, 0x040 s_ranking_course, 0x048 g_ranking_list, 0x4C0 s_ranking_new_record
 * (s_ranking_new_record), 0x4C4 s_ranking_new_record_rank (s_ranking_new_record_rank), 0x4C8
 * s_ranking_new_record_name, 0x4DC s_ranking_best (s_ranking_best). No function uses 0x004-0x03F
 * or 0x278-0x4BF. */

/* The course's ranking (RANKING_ENTRY_NUM entries, allocated by ranking_init): ranking_load copies
 * the records into it, ranking_build moves the entries that pass the machine filter to the front
 * and sorts them. */
static RankingEntry* s_ranking_entries;
/* Course of the last ranking_load. */
static s32 s_ranking_course;
/* The list the ranking screens show (g_ranking_list, .bss 0x8EF68; sel_static_disp.c reads and fills it
 * too): after ranking_build the filtered and sorted entries, filled up with placeholders (RANKING_TIME_NONE,
 * name s_ranking_no_name). */
RankingEntry g_ranking_list[RANKING_ENTRY_NUM];
/* 1: the entry of the race just run (GameSettings.record) is in the ranking, at index
 * s_ranking_new_record_rank of s_ranking_entries (ranking_build). */
static s32 s_ranking_new_record;
static s32 s_ranking_new_record_rank;
/* The name entered for the new record (ranking_set_new_record_name). */
static char s_ranking_new_record_name[PROGRESS_RECORD_NAME_LEN + 1];
/* The best entry returned by ranking_get_best_entry. */
static ProgressRecordEntry s_ranking_best;

/* s_ranking_no_name: name of the placeholder entries. */
static const char s_ranking_no_name[] = "********";

/* The record entry of the race just run is the same entry as e (the name and best_lap are not
 * compared). (inlined in the original) */
static BOOL ranking_is_same_entry(const ProgressRecordEntry* record, const ProgressRecordEntry* e) {
    return record->time == e->time && record->max_speed == e->max_speed && record->machine == e->machine &&
           record->face == e->face && record->slider == e->slider && record->parts[0] == e->parts[0] &&
           record->parts[1] == e->parts[1] && record->parts[2] == e->parts[2];
}

/* Frees the ranking entry buffer, if any, and allocates a new zeroed one of RANKING_ENTRY_NUM entries from
 * g_main_heap. Called by game_record_time_attack, sel_rec_init and operation_ranking_update. */
/* @orig main_rel 0x001554D0 */
void ranking_init(void) {
    if (s_ranking_entries != NULL) {
        alloc_free(g_main_heap, s_ranking_entries, "ranking.c", 3408);
        s_ranking_entries = NULL;
    }
    if (s_ranking_entries == NULL) {
        s_ranking_entries = alloc_calloc(g_main_heap, RANKING_ENTRY_NUM * sizeof(RankingEntry), "ranking.c", 3413);
    }
}

/* Frees the ranking entry buffer, if any. Called by game_exit, sel_rec_exit and operation_ranking_exit. */
/* @orig main_rel 0x0015555C */
void ranking_exit(void) {
    if (s_ranking_entries != NULL) {
        alloc_free(g_main_heap, s_ranking_entries, "ranking.c", 3427);
        s_ranking_entries = NULL;
    }
}

/* Copies the ranking of a course from the game progress into s_ranking_entries and g_ranking_list.
 * Returns 0 when ranking_init was not called. */
/* @orig main_rel 0x001555B0 */
s32 ranking_load(s32 course) {
    s16 cup;
    s16 index;
    ProgressRecord* record;
    u32 i;
    s32 j;

    if (s_ranking_entries == NULL) {
        return 0;
    }
    s_ranking_course = course;
    sel_cup_find_course((s16)course, &cup, &index);
    record = &g_game_progress.records[cup * SEL_CUP_COURSE_NUM + index];
    for (i = 0; i < RANKING_ENTRY_NUM; i++) {
        mem_copy_fast(&s_ranking_entries[i].record, &record->ranking[i], sizeof(ProgressRecordEntry));
    }
    mem_set_fast(g_ranking_list, 0, sizeof(g_ranking_list));
    for (j = 0; j < RANKING_ENTRY_NUM; j++) {
        mem_copy_fast(&g_ranking_list[j], &s_ranking_entries[j], sizeof(RankingEntry));
    }
    return 1;
}

/* Reloads the ranking of the current course, keeps the entries of the given machine
 * (RANKING_MACHINE_* or a machine id), sorts them (RANKING_SORT_*), builds g_ranking_list and looks
 * for the entry of the race just run. */
/* @orig main_rel 0x001556B4 */
void ranking_build(u8 machine, u8 sort) {
    GameSettings settings;
    RankingEntry sorted[RANKING_ENTRY_NUM];
    RankingEntry tmp;
    RankingEntry* entries;
    RankingEntry* e;
    s32 count;
    s32 front;
    s32 back;
    s32 n;
    s32 i;
    s32 j;

    if (s_ranking_entries == NULL) {
        return;
    }
    ranking_load(s_ranking_course); /* (inlined in the original) */

    /* Flag the entries that pass the filter. */
    count = 0;
    for (i = 0; i < RANKING_ENTRY_NUM; i++) {
        e = &s_ranking_entries[i];
        if (machine == RANKING_MACHINE_ALL && e->record.time != 0) {
            e->shown = 1;
            count++;
        } else {
            e->shown = 0;
        }
    }
    if (machine != RANKING_MACHINE_ALL) {
        count = 0;
        for (i = 0; i < RANKING_ENTRY_NUM; i++) {
            e = &s_ranking_entries[i];
            if (machine == RANKING_MACHINE_CUSTOM) {
                if (e->record.machine > RANKING_MACHINE_CUSTOM) {
                    e->shown = 1;
                    count++;
                }
            } else if (e->record.machine == machine && e->record.time != 0) {
                e->shown = 1;
                count++;
            }
        }
    }

    /* Flagged entries to the front (in order), the others to the back (reversed). */
    front = 0;
    back = RANKING_ENTRY_NUM - 1;
    for (i = 0; i < RANKING_ENTRY_NUM; i++) {
        if (s_ranking_entries[i].shown == 1) {
            sorted[front++] = s_ranking_entries[i];
        } else {
            sorted[back--] = s_ranking_entries[i];
        }
    }
    mem_copy_fast(s_ranking_entries, sorted, sizeof(sorted));

    /* Sort the flagged entries; entries with a zero value go last. */
    entries = s_ranking_entries;
    switch (sort) {
        case RANKING_SORT_MAX_SPEED:
            for (i = 0; i < count - 1; i++) {
                for (j = i + 1; j < count; j++) {
                    if (entries[i].record.max_speed < entries[j].record.max_speed ||
                        (entries[i].record.max_speed == 0 && entries[j].record.max_speed != 0)) {
                        tmp = entries[i];
                        entries[i] = entries[j];
                        entries[j] = tmp;
                    }
                }
            }
            break;
        case RANKING_SORT_BEST_LAP:
            for (i = 0; i < count - 1; i++) {
                for (j = i + 1; j < count; j++) {
                    if (entries[i].record.best_lap > entries[j].record.best_lap ||
                        (entries[i].record.best_lap == 0 && entries[j].record.best_lap != 0)) {
                        tmp = entries[i];
                        entries[i] = entries[j];
                        entries[j] = tmp;
                    }
                }
            }
            break;
        default: /* RANKING_SORT_TIME */
            for (i = 0; i < count - 1; i++) {
                for (j = i + 1; j < count; j++) {
                    if (entries[i].record.time > entries[j].record.time ||
                        (entries[i].record.time == 0 && entries[j].record.time != 0)) {
                        tmp = entries[i];
                        entries[i] = entries[j];
                        entries[j] = tmp;
                    }
                }
            }
            break;
    }

    /* The shown list: the flagged entries, then placeholders. */
    mem_set_fast(g_ranking_list, 0, sizeof(g_ranking_list));
    n = count < 0 ? 0 : (count > RANKING_ENTRY_NUM ? RANKING_ENTRY_NUM : count);
    for (i = 0; i < n; i++) {
        e = &g_ranking_list[i];
        e->record.time = s_ranking_entries[i].record.time;
        e->record.best_lap = s_ranking_entries[i].record.best_lap;
        e->record.max_speed = s_ranking_entries[i].record.max_speed;
        e->record.machine = s_ranking_entries[i].record.machine;
        e->record.face = s_ranking_entries[i].record.face;
        e->record.slider = s_ranking_entries[i].record.slider;
        e->record.parts[0] = s_ranking_entries[i].record.parts[0];
        e->record.parts[1] = s_ranking_entries[i].record.parts[1];
        e->record.parts[2] = s_ranking_entries[i].record.parts[2];
        e->unk_20 = s_ranking_entries[i].unk_20;
        strncpy(e->record.name, s_ranking_entries[i].record.name, PROGRESS_RECORD_NAME_LEN);
    }
    for (i = n; i < RANKING_ENTRY_NUM; i++) {
        e = &g_ranking_list[i];
        e->record.time = RANKING_TIME_NONE;
        e->record.best_lap = RANKING_TIME_NONE;
        strncpy(e->record.name, s_ranking_no_name, strlen(s_ranking_no_name));
        e->record.max_speed = 0;
        if (machine == RANKING_MACHINE_CUSTOM) {
            e->record.machine = RANKING_MACHINE_CUSTOM;
        } else if (machine == RANKING_MACHINE_ALL) {
            e->record.machine = 6;
        } else {
            e->record.machine = machine;
        }
        e->record.face = e->record.machine;
        e->record.slider = 50;
        e->record.parts[0] = 0;
        e->record.parts[1] = 0;
        e->record.parts[2] = 0;
        e->unk_20 = 0xFF;
    }

    /* Find the entry of the race just run (from the last rank up). */
    s_ranking_new_record = 0;
    s_ranking_new_record_rank = -1;
    game_get_settings(&settings);
    if (settings.flags & GAME_SETTINGS_FLAG_RECORD) {
        for (i = RANKING_ENTRY_NUM - 1; i >= 0; i--) {
            if (ranking_is_same_entry(&settings.record, &s_ranking_entries[i].record)) {
                s_ranking_new_record_rank = i;
                s_ranking_new_record = 1;
                break;
            }
        }
    }
}

/* The new-record flag that ranking_build and ranking_set_new_record set (1: the race just run is in the
 * ranking). Called by sel_ranking_row_is_marked and sel_result_tm_input_init. */
/* @orig main_rel 0x00155F7C */
s32 ranking_is_new_record(void) { return s_ranking_new_record; }

/* The rank of that new record, -1 when there is none (set by ranking_build and ranking_set_new_record_rank).
 * Called by pilotpoint_result_init, sel_ranking_disp_row_name, sel_ranking_row_is_marked, sel_result_get_rank,
 * sel_result_record_row and sel_result_tm_input_init. */
/* @orig main_rel 0x00155F8C */
s32 ranking_get_new_record_rank(void) { return s_ranking_new_record_rank; }

/* Sets the new-record flag ranking_is_new_record returns. Called by game_record_time_attack. */
/* @orig main_rel 0x00155F9C */
void ranking_set_new_record(s32 found) { s_ranking_new_record = found; }

/* Sets the rank ranking_get_new_record_rank returns. Called by game_record_time_attack. */
/* @orig main_rel 0x00155FA8 */
void ranking_set_new_record_rank(s32 rank) { s_ranking_new_record_rank = rank; }

/* Stores the name entered for the new record and puts it into the race's entry in the ranking and
 * in the shown list. */
/* @orig main_rel 0x00155FB4 */
void ranking_set_new_record_name(const char* name) {
    GameSettings settings;
    s32 i;

    strncpy(s_ranking_new_record_name, name, PROGRESS_RECORD_NAME_LEN);
    s_ranking_new_record_name[PROGRESS_RECORD_NAME_LEN] = '\0';
    game_get_settings(&settings);
    if (!(settings.flags & GAME_SETTINGS_FLAG_RECORD)) {
        return;
    }
    /* port: the console read s_ranking_entries without testing it; without ranking_init it compared
     * against low memory and found nothing, which the test reproduces. */
    if (s_ranking_entries != NULL) {
        for (i = RANKING_ENTRY_NUM - 1; i >= 0; i--) {
            if (ranking_is_same_entry(&settings.record, &s_ranking_entries[i].record)) {
                strncpy(s_ranking_entries[i].record.name, name, PROGRESS_RECORD_NAME_LEN);
                break;
            }
        }
    }
    for (i = RANKING_ENTRY_NUM - 1; i >= 0; i--) {
        if (ranking_is_same_entry(&settings.record, &g_ranking_list[i].record)) {
            strncpy(g_ranking_list[i].record.name, name, PROGRESS_RECORD_NAME_LEN);
            break;
        }
    }
}

/* The fastest valid entry of a course's ranking (a copy in s_ranking_best), NULL when the ranking
 * has none. */
/* @orig main_rel 0x00156198 */
ProgressRecordEntry* ranking_get_best_entry(s16 course) {
    RankingEntry best;
    RankingEntry speed;
    RankingEntry lap;

    if (ranking_get_course_records(course, &best, &speed, &lap) == 0) {
        return NULL;
    }
    s_ranking_best = best.record;
    return &s_ranking_best;
}

/* The records of a course: best = the first ranking entry with a nonzero max_speed (the first entry
 * when there is none), lap = ProgressRecord.lap_record, speed->record.max_speed = ProgressRecord.max_speed
 * (nothing else of speed is written). Returns 1 when a ranking entry with a nonzero max_speed exists. */
/* @orig main_rel 0x00156218 */
s32 ranking_get_course_records(s16 course, RankingEntry* best, RankingEntry* speed, RankingEntry* lap) {
    s16 cup;
    s16 index;
    ProgressRecord* record;
    s32 i;

    sel_cup_find_course(course, &cup, &index);
    record = &g_game_progress.records[cup * SEL_CUP_COURSE_NUM + index];
    for (i = 0; i < RANKING_ENTRY_NUM; i++) {
        if (record->ranking[i].max_speed != 0) {
            best->record = record->ranking[i];
            lap->record = record->lap_record;
            speed->record.max_speed = record->max_speed;
            return 1;
        }
    }
    best->record = record->ranking[0];
    lap->record = record->lap_record;
    speed->record.max_speed = record->max_speed;
    return 0;
}

/* The 16-bit CRC of size bytes at data: a table for the reflected polynomial 0x8408 is built on the stack,
 * the CRC starts at 0xFFFF and is returned inverted (the CRC-16/X-25 kind). */
/* @orig main_rel 0x001563E8 */
u16 crc16_calc(const void* data, s32 size) {
    u16 table[256];
    const u8* p = data;
    u32 i;
    s32 bit;
    u16 crc;

    for (i = 0; i <= 0xFF; i++) {
        crc = (u16)i;
        for (bit = 0; bit < 8; bit++) {
            if (crc & 1) {
                crc = (u16)((crc >> 1) ^ 0x8408);
            } else {
                crc = (u16)(crc >> 1);
            }
        }
        table[i] = crc;
    }
    crc = 0xFFFF;
    while (--size >= 0) {
        crc = (u16)((crc >> 8) ^ table[(crc ^ *p++) & 0xFF]);
    }
    return (u16)~crc;
}

/* ---- Arcade set-up mode (MD_ACSETUP) ---- */

/* g_acsetup_magcard_state */
u8 g_acsetup_magcard_state;

/* The init of the arcade set-up mode MD_ACSETUP (its s_mode_table entry): resets the game heap, opens the title
 * sound and asks for submode SMD_ACSETUP_MAGCARD unless that is already the submode. */
/* @orig main_rel 0x001564D0 */
void acsetup_init(void) {
    alloc_reset_game_heap();
    sound_title_open();
    if (g_game_submode != SMD_ACSETUP_MAGCARD) {
        g_game_next_submode = SMD_ACSETUP_MAGCARD;
    }
}

/* The update of MD_ACSETUP (its s_mode_table entry): only the title sound's update. */
/* @orig main_rel 0x00156510 */
void acsetup_update(void) { sound_title_update(); }

/* The draw function of MD_ACSETUP (its s_mode_table entry): empty. */
/* @orig main_rel 0x00156530 */
void acsetup_draw(void) {}

/* The exit of MD_ACSETUP (its s_mode_table entry): closes the title sound. */
/* @orig main_rel 0x00156534 */
void acsetup_exit(void) { sound_title_close(); }

/* The init of submode SMD_ACSETUP_MOTOR (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156554 */
void acsetup_motor_init(void) {}

/* The update of submode SMD_ACSETUP_MOTOR (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156558 */
void acsetup_motor_update(void) {}

/* The exit of submode SMD_ACSETUP_MOTOR (its s_submode_table entry): empty. */
/* @orig main_rel 0x0015655C */
void acsetup_motor_exit(void) {}

/* The init of submode SMD_ACSETUP_COM (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156560 */
void acsetup_com_init(void) {}

/* The update of submode SMD_ACSETUP_COM (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156564 */
void acsetup_com_update(void) {}

/* The exit of submode SMD_ACSETUP_COM (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156568 */
void acsetup_com_exit(void) {}

/* The init of submode SMD_ACSETUP_MAGCARD (its s_submode_table entry): clears g_acsetup_magcard_state. */
/* @orig main_rel 0x0015656C */
void acsetup_magcard_init(void) { g_acsetup_magcard_state = 0; }

/* The update of submode SMD_ACSETUP_MAGCARD (its s_submode_table entry): empty. */
/* @orig main_rel 0x0015657C */
void acsetup_magcard_update(void) {}

/* The exit of submode SMD_ACSETUP_MAGCARD (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156580 */
void acsetup_magcard_exit(void) {}

/* The init of submode SMD_ACSETUP_DIMMCLEAR (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156584 */
void acsetup_dimmclear_init(void) {}

/* The update of submode SMD_ACSETUP_DIMMCLEAR (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156588 */
void acsetup_dimmclear_update(void) {}

/* The exit of submode SMD_ACSETUP_DIMMCLEAR (its s_submode_table entry): empty. */
/* @orig main_rel 0x0015658C */
void acsetup_dimmclear_exit(void) {}

/* The init of submode SMD_ACSETUP_CALIBRATION (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156590 */
void acsetup_calibration_init(void) {}

/* The update of submode SMD_ACSETUP_CALIBRATION (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156594 */
void acsetup_calibration_update(void) {}

/* The exit of submode SMD_ACSETUP_CALIBRATION (its s_submode_table entry): empty. */
/* @orig main_rel 0x00156598 */
void acsetup_calibration_exit(void) {}

/* ---- Steering wheel force feedback ---- */

/* s_wheel_ffb: one per controller port. */
static WheelFfb s_wheel_ffb[WHEEL_FFB_NUM];

/* Clears the force feedback work of every wheel channel: no device handle (-1), no effects (-1), input mass 0,
 * rumble level 0. Called by pad_init. */
/* @orig main_rel 0x0015659C */
void wheel_ffb_init(void) {
    WheelFfb* ff;
    s32 i;
    s32 j;

    mem_set_fast(s_wheel_ffb, 0, sizeof(s_wheel_ffb));
    for (i = 0; i < WHEEL_FFB_NUM; i++) {
        ff = &s_wheel_ffb[i];
        ff->handle = -1;
        for (j = 0; j < WHEEL_FFB_EFFECT_NUM; j++) {
            ff->effect[j] = -1;
        }
        ff->input.mass = 0.0f;
        ff->rumble_level = 0;
    }
}

/* A wheel was found in port chan: start its centring spring. */
/* @orig main_rel 0x0015665C */
void wheel_ffb_open(SteerHandle handle, s32 chan) {
    WheelFfb* ff = &s_wheel_ffb[chan];
    s32 i;

    mem_set_fast(ff, 0, sizeof(WheelFfb));
    ff->flags = 0;
    ff->handle = handle;
    for (i = 0; i < WHEEL_FFB_EFFECT_NUM; i++) {
        ff->effect[i] = -1;
    }
    ff->input.mass = 0.0f;
    wheel_ffb_start_spring(ff);
}

/* Copies input into the force feedback input of channel chan. Called by game_car_update. */
/* @orig main_rel 0x001566F8 */
void wheel_ffb_set_input(s32 chan, const WheelFfbInput* input) {
    mem_copy_fast(&s_wheel_ffb[chan].input, input, sizeof(WheelFfbInput));
}

/* The wheel is gone (its effects went with it). */
/* @orig main_rel 0x00156730 */
void wheel_ffb_close(s32 chan) {
    WheelFfb* ff = &s_wheel_ffb[chan];

    ff->flags = 0;
    ff->handle = -1;
}

/* Stops every effect and leaves only the centring spring. */
/* @orig main_rel 0x00156754 */
void wheel_ffb_reset(s32 chan) {
    WheelFfb* ff = &s_wheel_ffb[chan];

    if (ff->handle != -1) {
        wheel_ffb_stop_effects(ff);
        wheel_ffb_start_spring(ff);
    }
}

/* Once per frame of a race. */
/* @orig main_rel 0x001567A8 */
void wheel_ffb_update(s32 chan) {
    WheelFfb* ff = &s_wheel_ffb[chan];

    if (ff->handle == -1) {
        return;
    }
    if (ff->input.mass == 0.0f) {
        wheel_ffb_reset(chan); /* (inlined in the original) */
        return;
    }
    if (ff->input.flags & WHEEL_FFB_INPUT_NO_INPUT) {
        wheel_ffb_stop_drive_effects(ff);
        wheel_ffb_start_spring(ff);
    } else {
        wheel_ffb_stop_spring(ff);
        wheel_ffb_update_steer(ff);
        wheel_ffb_update_road(ff);
        wheel_ffb_landing(ff);
        wheel_ffb_bump(ff);
        wheel_ffb_side_hit(ff);
        wheel_ffb_update_rumble(ff);
    }
    wheel_ffb_jolt_b(ff);
    wheel_ffb_jolt_a(ff);
}

/* The option module's shake of the wheel. */
/* @orig main_rel 0x00156884 */
void wheel_ffb_shake(s32 chan) {
    WheelFfb* ff = &s_wheel_ffb[chan];

    if (ff->handle != -1) {
        wheel_ffb_play_shake(ff);
    }
}

/* Creates (or updates) and starts the centring spring: a spring with no dead band and coefficients
 * and saturations of 0x55 on both sides, playing until stopped. */
/* @orig main_rel 0x001568C4 */
void wheel_ffb_start_spring(WheelFfb* ff) {
    SteerEffectParams params;
    s32 ok = 0;

    params.type = STEER_EFFECT_SPRING;
    params.duration = STEER_DURATION_INFINITE;
    params.delay = 0;
    params.data.condition.center = 0;
    params.data.condition.dead_band = 0;
    params.data.condition.pos_saturation = 0x55;
    params.data.condition.neg_saturation = 0x55;
    params.data.condition.pos_coefficient = 0x55;
    params.data.condition.neg_coefficient = 0x55;
    if (ff->effect[WHEEL_FFB_SPRING] == -1) {
        if (steer_effect_create(ff->handle, &ff->effect[WHEEL_FFB_SPRING], &params) >= 0) {
            ok = 1;
        }
    } else if (steer_effect_set(ff->effect[WHEEL_FFB_SPRING], &params) >= 0) {
        ok = 1;
    }
    if (ok && !(ff->flags & WHEEL_FFB_SPRING_PLAYING)) {
        if (steer_effect_start(ff->effect[WHEEL_FFB_SPRING]) >= 0) {
            ff->flags |= WHEEL_FFB_SPRING_PLAYING;
        }
    }
}

/* Stops the spring effect when WHEEL_FFB_SPRING_PLAYING is set and clears that flag. Called by
 * wheel_ffb_update. */
/* @orig main_rel 0x001569A0 */
void wheel_ffb_stop_spring(WheelFfb* ff) {
    if (ff->flags & WHEEL_FFB_SPRING_PLAYING) {
        steer_effect_stop(ff->effect[WHEEL_FFB_SPRING]);
        ff->flags &= ~WHEEL_FFB_SPRING_PLAYING;
    }
}

/* Creates the effect of a slot with the parameters, or changes the parameters of the existing one;
 * 1 on success. (inlined in every effect function of the original) */
static s32 wheel_ffb_apply(WheelFfb* ff, s32 slot, const SteerEffectParams* params) {
    s32 ok = 0;

    if (ff->effect[slot] == -1) {
        if (steer_effect_create(ff->handle, &ff->effect[slot], params) >= 0) {
            ok = 1;
        }
    } else if (steer_effect_set(ff->effect[slot], params) >= 0) {
        ok = 1;
    }
    return ok;
}

/* Starts the effect of a slot unless its playing bit is set. (inlined in the original) */
static void wheel_ffb_start(WheelFfb* ff, s32 slot, u32 playing) {
    if (!(ff->flags & playing)) {
        if (steer_effect_start(ff->effect[slot]) >= 0) {
            ff->flags |= playing;
        }
    }
}

/* A one-shot effect: the first time created and started, after that restarted (with the parameters of
 * its first start: the playing bit stays set until wheel_ffb_stop_effects). (inlined in the original) */
static void wheel_ffb_trigger(WheelFfb* ff, s32 slot, u32 playing, const SteerEffectParams* params) {
    if (!(ff->flags & playing)) {
        if (wheel_ffb_apply(ff, slot, params)) {
            wheel_ffb_start(ff, slot, playing);
        }
    } else {
        steer_effect_start(ff->effect[slot]);
    }
}

/* Stops the effect of a slot if it was started. (inlined in the original) */
static void wheel_ffb_stop(WheelFfb* ff, s32 slot, u32 playing) {
    if (ff->flags & playing) {
        steer_effect_stop(ff->effect[slot]);
        ff->flags &= ~playing;
    }
}

/* Parameters of a periodic effect with no phase, offset or envelope levels. (written out in every
 * effect function of the original) */
static void wheel_ffb_set_periodic(SteerEffectParams* params, u8 type, u32 duration, u8 magnitude, u16 direction,
                                   u16 period, u32 attack_time, u32 fade_time) {
    params->type = type;
    params->duration = duration;
    params->delay = 0;
    params->data.periodic.magnitude = magnitude;
    params->data.periodic.direction = direction;
    params->data.periodic.period = period;
    params->data.periodic.phase = 0;
    params->data.periodic.offset = 0;
    params->data.periodic.envelope.attack_time = attack_time;
    params->data.periodic.envelope.fade_time = fade_time;
    params->data.periodic.envelope.attack_level = 0;
    params->data.periodic.envelope.fade_level = 0;
}

/* Stops every effect of the race (the spring and the shake keep playing); the road wave is destroyed. */
/* @orig main_rel 0x001569E8 */
void wheel_ffb_stop_effects(WheelFfb* ff) {
    wheel_ffb_stop(ff, WHEEL_FFB_LANDING, WHEEL_FFB_LANDING_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_STEER, WHEEL_FFB_STEER_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_BUMP, WHEEL_FFB_BUMP_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_SIDE_HIT, WHEEL_FFB_SIDE_HIT_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_RUMBLE, WHEEL_FFB_RUMBLE_PLAYING);
    if (ff->effect[WHEEL_FFB_ROAD] != -1) {
        steer_effect_destroy(ff->effect[WHEEL_FFB_ROAD]);
        ff->effect[WHEEL_FFB_ROAD] = -1;
    }
    ff->flags &= ~WHEEL_FFB_ROAD_PLAYING;
    wheel_ffb_stop(ff, WHEEL_FFB_JOLT_A, WHEEL_FFB_JOLT_A_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_JOLT_B, WHEEL_FFB_JOLT_B_PLAYING);
}

/* The same without the two jolts. */
/* @orig main_rel 0x00156B18 */
void wheel_ffb_stop_drive_effects(WheelFfb* ff) {
    wheel_ffb_stop(ff, WHEEL_FFB_LANDING, WHEEL_FFB_LANDING_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_STEER, WHEEL_FFB_STEER_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_BUMP, WHEEL_FFB_BUMP_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_SIDE_HIT, WHEEL_FFB_SIDE_HIT_PLAYING);
    wheel_ffb_stop(ff, WHEEL_FFB_RUMBLE, WHEEL_FFB_RUMBLE_PLAYING);
    if (ff->effect[WHEEL_FFB_ROAD] != -1) {
        steer_effect_destroy(ff->effect[WHEEL_FFB_ROAD]);
        ff->effect[WHEEL_FFB_ROAD] = -1;
    }
    ff->flags &= ~WHEEL_FFB_ROAD_PLAYING;
}

/* The constant force on the wheel: side_grip_force plus -1.9 * angular_momentum_y (that part within +-25),
 * progressive above 30 (x1.5 up to 170, then x0.5) and limited to 248. */
/* @orig main_rel 0x00156C08 */
void wheel_ffb_update_steer(WheelFfb* ff) {
    SteerEffectParams params;
    f32 force;
    f32 level;
    BOOL negative;

    force = -1.9f * ff->input.angular_momentum_y;
    if (force > 25.0f) {
        force = 25.0f;
    } else if (force < -25.0f) {
        force = -25.0f;
    }
    force += ff->input.side_grip_force;
    negative = force < 0.0f;
    level = fabsf(force);
    if (level > 30.0f) {
        level = 30.0f + 1.5f * (level - 30.0f);
        if (level > 170.0f) {
            level = 170.0f + 0.5f * (level - 170.0f);
            if (level > 248.0f) {
                level = 248.0f;
            }
        }
    }
    if (negative) {
        level = -level;
    }
    params.type = STEER_EFFECT_CONSTANT;
    params.duration = STEER_DURATION_INFINITE;
    params.delay = 0;
    params.data.constant.level = (s16)(s32)level;
    params.data.constant.direction = 90;
    params.data.constant.envelope.attack_time = 0;
    params.data.constant.envelope.fade_time = 0;
    params.data.constant.envelope.attack_level = 0;
    params.data.constant.envelope.fade_level = 190;
    if (wheel_ffb_apply(ff, WHEEL_FFB_STEER, &params)) {
        wheel_ffb_start(ff, WHEEL_FFB_STEER, WHEEL_FFB_STEER_PLAYING);
    }
}

/* s_wheel_ffb_road_waves: wave form of the road wave by WheelFfbInput.road_wave. */
static const u8 s_wheel_ffb_road_waves[5] = {
    STEER_EFFECT_SINE, STEER_EFFECT_SQUARE, STEER_EFFECT_TRIANGLE, STEER_EFFECT_SAW_UP, STEER_EFFECT_SAW_DOWN,
};

/* The endless wave of the road: strength from throttle_level, weaker at speed (down to 10%) unless
 * WHEEL_FFB_INPUT_ROAD_ALT. */
/* @orig main_rel 0x00156D9C */
void wheel_ffb_update_road(WheelFfb* ff) {
    SteerEffectParams params;
    f32 strength;
    f32 scale;
    u8 magnitude;

    if (ff->input.flags & WHEEL_FFB_INPUT_ROAD_ALT) {
        strength = 10.0f * ff->input.throttle_level;
        if (strength > 60.0f) {
            strength = 60.0f;
        }
        magnitude = (u8)((s32)strength + 10);
    } else {
        scale = 1.0f - ff->input.speed / 1000.0f;
        if (scale < 0.1f) {
            scale = 0.1f;
        }
        strength = 10.0f * ff->input.throttle_level;
        if (strength > 60.0f) {
            strength = 60.0f;
        }
        magnitude = (u8)(s32)((10.0f + strength) * scale);
    }
    wheel_ffb_set_periodic(&params, s_wheel_ffb_road_waves[ff->input.road_wave % 5], STEER_DURATION_INFINITE,
                           magnitude, 90, 60, 0, 0);
    if (wheel_ffb_apply(ff, WHEEL_FFB_ROAD, &params)) {
        wheel_ffb_start(ff, WHEEL_FFB_ROAD, WHEEL_FFB_ROAD_PLAYING);
    }
}

/* With WHEEL_FFB_INPUT_BUMP set: the WHEEL_FFB_BUMP effect through wheel_ffb_trigger, a triangle wave of
 * duration 380, magnitude 160, direction 90, period 30, attack time 5, fade time 100. Called by wheel_ffb_update. */
/* @orig main_rel 0x00156F54 */
void wheel_ffb_bump(WheelFfb* ff) {
    SteerEffectParams params;

    if (ff->input.flags & WHEEL_FFB_INPUT_BUMP) {
        wheel_ffb_set_periodic(&params, STEER_EFFECT_TRIANGLE, 380, 160, 90, 30, 5, 100);
        wheel_ffb_trigger(ff, WHEEL_FFB_BUMP, WHEEL_FFB_BUMP_PLAYING, &params);
    }
}

/* Longer and stronger with the downward momentum per mass (-local_momentum_y / mass from 2.0 to 4.8). */
/* @orig main_rel 0x00157070 */
void wheel_ffb_landing(WheelFfb* ff) {
    SteerEffectParams params;
    f32 t;

    if (ff->input.flags & WHEEL_FFB_INPUT_LANDING) {
        t = (-ff->input.local_momentum_y / ff->input.mass - 2.0f) / 2.8000002f; /* rodata 0x40333334 */
        if (t > 1.0f) {
            t = 1.0f;
        } else if (t < 0.0f) {
            t = 0.0f;
        }
        wheel_ffb_set_periodic(&params, STEER_EFFECT_SINE, (u32)((s32)(600.0f * t) + 300),
                               (u8)((s32)(140.0f * t) + 80), 90, 100, 5, 200);
        wheel_ffb_trigger(ff, WHEEL_FFB_LANDING, WHEEL_FFB_LANDING_PLAYING, &params);
    }
}

/* Pushes towards the side of side_grip_force (no side within +-5). */
/* @orig main_rel 0x00157200 */
void wheel_ffb_side_hit(WheelFfb* ff) {
    SteerEffectParams params;
    u16 direction;

    if (ff->input.flags & WHEEL_FFB_INPUT_SIDE_HIT) {
        if (ff->input.side_grip_force > 5.0f) {
            direction = 90;
        } else if (ff->input.side_grip_force < -5.0f) {
            direction = 270;
        } else {
            direction = 0;
        }
        wheel_ffb_set_periodic(&params, STEER_EFFECT_SAW_UP, 330, 240, direction, 40, 2, 10);
        wheel_ffb_trigger(ff, WHEEL_FFB_SIDE_HIT, WHEEL_FFB_SIDE_HIT_PLAYING, &params);
    }
}

/* While WHEEL_FFB_INPUT_RUMBLE: an endless sine of magnitude speed / 700 * 150 (at most 150), changed
 * only when the magnitude changes. */
/* @orig main_rel 0x00157358 */
void wheel_ffb_update_rumble(WheelFfb* ff) {
    SteerEffectParams params;
    f32 level;

    if (ff->input.flags & WHEEL_FFB_INPUT_RUMBLE) {
        level = ff->input.speed / 700.0f;
        if (level > 1.0f) {
            level = 1.0f;
        }
        level *= 150.0f;
        if ((ff->flags & WHEEL_FFB_RUMBLE_PLAYING) && (u8)(s32)level == ff->rumble_level) {
            return;
        }
        ff->rumble_level = (u8)(s32)level;
        wheel_ffb_set_periodic(&params, STEER_EFFECT_SINE, STEER_DURATION_INFINITE, ff->rumble_level, 90, 40, 0, 0);
        if (wheel_ffb_apply(ff, WHEEL_FFB_RUMBLE, &params)) {
            wheel_ffb_start(ff, WHEEL_FFB_RUMBLE, WHEEL_FFB_RUMBLE_PLAYING);
        }
    } else if (ff->flags & WHEEL_FFB_RUMBLE_PLAYING) {
        steer_effect_stop(ff->effect[WHEEL_FFB_RUMBLE]);
        ff->flags &= ~WHEEL_FFB_RUMBLE_PLAYING;
    }
}

/* A 300 ms shake: created the first time, else stopped; then started. */
/* @orig main_rel 0x001574E0 */
void wheel_ffb_play_shake(WheelFfb* ff) {
    SteerEffectParams params;

    if (ff->effect[WHEEL_FFB_SHAKE] == -1) {
        wheel_ffb_set_periodic(&params, STEER_EFFECT_SINE, 300, 100, 90, 15, 0, 0);
        wheel_ffb_apply(ff, WHEEL_FFB_SHAKE, &params);
    } else {
        steer_effect_stop(ff->effect[WHEEL_FFB_SHAKE]);
    }
    steer_effect_start(ff->effect[WHEEL_FFB_SHAKE]);
}

/* With WHEEL_FFB_INPUT_JOLT_A set: the WHEEL_FFB_JOLT_A effect through wheel_ffb_trigger, a triangle wave of
 * duration 700, magnitude 250, direction 90, period 100, attack time 20, fade time 200. Called by
 * wheel_ffb_update. */
/* @orig main_rel 0x00157598 */
void wheel_ffb_jolt_a(WheelFfb* ff) {
    SteerEffectParams params;

    if (ff->input.flags & WHEEL_FFB_INPUT_JOLT_A) {
        wheel_ffb_set_periodic(&params, STEER_EFFECT_TRIANGLE, 700, 250, 90, 100, 20, 200);
        wheel_ffb_trigger(ff, WHEEL_FFB_JOLT_A, WHEEL_FFB_JOLT_A_PLAYING, &params);
    }
}

/* With WHEEL_FFB_INPUT_JOLT_B set: the WHEEL_FFB_JOLT_B effect through wheel_ffb_trigger, a triangle wave of
 * duration 600, magnitude 250, direction 50, period 150, attack time 20, fade time 100. Called by
 * wheel_ffb_update. */
/* @orig main_rel 0x001576B4 */
void wheel_ffb_jolt_b(WheelFfb* ff) {
    SteerEffectParams params;

    if (ff->input.flags & WHEEL_FFB_INPUT_JOLT_B) {
        wheel_ffb_set_periodic(&params, STEER_EFFECT_TRIANGLE, 600, 250, 50, 150, 20, 100);
        wheel_ffb_trigger(ff, WHEEL_FFB_JOLT_B, WHEEL_FFB_JOLT_B_PLAYING, &params);
    }
}

/* ---- Staff roll ---- */

/* The credits scripts (s_staff_roll_script_0, s_staff_roll_script_1, s_staff_roll_script_2; .data in the original):
 * 0: scrolling credits (movie module), 1 and 2: page credits (winning module). */
/* clang-format off */
static const StaffRollLine s_staff_roll_script_0[] = {
    {80, 0, 16, 0, 0, 20, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "STAFF CREDITS"},
    {160, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCER"},
    {32, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIRO NAGOSHI"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "DIRECTOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROYUKI SAKAMOTO"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROGRAM DIRECTOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TETSUYA KAKU"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "COURSE DESIGN DIRECTOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JUNICHI YAMADA"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "STAGE DESIGN DIRECTOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "DAISUKE SATO"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOTION DESIGN DIRECTOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MANABU TSUKAMOTO"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CHARACTER DESIGN DIRECTOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SANAE TAKEDA"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROGRAMMERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YOSHINORI SUZUKI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NAOHIRO HIRAO"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUTAKA ITO"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KAZUNORI OYAMA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NORIO HAGA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROHITO HORINO"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KOUJI TOKIEDA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOBUYUKI MIURA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHOJI KATSURAGAWA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOYO TERAMOTO"},
    {120, 0, 16, 0, 0, 14, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CHARACTER & MACHINE DESIGNERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIRO FUJIMAKI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JUN YUKAWA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NAOKI SOMEYA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MICHIHIKO HATOYAMA"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "STAGE DESIGNERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUKIO ODA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KEN-ICHIRO YASUTOMI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOBUAKI MITAKE"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MARI SASAKI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MIHO NAKAMURA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROKI KOIKE"},
    {22, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "    (AVANT Inc.)"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "EIKO TAKAHASHI"},
    {22, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "    (AVANT Inc.)"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOTION DESIGNERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MICHIO SHIRAKO"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENTARO NINA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKAYUKI SORIMACHI"},
    {90, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "2D GRAPHICS DESIGNERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "CHIGAKU FUKUHARA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SAIZO NAGAI"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PLANNERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "EIGO KASAHARA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKESHI OGUCHI"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MUSIC"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIDENORI SHOJI"},
    {60, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MUSIC ENGINEER"},
    {24, 0, 32, 0, 0, 14, 14, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MIXED BY"},
    {18, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, " LEFTBROWN"},
    {24, 0, 32, 0, 0, 14, 14, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MIXED AT"},
    {18, 0, 32, 0, 0, 14, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, " MUSICA TECHNOLOGY LTD."},
    {60, 0, 16, 0, 0, 14, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "THEME SONGS FOR THE CHARACTERS"},
    {24, 0, 32, 0, 0, 14, 14, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "COMPOSED BY"},
    {18, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, " DAIKI KASHO"},
    {24, 0, 32, 0, 0, 14, 14, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "LYRICS BY"},
    {18, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, " ALAN BRAY"},
    {60, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SOUND EFFECTS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HARUYOSHI TOMITA"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KOJI UEDA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MASAE OHTOSHI"},
    {60, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY DESIGNERS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AKIRA YAMANAKA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AKIKO YOSHIZAWA"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOVIE PRODUCER"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YOSHIMI FUJII"},
    {40, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOVIE DIRECTORS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIKO KAWAI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "ATSUSHI ABE"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHIMMEI KAWAHARA"},
    {40, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOVIE PRODUCTION"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AVANT Inc."},
    {24, 0, 32, 0, 0, 15, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "DIGITAL MEDIA LAB.,Inc."},
    {24, 0, 32, 0, 0, 15, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "WILCO DREAM STUDIO Inc."},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NICE+DAY Inc."},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOVA Inc."},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "THANKS TO"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KAZUHIRO IZAKI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUKINOBU ARIKAWA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SAKAE OSUMI"},
    {160, 0, 16, 0, 0, 24, 20, 2, {0xFF, 0x00, 0x00, 0xFF}, "NINTENDO"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCER"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHIGERU MIYAMOTO"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SUPERVISOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKAYA IMAMURA"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "COORDINATOR"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENSHIRO UEDA"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKESHI FURUTA"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROJECT MANAGEMENT"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENJI MIKI"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "TECHNICAL SUPPORT"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIRONOBU KAKUI"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YOSHIHITO IKEBATA"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "NORTH AMERICAN LOCALIZATION"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "WILLIAM BARNES"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NATE BIHLDORFF"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "LOCALIZATION MANAGEMENT"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JEFF MILLER"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "LESLIE SWAN"},
    {48, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SPECIAL THANKS"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NARUHISA KAWANO"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TADASHI SUGIYAMA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KEIZOH OHTA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TATSUMI KIMISHIMA"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MIKE FUKUDA"},
    {32, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOA PRODUCT TESTING"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SUPER MARIO CLUB"},
    {120, 0, 16, 0, 0, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "EXECUTIVE PRODUCER"},
    {24, 0, 32, 0, 0, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SATORU IWATA"},
    {480, 0, 320, 0, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "All Rights of Original \"F-ZERO\" games, including the copyrights of"},
    {18, 0, 320, 0, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "Game, Scenario, Music and Program, reserved by Nintendo."},
    {18, 0, 320, 0, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "Excluding the foregoing, Copyright of Program newly developed"},
    {18, 0, 320, 0, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "by SEGA reserved by SEGA. Copyright of Music composed by daiki kasho,"},
    {18, 0, 320, 0, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "reserved by daiki kasho. \"F-ZERO GX\" copyrights of Game, Scenario"},
    {18, 0, 320, 0, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "and Music except the above, reserved by Nintendo and SEGA."},
    {STAFF_ROLL_END, 7590, 0, 0, 0, 0, 0, 0, {0x00, 0xFF, 0xFF, 0xFF}, NULL},
};

static const StaffRollLine s_staff_roll_script_1[] = {
    {355, 320, 320, 192, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCER"},
    {STAFF_ROLL_CONT, 0, 0, 32, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIRO NAGOSHI"},
    {700, 320, 320, 32, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROYUKI SAKAMOTO"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROGRAM DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TETSUYA KAKU"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "COURSE DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JUNICHI YAMADA"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "STAGE DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "DAISUKE SATO"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOTION DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MANABU TSUKAMOTO"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CHARACTER DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SANAE TAKEDA"},
    {1045, 320, 320, 96, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROGRAMMERS"},
    {1045, 320, 180, 128, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YOSHINORI SUZUKI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUTAKA ITO"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NORIO HAGA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KOUJI TOKIEDA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHOJI KATSURAGAWA"},
    {1045, 320, 460, 128, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NAOHIRO HIRAO"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KAZUNORI OYAMA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROHITO HORINO"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOBUYUKI MIURA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOYO TERAMOTO"},
    {1045, 320, 320, 288, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PLANNERS"},
    {1045, 320, 180, 320, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "EIGO KASAHARA"},
    {1045, 320, 460, 320, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKESHI OGUCHI"},
    {1390, 320, 320, 72, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CHARACTER & MACHINE DESIGNERS"},
    {1390, 320, 180, 96, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIRO FUJIMAKI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NAOKI SOMEYA"},
    {1390, 320, 460, 96, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JUN YUKAWA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MICHIHIKO HATOYAMA"},
    {1390, 320, 320, 152, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "STAGE DESIGNERS"},
    {1390, 320, 180, 176, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUKIO ODA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOBUAKI MITAKE"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MIHO NAKAMURA"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROKI KOIKE              "},
    {STAFF_ROLL_CONT, 0, 0, 0, 1, 12, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "                     (AVANT Inc.)"},
    {1390, 320, 460, 176, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KEN-ICHIRO YASUTOMI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MARI SASAKI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, ""},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "EIKO TAKAHASHI          "},
    {STAFF_ROLL_CONT, 0, 0, 0, 1, 12, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "                                  (AVANT Inc.)"},
    {1390, 320, 320, 288, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOTION DESIGNERS"},
    {1390, 320, 180, 312, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MICHIO SHIRAKO"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKAYUKI SORIMACHI"},
    {1390, 320, 460, 312, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENTARO NINA"},
    {1390, 320, 320, 368, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "2D GRAPHICS DESIGNERS"},
    {1390, 320, 180, 392, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "CHIGAKU FUKUHARA"},
    {1390, 320, 460, 392, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SAIZO NAGAI"},
    {1735, 320, 320, 72, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MUSIC COMPOSER"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIDENORI SHOJI"},
    {1735, 320, 320, 144, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SOUND EFFECTS"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HARUYOSHI TOMITA"},
    {1735, 320, 320, 224, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY"},
    {1735, 320, 180, 248, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KOJI UEDA"},
    {1735, 320, 460, 248, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MASAE OHTOSHI"},
    {1735, 320, 320, 296, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY DESIGNERS"},
    {1735, 320, 180, 320, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AKIRA YAMANAKA"},
    {1735, 320, 460, 320, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AKIKO YOSHIZAWA"},
    {1735, 320, 320, 372, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCT MANAGER"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENTARO NEMOTO"},
    {2080, 320, 320, 72, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MECHANICAL ENGINEERS"},
    {2080, 320, 180, 96, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MOTOHIKO HIGASHIGUCHI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "OTOH YASHIMA"},
    {2080, 320, 460, 96, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENJI MATSUO"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIYA YAMAGUCHI"},
    {2080, 320, 320, 168, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CABINET DESIGNERS"},
    {2080, 320, 180, 192, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SATOSHI DOI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YASUHIRO WADA"},
    {2080, 320, 460, 192, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YASUKI HARUTA"},
    {2080, 320, 320, 288, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "THANKS TO"},
    {2080, 320, 180, 312, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KAZUHIRO IZAKI"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SAKAE OSUMI"},
    {2080, 320, 460, 312, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUKINOBU ARIKAWA"},
    {2080, 320, 320, 380, 1, 18, 18, 5, {0x00, 0xFF, 0xFF, 0xFF}, ""},
    {2435, 320, 320, 48, 1, 24, 20, 2, {0xFF, 0x00, 0x00, 0xFF}, "NINTENDO"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCER"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHIGERU MIYAMOTO"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SUPERVISOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKAYA IMAMURA"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "COORDINATOR"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENSHIRO UEDA"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKESHI FURUTA"},
    {STAFF_ROLL_CONT, 0, 0, 48, 1, 16, 16, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROJECT MANAGEMENT"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 18, 18, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENJI MIKI"},
    {4700, 500, 320, 170, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "All Rights of Original \"F-ZERO\" games, including the copyrights of"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "Game, Scenario, Music and Program, reserved by Nintendo."},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "Excluding the foregoing, Copyright of Program newly developed"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "by SEGA reserved by SEGA. Copyright of Music composed by daiki kasho,"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "reserved by daiki kasho. \"F-ZERO AX\" copyrights of Game, Scenario"},
    {STAFF_ROLL_CONT, 0, 0, 24, 1, 14, 16, 6, {0xFF, 0xFF, 0xFF, 0xFF}, "and Music except the above, reserved by Nintendo and SEGA."},
    {STAFF_ROLL_END, 5100, 0, 0, 0, 0, 0, 0, {0x00, 0xFF, 0xFF, 0xFF}, NULL},
};

static const StaffRollLine s_staff_roll_script_2[] = {
    {420, 160, 320, 192, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCER"},
    {STAFF_ROLL_CONT, 0, 0, 30, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIRO NAGOSHI"},
    {580, 160, 320, 30, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROYUKI SAKAMOTO"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROGRAM DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TETSUYA KAKU"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "COURSE DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JUNICHI YAMADA"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "STAGE DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "DAISUKE SATO"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOTION DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MANABU TSUKAMOTO"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CHARACTER DESIGN DIRECTOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SANAE TAKEDA"},
    {740, 160, 320, 96, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROGRAMMERS"},
    {740, 160, 180, 118, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YOSHINORI SUZUKI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUTAKA ITO"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NORIO HAGA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KOUJI TOKIEDA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHOJI KATSURAGAWA"},
    {740, 160, 460, 118, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NAOHIRO HIRAO"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KAZUNORI OYAMA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROHITO HORINO"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOBUYUKI MIURA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOYO TERAMOTO"},
    {740, 160, 320, 264, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PLANNERS"},
    {740, 160, 180, 286, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "EIGO KASAHARA"},
    {740, 160, 460, 286, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKESHI OGUCHI"},
    {900, 160, 320, 42, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CHARACTER & MACHINE DESIGNERS"},
    {900, 160, 180, 64, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIHIRO FUJIMAKI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NAOKI SOMEYA"},
    {900, 160, 460, 64, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "JUN YUKAWA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MICHIHIKO HATOYAMA"},
    {900, 160, 320, 120, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "STAGE DESIGNERS"},
    {900, 160, 180, 142, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUKIO ODA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "NOBUAKI MITAKE"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MIHO NAKAMURA"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIROKI KOIKE              "},
    {STAFF_ROLL_CONT, 0, 0, 0, 1, 12, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "                     (AVANT Inc.)"},
    {900, 160, 460, 142, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KEN-ICHIRO YASUTOMI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MARI SASAKI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, ""},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "EIKO TAKAHASHI          "},
    {STAFF_ROLL_CONT, 0, 0, 0, 1, 12, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "                                  (AVANT Inc.)"},
    {900, 160, 320, 242, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MOTION DESIGNERS"},
    {900, 160, 180, 264, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MICHIO SHIRAKO"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKAYUKI SORIMACHI"},
    {900, 160, 460, 264, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENTARO NINA"},
    {900, 160, 320, 320, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "2D GRAPHICS DESIGNERS"},
    {900, 160, 180, 342, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "CHIGAKU FUKUHARA"},
    {900, 160, 460, 342, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SAIZO NAGAI"},
    {1060, 160, 320, 72, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MUSIC COMPOSER"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HIDENORI SHOJI"},
    {1060, 160, 320, 128, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SOUND EFFECTS"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "HARUYOSHI TOMITA"},
    {1060, 160, 320, 200, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY"},
    {1060, 160, 180, 222, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KOJI UEDA"},
    {1060, 160, 460, 222, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MASAE OHTOSHI"},
    {1060, 160, 320, 260, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY DESIGNERS"},
    {1060, 160, 180, 282, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AKIRA YAMANAKA"},
    {1060, 160, 460, 282, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "AKIKO YOSHIZAWA"},
    {1060, 160, 320, 336, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCT MANAGER"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENTARO NEMOTO"},
    {1220, 160, 320, 42, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "MECHANICAL ENGINEERS"},
    {1220, 160, 180, 64, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "MOTOHIKO HIGASHIGUCHI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "OTOH YASHIMA"},
    {1220, 160, 460, 64, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENJI MATSUO"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TOSHIYA YAMAGUCHI"},
    {1220, 160, 320, 132, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "CABINET DESIGNERS"},
    {1220, 160, 180, 154, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SATOSHI DOI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YASUHIRO WADA"},
    {1220, 160, 460, 154, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YASUKI HARUTA"},
    {1220, 160, 320, 240, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "THANKS TO"},
    {1220, 160, 180, 264, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KAZUHIRO IZAKI"},
    {STAFF_ROLL_CONT, 0, 0, 22, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SAKAE OSUMI"},
    {1220, 160, 460, 264, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "YUKINOBU ARIKAWA"},
    {1220, 160, 320, 340, 1, 18, 20, 5, {0x00, 0xFF, 0xFF, 0xFF}, ""},
    {1380, 160, 320, 42, 1, 24, 20, 2, {0xFF, 0x00, 0x00, 0xFF}, "NINTENDO"},
    {STAFF_ROLL_CONT, 0, 0, 42, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PRODUCER"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "SHIGERU MIYAMOTO"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "SUPERVISOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKAYA IMAMURA"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "COORDINATOR"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENSHIRO UEDA"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PUBLICITY"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "TAKESHI FURUTA"},
    {STAFF_ROLL_CONT, 0, 0, 40, 1, 16, 18, 0, {0x00, 0xFF, 0xFF, 0xFF}, "PROJECT MANAGEMENT"},
    {STAFF_ROLL_CONT, 0, 0, 20, 1, 18, 20, 1, {0xFF, 0xFF, 0xFF, 0xFF}, "KENJI MIKI"},
    {STAFF_ROLL_END, 1820, 0, 0, 0, 0, 0, 0, {0x00, 0xFF, 0xFF, 0xFF}, NULL},
};

/* clang-format on */

/* s_staff_roll_scripts: the scripts by staff_roll_init's script number. */
static const StaffRollLine* const s_staff_roll_scripts[] = {
    s_staff_roll_script_0,
    s_staff_roll_script_1,
    s_staff_roll_script_2,
};

/* s_staff_roll (with lbl_1_bss_8F578 and lbl_1_bss_8F57C) */
static StaffRoll s_staff_roll;

static void staff_roll_draw_scroll(void);
static void staff_roll_draw_pages(void);

/* Starts the staff roll: style, the script s_staff_roll_scripts[script] from time 0 at speed, running, not
 * finished, wait 600. Called by movie_mpeg_play_main and winning_run_start. */
/* @orig main_rel 0x001577D0 */
void staff_roll_init(s8 style, s8 script, f32 speed) {
    s_staff_roll.style = style;
    s_staff_roll.time = 0.0f;
    s_staff_roll.speed = speed;
    s_staff_roll.script = s_staff_roll_scripts[script];
    s_staff_roll.running = 1;
    s_staff_roll.finished = 0;
    s_staff_roll.wait = 600;
}

/* The event "StaffRollMain": advances the time; once the scrolling credits are finished it waits for
 * A on the port of RaceSetup.main_port or for the end of the wait. */
/* @orig main_rel 0x00157820 */
void staff_roll_main(void* arg) {
    (void)arg;
    if (s_staff_roll.finished == 0) {
        s_staff_roll.time += s_staff_roll.speed;
    } else {
        if (s_staff_roll.wait > 0) {
            s_staff_roll.wait--;
        }
        if ((g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_A) || s_staff_roll.wait == 0) {
            s_staff_roll.running = 0;
        }
    }
    if (!staff_roll_is_running()) {
        event_end_self();
    }
}

/* The drawing event. */
/* @orig main_rel 0x001578C4 */
void staff_roll_disp(void* arg) {
    (void)arg;
    switch (s_staff_roll.style) {
    case STAFF_ROLL_SCROLL:
        staff_roll_draw_scroll();
        break;
    case STAFF_ROLL_PAGES:
        staff_roll_draw_pages();
        break;
    }
    if (!staff_roll_is_running()) {
        event_end_self();
    }
}

/* The staff roll's running flag: set by staff_roll_init; cleared by staff_roll_stop, by staff_roll_main and by
 * staff_roll_draw_pages. Called by staff_roll_main, staff_roll_disp and movie_test_update. */
/* @orig main_rel 0x00157920 */
s32 staff_roll_is_running(void) { return s_staff_roll.running; }

/* The staff roll's finished flag: cleared by staff_roll_init, set by staff_roll_draw_scroll once the time is
 * past the script's end. Called by movie_mpeg_play_main. */
/* @orig main_rel 0x00157930 */
s32 staff_roll_is_finished(void) { return s_staff_roll.finished; }

/* Clears the staff roll's running flag. Called by movie_play_end, movie_prolog, movie_epilog and
 * movie_test_update. */
/* @orig main_rel 0x00157940 */
void staff_roll_stop(void) { s_staff_roll.running = 0; }

/* STAFF_ROLL_SCROLL: the lines move up from the bottom of a 448 pixel high area; a line fades in over
 * its first size_y pixels and out over its last ones, all lines over the last 30 frames of the wait. */
/* @orig main_rel 0x00157950 */
static void staff_roll_draw_scroll(void) {
    const StaffRollLine* line;
    FontSprite sprite;
    f32 line_time;
    f32 first_time;
    f32 y;
    f32 alpha;

    /* Line times add up pos / speed down the script; a line is drawn while its time is between
     * time - 448 / speed and time, so its y runs from 448 down to 0 as the time grows. */
    line_time = 0.0f;
    first_time = s_staff_roll.time - 448.0f / s_staff_roll.speed;
    for (line = s_staff_roll.script; line->pos != STAFF_ROLL_END; line++) {
        line_time += (f32)line->pos / s_staff_roll.speed;
        if (!(line_time >= first_time) || !(line_time <= s_staff_roll.time)) {
            continue;
        }
        y = s_staff_roll.speed * (line_time - first_time);
        alpha = 1.0f;
        font_print_reset();
        if (y < (f32)line->size_y) {
            alpha = y / (f32)line->size_y;
        } else if (y > 448.0f - (f32)line->size_y) {
            alpha = (448.0f - y) / (f32)line->size_y;
        }
        if (s_staff_roll.wait < 30) {
            alpha = (f32)s_staff_roll.wait / 30.0f;
        }
        /* The kind sets up the text style or puts the kind's image sprite at (x, y); the text is printed
         * after it for every kind, squeezed to fit the width 284 - x except with STAFF_ROLL_TEXT_SLANT1. */
        switch (line->kind) {
        case STAFF_ROLL_TEXT:
            font_print_add_flags(0xC0000000u);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(5.0f);
            font_print_set_align((s8)line->align);
            font_print_set_space_scale(0.5f);
            font_print_set_scale((f32)line->size_x / 24.0f, (f32)line->size_y / 24.0f);
            font_print_set_color(line->color);
            break;
        case STAFF_ROLL_TEXT_FONT5:
            font_print_set_font(5);
            font_print_add_flags(0xC0000000u);
            font_print_set_align((s8)line->align);
            font_print_set_space_scale(0.5f);
            font_print_set_scale((f32)line->size_x / 18.0f, (f32)line->size_y / 18.0f);
            font_print_set_color(line->color);
            break;
        case STAFF_ROLL_TEXT_SLANT3:
            font_print_add_flags(0xC0000000u);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(3.0f);
            font_print_set_align((s8)line->align);
            font_print_set_space_scale(0.5f);
            font_print_set_scale((f32)line->size_x / 24.0f, (f32)line->size_y / 24.0f);
            font_print_set_color(line->color);
            break;
        case STAFF_ROLL_TEXT_SLANT1:
            font_print_add_flags(0xC0000000u);
            font_print_set_style(2);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(1.0f);
            font_print_set_align((s8)line->align);
            font_print_set_space_scale(0.5f);
            font_print_set_scale((f32)line->size_x / 24.0f, (f32)line->size_y / 24.0f);
            font_print_set_color(line->color);
            break;
        case STAFF_ROLL_IMAGE_A:
            sprite = g_font_sprite_default;
            sprite.x = (f32)line->x;
            sprite.y = y;
            sprite.z = 0.1f;
            sprite.flags = 5;
            sprite.id = BITMAP_ID(1, 0);
            sprite.alpha = alpha;
            sprite_set_sub_image(&sprite, BITMAP_ID(1, 0), 0, 0, 120, 16);
            sprite_put(&sprite);
            break;
        case STAFF_ROLL_IMAGE_B:
            sprite = g_font_sprite_default;
            sprite.x = (f32)line->x;
            sprite.y = y;
            sprite.z = 0.1f;
            sprite.flags = 5;
            sprite.id = BITMAP_ID(1, 0);
            sprite.alpha = alpha;
            sprite_set_sub_image(&sprite, BITMAP_ID(1, 0), 0, 18, 248, 16);
            sprite_put(&sprite);
            break;
        case STAFF_ROLL_IMAGE_LOGO:
            sprite = g_font_sprite_default;
            sprite.x = (f32)line->x;
            sprite.y = y;
            sprite.z = 0.1f;
            sprite.flags = 5;
            sprite.id = BITMAP_ID(0x87, 0);
            sprite.alpha = alpha;
            sprite_put(&sprite);
            break;
        }
        font_print_set_pos((f32)line->x, y);
        font_print_set_alpha(alpha);
        if (line->kind != STAFF_ROLL_TEXT_SLANT1) {
            font_printf_fit_width(line->text, 284.0f - (f32)line->x);
        } else {
            font_printf(line->text);
        }
    }
    /* line is the end entry here: once the time passes its length the scrolling is finished. */
    if ((f32)line->length < s_staff_roll.time) {
        s_staff_roll.finished = 1;
    }
}

/* STAFF_ROLL_PAGES: a block is shown from its time pos for length frames, fading in over the first 30
 * and out over the last 30 frames. The credits end (running = 0) after the time of the end entry. */
/* @orig main_rel 0x00157FC8 */
static void staff_roll_draw_pages(void) {
    const StaffRollLine* line;
    FontSprite sprite;
    s16 x;
    s16 y;
    s32 end;
    f32 since;
    f32 until;
    f32 alpha;

    /* A line whose window does not hold the time (pos <= time < pos + length) is skipped. */
    line = s_staff_roll.script;
    while (line->pos != STAFF_ROLL_END) {
        end = line->pos + line->length;
        if (!((f32)line->pos <= s_staff_roll.time) || !((f32)end > s_staff_roll.time)) {
            line++;
            continue;
        }
        x = line->x;
        y = line->y;
        alpha = 1.0f;
        since = s_staff_roll.time - (f32)line->pos;
        if (since <= 30.0f) {
            alpha = since / 30.0f;
        }
        until = (f32)end - s_staff_roll.time;
        if (until <= 30.0f && until >= 0.0f) {
            alpha = until / 30.0f;
        }
        /* The block: its first line at its own x / y, each following STAFF_ROLL_CONT line at the x / y of
         * the line before plus its own, all with the block's alpha. */
        do {
            font_print_reset();
            switch (line->kind) {
            case STAFF_ROLL_TEXT:
                font_print_set_pos((f32)x, (f32)y);
                font_print_add_flags(0xC0000000u);
                font_print_set_vertex_func((void*)sprite_vtx_outline);
                font_print_set_vertex_param(5.0f);
                font_print_set_align((s8)line->align);
                font_print_set_space_scale(0.5f);
                font_print_set_scale((f32)line->size_x / 24.0f, (f32)line->size_y / 24.0f);
                font_print_set_color(line->color);
                break;
            case STAFF_ROLL_TEXT_FONT5:
                font_print_set_font(5);
                font_print_set_pos((f32)x, (f32)y);
                font_print_add_flags(0xC0000000u);
                font_print_set_align((s8)line->align);
                font_print_set_space_scale(0.5f);
                font_print_set_scale((f32)line->size_x / 18.0f, (f32)line->size_y / 18.0f);
                font_print_set_color(line->color);
                break;
            case STAFF_ROLL_TEXT_SLANT3:
                font_print_set_pos((f32)x, (f32)y);
                font_print_add_flags(0xC0000000u);
                font_print_set_vertex_func((void*)sprite_vtx_outline);
                font_print_set_vertex_param(3.0f);
                font_print_set_align((s8)line->align);
                font_print_set_space_scale(0.5f);
                font_print_set_scale((f32)line->size_x / 24.0f, (f32)line->size_y / 24.0f);
                font_print_set_color(line->color);
                break;
            case STAFF_ROLL_TEXT_SLANT1:
                font_print_set_pos((f32)x, (f32)y);
                font_print_add_flags(0xC0000000u);
                font_print_set_style(2);
                font_print_set_vertex_func((void*)sprite_vtx_outline);
                font_print_set_vertex_param(1.0f);
                font_print_set_align((s8)line->align);
                font_print_set_space_scale(0.5f);
                font_print_set_scale((f32)line->size_x / 24.0f, (f32)line->size_y / 24.0f);
                font_print_set_color(line->color);
                break;
            case STAFF_ROLL_IMAGE_A:
                sprite = g_font_sprite_default;
                sprite.x = (f32)x;
                sprite.y = (f32)y;
                sprite.z = 0.1f;
                sprite.flags = 10;
                sprite.id = BITMAP_ID(1, 0);
                sprite.alpha = alpha;
                sprite_set_sub_image(&sprite, BITMAP_ID(1, 0), 0, 0, 120, 16);
                sprite_put(&sprite);
                break;
            case STAFF_ROLL_IMAGE_B:
                sprite = g_font_sprite_default;
                sprite.x = (f32)x;
                sprite.y = (f32)y;
                sprite.z = 0.1f;
                sprite.flags = 10;
                sprite.id = BITMAP_ID(1, 0);
                sprite.alpha = alpha;
                sprite_set_sub_image(&sprite, BITMAP_ID(1, 0), 0, 18, 248, 16);
                sprite_put(&sprite);
                break;
            case STAFF_ROLL_IMAGE_LOGO:
                sprite = g_font_sprite_default;
                sprite.x = (f32)x;
                sprite.y = (f32)y;
                sprite.z = 0.1f;
                sprite.flags = 10;
                sprite.id = BITMAP_ID(0x87, 0);
                sprite.alpha = alpha;
                sprite_put(&sprite);
                break;
            }
            font_print_set_alpha(alpha);
            font_print(line->text);
            line++;
            x += line->x;
            y += line->y;
        } while (line->pos == STAFF_ROLL_CONT);
    }
    /* line is the end entry here: once the time passes its length the staff roll stops running. */
    if ((f32)line->length < s_staff_roll.time) {
        s_staff_roll.running = 0;
    }
}

/* ---- Background 19 (Phantom Road) ---- */

/* The part of the locked-cache scratch area (g_lc_work) bg_rai_update uses: the camera position, also
 * the temporary of the velocity swap (the Vec at 0xD4, StcoliScratch.tmp in stcoli.h). */
typedef struct BgRaiScratch {
    /* 0x00 */ u8 unused_00[0xD4];
    /* 0xD4 */ Vec cam_pos;
} BgRaiScratch;

/* The game's random numbers (the original steps g_rand_seed inline). */
static inline s32 bg_rai_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* 1 when lo <= v <= hi. (inlined in the original) */
static inline s32 bg_rai_in_range(f32 v, f32 lo, f32 hi) {
    if (v > hi) {
        return 0;
    }
    if (v < lo) {
        return 0;
    }
    return 1;
}

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x001586A8 */
void bg_rai_load(void) {}

/* BgFuncs.init */
/* @orig main_rel 0x001586AC */
void bg_rai_init(void) {
    BgRaiWork* work = g_bg_work.work;
    s32 i;
    s32 j;
    s32 k;

    work->count = 0;
    for (i = 0; i < BG_RAI_OBJ_MAX; i++) {
        work->objs[i].active = 0;
        work->objs[i].vel.x = 0.0f;
        work->objs[i].vel.y = 0.0f;
        work->objs[i].vel.z = 0.0f;
        work->objs[i].spin.x = 0.0f;
        work->objs[i].spin.y = 0.0f;
        work->objs[i].spin.z = 0.0f;
    }
    for (i = 0; i < BG_RAI_GRID_X; i++) {
        for (j = 0; j < BG_RAI_GRID_Y; j++) {
            /* only the first 20 of the 40 cells of a row are cleared (as in the original) */
            for (k = 0; k < 20; k++) {
                work->grid[i][j][k] = 0;
            }
        }
    }
    bg_init_objects();
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x00158980 */
void bg_rai_pre_update(void) {}

/* BgFuncs.update */
/* @orig main_rel 0x00158984 */
void bg_rai_update(void) {
    BgRaiWork* work = g_bg_work.work;
    BgRaiScratch* lc = g_lc_work;
    BgRaiObject* obj;
    BgRaiObject* other;
    CarCourse* course;
    GXColor color;
    s32 screens;
    s32 i;
    s32 j;
    s32 hit;
    s32 inside;
    s16 car;
    f32 dx;
    f32 dy;
    f32 dz;

    bg_objects_animate_all();
    screens = camera_get_view_num();
    for (i = 0; i < screens; i++) {
        camera_set_view(i);
        car = camera_get_current_target();
        if (car >= 0) {
            course = car_get_course(car);
            if (course != NULL) {
                work->lap = course->laps_done + 1;
                break;
            }
        }
        camera_reset_viewport(i);
    }

    obj = work->objs;
    for (i = 0; i < work->count; i++, obj++) {
        if (work->lap == 2) {
            obj->spin.x = mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 300) / 300.0f));
            obj->spin.y = mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 600) / 600.0f));
            obj->spin.z = mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 900) / 900.0f));
            obj->obj->rot[0] += (s32)(256.0f * obj->spin.x);
            obj->obj->rot[1] += (s32)(768.0f * obj->spin.y);
            obj->obj->rot[2] += (s32)(1280.0f * obj->spin.z);
        } else {
            /* the rotation goes back to zero by 1% per frame */
            obj->obj->rot[0] = (s16)(s32)((f64)obj->obj->rot[0] + 0.01 * (f64)-obj->obj->rot[0]);
            obj->obj->rot[1] = (s16)(s32)((f64)obj->obj->rot[1] + 0.01 * (f64)-obj->obj->rot[1]);
            obj->obj->rot[2] = (s16)(s32)((f64)obj->obj->rot[2] + 0.01 * (f64)-obj->obj->rot[2]);
        }
        obj->obj->flags &= ~0x01000000u;
        if (obj->active != 0 && (work->lap == 1 || work->lap >= 3)) {
            if (obj->timer != 0) {
                obj->timer--;
            }
            obj->obj->pos.x += obj->vel.x;
            obj->obj->pos.y += obj->vel.y;
            obj->obj->pos.z += obj->vel.z;
            camera_get_eye(0, &lc->cam_pos);
            /* Objects that left the box of +-800 x +-500 x +-800 around the camera come back in on the
             * other side of the axes they are outside on. (The test of the z axis compares with
             * cam_pos.x + 800, not cam_pos.z + 800, in the original.) */
            inside = 0;
            if (bg_rai_in_range(obj->obj->pos.x, lc->cam_pos.x - 800.0f, 800.0f + lc->cam_pos.x) &&
                bg_rai_in_range(obj->obj->pos.y, lc->cam_pos.y - 500.0f, 500.0f + lc->cam_pos.y) &&
                bg_rai_in_range(obj->obj->pos.z, lc->cam_pos.z - 800.0f, 800.0f + lc->cam_pos.x)) {
                inside = 1;
            }
            if (!inside) {
                if (obj->obj->pos.x > 800.0f + lc->cam_pos.x) {
                    obj->obj->pos.x = lc->cam_pos.x - 800.0f;
                } else if (obj->obj->pos.x < lc->cam_pos.x - 800.0f) {
                    obj->obj->pos.x = 800.0f + lc->cam_pos.x;
                }
                if (obj->obj->pos.y > 500.0f + lc->cam_pos.y) {
                    obj->obj->pos.y = lc->cam_pos.y - 500.0f;
                } else if (obj->obj->pos.y < lc->cam_pos.y - 500.0f) {
                    obj->obj->pos.y = 500.0f + lc->cam_pos.y;
                }
                if (obj->obj->pos.z > 800.0f + lc->cam_pos.z) {
                    obj->obj->pos.z = lc->cam_pos.z - 800.0f;
                } else if (obj->obj->pos.z < lc->cam_pos.z - 800.0f) {
                    obj->obj->pos.z = 800.0f + lc->cam_pos.z;
                }
            }
            /* Two objects closer than 200 swap their velocities; the hitting object stops and the next
             * one starts moving. */
            hit = 0;
            other = work->objs;
            for (j = 0; j < work->count; j++, other++) {
                if (i == j || obj->timer != 0) {
                    continue;
                }
                dx = obj->obj->pos.x - other->obj->pos.x;
                dy = obj->obj->pos.y - other->obj->pos.y;
                dz = obj->obj->pos.z - other->obj->pos.z;
                if (ppc_len2(dx, dy, dz) <= 40000.0f) {
                    hit = 1;
                    lc->cam_pos = obj->vel;
                    obj->vel = other->vel;
                    other->vel = lc->cam_pos;
                }
            }
            if (hit) {
                obj->active = 0;
                work->objs[work->next].active = 1;
                work->objs[work->next].timer = 60;
                work->next++;
            }
        }
        if (work->next >= work->count) {
            work->next = 0;
        }
    }
    color.r = 100;
    color.g = 100;
    color.b = 100;
    color.a = 0;
    bg_set_clear_color(&color);
}

/* BgFuncs.free (nothing to do). */
/* @orig main_rel 0x0015903C */
void bg_rai_free(void) {}

/* BgFuncs.draw */
/* @orig main_rel 0x00159040 */
void bg_rai_draw(void) { bg_draw_objects_default(); }

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x00159060 */
void bg_rai_unused_hook(void) {}

/* BgFuncs.model_func (no model of the background is handled). */
/* @orig main_rel 0x00159064 */
s32 bg_rai_model_func(s32 index, void* item) {
    (void)index;
    (void)item;
    return 0;
}

/* BgFuncs.object_func: registers the scene objects of object pattern 0: snaps the object to the grid of
 * 100 unit cells (x and y -1000..900, z -2000..1900), gives it a random velocity along one axis and
 * lets the first BG_RAI_ACTIVE_START move. */
/* @orig main_rel 0x0015906C */
s32 bg_rai_object_func(s32 index, void* item) {
    BgRaiWork* work = g_bg_work.work;
    ColiObject* coli = item;
    BgRaiObject* obj;
    f32 speed;
    s32 r;
    s32 cell;

    if (index != 0 || coli == NULL) {
        return 1;
    }
    coli->mtx = NULL;
    obj = &work->objs[work->count];
    obj->obj = coli;
    obj->unk_20.x = 0.0f;
    obj->unk_20.y = 0.0f;
    obj->unk_20.z = 0.0f;
    if (work->count < BG_RAI_ACTIVE_START) {
        obj->active = 1;
        obj->timer = 60;
    } else {
        obj->active = 0;
    }
    /* A speed of 8..10 (r is 0..0x7FFF) along x, y or z, then a random sign. */
    r = bg_rai_rand();
    speed = (f32)(10.0 * (0.8 + 0.2 * (f64)((f32)r / 32767.0f)));
    switch (bg_rai_rand() % 3) {
    case 0:
        obj->vel.x = speed;
        obj->vel.y = 0.0f;
        obj->vel.z = 0.0f;
        break;
    case 1:
        obj->vel.x = 0.0f;
        obj->vel.y = speed;
        obj->vel.z = 0.0f;
        break;
    case 2:
        obj->vel.x = 0.0f;
        obj->vel.y = 0.0f;
        obj->vel.z = speed;
        break;
    }
    if (bg_rai_rand() % 2 != 0) {
        obj->vel.x *= -1.0f;
        obj->vel.y *= -1.0f;
        obj->vel.z *= -1.0f;
    }
    /* The grid cell per axis, clamped to the grid; the object is moved onto its cell's position and the
     * cell is marked in work->grid. */
    cell = (s32)(10.0f + coli->pos.x / 100.0f);
    if (cell < 0) {
        cell = 0;
    } else if (cell > BG_RAI_GRID_X - 1) {
        cell = BG_RAI_GRID_X - 1;
    }
    obj->cell_x = cell;
    cell = (s32)(10.0f + coli->pos.y / 100.0f);
    if (cell < 0) {
        cell = 0;
    } else if (cell > BG_RAI_GRID_Y - 1) {
        cell = BG_RAI_GRID_Y - 1;
    }
    obj->cell_y = cell;
    cell = (s32)(20.0f + coli->pos.z / 100.0f);
    if (cell < 0) {
        cell = 0;
    } else if (cell > BG_RAI_GRID_Z - 1) {
        cell = BG_RAI_GRID_Z - 1;
    }
    obj->cell_z = cell;
    coli->pos.x = 100.0f * (f32)obj->cell_x - 1000.0f;
    coli->pos.y = 100.0f * (f32)obj->cell_y - 1000.0f;
    coli->pos.z = 100.0f * (f32)obj->cell_z - 2000.0f;
    work->grid[obj->cell_x][obj->cell_y][obj->cell_z] = 1;
    work->count++;
    work->next = BG_RAI_ACTIVE_START;
    return 1;
}

/* ---- Bitmap pools ---- */

/* s_bitmap_pool_cardt_ctgrs: the categories of bmp_cardt.arc. */
static const s16 s_bitmap_pool_cardt_ctgrs[] = {
    33, 43, 15, 21, 14, 44, 6,  12, 17, 23, 27, 39, 10, 4,  7,  38, 16, 20, 35, 22, 31, 41,
    28, 42, 19, 45, 26, 25, 8,  5,  11, 13, 36, 29, 24, 40, 37, 30, 18, 34, 32, 9,  -1,
};
/* s_bitmap_pool_carname_ctgrs: the categories of bmp_carname.arc. */
static const s16 s_bitmap_pool_carname_ctgrs[] = {
    74, 84, 56, 62, 55, 85, 48, 53, 58, 64, 68, 80, 51, 46, 49, 79, 57, 61, 76, 63, 72,
    82, 69, 83, 60, 86, 67, 66, 50, 47, 52, 54, 77, 70, 65, 81, 78, 71, 59, 75, 73, -1,
};
/* s_bitmap_pool_stg_ctgrs: the categories of bmp_stg.arc. */
static const s16 s_bitmap_pool_stg_ctgrs[] = {
    181, 182, 173, 179, 184, 178, 177, 174, 180, 185, 176, 175, 183, -1,
};

/* s_bitmap_pools */
static BitmapPool s_bitmap_pools[BITMAP_POOL_NUM] = {
    {NULL, NULL, {0}, 0, 0, 0, {0}, 0, 0, 0},
    {"/bmp/bmp_cardt.arc", s_bitmap_pool_cardt_ctgrs, {0}, 0, 0, 1, {0}, 2, 0, 0},
    {"/bmp/bmp_carname.arc", s_bitmap_pool_carname_ctgrs, {0}, 0, 0, 4, {0}, 2, 0, 0},
    {"/bmp/bmp_stg.arc", s_bitmap_pool_stg_ctgrs, {0}, 0, 0, 1, {0}, 2, 0, 0},
};

/* s_bitmap_pool_of_ctgr: the pool of each bitmap category (0: none). */
static s32 s_bitmap_pool_of_ctgr[BITMAP_CTGR_NUM];

static void bitmap_pool_setup(s32 pool, s32 permanent);
static s16 bitmap_pool_touch(s16 ctgr, BitmapPool* p);

/* The next ring index. (inlined in the original) */
static inline s16 bitmap_pool_next(s32 i) {
    i++;
    if (i > BITMAP_POOL_RING - 1) {
        return 0;
    }
    if (i < 0) {
        return BITMAP_POOL_RING - 1;
    }
    return (s16)i;
}

/* Requests a pool's archive with its default heap. */
/* @orig main_rel 0x00159440 */
void bitmap_pool_open(s32 pool, s32 permanent) {
    s_bitmap_pools[pool].heap = s_bitmap_pools[pool].default_heap;
    bitmap_pool_setup(pool, permanent);
}

/* Sets the heap of bitmap pool pool, then sets the pool up (bitmap_pool_setup with permanent). Called by
 * game_course_intro_init and game_customize_init. */
/* @orig main_rel 0x00159478 */
void bitmap_pool_open_heap(s32 pool, s32 permanent, s32 heap) {
    s_bitmap_pools[pool].heap = heap;
    bitmap_pool_setup(pool, permanent);
}

/* Requests the archive into ARAM (its files stay findable by name), assigns its categories to the pool
 * and empties the ring. */
/* @orig main_rel 0x001594AC */
static void bitmap_pool_setup(s32 pool, s32 permanent) {
    BitmapPool* p = &s_bitmap_pools[pool];
    s32 i;

    if (p->max >= BITMAP_POOL_RING) {
        OSReport("max_ctgr is revised because it's too large. \n");
    }
    if (permanent) {
        load_request_file(p->arc_name, LOAD_REQ_ARCHIVE_FILES_PERMANENT);
    } else {
        load_request_file(p->arc_name, LOAD_REQ_ARCHIVE_FILES);
    }
    for (i = 0; p->ctgrs[i] != -1; i++) {
        s_bitmap_pool_of_ctgr[p->ctgrs[i]] = pool;
    }
    mem_set_fast(p->ring, 0, sizeof(p->ring));
    p->head = 1;
    p->tail = 0;
    p->permanent = permanent;
}

/* Makes sure the category of a sprite is loaded if it belongs to a pool: an already loaded category
 * becomes the most recently used one, else it is loaded (after unloading the oldest one when the pool
 * has max loaded). Returns 0 when the category has no pool. */
/* @orig main_rel 0x00159588 */
s32 bitmap_pool_request(u32 sprite_id) {
    s16 ctgr = (s16)(sprite_id >> 8);
    s32 pool = s_bitmap_pool_of_ctgr[ctgr];
    BitmapPool* p;
    s16 count;

    if (pool == 0) {
        return 0;
    }
    p = &s_bitmap_pools[pool];
    count = (s16)(p->tail - p->head + 1);
    if (count < 0) {
        count = (s16)(count + BITMAP_POOL_RING);
    }
    if (g_bitmap_ctgrs[ctgr].loaded) {
        bitmap_pool_touch(ctgr, p);
    } else {
        if (count >= p->max) {
            bitmap_unload_ctgr_keep_heap(p->ring[p->head]);
            p->head = bitmap_pool_next(p->head);
        }
        p->tail = bitmap_pool_next(p->tail);
        p->ring[p->tail] = ctgr;
        bitmap_load_ctgr_to_heap(p->ring[p->tail], p->heap);
    }
    return 1;
}

/* Unloads every category of the pool; a permanent archive becomes temporary again and its categories
 * leave the pool. */
/* @orig main_rel 0x001596DC */
void bitmap_pool_close(s32 pool) {
    BitmapPool* p = &s_bitmap_pools[pool];
    s32 n = 0;
    s32 i;

    while (p->tail + 1 != p->head && !(p->tail == BITMAP_POOL_RING - 1 && p->head == 0)) {
        bitmap_unload_ctgr_keep_heap(p->ring[p->head]);
        p->head = bitmap_pool_next(p->head);
        n++;
        if (n > BITMAP_POOL_RING) {
            break;
        }
    }
    if (p->permanent != 0) {
        for (i = 0; p->ctgrs[i] != -1; i++) {
            /* (the original tests the low byte of the returned count) */
            if ((s8)load_make_temporary(g_bitmap_ctgrs[p->ctgrs[i]].file_names[g_language]) != 0) {
                s_bitmap_pool_of_ctgr[p->ctgrs[i]] = 0;
            }
        }
    }
}

/* Moves ctgr to the tail of the ring (most recently used): the entries after it move one place
 * towards the head. Returns the index where the walk stopped (-1 after more than 16 steps). */
/* @orig main_rel 0x00159804 */
static s16 bitmap_pool_touch(s16 ctgr, BitmapPool* p) {
    s16 i = p->head;
    s16 next;
    s32 n = 0;
    s32 found = 0;

    while (p->tail + 1 != i && !(p->tail == BITMAP_POOL_RING - 1 && i == 0)) {
        next = bitmap_pool_next(i);
        if (ctgr == p->ring[i]) {
            found = 1;
        }
        if (found) {
            p->ring[i] = p->ring[next];
        }
        i = next;
        n++;
        if (n > BITMAP_POOL_RING) {
            i = -1;
            break;
        }
    }
    p->ring[p->tail] = ctgr;
    return i;
}

/* ---- Record codes ---- */

/* s_record_code */
static RecordCode s_record_code;

/* The console number in the ID code. main.dol 0x8003D4C0 (eight instructions of hand-written assembly among the CRI
 * middleware; record_code_make_id calls it at main_rel 0x15AC50) returns the XOR of the processor's special-purpose
 * registers 924, 925, 926 and 927 (mfspr). 924..926 hold the Gekko's electronic chip id (ECID), written in the
 * factory, so the number differs from one GameCube to the next. It becomes the low 32 bits of the player's ID code
 * (record_code_make_id: above it 26 bits of the memory card's save time and 6 bits of the second byte of the user
 * name), shown as "ID: dddd-dddd-dddd-dddd-dddd" on the internet ranking panel of TIME ATTACK > RECORDS. Through the
 * ID code it is also part of the checksum of every record password (record_code_checksum) and of the random seed
 * g_rand_seed that record_code_make_id leaves behind (it runs on every frame the panel is shown).
 * port: a PC has no such number, so 0 stands in. The ID code then depends only on the save time
 * and the user name, and is the same on every PC. The original's recorded state that the digest tests compare with
 * (docs/TESTING.md) was made with 0 in these registers too, so both make the same ID codes and passwords and leave
 * the same g_rand_seed.
 * To match one real console, return its number here: the XOR of its registers 924..927, read on that console with a
 * homebrew program. The passwords were made for the internet ranking of the F-ZERO official website (named by
 * pilotpoint_password_draw). A password is checked together with the NAME and ID shown with it, because its checksum
 * covers both, so any number here gives a set that agrees with itself and nothing has to change for the website.
 * Changing the number changes the ID codes, the passwords and g_rand_seed after the panel: the pictures of the
 * records scenarios, and the digest tests' comparison with the original's state. */
static u32 record_code_chip_id(void) { return 0; }

/* Seeds the game's random numbers with the low byte of a code value and returns the first number.
 * (inlined in the original) */
static s32 record_code_rand_from(u32 value) {
    g_rand_seed = value ^ 0xCAE87FB5u;
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* The next of the game's random numbers. (inlined in the original) */
static s32 record_code_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* Digit `div` (a power of ten) of a code as a character. (inlined in the original) */
static char record_code_digit(u64 code, u64 div) { return (char)('0' + code / div % 10); }

/* The checksum of a record code: the ID code in 10-bit parts, the name (each byte twice, the second
 * time masked by a value of its position), the course, the packed value in parts of `bits` bits from
 * bit 0 up to below `end`, and 1 << (three bits) for ten 3-bit steps of the value. (written out in
 * each of the three branches of record_code_make in the original) */
static u64 record_code_checksum(u64 value, s32 bits, s32 end) {
    u64 sum = 0;
    u64 i;
    s32 k;

    for (k = 0; k < 64; k += 10) {
        sum += (s_record_code.id >> k) & 0x3FF;
    }
    for (i = 0; i < 16; i++) {
        sum += (u8)s_record_code.name[i];
        sum += (u8)s_record_code.name[i] & (((i + 1) * 0x1969) & 0x3FF);
    }
    sum += (u64)(s64)(s_record_code.course * 19);
    for (k = 0; k < end; k += bits) {
        sum += (value >> k) & ((1u << bits) - 1);
    }
    for (k = 0; k < 29; k += 3) {
        sum += (u64)(s64)(1 << ((value >> k) & 7));
    }
    return sum;
}

/* Sets the record to make a code for. time: ms; setting: the machine setting 0..100; parts: the custom
 * parts (only for custom machines, 0 when out of range); id: record_code_make_id's value. */
/* @orig main_rel 0x001598C4 */
void record_code_set(u32 time, u8 machine, u8 part0, u8 part1, u8 part2, u8 setting, u8 course, const char* name,
                     u64 id, u8 ax) {
    s32 i;
    s32 j;

    mem_copy_fast(s_record_code.name, name, sizeof(s_record_code.name));
    for (i = 0; i < 16; i += 2) {
        if (s_record_code.name[i] == 0) {
            for (j = i + 1; j < 16; j++) {
                s_record_code.name[j] = 0;
            }
            break;
        }
    }
    s_record_code.ax = ax;
    s_record_code.id = id;
    s_record_code.time = time & 0x3FFFF;
    s_record_code.machine = machine;
    s_record_code.course = course;
    s_record_code.setting = (u8)(s32)(0.0999001f * (f32)setting);
    if (machine >= RECORD_CODE_MACHINE_CUSTOM) {
        if (part0 < sel_get_part_kind_num(0)) {
            s_record_code.parts[0] = part0;
        } else {
            s_record_code.parts[0] = 0;
        }
        if (part1 < sel_get_part_kind_num(1)) {
            s_record_code.parts[1] = part1;
        } else {
            s_record_code.parts[1] = 0;
        }
        if (part2 < sel_get_part_kind_num(2)) {
            s_record_code.parts[2] = part2;
        } else {
            s_record_code.parts[2] = 0;
        }
    }
}

/* Makes the record code (s_record_code.text) of the record given to record_code_set. The value packs
 * the time (18 bits) and the machine: custom machines their three parts (5 bits each) and the setting
 * (4 bits) above, AX machines their AX index and the setting, the others their machine id and the
 * setting; a checksum is put above it, a random multiple (seeded by the low byte, which it leaves
 * alone) is added and the decimal digits are written in a mixed order with dashes. */
/* Called by pilotpoint_password_init and sel_record_disp_code. */
/* @orig main_rel 0x00159AE0 */
void record_code_make(void) {
    RecordCode* rc = &s_record_code;
    u8 ax_index;
    u64 value;
    u64 sum;
    u64 code;
    s32 r;

    /* ax_index is 0 unless rc->ax is set; with 0, a machine below RECORD_CODE_MACHINE_CUSTOM takes the last branch. */
    if (rc->ax != 0) {
        ax_index = ax_machine_index(rc->machine);
    } else {
        ax_index = 0;
    }
    /* Custom machine: the 12 checksum bits go at bit 37; 15 digits in groups of 3, 4, 4 and 4 (dashes at
     * text[3], [8] and [13]). */
    if (rc->machine >= RECORD_CODE_MACHINE_CUSTOM) {
        value = rc->time + ((u64)rc->parts[0] << 18) + ((u64)rc->parts[1] << 23) + ((u64)rc->parts[2] << 28) +
                ((u64)rc->setting << 33);
        sum = record_code_checksum(value, 12, 48);
        value += (sum & 0xFFF) << 37;
        r = record_code_rand_from((u32)(value & 0xFF));
        code = value + ((u64)((s64)r * 0x31AFD498DLL) & ~(u64)0xFF);
        rc->text[0] = record_code_digit(code, 100000000000000ull);
        rc->text[5] = record_code_digit(code, 10000000000000ull);
        rc->text[10] = record_code_digit(code, 1000000000000ull);
        rc->text[3] = '-';
        rc->text[1] = record_code_digit(code, 100000000000ull);
        rc->text[6] = record_code_digit(code, 10000000000ull);
        rc->text[11] = record_code_digit(code, 1000000000ull);
        rc->text[15] = record_code_digit(code, 100000000ull);
        rc->text[8] = '-';
        rc->text[2] = record_code_digit(code, 10000000ull);
        rc->text[7] = record_code_digit(code, 1000000ull);
        rc->text[12] = record_code_digit(code, 100000ull);
        rc->text[16] = record_code_digit(code, 10000ull);
        rc->text[13] = '-';
        rc->text[4] = record_code_digit(code, 1000ull);
        rc->text[9] = record_code_digit(code, 100ull);
        rc->text[14] = record_code_digit(code, 10ull);
        rc->text[17] = (char)('0' + code % 10);
        rc->text[18] = '\0';
        /* AX machine: the 10 checksum bits go at bit 26; 11 digits in groups of 3, 4 and 4 (dashes at text[3]
         * and [8]). */
    } else if (ax_index != 0) {
        value = rc->time + (((u32)ax_index << 18) + ((u32)rc->setting << 22));
        sum = record_code_checksum(value, 10, 40);
        value += (u64)(s64)(s32)(sum & 0x3FF) << 26;
        r = record_code_rand_from((u32)(value & 0xFF));
        code = value + ((u64)((s64)r * 0xE90ED) & ~(u64)0xFF);
        rc->text[0] = record_code_digit(code, 10000000000ull);
        rc->text[4] = record_code_digit(code, 1000000000ull);
        rc->text[7] = record_code_digit(code, 100000000ull);
        rc->text[3] = '-';
        rc->text[1] = record_code_digit(code, 10000000ull);
        rc->text[5] = record_code_digit(code, 1000000ull);
        rc->text[9] = record_code_digit(code, 100000ull);
        rc->text[11] = record_code_digit(code, 10000ull);
        rc->text[8] = '-';
        rc->text[2] = record_code_digit(code, 1000ull);
        rc->text[6] = record_code_digit(code, 100ull);
        rc->text[10] = record_code_digit(code, 10ull);
        rc->text[12] = (char)('0' + code % 10);
        rc->text[13] = '\0';
        /* Other machines: the 11 checksum bits go at bit 28; 12 digits in groups of 4 (dashes at text[4] and
         * [9]). */
    } else {
        value = rc->time + (((u32)rc->machine << 18) + ((u32)rc->setting << 24));
        sum = record_code_checksum(value, 11, 64);
        value += (u64)(s64)(s32)(sum & 0x7FF) << 28;
        r = record_code_rand_from((u32)(value & 0xFF));
        code = value + ((u64)((s64)r * 0xD1A94A) & ~(u64)0xFF);
        rc->text[0] = record_code_digit(code, 100000000000ull);
        rc->text[3] = record_code_digit(code, 10000000000ull);
        rc->text[7] = record_code_digit(code, 1000000000ull);
        rc->text[11] = record_code_digit(code, 100000000ull);
        rc->text[4] = '-';
        rc->text[1] = record_code_digit(code, 10000000ull);
        rc->text[5] = record_code_digit(code, 1000000ull);
        rc->text[8] = record_code_digit(code, 100000ull);
        rc->text[12] = record_code_digit(code, 10000ull);
        rc->text[9] = '-';
        rc->text[2] = record_code_digit(code, 1000ull);
        rc->text[6] = record_code_digit(code, 100ull);
        rc->text[10] = record_code_digit(code, 10ull);
        rc->text[13] = (char)('0' + code % 10);
        rc->text[14] = '\0';
    }
}

/* The record code text record_code_make writes. Called by pilotpoint_password_draw and
 * sel_record_disp_code_panel. */
/* @orig main_rel 0x0015AC00 */
char* record_code_get_text(void) { return s_record_code.text; }

/* Makes the player's ID code (s_record_code.id_text) and returns its value: the save time (26 bits) and
 * six bits of the user name above the chip id; every bit but the four that give the random seed (13, 20,
 * 32, 33) is flipped by random numbers, and the decimal digits (lowest first, groups of four) of all
 * but the first five characters get the digits of a product of three more random numbers added. */
/* Called by sel_record_disp_code. */
/* @orig main_rel 0x0015AC10 */
u64 record_code_make_id(void) {
    u64 id;
    u64 bit;
    u64 scramble;
    u64 k;
    u32 hi;
    s32 r;
    s32 r1;
    s32 r2;
    s32 r3;
    char* c;

    hi = (memcard_get_save_time() & 0x3FFFFFF) + ((u32)((u8)g_save_data.user_name[1] & 0x3F) << 26);
    id = ((u64)hi << 32) + record_code_chip_id();
    r = record_code_rand_from(
        (u32)((((id & 0x300000000ull) >> 32) + ((id & 0x2000) >> 11) + ((id & 0x100000) >> 17)) & 0xFF));
    /* Bits 13, 20, 32 and 33 (the seed's bits) keep their value; every other bit k is flipped when
     * r % (k + 11), with r taken as an unsigned 64-bit value, is odd. */
    for (k = 0; k < 64; k++) {
        if (k == 13 || k == 20 || k - 32 < 2) {
            continue;
        }
        bit = ((id >> k) & 1) + (((u64)(s64)r % (k + 11)) & 1);
        id &= ~((u64)1 << k);
        if ((bit & 1) != 0) {
            id |= (u64)1 << k;
        }
    }
    /* id_text[0..23]: the 20 decimal digits of id, lowest first, in groups of four with dashes at [4], [9],
     * [14] and [19]. */
    s_record_code.id_text[0] = (char)('0' + id % 10);
    s_record_code.id_text[1] = record_code_digit(id, 10ull);
    s_record_code.id_text[2] = record_code_digit(id, 100ull);
    s_record_code.id_text[3] = record_code_digit(id, 1000ull);
    s_record_code.id_text[4] = '-';
    s_record_code.id_text[5] = record_code_digit(id, 10000ull);
    s_record_code.id_text[6] = record_code_digit(id, 100000ull);
    s_record_code.id_text[7] = record_code_digit(id, 1000000ull);
    s_record_code.id_text[8] = record_code_digit(id, 10000000ull);
    s_record_code.id_text[9] = '-';
    s_record_code.id_text[10] = record_code_digit(id, 100000000ull);
    s_record_code.id_text[11] = record_code_digit(id, 1000000000ull);
    s_record_code.id_text[12] = record_code_digit(id, 10000000000ull);
    s_record_code.id_text[13] = record_code_digit(id, 100000000000ull);
    s_record_code.id_text[14] = '-';
    s_record_code.id_text[15] = record_code_digit(id, 1000000000000ull);
    s_record_code.id_text[16] = record_code_digit(id, 10000000000000ull);
    s_record_code.id_text[17] = record_code_digit(id, 100000000000000ull);
    s_record_code.id_text[18] = record_code_digit(id, 1000000000000000ull);
    s_record_code.id_text[19] = '-';
    s_record_code.id_text[20] = record_code_digit(id, 10000000000000000ull);
    s_record_code.id_text[21] = record_code_digit(id, 100000000000000000ull);
    s_record_code.id_text[22] = record_code_digit(id, 1000000000000000000ull);
    s_record_code.id_text[23] = record_code_digit(id, 10000000000000000000ull);

    /* Seed id % 1000 XOR 0xCAE87FB5; the digits of the three numbers' product (unsigned 64-bit), lowest
     * first, are added mod 10 to the digits from id_text[5] on, dashes skipped. */
    g_rand_seed = (u32)(id % 1000) ^ 0xCAE87FB5u;
    r1 = record_code_rand();
    r2 = record_code_rand();
    r3 = record_code_rand();
    scramble = (u64)((s64)r3 * ((s64)r2 * (s64)r1));
    for (k = 5; k < 24; k++) {
        c = &s_record_code.id_text[k];
        if (*c == '-') {
            continue;
        }
        *c = (char)(*c + (char)(scramble % 10));
        if ((u8)*c > '9') {
            *c = (char)(*c - 10);
        }
        scramble /= 10;
    }
    s_record_code.id_text[24] = '\0';
    return id;
}

/* Part 0 of the record code's machine (s_record_code.parts[0]). Called by pilotpoint_password_draw. */
/* @orig main_rel 0x0015B3E8 */
u8 record_code_get_part0(void) { return s_record_code.parts[0]; }

/* Part 1 of the record code's machine (s_record_code.parts[1]). Called by pilotpoint_password_draw. */
/* @orig main_rel 0x0015B3F8 */
u8 record_code_get_part1(void) { return s_record_code.parts[1]; }

/* Part 2 of the record code's machine (s_record_code.parts[2]). Called by pilotpoint_password_draw. */
/* @orig main_rel 0x0015B408 */
u8 record_code_get_part2(void) { return s_record_code.parts[2]; }

/* The player's ID code as text (record_code_make_id). */
/* @orig main_rel 0x0015B418 */
char* record_code_get_id_text(void) { return s_record_code.id_text; }
