/* emblem.c - the emblem editor of the garage module (fze.customize.rel, SMD_CUST_EMB_MAKER): its scene, the help page,
 * the sample emblems, the undo history and the pixel functions of an emblem image. See customize/emblem.h. */
/* Subsystem document: docs/game/menus.md */
#include "game.h"
#include "customize/emblem.h"
#include "customize/customize.h"
#include "customize/emb_memcard.h"
#include "customize/toolkit.h"
#include "dol/main.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/bitmap.h"
#include "main/custom_memcard.h"
#include "main/font.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "customize/editor.h"

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* The music of the editor (the garage's). */
#define EMBLEM_BGM 8

/* Z (the next pen size): the palette's cursor sound. */
#define EMBLEM_SE_PEN_SIZE 0xA9150600u

/* The level of the editor's events. */
#define EMBLEM_EVENT_LEVEL 5

/* The fade-out before the editor ends (frames). */
#define EMBLEM_CLOSE_FRAMES 15

/* EmblemEditor.frame stops here. */
#define EMBLEM_FRAME_MAX 120

/* FontSprite.flags anchors. */
#define EMBLEM_SPRITE_TOP_LEFT (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define EMBLEM_SPRITE_CENTERED (2u | (2u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* The texts of the help page: the controls (rows 0-2 left of the picture of the controller, rows 3-8 right of it),
 * then the title. */
#define EMBLEM_HELP_LEFT_ROWS 3
#define EMBLEM_HELP_CONTROL_ROWS 9
#define EMBLEM_HELP_TITLE 9
#define EMBLEM_HELP_TEXT_NUM 10

/* The pilots whose emblems end ./emblem/chara.bin (the last three emblems are unlocked with them). */
#define EMBLEM_PILOT_EXTRA_A 21
#define EMBLEM_PILOT_EXTRA_B 33

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x345C: the texts of the help page (only English and Japanese are filled in). */
static const char* const s_help_texts[EMBLEM_HELP_TEXT_NUM][CUSTOMIZE_LANG_NUM] = {
    /* カーソルの移動 */
    {"Move Cursor", "", "", "", "", "\x83J\x81[\x83\\\x83\x8B\x82\xCC\x88\xDA\x93\xAE"},
    /* 説明文の表示 */
    {"Help", "", "", "", "", "\x90\xE0\x96\xBE\x95\xB6\x82\xCC\x95\\\x8E\xA6"},
    /* カーソルの移動 */
    {"Move Cursor", "", "", "", "", "\x83J\x81[\x83\\\x83\x8B\x82\xCC\x88\xDA\x93\xAE"},
    /* ペンサイズの変更 */
    {"Change Pen Size", "", "", "", "",
     ("\x83y\x83\x93\x83T\x83"
      "C\x83Y\x82\xCC\x95\xCF\x8DX")},
    /* グリッドの表示 */
    {"Display Grid", "", "", "", "",
     ("\x83O\x83\x8A\x83"
      "b\x83h\x82\xCC\x95\\\x8E\xA6")},
    /* スポイト */
    {"Syringe", "", "", "", "",
     ("\x83X\x83|\x83"
      "C\x83g")},
    /* 決定 */
    {"Select", "", "", "", "", "\x8C\x88\x92\xE8"},
    /* もどる */
    {"Back", "", "", "", "", "\x82\xE0\x82\xC7\x82\xE9"},
    /* 色の変更 */
    {"Change Color", "", "", "", "",
     ("\x90"
      "F\x82\xCC\x95\xCF\x8DX")},
    {"[EMBLEM EDITOR] HELP", "", "", "", "", "[EMBLEM EDITOR] MANUAL"},
};

/* .data 0x3574: the file name of the allocations. */
static const char s_file_name[] = "emblem.c";

/* .bss 0xA1768..0xA17D3: emblem.c's .bss pool (the offsets from 0xA1768 in the comments). */
void* g_emblem_unk_00;                  /* +0x00: cleared by emblem_clear_context, never set or read */
static u8** s_emblem_samples;           /* +0x04: EMBLEM_SAMPLE_MAX sample emblems, NULL after the last one */
static u8** s_emblem_history_images;    /* +0x08: the image of each step of the undo history */
static u8** s_emblem_history_spare;     /* +0x0C: a second image per step: never allocated, freed if set */
static u8 s_emblem_card_index;          /* +0x10: the image of g_emblem_card_images emb_memcard.c uses (0) */
static EventList* s_emblem_events_main; /* +0x14: the module's event lists (emblem_set_context) */
static EventList* s_emblem_events_disp; /* +0x18 */
u8** g_emblem_card_images;              /* +0x1C */
static s32 s_emblem_calc_event;         /* +0x20: "emblem_maker_calc" */
static s32 s_emblem_disp_event;         /* +0x28 (the second word of an 8-byte object at +0x24): "emblem_maker_disp" */
s32 g_emb_memcard_visible;              /* +0x30 (customize/emb_memcard.h) */
s32 g_emb_memcard_done;                 /* +0x34 (customize/emb_memcard.h) */
static EmblemEditor s_emblem_editor;    /* +0x38 */
static s16 s_emblem_sample_num;         /* +0x64: the number of sample emblems */
static u8 s_emblem_card_no_space[2];    /* +0x68: the card in slot A / B lacks space: its warning is shown */
static s16 s_emblem_close_timer;        /* +0x6A: the fade-out before the editor ends (frames left) */

/* .bss 0xA17D4: the undo history (a ring: EmblemEditor.history_*). */
static EmblemHistory s_emblem_history[EMBLEM_HISTORY_NUM];

/* The size and texture format of the images the pixel functions work on (emblem_set_pixel_format). */
typedef struct EmblemPixelFormat {
    /* 0x00 */ u16 width;
    /* 0x02 */ u16 height;
    /* 0x04 */ u8 bits; /* bits per texel (16): never read */
    /* 0x05 */ u8 pad_05[0x08 - 0x05];
    /* 0x08 */ GXTexFmt format; /* GX_TF_RGB565 or GX_TF_RGB5A3; in any other format the pixel functions do nothing */
} EmblemPixelFormat; /* size = 0xC (console) */

/* .bss 0xA23D8 (dtk splits it into s_emblem_pixel_format / A23DA / A23E0). */
static EmblemPixelFormat s_emblem_pixel_format;

/* ---------------------------------------------------------------------------------------------- */
/* Forward declarations                                                                           */
/* ---------------------------------------------------------------------------------------------- */

static void emblem_maker_calc(void* arg);
static void emblem_maker_disp(void* arg);
static void emblem_maker_draw_help(void);
static s16 emblem_load_samples(const char* path, u8** images);
static u8 emblem_load_pilot_emblems(const char* path, u8** images);
static void emblem_history_init(void);
static void emblem_history_free(void);

/* ---------------------------------------------------------------------------------------------- */
/* The empty scenes                                                                               */
/* ---------------------------------------------------------------------------------------------- */

/* SMD_CUST_EMB_TOPMENU: init. */
/* @orig customize 0x0001304C */
void emblem_topmenu_init(void) {}

/* SMD_CUST_EMB_TOPMENU: update. */
/* @orig customize 0x00013050 */
void emblem_topmenu_update(void) {}

/* SMD_CUST_EMB_TOPMENU: exit. */
/* @orig customize 0x00013054 */
void emblem_topmenu_exit(void) {}

/* SMD_CUST_EMB_MENU: init. */
/* @orig customize 0x00013058 */
void emblem_menu_init(void) {}

/* SMD_CUST_EMB_MENU: update. */
/* @orig customize 0x0001305C */
void emblem_menu_update(void) {}

/* SMD_CUST_EMB_MENU: exit. */
/* @orig customize 0x00013060 */
void emblem_menu_exit(void) {}

/* SMD_CUST_EMB_PRO: init. */
/* @orig customize 0x00013064 */
void emblem_pro_init(void) {}

/* SMD_CUST_EMB_PRO: update. */
/* @orig customize 0x00013068 */
void emblem_pro_update(void) {}

/* SMD_CUST_EMB_PRO: exit. */
/* @orig customize 0x0001306C */
void emblem_pro_exit(void) {}

/* SMD_CUST_EMB_MEM: init. */
/* @orig customize 0x00013070 */
void emblem_mem_init(void) {}

/* SMD_CUST_EMB_MEM: update. */
/* @orig customize 0x00013074 */
void emblem_mem_update(void) {}

/* SMD_CUST_EMB_MEM: exit. */
/* @orig customize 0x00013078 */
void emblem_mem_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* The module's hand-over                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* The image of g_emblem_card_images the memory card load / save of emb_memcard.c uses. */
/* @orig customize 0x0001307C */
u8 emblem_get_card_index(void) { return s_emblem_card_index; }

/* Called by the module prolog: the module's event lists, and an image list (the garage passes a pointer it never
 * sets) as the sample list and the memory card images until the editor sets its own. */
/* @orig customize 0x0001308C */
void emblem_set_context(void* images, struct EventList* events_main, struct EventList* events_disp) {
    s_emblem_events_main = events_main;
    s_emblem_events_disp = events_disp;
    s_emblem_samples = images;
    g_emblem_card_images = images;
}

/* Called by the module epilog. */
/* @orig customize 0x000130A8 */
void emblem_clear_context(void) {
    s_emblem_events_main = NULL;
    s_emblem_events_disp = NULL;
    g_emblem_unk_00 = NULL;
    g_emblem_card_images = NULL;
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_EMB_MAKER                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* SMD_CUST_EMB_MAKER: init - starts the editor's events, the palette, the editor and the undo history, an empty emblem,
 * loads the sample emblems and checks the memory cards. */
/* @orig customize 0x000130C8 */
void emblem_maker_init(void) {
    s16 count;
    u8 i;

    screen2d_set_fade_alpha(0.0f);
    event_set_list(s_emblem_events_main);
    s_emblem_calc_event = event_add("emblem_maker_calc", emblem_maker_calc, NULL, EMBLEM_EVENT_LEVEL);
    event_set_list(s_emblem_events_disp);
    s_emblem_disp_event = event_add("emblem_maker_disp", emblem_maker_disp, NULL, EMBLEM_EVENT_LEVEL);
    s_emblem_card_index = 0;
    g_emb_memcard_visible = 0;
    g_emb_memcard_done = 0;
    emblem_set_pixel_format(EMBLEM_WIDTH, EMBLEM_HEIGHT, 16, GX_TF_RGB5A3);
    toolkit_init();
    editor_init();
    emb_palette_init();
    emblem_history_init();
    g_emblem_card_images = &s_emblem_editor.image;
    bitmap_load_ctgr(BITMAP_CTGR_EMB);
    sound_bgm_change(g_sound_streams->adxt[0], EMBLEM_BGM);

    s_emblem_editor.image = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 148);
    mem_set_fast(s_emblem_editor.image, 0, EMBLEM_IMAGE_BYTES);
    s_emblem_editor.start_x = 0;
    s_emblem_editor.start_y = 0;
    s_emblem_editor.cursor_x = EMBLEM_WIDTH / 2;
    s_emblem_editor.cursor_y = EMBLEM_HEIGHT / 2;
    s_emblem_editor.dirs = 0;
    s_emblem_editor.flags = 0;
    s_emblem_editor.history_oldest = 0;
    s_emblem_editor.history_newest = 0;
    s_emblem_editor.history_current = 0;
    s_emblem_editor.frame = 0;
    s_emblem_editor.chan = 0;
    s_emblem_sample_num = 0;

    /* port: 0x3B8 bytes (EMBLEM_SAMPLE_MAX pointers) on the console */
    s_emblem_samples = alloc_malloc(g_main_heap, sizeof(u8*) * EMBLEM_SAMPLE_MAX, s_file_name, 166);
    count = emblem_load_samples("./emblem/sample.bin", s_emblem_samples);
    s_emblem_sample_num = count + emblem_load_pilot_emblems("./emblem/chara.bin", &s_emblem_samples[count]);
    for (i = (u8)s_emblem_sample_num; i < EMBLEM_SAMPLE_MAX; i++) {
        s_emblem_samples[i] = NULL;
    }

    if (memcard_has_card(0)) {
        s_emblem_card_no_space[0] = memcard_check_space(0);
    } else {
        s_emblem_card_no_space[0] = 0;
    }
    if (memcard_has_card(1)) {
        s_emblem_card_no_space[1] = memcard_check_space(1);
    } else {
        s_emblem_card_no_space[1] = 0;
    }
    custom_memcard_probe_start();
}

/* SMD_CUST_EMB_MAKER: exit - kills the events, frees the editor, the palette, the undo history, the emblem and the
 * sample emblems. */
/* @orig customize 0x0001338C */
void emblem_maker_exit(void) {
    u8 i;

    event_set_list(s_emblem_events_main);
    event_kill(s_emblem_calc_event);
    event_set_list(s_emblem_events_disp);
    event_kill(s_emblem_disp_event);
    editor_free();
    toolkit_free();
    emblem_history_free();
    alloc_free(g_main_heap, s_emblem_editor.image, s_file_name, 209);
    for (i = 0; i < s_emblem_sample_num; i++) {
        if (s_emblem_samples[i] != NULL) {
            alloc_free(g_main_heap, s_emblem_samples[i], s_file_name, 214);
        }
    }
    alloc_free(g_main_heap, s_emblem_samples, s_file_name, 216);
    bitmap_unload_ctgr(BITMAP_CTGR_EMB);
}

/* SMD_CUST_EMB_MAKER: update - once the fade-out after "Close the Editor" ended, back to the garage's top menu. */
/* @orig customize 0x0001349C */
void emblem_maker_update(void) {
    fade_end();
    if ((s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_CLOSING) && s_emblem_close_timer > 0) {
        if (--s_emblem_close_timer == 0) {
            s_emblem_editor.flags &= ~EMBLEM_EDITOR_FLAG_CLOSING;
            g_game_next_submode = SMD_CUST_MENU;
        }
    }
}

/* "emblem_maker_calc" (event): the editor's input. Waits for the memory card probe and the warnings of full cards;
 * "Close the Editor" starts the fade-out; Y shows / hides the grid, Z changes the pen size, START opens the help page
 * (B closes it); then the palette takes the input and, unless a palette tool (sample, clear, load, save, quit) runs,
 * the editor does (only the cursor in the frame the palette closed). */
/* @orig customize 0x00013508 */
static void emblem_maker_calc(void* arg) {
    s32 frame;
    u8 was_open;

    (void)arg;
    /* Waits while the memory card probe runs and while a full-card warning is up. */
    if (custom_memcard_probe_is_running() != 0) {
        return;
    }
    if (s_emblem_card_no_space[0] != 0) {
        return;
    }
    if (s_emblem_card_no_space[1] != 0) {
        return;
    }
    /* "Close the Editor": starts the closing fade (EMBLEM_CLOSE_FRAMES) and marks the editor as closing. */
    if (s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_CLOSE) {
        fade_start(1, EMBLEM_CLOSE_FRAMES, s_emblem_events_disp);
        s_emblem_close_timer = EMBLEM_CLOSE_FRAMES;
        s_emblem_editor.flags &= ~EMBLEM_EDITOR_FLAG_CLOSE;
        s_emblem_editor.flags |= EMBLEM_EDITOR_FLAG_CLOSING;
        return;
    }

    /* Grid toggle (Y) and pen size (Z), unless a save, load or sample tool or the help page is up. */
    if (toolkit_get_tool() != TOOLKIT_TOOL_SAVE && toolkit_get_tool() != TOOLKIT_TOOL_LOAD &&
        toolkit_get_tool() != TOOLKIT_TOOL_SAMPLE && !(s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_HELP)) {
        if (g_pad_buttons[s_emblem_editor.chan].pressed & PAD_BUTTON_Y) {
            if (s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_GRID) {
                s_emblem_editor.flags &= ~EMBLEM_EDITOR_FLAG_GRID;
            } else {
                s_emblem_editor.flags |= EMBLEM_EDITOR_FLAG_GRID;
            }
        }
        if (g_pad_buttons[s_emblem_editor.chan].pressed & PAD_TRIGGER_Z) {
            sound_se_play(EMBLEM_SE_PEN_SIZE);
            toolkit_next_pen_size();
        }
    }

    /* Help page: B closes it; while it is up, no other input runs. */
    if (s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_HELP) {
        if (g_pad_buttons[s_emblem_editor.chan].pressed & PAD_BUTTON_B) {
            s_emblem_editor.flags &= ~EMBLEM_EDITOR_FLAG_HELP;
        }
        return;
    }
    /* START opens the help page, except during the save, load, quit and clear tools. */
    if ((g_pad_buttons[s_emblem_editor.chan].pressed & PAD_BUTTON_START) && toolkit_get_tool() != TOOLKIT_TOOL_SAVE &&
        toolkit_get_tool() != TOOLKIT_TOOL_LOAD && toolkit_get_tool() != TOOLKIT_TOOL_QUIT &&
        toolkit_get_tool() != TOOLKIT_TOOL_CLEAR) {
        s_emblem_editor.flags |= EMBLEM_EDITOR_FLAG_HELP;
        return;
    }

    frame = s_emblem_editor.frame + 1;
    s_emblem_editor.frame = frame < 0 ? 0 : (frame > EMBLEM_FRAME_MAX ? EMBLEM_FRAME_MAX : frame);
    if (s_emblem_editor.flags & (EMBLEM_EDITOR_FLAG_CLOSE | EMBLEM_EDITOR_FLAG_CLOSING)) {
        return;
    }
    /* The toolkit takes the input first; while its save, load, clear, quit or sample tool runs, nothing else does. In
     * the frame the toolkit closes only the colour palette runs, else the drawing area and the palette. */
    was_open = toolkit_is_open();
    toolkit_input();
    if (toolkit_get_tool() == TOOLKIT_TOOL_SAVE || toolkit_get_tool() == TOOLKIT_TOOL_LOAD ||
        toolkit_get_tool() == TOOLKIT_TOOL_CLEAR || toolkit_get_tool() == TOOLKIT_TOOL_QUIT ||
        toolkit_get_tool() == TOOLKIT_TOOL_SAMPLE) {
        return;
    }
    if (was_open && !toolkit_is_open()) {
        emb_palette_update();
    } else {
        editor_update();
        emb_palette_update();
    }
}

/* "emblem_maker_disp" (event): the background, the help bar, the title, then the warnings of full cards or the
 * palette, the editor, the colour picker, the memory card screens and the help page. */
/* @orig customize 0x000137AC */
static void emblem_maker_disp(void* arg) {
    FontSprite sprite;
    s32 frame;

    (void)arg;
    sel_disp_bg(1);
    sel_disp_frame();
    if (s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_HELP) {
        sel_disp_help(SEL_HELP_RETURN);
    } else if (toolkit_get_tool() == TOOLKIT_TOOL_ROTATE) {
        if (!toolkit_is_open()) {
            sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_ROTATE | SEL_HELP_HELP);
        } else {
            sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_HELP);
        }
    } else if (toolkit_get_tool() == TOOLKIT_TOOL_INVERT) {
        if (!toolkit_is_open()) {
            sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_INVERT | SEL_HELP_HELP);
        } else {
            sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_HELP);
        }
    } else if (toolkit_get_tool() == TOOLKIT_TOOL_SAVE || toolkit_get_tool() == TOOLKIT_TOOL_LOAD ||
               toolkit_get_tool() == TOOLKIT_TOOL_CLEAR || toolkit_get_tool() == TOOLKIT_TOOL_QUIT) {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    } else {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_HELP);
    }

    /* the title */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x06);
    sprite.x = 165.0f;
    sprite.y = 38.0f;
    sprite.z = 50.0f;
    sprite.flags = EMBLEM_SPRITE_CENTERED;
    sprite_put(&sprite);

    if (custom_memcard_probe_update() != 0) {
        return;
    }
    if (s_emblem_card_no_space[0] != 0) {
        if (memcard_space_dialog_draw(0) != 0) {
            s_emblem_card_no_space[0] = 0;
        }
    } else if (s_emblem_card_no_space[1] != 0) {
        if (memcard_space_dialog_draw(1) != 0) {
            s_emblem_card_no_space[1] = 0;
        }
    } else {
        /* the palette comes in from frame 15 to frame 30 */
        frame = s_emblem_editor.frame - 15;
        toolkit_draw((s16)(frame < 0 ? 0 : (frame > 15 ? 15 : frame)));
        editor_draw(s_emblem_editor.frame);
        emb_palette_draw(s_emblem_editor.frame);
        emb_memcard_draw();
        if (s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_HELP) {
            emblem_maker_draw_help();
        }
    }
}

