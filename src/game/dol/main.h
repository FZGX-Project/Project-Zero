/* main.h - main.dol main.c: game_main (start-up of the console libraries and of the AV engine, the
 * start-up logo screen, start of the main program main.rel) and the disc error screen that is shown
 * while a disc read waits (cover open, no disc, wrong disc, read errors).
 * Declares main.c's functions and globals; used by main.rel, the menu modules and the port's app code. */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_DOL_MAIN_H
#define FZGX_DOL_MAIN_H

#define UNIT_main_main

#include "game.h"

/* Called while the disc error screen waits; the "skip" function returns non-zero to skip the check. */
typedef void (*DvdErrFunc)(void);
typedef s32 (*DvdErrSkipFunc)(void);

/* g_language: language of the game's texts (LANGUAGE_*), the index into per-language string tables (set at start-up by
 * main.dol 0x80005644). */
extern s32 g_language;

/* The languages (g_language), in the game's order: the interview module keeps their names as strings ("ENGLISH" ..
 * "JAPANESE", then "LANG_MAX"). The prefix is LANGUAGE_ because the Windows headers define LANG_* already. */
enum {
    LANGUAGE_ENGLISH,
    LANGUAGE_GERMAN,
    LANGUAGE_FRENCH,
    LANGUAGE_SPANISH,
    LANGUAGE_ITALIAN,
    LANGUAGE_JAPANESE,
    LANGUAGE_NUM
};

/* g_lc_work: 3 KB of the locked cache reserved at start-up (av_lc_alloc(3)), main.rel's scratch
 * memory (stage collision, ...). */
extern void* g_lc_work;

/* g_boot_logo_image: the start-up logo image (640x480 GX_TF_CMPR: "Nintendo" and "SEGA" on black).
 * port: on the console it is part of main.dol (.data 0x80095EC0, 0x25800 bytes; the pointer is .sdata
 * 0x801A63D0). The image is the disc's, never part of the program: the application reads it from the
 * user's sys/main.dol and points this at those bytes before game_main (src/app/dol_assets.cpp, checked
 * by their SHA-1). Until then, and when main.dol is missing or another release's, it points at a black
 * placeholder (all CMPR blocks zero: opaque black). Read-only: the console reuses that memory as scratch
 * after the start-up, the port gives every such user a buffer of its own. */
extern const void* g_boot_logo_image;

void game_main(void);
void boot_burn_time(void);
s32 dvderr_read(DVDFileInfo* file_info, void* addr, s32 length, s32 offset);
void dvderr_check(void);
DvdErrFunc dvderr_set_begin_func(DvdErrFunc func);
DvdErrFunc dvderr_set_end_func(DvdErrFunc func);
void dvderr_set_wait_func(DvdErrFunc func);
void dvderr_set_skip_func(DvdErrSkipFunc func);
u8 dvderr_is_in_wait_func(void);

#endif
