/* relocation.c - module loader (main.rel), render-mode size getters, progressive-scan prompt and
 * screen mode. */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "main/relocation.h"
#include "dol/main.h"
#include "dol/modules.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "dol/screen2d.h"
#include "main/prog.h"
#include "main/font.h"
/* clang-format on */

/* port: lbl_1_data_33FF0 also holds the formats of a module header dump the linker dropped (nothing
 * references them): "id                %d\n", "numSections       %d\n",
 * "sectionInfoOffset %08xh\n", "nameOffset        %08xh [%s]\n", "nameSize          %d\n", "\n",
 * "bssSize           %d\n", "relOffset         %08xh\n", "impOffset         %08xh\n",
 * "impSize           %08xh\n", "prolog            %08xh\n", "epilog            %08xh\n",
 * "unresolved        %08xh\n". */

/* s_rel_count: number of loaded modules. */
static s32 s_rel_count;
/* s_rel_stack: the loaded modules in load order (dtk size 0x2C: 10 entries + alignment). */
static RelModule* s_rel_stack[REL_MODULE_MAX];

/* g_prog_screen_mode */
s32 g_prog_screen_mode;
/* g_prog_title_tasks */
void* g_prog_title_tasks;
/* s_prog_prompt */
static ProgPrompt s_prog_prompt;
/* g_prog_prompt */
ProgPrompt* g_prog_prompt = &s_prog_prompt;

/* OSGetResetCode() after a reset with the reset button (hot reset). */
#define PROG_RESET_CODE_HOT 0x80000000u

/* Frames the question waits for an answer before taking the cursor's choice. */
#define PROG_ASK_FRAMES 600

#define PROG_LANGUAGE_NUM 6
#define PROG_LANGUAGE_JAPANESE 5

/* Rows of s_prog_messages. */
enum {
    PROG_MSG_ASK_1,              /* "Would you like to display in" */
    PROG_MSG_ASK_2,              /* "Progressive Scan Mode?" */
    PROG_MSG_YES,                /* "YES" */
    PROG_MSG_NO,                 /* "NO" */
    PROG_MSG_YES_CURSOR,         /* cursor drawn over "YES" */
    PROG_MSG_NO_CURSOR,          /* cursor drawn over "NO" */
    PROG_MSG_RESULT,             /* "Screen display has been set to" */
    PROG_MSG_RESULT_PROGRESSIVE, /* "Progressive Scan Mode." */
    PROG_MSG_RESULT_INTERLACE,   /* "Interlace Mode." */
    PROG_MSG_RESULT_END,         /* end of the sentence (Japanese only) */
    PROG_MSG_NUM
};

/* s_prog_messages (strings lbl_1_data_341BC .. lbl_1_data_34308): the texts of the prompt per
 * language (g_language): 0 English, 1-4 empty in this version, 5 Japanese (Shift-JIS; kana readings
 * of the kanji in [brackets]). The original copies the rows it draws to the stack first. */
static const char* const s_prog_messages[PROG_MSG_NUM][PROG_LANGUAGE_NUM] = {
    /* JP: "puroguresshibu moodo de" */
    {"Would you like to display in", "", "", "", "",
     "\x83\x76\x83\x8D\x83\x4F\x83\x8C\x83\x62\x83\x56\x83\x75\x83\x82\x81\x5B\x83\x68\x82\xC5"},
    /* JP: "hyouji shimasu ka?" (display?) */
    {"Progressive Scan Mode?", "", "", "", "",
     "\x95\x5C\x5B\x82\xD0\x82\xE5\x82\xA4\x5D\x8E\xA6\x5B\x82\xB6\x5D\x82\xB5\x82\xDC\x82\xB7\x82\xA9\x81\x48"},
    /* JP: "hai" */
    {"YES", "", "", "", "", "\x82\xCD\x82\xA2"},
    /* JP: "iie" */
    {"NO", "", "", "", "", "\x82\xA2\x82\xA2\x82\xA6"},
    /* JP: "[" two ideographic spaces "]" */
    {"<     >", "", "", "", "", "\x5B\x81\x40\x81\x40\x5D"},
    /* JP: "[" three ideographic spaces "]" */
    {"<    >", "", "", "", "", "\x5B\x81\x40\x81\x40\x81\x40\x5D"},
    /* JP: "gamen hyouji moodo wa" (the screen display mode) */
    {"Screen display has been set to", "", "", "", "",
     "\x89\xE6\x5B\x82\xAA\x5D\x96\xCA\x5B\x82\xDF\x82\xF1\x20\x5D\x95\x5C\x5B\x82\xD0\x82\xE5\x82\xA4\x5D"
     "\x8E\xA6\x5B\x82\xB6\x5D\x83\x82\x81\x5B\x83\x68\x82\xCD"},
    /* JP: "puroguresshibu moodo ni" */
    {"Progressive Scan Mode.", "", "", "", "",
     "\x83\x76\x83\x8D\x83\x4F\x83\x8C\x83\x62\x83\x56\x83\x75\x83\x82\x81\x5B\x83\x68\x82\xC9"},
    /* JP: "intaareesu moodo ni" */
    {"Interlace Mode.", "", "", "", "",
     "\x83\x43\x83\x93\x83\x5E\x81\x5B\x83\x8C\x81\x5B\x83\x58\x83\x82\x81\x5B\x83\x68\x82\xC9"},
    /* JP: "setto saremashita." (has been set.) */
    {"", "", "", "", "", "\x83\x5A\x83\x62\x83\x67\x82\xB3\x82\xEA\x82\xDC\x82\xB5\x82\xBD\x81\x42"},
};