/* The help page: a window with the picture of the controller and the controls around it. */
/* @orig customize 0x000139F0 */
static void emblem_maker_draw_help(void) {
    FontSprite sprite;
    u8 i;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 0x0C);
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 10.0f;
    sprite.flags = EMBLEM_SPRITE_CENTERED;
    sprite_put_frame_tiled(&sprite, 7, 7, 592, 310);
    /* (these settings are reset before the texts) */
    font_print_set_pos(320.0f, 90.0f);
    font_print_reset();
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_scale(0.8f, 0.8f);

    /* the controller */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x02);
    sprite.x = 148.0f;
    sprite.y = 148.0f;
    sprite.z = 9.0f;
    sprite.flags = EMBLEM_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    /* the controls on its left */
    for (i = 0; i < EMBLEM_HELP_LEFT_ROWS; i++) {
        font_print_reset();
        font_print_set_align(0);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(5.0f);
        font_print_set_scale(0.6666667f, 0.6666667f);
        font_print_set_z(7.0f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_space_scale(0.5f);
            font_print_set_scale(0.6f, 0.6f);
            font_print_set_pos(49.0f, (f32)(i * 99 + i * 3 + 145));
        } else {
            font_print_set_pos(49.0f, (f32)(i * 100 + 147));
        }
        font_printf("%s\n", s_help_texts[i][g_language]);
    }

    /* the controls on its right */
    for (i = EMBLEM_HELP_LEFT_ROWS; i < EMBLEM_HELP_CONTROL_ROWS; i++) {
        font_print_reset();
        font_print_set_align(0);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(8.0f);
        font_print_set_scale(0.6666667f, 0.6666667f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_z(7.0f);
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_space_scale(0.5f);
            font_print_set_scale(0.6f, 0.6f);
            font_print_set_pos(458.0f, (f32)((i - 3) * 40 + (i - 3) + 145));
        } else {
            font_print_set_pos(458.0f, (f32)((i - 3) * 40 + (i - 3) + 143));
        }
        font_printf("%s\n", s_help_texts[i][g_language]);
    }

    /* the title */
    font_print_reset();
    font_print_set_font(5);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_z(7.0f);
    font_print_set_pos(320.0f, 110.0f);
    font_printf("%s", s_help_texts[EMBLEM_HELP_TITLE][g_language]);
}

