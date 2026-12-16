/* ax_data.c - data of the F-ZERO AX (arcade) link (main.rel 0x128B00-0x128F0F). See ax_data.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "main/ax_data.h"
#include "dol/main_data.h"
#include "main/sel_static_disp.h"
/* clang-format on */

/* .data 0x405C0: the AX courses (course ids). */
static u8 s_ax_courses[AX_COURSE_NUM] = {0x24, 0x1F, 0x20, 0x21, 0x22, 0x23};

/* The next value of the game's random numbers (0 .. 0x7FFF, inlined in the original). */
static inline u32 ax_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (g_rand_seed >> 16) & 0x7FFF;
}

/* The AX machine's part of kind part: 7 for part 0, 10 for part 1, 4 for part 2, sel_get_random_machine() for
 * any other part. Called by pilotpoint_garage_setup, pilotpoint_garage_load_models,
 * pilotpoint_garage_draw_preview and sel_init_ax_machine. */
/* @orig main_rel 0x00128B00 */
s32 ax_machine_get_part(s16 part) {
    switch (part) {
        case 0:
            return 7;
        case 1:
            return 10;
        case 2:
            return 4;
        default:
            return sel_get_random_machine();
    }
}

/* Random colours for three parts: each part's first colour is ax_rand() % 10, the next two follow it mod 10;
 * each part's third colour becomes 15 when another ax_rand() is odd; extra is ax_rand() % 20.
 * Called by pilotpoint_garage_setup. */
/* @orig main_rel 0x00128B60 */
void ax_random_colors(u8* p0_c0, u8* p0_c1, u8* p0_c2, u8* p1_c0, u8* p1_c1, u8* p1_c2, u8* p2_c0, u8* p2_c1, u8* p2_c2,
                      u8* extra) {
    *p0_c0 = (s32)ax_rand() % 10;
    *p0_c1 = (*p0_c0 + 1) % 10;
    *p0_c2 = (*p0_c0 + 2) % 10;
    *p1_c0 = (s32)ax_rand() % 10;
    *p1_c1 = (*p1_c0 + 1) % 10;
    *p1_c2 = (*p1_c0 + 2) % 10;
    *p2_c0 = (s32)ax_rand() % 10;
    *p2_c1 = (*p2_c0 + 1) % 10;
    *p2_c2 = (*p2_c0 + 2) % 10;
    if (ax_rand() & 1) {
        *p0_c2 = 15;
    }
    if (ax_rand() & 1) {
        *p1_c2 = 15;
    }
    if (ax_rand() & 1) {
        *p2_c2 = 15;
    }
    *extra = (s32)ax_rand() % 20;
}

/* The position of course in the AX course list s_ax_courses, AX_COURSE_NUM when it is not in it. Called by
 * pilotpoint_has_password, pilotpoint_password_draw, pilotpoint_password_init, sel_ax_entry_row_disp,
 * sel_course_ax_disp and sel_setup_race. */
/* @orig main_rel 0x00128DD8 */
u8 ax_course_index(u8 course) {
    u8 i;

    for (i = 0; i < AX_COURSE_NUM; i++) {
        if (s_ax_courses[i] == course) {
            return i;
        }
    }
    return i;
}

/* The AX index of machine: its position 1 .. AX_MACHINE_NUM - 1 in the list below, 0 when it is not in that
 * part of the list (the AX machine 0x31 itself also gives 0). Called by record_code_make. */
/* @orig main_rel 0x00128E10 */
u8 ax_machine_index(u8 machine) {
    /* the AX machine (0x31) and the machine ids of the AX list (a constant table copied to the stack) */
    u8 machines[AX_MACHINE_NUM] = {0x31, 0x06, 0x02, 0x05, 0x04, 0x28, 0x24, 0x27,
                                   0x20, 0x23, 0x21, 0x25, 0x22, 0x26, 0x1F};
    u8 i;

    for (i = 1; i < AX_MACHINE_NUM; i++) {
        if (machines[i] == machine) {
            break;
        }
    }
    if (i == AX_MACHINE_NUM) {
        i = 0;
    }
    return i;
}

/* Fills rec with fixed values whatever index is: time 1 min 2 s 3 ms, machine 0, face 1, a second time of
 * 5 min 6 s 7 ms with machine 4, 982 runs; the setting is g_frame_counter % 255. */
/* @orig main_rel 0x00128E8C */
void ax_get_record(u8 index, AxRecord* rec) {
    (void)index;
    rec->minutes = 1;
    rec->seconds = 2;
    rec->milliseconds = 3;
    rec->machine = 0;
    rec->setting = (u8)((u32)g_frame_counter % 255);
    rec->face = 1;
    rec->unk_0F = 2;
    rec->unk_0A = 1234;
    rec->second_time_minutes = 5;
    rec->second_time_seconds = 6;
    rec->second_time_milliseconds = 7;
    rec->second_time_machine = 4;
    rec->runs = 982;
}
