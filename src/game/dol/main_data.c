/* main_data.c - the zero-initialised globals of main.dol's .sbss that no function file of main.dol defines: the frame
 * counters (g_frame_counter, _b, _c) and g_main_data_unk_66C4, the main loop's skip flag and pass counter
 * (g_main_skip_frame, g_main_loop_count), the language request (g_language_request), the submode's frame count
 * (g_submode_frame_count) and the title module's flags that outlive the module (g_title_prog_done,
 * g_title_save_ready, g_title_boot).
 * In the original they lie in main.dol's .sbss 0x801A66A0-0x801A66CB, which the console clears at start-up
 * (__init_data), so every one starts at zero, as here. main.rel's main loop and the menu modules use them.
 * Data only: no function lives here. They are kept together in this order on purpose: another order would change
 * which global follows which in memory. Declared, with what each one means, in dol/main_data.h. */
/* Subsystem document: docs/game/program.md */
#include "game.h"
#include "dol/main_data.h"

s32 g_frame_counter;
u32 g_frame_counter_b;
u32 g_frame_counter_c;
u32 g_main_data_unk_66C4;
u8 g_main_skip_frame;
u32 g_main_loop_count;
s32 g_language_request;
s32 g_submode_frame_count;
u8 g_title_prog_done;
u8 g_title_save_ready;
u8 g_title_boot;