/* ---------------------------------------------------------------------------------------------- */
/* The sample emblems                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* Loads the emblems of `path` (./emblem/sample.bin: EMBLEM_IMAGE_BYTES each, at most EMBLEM_SAMPLE_FILE_MAX) into
 * s_emblem_samples[0..]; returns their number. `images` (the caller passes s_emblem_samples) is not used. */
/* @orig customize 0x00013D98 */
static s16 emblem_load_samples(const char* path, u8** images) {
    LoadFile file;
    u8 buf[EMBLEM_IMAGE_BYTES]; /* 32-byte aligned on the console (DVD read buffer) */
    u32 count;
    u32 length;
    u8 i;

    (void)images;
    count = 0; /* port: the console returns an undefined value when the file does not open */
    if (load_open(path, &file)) {
        length = load_get_length(&file);
        count = length / EMBLEM_IMAGE_BYTES;
        if (count >= EMBLEM_SAMPLE_FILE_MAX) {
            count = EMBLEM_SAMPLE_FILE_MAX;
        }
        /* (an empty file is not closed) */
        if (length != 0) {
            for (i = 0; i < count; i++) {
                s_emblem_samples[i] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 566);
                mem_set_fast(s_emblem_samples[i], 0, EMBLEM_IMAGE_BYTES);
                load_read(&file, buf, EMBLEM_IMAGE_BYTES, (i * EMBLEM_IMAGE_BYTES + 31) & ~31);
                mem_copy_fast(s_emblem_samples[i], buf, EMBLEM_IMAGE_BYTES);
            }
            load_close(&file);
        }
    }
    return (s16)count;
}

