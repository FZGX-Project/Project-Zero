/* ax_data.h - a small source file of main.rel between accessory.c and car_marker.c (main_rel
 * 0x128B00-0x128F0F; no file name string in the game, the name is ours): data of the F-ZERO AX
 * (arcade) link used by the machine select (sel), the pilot points module and the record displays:
 * the parts of the AX machine, random part colours, the AX course and machine lists, and a stand-in
 * record. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_MAIN_AX_DATA_H
#define FZGX_MAIN_AX_DATA_H

#define UNIT_main_rel_ax_data

#include "game.h"

/* Courses of the AX list (ax_course_index; ids 0x1F..0x24). */
#define AX_COURSE_NUM 6
/* Entries of the AX machine list (ax_machine_index; entry 0 is the AX machine itself). */
#define AX_MACHINE_NUM 15

/* A course record as ax_get_record returns it (a fixed stand-in: 1'02"003). The callers turn the time
 * into milliseconds (minutes * 60000 + seconds * 1000 + milliseconds). */
typedef struct AxRecord {
    /* 0x00 */ u8 minutes;
    /* 0x01 */ u8 seconds;
    /* 0x02 */ u16 milliseconds;
    /* 0x04 */ u8 machine;  /* its icon, from SEL_MACHINE_NUM on its parts' name (sel_disp_ax_record, pilotpoint.c) */
    /* 0x05 */ u8 parts[3]; /* body, cockpit, booster (sel_disp_parts_icon) */
    /* 0x08 */ u8 setting;  /* the machine setting slider, 0..100 (the stand-in: frame counter % 255) */
    /* 0x09 */ u8 face;     /* a cell of the pilots' face sheet (BITMAP_CTGR_SELFA) */
    /* 0x0A */ u16 unk_0A;
    /* 0x0C */ u8 unused_0C[3];
    /* 0x0F */ u8 unk_0F;
    /* 0x10 */ u8 second_time_machine; /* the second time of the arcade ghost panel (sel.c): its machine icon */
    /* 0x11 */ u8 second_time_minutes; /* and the time, printed like the course time */
    /* 0x12 */ u8 second_time_seconds;
    /* 0x13 */ u8 unused_13;
    /* 0x14 */ u16 second_time_milliseconds;
    /* 0x16 */ u8 unused_16[2];
    /* 0x18 */ u16 runs; /* printed "Participating %d Time(s)"; the callers only use the record when it is
                            non-zero */
    /* 0x1A */ u8 unused_1A[2];
} AxRecord; /* size = 0x1C (the function writes up to 0x1A) */

/* The parts of the AX machine: part 0..2 -> 7, 10, 4; anything else a random machine
 * (sel_static_disp main_rel 0x14D670). */
s32 ax_machine_get_part(s16 part);
/* Three random colour numbers for each of the three parts (each part: n, n + 1, n + 2 modulo 10, the
 * third one 15 at random) and a random number 0..19 in *extra. */
void ax_random_colors(u8* p0_c0, u8* p0_c1, u8* p0_c2, u8* p1_c0, u8* p1_c1, u8* p1_c2, u8* p2_c0, u8* p2_c1, u8* p2_c2,
                      u8* extra);
/* Index of `course` in the AX course list (0..5), AX_COURSE_NUM when it is not an AX course. */
u8 ax_course_index(u8 course);
/* Index of `machine` in the AX machine list (1..14), 0 when it is not in it. */
u8 ax_machine_index(u8 machine);
/* The record of AX course `index` (the function ignores `index` and fills a fixed record). */
void ax_get_record(u8 index, AxRecord* rec);

#endif