/* Loads the module stored on the disc as `file_name` (e.g. "fze.title.rel") and runs its _prolog.
 * port: the console reads the whole file into a 32-byte aligned block of the current heap (line 72),
 * keeps the module's .bss behind its fixed part (OSModuleHeader.fixSize) when it fits in that block
 * or the block can be grown in place (main.dol 0x80009CD4, line 85), else allocates the .bss on its
 * own (line 88, kept in mod->bss); then links the module with OSLinkFixed (.bss in the block) or
 * OSLink (separate .bss) and calls OSModuleHeader.prolog. A failed read panics with
 * "Cant read module.\n" (line 100). The modules are part of the executable here, so the module table
 * replaces reading and linking; mod->bss stays NULL. */
/* @orig main_rel 0x000A5AA0 */
void rel_load(const char* file_name, RelModule* mod) {
    const GameModule* module;

    if (s_rel_count >= REL_MODULE_MAX) {
        OSReport("%s: ", file_name);
        OSPanic("relocation.c", 59, "No more relocation module.\n");
    }
    s_rel_stack[s_rel_count++] = mod;
    mod->module = NULL;
    mod->bss = NULL;

    module = modules_find(file_name);
    if (module != NULL) {
        mod->module = module;
        /* port: the module's statics as read from the disc: initial .data, zeroed .bss (modules.h) */
        modules_fresh_data(module);
        /* port: modules the port replaced have no entry points */
        if (module->prolog != NULL) {
            module->prolog();
        }
    } else {
        OSReport("%s: ", file_name);
        OSPanic("relocation.c", 105, "Cant open module.\n");
    }
}

/* Runs the module's _epilog and unloads it. Modules must be unloaded in the reverse load order. */
/* @orig main_rel 0x000A5C98 */
void RelDest(RelModule* mod) {
    if (mod->module != NULL) {
        /* port: console: OSModuleHeader.epilog (see rel_load for the NULL test) */
        if (mod->module->epilog != NULL) {
            mod->module->epilog();
        }
        /* port: the console unlinks the module here (OSUnlink); nothing was linked */
        if (s_rel_stack[s_rel_count - 1] != mod) {
            OSPanic("relocation.c", 120, "RelDest: illeagal purge order\n");
        }
        s_rel_count--;
        /* port: the console frees mod->bss when it was allocated on its own (line 123) and the
         * module image (line 124) to the current heap; neither exists here */
        mod->module = NULL;
        mod->bss = NULL;
    }
}

/* fbWidth of the current render mode (g_render_mode). */
/* @orig main_rel 0x000A5D88 */
u16 video_get_fb_width(void) { return g_render_mode->fbWidth; }

/* efbHeight of the current render mode (g_render_mode). */
/* @orig main_rel 0x000A5D9C */
u16 video_get_efb_height(void) { return g_render_mode->efbHeight; }

/* xfbHeight of the current render mode (g_render_mode). */
/* @orig main_rel 0x000A5DB0 */
u16 video_get_xfb_height(void) { return g_render_mode->xfbHeight; }

/* TRUE in the wide-screen modes (1 and 2). */
/* @orig main_rel 0x000A5DC4 */
BOOL prog_is_wide_screen(void) {
    if (g_prog_screen_mode == 1 || g_prog_screen_mode == 2) {
        return TRUE;
    }
    return FALSE;
}