/* Loads the pilot emblems of `path` (./emblem/chara.bin: one per pilot, at most EMBLEM_PILOT_EMBLEM_MAX; the last
 * three come with the pilots EMBLEM_PILOT_EXTRA_A, _B, _B) whose pilot is unlocked into images[0..]; returns their
 * number. */
/* @orig customize 0x00013EA4 */
static u8 emblem_load_pilot_emblems(const char* path, u8** images) {
    LoadFile file;
    u8 buf[EMBLEM_IMAGE_BYTES]; /* 32-byte aligned on the console (DVD read buffer) */
    u32 num;
    u32 length;
    u8 count;
    u8 i;

    count = 0;
    if (load_open(path, &file)) {
        length = load_get_length(&file);
        num = length / EMBLEM_IMAGE_BYTES;
        if (num >= EMBLEM_PILOT_EMBLEM_MAX) {
            num = EMBLEM_PILOT_EMBLEM_MAX;
        }
        if (length != 0) {
            for (i = 0; i < num; i++) {
                if ((i == num - 3 && progress_is_pilot_unlocked(EMBLEM_PILOT_EXTRA_A)) ||
                    (i == num - 2 && progress_is_pilot_unlocked(EMBLEM_PILOT_EXTRA_B)) ||
                    (i == num - 1 && progress_is_pilot_unlocked(EMBLEM_PILOT_EXTRA_B)) ||
                    progress_is_pilot_unlocked(i)) {
                    images[count] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 635);
                    mem_set_fast(images[count], 0, EMBLEM_IMAGE_BYTES);
                    load_read(&file, buf, EMBLEM_IMAGE_BYTES, (i * EMBLEM_IMAGE_BYTES + 31) & ~31);
                    mem_copy_fast(images[count], buf, EMBLEM_IMAGE_BYTES);
                    count++;
                }
            }
        }
        load_close(&file);
    }
    return count;
}

