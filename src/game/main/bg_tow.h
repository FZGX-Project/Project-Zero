/* bg_tow.h - bg_tow.c of main.rel: background 15 (Aeropolis; entry 15 of background.c's function table; model
 * list "WINDOW01", object list "WINDOW01", "SEARCH01", "SEARCH_ARM01", "SEARCH_ARM02", "SCAMPOINT01",
 * "FLASH01"): the lit windows of the towers (model "WINDOW01" drawn at every "WINDOW01" scene object with two
 * scrolling texture matrices) and the searchlight ("SEARCH01" with its arm and flash parts) that follows the
 * machine of each screen, drawn once more at every "SCAMPOINT01" object.
 *
 * main_rel 0x153988-0x154707 (.rodata 0xD508-0xD597, .data 0x46408: the file name and assert strings). The
 * file name comes from the asserts of bg_tow_object_func. funcdb lists the next two functions (0x154708,
 * 0x154798) here too; they belong to rep_memcard.c (tools/decomp/unit_overrides.csv). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_TOW_H
#define FZGX_MAIN_BG_TOW_H

#define UNIT_main_rel_bg_tow

#include "game.h"
#include "dol/avload.h"

typedef struct ColiObject ColiObject;

/* "WINDOW01" objects bg_tow_object_func keeps (it stops the game when the count reaches the maximum). */
#define BG_TOW_WINDOW_MAX 64
/* "SEARCH_ARM01" / "SEARCH_ARM02" / "FLASH01" objects (parts of the searchlight) and "SCAMPOINT01" objects
 * (the same: the game stops when a count reaches the maximum). */
#define BG_TOW_SEARCH_PART_MAX 16
#define BG_TOW_SCAMPOINT_MAX 16
/* Screens (one searchlight direction each). */
#define BG_TOW_SCREEN_MAX 4

/* The searchlight: "SEARCH01" (the light), its parts, and per screen where it points (a point ahead of and
 * above the machine of the screen, followed at up to 5 units per frame). Cleared by bg_tow_init. */
typedef struct BgTowSearch {
    /* 0x000 */ s32 part_count;                            /* parts[] used */
    /* 0x004 */ s32 scampoint_count;                       /* scampoint_mtx[] used */
    /* 0x008 */ ColiObject* light;                         /* "SEARCH01" (NULL: no searchlight) */
    /* 0x00C */ ColiObject* parts[BG_TOW_SEARCH_PART_MAX]; /* "SEARCH_ARM01", "SEARCH_ARM02", "FLASH01" */
    /* 0x04C */ s32 part_is_flash[BG_TOW_SEARCH_PART_MAX]; /* "FLASH01": drawn only at the "SCAMPOINT01"s */
    /* 0x08C */ Vec target[BG_TOW_SCREEN_MAX];             /* where the light points (offsets its position too) */
    /* 0x0BC */ Vec car_dir[BG_TOW_SCREEN_MAX];            /* minus the z axis of the machine's orientation
                                                            * (0, 0, 1 without a machine); not read */
    /* 0x0EC */ Vec car_up[BG_TOW_SCREEN_MAX];             /* the y axis of the machine's orientation (0, 1, 0) */
    /* 0x11C */ Mtx car_rot[BG_TOW_SCREEN_MAX];            /* the machine's orientation (identity); not read */
    /* 0x1DC */ Vec goal[BG_TOW_SCREEN_MAX];               /* machine + 200 * course_fwd + 50 * car_up */
    /* 0x20C */ Vec course_fwd[BG_TOW_SCREEN_MAX];         /* the course direction at the machine (0, 0, 1) */
    /* 0x23C */ Mtx light_rot[BG_TOW_SCREEN_MAX];          /* rotation looking from the machine at `target` with
                                                            * car_up as up (identity without a machine) */
    /* 0x2FC */ Mtx scampoint_mtx[BG_TOW_SCAMPOINT_MAX];   /* position and rotation of each "SCAMPOINT01" */
} BgTowSearch;                                             /* size = 0x5FC (console) */

/* The work block of background 15 (BackgroundWork.work, 0x1704 bytes on the console; natively larger). The
 * windows: texture matrix 0 of the model scrolls by -0.15 in s per frame; each time s passes -0.95 it restarts
 * at 0.031 one row further (t = 0.005 - 0.032 * row); after the last row (t -0.923) texture matrix 1 scrolls
 * in t by +0.032 per frame until it passes 1, then everything starts again from row 0. */
typedef struct BgTowWork {
    /* 0x0000 */ s32 window_count;
    /* 0x0004 */ ColiObject* windows[BG_TOW_WINDOW_MAX];
    /* 0x0104 */ s32 window_row[BG_TOW_WINDOW_MAX];
    /* 0x0204 */ f32 window_s[BG_TOW_WINDOW_MAX];   /* texture matrix 0: translation in s */
    /* 0x0304 */ f32 window_t[BG_TOW_WINDOW_MAX];   /* texture matrix 0: translation in t */
    /* 0x0404 */ f32 window_t1[BG_TOW_WINDOW_MAX];  /* texture matrix 1: translation in t */
    /* 0x0504 */ Mtx window_mtx[BG_TOW_WINDOW_MAX]; /* the object's position and rotation */
    /* 0x1104 */ GmaModel* window_model;            /* model "WINDOW01" of the background */
    /* 0x1108 */ BgTowSearch search;
} BgTowWork; /* size = 0x1704 (console) */

void bg_tow_load(void);
void bg_tow_init(void);
void bg_tow_pre_update(void);
void bg_tow_update(void);
void bg_tow_free(void);
void bg_tow_draw(void);
void bg_tow_unused_hook(void);
s32 bg_tow_model_func(s32 index, void* item);
s32 bg_tow_object_func(s32 index, void* item);

#endif
