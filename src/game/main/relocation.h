/* relocation.c - loading/unloading of the game's relocatable modules (fze.<name>.rel), the size
 * getters of the render mode in use, and the progressive-scan prompt shown at start-up with the
 * screen mode setting (the last two share their data with prog.c). */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_MAIN_RELOCATION_H
#define FZGX_MAIN_RELOCATION_H

#define UNIT_main_rel_relocation

#include "game.h"

typedef struct GameModule GameModule; /* dol/modules.h */

/* Modules that can be loaded at the same time (they are unloaded in the reverse order). */
#define REL_MODULE_MAX 10

/* A module loaded by rel_load; the caller owns it and passes it to RelDest. */
typedef struct RelModule {
    /* 0x00 */ const GameModule* module; /* port: the module's table entry; console: OSModuleHeader* of
                                            the module image in the heap. NULL: not loaded */
    /* 0x04 */ void* bss;                /* console: the module's .bss when it was allocated on its
                                            own; port: always NULL */
} RelModule;                             /* size = 0x8 */

/* States of the progressive-scan prompt (ProgPrompt.state; 1 is not used). */
typedef enum ProgPromptState {
    PROG_PROMPT_ASK = 0,    /* "Would you like to display in Progressive Scan Mode?" YES / NO */
    PROG_PROMPT_APPLY = 2,  /* switch to the chosen mode */
    PROG_PROMPT_SWITCH = 3, /* wait while the video mode changes */
    PROG_PROMPT_RESULT = 4, /* "Screen display has been set to ... Mode." */
    PROG_PROMPT_WAIT = 5,   /* question shown without cursor until fade_is_active() returns 0 (set by
                               prog.c 0xA6FA0 after starting fade_start), then PROG_PROMPT_ASK */
} ProgPromptState;

/* The progressive-scan prompt (Nintendo's start-up check: component cable connected and B held or
 * progressive scan saved in the IPL settings). */
typedef struct ProgPrompt {
    /* 0x00 */ s32 show;  /* the prompt is shown at start-up */
    /* 0x04 */ s8 state;  /* ProgPromptState */
    /* 0x05 */ u8 cursor; /* 1: YES (progressive scan), 0: NO (interlace) */
    /* 0x06 */ s16 timer; /* frames left in the current state */
} ProgPrompt;             /* size = 0x8 */

/* Screen modes (g_prog_screen_mode, applied to the render mode by prog.c 0xA6870):
 * modes 1 and 2 are the wide-screen ones. */
#define PROG_SCREEN_MODE_NUM 4

/* g_prog_screen_mode: the screen mode (0 .. PROG_SCREEN_MODE_NUM - 1). */
extern s32 g_prog_screen_mode;
/* g_prog_title_tasks: the task list (an EventList) the title module passes to prog_run_prompt
 * (title.c's s_tasks2); prog.c 0xA6FA0 hands it to fade_start as the fade's event list. */
extern void* g_prog_title_tasks;
/* g_prog_prompt: the progressive-scan prompt. */
extern ProgPrompt* g_prog_prompt;

void rel_load(const char* file_name, RelModule* mod);
void RelDest(RelModule* mod);
u16 video_get_fb_width(void);
u16 video_get_efb_height(void);
u16 video_get_xfb_height(void);
BOOL prog_is_wide_screen(void);
void prog_check_at_boot(void);
void prog_reset_prompt(void);
s32 prog_run_prompt(void* tasks);
void prog_next_screen_mode(void);
void prog_set_screen_mode(u8 mode);

#endif