/* ---------------------------------------------------------------------------------------------- */
/* Accessors                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Asks the editor to close ("Close the Editor"). */
/* @orig customize 0x00014008 */
void emblem_close(void) { s_emblem_editor.flags |= EMBLEM_EDITOR_FLAG_CLOSE; }

/* The emblem being edited. */
/* @orig customize 0x0001401C */
u8* emblem_get_image(void) { return s_emblem_editor.image; }

/* The sample emblem `index`, NULL past the last one. */
/* @orig customize 0x0001402C */
u8* emblem_get_sample(u8 index) {
    if (s_emblem_sample_num <= index) {
        return NULL;
    }
    return s_emblem_samples[index];
}

/* The number of sample emblems. */
/* @orig customize 0x00014064 */
u8 emblem_get_sample_num(void) { return (u8)s_emblem_sample_num; }

/* The editor state. */
/* @orig customize 0x00014074 */
EmblemEditor* emblem_get_editor(void) { return &s_emblem_editor; }

/* ---------------------------------------------------------------------------------------------- */
/* The undo history                                                                               */
/* ---------------------------------------------------------------------------------------------- */

/* Allocates the images of the undo history and clears its steps (cursor 31, 31, the current pen colour). */
/* @orig customize 0x00014080 */
static void emblem_history_init(void) {
    EmblemHistory* step;
    u8 i;

    /* port: 0x200 bytes (EMBLEM_HISTORY_NUM pointers) each on the console */
    s_emblem_history_images = alloc_malloc(g_main_heap, sizeof(u8*) * EMBLEM_HISTORY_NUM, s_file_name, 721);
    s_emblem_history_spare = alloc_malloc(g_main_heap, sizeof(u8*) * EMBLEM_HISTORY_NUM, s_file_name, 722);
    for (i = 0; i < EMBLEM_HISTORY_NUM; i++) {
        s_emblem_history_images[i] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 726);
        s_emblem_history_spare[i] = NULL;
        mem_set_fast(s_emblem_history_images[i], 0, EMBLEM_IMAGE_BYTES);
        step = &s_emblem_history[i];
        mem_set_fast(step, 0, sizeof(EmblemHistory));
        step->image = s_emblem_history_images[i];
        step->cursor_x = 31;
        step->cursor_y = 31;
        step->color = emb_palette_get_color();
        step->unk_10 = 0;
    }
}