/* At start-up: decides whether the progressive-scan prompt is shown (component cable connected and
 * B held on a controller, or progressive scan saved in the IPL settings). */
/* @orig main_rel 0x000A5DEC */
void prog_check_at_boot(void) {
    if (VIGetDTVStatus() != 0) {
        pad_update();
        /* port: the console busy-waits 500 ms here (OSGetTick in milliseconds) so that the
         * controllers report the buttons held at power-on before reading them again */
        PORT_NOTE("500 ms busy wait for the controllers removed");
        pad_update();
        if ((g_pad_buttons[0].held & PAD_BUTTON_B) || (g_pad_buttons[1].held & PAD_BUTTON_B) ||
            (g_pad_buttons[2].held & PAD_BUTTON_B) || (g_pad_buttons[3].held & PAD_BUTTON_B) ||
            OSGetProgressiveMode() != 0) {
            g_prog_prompt->show = TRUE;
        } else {
            g_prog_prompt->show = FALSE;
        }
    } else {
        g_prog_prompt->show = FALSE;
    }
}

/* Sets the screen mode back to 0 and restarts the prompt's question (title module). */
/* @orig main_rel 0x000A5EFC */
void prog_reset_prompt(void) {
    g_prog_screen_mode = 0;
    /* port: the presentation follows the screen mode (see init_system) */
    PORT_NOTE("presentation aspect from the screen mode");
    VISetDisplayAspect(prog_get_aspect());
    if (g_prog_prompt->show != 0) {
        g_prog_prompt->state = PROG_PROMPT_ASK;
        g_prog_prompt->cursor = 1;
        g_prog_prompt->timer = PROG_ASK_FRAMES;
    }
}

/* Draws the prompt: the question with YES/NO and the cursor, or the mode that was set. */
/* @orig main_rel 0x000A5F44 */
static void prog_draw_prompt(void) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0x00};

    font_print_reset();
    font_print_set_font(0x2A);
    font_print_add_flags((s32)0x80000000u);
    font_print_set_style(0);
    font_print_set_color(color);
    font_print_set_z(0.1f);
    font_print_set_align(9);
    switch (g_prog_prompt->state) {
        case PROG_PROMPT_ASK:
        case PROG_PROMPT_WAIT:
            font_print_set_pos(320.0f, 184.0f);
            font_print_ruby(s_prog_messages[PROG_MSG_ASK_1][g_language]);
            font_print_set_pos(320.0f, 221.0f);
            font_print_ruby(s_prog_messages[PROG_MSG_ASK_2][g_language]);
            font_print_set_pos(256.0f, 258.0f);
            font_print_ruby(s_prog_messages[PROG_MSG_YES][g_language]);
            if (g_prog_prompt->cursor == 1 && g_prog_prompt->state != PROG_PROMPT_WAIT) {
                font_print_set_pos(256.0f, 258.0f);
                font_print(s_prog_messages[PROG_MSG_YES_CURSOR][g_language]);
            }
            font_print_set_pos(384.0f, 258.0f);
            font_print_ruby(s_prog_messages[PROG_MSG_NO][g_language]);
            if (g_prog_prompt->cursor != 1 && g_prog_prompt->state != PROG_PROMPT_WAIT) {
                font_print_set_pos(384.0f, 258.0f);
                font_print(s_prog_messages[PROG_MSG_NO_CURSOR][g_language]);
            }
            break;
        case PROG_PROMPT_RESULT:
            font_print_set_pos(320.0f, 184.0f);
            font_print_ruby(s_prog_messages[PROG_MSG_RESULT][g_language]);
            font_print_set_pos(320.0f, 221.0f);
            if (g_prog_prompt->cursor == 1) {
                font_print_ruby(s_prog_messages[PROG_MSG_RESULT_PROGRESSIVE][g_language]);
            } else {
                font_print_ruby(s_prog_messages[PROG_MSG_RESULT_INTERLACE][g_language]);
            }
            /* only the Japanese row has text here, yet Japanese is the language it is skipped for
             * (original behaviour) */
            if (g_language != PROG_LANGUAGE_JAPANESE) {
                font_print_set_pos(320.0f, 258.0f);
                font_print_ruby(s_prog_messages[PROG_MSG_RESULT_END][g_language]);
            }
            break;
    }
}

