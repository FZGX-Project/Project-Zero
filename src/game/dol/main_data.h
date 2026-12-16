/* main_data.h - the globals of main.dol that main.rel's main loop and the menu modules share (a few main.dol files
 * use them too): the frame counters, the main loop's skip flag and pass counter, the language request, the frame
 * count of the current submode and the title module's flags that outlive the module (all defined in dol/main_data.c),
 * the flags kept across a reset and the seed of the random numbers (dol/main.c), and the handle of the main heap
 * (dol/osalloc.c, which declares it too). The original has no file of their own for them: they lie in main.dol's
 * .sdata and .sbss among main.c's data. Also includes the headers of the AV engine's globals (dol/avsystem.h) and
 * of the controller record of the wheel library (dol/steering.h), which most of its users need too.
 * Why they are in data files of their own: docs/DECOMP.md. */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_DOL_MAIN_DATA_H
#define FZGX_DOL_MAIN_DATA_H

#include "game.h"
#include "dol/steering.h"
#include "dol/avsystem.h"

/* g_reboot_flags: 4 bytes the game keeps across a reset in the OS save region (main.dol 0x800057F8
 * copies them from the region at boot, main.rel saves them before resetting). Only one is used: */
extern u8 g_reboot_flags[4];
/* g_reboot_flags[REBOOT_FLAG_WIDE_SCREEN]: 1 while the screen mode is wide (set by main.rel prog.c from screen modes 1
 * and 2; after a hot reset main.rel prog_run_prompt sets the wide mode again). */
#define REBOOT_FLAG_WIDE_SCREEN 3

/* g_frame_counter: frame counter, incremented once per frame by the main loop of main.rel (main_rel
 * 0x5F8, together with g_frame_counter_b and g_frame_counter_c) while game_is_race_over_dup() returns 0; animations and
 * blinking colours (main.dol color_pulse_now) are timed by it. */
extern s32 g_frame_counter;
/* g_frame_counter_b, g_frame_counter_c: two more frame counters, cleared and stepped exactly like g_frame_counter by
 * main.rel main_prolog. b times animations of sel_static_disp.c, c blinking / fading in the sel and customize modules
 * (c % 60). */
extern u32 g_frame_counter_b;
extern u32 g_frame_counter_c;
/* g_main_data_unk_66C4: cleared at start-up by main_prolog together with the frame counters; nothing else uses
 * it. */
extern u32 g_main_data_unk_66C4;
/* g_main_skip_frame (.sbss of main.c by layout): cleared by the main loop of main.rel (main_prolog) before every mode
 * update; when set afterwards, the loop skips the screen effects, the memory card and part of the 2D drawing of that
 * frame and does not step the frame counters. No code of the game sets it. */
extern u8 g_main_skip_frame;

/* g_main_loop_count (.sbss): incremented on every pass of main.rel's main loop (main_rel 0x5C0), unlike
 * g_frame_counter also while game_is_race_over_dup() returns non-zero; cleared at start-up (main_rel 0x11C). The
 * title module's operation.c times an icon animation with it. */
extern u32 g_main_loop_count;

/* g_main_heap (.sdata, initial value -1): the handle of the game's main OS heap, the heap
 * main.rel allocates from by default (alloc_malloc / alloc_free). */
extern s32 g_main_heap;

/* g_language_request: language chosen in the options, made current (g_language) by
 * main.rel main_apply_language. */
extern s32 g_language_request;

/* g_submode_frame_count: frames since the current submode of main.rel started (cleared on every
 * submode change by mode_update, incremented once per frame by the main loop of main.rel). */
extern s32 g_submode_frame_count;

/* g_rand_seed (.sdata, initial value 1): seed of the game's random numbers; the menu modules and main.rel step it
 * inline: seed = seed * 0x676A4B6B + 0x33CB, value (seed >> 16) & 0x7FFF. */
extern u32 g_rand_seed;

/* Flags of the title module kept in main.dol's .sbss (among main.c's data; only the menu modules
 * use them), so that they survive the module being unloaded:
 * g_title_prog_done: the progressive-scan prompt was handled;
 * g_title_save_ready: the save data was initialised (main_rel 0x4FEC, 0xC3378, 0xF7A20);
 * g_title_boot: the next start-up logos are the boot ones (cannot be skipped, followed by the progressive-scan
 * prompt). */
extern u8 g_title_prog_done;
extern u8 g_title_save_ready;
extern u8 g_title_boot;

#endif