/* Steps through the undo history (EMBLEM_HISTORY_REDO forward, else EMBLEM_HISTORY_UNDO back; the ring wraps) and
 * shows that step: its emblem, cursor and pen colour. */
/* @orig customize 0x000141A8 */
void emblem_history_step(u32 dir) {
    if (dir & (EMBLEM_HISTORY_UNDO | EMBLEM_HISTORY_REDO)) {
        /* (the console clears `dir` after a step forward, so with both bits it only steps forward) */
        if (dir & EMBLEM_HISTORY_REDO) {
            if (s_emblem_editor.history_current + 1 == EMBLEM_HISTORY_NUM) {
                s_emblem_editor.history_current = 0;
            } else {
                s_emblem_editor.history_current = s_emblem_editor.history_current + 1;
            }
        } else if (dir & EMBLEM_HISTORY_UNDO) {
            if (s_emblem_editor.history_current - 1 < 0) {
                s_emblem_editor.history_current = EMBLEM_HISTORY_NUM - 1;
            } else {
                s_emblem_editor.history_current = s_emblem_editor.history_current - 1;
            }
        }
        if (!(s_emblem_history[s_emblem_editor.history_current].flags & EMBLEM_HISTORY_FLAG_INVALID)) {
            mem_copy_fast(s_emblem_editor.image, s_emblem_history[s_emblem_editor.history_current].image,
                          EMBLEM_IMAGE_BYTES);
            s_emblem_editor.cursor_x = s_emblem_history[s_emblem_editor.history_current].cursor_x;
            s_emblem_editor.cursor_y = s_emblem_history[s_emblem_editor.history_current].cursor_y;
            emb_palette_begin_pick();
            emb_palette_set_color(s_emblem_history[s_emblem_editor.history_current].color);
        }
    }
}

/* Frees the images of the undo history. */
/* @orig customize 0x000142C4 */
static void emblem_history_free(void) {
    u8 i;

    for (i = 0; i < EMBLEM_HISTORY_NUM; i++) {
        if (s_emblem_history_images[i] != NULL) {
            alloc_free(g_main_heap, s_emblem_history_images[i], s_file_name, 801);
            s_emblem_history_images[i] = NULL;
        }
        if (s_emblem_history_spare[i] != NULL) {
            alloc_free(g_main_heap, s_emblem_history_spare[i], s_file_name, 806);
            s_emblem_history_spare[i] = NULL;
        }
    }
    if (s_emblem_history_spare != NULL) {
        alloc_free(g_main_heap, s_emblem_history_spare, s_file_name, 814);
        s_emblem_history_spare = NULL;
    }
    if (s_emblem_history_images != NULL) {
        alloc_free(g_main_heap, s_emblem_history_images, s_file_name, 820);
        s_emblem_history_images = NULL;
    }
}

/* Nonzero when the step shown is the oldest one (nothing to undo). */
/* @orig customize 0x0001441C */
u8 emblem_history_is_oldest(void) { return s_emblem_editor.history_current == s_emblem_editor.history_oldest; }

/* Nonzero when the step shown is the newest one (nothing to redo). */
/* @orig customize 0x0001443C */
u8 emblem_history_is_newest(void) { return s_emblem_editor.history_current == s_emblem_editor.history_newest; }

/* Records the emblem, the cursor, the pen colour and the tool as the next step of the undo history (the steps after
 * the one shown are dropped; when the ring is full the oldest step goes). Nothing happens when
 * emblem_history_is_unchanged finds nothing changed, unless EMBLEM_EDITOR_FLAG_RECORD asks for the step. */