/* One frame of the prompt's logic; returns 1 when the prompt is finished. */
/* @orig main_rel 0x000A6480 */
static s32 prog_update_prompt(void) {
    BOOL left;
    BOOL right;
    BOOL ok;

    left = TRUE;
    if (!(g_pad_buttons_all.pressed & PAD_BUTTON_LEFT) && !(g_pad_buttons_all.stick_pressed & PAD_BUTTON_LEFT)) {
        left = FALSE;
    }
    right = TRUE;
    if (!(g_pad_buttons_all.pressed & PAD_BUTTON_RIGHT) && !(g_pad_buttons_all.stick_pressed & PAD_BUTTON_RIGHT)) {
        right = FALSE;
    }
    ok = (g_pad_buttons_all.pressed >> 8) & 1; /* PAD_BUTTON_A */

    switch (g_prog_prompt->state) {
        case PROG_PROMPT_ASK:
            screen2d_set_fade_alpha(0.0f);
            if (OSGetResetCode() == PROG_RESET_CODE_HOT) {
                g_prog_prompt->state = PROG_PROMPT_APPLY;
            } else {
                if (left) {
                    g_prog_prompt->cursor = 1;
                } else if (right) {
                    g_prog_prompt->cursor = 0;
                }
                if (--g_prog_prompt->timer <= 0 || ok) {
                    g_prog_prompt->state = PROG_PROMPT_APPLY;
                }
            }
            break;
        case PROG_PROMPT_APPLY:
            if (g_prog_prompt->cursor == 1) {
                g_prog_prompt->timer = 100;
                OSSetProgressiveMode(1);
            } else {
                g_prog_prompt->timer = 1;
                OSSetProgressiveMode(0);
            }
            g_prog_prompt->state = PROG_PROMPT_SWITCH;
            break;
        case PROG_PROMPT_SWITCH:
            if (--g_prog_prompt->timer <= 0) {
                g_prog_prompt->state = PROG_PROMPT_RESULT;
                g_prog_prompt->timer = 300;
            } else if (g_prog_prompt->timer == 70) {
                av_init_render_mode(1);
            }
            break;
        case PROG_PROMPT_RESULT:
            if (--g_prog_prompt->timer <= 0 || ok) {
                return 1;
            }
            break;
        case PROG_PROMPT_WAIT:
            if (fade_is_active() == 0) {
                g_prog_prompt->state = PROG_PROMPT_ASK;
                g_prog_prompt->cursor = 1;
                g_prog_prompt->timer = PROG_ASK_FRAMES;
            }
            break;
    }
    return 0;
}

/* Called every frame by the title module until it returns non-zero: after a hot reset keeps the
 * progressive setting (and re-applies the wide screen mode kept across the reset), otherwise shows
 * the progressive-scan prompt if prog_check_at_boot asked for it. */
/* @orig main_rel 0x000A66FC */
s32 prog_run_prompt(void* tasks) {
    s32 done;

    g_prog_title_tasks = tasks;
    if (OSGetResetCode() == PROG_RESET_CODE_HOT) {
        if (OSGetProgressiveMode() != 0) {
            done = 1;
        } else {
            OSSetProgressiveMode(0);
            done = 1;
            g_prog_prompt->show = FALSE;
        }
        if (g_reboot_flags[REBOOT_FLAG_WIDE_SCREEN] != 0) {
            g_prog_screen_mode = 1;
            init_system(&g_prog_screen_mode);
        }
    } else if (g_prog_prompt->show != 0) {
        prog_draw_prompt();
        done = prog_update_prompt();
    } else {
        OSSetProgressiveMode(0);
        done = 1;
        g_prog_prompt->show = FALSE;
    }
    return done;
}

/* Switches to the next screen mode (wraps around) and applies it. */
/* @orig main_rel 0x000A67E8 */
void prog_next_screen_mode(void) {
    s32 mode = g_prog_screen_mode + 1;

    if (mode > PROG_SCREEN_MODE_NUM - 1) {
        mode = 0;
    } else if (mode < 0) {
        mode = PROG_SCREEN_MODE_NUM - 1;
    }
    g_prog_screen_mode = mode;
    init_system(&g_prog_screen_mode);
}

/* Sets and applies a screen mode (options menu, memory card data). */
/* @orig main_rel 0x000A6840 */
void prog_set_screen_mode(u8 mode) {
    g_prog_screen_mode = mode;
    init_system(&g_prog_screen_mode);
}