/* @orig customize 0x0001445C */
void emblem_history_record(void) {
    EmblemHistory* step;

    if (s_emblem_editor.flags & EMBLEM_EDITOR_FLAG_RECORD) {
        s_emblem_editor.flags &= ~EMBLEM_EDITOR_FLAG_RECORD;
    } else if (emblem_history_is_unchanged()) {
        return;
    }
    s_emblem_editor.flags |= EMBLEM_EDITOR_FLAG_10000000;
    if (s_emblem_editor.history_current + 1 == EMBLEM_HISTORY_NUM) {
        s_emblem_editor.history_current = 0;
    } else {
        s_emblem_editor.history_current = s_emblem_editor.history_current + 1;
    }
    if (s_emblem_editor.history_current == s_emblem_editor.history_newest) {
        if (s_emblem_editor.history_newest + 1 == EMBLEM_HISTORY_NUM) {
            s_emblem_editor.history_newest = 0;
        } else {
            s_emblem_editor.history_newest = s_emblem_editor.history_newest + 1;
        }
    }
    if (s_emblem_editor.history_current != s_emblem_editor.history_newest) {
        s_emblem_editor.history_newest = s_emblem_editor.history_current;
    }
    if (s_emblem_editor.history_oldest == s_emblem_editor.history_newest) {
        s_emblem_editor.history_oldest = s_emblem_editor.history_oldest + 1;
    }
    /* (the oldest step wraps at EMBLEM_HISTORY_NUM - 1, not at EMBLEM_HISTORY_NUM) */
    if (s_emblem_editor.history_oldest == EMBLEM_HISTORY_NUM - 1) {
        s_emblem_editor.history_oldest = 0;
    }

    step = &s_emblem_history[s_emblem_editor.history_current];
    if (step->unk_0C < 0x2000 && step->unk_0C != 0) {
        step->flags = EMBLEM_HISTORY_FLAG_INVALID;
    }
    step->cursor_x = (u8)s_emblem_editor.cursor_x;
    step->cursor_y = (u8)s_emblem_editor.cursor_y;
    step->color = emb_palette_get_color();
    step->tool = (u8)toolkit_get_tool();
    mem_copy_fast(step->image, s_emblem_editor.image, EMBLEM_IMAGE_BYTES);
}

/* Nonzero when the cursor, the pen colour and the tool equal those of the step shown (nothing to record; the emblem
 * itself is not compared). Always 0 while the tool is "Load a Sample", "Save Emblem" or "Load Emblem". */
/* @orig customize 0x00014600 */
u8 emblem_history_is_unchanged(void) {
    const EmblemHistory* step;
    u8 tool;

    tool = s_emblem_editor.tool;
    if (tool == TOOLKIT_TOOL_SAMPLE || tool == TOOLKIT_TOOL_SAVE || tool == TOOLKIT_TOOL_LOAD) {
        return 0;
    }
    step = &s_emblem_history[s_emblem_editor.history_current];
    if (s_emblem_editor.cursor_x == step->cursor_x && s_emblem_editor.cursor_y == step->cursor_y &&
        s_emblem_editor.color.r == step->color.r && s_emblem_editor.color.g == step->color.g &&
        s_emblem_editor.color.b == step->color.b && s_emblem_editor.color.a == step->color.a && tool == step->tool) {
        return 1;
    }
    return 0;
}

/* Empty (the toolkit calls it every frame while "Undo Operation" or "Redo Operation" is chosen). */
/* @orig customize 0x000146BC */
void emblem_history_draw(s16 frame) { (void)frame; }

/* ---------------------------------------------------------------------------------------------- */
/* The pixel functions                                                                            */
/* ---------------------------------------------------------------------------------------------- */

/* The images are 16-bit GX textures: tiles of 4x4 texels (32 bytes) row by row, each texel big-endian (the console
 * byte order of texture memory). The original spells the byte offset of a texel in slightly different ways (they
 * differ only for negative coordinates and for widths that are not a multiple of 4); all of them are kept. */

/* The texel offset with divisions (emblem_set_pixel for GX_TF_RGB565, emblem_get_pixel). */
static inline s16 emblem_texel_offset_div(s16 x, s16 y, s16 tiles_per_row) {
    s16 tile = (s16)((s16)(x / 4) + (s16)(y / 4) * tiles_per_row);

    return (s16)(tile * 32 + ((s16)(x % 4) + (s16)(y % 4) * 4) * 2);
}

/* The texel offset with shifts and masks (emblem_set_pixel for GX_TF_RGB5A3). */
static inline s16 emblem_texel_offset_shift(s16 x, s16 y, s16 tiles_per_row) {
    s16 tile = (s16)((s16)(x >> 2) + (s16)(y >> 2) * tiles_per_row);

    return (s16)(tile * 32 + ((x & 3) + (y & 3) * 4) * 2);
}

/* A colour as an RGB565 texel. */
static inline u16 emblem_color_to_rgb565(GXColor color) {
    return (u16)(((color.r & 0xF8) << 8) | ((color.g & 0xFC) << 3) | (color.b >> 3));
}

/* A colour as an RGB5A3 texel: 1RRRRRGGGGGBBBBB when alpha >= 0xE0, else 0AAARRRRGGGGBBBB. */
static inline u16 emblem_color_to_rgb5a3(GXColor color) {
    if (color.a >= 0xE0) {
        return (u16)(0x8000 | ((color.r & 0xF8) << 7) | ((color.g & 0xF8) << 2) | (color.b >> 3));
    }
    return (u16)(((color.a & 0xE0) << 7) | ((color.r & 0xF0) << 4) | (color.g & 0xF0) | (color.b >> 4));
}

/* Sets `width` pixels from (x, y) to the right to `color`, clipped to the inside of the image: x from 1 to
 * width - 2 (a run starting left of 1 starts at 1), nothing unless 1 <= y < height - 1. */
/* @orig customize 0x000146C0 */
void emblem_draw_hline(u8* image, s16 x, s16 y, s16 width, GXColor color) {
    if (x <= 0) {
        if (x + width <= 0) {
            return;
        }
        width = (s16)(width - abs(x - 1));
        x = 1;
    } else if (x + width >= s_emblem_pixel_format.width - 1) {
        width = (s16)(s_emblem_pixel_format.width - 1 - x);
    }
    if (y <= 0) {
        return;
    }
    if (y >= s_emblem_pixel_format.height - 1) {
        return;
    }
    emblem_fill_hline(image, x, y, width, color);
}

/* Sets the size and texture format of the images the pixel functions work on (the editor: 64, 64, 16 bits,
 * GX_TF_RGB5A3). */
/* @orig customize 0x00014778 */
void emblem_set_pixel_format(u16 width, u16 height, u8 bits, GXTexFmt format) {
    s_emblem_pixel_format.width = width;
    s_emblem_pixel_format.height = height;
    s_emblem_pixel_format.bits = bits;
    s_emblem_pixel_format.format = format;
}

/* Sets the pixel (x, y) to `color` (not clipped). */
/* @orig customize 0x00014794 */
void emblem_set_pixel(u8* image, s16 x, s16 y, GXColor color) {
    s16 offset;
    u16 texel;

    switch (s_emblem_pixel_format.format) {
    case GX_TF_RGB565:
        offset = emblem_texel_offset_div(x, y, (s16)(s_emblem_pixel_format.width >> 2));
        texel = emblem_color_to_rgb565(color);
        memset(&image[offset], (u8)(texel >> 8), 1);
        memset(&image[offset + 1], (u8)texel, 1);
        break;
    case GX_TF_RGB5A3:
        offset = emblem_texel_offset_shift(x, y, (s16)(s_emblem_pixel_format.width >> 2));
        texel = emblem_color_to_rgb5a3(color);
        image[offset] = (u8)(texel >> 8);
        image[offset + 1] = (u8)texel;
        break;
    default:
        break;
    }
}

/* The colour of the pixel (x, y). The original expands the texel fields with quirks that are kept: an RGB565 texel
 * fills the low bits of each channel with the lowest bits of the texel (v & 7 / v & 3), and the 3 alpha bits of a
 * translucent RGB5A3 texel come back as bits 4-6 (half the alpha emblem_set_pixel wrote). */
/* @orig customize 0x000149AC */
GXColor emblem_get_pixel(u8* image, s16 x, s16 y) {
    GXColor color = {0, 0, 0, 0}; /* port: undefined on the console in any other texture format */
    s16 offset;
    u16 texel;

    switch (s_emblem_pixel_format.format) {
    case GX_TF_RGB565:
        offset = emblem_texel_offset_div(x, y, (s16)((s_emblem_pixel_format.width + 1) / 4));
        texel = (u16)(image[offset] << 8);
        texel = (u16)(texel | image[offset + 1]);
        color.r = (u8)(((texel >> 11) << 3) | (texel & 7));
        color.g = (u8)((((texel >> 5) & 0x3F) << 2) | (texel & 3));
        color.b = (u8)(((texel & 0x1F) << 3) | (texel & 7));
        color.a = 0xFF; /* port: left undefined on the console (RGB565 has no alpha) */
        break;
    case GX_TF_RGB5A3:
        offset = emblem_texel_offset_div(x, y, (s16)((s_emblem_pixel_format.width + 1) / 4));
        /* port: a 2-byte memcpy into a u16 on the big-endian console */
        texel = read_be_u16(&image[offset]);
        if (texel & 0x8000) {
            color.a = 0xFF;
            color.r = (u8)((texel >> 7) & 0xF8);
            color.g = (u8)((texel >> 2) & 0xF8);
            color.b = (u8)((texel & 0x1F) << 3);
        } else {
            color.a = (u8)((texel >> 8) & 0x70);
            color.r = (u8)((texel >> 4) & 0xF0);
            color.g = (u8)(texel & 0xF0);
            color.b = (u8)((texel & 0xF) << 4);
        }
        break;
    default:
        break;
    }
    return color;
}

/* Sets `width` pixels from (x, y) to the right to `color` (not clipped; emblem_set_pixel inlined). */
/* @orig customize 0x00014BBC */
void emblem_fill_hline(u8* image, s16 x, s16 y, s16 width, GXColor color) {
    s16 i;

    for (i = 0; i < width; i++) {
        emblem_set_pixel(image, (s16)(x + i), y, color);
    }
}

/* Swaps the pixels (xa, ya) and (xb, yb) (emblem_set_pixel inlined twice). */
/* @orig customize 0x00014E18 */
void emblem_swap_pixels(u8* image, s16 xa, s16 ya, s16 xb, s16 yb) {
    GXColor color_a = emblem_get_pixel(image, xa, ya);
    GXColor color_b = emblem_get_pixel(image, xb, yb);

    emblem_set_pixel(image, xa, ya, color_b);
    emblem_set_pixel(image, xb, yb, color_a);
}

/* Swaps `width` pixels from (xa, ya) to the right with `width` pixels from (xb, yb) to the right. */
/* @orig customize 0x00015240 */
void emblem_swap_hlines(u8* image, s16 xa, s16 ya, u16 width, s16 xb, s16 yb) {
    s16 i;

    for (i = 0; i < width; i++) {
        emblem_swap_pixels(image, (s16)(xa + i), ya, (s16)(xb + i), yb);
    }
}

/* Fills a rectangle with `color` (not clipped; emblem_set_pixel inlined). The original passes its loop variables to the
 * pixel function swapped: it sets the pixels (y, x) for y0 <= y < y1, x0 <= x < x1, i.e. the rectangle transposed (its
 * only caller, "Clear Emblem", fills the whole square image, where this makes no difference). */
/* @orig customize 0x000152BC */
void emblem_fill_rect(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color) {
    s16 x;
    s16 y;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            emblem_set_pixel(image, y, x, color);
        }
    }
}
