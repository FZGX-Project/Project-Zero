/* toolkit.c - the tool palette of the emblem editor of the garage module (fze.customize.rel) and its drawing tools,
 * followed (from 0x1C278) by the display functions of the garage scenes, which funcdb also puts in this unit although
 * they come from another, unnamed source file. See customize/toolkit.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "customize/toolkit.h"
#include "customize/customize.h"
#include "customize/emb_memcard.h"
#include "customize/emblem.h"
#include "dol/avdisp.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/ghost.h"
#include "main/light.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/screen_effect.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "customize/editor.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* FontSprite.flags anchors of the palette's sprites. */
#define TOOLKIT_SPRITE_TOP_LEFT (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define TOOLKIT_SPRITE_CENTERED (2u | (2u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* Sound effects (sound_se_play). */
#define TOOLKIT_SE_DECIDE 0xA9150400u /* a tool was chosen, a question answered YES */
#define TOOLKIT_SE_CANCEL 0xA9150500u
#define TOOLKIT_SE_CURSOR 0xA9150600u /* the palette / sample cursor moved */
#define TOOLKIT_SE_YES_NO 0xA9010000u /* the YES / NO cursor moved */

/* Limits of the highlight counters. */
#define TOOLKIT_GLOW_MAX 40        /* ToolkitTool.glow */
#define TOOLKIT_CURSOR_GLOW_MAX 10 /* Toolkit.cursor_glow */
#define TOOLKIT_ARROW_FRAMES 10    /* Toolkit.arrow_up / arrow_down */

#define TOOLKIT_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x3618: the buttons of the palette, in grid order. */
static ToolkitTool s_tools[TOOLKIT_TOOL_NUM] = {
    {TOOLKIT_TOOL_DRAW, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x29), BITMAP_ID(BITMAP_CTGR_EMB, 0x17), 0, 0},
    {TOOLKIT_TOOL_ERASE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x24), BITMAP_ID(BITMAP_CTGR_EMB, 0x12), 0, 0},
    {TOOLKIT_TOOL_FILL, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x28), BITMAP_ID(BITMAP_CTGR_EMB, 0x16), 0, 0},
    {TOOLKIT_TOOL_LINE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x25), BITMAP_ID(BITMAP_CTGR_EMB, 0x13), 0, 0},
    {TOOLKIT_TOOL_CIRCLE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x20), BITMAP_ID(BITMAP_CTGR_EMB, 0x0E), 0, 0},
    {TOOLKIT_TOOL_RECT, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x31), BITMAP_ID(BITMAP_CTGR_EMB, 0x1D), 0, 0},
    {TOOLKIT_TOOL_ZOOM, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x27), BITMAP_ID(BITMAP_CTGR_EMB, 0x15), 0, 0},
    {TOOLKIT_TOOL_FILL_CIRCLE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x21), BITMAP_ID(BITMAP_CTGR_EMB, 0x0F), 0, 0},
    {TOOLKIT_TOOL_FILL_RECT, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x32), BITMAP_ID(BITMAP_CTGR_EMB, 0x1E), 0, 0},
    {TOOLKIT_TOOL_ROTATE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x2E), BITMAP_ID(BITMAP_CTGR_EMB, 0x1A), 0, 0},
    {TOOLKIT_TOOL_INVERT, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x2D), BITMAP_ID(BITMAP_CTGR_EMB, 0x19), 0, 0},
    {TOOLKIT_TOOL_SAMPLE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x2F), BITMAP_ID(BITMAP_CTGR_EMB, 0x1B), 0, 0},
    {TOOLKIT_TOOL_CLEAR, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x22), BITMAP_ID(BITMAP_CTGR_EMB, 0x10), 0, 0},
    {TOOLKIT_TOOL_UNDO, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x33), BITMAP_ID(BITMAP_CTGR_EMB, 0x1F), 0, 0},
    {TOOLKIT_TOOL_REDO, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x2C), BITMAP_ID(BITMAP_CTGR_EMB, 0x18), 0, 0},
    {TOOLKIT_TOOL_LOAD, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x26), BITMAP_ID(BITMAP_CTGR_EMB, 0x14), 0, 0},
    {TOOLKIT_TOOL_SAVE, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x30), BITMAP_ID(BITMAP_CTGR_EMB, 0x1C), 0, 0},
    {TOOLKIT_TOOL_QUIT, 0, BITMAP_ID(BITMAP_CTGR_EMB, 0x23), BITMAP_ID(BITMAP_CTGR_EMB, 0x11), 0, 0},
};

/* .data 0x3738 */
ToolkitToolFunc g_toolkit_tool_funcs[TOOLKIT_TOOL_NUM] = {
    toolkit_tool_draw,        /* TOOLKIT_TOOL_DRAW */
    toolkit_tool_erase,       /* TOOLKIT_TOOL_ERASE */
    toolkit_tool_fill,        /* TOOLKIT_TOOL_FILL */
    toolkit_tool_line,        /* TOOLKIT_TOOL_LINE */
    toolkit_tool_circle,      /* TOOLKIT_TOOL_CIRCLE */
    toolkit_tool_rect,        /* TOOLKIT_TOOL_RECT */
    toolkit_tool_zoom,        /* TOOLKIT_TOOL_ZOOM */
    toolkit_tool_fill_circle, /* TOOLKIT_TOOL_FILL_CIRCLE */
    toolkit_tool_fill_rect,   /* TOOLKIT_TOOL_FILL_RECT */
    toolkit_tool_rotate,      /* TOOLKIT_TOOL_ROTATE */
    toolkit_tool_invert,      /* TOOLKIT_TOOL_INVERT */
    toolkit_tool_sample,      /* TOOLKIT_TOOL_SAMPLE */
    toolkit_tool_clear,       /* TOOLKIT_TOOL_CLEAR */
    toolkit_tool_undo,        /* TOOLKIT_TOOL_UNDO */
    toolkit_tool_redo,        /* TOOLKIT_TOOL_REDO */
    toolkit_tool_load,        /* TOOLKIT_TOOL_LOAD */
    toolkit_tool_save,        /* TOOLKIT_TOOL_SAVE */
    toolkit_tool_quit,        /* TOOLKIT_TOOL_QUIT */
};

/* .data 0x3A3C: the name of each button, by language (strings .data 0x3780..0x3A3B). */
static const char* const s_tool_names[TOOLKIT_TOOL_NUM][CUSTOMIZE_LANG_NUM] = {
    /* 点をかきます */
    {"Draw", "", "", "", "", "\x93_\x82\xF0\x82\xA9\x82\xAB\x82\xDC\x82\xB7"},
    /* 点を消します */
    {"Erase", "", "", "", "", "\x93_\x82\xF0\x8F\xC1\x82\xB5\x82\xDC\x82\xB7"},
    /* ぬりつぶします */
    {"Fill", "", "", "", "", "\x82\xCA\x82\xE8\x82\xC2\x82\xD4\x82\xB5\x82\xDC\x82\xB7"},
    /* 線を引きます */
    {"Draw a Line", "", "", "", "", "\x90\xFC\x82\xF0\x88\xF8\x82\xAB\x82\xDC\x82\xB7"},
    /* 円をかきます */
    {"Draw a Circle", "", "", "", "", "\x89~\x82\xF0\x82\xA9\x82\xAB\x82\xDC\x82\xB7"},
    /* 四角形をかきます */
    {"Draw a Rectangle", "", "", "", "", "\x8El\x8Ap\x8C`\x82\xF0\x82\xA9\x82\xAB\x82\xDC\x82\xB7"},
    /* エディット画面を拡大します */
    {"Enlarge the Edit Screen", "", "", "", "",
     "\x83G\x83" "f\x83" "B\x83" "b\x83g\x89\xE6\x96\xCA\x82\xF0\x8Ag\x91\xE5\x82\xB5\x82\xDC\x82\xB7"},
    /* 円をかいてぬりつぶします */
    {"Draw and Fill a Circle", "", "", "", "",
     "\x89~\x82\xF0\x82\xA9\x82\xA2\x82\xC4\x82\xCA\x82\xE8\x82\xC2\x82\xD4\x82\xB5\x82\xDC\x82\xB7"},
    /* 四角形をかいてぬりつぶします */
    {"Draw and Fill a Rectangle", "", "", "", "",
     "\x8El\x8Ap\x8C`\x82\xF0\x82\xA9\x82\xA2\x82\xC4\x82\xCA\x82\xE8\x82\xC2\x82\xD4\x82\xB5\x82\xDC\x82\xB7"},
    /* エンブレムを回転します */
    {"Rotate Emblem", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x89\xF1\x93]\x82\xB5\x82\xDC\x82\xB7"},
    /* エンブレムを反転します */
    {"Invert Emblem", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x94\xBD\x93]\x82\xB5\x82\xDC\x82\xB7"},
    /* サンプルをロードします */
    {"Load a Sample", "", "", "", "",
     "\x83T\x83\x93\x83v\x83\x8B\x82\xF0\x83\x8D\x81[\x83h\x82\xB5\x82\xDC\x82\xB7"},
    /* エンブレムを消します */
    {"Clear Emblem", "", "", "", "", "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x8F\xC1\x82\xB5\x82\xDC\x82\xB7"},
    /* 操作を取り消します */
    {"Undo Operation", "", "", "", "", "\x91\x80\x8D\xEC\x82\xF0\x8E\xE6\x82\xE8\x8F\xC1\x82\xB5\x82\xDC\x82\xB7"},
    /* 操作取り消しを戻します */
    {"Redo Operation", "", "", "", "",
     "\x91\x80\x8D\xEC\x8E\xE6\x82\xE8\x8F\xC1\x82\xB5\x82\xF0\x96\xDF\x82\xB5\x82\xDC\x82\xB7"},
    /* エンブレムをロードします */
    {"Load Emblem", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x83\x8D\x81[\x83h\x82\xB5\x82\xDC\x82\xB7"},
    /* エンブレムをセーブします */
    {"Save Emblem", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x83Z\x81[\x83u\x82\xB5\x82\xDC\x82\xB7"},
    /* エディタを終了します */
    {"Close the Editor", "", "", "", "", "\x83G\x83" "f\x83" "B\x83^\x82\xF0\x8FI\x97\xB9\x82\xB5\x82\xDC\x82\xB7"},
};

/* .data 0x3C9C..0x3D13: the questions and their answers (strings .data 0x3BEC..0x3C9B). */
/* 終了してもよろしいですか？ */
static const char* const s_text_quit[CUSTOMIZE_LANG_NUM] = {
    "Is it OK to quit?", "", "", "", "",
    "\x8FI\x97\xB9\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H",
};
/* エンブレムを消してよろしいですか？ */
static const char* const s_text_clear[CUSTOMIZE_LANG_NUM] = {
    "OK to erase the emblem?", "", "", "", "",
    ("\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x8F\xC1\x82\xB5\x82\xC4\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7"
     "\x82\xA9\x81H"),
};
/* サンプルをロードしますか？ */
static const char* const s_text_sample[CUSTOMIZE_LANG_NUM] = {
    "Load a sample?", "", "", "", "",
    "\x83T\x83\x93\x83v\x83\x8B\x82\xF0\x83\x8D\x81[\x83h\x82\xB5\x82\xDC\x82\xB7\x82\xA9\x81H",
};
/* はい */
static const char* const s_text_yes[CUSTOMIZE_LANG_NUM] = {"YES", "", "", "", "", "\x82\xCD\x82\xA2"};
/* いいえ */
static const char* const s_text_no[CUSTOMIZE_LANG_NUM] = {"NO", "", "", "", "", "\x82\xA2\x82\xA2\x82\xA6"};

/* .data 0x3D14 */
static const char s_file_name[] = "toolkit.c";

/* .bss 0xA2438 */
static Toolkit s_toolkit;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* Prints a YES / NO question under the palette's text window (the font set up by the caller): the question, then the
 * answers with the chosen one in yellow. */
#define TOOLKIT_PRINT_YES_NO()                                                                                         \
    font_printf("%s%s%s   %s%s%s\n", s_toolkit.choice != 0 ? "/bcfff200/" : "/bcffffff/", s_text_yes[g_language],   \
                "/bcffffff/", s_toolkit.choice != 0 ? "/bcffffff/" : "/bcfff200/", s_text_no[g_language], "/bcffffff/")

/* ---------------------------------------------------------------------------------------------- */
/* Functions                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sets up the palette when the emblem editor starts (emblem_maker_init): pen size 2, the draw tool chosen, the
 * cursor on the first button, the palette shown and read from controller port 0. */
/* @orig customize 0x0001857C */
void toolkit_init(void) {
    Toolkit* toolkit = &s_toolkit;

    toolkit->pen_size = 2;
    toolkit->mode = TOOLKIT_MODE_OPEN;
    toolkit->sample_scroll = 0;
    toolkit->sample_x = 0;
    toolkit->sample_y = 0;
    toolkit->unk_0D = 0;
    toolkit->tool = TOOLKIT_TOOL_DRAW;
    toolkit->cursor = 0;
    toolkit->choice = 0;
    toolkit->arrow_up = 0;
    toolkit->arrow_down = 0;
    s_toolkit.chan = 0;
    /* work_image: the copy of the emblem kept during a memory card load, and the buffer of the rotations. */
    s_toolkit.work_image = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 140);
    s_toolkit.card_idle = TRUE;
}

/* Input of the palette (once per frame while the editor runs): the tools of the palette itself run here until they
 * end; otherwise A chooses the button under the cursor, B asks "Is it OK to quit?" and the control pad / stick move
 * the cursor. */
/* @orig customize 0x00018614 */
void toolkit_input(void) {
    EmblemEditor* editor = emblem_get_editor();
    u8 tool;

    tool = toolkit_get_tool();
    editor->tool = tool;
    /* A drawing tool is in use: the palette takes no input. */
    if (s_toolkit.mode & TOOLKIT_MODE_CLOSED) {
        return;
    }
    /* A tool of the palette itself (TOOLKIT_TOOL_SAMPLE on) runs here once per frame until it ends. */
    if (tool < TOOLKIT_TOOL_NUM && tool >= TOOLKIT_TOOL_SAMPLE) {
        g_toolkit_tool_funcs[tool](editor);
        return;
    }

    /* A chooses the button under the cursor. */
    if (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_A) {
        sound_se_play(TOOLKIT_SE_DECIDE);
        s_toolkit.tool = (u8)s_tools[s_toolkit.cursor].tool;
        tool = s_toolkit.tool;
        /* Zoom changes the editor's zoom at once; the palette stays shown. */
        if (tool == TOOLKIT_TOOL_ZOOM) {
            g_toolkit_tool_funcs[s_toolkit.cursor](editor);
            return;
        }
        /* Draw and erase close the palette and arm the brush; the other drawing tools close it and start the editor. */
        switch (tool) {
        case TOOLKIT_TOOL_SAMPLE:
        case TOOLKIT_TOOL_CLEAR:
        case TOOLKIT_TOOL_UNDO:
        case TOOLKIT_TOOL_REDO:
        case TOOLKIT_TOOL_LOAD:
        case TOOLKIT_TOOL_SAVE:
        case TOOLKIT_TOOL_QUIT:
            /* run from the next frame on */
            return;
        case TOOLKIT_TOOL_DRAW:
        case TOOLKIT_TOOL_ERASE:
            toolkit_close();
            editor_activate_brush();
            break;
        default:
            toolkit_close();
            editor_activate();
            break;
        }
    } else if (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_B) {
        /* B asks "Is it OK to quit?". */
        sound_se_play(TOOLKIT_SE_CANCEL);
        toolkit_select();
        s_toolkit.flags |= TOOLKIT_FLAG_QUERY;
        editor->flags |= EMBLEM_EDITOR_FLAG_10000000;
        s_toolkit.choice = 0;
        s_toolkit.tool = TOOLKIT_TOOL_QUIT;
        return;
    }

    /* The control pad / stick move the cursor on the grid (no wrap at the edges). */
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_LEFT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_LEFT)) {
        if (s_toolkit.cursor % TOOLKIT_COLUMNS != 0) {
            s_toolkit.cursor--;
            sound_se_play(TOOLKIT_SE_CURSOR);
        }
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_RIGHT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_RIGHT)) {
        if (s_toolkit.cursor % TOOLKIT_COLUMNS < TOOLKIT_COLUMNS - 1) {
            sound_se_play(TOOLKIT_SE_CURSOR);
            s_toolkit.cursor++;
        }
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_UP) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_UP)) {
        if (s_toolkit.cursor - TOOLKIT_COLUMNS >= 0) {
            sound_se_play(TOOLKIT_SE_CURSOR);
            s_toolkit.cursor -= TOOLKIT_COLUMNS;
        }
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_DOWN) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_DOWN)) {
        if (s_toolkit.cursor + TOOLKIT_COLUMNS < TOOLKIT_TOOL_NUM) {
            sound_se_play(TOOLKIT_SE_CURSOR);
            s_toolkit.cursor += TOOLKIT_COLUMNS;
        }
    }
}

/* Draws the palette (once per frame): its frame, the cursor, the buttons (their glow fades in during the first 15
 * frames of the editor, `frame`), the name of the button under the cursor, and the windows of the tools of the
 * palette itself (the questions, the sample list). */
/* @orig customize 0x00018960 */
void toolkit_draw(s16 frame) {
    FontSprite sprite;
    ToolkitTool* button;
    u8* pixels;
    f32 pulse;
    s32 left;
    s32 top;
    s32 right;
    s32 bottom;
    s16 col_x;
    s16 row_y;
    u8 row;
    u8 col;
    u8 index;

    if (s_toolkit.mode & TOOLKIT_MODE_CLOSED) {
        s_toolkit.cursor_glow = TOOLKIT_CLAMP(s_toolkit.cursor_glow - 1, 0, TOOLKIT_CURSOR_GLOW_MAX);
    } else {
        s_toolkit.cursor_glow = TOOLKIT_CLAMP(s_toolkit.cursor_glow + 1, 0, TOOLKIT_CURSOR_GLOW_MAX);
    }

    /* the frame of the palette */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x3E);
    sprite.x = 24.0f;
    sprite.y = 86.0f;
    sprite.z = 100.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    for (row = 0; row < TOOLKIT_ROWS; row++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x08);
        sprite.x = 24.0f;
        sprite.y = (f32)(row * 46 + 113);
        sprite.z = 100.0f;
        sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x3F);
    sprite.x = 24.0f;
    sprite.y = 385.0f;
    sprite.z = 100.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x3B);
    sprite.x = 170.0f;
    sprite.y = 104.0f;
    sprite.z = 100.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x0C);
    sprite.x = 40.0f;
    sprite.y = 96.0f;
    sprite.z = 90.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    /* the cursor: four corners */
    col_x = (s_toolkit.cursor % TOOLKIT_COLUMNS) * 48;
    sprite = g_font_sprite_default;
    left = col_x + 19;
    row_y = (s_toolkit.cursor / TOOLKIT_COLUMNS) * 46;
    top = row_y + 104;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x04);
    sprite.x = (f32)left;
    sprite.y = (f32)top;
    sprite.alpha = 0.5f + (f32)s_toolkit.cursor_glow / 20.0f;
    sprite.z = 90.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    right = col_x + 51;
    sprite.x = (f32)right;
    sprite.y = (f32)top;
    sprite.z = 90.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);
    bottom = row_y + 136;
    sprite.x = (f32)left;
    sprite.y = (f32)bottom;
    sprite.z = 90.0f;
    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_V;
    sprite_put(&sprite);
    sprite.x = (f32)right;
    sprite.y = (f32)bottom;
    sprite.z = 90.0f;
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    /* the buttons */
    for (row = 0; row < TOOLKIT_ROWS; row++) {
        for (col = 0; col < TOOLKIT_COLUMNS; col++) {
            index = col + row * TOOLKIT_COLUMNS;
            sprite = g_font_sprite_default;
            button = &s_tools[index];
            sprite.id = button->icon;
            sprite.x = (f32)(col * 48 + 49);
            sprite.y = (f32)(row * 46 + 134);
            sprite.z = 60.0f;
            if (s_toolkit.cursor == index) {
                button->glow = TOOLKIT_CLAMP(button->glow + 4, 0, TOOLKIT_GLOW_MAX);
            } else {
                button->glow = TOOLKIT_CLAMP(button->glow - 1, 0, TOOLKIT_GLOW_MAX);
            }
            sprite.color.r = 0xFF;
            sprite.color.g = 0xFF;
            sprite.color.b = 0xFF;
            sprite.color.a = 0xFF;
            sprite.flags = TOOLKIT_SPRITE_CENTERED;
            sprite.alpha = 0.5f + (f32)button->glow / 80.0f;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = button->back;
            sprite.x = (f32)(col * 48 + 49);
            sprite.y = (f32)(row * 46 + 134);
            sprite.z = 80.0f;
            if (frame > 15) {
                if (s_toolkit.cursor == index) {
                    button->glow = TOOLKIT_CLAMP(button->glow + 4, 0, TOOLKIT_GLOW_MAX);
                } else {
                    button->glow = TOOLKIT_CLAMP(button->glow - 1, 0, TOOLKIT_GLOW_MAX);
                }
                sprite.alpha = 0.5f + (f32)button->glow / 80.0f;
            } else if (s_toolkit.cursor == index) {
                sprite.alpha = (f32)frame / 15.0f;
            } else {
                sprite.alpha = (f32)frame / 30.0f;
            }
            sprite.color.r = 0x00;
            sprite.color.g = 0xFF;
            sprite.color.b = 0xFF;
            sprite.color.a = 0xFF;
            sprite.flags = TOOLKIT_SPRITE_CENTERED;
            sprite_put(&sprite);
        }
    }

    /* the name of the button under the cursor */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_pos(320.0f, 372.0f);
    if (toolkit_get_tool() == TOOLKIT_TOOL_SAVE || toolkit_get_tool() == TOOLKIT_TOOL_LOAD ||
        toolkit_get_tool() == TOOLKIT_TOOL_SAMPLE || (emblem_get_editor()->flags & EMBLEM_EDITOR_FLAG_HELP)) {
        font_print_set_z(30.0f);
    } else {
        font_print_set_z(0.1f);
    }
    if (g_language != CUSTOMIZE_LANG_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.6f, 0.6f);
        font_print_set_pos(320.0f, 375.0f);
    } else {
        font_print_set_scale(0.75f, 0.75f);
    }
    font_printf("%s\n", s_tool_names[s_toolkit.cursor][g_language]);

    /* "Close the Editor": the question */
    if (toolkit_get_tool() == TOOLKIT_TOOL_QUIT) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x0C);
        sprite.x = 320.0f;
        sprite.y = 248.0f;
        sprite.z = 20.0f;
        sprite.alpha = 1.0f;
        sprite.flags = TOOLKIT_SPRITE_CENTERED;
        sprite_put_frame_tiled(&sprite, 7, 7, 360, 68);
        font_print_reset();
        font_print_set_scale(0.8f, 0.8f);
        font_print_set_pos(320.0f, 240.0f);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_space_scale(0.5f);
        }
        font_printf("%s\n", s_text_quit[g_language]);
        TOOLKIT_PRINT_YES_NO();
    }

    /* "Clear Emblem": the question */
    if (toolkit_get_tool() == TOOLKIT_TOOL_CLEAR) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x0C);
        sprite.x = 320.0f;
        sprite.y = 248.0f;
        sprite.z = 20.0f;
        sprite.alpha = 1.0f;
        sprite.flags = TOOLKIT_SPRITE_CENTERED;
        sprite_put_frame_tiled(&sprite, 7, 7, 400, 68);
        font_print_reset();
        font_print_set_scale(0.8f, 0.8f);
        font_print_set_pos(320.0f, 240.0f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_space_scale(0.5f);
        }
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_printf("%s\n", s_text_clear[g_language]);
        TOOLKIT_PRINT_YES_NO();
    }

    /* "Load Emblem" / "Save Emblem": emb_memcard.c draws its screens while an operation runs */
    if (toolkit_get_tool() == TOOLKIT_TOOL_LOAD || toolkit_get_tool() == TOOLKIT_TOOL_SAVE) {
        if (s_toolkit.card_idle != 0 || g_emb_memcard_done != 0) {
            g_emb_memcard_visible = FALSE;
        } else {
            g_emb_memcard_visible = TRUE;
        }
    } else {
        g_emb_memcard_visible = FALSE;
    }

    /* "Load a Sample": the sample list */
    if (toolkit_get_tool() == TOOLKIT_TOOL_SAMPLE) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x0C);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.z = 25.0f;
        sprite.flags = TOOLKIT_SPRITE_CENTERED;
        sprite_put_frame_tiled(&sprite, 7, 7, 429, 340);
        for (row = 0; row < TOOLKIT_SAMPLE_ROWS; row++) {
            for (col = 0; col < TOOLKIT_SAMPLE_COLUMNS; col++) {
                pixels = emblem_get_sample((u8)(s_toolkit.sample_scroll + (row * TOOLKIT_SAMPLE_COLUMNS + col)));
                if (pixels != NULL) {
                    sprite = g_font_sprite_default;
                    sprite.x = (f32)(col * 75 + 139);
                    sprite.y = (f32)(row * 72 + 100);
                    sprite.scale_y = 1.02f;
                    if (prog_is_wide_screen()) {
                        sprite.scale_x = 1.01f;
                    } else {
                        sprite.scale_x = 1.02f;
                    }
                    sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
                    sprite.z = 20.0f;
                    sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_WIDTH, EMBLEM_HEIGHT, pixels);
                }
            }
        }

        /* the sample cursor: four corners */
        row_y = s_toolkit.sample_y * 72;
        sprite = g_font_sprite_default;
        top = row_y + 86;
        col_x = s_toolkit.sample_x * 75;
        left = col_x + 125;
        sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x04);
        sprite.x = (f32)left;
        sprite.y = (f32)top;
        sprite.z = 20.0f;
        sprite.flags = TOOLKIT_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
        right = col_x + 188;
        sprite.x = (f32)right;
        sprite.y = (f32)top;
        sprite.z = 20.0f;
        sprite.flags = TOOLKIT_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
        bottom = row_y + 151;
        sprite.x = (f32)left;
        sprite.y = (f32)bottom;
        sprite.z = 20.0f;
        sprite.flags = TOOLKIT_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_V;
        sprite_put(&sprite);
        sprite.x = (f32)right;
        sprite.y = (f32)bottom;
        sprite.z = 20.0f;
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);

        /* the arrows: more samples above / below (they pulse after a scroll) */
        if (s_toolkit.sample_scroll - TOOLKIT_SAMPLE_COLUMNS >= 0) {
            pulse = 0.4f * mathutil_sin((s16)(s32)(32768.0f * ((f32)s_toolkit.arrow_up / 10.0f)));
            sprite = g_font_sprite_default;
            sprite.scale_x = 1.0f + pulse;
            sprite.scale_y = 1.0f + pulse;
            sprite.alpha = 1.0f - pulse;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x01);
            sprite.x = 320.0f;
            sprite.y = 81.0f;
            sprite.z = 20.0f;
            sprite.rot_z = -0x4000;
            sprite.flags = TOOLKIT_SPRITE_CENTERED;
            sprite_put(&sprite);
            if (s_toolkit.arrow_up < TOOLKIT_ARROW_FRAMES) {
                s_toolkit.arrow_up++;
            }
        }
        if (s_toolkit.sample_scroll + TOOLKIT_SAMPLE_COLUMNS * TOOLKIT_SAMPLE_ROWS < emblem_get_sample_num()) {
            pulse = 0.4f * mathutil_sin((s16)(s32)(32768.0f * ((f32)s_toolkit.arrow_down / 10.0f)));
            sprite = g_font_sprite_default;
            sprite.scale_x = 1.0f + pulse;
            sprite.scale_y = 1.0f + pulse;
            sprite.alpha = 1.0f - pulse;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x01);
            sprite.x = 320.0f;
            sprite.y = 399.0f;
            sprite.z = 20.0f;
            sprite.rot_z = 0x4000;
            sprite.flags = TOOLKIT_SPRITE_CENTERED;
            sprite_put(&sprite);
            if (s_toolkit.arrow_down < TOOLKIT_ARROW_FRAMES) {
                s_toolkit.arrow_down++;
            }
        }

        /* "Load a sample?" */
        if (s_toolkit.flags & TOOLKIT_FLAG_QUERY) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0, 0x0C);
            sprite.x = 320.0f;
            sprite.y = 248.0f;
            sprite.z = 18.0f;
            sprite.alpha = 1.0f;
            sprite.flags = TOOLKIT_SPRITE_CENTERED;
            sprite_put_frame_tiled(&sprite, 7, 7, 360, 68);
            font_print_reset();
            font_print_set_scale(0.8f, 0.8f);
            font_print_set_pos(320.0f, 240.0f);
            font_print_set_z(12.0f);
            font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            if (g_language != CUSTOMIZE_LANG_JAPANESE) {
                font_print_set_space_scale(0.5f);
            }
            font_printf("%s\n", s_text_sample[g_language]);
            TOOLKIT_PRINT_YES_NO();
        }
    }

    if (toolkit_get_tool() == TOOLKIT_TOOL_UNDO || toolkit_get_tool() == TOOLKIT_TOOL_REDO) {
        emblem_history_draw(frame);
    }
}

/* Frees work_image when the emblem editor ends (emblem_maker_exit). */
/* @orig customize 0x00019C50 */
void toolkit_free(void) {
    alloc_free(g_main_heap, s_toolkit.work_image, s_file_name, 660);
}

/* The tool chosen in the palette (ToolkitToolId). */
/* @orig customize 0x00019C94 */
u8 toolkit_get_tool(void) {
    return s_toolkit.tool;
}

/* Shows the palette (the editor calls it when the player asks for the palette). */
/* @orig customize 0x00019CA4 */
void toolkit_open(void) {
    s_toolkit.mode = TOOLKIT_MODE_OPEN;
}

/* A drawing tool was chosen: the palette stops taking input. */
/* @orig customize 0x00019CB8 */
void toolkit_close(void) {
    s_toolkit.mode = TOOLKIT_MODE_CLOSED;
}

/* Shows the palette again (TOOLKIT_MODE_SELECT): the editor calls it when B leaves most drawing tools,
 * toolkit_input when B asks "Is it OK to quit?". */
/* @orig customize 0x00019CCC */
void toolkit_select(void) {
    s_toolkit.mode = TOOLKIT_MODE_SELECT;
}

/* TRUE while the palette is shown (TOOLKIT_MODE_OPEN or TOOLKIT_MODE_SELECT), FALSE while a drawing tool is in
 * use. */
/* @orig customize 0x00019CE0 */
u8 toolkit_is_open(void) {
    BOOL open = FALSE;

    if (s_toolkit.mode == TOOLKIT_MODE_OPEN || s_toolkit.mode == TOOLKIT_MODE_SELECT) {
        open = TRUE;
    }
    return (u8)open;
}

/* TOOLKIT_TOOL_DRAW: a dot of the pen size at the cursor. */
/* @orig customize 0x00019D14 */
void toolkit_tool_draw(EmblemEditor* editor) {
    toolkit_draw_brush(editor->image, editor->cursor_x, editor->cursor_y, editor->color);
}

/* Z in the emblem editor: the next pen size, back to the first after the last (TOOLKIT_PEN_SIZE_NUM sizes). */
/* @orig customize 0x00019D50 */
void toolkit_next_pen_size(void) {
    s_toolkit.pen_size = (s_toolkit.pen_size + 1) % TOOLKIT_PEN_SIZE_NUM;
}

/* TOOLKIT_TOOL_ERASE: a transparent dot of the pen size at the cursor. */
/* @orig customize 0x00019D88 */
void toolkit_tool_erase(EmblemEditor* editor) {
    GXColor clear = {0, 0, 0, 0};

    toolkit_draw_brush(editor->image, editor->cursor_x, editor->cursor_y, clear);
}

/* TOOLKIT_TOOL_INVERT: up / down mirror the emblem vertically, left / right horizontally. */
/* @orig customize 0x00019DC8 */
void toolkit_tool_invert(EmblemEditor* editor) {
    editor->color = emb_palette_get_color();
    if (editor->dirs & (EMBLEM_DIR_UP | EMBLEM_DIR_DOWN)) {
        toolkit_flip_vertical(editor->image, 0, 0, EMBLEM_WIDTH, EMBLEM_HEIGHT);
    } else if (editor->dirs & (EMBLEM_DIR_LEFT | EMBLEM_DIR_RIGHT)) {
        toolkit_flip_horizontal(editor->image, 0, 0, EMBLEM_WIDTH, EMBLEM_HEIGHT);
    }
}

/* TOOLKIT_TOOL_ROTATE: left / right turn the emblem by 90 degrees. */
/* @orig customize 0x00019E40 */
void toolkit_tool_rotate(EmblemEditor* editor) {
    editor->color = emb_palette_get_color();
    if (editor->dirs & EMBLEM_DIR_LEFT) {
        toolkit_rotate_left(editor->image, 0, 0, EMBLEM_WIDTH, EMBLEM_HEIGHT);
    } else if (editor->dirs & EMBLEM_DIR_RIGHT) {
        toolkit_rotate_right(editor->image, 0, 0, EMBLEM_WIDTH, EMBLEM_HEIGHT);
    }
}

/* TOOLKIT_TOOL_RECT: the outline of the rectangle from the start of the drag to the cursor. */
/* @orig customize 0x00019EB8 */
void toolkit_tool_rect(EmblemEditor* editor) {
    toolkit_draw_rect(editor->image, editor->start_x, editor->start_y, editor->cursor_x, editor->cursor_y,
                      editor->color);
}

/* TOOLKIT_TOOL_FILL_RECT */
/* @orig customize 0x00019EFC */
void toolkit_tool_fill_rect(EmblemEditor* editor) {
    toolkit_fill_rect(editor->image, editor->start_x, editor->start_y, editor->cursor_x, editor->cursor_y,
                      editor->color);
}

/* TOOLKIT_TOOL_FILL: flood fill from the cursor. */
/* @orig customize 0x00019F40 */
void toolkit_tool_fill(EmblemEditor* editor) {
    toolkit_flood_fill(editor->image, editor->cursor_x, editor->cursor_y, editor->color);
}

/* The colour of the pixel (x, y) (the editor's syringe). */
/* @orig customize 0x00019F7C */
GXColor toolkit_pick_color(u8* image, s16 x, s16 y) {
    return emblem_get_pixel(image, x, y);
}

/* TOOLKIT_TOOL_LINE */
/* @orig customize 0x00019F9C */
void toolkit_tool_line(EmblemEditor* editor) {
    toolkit_draw_line(editor->image, editor->start_x, editor->start_y, editor->cursor_x, editor->cursor_y,
                      editor->color);
}

/* TOOLKIT_TOOL_CIRCLE */
/* @orig customize 0x00019FE0 */
void toolkit_tool_circle(EmblemEditor* editor) {
    toolkit_draw_circle(editor->image, editor->start_x, editor->start_y, editor->cursor_x, editor->cursor_y,
                        editor->color);
}

/* TOOLKIT_TOOL_FILL_CIRCLE */
/* @orig customize 0x0001A024 */
void toolkit_tool_fill_circle(EmblemEditor* editor) {
    toolkit_fill_circle(editor->image, editor->start_x, editor->start_y, editor->cursor_x, editor->cursor_y,
                        editor->color);
}

/* TOOLKIT_TOOL_SAVE (once per frame): starts the memory card save of emb_memcard.c, runs it until it ends, then
 * shows the palette again. */
/* @orig customize 0x0001A068 */
void toolkit_tool_save(EmblemEditor* editor) {
    (void)editor;
    if (s_toolkit.card_idle) {
        emb_memcard_save_init();
        s_toolkit.card_idle = FALSE;
    } else if (g_emb_memcard_done != 0) {
        emb_memcard_exit();
        s_toolkit.card_idle = TRUE;
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
        g_emb_memcard_done = 0;
    } else {
        emb_memcard_update();
    }
}

/* TOOLKIT_TOOL_LOAD (once per frame): keeps a copy of the emblem, runs the memory card load of emb_memcard.c until it
 * ends, then shows the palette again (and records the loaded emblem in the undo history if it differs). */
/* @orig customize 0x0001A0F4 */
void toolkit_tool_load(EmblemEditor* editor) {
    Toolkit* toolkit = &s_toolkit;

    if (toolkit->card_idle) {
        mem_copy_fast(toolkit->work_image, editor->image, EMBLEM_IMAGE_BYTES);
        emb_memcard_load_init();
        toolkit->card_idle = FALSE;
    } else if (g_emb_memcard_done != 0) {
        emb_memcard_exit();
        toolkit->card_idle = TRUE;
        toolkit->mode = TOOLKIT_MODE_SELECT;
        toolkit->tool = TOOLKIT_TOOL_DRAW;
        g_emb_memcard_done = 0;
        if (memcmp(toolkit->work_image, editor->image, EMBLEM_IMAGE_BYTES) != 0) {
            emblem_history_record();
        }
    } else {
        emb_memcard_update();
    }
}

/* TOOLKIT_TOOL_ZOOM */
/* @orig customize 0x0001A1B8 */
void toolkit_tool_zoom(EmblemEditor* editor) {
    (void)editor;
    editor_next_zoom();
}

/* TOOLKIT_TOOL_UNDO (once per frame): A (with key repeat) steps back through the undo history, B ends. */
/* @orig customize 0x0001A1D8 */
void toolkit_tool_undo(EmblemEditor* editor) {
    (void)editor;
    if (g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_A) {
        if (!emblem_history_is_oldest()) {
            emblem_history_step(EMBLEM_HISTORY_UNDO);
        }
    }
    if (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_B) {
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
    }
}

/* TOOLKIT_TOOL_REDO (once per frame): A (with key repeat) steps forward through the undo history, B ends (unlike
 * the undo tool, B is read with key repeat). */
/* @orig customize 0x0001A264 */
void toolkit_tool_redo(EmblemEditor* editor) {
    (void)editor;
    if (g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_A) {
        if (!emblem_history_is_newest()) {
            emblem_history_step(EMBLEM_HISTORY_REDO);
        }
    }
    if (g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_B) {
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
    }
}

/* TOOLKIT_TOOL_QUIT (once per frame): "Is it OK to quit?" - left / right choose YES / NO, A on YES closes the editor,
 * B or A on NO goes back to the palette. */
/* @orig customize 0x0001A2EC */
void toolkit_tool_quit(EmblemEditor* editor) {
    (void)editor;
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_LEFT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_LEFT)) {
        if (s_toolkit.choice == 0) {
            sound_se_play(TOOLKIT_SE_YES_NO);
        }
        s_toolkit.choice = 1;
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_RIGHT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_RIGHT)) {
        if (s_toolkit.choice != 0) {
            sound_se_play(TOOLKIT_SE_YES_NO);
        }
        s_toolkit.choice = 0;
    }
    if ((g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_A) && s_toolkit.choice != 0) {
        sound_se_play(TOOLKIT_SE_DECIDE);
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
        emblem_close();
        s_toolkit.choice = 0;
    }
    /* (A on YES has just set choice to 0, so this runs in the same frame too) */
    if ((g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_B) ||
        (s_toolkit.choice == 0 && (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_A))) {
        sound_se_play(TOOLKIT_SE_CANCEL);
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
        s_toolkit.flags &= ~TOOLKIT_FLAG_QUERY;
    }
}

/* TOOLKIT_TOOL_CLEAR (once per frame): "OK to erase the emblem?" - A on YES makes the whole emblem transparent. */
/* @orig customize 0x0001A488 */
void toolkit_tool_clear(EmblemEditor* editor) {
    (void)editor;
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_LEFT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_LEFT)) {
        if (s_toolkit.choice == 0) {
            sound_se_play(TOOLKIT_SE_YES_NO);
        }
        s_toolkit.choice = 1;
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_RIGHT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_RIGHT)) {
        if (s_toolkit.choice != 0) {
            sound_se_play(TOOLKIT_SE_YES_NO);
        }
        s_toolkit.choice = 0;
    }
    if ((g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_A) && s_toolkit.choice != 0) {
        GXColor clear = {0, 0, 0, 0};

        sound_se_play(TOOLKIT_SE_DECIDE);
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
        emblem_fill_rect(emblem_get_image(), 0, 0, EMBLEM_WIDTH, EMBLEM_HEIGHT, clear);
        s_toolkit.choice = 0;
        emblem_history_record();
    }
    /* (A on YES has just set choice to 0, so this runs in the same frame too) */
    if ((g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_B) ||
        (s_toolkit.choice == 0 && (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_A))) {
        sound_se_play(TOOLKIT_SE_CANCEL);
        s_toolkit.mode = TOOLKIT_MODE_SELECT;
        s_toolkit.tool = TOOLKIT_TOOL_DRAW;
    }
}

/* TOOLKIT_TOOL_SAMPLE (once per frame): the sample list - the control pad moves the cursor (scrolling the list by
 * rows), A asks "Load a sample?" and on YES copies the sample into the emblem, B closes the question or the list. */
/* @orig customize 0x0001A648 */
void toolkit_tool_sample(EmblemEditor* editor) {
    u8* image;
    u8* sample;

    (void)editor;
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_LEFT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_LEFT)) {
        if (s_toolkit.flags & TOOLKIT_FLAG_QUERY) {
            if (s_toolkit.choice == 0) {
                sound_se_play(TOOLKIT_SE_YES_NO);
            }
            s_toolkit.choice = 1;
        } else if (s_toolkit.sample_x != 0) {
            sound_se_play(TOOLKIT_SE_CURSOR);
            s_toolkit.sample_x--;
        }
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_RIGHT) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_RIGHT)) {
        if (s_toolkit.flags & TOOLKIT_FLAG_QUERY) {
            if (s_toolkit.choice != 0) {
                sound_se_play(TOOLKIT_SE_YES_NO);
            }
            s_toolkit.choice = 0;
        } else if (s_toolkit.sample_x < TOOLKIT_SAMPLE_COLUMNS - 1) {
            if (s_toolkit.sample_scroll + (s_toolkit.sample_y * TOOLKIT_SAMPLE_COLUMNS + s_toolkit.sample_x + 1) <
                emblem_get_sample_num()) {
                sound_se_play(TOOLKIT_SE_CURSOR);
                s_toolkit.sample_x++;
            }
        }
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_UP) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_UP)) {
        if (!(s_toolkit.flags & TOOLKIT_FLAG_QUERY)) {
            if (s_toolkit.sample_y != 0) {
                sound_se_play(TOOLKIT_SE_CURSOR);
                s_toolkit.sample_y--;
            } else if (s_toolkit.sample_scroll - TOOLKIT_SAMPLE_COLUMNS >= 0) {
                /* scroll up by a row */
                sound_se_play(TOOLKIT_SE_CURSOR);
                s_toolkit.arrow_down = TOOLKIT_ARROW_FRAMES;
                s_toolkit.arrow_up = 0;
                s_toolkit.sample_scroll -= TOOLKIT_SAMPLE_COLUMNS;
            }
        }
    }
    if ((g_pad_buttons[s_toolkit.chan].repeat & PAD_BUTTON_DOWN) ||
        (g_pad_buttons[s_toolkit.chan].stick_repeat & PAD_STICK_DOWN)) {
        if (!(s_toolkit.flags & TOOLKIT_FLAG_QUERY)) {
            if (s_toolkit.sample_scroll + TOOLKIT_SAMPLE_COLUMNS * TOOLKIT_SAMPLE_ROWS < emblem_get_sample_num()) {
                if (s_toolkit.sample_y < TOOLKIT_SAMPLE_ROWS - 1) {
                    sound_se_play(TOOLKIT_SE_CURSOR);
                    s_toolkit.sample_y++;
                } else {
                    /* scroll down by a row; the cursor moves up a row if no sample is under it */
                    sound_se_play(TOOLKIT_SE_CURSOR);
                    s_toolkit.arrow_up = TOOLKIT_ARROW_FRAMES;
                    s_toolkit.arrow_down = 0;
                    s_toolkit.sample_scroll += TOOLKIT_SAMPLE_COLUMNS;
                    if (s_toolkit.sample_x + (s_toolkit.sample_y * TOOLKIT_SAMPLE_COLUMNS + s_toolkit.sample_scroll) >=
                        emblem_get_sample_num()) {
                        s_toolkit.sample_y--;
                    }
                }
            } else if (s_toolkit.sample_y < TOOLKIT_SAMPLE_ROWS - 1) {
                if (s_toolkit.sample_x +
                        ((s_toolkit.sample_y + 1) * TOOLKIT_SAMPLE_COLUMNS + s_toolkit.sample_scroll) <
                    emblem_get_sample_num()) {
                    sound_se_play(TOOLKIT_SE_CURSOR);
                    s_toolkit.sample_y++;
                }
            }
        }
    }
    if (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_A) {
        image = emblem_get_image();
        sample = emblem_get_sample(
            (u8)(s_toolkit.sample_scroll + (s_toolkit.sample_x + s_toolkit.sample_y * TOOLKIT_SAMPLE_COLUMNS)));
        if (!(s_toolkit.flags & TOOLKIT_FLAG_QUERY)) {
            s_toolkit.flags |= TOOLKIT_FLAG_QUERY;
        } else if (s_toolkit.choice != 0) {
            if (sample != NULL) {
                mem_copy_fast(image, sample, EMBLEM_IMAGE_BYTES);
            } else {
                /* (sic: clears a single byte; the cursor never rests on a missing sample) */
                mem_set_fast(image, 0, 1);
            }
            s_toolkit.flags &= ~TOOLKIT_FLAG_QUERY;
            s_toolkit.mode = TOOLKIT_MODE_SELECT;
            s_toolkit.tool = TOOLKIT_TOOL_DRAW;
            s_toolkit.choice = 0;
            emblem_history_record();
            sound_se_play(TOOLKIT_SE_DECIDE);
        } else {
            s_toolkit.flags &= ~TOOLKIT_FLAG_QUERY;
            s_toolkit.choice = 0;
        }
    }
    if (g_pad_buttons[s_toolkit.chan].pressed & PAD_BUTTON_B) {
        if (s_toolkit.flags & TOOLKIT_FLAG_QUERY) {
            s_toolkit.flags &= ~TOOLKIT_FLAG_QUERY;
            s_toolkit.choice = 0;
        } else {
            s_toolkit.choice = 0;
            sound_se_play(TOOLKIT_SE_CANCEL);
            s_toolkit.mode = TOOLKIT_MODE_SELECT;
            s_toolkit.tool = TOOLKIT_TOOL_DRAW;
        }
    }
}

/* A dot of the pen size (a square of 2 * pen_size + 1 pixels) centred on (x, y). */
/* @orig customize 0x0001AB34 */
void toolkit_draw_brush(u8* image, s16 x, s16 y, GXColor color) {
    u16 width = s_toolkit.pen_size * 2 + 1;
    s16 half = width >> 1;
    s16 i;

    for (i = -half; i <= half; i++) {
        emblem_draw_hline(image, x - half, y + i, (s16)width, color);
    }
}

/* The outline of the rectangle with the corners (x0, y0) and (x1, y1) (in pen-size lines). */
/* @orig customize 0x0001ABD8 */
void toolkit_draw_rect(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color) {
    s16 tmp;

    if (x0 > x1) {
        tmp = x0;
        x0 = x1;
        x1 = tmp;
    }
    if (y0 > y1) {
        tmp = y0;
        y0 = y1;
        y1 = tmp;
    }
    toolkit_draw_line(image, x0, y0, x1, y0, color);
    toolkit_draw_line(image, x0, y1, x1, y1, color);
    toolkit_draw_line(image, x0, y0, x0, y1, color);
    toolkit_draw_line(image, x1, y0, x1, y1, color);
}

/* The rectangle with the corners (x0, y0) and (x1, y1), filled (one pen-size line per row). */
/* @orig customize 0x0001ACE4 */
void toolkit_fill_rect(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color) {
    s16 tmp;
    s16 y;
    s16 i;
    s16 rows;

    if (x0 > x1) {
        tmp = x0;
        x0 = x1;
        x1 = tmp;
    }
    if (y0 > y1) {
        tmp = y0;
        y0 = y1;
        y1 = tmp;
    }
    y = y0;
    rows = y1 - y0;
    for (i = 0; i <= rows; i++, y++) {
        toolkit_draw_line(image, x0, y, x1, y, color);
    }
}

/* Mirrors the rows y0 <= y < y1 (columns x0 <= x < x1) upside down. */
/* @orig customize 0x0001ADA4 */
void toolkit_flip_vertical(u8* image, s16 x0, s16 y0, s16 x1, s16 y1) {
    s16 half = (y1 - y0) / 2;
    s16 y = y0;
    s16 i;

    for (i = 0; i < half; i++, y++) {
        emblem_swap_hlines(image, x0, y, (u16)(x1 - x0), x0, (s16)(y1 - i - 1));
    }
}

/* Mirrors the columns x0 <= x < x1 (rows y0 <= y < y1) left to right (sic: the columns are counted from x0 up to
 * half the width, which is only right for x0 = 0 - the toolkit always passes the whole emblem). */
/* @orig customize 0x0001AE40 */
void toolkit_flip_horizontal(u8* image, s16 x0, s16 y0, s16 x1, s16 y1) {
    s32 width = x1 - x0;
    s16 half = width / 2;
    s16 x;
    s16 y;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < half; x++) {
            emblem_swap_pixels(image, x, y, (s16)(width - x - 1), y);
        }
    }
}

/* Turns the area x0 <= x < x1, y0 <= y < y1 by 90 degrees counter-clockwise (through Toolkit.work_image; the result
 * is copied back to the top left corner of the image). */
/* @orig customize 0x0001AEE4 */
void toolkit_rotate_left(u8* image, s16 x0, s16 y0, s16 x1, s16 y1) {
    u8* work;
    s16 x;
    s16 y;
    s16 width;
    s16 height;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            emblem_set_pixel(s_toolkit.work_image, y, (s16)(y1 - 1 - x), emblem_get_pixel(image, x, y));
        }
    }
    work = s_toolkit.work_image;
    height = y1 - y0;
    width = x1 - x0;
    if (image != NULL) {
        for (y = 0; y < height; y++) {
            for (x = 0; x < width; x++) {
                emblem_set_pixel(image, x, y, emblem_get_pixel(work, x, y));
            }
        }
    }
}

/* Turns the area x0 <= x < x1, y0 <= y < y1 by 90 degrees clockwise (like toolkit_rotate_left). */
/* @orig customize 0x0001B008 */
void toolkit_rotate_right(u8* image, s16 x0, s16 y0, s16 x1, s16 y1) {
    u8* work;
    s16 x;
    s16 y;
    s16 width;
    s16 height;

    for (y = y0; y < y1; y++) {
        s16 to_x = (x1 - 1) - y;

        for (x = x0; x < x1; x++) {
            emblem_set_pixel(s_toolkit.work_image, to_x, x, emblem_get_pixel(image, x, y));
        }
    }
    work = s_toolkit.work_image;
    height = y1 - y0;
    width = x1 - x0;
    if (image != NULL) {
        for (y = 0; y < height; y++) {
            for (x = 0; x < width; x++) {
                emblem_set_pixel(image, x, y, emblem_get_pixel(work, x, y));
            }
        }
    }
}

/* The scanline queue of the flood fill (a ring of positions). */
#define TOOLKIT_FILL_QUEUE_SIZE 0x1000

/* Pixels of the same colour (all four components equal). */
#define TOOLKIT_SAME_COLOR(c1, c2) ((c1).r == (c2).r && (c1).g == (c2).g && (c1).b == (c2).b && (c1).a == (c2).a)

/* Flood fill: replaces the area of the colour of the pixel (x, y) that is connected to it (left / right / up / down)
 * with `color`. Works on whole runs of a row and queues the pixels of the rows above and below that still have the
 * old colour. (sic: the first and the last row and column - 0 and EMBLEM_WIDTH-1 - are never reached by a run that
 * starts elsewhere.) Nothing happens if the pixel already has the colour (RGB compared with 5-bit precision). */
/* @orig customize 0x0001B130 */
void toolkit_flood_fill(u8* image, s16 x, s16 y, GXColor color) {
    s16 queue_x[TOOLKIT_FILL_QUEUE_SIZE];
    s16 queue_y[TOOLKIT_FILL_QUEUE_SIZE];
    GXColor target;
    GXColor pixel;
    s16 head = 0;
    s16 tail = 1;
    /* port: the console leaves left / right uninitialised (another register's value) when the cursor is on the last
     * column; 0 gives an empty run there */
    s16 left = 0;
    s16 right = 0;
    s16 i;

    target = emblem_get_pixel(image, x, y);
    mem_set_fast(queue_x, 0xFF, sizeof(queue_x));
    mem_set_fast(queue_y, 0xFF, sizeof(queue_y));
    queue_x[0] = x;
    queue_y[0] = y;
    if ((target.r >> 3) == (color.r >> 3) && (target.g >> 3) == (color.g >> 3) && (target.b >> 3) == (color.b >> 3) &&
        target.a == color.a) {
        return;
    }
    while (head != tail) {
        /* the run of the old colour through queue_x[head] */
        for (i = queue_x[head]; i >= 0; i--) {
            pixel = emblem_get_pixel(image, i, queue_y[head]);
            if (!TOOLKIT_SAME_COLOR(pixel, target)) {
                left = i + 1;
                break;
            }
        }
        if (i == -1) {
            left = 1;
        }
        for (i = queue_x[head] + 1; i < EMBLEM_WIDTH - 1; i++) {
            pixel = emblem_get_pixel(image, i, queue_y[head]);
            if (!TOOLKIT_SAME_COLOR(pixel, target)) {
                right = i;
                break;
            }
        }
        if (i == EMBLEM_WIDTH - 1) {
            right = EMBLEM_WIDTH - 1;
        }
        emblem_draw_hline(image, left, queue_y[head], (s16)(right - left), color);

        /* queue the pixels of the old colour in the row above ... */
        for (i = left; i < right; i++) {
            if (queue_y[head] - 1 < 1) {
                break;
            }
            pixel = emblem_get_pixel(image, i, (s16)(queue_y[head] - 1));
            if (TOOLKIT_SAME_COLOR(pixel, target)) {
                queue_x[tail] = i;
                queue_y[tail] = queue_y[head] - 1;
                tail = (tail + 1) % TOOLKIT_FILL_QUEUE_SIZE;
            }
        }
        /* ... and below */
        for (i = left; i < right; i++) {
            if (queue_y[head] + 1 >= EMBLEM_HEIGHT - 1) {
                break;
            }
            pixel = emblem_get_pixel(image, i, (s16)(queue_y[head] + 1));
            if (TOOLKIT_SAME_COLOR(pixel, target)) {
                queue_x[tail] = i;
                queue_y[tail] = queue_y[head] + 1;
                tail = (tail + 1) % TOOLKIT_FILL_QUEUE_SIZE;
            }
        }
        head = (head + 1) % TOOLKIT_FILL_QUEUE_SIZE;
    }
}

/* A line of pen-size dots from (x0, y0) to (x1, y1): rows and columns directly, other slopes by stepping along x
 * with an error term (dots are left out while the line is flatter than 45 degrees and the error steps y). */
/* @orig customize 0x0001B4BC */
void toolkit_draw_line(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color) {
    f32 slope;
    f32 error;
    s16 from;
    s16 to;
    s16 tmp;
    s16 i;

    if (x1 == x0) {
        if (y1 > y0) {
            from = y0;
            to = y1;
        } else {
            from = y1;
            to = y0;
        }
        for (i = from; i <= to; i++) {
            toolkit_draw_brush(image, x0, i, color);
        }
    } else if (y1 == y0) {
        if (x1 > x0) {
            from = x0;
            to = x1;
        } else {
            from = x1;
            to = x0;
        }
        for (i = from; i <= to; i++) {
            toolkit_draw_brush(image, i, y0, color);
        }
    } else {
        slope = (f32)(y1 - y0) / (f32)(x1 - x0);
        error = 0.0f;
        toolkit_draw_brush(image, x0, y0, color);
        if (slope < 0.0f) {
            /* falling: from the left end, y goes up */
            if (x0 > x1) {
                tmp = x0;
                x0 = x1;
                x1 = tmp;
                y0 = y1;
            }
            while (x0 < x1) {
                if (slope > -1.0f) {
                    toolkit_draw_brush(image, x0, y0, color);
                }
                error -= slope;
                x0++;
                while (error > 0.5) {
                    error -= 1.0f;
                    y0--;
                    toolkit_draw_brush(image, x0, y0, color);
                }
            }
        } else {
            /* rising: from the left end (the smaller y), y goes down */
            if (x0 > x1) {
                tmp = x0;
                x0 = x1;
                x1 = tmp;
            }
            if (y0 > y1) {
                y0 = y1;
            }
            while (x0 < x1) {
                if (slope < 1.0f) {
                    toolkit_draw_brush(image, x0, y0, color);
                }
                error += slope;
                x0++;
                while (error > 0.5) {
                    error -= 1.0f;
                    y0++;
                    toolkit_draw_brush(image, x0, y0, color);
                }
            }
        }
    }
}

/* The radius of a circle tool drag: the larger of the two distances. */
static s16 toolkit_circle_radius(s32 dx, s32 dy) {
    s32 adx = dx < 0 ? -dx : dx;
    s32 ady = dy < 0 ? -dy : dy;

    return (s16)(adx > ady ? adx : ady);
}

/* The circle around (x0, y0) through the larger distance to (x1, y1), in pen-size dots (midpoint algorithm with float
 * decision terms, one octant mirrored four times). */
/* @orig customize 0x0001BA20 */
void toolkit_draw_circle(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color) {
    s32 cx = x0;
    s32 cy = y0;
    s16 radius;
    f32 root;
    f32 inv_root;
    f32 step;
    s16 x;
    s16 y;
    s16 d1;
    s16 d2;

    radius = toolkit_circle_radius(x1 - cx, y1 - cy);
    inv_root = mathutil_rsqrt_and_sqrt(1.0f, &root);
    x = 0;
    d1 = (s32)(2.0f + (1.0f + (-2.0f * root) * (f32)radius));
    y = (s32)((f32)radius * inv_root);
    d2 = (s32)(1.0f + (2.0f + (-4.0f * root) * (f32)radius));
    while (y >= 0) {
        toolkit_draw_brush(image, (s16)(cx + y), (s16)(cy + x), color);
        toolkit_draw_brush(image, (s16)(cx - y), (s16)(cy + x), color);
        toolkit_draw_brush(image, (s16)(cx + y), (s16)(cy - x), color);
        toolkit_draw_brush(image, (s16)(cx - y), (s16)(cy - x), color);
        if (d1 < 0) {
            x++;
            step = 4.0f * (f32)x;
            d1 = (s32)((f32)d1 + (2.0f + step));
            d2 = (s32)((f32)d2 + step);
        } else if (d2 >= 0) {
            y--;
            step = 4.0f * (f32)y;
            d1 = (s32)((f32)d1 - step);
            d2 = (s32)((f32)d2 - (step - 2.0f));
        } else {
            x++;
            y--;
            step = 2.0f + (4.0f * (f32)x - 4.0f * (f32)y);
            d1 = (s32)((f32)d1 + step);
            d2 = (s32)((f32)d2 + step);
        }
    }
}

/* The filled circle (toolkit_draw_circle's points joined by horizontal lines). */
/* @orig customize 0x0001BF08 */
void toolkit_fill_circle(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color) {
    s32 cx = x0;
    s32 cy = y0;
    s16 radius;
    f32 root;
    f32 inv_root;
    f32 step;
    s16 x;
    s16 y;
    s16 d1;
    s16 d2;

    radius = toolkit_circle_radius(x1 - cx, y1 - cy);
    inv_root = mathutil_rsqrt_and_sqrt(1.0f, &root);
    x = 0;
    d1 = (s32)(2.0f + (1.0f + (-2.0f * root) * (f32)radius));
    y = (s32)((f32)radius * inv_root);
    d2 = (s32)(1.0f + (2.0f + (-4.0f * root) * (f32)radius));
    while (y >= 0) {
        toolkit_draw_line(image, (s16)(cx - y), (s16)(cy - x), (s16)(cx + y), (s16)(cy - x), color);
        toolkit_draw_line(image, (s16)(cx - y), (s16)(cy + x), (s16)(cx + y), (s16)(cy + x), color);
        if (d1 < 0) {
            x++;
            step = 4.0f * (f32)x;
            d1 = (s32)((f32)d1 + (2.0f + step));
            d2 = (s32)((f32)d2 + step);
        } else if (d2 >= 0) {
            y--;
            step = 4.0f * (f32)y;
            d1 = (s32)((f32)d1 - step);
            d2 = (s32)((f32)d2 - (step - 2.0f));
        } else {
            x++;
            y--;
            step = 2.0f + (4.0f * (f32)x - 4.0f * (f32)y);
            d1 = (s32)((f32)d1 + step);
            d2 = (s32)((f32)d2 + step);
        }
    }
}

/* ============================================================================================== */
/* The display functions of the garage scenes (customize .text 0x1C278 on)                         */
/* ============================================================================================== */
/* Another source file of the module (it has no name string): its own float pool (.rodata 0x768), function constants
 * (.rodata 0x800..0xE33), the strings from .data 0x3D50 ("Really?\n") and .bss 0xA2460..0xA24B5. It draws the scenes
 * of customize.c (the CD_*Disp events, the machine views rendered with car_view_render_no_copy) from the state
 * customize.c keeps (CustomizeWork, CustomizeEdit, the garage). */

/* SelPartInfo.kind */
#define CDISP_PART_BODY 0
#define CDISP_PART_COCKPIT 1
#define CDISP_PART_BOOSTER 2

/* 65536 / 360: degrees to a 16-bit angle. */
#define CDISP_DEG_TO_S16 182.04445f

/* A rectangle on the 640x480 screen (a scissor box). */
typedef struct CdispRect {
    /* 0x0 */ s16 left;
    /* 0x2 */ s16 top;
    /* 0x4 */ s16 width;
    /* 0x6 */ s16 height;
} CdispRect; /* size = 0x8 */

/* The camera of the machine views (set up by each view's draw function). */
typedef struct CdispCamera {
    /* 0x00 */ u8 unused_00[4]; /* not used by the game */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at;
    /* 0x1C */ u8 unused_1C[8]; /* not used by the game */
} CdispCamera; /* size = 0x24 */

/* .bss 0xA2460: the scissor box of the scrolled lists (cdisp_scissor_list, cdisp_vtx_outline_list). */
static CdispRect s_list_scissor;
/* .bss 0xA2468 */
static CdispCamera s_view_camera;
/* .bss 0xA248C (0x2A bytes on the console; the first 8 are the rectangle): the scissor box of cdisp_scissor_garage. */
static CdispRect s_garage_scissor;
/* The rest of the .bss object at 0xA248C (dtk symbol s_garage_scissor, 0x2A bytes): the state of the emblem paste
 * editor's machine view (cdisp_paste_view_render, cdisp_paste_view_draw). */
/* .bss 0xA2494: the frame of its camera move (0..frames) */
static s16 s_paste_frame;
/* .bss 0xA2498: its camera (eye 0xA2498, at 0xA24A4) */
static struct {
    Vec eye;
    Vec at;
} s_paste_camera;
/* .bss 0xA24B0: the rotation it was last given (nothing reads it) */
S16Vec g_cdisp_paste_rot;

/* The spare matrix of the mathutil block (after matrix A and B). */
static inline MtxPtr cdisp_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* v clamped to 0..1 (NaN stays NaN). */
#define CDISP_CLAMP01(v) ((v) < 0.0f ? 0.0f : ((v) > 1.0f ? 1.0f : (v)))

/* The pulse of the highlights (list bars, the highlighted tab), once a second (g_frame_counter_c): the sine, and a
 * colour component base + base * sine. */
#define CDISP_PULSE_SIN() mathutil_sin((s16)(s32)(16384.0f + 65536.0f * (f32)(g_frame_counter_c % 60u) / 60.0f))
#define CDISP_PULSE(base) ((u8)(s32)((base) + (base) * CDISP_PULSE_SIN()))

/* The angle of a slow turn (one turn in 360 frames) at the frame counter, and of the opposite turn. */
#define CDISP_TURN_ANGLE(frames) ((s16)(s32)(CDISP_DEG_TO_S16 * (f32)((u32)(frames) % 360u)))
#define CDISP_TURN_ANGLE_BACK(frames) ((s16)(s32)(CDISP_DEG_TO_S16 * (f32)(360u - (u32)(frames) % 360u)))

/* Loads the menu light turned by 45 degrees around z. (The machine views repeat this code and the camera set-up of
 * cdisp_view_begin; the original has no such functions.) */
static inline void cdisp_load_light(void) {
    LightDesc light;

    light = g_light_menu_desc;
    light.dir.x = g_light_menu_desc.dir.x * 0.7f - g_light_menu_desc.dir.y * 0.7f;
    light.dir.y = g_light_menu_desc.dir.x * 0.7f + g_light_menu_desc.dir.y * 0.7f;
    light.dir.z = g_light_menu_desc.dir.z;
    light_load_single(&light);
}

/* The start of the machine views: s_view_camera looks from eye at at (matrix A, saved as matrix B), then the light. */
static inline void cdisp_view_begin(const Vec* eye, const Vec* at) {
    mem_set_fast(&s_view_camera.eye, 0, sizeof(Vec));
    mem_set_fast(&s_view_camera.at, 0, sizeof(Vec));
    mem_copy_fast(&s_view_camera.eye, eye, sizeof(Vec));
    mem_copy_fast(&s_view_camera.at, at, sizeof(Vec));
    mathutil_mtxA_from_lookat_roll(&s_view_camera.eye, &s_view_camera.at, 0);
    mathutil_mtxA_to_mtxB();
    cdisp_load_light();
}

/* The turning garage floor under the machine views (matrix B is the camera). */
static inline void cdisp_view_floor(void) {
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate_xyz(0.0f, -0.5f, 0.0f);
    mathutil_mtxA_rotate_x(0x2000);
    mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE_BACK(g_frame_counter));
    cdisp_draw_floor();
}

/* Font ids. */
#define CDISP_FONT_NAME 35 /* the machine name */

/* Text ids of cdisp_get_text (the module's text table). */
#define CDISP_TEXT_NO_MACHINE 15 /* the name of an empty garage slot (only printed in Japanese) */
#define CDISP_TEXT_BODY 26
#define CDISP_TEXT_GRIP 27
#define CDISP_TEXT_BOOST 29

/* The sprite of a text sprite set up for the machine information: vertex function and opacity. */
#define CDISP_SPRITE_VTX(sprite, vertex_func)                                                                          \
    do {                                                                                                               \
        if ((vertex_func) != NULL) {                                                                                   \
            (sprite).flags |= SPRITE_FLAG_VERTEX_FUNC;                                                                 \
            (sprite).vertex_func = (vertex_func);                                                                      \
        }                                                                                                              \
    } while (0)

/* The pilot's face of the machine information: cell (pilot % 6, pilot / 6) of the 6 x 7 pilot sheet, masked by the
 * round frame (sprite_put_secondary). (Both machine information functions repeat this code.) */
static inline void cdisp_draw_pilot_face(s16 pilot, FontSpriteVertexFunc vertex_func, f32 alpha) {
    FontSprite mask;
    FontSprite sprite;
    s16 row = pilot / 6;
    s16 col = pilot % 6;

    mask = g_font_sprite_default;
    mask.scale_x = mask.scale_x * 0.14901961f;
    mask.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0F);
    mask.x = 0.007843138f + (f32)col / 6.0f;
    mask.y = 0.007843138f + (f32)row / 7.0f;
    mask.scale_y = mask.scale_y * 0.12941177f;
    sprite_put_secondary(&mask);

    sprite = g_font_sprite_default;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELFA, 0x00);
    sprite_grid_set(0, 0, 120, 120, 6, 7);
    sprite_set_grid_cell(&sprite, sprite.id, col, row);
    sprite.x = 132.0f;
    sprite.y = 362.0f;
    sprite.z = 150.0f;
    sprite.scale_x = sprite.scale_x * 0.8f;
    sprite.scale_y = sprite.scale_y * 0.8f;
    sprite_use_secondary(&sprite);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = alpha;
    sprite_put(&sprite);
}

/* The machine information under the views of the machine customize, the colour change and the garage for a machine
 * built from parts: its name (also in Japanese), the grades of its parts with their labels, its weight, the pilot's
 * face and the machine's shape. A machine without all three parts shows cdisp_machine_info_stock(pilot). */
/* @orig customize 0x0001C278 */
void cdisp_machine_info(s16 pilot, s16 body, s16 cockpit, s16 booster, FontSpriteVertexFunc vertex_func, f32 alpha) {
    char text[0x40];
    CarParam param;
    FontSprite sprite;
    GXColor yellow = {0xFF, 0xF2, 0x00, 0xFF};
    GXColor shape_color = {0xFF, 0xFF, 0x00, 0x00};
    s16 language;
    s16 weight;

    if (body == -1 || cockpit == -1 || booster == -1) {
        cdisp_machine_info_stock(pilot, vertex_func, alpha);
        return;
    }
    language = g_customize_work.language;

    /* the name: in Japanese above ... */
    if (language == CUSTOMIZE_LANG_JAPANESE) {
        font_print_reset();
        font_print_set_shadow();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_set_scale(0.45833334f, 0.45833334f);
        font_print_set_pos(284.0f, 329.0f);
        font_print_set_z(100.0f);
        if (vertex_func != NULL) {
            font_print_set_vertex_func(vertex_func);
        }
        font_print_set_alpha(alpha);
        font_printf("%s\n", sel_get_parts_machine_name(body, cockpit, booster, text, language));
    }
    /* ... and in English */
    font_print_reset();
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_set_font(CDISP_FONT_NAME);
    font_print_set_uppercase();
    font_print_set_scale(0.9166667f, 0.9166667f);
    font_print_set_pos(284.0f, 360.0f);
    font_print_set_z(100.0f);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    font_printf("%s\n", sel_get_parts_machine_name(body, cockpit, booster, text, 0));

    /* the grades of the parts: body, booster (boost), cockpit (grip) */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_z(100.0f);
    font_print_set_scale(0.5416667f, 0.5416667f);
    font_print_set_color(yellow);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    font_print_set_pos(441.0f, 332.0f);
    font_printf("%s\n", sel_get_grade_name(g_customize_part_infos[body].grade_class, text, language));
    font_print_set_pos(441.0f, 345.0f);
    font_printf("%s\n", sel_get_grade_name(g_customize_part_infos[booster].grade_class, text, language));
    font_print_set_pos(441.0f, 358.0f);
    font_printf("%s\n", sel_get_grade_name(g_customize_part_infos[cockpit].grade_class, text, language));

    weight = sel_get_parts_weight(body, cockpit, booster);
    sel_get_parts_param(body, cockpit, booster, &param);

    /* the labels of the grades */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_z(100.0f);
    font_print_set_scale(0.48749998f, 0.5416667f);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    font_print_set_pos(395.0f, 331.0f);
    font_printf(cdisp_get_text(CDISP_TEXT_BODY, 0));
    font_print_set_pos(395.0f, 345.0f);
    font_printf(cdisp_get_text(CDISP_TEXT_BOOST, 0));
    font_print_set_pos(395.0f, 359.0f);
    font_printf(cdisp_get_text(CDISP_TEXT_GRIP, 0));

    /* the window behind the information */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x03);
    sprite.x = 320.0f;
    sprite.y = 362.0f;
    sprite.z = 200.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = alpha;
    sprite_put(&sprite);

    /* the weight */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_pos(323.0f, 381.0f);
    font_print_set_z(100.0f);
    font_print_set_scale(0.5416667f, 0.5416667f);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    font_printf("Weight %4dkg\n", weight);
    sel_disp_weight_value(weight, 300, 381, 2, vertex_func, 100.0f, 13.0f, alpha);

    cdisp_draw_pilot_face(pilot, vertex_func, alpha);
    sel_disp_machine_shape(507, 362, 100, &param, BITMAP_ID(BITMAP_CTGR_GAR, 0x06), shape_color, vertex_func,
                           0.3f * alpha);
}

/* The machine information of a stock machine (cdisp_machine_info): its name sprite (clipped to the garage's scissor
 * box when a vertex function is given), name in Japanese, grades, weight, pilot's face and shape. machine -1 (an
 * empty slot): the empty window. */
/* @orig customize 0x0001C8D0 */
void cdisp_machine_info_stock(s16 machine, FontSpriteVertexFunc vertex_func, f32 alpha) {
    /* the name sprites of the machines (one category each) */
    u32 name_ids[SEL_MACHINE_NUM] = {
        BITMAP_ID(0x4A, 0), BITMAP_ID(0x54, 0), BITMAP_ID(0x38, 0), BITMAP_ID(0x3E, 0), BITMAP_ID(0x37, 0),
        BITMAP_ID(0x55, 0), BITMAP_ID(0x30, 0), BITMAP_ID(0x35, 0), BITMAP_ID(0x3A, 0), BITMAP_ID(0x40, 0),
        BITMAP_ID(0x44, 0), BITMAP_ID(0x50, 0), BITMAP_ID(0x33, 0), BITMAP_ID(0x2E, 0), BITMAP_ID(0x31, 0),
        BITMAP_ID(0x4F, 0), BITMAP_ID(0x39, 0), BITMAP_ID(0x3D, 0), BITMAP_ID(0x4C, 0), BITMAP_ID(0x3F, 0),
        BITMAP_ID(0x48, 0), BITMAP_ID(0x52, 0), BITMAP_ID(0x45, 0), BITMAP_ID(0x53, 0), BITMAP_ID(0x3C, 0),
        BITMAP_ID(0x56, 0), BITMAP_ID(0x43, 0), BITMAP_ID(0x42, 0), BITMAP_ID(0x32, 0), BITMAP_ID(0x2F, 0),
        BITMAP_ID(0x34, 0), BITMAP_ID(0x36, 0), BITMAP_ID(0x4D, 0), BITMAP_ID(0x46, 0), BITMAP_ID(0x41, 0),
        BITMAP_ID(0x51, 0), BITMAP_ID(0x4E, 0), BITMAP_ID(0x47, 0), BITMAP_ID(0x3B, 0), BITMAP_ID(0x4B, 0),
        BITMAP_ID(0x49, 0),
    };
    char text[0x40];
    CarParam param;
    FontSprite sprite;
    GXColor yellow = {0xFF, 0xF2, 0x00, 0xFF};
    GXColor shape_color = {0xFF, 0xFF, 0x00, 0x00};
    s16 language = g_customize_work.language;
    /* port: the console keeps the class of the previous grade (or an unset register) for a grade above 5 */
    s16 grade_class = 0;
    s16 weight;
    s32 i;

    if (machine == -1) {
        if (language == CUSTOMIZE_LANG_JAPANESE) {
            font_print_reset();
            font_print_set_shadow();
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            font_print_set_style(2);
            font_print_set_align(FONT_ALIGN_CENTER);
            font_print_set_scale(0.45833334f, 0.45833334f);
            font_print_set_pos(320.0f, 380.0f);
            font_print_set_z(100.0f);
            if (vertex_func != NULL) {
                font_print_set_vertex_func(vertex_func);
            }
            font_print_set_alpha(alpha);
            font_printf(cdisp_get_text(CDISP_TEXT_NO_MACHINE, language));
        }
        /* the empty window: one quarter mirrored four times around (320, 362) */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1F);
        sprite.x = 320.0f;
        sprite.y = 362.0f;
        sprite.z = 200.0f;
        sprite.flags = SPRITE_ALIGN_END | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = alpha;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1F);
        sprite.x = 320.0f;
        sprite.y = 362.0f;
        sprite.z = 200.0f;
        sprite.flags = SPRITE_FLAG_FLIP_U | 1u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = alpha;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1F);
        sprite.x = 320.0f;
        sprite.y = 362.0f;
        sprite.z = 200.0f;
        sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_END | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = alpha;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1F);
        sprite.x = 320.0f;
        sprite.y = 362.0f;
        sprite.z = 200.0f;
        sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = alpha;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0A);
        sprite.x = 320.0f;
        sprite.y = 334.0f;
        sprite.z = 100.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = alpha;
        sprite_put(&sprite);
        return;
    }

    /* the name: in Japanese above, the name sprite */
    if (language == CUSTOMIZE_LANG_JAPANESE) {
        font_print_reset();
        font_print_set_shadow();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_set_scale(0.45833334f, 0.45833334f);
        font_print_set_pos(284.0f, 329.0f);
        font_print_set_z(100.0f);
        if (vertex_func != NULL) {
            font_print_set_vertex_func(vertex_func);
        }
        font_print_set_alpha(alpha);
        font_printf("%s\n", car_get_display_name(machine, language, text));
    }
    sprite = g_font_sprite_default;
    sprite.id = name_ids[machine];
    sprite.x = 284.0f;
    sprite.y = 360.0f;
    sprite.z = 100.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    if (vertex_func != NULL) {
        sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
        sprite.vertex_func = cdisp_vtx_scissor_garage;
    }
    sprite.alpha = alpha;
    sprite_put(&sprite);

    mem_copy_fast(&param, &g_sel_machine_params[machine], sizeof(CarParam));
    weight = (s32)g_sel_machine_params[machine].stats[CAR_PARAM_WEIGHT];

    /* the grades: body, boost, grip (grade 0..5 shown as class 1, 1, 3, 5, 7, 9) */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_z(100.0f);
    font_print_set_scale(0.5416667f, 0.5416667f);
    font_print_set_color(yellow);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    for (i = 0; i < SEL_GRADE_NUM; i++) {
        switch (g_sel_machine_grades[machine][i]) {
            case 0:
                grade_class = 1;
                break;
            case 1:
                grade_class = 1;
                break;
            case 2:
                grade_class = 3;
                break;
            case 3:
                grade_class = 5;
                break;
            case 4:
                grade_class = 7;
                break;
            case 5:
                grade_class = 9;
                break;
        }
        font_print_set_pos(441.0f, i == SEL_GRADE_BODY ? 331.0f : (i == SEL_GRADE_BOOST ? 345.0f : 359.0f));
        font_printf("%s\n", sel_get_grade_name(grade_class, text, language));
    }

    /* the labels of the grades */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_z(100.0f);
    font_print_set_scale(0.40625f, 0.5416667f);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    font_print_set_pos(395.0f, 331.0f);
    font_printf(cdisp_get_text(CDISP_TEXT_BODY, 0));
    font_print_set_pos(395.0f, 345.0f);
    font_printf(cdisp_get_text(CDISP_TEXT_BOOST, 0));
    font_print_set_pos(395.0f, 359.0f);
    font_printf(cdisp_get_text(CDISP_TEXT_GRIP, 0));

    /* the window behind the information */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x03);
    sprite.x = 320.0f;
    sprite.y = 362.0f;
    sprite.z = 200.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = alpha;
    sprite_put(&sprite);

    /* the weight */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_pos(323.0f, 381.0f);
    font_print_set_z(100.0f);
    font_print_set_scale(0.5416667f, 0.5416667f);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    font_printf("Weight %4dkg\n", weight);
    sel_disp_weight_value(weight, 300, 381, 2, vertex_func, 100.0f, 13.0f, alpha);

    cdisp_draw_pilot_face(machine, vertex_func, alpha);
    sel_disp_machine_shape(507, 362, 100, &param, BITMAP_ID(BITMAP_CTGR_GAR, 0x06), shape_color, vertex_func,
                           0.3f * alpha);
}

/* A button of the garage menu (cdisp_garage_menu): its frame and its highlight (pulsing on the chosen button, black
 * otherwise), clipped to the menu window while it opens or closes (4:3 screen only). (The menu repeats this code.) */
static inline void cdisp_garage_button(f32 x, f32 y, f32 width, s32 chosen, s32 dim, GXColor color) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x20);
    sprite.x = x;
    sprite.y = y;
    sprite.z = 90.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    if (!prog_is_wide_screen()) {
        sprite.vertex_func = cdisp_vtx_scissor_list;
        sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
    }
    if (dim) {
        sprite.alpha = 0.2f;
    }
    sprite_put_frame(&sprite, width, 44.0f, 8.0f, 8.0f);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x13);
    sprite.x = x;
    sprite.y = y;
    sprite.z = 89.9f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    if (!prog_is_wide_screen()) {
        sprite.vertex_func = cdisp_vtx_scissor_list;
        sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
    }
    sprite.alpha = 0.5f;
    if (dim) {
        sprite.alpha = 0.2f;
    }
    if (chosen) {
        sprite.color.r = CDISP_PULSE(40.0f);
        sprite.color.g = CDISP_PULSE(80.0f);
        sprite.color.b = CDISP_PULSE(80.0f);
    } else {
        sprite.color = color;
    }
    sprite_put_frame(&sprite, width, 44.0f, 7.0f, 7.0f);
}

/* The text vertex function of the garage menu: clipped to the menu window on a 4:3 screen. */
static inline void cdisp_garage_menu_text_vtx(void) {
    if (!prog_is_wide_screen()) {
        font_print_set_vertex_func(cdisp_vtx_outline_list);
    } else {
        font_print_set_vertex_func(sprite_vtx_outline);
    }
}

/* The menu of the garage (CD_SaveNoSel) in its window, which opens (CUSTOMIZE_TRANS_GARAGE_IN: a line growing to the
 * full width, then to the full height) and closes (CUSTOMIZE_TRANS_GARAGE_OUT) with the garage's transition; the
 * buttons are drawn once the window is open (on a 16:9 screen: whenever no opening / closing runs). mode 0: two
 * buttons (texts 16, 17); 1: four buttons (texts 11..14); 2: the same with the first two dimmed. The chosen button is
 * CustomizeWork.garage_cursor[garage_level]. */
/* @orig customize 0x0001D338 */
void cdisp_garage_menu(s16 mode) {
    /* the colours of the buttons that are not chosen */
    GXColor dark2[2] = {{0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00}};
    GXColor dark4[4] = {
        {0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00}};
    FontSprite sprite;
    f32 xfb_scale;
    f32 width;
    f32 height;
    f32 v;
    f32 t;
    s16 full_width = 640;
    s16 chosen;

    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    width = 640.0f;
    height = 62.0f;
    if (prog_is_wide_screen()) {
        width = width * 1.3411765f;
        full_width = (s32)((f32)640 * 1.3411765f);
    }

    /* the size of the window */
    if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
        (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_IN)) {
        t = (f32)g_customize_work.trans.pos;
        if (t < 8.0f) {
            /* a line growing to the full width */
            height = 8.0f;
            v = (f32)full_width * (f32)g_customize_work.trans.pos * 0.125f;
            width = v < 8.0f ? 8.0f : (v > (f32)full_width ? (f32)full_width : v);
        } else if (g_customize_work.trans.pos < 16) {
            /* then growing to the full height */
            v = 62.0f * ((f32)g_customize_work.trans.pos - 8.0f) * 0.125f;
            height = v < 8.0f ? 8.0f : (v > 62.0f ? 62.0f : v);
            width = (f32)full_width;
        } else {
            height = 62.0f;
            width = (f32)full_width;
        }
    } else if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
               (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_OUT)) {
        t = (f32)g_customize_work.trans.pos;
        if (t < 8.0f) {
            v = 62.0f * (1.0f - (f32)g_customize_work.trans.pos * 0.125f);
            height = v < 8.0f ? 8.0f : (v > 62.0f ? 62.0f : v);
            width = (f32)full_width;
        } else if (g_customize_work.trans.pos < 16) {
            height = 8.0f;
            v = (f32)full_width * (1.0f - ((f32)g_customize_work.trans.pos - 8.0f) * 0.125f);
            width = v < 8.0f ? 8.0f : (v > (f32)full_width ? (f32)full_width : v);
        } else {
            width = 8.0f;
            height = 8.0f;
        }
    }
    s_list_scissor.width = (s32)width;
    s_list_scissor.height = (s32)(height * xfb_scale);
    s_list_scissor.left = (s32)(320.0f - width * 0.5f);
    s_list_scissor.top = (s32)((215.0f - height * 0.5f) * xfb_scale);

    /* the window */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x29);
    sprite.x = 320.0f;
    sprite.y = 215.0f;
    sprite.z = 100.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, width, height, 3.0f, 3.0f);

    /* the buttons, once the window is open */
    if (prog_is_wide_screen()) {
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_IN) ||
             (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_OUT))) {
            return;
        }
    } else if (width != (f32)full_width) {
        return;
    }
    switch (mode) {
        case 0:
            chosen = g_customize_work.garage_cursor[g_customize_work.garage_level];
            cdisp_garage_button(180.0f, 215.0f, 240.0f, chosen == 0, FALSE, dark2[0]);
            chosen = g_customize_work.garage_cursor[g_customize_work.garage_level];
            cdisp_garage_button(460.0f, 215.0f, 240.0f, chosen == 1, FALSE, dark2[1]);

            font_print_reset();
            font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
            font_print_set_scale(0.6666667f, 0.6666667f);
            switch (g_customize_work.language) {
                case CUSTOMIZE_LANG_JAPANESE:
                    font_print_set_scale(0.60784316f, 0.60784316f);
                    break;
                default:
                    font_print_set_gap(-3.0f, 0.0f);
                    font_print_set_space_scale(0.5f);
                    font_print_set_scale(0.61960787f, 0.50588238f);
                    break;
            }
            font_print_set_pos(180.0f, 215.0f);
            font_print_set_z(80.0f);
            cdisp_garage_menu_text_vtx();
            font_printf(cdisp_get_text(16, g_customize_work.language));
            font_print_set_pos(460.0f, 215.0f);
            font_print_set_z(80.0f);
            cdisp_garage_menu_text_vtx();
            font_printf(cdisp_get_text(17, g_customize_work.language));
            break;
        case 1:
        case 2:
            chosen = g_customize_work.garage_cursor[g_customize_work.garage_level];
            cdisp_garage_button(100.0f, 216.0f, 140.0f, chosen == 0, mode == 2, dark4[0]);
            chosen = g_customize_work.garage_cursor[g_customize_work.garage_level];
            cdisp_garage_button(250.0f, 216.0f, 140.0f, chosen == 1, mode == 2, dark4[1]);
            chosen = g_customize_work.garage_cursor[g_customize_work.garage_level];
            cdisp_garage_button(400.0f, 216.0f, 140.0f, chosen == 2, FALSE, dark4[2]);
            chosen = g_customize_work.garage_cursor[g_customize_work.garage_level];
            cdisp_garage_button(550.0f, 216.0f, 140.0f, chosen == 3, FALSE, dark4[3]);

            font_print_reset();
            font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
            font_print_set_scale(0.6666667f, 0.6666667f);
            if (g_customize_work.language != CUSTOMIZE_LANG_JAPANESE) {
                font_print_set_space_scale(0.5f);
                font_print_set_scale(0.46666667f, 0.6666667f);
            }
            font_print_set_pos(100.0f, 216.0f);
            font_print_set_z(80.0f);
            cdisp_garage_menu_text_vtx();
            if (mode == 2) {
                font_print_set_alpha(0.2f);
            }
            font_printf(cdisp_get_text(11, g_customize_work.language));

            cdisp_garage_menu_text_vtx();
            font_print_set_pos(250.0f, 216.0f);
            font_print_set_z(80.0f);
            if (mode == 2) {
                font_print_set_alpha(0.2f);
            }
            font_printf(cdisp_get_text(12, g_customize_work.language));

            cdisp_garage_menu_text_vtx();
            font_print_set_pos(400.0f, 216.0f);
            font_print_set_z(80.0f);
            font_print_set_alpha(1.0f);
            font_printf(cdisp_get_text(13, g_customize_work.language));

            cdisp_garage_menu_text_vtx();
            font_print_set_pos(550.0f, 216.0f);
            font_print_set_z(80.0f);
            font_print_set_alpha(1.0f);
            font_printf(cdisp_get_text(14, g_customize_work.language));
            break;
    }
}

/* The machine view of the parts shop (CarViewDrawFunc of g_customize_views[0], customize_disp_parts_shop): the part
 * under the cursor turning on the garage floor, fading in with g_customize_garage_state.frames. */
/* @orig customize 0x0001EC2C */
s32 cdisp_parts_shop_view_draw(void* arg) {
    SelPartInfo* info = &g_customize_shop_parts[g_customize_edit.cursor];
    Vec eye = {0.0f, 10.0f, -5.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    Vec* cockpit_pos;
    Vec* booster_pos;
    Vec pos = {0.0f, 0.0f, 0.0f};

    (void)arg;
    cdisp_view_begin(&eye, &at);
    /* the floor turns one way ... */
    cdisp_view_floor();
    /* ... and the part the other way */
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_rotate_x(0x2000);
    mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
    objput_set_alpha((f32)g_customize_garage_state.frames / 10.0f);
    cockpit_pos = NULL;
    booster_pos = NULL;
    switch (info->kind) {
        case CDISP_PART_BODY:
            sel_machine_disp_draw_body(&g_customize_part_disps[sel_get_part_index_in_kind(info->id, info->kind)], &cockpit_pos,
                                       &booster_pos, (s16)g_customize_color_variant, 1.0f);
            break;
        case CDISP_PART_COCKPIT:
            sel_machine_disp_draw_cockpit(&g_customize_part_disps[sel_get_part_index_in_kind(info->id, info->kind)], &pos,
                                          (s16)g_customize_color_variant, 1.0f);
            break;
        case CDISP_PART_BOOSTER:
            sel_machine_disp_draw_booster(&g_customize_part_disps[sel_get_part_index_in_kind(info->id, info->kind)], &pos,
                                          (s16)g_customize_color_variant, 1.0f);
            break;
    }
    return 0;
}

/* The view of the item shop (CarViewDrawFunc, CD_ItemShopDisp): the item under the cursor above the turning floor -
 * a story chapter: the story emblem (model 4 of "init/custom", its four texture layers scrolling); an AX course: the
 * course preview stage; a staff ghost: the ghost's machine, half transparent; a sound track: the record (models 2
 * and 3). */
/* @orig customize 0x0001EFE4 */
s32 cdisp_item_shop_view_draw(void* arg) {
    ShopItem* item = &g_customize_shop_items[g_customize_edit.cursor];
    Vec eye = {0.0f, 10.0f, -5.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    GmaModel* emblem;
    SelMachineModel* model;
    s16 machine;

    (void)arg;
    cdisp_view_begin(&eye, &at);
    cdisp_view_floor();
    /* Only the floor while the shop list is empty. */
    if (g_customize_shop_item_count > 0) {
        switch (item->type) {
            /* Story chapter: the story emblem, its four texture layers scrolling, turning and bobbing. */
            case SHOP_ITEM_STORY:
                emblem = g_game_extra_gma[GAME_EXTRA_GMA_CUSTOM]->models[4].model;
                objput_enable_custom_tex_mtx(1);
                mathutil_mtx_from_identity(cdisp_spare_mtx());
                cdisp_spare_mtx()[0][3] = (60.0f - (f32)((u32)g_frame_counter % 120u)) / 60.0f;
                objput_set_custom_tex_mtx(0, cdisp_spare_mtx());
                objput_enable_custom_tex_mtx(1);
                mathutil_mtx_from_identity(cdisp_spare_mtx());
                cdisp_spare_mtx()[1][3] = (3.75f - (f32)(((u32)g_frame_counter % 60u) >> 3)) / 3.5f;
                objput_set_custom_tex_mtx(1, cdisp_spare_mtx());
                objput_enable_custom_tex_mtx(1);
                mathutil_mtx_from_identity(cdisp_spare_mtx());
                cdisp_spare_mtx()[0][3] = (60.0f - (f32)((u32)g_frame_counter % 120u)) / 60.0f;
                objput_set_custom_tex_mtx(2, cdisp_spare_mtx());
                objput_enable_custom_tex_mtx(1);
                mathutil_mtx_from_identity(cdisp_spare_mtx());
                cdisp_spare_mtx()[0][3] = -((60.0f - (f32)((u32)g_frame_counter % 120u)) / 60.0f);
                objput_set_custom_tex_mtx(3, cdisp_spare_mtx());
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_rotate_x(0x2000);
                mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
                mathutil_mtxA_scale_s(0.5f);
                mathutil_mtxA_translate_xyz(0.0f, 0.2f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 4u)),
                                            0.0f);
                gxutil_load_mtxa();
                objput_draw_model_sorted(emblem);
                break;
            /* AX course: show the course preview stage. */
            case SHOP_ITEM_COURSE:
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_rotate_x(0x2000);
                stage_draw_sel(TRUE, TRUE, 210, 17, 208, 208, 1.0f);
                break;
            /* Staff ghost: draw the ghost's machine, half transparent. */
            case SHOP_ITEM_GHOST:
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_rotate_x(0x2000);
                mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
                gxutil_load_mtxa();
                /* The machine of this course's staff ghost; an id outside the machine list draws nothing. */
                machine = ghost_get_staff_machine(item->course);
                if (machine < 0 || machine > SEL_MACHINE_NUM - 1) {
                    model = NULL;
                } else {
                    model = &g_customize_models[machine];
                }
                if (model == NULL) {
                    return 0;
                }
                car_model_draw(model, 1, model, 0, 4, 0.5f);
                break;
            /* Sound track: the record (models 2 and 3). */
            case SHOP_ITEM_SOUND:
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_rotate_x(0x2000);
                mathutil_mtxA_rotate_y((s16)0x8000);
                mathutil_mtxA_scale_s(1.0f + 0.05f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 4u)));
                mathutil_mtxA_scale_s(0.5f);
                mathutil_mtxA_translate_xyz(0.0f, 0.2f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 4u)),
                                            0.0f);
                gxutil_load_mtxa();
                objput_draw_model_sorted(g_game_extra_gma[GAME_EXTRA_GMA_CUSTOM]->models[2].model);
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_rotate_x(0x2000);
                mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE((u32)g_frame_counter * 3u));
                mathutil_mtxA_scale_s(0.5f);
                gxutil_load_mtxa();
                objput_draw_model_sorted_at(g_game_extra_gma[GAME_EXTRA_GMA_CUSTOM]->models[3].model, 1);
                break;
        }
    }
    return 0;
}

/* The garage floor: model 0 of the "init/custom" archive, its texture-matrix layers scrolled sideways (once every 180
 * frames, along a cosine). Drawn with matrix A. */
/* @orig customize 0x0001F81C */
void cdisp_draw_floor(void) {
    GmaModel* model = g_game_extra_gma[GAME_EXTRA_GMA_CUSTOM]->models[0].model;
    GmaTexture* tex = gma_model_textures(model);
    s16 i;

    for (i = 0; i < model->tex_count; i++, tex++) {
        if (tex->flags & GMA_TEX_TEX_MTX) {
            objput_enable_custom_tex_mtx(1);
            mathutil_mtx_from_identity(cdisp_spare_mtx());
            cdisp_spare_mtx()[0][3] = 1.0f - mathutil_sin((s16)((s32)(CDISP_DEG_TO_S16 *
                                                                       (f32)((u32)g_frame_counter % 180u)) +
                                                                0x4000));
            objput_set_custom_tex_mtx(0, cdisp_spare_mtx());
        }
    }
    gxutil_load_mtxa();
    objput_draw_model_sorted(model);
}

/* The machine view of the machine customize (CarViewDrawFunc, CD_PartsSelDisp): the machine built from the chosen
 * parts turning on the garage floor, with its emblems. The kind of part being chosen fades in with
 * g_customize_garage_state.frames; the other parts are drawn at a quarter of their opacity unless X is held (and no
 * question is shown). Parts the garage machine already had keep its colours. */
/* @orig customize 0x0001F958 */
s32 cdisp_parts_sel_view_draw(void* arg) {
    s16 slot = g_customize_work.machine;
    s16 chan = g_customize_work.chan;
    Vec eye = {0.0f, 10.0f, -5.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    Mtx saved;
    CustomMachine* machine;
    Vec* cockpit_pos;
    Vec* booster_pos;
    f32 fade;
    f32 alpha;
    BOOL keep_colors;
    BOOL opaque;
    s16 i;

    /* The camera and the garage floor, then the turning matrix (kept in `saved` for the emblems). */
    (void)arg;
    cdisp_view_begin(&eye, &at);
    cdisp_view_floor();
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_rotate_x(0x2000);
    mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
    mathutil_mtxA_to_mtx(saved);

    machine = &g_customize_garage.machines[slot];
    /* One pass, for the chosen body: the body, then the cockpit and booster at the positions the body gives. */
    for (i = 0; i < CUSTOMIZE_PART_DISP_NUM; i++) {
        if (g_customize_edit.part_index[CDISP_PART_BODY] != i) {
            continue;
        }
        /* The kind of part being chosen fades in over 10 frames; X (no question shown) shows the others fully. */
        keep_colors = FALSE;
        fade = (f32)g_customize_garage_state.frames / 10.0f;
        opaque = FALSE;
        if ((g_pad_buttons[chan].held & PAD_BUTTON_X) && g_customize_query_shown == 0) {
            opaque = TRUE;
        }
        cockpit_pos = NULL;
        booster_pos = NULL;
        if (machine->flags & (CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS)) {
            keep_colors = TRUE;
        }

        /* The body keeps the garage machine's colours when keep_colors is set and that machine has the same body. */
        machine_color_set_custom(NULL);
        if (keep_colors == TRUE &&
            g_customize_edit.parts[CDISP_PART_BODY].part_id == machine->parts[CDISP_PART_BODY].part_id) {
            machine_color_set_custom(machine);
        }
        if (g_customize_edit.part_kind == CDISP_PART_BODY) {
            alpha = fade;
        } else {
            alpha = opaque ? 1.0f : 0.25f;
        }
        sel_machine_disp_draw_body_opaque(&g_customize_part_disps[g_customize_edit.part_index[CDISP_PART_BODY]],
                                          &cockpit_pos, &booster_pos, (s16)g_customize_color_variant, alpha);
        mathutil_mtxA_push();

        /* The cockpit (same colour rule); matrix A is pushed around it so the booster gets the same matrix. */
        machine_color_set_custom(NULL);
        if (keep_colors == TRUE &&
            g_customize_edit.parts[CDISP_PART_COCKPIT].part_id == machine->parts[CDISP_PART_COCKPIT].part_id) {
            machine_color_set_custom(machine);
        }
        if (g_customize_edit.part_kind == CDISP_PART_COCKPIT) {
            alpha = fade;
        } else {
            alpha = opaque ? 1.0f : 0.25f;
        }
        sel_machine_disp_draw_cockpit_opaque(&g_customize_part_disps[g_customize_edit.part_index[CDISP_PART_COCKPIT]],
                                             cockpit_pos, (s16)g_customize_color_variant, alpha);
        mathutil_mtxA_pop();

        /* The booster (same colour rule). */
        machine_color_set_custom(NULL);
        if (keep_colors == TRUE &&
            g_customize_edit.parts[CDISP_PART_BOOSTER].part_id == machine->parts[CDISP_PART_BOOSTER].part_id) {
            machine_color_set_custom(machine);
        }
        if (g_customize_edit.part_kind == CDISP_PART_BOOSTER) {
            alpha = fade;
        } else {
            alpha = opaque ? 1.0f : 0.25f;
        }
        sel_machine_disp_draw_booster_opaque(&g_customize_part_disps[g_customize_edit.part_index[CDISP_PART_BOOSTER]],
                                             booster_pos, (s16)g_customize_color_variant, alpha);
    }

    /* the emblems (not while the pilot is chosen) */
    if (g_customize_edit.part_kind < CUSTOMIZE_PART_KIND_PILOT) {
        mathutil_mtxA_from_mtx(saved);
        gxutil_load_mtxa();
        emblem_draw_view(&g_customize_emblem_views[slot]);
    }
    return 0;
}

/* The machine view of the colour change (CarViewDrawFunc, CD_ColChgDisp): the garage machine with its custom colours
 * and emblems turning on the garage floor. */
/* @orig customize 0x0001FF7C */
s32 cdisp_colch_view_draw(void* arg) {
    s16 slot = g_customize_work.machine;
    Vec eye = {0.0f, 10.0f, -5.0f};
    Vec at = {0.0f, 0.0f, 0.0f};

    (void)arg;
    cdisp_view_begin(&eye, &at);
    cdisp_view_floor();
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_rotate_x(0x2000);
    mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
    mathutil_mtxA_to_mtx(cdisp_spare_mtx());
    machine_color_set_custom(&g_customize_garage.machines[slot]);
    sel_machine_disp_draw(&g_customize_garage_disps[slot], (s16)g_customize_color_variant, 1.0f);
    mathutil_mtxA_from_mtx(cdisp_spare_mtx());
    gxutil_load_mtxa();
    emblem_draw_view(&g_customize_emblem_views[g_customize_work.machine]);
    return 0;
}

/* The tilt of a machine of a machine map (the rows further back lean more towards the camera above them). */
#define CDISP_MAP_TILT(z) ((s16)(s32)(CDISP_DEG_TO_S16 * (315.0f - 2.0f * (z))))

/* The machine view of the car shop (CarViewDrawFunc, CD_CarShopDisp; arg: the Vec the camera looks down from and the
 * centre of the map): the machines of the machine map seen from above, 7 x 7 cells. The machine under the cursor turns
 * and is larger; machines whose pilot is already unlocked are darker. */
/* @orig customize 0x00020374 */
s32 cdisp_car_shop_view_draw(void* arg) {
    Vec center = *(const Vec*)arg;
    Vec pos;
    Mtx mtx;
    MachineMapCell* row_cells;
    MachineMapCell* cell;
    SelMachineModel* model;
    f32 z_offset;
    s16 machine;
    s32 owned;
    s16 row;
    s16 col;

    mem_set_fast(&s_view_camera.eye, 0, sizeof(Vec));
    mem_set_fast(&s_view_camera.at, 0, sizeof(Vec));
    s_view_camera.at.y = center.y;
    mathutil_mtxA_from_lookat_roll(&s_view_camera.eye, &s_view_camera.at, 0);
    mathutil_mtxA_to_mtxB();
    cdisp_load_light();

    row_cells = g_customize_machine_map[0];
    for (row = 0; row < CUSTOMIZE_MAP_ROWS; row++, row_cells += CUSTOMIZE_MAP_COLS) {
        cell = row_cells;
        z_offset = (f32)row * 3.517647f - 8.794118f;
        for (col = 0; col < CUSTOMIZE_MAP_COLS; col++, cell++) {
            machine = cell->machine;
            owned = 0;
            if (machine == -1) {
                continue;
            }
            if (cell->flags & MACHINE_MAP_HIDDEN) {
                continue;
            }
            if (cell->flags & MACHINE_MAP_LOCKED) {
                continue;
            }
            if (cell->flags & MACHINE_MAP_UNLOCKED_PILOT) {
                owned = 1;
            }
            mem_copy_fast(&pos, &center, sizeof(Vec));
            pos.z = pos.z + z_offset;
            pos.x = pos.x + ((f32)col * 3.517647f - 10.552941f);
            mathutil_mtxA_from_translate(&pos);
            mathutil_mtxA_rotate_x(CDISP_MAP_TILT(pos.z));
            if (g_customize_fzcar_machine == machine && owned != 1) {
                mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
                mathutil_mtxA_scale_s(1.3f);
            } else {
                mathutil_mtxA_rotate_y(0x6000);
            }
            mathutil_mtxA_scale_s(0.6f);
            mathutil_mtxA_to_mtx(mtx);
            mathutil_mtxA_from_mtxB_mult_mtx(mtx);
            gxutil_load_mtxa();
            /* port: the console tests the address of the model (g_customize_models + machine) for NULL */
            if (g_customize_models == NULL) {
                return 0;
            }
            model = &g_customize_models[machine];
            if (owned == 1) {
                objput_set_color_mul(0.627451f, 0.627451f, 0.627451f, 0.7529412f);
            }
            car_model_draw(model, 1, model, 0, 4, 1.0f);
            objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        }
    }
    return 0;
}

/* The machine view of the F-Zero machine choice (CarViewDrawFunc, CD_FZCarSelDisp; arg as cdisp_car_shop_view_draw):
 * the machine map rows shown (one more above and below while the map scrolls), the machine under the cursor turning
 * and larger. */
/* @orig customize 0x00020748 */
s32 cdisp_fzcar_view_draw(void* arg) {
    Vec center = *(const Vec*)arg;
    Vec pos;
    Mtx mtx;
    MachineMapCell* row_cells;
    MachineMapCell* cell;
    SelMachineModel* model;
    f32 z_offset;
    s16 machine;
    s16 first_row;
    s16 last_row;
    s16 row;
    s16 col;

    mem_set_fast(&s_view_camera.eye, 0, sizeof(Vec));
    mem_set_fast(&s_view_camera.at, 0, sizeof(Vec));
    s_view_camera.at.y = center.y;
    mathutil_mtxA_from_lookat_roll(&s_view_camera.eye, &s_view_camera.at, 0);
    mathutil_mtxA_to_mtxB();
    cdisp_load_light();

    row_cells = g_customize_machine_map[0];
    for (row = 0; row < CUSTOMIZE_MAP_ROWS; row++, row_cells += CUSTOMIZE_MAP_COLS) {
        cell = row_cells;
        z_offset = (f32)row * 3.6f - 9.0f;
        for (col = 0; col < CUSTOMIZE_MAP_COLS; col++, cell++) {
            machine = cell->machine;
            if (machine == -1) {
                continue;
            }
            if (cell->flags & MACHINE_MAP_HIDDEN) {
                continue;
            }
            if (cell->flags & MACHINE_MAP_LOCKED) {
                continue;
            }
            customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_MAP_VISIBLE_ROWS);
            if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
                (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL)) {
                if (row < first_row - 1 || row > last_row + 1) {
                    continue;
                }
            } else if (row < first_row || row > last_row) {
                continue;
            }
            mem_copy_fast(&pos, &center, sizeof(Vec));
            pos.z = pos.z + z_offset;
            pos.x = pos.x + ((f32)col * 3.517647f - 10.552941f);
            mathutil_mtxA_from_translate(&pos);
            mathutil_mtxA_rotate_x(CDISP_MAP_TILT(pos.z));
            if (g_customize_fzcar_machine == machine) {
                mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
                mathutil_mtxA_scale_s(1.3f);
            } else {
                mathutil_mtxA_rotate_y(0x6000);
            }
            mathutil_mtxA_scale_s(0.6f);
            mathutil_mtxA_to_mtx(mtx);
            mathutil_mtxA_from_mtxB_mult_mtx(mtx);
            gxutil_load_mtxa();
            /* port: the console tests the address of the model (g_customize_models + machine) for NULL */
            if (g_customize_models == NULL) {
                return 0;
            }
            model = &g_customize_models[machine];
            car_model_draw(model, 1, model, 0, 4, 1.0f);
        }
    }
    return 0;
}

/* The machine view of the garage (CarViewDrawFunc, CD_SaveNoSel; arg: the garage slot under the cursor, s16): the four
 * slots on a turntable of radius 5.2 around the camera's focus, each on its own turning floor - the slot under the
 * cursor in front (or the angle of the running turn of the garage). An empty slot shows the bobbing "empty" model
 * (model 1 of "init/custom"), a machine built from parts its part models (fading in), a stock machine its model; both
 * with their emblems. */
/* @orig customize 0x00020B3C */
s32 cdisp_garage_view_draw(void* arg) {
    const s16* cursor = (const s16*)arg;
    s16 slot_turn[CUSTOMIZE_MACHINE_NUM] = {0, 3, 2, 1};   /* the place of each slot, in quarter turns */
    s16 cursor_turn[CUSTOMIZE_MACHINE_NUM] = {0, 1, 2, 3}; /* the turn that brings a slot to the front */
    Vec eye = {0.0f, 5.0f, -15.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    Vec pos;
    Mtx saved;
    CustomMachine* machine = &g_customize_garage.machines[0];
    SelMachineDisp* disp = &g_customize_garage_disps[0];
    SelCustomView* view = &g_customize_emblem_views[0];
    SelMachineModel* model = &g_customize_garage_models[0];
    SelMachineModel* emblem_model;
    const s16* turn = slot_turn;
    f32 angle;
    s16 base;
    s16 deg;
    s16 i;

    cdisp_view_begin(&eye, &at);
    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++, machine++, view++, model++, turn++, disp++) {
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_TURN)) {
            base = g_customize_work.trans.pos;
        } else {
            base = cursor_turn[*cursor] * 90;
        }
        deg = (s16)(base + *turn * 90) % 360;
        pos.y = 0.0f;
        angle = CDISP_DEG_TO_S16 * (f32)deg;
        pos.x = -5.211765f * mathutil_sin((s16)(s32)angle);
        pos.z = -5.211765f * mathutil_sin((s16)((s32)angle + 0x4000));

        /* the floor of the slot */
        mathutil_mtxA_from_mtxB();
        pos.y = pos.y - 0.5f;
        mathutil_mtxA_translate(&pos);
        mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE_BACK(g_frame_counter));
        cdisp_draw_floor();

        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_translate(&pos);
        if (!(machine->flags & CUSTOM_MACHINE_FLAG_VALID)) {
            /* empty: the "empty" model, pulsing and bobbing */
            mathutil_mtxA_rotate_y((s16)0x82D8);
            mathutil_mtxA_scale_s(1.0f + 0.05f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 4u)));
            mathutil_mtxA_scale_s(0.5f);
            mathutil_mtxA_translate_xyz(0.0f, 0.2f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 4u)), 0.0f);
            gxutil_load_mtxa();
            objput_draw_model_sorted(g_game_extra_gma[GAME_EXTRA_GMA_CUSTOM]->models[1].model);
        } else if (machine->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            /* built from parts */
            machine_color_set_custom(machine);
            mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
            mathutil_mtxA_to_mtx(saved);
            objput_set_alpha((f32)g_customize_garage_state.frames / 10.0f);
            sel_machine_disp_draw(disp, (s16)g_customize_color_variant, 1.0f);
            if (machine->emblem_count != 0 && machine->emblem_count <= 4) {
                emblem_model = view->model;
                if (emblem_model != NULL && emblem_model->emblem_set != NULL) {
                    emblem_model->custom = disp;
                    emblem_model->flags |= SEL_MACHINE_MODEL_FLAG_PARTS;
                    mathutil_mtxA_from_mtx(saved);
                    emblem_draw_view(view);
                    emblem_model->flags &= ~SEL_MACHINE_MODEL_FLAG_PARTS;
                    emblem_model->custom = NULL;
                }
            }
        } else {
            /* a stock machine */
            mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
            car_model_draw(model, 1, model, 0, 4, 1.0f);
            if (machine->emblem_count != 0 && machine->emblem_count <= 4) {
                if (view->model != NULL && view->model->emblem_set != NULL) {
                    emblem_draw_view(view);
                }
            }
        }
    }
    return 0;
}

/* The pulse of the scroll arrows while the list scrolls (CUSTOMIZE_TRANS_LIST_SCROLL): half a sine wave over the
 * scroll, fading the arrow and growing it. */
static inline void cdisp_arrow_pulse(FontSprite* sprite) {
    f32 s = mathutil_sin((s16)(s32)(CDISP_DEG_TO_S16 *
                                    (180.0f * ((f32)g_customize_work.trans.pos / (f32)g_customize_work.trans.end))));
    f32 grow = 1.0f + 0.5f * s;

    sprite->alpha = 1.0f - 0.5f * s;
    sprite->scale_x = sprite->scale_x * grow;
    sprite->scale_y = sprite->scale_y * grow;
}

/* A sprite clipped to the list window (cdisp_vtx_scissor_list). */
#define CDISP_SPRITE_CLIP(sprite)                                                                                      \
    do {                                                                                                               \
        (sprite).vertex_func = cdisp_vtx_scissor_list;                                                                 \
    } while (0)

/* The text ids of the kinds of part (SelPartInfo.kind). */
#define CDISP_TEXT_KIND_BODY 26
#define CDISP_TEXT_KIND_COCKPIT 28
#define CDISP_TEXT_KIND_BOOSTER 30

/* The list of the parts shop (cdisp_parts_shop_draw; window at x, y, depth z): the column titles (with the kind of the
 * part under the cursor), the scroll arrows and the parts for sale, 20 pixels apart: a "new" mark, the kind, the name,
 * the weight, the grade and the price in tickets ("sold" once unlocked). The rows near the visible ones are drawn,
 * clipped to the list (s_list_scissor). */
/* @orig customize 0x00021300 */
void cdisp_parts_shop_list(s16 x, s16 y, s16 z) {
    char text[0x3C];
    FontSprite sprite;
    GXColor cyan = {0x00, 0xFF, 0xFF, 0x00};
    GXColor green = {0x00, 0xFF, 0x00, 0x00};
    GXColor yellow = {0xFF, 0xFF, 0x00, 0x00};
    SelPartInfo* info;
    s16 language = g_customize_work.language;
    f32 xfb_scale;
    f32 scroll;
    f32 row_y;
    s16 first_row;
    s16 last_row;
    s16 part;
    s16 kind;
    s16 grade;
    s16 price;
    s16 weight;
    s16 is_new;
    s16 unlocked;
    s16 tens;
    s16 ones;
    s32 offset;
    s16 i;

    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    s_list_scissor.left = 30;
    s_list_scissor.width = 640;
    s_list_scissor.top = (s32)(266.0f * xfb_scale);
    s_list_scissor.height = (s32)(120.0f * xfb_scale);
    customize_get_visible_rows(&first_row, &last_row, 6);

    /* the window */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x21);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, 547.0f, 173.0f, 7.0f, 7.0f, 23.0f, 7.0f);

    /* the scroll arrows */
    if (first_row > 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x17);
        sprite.x = 223.0f;
        sprite.y = 257.0f;
        sprite.z = 10.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.color = cyan;
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_LIST_SCROLL) && g_customize_work.trans.end < 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    if (last_row < g_customize_shop_part_count - 1) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x17);
        sprite.x = 223.0f;
        sprite.y = 395.0f;
        sprite.z = 10.0f;
        sprite.flags =
            SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.color = cyan;
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_LIST_SCROLL) && g_customize_work.trans.end > 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    scroll = 20.0f * (f32)g_customize_edit.map_scroll;

    /* the column titles */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos(x - 137, y - 82);
    font_print_set_z(10.0f);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green);
    font_printf(cdisp_get_text(22, language));

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos(x + 41, y - 82);
    font_print_set_z(10.0f);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green);
    font_printf(cdisp_get_text(32, language));

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    switch (g_customize_work.language) {
        case 0:
            font_print_set_pos(x + 92, y - 82);
            break;
        default:
            font_print_set_pos(x + 98, y - 82);
            break;
    }
    font_print_set_z(10.0f);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green);
    font_printf("%s", cdisp_get_text(33, language));
    switch (g_customize_shop_parts[g_customize_edit.cursor].kind) {
        case CDISP_PART_BODY:
            font_printf("(%s)", cdisp_get_text(CDISP_TEXT_KIND_BODY, 0));
            break;
        case CDISP_PART_COCKPIT:
            font_printf("(%s)", cdisp_get_text(CDISP_TEXT_KIND_COCKPIT, 0));
            break;
        case CDISP_PART_BOOSTER:
            font_printf("(%s)", cdisp_get_text(CDISP_TEXT_KIND_BOOSTER, 0));
            break;
    }

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    switch (g_customize_work.language) {
        case 0:
            font_print_set_pos(x + 227, y - 82);
            break;
        default:
            font_print_set_pos(x + 207, y - 82);
            break;
    }
    font_print_set_z(10.0f);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green);
    font_printf(cdisp_get_text(34, language));

    /* the parts */
    info = g_customize_shop_parts;
    for (i = 0, offset = 0; i < g_customize_shop_part_count; i++, info++, offset += 20) {
        weight = (s32)info->weight;
        part = info->id;
        kind = info->kind;
        grade = info->grade_class;
        price = info->price;
        is_new = progress_is_part_new(part);
        unlocked = progress_is_part_unlocked(part);
        if (i < first_row - 2 || i > last_row + 2) {
            continue;
        }

        /* the bar under the cursor */
        if (i == g_customize_edit.cursor) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1E);
            sprite.x = x - 271;
            sprite.y = scroll + (f32)(y - 51 + offset);
            sprite.z = 12.0f;
            sprite.scale_x = sprite.scale_x * 67.75f;
            sprite.scale_y = sprite.scale_y * 2.5f;
            sprite.color.r = CDISP_PULSE(40.0f);
            sprite.color.g = CDISP_PULSE(80.0f);
            sprite.color.b = CDISP_PULSE(80.0f);
            sprite.alpha = 0.35f + 0.15f * CDISP_PULSE_SIN();
            sprite_put(&sprite);
        }

        /* "new" */
        if (is_new != 0) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0B);
            sprite.y = scroll + (f32)(y - 45 + offset);
            sprite.x = x - 269;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite_put(&sprite);
        }

        /* the kind of part, on its tag */
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_set_scale(0.5f, 0.5f);
        row_y = scroll + (f32)(y - 40 + offset);
        font_print_set_pos(x - 202, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        sprite = g_font_sprite_default;
        switch (kind) {
            case CDISP_PART_BODY:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x16);
                font_printf(cdisp_get_text(CDISP_TEXT_KIND_BODY, language));
                break;
            case CDISP_PART_COCKPIT:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x14);
                font_printf(cdisp_get_text(CDISP_TEXT_KIND_COCKPIT, language));
                break;
            case CDISP_PART_BOOSTER:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x13);
                font_printf(cdisp_get_text(CDISP_TEXT_KIND_BOOSTER, language));
                break;
        }
        sprite.x = x - 202;
        sprite.y = row_y;
        sprite.z = 11.0f;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_CLIP(sprite);
        sprite_put_frame(&sprite, 80.0f, 16.0f, 6.0f, 6.0f);

        /* the name */
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        row_y = scroll + (f32)(y - 47 + offset);
        font_print_set_pos(x - 153, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_printf("%s", sel_get_part_name_first(part, text, language));

        /* the weight */
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_pos(x + 19, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_printf("%4dkg", weight);

        /* the grade */
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_pos(x + 105, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_print_set_color(yellow);
        font_printf("%s", sel_get_grade_name(grade, text, language));

        if (unlocked != 0) {
            /* "sold" */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0F);
            sprite.y = scroll + (f32)(y - 39 + offset);
            sprite.x = x + 233;
            sprite.z = 10.0f;
            sprite.flags =
                SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            CDISP_SPRITE_CLIP(sprite);
            sprite_put(&sprite);
        } else {
            /* the price: a ticket and two digits (0..99) */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x02);
            row_y = scroll + (f32)(y - 48 + offset);
            sprite.y = row_y;
            sprite.x = x + 204;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite.scale_y = 0.8f;
            sprite.scale_x = 0.8f;
            sprite_put(&sprite);

            price = price < 0 ? 0 : (price > 99 ? 99 : price);
            tens = (price / 10) % 10;
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1F);
            sprite.y = row_y;
            sprite.x = x + 236;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite_grid_set(0, 0, 12, 16, 10, 9);
            sprite_set_grid_cell(&sprite, sprite.id, tens % 10, tens / 10);
            sprite_put(&sprite);

            ones = price % 10;
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1F);
            sprite.y = row_y;
            sprite.x = x + 248;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite_grid_set(0, 0, 12, 16, 10, 9);
            sprite_set_grid_cell(&sprite, sprite.id, ones % 10, ones / 10);
            sprite_put(&sprite);
        }
    }
}

/* The list of the item shop (CD_ItemShopDisp; window at x, y, depth z): the column titles, the scroll arrows and the
 * items for sale, 20 pixels apart: a "new" mark, the type on its tag, the name and the price in tickets ("sold" once
 * unlocked). The rows near the visible ones are drawn, clipped to the list (s_list_scissor). */
/* @orig customize 0x000225F8 */
void cdisp_item_shop_list(s16 x, s16 y, s16 z) {
    char text[0x3C];
    FontSprite sprite;
    GXColor cyan = {0x00, 0xFF, 0xFF, 0x00};
    GXColor green = {0x00, 0xFF, 0x00, 0x00};
    ShopItem* item;
    s16 language = g_customize_work.language;
    f32 xfb_scale;
    f32 scroll;
    f32 row_y;
    s16 first_row;
    s16 last_row;
    s16 id;
    s16 type;
    s16 price;
    s16 is_new;
    s16 unlocked;
    s16 tens;
    s16 ones;
    s32 offset;
    s16 i;

    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    s_list_scissor.left = 30;
    s_list_scissor.width = 640;
    s_list_scissor.top = (s32)(286.0f * xfb_scale);
    s_list_scissor.height = (s32)(100.0f * xfb_scale);
    customize_get_visible_rows(&first_row, &last_row, 5);

    /* the window */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x21);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, 547.0f, 153.0f, 7.0f, 7.0f, 23.0f, 7.0f);

    /* the scroll arrows */
    if (first_row > 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x17);
        sprite.x = 223.0f;
        sprite.y = 277.0f;
        sprite.z = 10.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.color = cyan;
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_LIST_SCROLL) && g_customize_work.trans.end < 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    if (last_row < g_customize_shop_item_count - 1) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x17);
        sprite.x = 223.0f;
        sprite.y = 395.0f;
        sprite.z = 10.0f;
        sprite.flags =
            SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.color = cyan;
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_LIST_SCROLL) && g_customize_work.trans.end > 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    scroll = 20.0f * (f32)g_customize_edit.map_scroll;

    /* the column titles */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos(x - 153, y - 72);
    font_print_set_z(10.0f);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green);
    font_printf(cdisp_get_text(21, language));

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos(x + 204, y - 72);
    font_print_set_z(10.0f);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green);
    font_printf(cdisp_get_text(34, language));

    /* the items */
    item = g_customize_shop_items;
    for (i = 0, offset = 0; i < g_customize_shop_item_count; i++, item++, offset += 20) {
        id = item->id;
        type = item->type;
        price = item->price;
        is_new = shop_item_is_new(id);
        unlocked = shop_item_is_unlocked(id);
        if (i < first_row - 2 || i > last_row + 2) {
            continue;
        }

        /* the bar under the cursor */
        if (i == g_customize_edit.cursor) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1E);
            sprite.x = x - 271;
            sprite.y = scroll + (f32)(y - 40 + offset);
            sprite.z = 12.0f;
            sprite.scale_x = sprite.scale_x * 67.75f;
            sprite.scale_y = sprite.scale_y * 2.5f;
            sprite.color.r = CDISP_PULSE(40.0f);
            sprite.color.g = CDISP_PULSE(80.0f);
            sprite.color.b = CDISP_PULSE(80.0f);
            sprite.alpha = 0.35f + 0.15f * CDISP_PULSE_SIN();
            sprite.alpha = 0.5f; /* (sic: replaces the pulsing opacity) */
            sprite_put(&sprite);
        }

        /* "new" */
        if (is_new != 0) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0B);
            sprite.y = scroll + (f32)(y - 35 + offset);
            sprite.x = x - 269;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite_put(&sprite);
        }

        /* the type of item, on its tag */
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_set_scale(0.5f, 0.5f);
        row_y = scroll + (f32)(y - 30 + offset);
        font_print_set_pos(x - 202, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        sprite = g_font_sprite_default;
        switch (type) {
            case SHOP_ITEM_STORY:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x15);
                break;
            case SHOP_ITEM_COURSE:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x13);
                break;
            case SHOP_ITEM_GHOST:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x12);
                break;
            case SHOP_ITEM_SOUND:
                sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x14);
                break;
        }
        /* port: the console prints the result of the strcpy that ends shop_item_get_type_name (text) */
        shop_item_get_type_name(type, language, text);
        font_printf(text);
        sprite.y = row_y;
        sprite.z = 11.0f;
        sprite.x = x - 202;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_CLIP(sprite);
        sprite_put_frame(&sprite, 80.0f, 16.0f, 6.0f, 6.0f);

        /* the name */
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_pos(x - 153, scroll + (f32)(y - 37 + offset));
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_printf(shop_item_get_name(id, language, text));

        if (unlocked != 0) {
            /* "sold" */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0F);
            sprite.z = 10.0f;
            sprite.y = scroll + (f32)(y - 29 + offset);
            sprite.x = x + 233;
            sprite.flags =
                SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            CDISP_SPRITE_CLIP(sprite);
            sprite_put(&sprite);
        } else {
            /* the price: a ticket and two digits (0..99) */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x02);
            row_y = scroll + (f32)(y - 38 + offset);
            sprite.y = row_y;
            sprite.x = x + 204;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite.scale_y = 0.8f;
            sprite.scale_x = 0.8f;
            sprite_put(&sprite);

            price = price < 0 ? 0 : (price > 99 ? 99 : price);
            tens = (price / 10) % 10;
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1F);
            sprite.y = row_y;
            sprite.x = x + 236;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite_grid_set(0, 0, 12, 16, 10, 9);
            sprite_set_grid_cell(&sprite, sprite.id, tens % 10, tens / 10);
            sprite_put(&sprite);

            ones = price % 10;
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1F);
            sprite.y = row_y;
            sprite.x = x + 248;
            sprite.z = 10.0f;
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
            CDISP_SPRITE_CLIP(sprite);
            sprite_grid_set(0, 0, 12, 16, 10, 9);
            sprite_set_grid_cell(&sprite, sprite.id, ones % 10, ones / 10);
            sprite_put(&sprite);
        }
    }
}

/* CD_PartsShopDisp (EventFunc of SMD_CUST_SHOP_MENU, the parts shop): the background, the part under the cursor in
 * g_customize_views[0], the tickets, the scroll bar and the list of the parts for sale, the frame, the help bar and
 * the title. */
/* @orig customize 0x00023524 */
void cdisp_parts_shop_draw(void* arg) {
    CarView* view = &g_customize_views[0];
    s16 first_row;
    s16 last_row;
    f32 bar;
    f32 size;
    FontSprite sprite;

    (void)arg;
    sel_disp_bg(1);
    view->copy_clear = 0;
    view->clear_far = 0;
    view->vp_left = 0.0f;
    view->vp_top = -71.0f;
    view->vp_width = view->sc_width;
    view->vp_height = view->sc_height;
    view->aspect = prog_get_aspect();
    car_view_render_no_copy(view, cdisp_parts_shop_view_draw, NULL);
    cdisp_draw_tickets(552, 25, 5, 15, g_game_progress.tickets);

    /* the scroll bar: 6 of the g_customize_shop_part_count rows are shown */
    size = 6.0f / (f32)g_customize_shop_part_count;
    bar = CDISP_CLAMP01(size);
    customize_get_visible_rows(&first_row, &last_row, 6);
    cdisp_draw_scroll_bar(594, 230, 10, 16.0f, 172.0f,
                          ((f32)(first_row + last_row) * 0.5f) / ((f32)g_customize_shop_part_count - 1.0f), bar);
    cdisp_parts_shop_list(303, 316, 200);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x10);
    sprite.x = 63.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);
}

/* A vertical scroll bar: its frame (width x height, centred on x, top at y, at depth z) and the thumb, whose length is
 * `size` (0..1) of the track and whose centre is at `pos` (0..1) along it (kept inside the track). */
/* @orig customize 0x00023724 */
void cdisp_draw_scroll_bar(s16 x, s16 y, s16 z, f32 width, f32 height, f32 pos, f32 size) {
    f32 track_end = height - 4.0f;
    f32 track = track_end - 24.0f;
    f32 thumb;
    f32 center;
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x21);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, width, height, 7.0f, 7.0f, 23.0f, 7.0f);

    thumb = track * CDISP_CLAMP01(size);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x02);
    sprite.x = x;
    if (24.0f + track * CDISP_CLAMP01(pos) < 24.0f + thumb * 0.5f) {
        center = 24.0f + thumb * 0.5f;
    } else if (24.0f + track * CDISP_CLAMP01(pos) > track_end - thumb * 0.5f) {
        center = track_end - thumb * 0.5f;
    } else {
        center = 24.0f + track * CDISP_CLAMP01(pos);
    }
    sprite.y = (f32)y + center;
    sprite.z = z - 1;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, 12.0f, thumb, 5.0f, 5.0f);
}

/* The four tabs of the machine customize / colour change: "body", "cockpit", "booster" and "pilot" (x, x + step, ...,
 * at y and depth z), each with the chosen part's name (the pilot's name); the tab of CustomizeEdit.part_kind is
 * highlighted with a pulsing frame. dim_pilot 1: the pilot tab at 0.2 opacity. */
/* @orig customize 0x00023A1C */
void cdisp_draw_part_tabs(s16 x, s16 y, s16 z, s16 step, s32 dim_pilot) {
    s16 titles[4] = {23, 24, 25, 31};
    char text[0x3C];
    FontSprite sprite;
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    GXColor yellow = {0xFF, 0xFF, 0x00, 0x00};
    s16 language = g_customize_work.language;
    s32 offset = 0; /* x of the tab: x + i * step */
    s16 i;

    for (i = 0; i < 4; i++, offset += step) {
        /* the tab */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x04);
        sprite.x = x + offset;
        sprite.y = y;
        sprite.z = z;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        if (dim_pilot == 1 && i == 3) {
            sprite.alpha = 0.2f;
        }
        sprite_put_frame(&sprite, 127.0f, 40.0f, 8.0f, 8.0f);

        /* the highlight */
        if (g_customize_edit.part_kind == i) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x13);
            sprite.x = x + offset;
            sprite.y = y;
            sprite.z = (f32)z - 0.1f;
            sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            sprite.alpha = 0.5f;
            if (dim_pilot == 1 && i == 3) {
                sprite.alpha = 0.2f;
            }
            sprite.color.r = CDISP_PULSE(40.0f);
            sprite.color.g = CDISP_PULSE(80.0f);
            sprite.color.b = CDISP_PULSE(80.0f);
            sprite_put_frame(&sprite, 127.0f, 40.0f, 7.0f, 7.0f);
        }

        /* the title of the tab (at the last sprite's place) */
        font_print_reset();
        font_print_set_align(FONT_ALIGN_CENTER);
        switch (language) {
            case 0:
                font_print_set_scale(0.45833334f, 0.5416667f);
                break;
            default:
                font_print_set_scale(0.5416667f, 0.5416667f);
                break;
        }
        font_print_set_gap(-2.0f, 0.0f);
        font_print_set_color(white);
        font_print_set_pos(sprite.x, sprite.y - 15.0f);
        font_print_set_z(sprite.z - 1.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        if (dim_pilot == 1 && i == 3) {
            font_print_set_alpha(0.2f);
        }
        if (language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_space_scale(0.5f);
        }
        font_printf(cdisp_get_text(titles[i], language));

        /* the name of the part */
        font_print_reset();
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.41666666f, 0.5f);
        font_print_set_color(yellow);
        font_print_set_pos(sprite.x, (5.0f + sprite.y) - 1.0f);
        font_print_set_z(sprite.z - 1.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        if (dim_pilot == 1 && i == 3) {
            font_print_set_alpha(0.2f);
        }
        if (language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_space_scale(0.5f);
        }
        if (i == 3) {
            if (language == CUSTOMIZE_LANG_JAPANESE) {
                font_printf("%s\n", g_pilot_names_jp[sel_machine_get_model(g_customize_edit.pilot)]);
            } else {
                font_printf("%s\n", g_pilot_names[sel_machine_get_model(g_customize_edit.pilot)]);
            }
        } else {
            font_printf("%s", sel_get_part_name_first(g_customize_part_infos[g_customize_edit.parts[i].part_id].id,
                                                      text, language));
        }
    }
}

/* Sprite vertex functions (FontSpriteVertexFunc) that clip the sprite to a scissor box: the scrolled lists ... */
/* @orig customize 0x0002406C */
void cdisp_vtx_scissor_list(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    gxutil_set_scissor(s_list_scissor.left, s_list_scissor.top, s_list_scissor.width, s_list_scissor.height);
}

/* ... the garage ... */
/* @orig customize 0x000240A4 */
void cdisp_vtx_scissor_garage(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    gxutil_set_scissor(s_garage_scissor.left, s_garage_scissor.top, s_garage_scissor.width, s_garage_scissor.height);
}

/* ... and the outlined text of the scrolled lists (sprite_vtx_outline). */
/* @orig customize 0x000240DC */
void cdisp_vtx_outline_list(FontSprite* sprite, FontVertex* vertices) {
    gxutil_set_scissor(s_list_scissor.left, s_list_scissor.top, s_list_scissor.width, s_list_scissor.height);
    sprite_vtx_outline(sprite, vertices);
}

/* The part list of the machine customize (CD_PartsSelDisp; window at x, y, depth z): the kind of part and the column
 * titles, the scroll arrows and, clipped to the window (s_list_scissor), each part of the kind with its weight and
 * grade; the machine's part is highlighted with a pulsing bar. */
/* @orig customize 0x00024138 */
void cdisp_parts_sel_list(s16 x, s16 y, s16 z) {
    char text[0x3C];
    FontSprite sprite;
    GXColor green = {0x19, 0xFF, 0x19, 0x00};
    GXColor cyan = {0x00, 0xFF, 0xFF, 0x00};
    GXColor yellow = {0xFF, 0xFF, 0x00, 0x00};
    s16 language = g_customize_work.language;
    f32 xfb_scale;
    f32 scroll;
    f32 row_y;
    s16 first_row;
    s16 last_row;
    s16 kind;
    s16 part;
    s16 weight;
    s16 grade;
    s32 bar_y;
    s32 text_y;
    s16 i;

    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    s_list_scissor.left = 38;
    s_list_scissor.width = 260;
    s_list_scissor.top = (s32)(161.0f * xfb_scale);
    s_list_scissor.height = (s32)(127.0f * xfb_scale);

    /* the window */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x21);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, 278.0f, 184.0f, 7.0f, 7.0f, 23.0f, 7.0f);

    /* the kind of part and the column titles (the original tests kind 4, which never occurs: always drawn) */
    if (g_customize_edit.part_kind != 4) {
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.45833334f, 0.45833334f);
        font_print_set_pos(47.0f, 127.0f);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_color(green);
        font_printf("%s", sel_get_part_kind_name(g_customize_edit.part_kind, text, language));

        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.45833334f, 0.45833334f);
        switch (g_customize_work.language) {
            case 0:
                font_print_set_pos(197.0f, 127.0f);
                break;
            default:
                font_print_set_pos(216.0f, 127.0f);
                break;
        }
        font_print_set_z(10.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_color(green);
        font_printf(cdisp_get_text(32, language));

        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.45833334f, 0.45833334f);
        switch (g_customize_work.language) {
            case 0:
                font_print_set_pos(250.0f, 127.0f);
                break;
            default:
                font_print_set_pos(269.0f, 127.0f);
                break;
        }
        font_print_set_z(10.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_color(green);
        font_printf(cdisp_get_text(33, language));
    }

    /* the scroll arrows */
    customize_get_visible_rows(&first_row, &last_row, 6);
    if (first_row > 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0D);
        sprite.x = 181.0f;
        sprite.y = 152.0f;
        sprite.z = 10.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.color = cyan;
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_LIST_SCROLL) && g_customize_work.trans.end < 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    if (last_row < g_customize_edit.part_lists[g_customize_edit.part_kind].count - 1) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0D);
        sprite.x = 181.0f;
        sprite.y = 297.0f;
        sprite.z = 10.0f;
        sprite.flags =
            SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.color = cyan;
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_LIST_SCROLL) && g_customize_work.trans.end > 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }

    /* the parts, 23 pixels apart, scrolled by map_scroll rows */
    scroll = 23.0f * (f32)g_customize_edit.map_scroll;
    bar_y = y - 57;
    text_y = 161;
    for (i = 0; i < g_customize_edit.part_lists[g_customize_edit.part_kind].count; i++, bar_y += 23, text_y += 23) {
        kind = g_customize_edit.part_kind;
        part = g_customize_edit.part_lists[kind].ids[i];
        weight = (s32)g_customize_part_infos[part].weight;
        grade = g_customize_part_infos[part].grade_class;
        if (part == g_customize_edit.parts[kind].part_id) {
            /* the bar of the machine's part */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1E);
            sprite.x = x - 137;
            sprite.y = scroll + (f32)bar_y;
            sprite.z = 11.0f;
            sprite.scale_x = sprite.scale_x * 34.25f;
            sprite.scale_y = sprite.scale_y * 2.5f;
            sprite.color.r = CDISP_PULSE(40.0f);
            sprite.color.g = CDISP_PULSE(80.0f);
            sprite.color.b = CDISP_PULSE(80.0f);
            sprite.alpha = 0.35f + 0.15f * CDISP_PULSE_SIN();
            sprite_put(&sprite);
        }
        row_y = scroll + (f32)text_y;

        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.45833334f, 0.45833334f);
        font_print_set_pos(38.0f, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_printf("%s", sel_get_part_name_first(part, text, language));

        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.45833334f, 0.45833334f);
        font_print_set_pos(198.0f, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_printf("%4dkg\n", weight);

        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.45833334f, 0.45833334f);
        font_print_set_pos(276.0f, row_y);
        font_print_set_z(10.0f);
        font_print_set_vertex_func(cdisp_vtx_outline_list);
        font_print_set_vertex_param(1.0f);
        font_print_set_color(yellow);
        font_printf("%s", sel_get_grade_name(grade, text, language));
    }
}

/* The pilot card of the machine customize's pilot choice (centred on x, y at depth z; `scale` the size of the card,
 * `face_scale` that of the face): the frame (one quarter mirrored four times around x, y), the pilot's face, the
 * pilot's number (machine 30 is number 00, the machines before it are numbered from 01) and the pilot's name squeezed
 * to 70 pixels (not while the memory card save shows the scene). Everything is clipped to the list window
 * (cdisp_vtx_scissor_list). */
/* @orig customize 0x00024BC0 */
void cdisp_pilot_card(s16 machine, s16 x, s16 y, s16 z, f32 alpha, f32 scale, f32 face_scale) {
    /* the faces of the pilots (one sprite category each), by model (sel_machine_get_model) */
    u32 face_ids[BITMAP_CHA_NUM] = {
        BITMAP_ID(0x65, 0), BITMAP_ID(0x6D, 0), BITMAP_ID(0x80, 0), BITMAP_ID(0x58, 0), BITMAP_ID(0x69, 0),
        BITMAP_ID(0x75, 0), BITMAP_ID(0x64, 0), BITMAP_ID(0x74, 0), BITMAP_ID(0x63, 0), BITMAP_ID(0x6C, 0),
        BITMAP_ID(0x5A, 0), BITMAP_ID(0x6E, 0), BITMAP_ID(0x82, 0), BITMAP_ID(0x6B, 0), BITMAP_ID(0x79, 0),
        BITMAP_ID(0x68, 0), BITMAP_ID(0x6A, 0), BITMAP_ID(0x59, 0), BITMAP_ID(0x6F, 0), BITMAP_ID(0x57, 0),
        BITMAP_ID(0x72, 0), BITMAP_ID(0x7E, 0), BITMAP_ID(0x73, 0), BITMAP_ID(0x71, 0), BITMAP_ID(0x5B, 0),
        BITMAP_ID(0x81, 0), BITMAP_ID(0x62, 0), BITMAP_ID(0x7A, 0), BITMAP_ID(0x5D, 0), BITMAP_ID(0x7C, 0),
        BITMAP_ID(0x5C, 0), BITMAP_ID(0x61, 0), BITMAP_ID(0x60, 0), BITMAP_ID(0x5E, 0), BITMAP_ID(0x7F, 0),
        BITMAP_ID(0x5F, 0), BITMAP_ID(0x77, 0), BITMAP_ID(0x70, 0), BITMAP_ID(0x76, 0), BITMAP_ID(0x78, 0),
        BITMAP_ID(0x7D, 0), BITMAP_ID(0x67, 0), BITMAP_ID(0x7B, 0), BITMAP_ID(0x66, 0),
    };
    char name[0x3C];
    GXColor cyan = {0x00, 0xFF, 0xFF, 0x00};
    FontSprite sprite;
    s16 number;
    s16 digit;
    s16 i;
    f32 digit_y;

    /* the frame */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x19);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_END | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = sprite.scale_x * scale;
    sprite.scale_y = sprite.scale_y * scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x19);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_U | 1u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = sprite.scale_x * scale;
    sprite.scale_y = sprite.scale_y * scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x19);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_END | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = sprite.scale_x * scale;
    sprite.scale_y = sprite.scale_y * scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x19);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.alpha = alpha;
    sprite.flags =
        SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = sprite.scale_x * scale;
    sprite.scale_y = sprite.scale_y * scale;
    sprite_put(&sprite);

    /* the face */
    sprite = g_font_sprite_default;
    sprite.scale_x = sprite.scale_x * 0.75f;
    sprite.scale_y = sprite.scale_y * 0.75f;
    sprite.id = face_ids[sel_machine_get_model(machine)];
    sprite.x = x;
    sprite.y = y;
    sprite.z = z - 1;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.scale_x = sprite.scale_x * face_scale;
    sprite.scale_y = sprite.scale_y * face_scale;
    sprite_put(&sprite);

    /* the number: tens ... */
    if (machine == 30) {
        number = 0;
    } else {
        number = machine + 1;
        if (machine > 30) {
            number = machine;
        }
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1A);
    sprite.x = (f32)x - 37.0f * scale;
    digit_y = (f32)y - 74.0f * scale;
    sprite.y = digit_y;
    sprite.z = z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = sprite.scale_x * scale;
    sprite.scale_y = sprite.scale_y * scale;
    sprite_grid_set(0, 0, 12, 16, 10, 1);
    digit = number / 10;
    sprite_set_grid_cell(&sprite, sprite.id, digit % 10, digit / 10);
    sprite_put(&sprite);

    /* ... and ones */
    if (machine == 30) {
        number = 0;
    } else {
        number = machine + 1;
        if (machine > 30) {
            number = machine;
        }
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1A);
    sprite.x = (f32)x - 26.0f * scale;
    sprite.y = digit_y;
    sprite.z = z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.vertex_func = cdisp_vtx_scissor_list;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = sprite.scale_x * scale;
    sprite.scale_y = sprite.scale_y * scale;
    sprite_grid_set(0, 0, 12, 16, 10, 1);
    digit = number % 10;
    sprite_set_grid_cell(&sprite, sprite.id, digit % 10, digit / 10);
    sprite_put(&sprite);

    /* the name, the characters the name font lacks replaced by its own glyphs */
    if (g_game_submode == SMD_CUST_MEMCARD_SAVE) {
        return;
    }
    font_print_reset();
    font_print_set_font(9);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_pos(x, (f32)y + 63.0f * scale);
    font_print_set_z(z);
    font_print_set_uppercase();
    font_print_set_alpha(alpha);
    font_print_set_color(cyan);
    font_print_set_vertex_func(cdisp_vtx_scissor_list);
    for (i = 0; (u32)i < strlen(g_pilot_names[sel_machine_get_model(machine)]); i++) {
        /* port: the original also compares the byte with 0x8145 (the Shift-JIS middle dot; replaced by '^') before
         * '-', which never matches a byte */
        if ((u8)g_pilot_names[sel_machine_get_model(machine)][i] == '&') {
            name[i] = '_';
        } else if ((u8)g_pilot_names[sel_machine_get_model(machine)][i] == '-') {
            name[i] = '\\';
        } else if ((u8)g_pilot_names[sel_machine_get_model(machine)][i] == '.') {
            name[i] = '[';
        } else {
            name[i] = g_pilot_names[sel_machine_get_model(machine)][i];
        }
    }
    name[i] = '\0';
    font_print_set_scale(70.0f / font_get_line_width(name) < 1.0f ? 70.0f / font_get_line_width(name) : 1.0f, 1.0f);
    font_printf("%s\n", name);
}

/* The pulse of the arrows of the pilot choice while the pilots turn (CUSTOMIZE_TRANS_PILOT_PREV / _NEXT): the up and
 * down arrows as cdisp_arrow_pulse, the left and right ones grow less. */
static inline void cdisp_arrow_pulse_side(FontSprite* sprite) {
    f32 s = mathutil_sin(
        (s16)(s32)(CDISP_DEG_TO_S16 * (180.0f * ((f32)g_customize_work.trans.pos / (f32)g_customize_work.trans.end))));
    f32 grow = 1.0f + 0.3f * s;

    sprite->alpha = 1.0f - 0.5f * s;
    sprite->scale_x = sprite->scale_x * grow;
    sprite->scale_y = sprite->scale_y * grow;
}

/* The pilot choice is entering / leaving, or the pilots turn (CUSTOMIZE_TRANS_PILOT_* of the running transition). */
#define CDISP_PILOT_TRANS(flag) \
    ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) && (g_customize_work.trans.flags & (flag)))
/* The progress of the running transition (0..1). */
#define CDISP_TRANS_T() ((f32)g_customize_work.trans.pos / (f32)g_customize_work.trans.end)

/* CD_PartsSelDisp (EventFunc of SMD_CUST_PARTS_CUST, the machine customize): for a kind of part, the background, the
 * machine in g_customize_views[0], the part list with its scroll bar and the title "Select Parts"; for the pilot
 * (CUSTOMIZE_PART_KIND_PILOT), the pilot cards in a row (the chosen pilot in the middle, one or - with 5 or more
 * unlocked pilots - three on each side; they slide while the pilots turn and fade while the choice opens / closes),
 * the arrows and the title "Select a Pilot". Then the frame, the help bar (with "save" once the machine changed), the
 * part tabs and the machine information. */
/* @orig customize 0x000255DC */
void cdisp_parts_sel_draw(void* arg) {
    CarView* view = &g_customize_views[0];
    CustomizePartList* list;
    FontSprite sprite;
    s16 language = g_customize_work.language;
    s16 first_row;
    s16 last_row;
    s16 found;
    s16 offset;
    s16 center = 0; /* port: unset on the console if the pilot is not in g_customize_pilots */
    s16 index;
    s32 next;
    f32 bar;
    f32 pos;
    f32 xfb_scale;
    f32 t;
    f32 alpha;
    f32 scale;
    f32 face_scale;
    f32 slot;
    f32 slot_x;

    (void)arg;
    if (g_customize_edit.part_kind != CUSTOMIZE_PART_KIND_PILOT) {
        /* a kind of part: the machine, the list of the parts */
        sel_disp_bg(1);
        view->copy_clear = 0;
        view->clear_far = 0;
        view->vp_left = 147.0f;
        view->vp_top = 0.0f;
        view->vp_width = view->sc_width;
        view->vp_height = view->sc_height;
        car_view_render_no_copy(view, cdisp_parts_sel_view_draw, NULL);
        cdisp_parts_sel_list(166, 214, 200);

        /* the scroll bar: 6 rows of the list are shown */
        bar = 6.0f / (f32)g_customize_edit.part_lists[g_customize_edit.part_kind].count;
        bar = CDISP_CLAMP01(bar);
        /* the index of the machine's part in the list (not used) */
        list = &g_customize_edit.part_lists[g_customize_edit.part_kind];
        for (found = 0; found < list->count; found++) {
            if (list->ids[found] == g_customize_edit.parts[g_customize_edit.part_kind].part_id) {
                break;
            }
        }
        customize_get_visible_rows(&first_row, &last_row, 6);
        pos = ((f32)(first_row + last_row) * 0.5f) /
              ((f32)g_customize_edit.part_lists[g_customize_edit.part_kind].count - 1.0f);
        /* (inlined on the console) */
        cdisp_draw_scroll_bar(317, 122, 10, 16.0f, 184.0f, pos, bar);
        sel_disp_title_bar_full(cdisp_get_text(39, language));
    } else {
        /* the pilot choice: the cards are clipped to the middle of the screen */
        xfb_scale = (f32)video_get_xfb_height() / 480.0f;
        if (prog_is_wide_screen()) {
            s_list_scissor.width = 373;
            if (progress_count_unlocked_pilots() < 5) {
                s_list_scissor.width = 220;
            }
        } else {
            s_list_scissor.width = 520;
            if (g_customize_pilot_unlocked_count < 5) {
                s_list_scissor.width = 290;
            }
        }
        s_list_scissor.height = 201;
        s_list_scissor.left = (s32)(320.0f - (f32)s_list_scissor.width * 0.5f);
        s_list_scissor.top = (s32)((216.0f - (f32)s_list_scissor.height * 0.5f) * xfb_scale);
        sel_disp_bg(1);

        /* the arrows (not while the choice opens / closes) */
        if (!(g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) ||
            !(g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_IN)) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0D);
            sprite.x = 320.0f;
            sprite.y = 122.0f;
            sprite.z = 200.0f;
            sprite.flags =
                SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_PREV | CUSTOMIZE_TRANS_PILOT_NEXT)) {
                cdisp_arrow_pulse(&sprite);
            }
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0D);
            sprite.x = 320.0f;
            sprite.y = 304.0f;
            sprite.z = 200.0f;
            sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_PREV | CUSTOMIZE_TRANS_PILOT_NEXT)) {
                cdisp_arrow_pulse(&sprite);
            }
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x00);
            sprite.x = 40.0f;
            sprite.y = 216.0f;
            sprite.z = 200.0f;
            sprite.flags =
                SPRITE_FLAG_FLIP_U | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_PREV | CUSTOMIZE_TRANS_PILOT_NEXT)) {
                cdisp_arrow_pulse_side(&sprite);
            }
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x00);
            sprite.x = 600.0f;
            sprite.y = 216.0f;
            sprite.z = 200.0f;
            sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
            sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_PREV | CUSTOMIZE_TRANS_PILOT_NEXT)) {
                cdisp_arrow_pulse_side(&sprite);
            }
            sprite_put(&sprite);
        }

        /* the chosen pilot: fades in while the choice opens; while the pilots turn it shrinks to the size of the side
         * cards, and the row slides by up to one card (102 pixels) */
        scale = 1.0f;
        offset = 0;
        face_scale = scale;
        alpha = scale;
        if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) {
            t = CDISP_TRANS_T();
            if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_IN) {
                alpha = scale * t;
            } else {
                scale = 1.0f - (1.0f - 0.9f) * t;
                alpha = 1.0f - 0.5f * t;
                face_scale = 1.0f - (1.0f - 0.66f) * t;
                for (found = 0; found < SEL_MACHINE_NUM; found++) {
                    if (g_customize_edit.pilot == g_customize_pilots[found]) {
                        center = found;
                        break;
                    }
                }
                /* the pilot shown before the turn (the result is replaced by the search below) */
                if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_NEXT) {
                    offset = (s32)(-102.0f * t);
                    do {
                        next = center - 1;
                        if (next > g_customize_pilot_count - 1) {
                            next = 0;
                        } else if (next < 0) {
                            next = g_customize_pilot_count - 1;
                        }
                        center = next;
                    } while (progress_is_pilot_unlocked(g_customize_pilots[center]) == 0);
                } else if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_PREV) {
                    offset = (s32)(102.0f * t);
                    do {
                        next = center + 1;
                        if (next > g_customize_pilot_count - 1) {
                            next = 0;
                        } else if (next < 0) {
                            next = g_customize_pilot_count - 1;
                        }
                        center = next;
                    } while (progress_is_pilot_unlocked(g_customize_pilots[center]) == 0);
                }
            }
        }
        slot = 0.0f;
        for (found = 0; found < SEL_MACHINE_NUM; found++) {
            if (g_customize_edit.pilot == g_customize_pilots[found]) {
                center = found;
                break;
            }
        }
        cdisp_pilot_card(g_customize_edit.pilot, (s32)(320.0f + (f32)offset), 216, 200, alpha, scale, face_scale);

        /* the pilot before it (grows to the middle card while the pilots turn back) */
        slot = slot - 1.0f;
        slot_x = 102.0f * slot;
        scale = 0.9f;
        alpha = 0.5f;
        face_scale = 0.66f;
        if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) {
            t = CDISP_TRANS_T();
            if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_IN) {
                slot_x = slot_x * t;
                alpha = alpha * t;
            } else if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_PREV) {
                alpha = alpha + alpha * t;
                scale = scale + (1.0f - 0.9f) * t;
                face_scale = face_scale + (1.0f - 0.66f) * t;
            }
        }
        index = center - 1;
        if (index < 0) {
            index = index + g_customize_pilot_count;
        }
        cdisp_pilot_card(g_customize_pilots[index], (s32)(320.0f + slot_x + (f32)offset), 216, 210, alpha, scale,
                         face_scale);

        /* two more before it */
        if (g_customize_pilot_unlocked_count >= 5) {
            slot = slot - 1.0f;
            slot_x = 102.0f * slot;
            alpha = 0.5f;
            face_scale = 0.66f;
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_IN)) {
                t = CDISP_TRANS_T();
                slot_x = slot_x * t;
                alpha = alpha * t;
            }
            index = center - 2;
            if (index < 0) {
                index = index + g_customize_pilot_count;
            }
            cdisp_pilot_card(g_customize_pilots[index], (s32)(320.0f + slot_x + (f32)offset), 216, 220, alpha, 0.9f,
                             0.66f);

            slot = slot - 1.0f;
            slot_x = 102.0f * slot;
            /* the opacity is not reset: it fades twice as fast */
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_IN)) {
                t = CDISP_TRANS_T();
                slot_x = slot_x * t;
                alpha = alpha * t;
            }
            index = center - 3;
            if (index < 0) {
                index = index + g_customize_pilot_count;
            }
            cdisp_pilot_card(g_customize_pilots[index], (s32)(320.0f + slot_x + (f32)offset), 216, 220, alpha, 0.9f,
                             0.66f);
        }

        /* the pilot after it (the face scale is not reset: it keeps the value of the cards before) */
        scale = 0.9f;
        alpha = 0.5f;
        slot = 1.0f;
        slot_x = 102.0f * slot;
        if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) {
            t = CDISP_TRANS_T();
            if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_IN) {
                slot_x = slot_x * t;
                alpha = alpha * t;
            } else if (g_customize_work.trans.flags & CUSTOMIZE_TRANS_PILOT_NEXT) {
                alpha = alpha + alpha * t;
                scale = scale + (1.0f - 0.9f) * t;
                face_scale = 0.66f + (1.0f - 0.66f) * t;
            }
        }
        index = center + 1;
        if (index > g_customize_pilot_count - 1) {
            index = index - g_customize_pilot_count;
        }
        cdisp_pilot_card(g_customize_pilots[index], (s32)(320.0f + slot_x + (f32)offset), 216, 210, alpha, scale,
                         face_scale);

        /* two more after it */
        if (g_customize_pilot_unlocked_count >= 5) {
            slot = slot + 1.0f;
            slot_x = 102.0f * slot;
            alpha = 0.5f;
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_IN)) {
                t = CDISP_TRANS_T();
                slot_x = slot_x * t;
                alpha = alpha * t;
            }
            index = center + 2;
            if (index > g_customize_pilot_count - 1) {
                index = index - g_customize_pilot_count;
            }
            cdisp_pilot_card(g_customize_pilots[index], (s32)(320.0f + slot_x + (f32)offset), 216, 220, alpha, 0.9f,
                             0.66f);

            slot = slot + 1.0f;
            slot_x = 102.0f * slot;
            if (CDISP_PILOT_TRANS(CUSTOMIZE_TRANS_PILOT_IN)) {
                t = CDISP_TRANS_T();
                slot_x = slot_x * t;
                alpha = alpha * t;
            }
            index = center + 3;
            if (index > g_customize_pilot_count - 1) {
                index = index - g_customize_pilot_count;
            }
            cdisp_pilot_card(g_customize_pilots[index], (s32)(320.0f + slot_x + (f32)offset), 216, 220, alpha, 0.9f,
                             0.66f);
        }
        sel_disp_title_bar_full(cdisp_get_text(38, language));
    }

    sel_disp_frame();
    if (customize_machine_changed(g_customize_work.machine) == 1) {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_SAVE);
    } else {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0C);
    sprite.x = 95.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);
    cdisp_draw_part_tabs(90, 90, 10, 151, 0);
    cdisp_machine_info(g_customize_edit.pilot, g_customize_edit.parts[CDISP_PART_BODY].part_id,
                       g_customize_edit.parts[CDISP_PART_COCKPIT].part_id,
                       g_customize_edit.parts[CDISP_PART_BOOSTER].part_id, NULL, 1.0f);
}

/* A colour as the big-endian word machine_color_get_component / _set_component work on, and back. */
static inline u32 cdisp_color_to_u32(GXColor color) {
    return ((u32)color.r << 24) | ((u32)color.g << 16) | ((u32)color.b << 8) | (u32)color.a;
}

/* The sprite vertex function of the colour bars of the colour change (cdisp_colch_panel): instead of the (invisible)
 * sprite, a gradient bar 11 pixels high around the sprite's position, from the sprite's colour on the left to the
 * colour packed in FontSprite.vertex_param (machine_color_get_component order; set with mem_copy_fast) on the right. */
/* @orig customize 0x000268D0 */
void cdisp_vtx_color_bar(FontSprite* sprite, FontVertex* vertices) {
    u32 packed;
    GXColor right;
    GXColor tl;
    GXColor tr;
    GXColor br;
    GXColor bl;

    (void)vertices;
    /* port: FontSprite.vertex_param holds the bits of a packed colour here */
    mem_copy_fast(&packed, &sprite->vertex_param, sizeof(packed));
    right.r = machine_color_get_component(packed, 0);
    right.g = machine_color_get_component(packed, 1);
    right.b = machine_color_get_component(packed, 2);
    right.a = 0xFF;
    draw2d_begin();
    tl = sprite->color;
    tr = right;
    br = right;
    bl = sprite->color;
    if (prog_is_wide_screen()) {
        draw2d_rect_gradient((s32)(sprite->x - 37.0f), (s32)(sprite->y - 6.0f), 129, 11, &tl, &tr, &br, &bl);
    } else {
        draw2d_rect_gradient((s32)(sprite->x - 84.0f), (s32)(sprite->y - 6.0f), 170, 11, &tl, &tr, &br, &bl);
    }
    draw2d_end();
    sprite_setup_gx();
}

/* The colour editor of the colour change (window at x, y, depth z): the colour chosen for the part (the colour
 * CustomizeEdit.color_index[part_kind] of the edited part) and, for red, green and blue, a gradient bar over the whole
 * range of the component (cdisp_vtx_color_bar), its name and value, the marker of the value and - on the component
 * edited (CustomizeEdit.color_component) - a pulsing highlight. */
/* @orig customize 0x00026A34 */
void cdisp_colch_panel(s16 x, s16 y, s16 z) {
    FontSprite sprite;
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    GXColor chosen = {0xFF, 0xFF, 0x00, 0x00};
    GXColor bar_color;
    u32 color;
    u32 packed = 0; /* port: the console leaves the unused alpha byte of the packed colour unset */
    s32 value;
    f32 depth = (f32)(z - 10);
    f32 depth_front;
    s16 i;

    color = cdisp_color_to_u32(g_customize_edit.parts[g_customize_edit.part_kind]
                                   .color[g_customize_edit.color_index[g_customize_edit.part_kind]]);

    /* the window */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x04);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, 278.0f, 116.0f, 8.0f, 8.0f, 30.0f, 8.0f);

    /* the caption */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x10);
    sprite.x = 34.0f;
    sprite.y = 195.0f;
    sprite.z = z - 10;
    sprite.scale_y = sprite.scale_y * 0.9f;
    sprite_put(&sprite);

    /* the colour: a frame and the colour inside */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x12);
    sprite.x = 270.0f;
    sprite.y = 202.0f;
    sprite.z = depth;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, 40.0f, 14.0f, 3.0f, 3.0f);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x00, 0x12);
    sprite.x = 270.0f;
    depth_front = 1.0f + depth;
    sprite.y = 202.0f;
    sprite.z = depth_front;
    sprite.color.r = machine_color_get_component(color, 0);
    sprite.color.g = machine_color_get_component(color, 1);
    sprite.color.b = machine_color_get_component(color, 2);
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, 40.0f, 14.0f, 3.0f, 3.0f);

    /* red, green, blue */
    for (i = 0; i < 3; i++) {
        s16 names[3] = {35, 36, 37}; /* "R", "G", "B" */

        value = machine_color_get_component(color, i);

        /* the frame of the bar */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x12);
        sprite.x = 204.0f;
        sprite.y = 238 + i * 24;
        sprite.z = depth;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_put_frame(&sprite, 172.0f, 12.0f, 3.0f, 3.0f);

        /* the bar: the colour with the component at 0 on the left, at 255 on the right */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x00, 0x12);
        sprite.x = 204.0f;
        sprite.y = 238 + i * 24;
        sprite.z = depth_front;
        sprite.flags =
            SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.alpha = 0.0f;
        sprite.scale_x = sprite.scale_x * 21.5f;
        sprite.scale_y = sprite.scale_y * 1.5f;
        bar_color.r = machine_color_get_component(color, 0);
        bar_color.g = machine_color_get_component(color, 1);
        bar_color.b = machine_color_get_component(color, 2);
        bar_color.a = 0xFF;
        machine_color_set_component(&packed, 0, bar_color.r);
        machine_color_set_component(&packed, 1, bar_color.g);
        machine_color_set_component(&packed, 2, bar_color.b);
        switch (i) {
            case 0:
                bar_color.r = 0;
                machine_color_set_component(&packed, 0, 0xFF);
                break;
            case 1:
                bar_color.g = 0;
                machine_color_set_component(&packed, 1, 0xFF);
                break;
            case 2:
                bar_color.b = 0;
                machine_color_set_component(&packed, 2, 0xFF);
                break;
        }
        sprite.color = bar_color;
        /* port: FontSprite.vertex_param carries the bits of the packed colour to cdisp_vtx_color_bar */
        mem_copy_fast(&sprite.vertex_param, &packed, sizeof(packed));
        sprite.vertex_func = cdisp_vtx_color_bar;
        sprite_put(&sprite);

        /* the name and the value */
        font_print_reset();
        font_print_set_shadow();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_pos(48.0f, 232 + i * 24);
        font_print_set_z(depth);
        font_print_set_color(white);
        if (i == g_customize_edit.color_component) {
            font_print_set_color(chosen);
        }
        font_printf(cdisp_get_text(names[i], g_customize_work.language));
        font_printf(" %3d\n", value);

        /* the marker of the value */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x11);
        sprite.x = 117.0f + 166.0f * (f32)(u32)value / 255.0f;
        sprite.y = 244 + i * 24;
        sprite.z = depth;
        sprite.color = (GXColor){0xFF, 0xF2, 0x00, 0x00};
        sprite_put(&sprite);

        /* the highlight of the component edited */
        if (i == g_customize_edit.color_component) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1E);
            sprite.x = 29.0f;
            sprite.y = 228 + i * 24;
            sprite.z = z - 1;
            sprite.color.r = CDISP_PULSE(40.0f);
            sprite.color.g = CDISP_PULSE(80.0f);
            sprite.color.b = CDISP_PULSE(80.0f);
            sprite.scale_x = 34.25f;
            sprite.scale_y = 2.5f;
            sprite.alpha = 0.35f + 0.15f * CDISP_PULSE_SIN();
            sprite_put(&sprite);
        }
    }
}

/* CD_ColChgDisp (EventFunc of SMD_CUST_COLCH_MENU, the colour change): the background, the machine in
 * g_customize_views[0], the frame, the help bar (with "save" once the machine changed), the title, the part tabs (the
 * pilot tab dimmed), the window with the kind, name, weight and grade of the part, the colour editor, the title
 * sprite and the machine information. */
/* @orig customize 0x000273F4 */
void cdisp_colch_draw(void* arg) {
    char text[0x3C];
    CarView* view = &g_customize_views[0];
    FontSprite sprite;
    GXColor green1 = {0x19, 0xFF, 0x19, 0x00};
    GXColor green2 = {0x19, 0xFF, 0x19, 0x00};
    GXColor green3 = {0x19, 0xFF, 0x19, 0x00};
    GXColor grade_color = {0xFF, 0xFF, 0x00, 0x00};
    SelPartInfo* info;
    s16 language = g_customize_work.language;
    u8 part;
    s16 grade;
    s32 weight;

    (void)arg;
    sel_disp_bg(1);
    view->copy_clear = 0;
    view->clear_far = 0;
    view->vp_left = 147.0f;
    view->vp_top = 0.0f;
    view->vp_width = view->sc_width;
    view->vp_height = view->sc_height;
    car_view_render_no_copy(view, cdisp_colch_view_draw, NULL);
    sel_disp_frame();
    if (customize_machine_changed(g_customize_work.machine) == 1) {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_SAVE);
    } else {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    }
    sel_disp_title_bar_full(cdisp_get_text(45, g_customize_work.language));
    cdisp_draw_part_tabs(90, 90, 10, 151, 1);

    part = g_customize_edit.parts[g_customize_edit.part_kind].part_id;
    info = &g_customize_part_infos[(s16)part];
    weight = (s32)info->weight;
    grade = info->grade_class;

    /* the window */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x04);
    sprite.x = 27.0f;
    sprite.y = 122.0f;
    sprite.z = 200.0f;
    sprite_put_frame_ex(&sprite, 278.0f, 64.0f, 8.0f, 8.0f, 30.0f, 8.0f);

    /* the kind of the part and the column titles */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.45833334f, 0.45833334f);
    font_print_set_pos(38.0f, 128.0f);
    font_print_set_z(199.0f);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green1);
    font_printf("%s", sel_get_part_kind_name(g_customize_edit.part_kind, text, language));

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.45833334f, 0.45833334f);
    switch (g_customize_work.language) {
        case 0:
            font_print_set_pos(194.0f, 128.0f);
            break;
        default:
            font_print_set_pos(214.0f, 128.0f);
            break;
    }
    font_print_set_z(199.0f);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green2);
    font_printf(cdisp_get_text(32, language));

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.45833334f, 0.45833334f);
    switch (g_customize_work.language) {
        case 0:
            font_print_set_pos(249.0f, 128.0f);
            break;
        default:
            font_print_set_pos(269.0f, 128.0f);
            break;
    }
    font_print_set_z(199.0f);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(green3);
    font_printf(cdisp_get_text(33, language));

    /* the part: name, weight, grade */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.45833334f, 0.45833334f);
    font_print_set_pos(38.0f, 157.0f);
    font_print_set_z(199.0f);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_printf("%s", sel_get_part_name_first(part, text, language));

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.45833334f, 0.45833334f);
    font_print_set_pos(214.0f, 157.0f);
    font_print_set_z(199.0f);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_printf("%4dkg\n", (s16)weight);

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.45833334f, 0.45833334f);
    font_print_set_pos(282.0f, 157.0f);
    font_print_set_z(199.0f);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(grade_color);
    font_printf("%s", sel_get_grade_name(grade, text, language));

    cdisp_colch_panel(166, 248, 200);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0C);
    sprite.x = 95.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);
    cdisp_machine_info(g_customize_edit.pilot, g_customize_edit.parts[CDISP_PART_BODY].part_id,
                       g_customize_edit.parts[CDISP_PART_COCKPIT].part_id,
                       g_customize_edit.parts[CDISP_PART_BOOSTER].part_id, NULL, 1.0f);
}

/* One machine of the car shop's machine map (cdisp_car_shop_draw; centred on x, y at depth z): its frame (`frame_id`:
 * the AX pilots have their own), then either the lock (a pilot that cannot be bought yet) or its price (a ticket and
 * two digits, 0..99); a turning "new" mark, the mark of an owned pilot, and the end pieces of the row on the left
 * (`left_edge`) and on the right (`right_edge`; 1: a joint to the next machine, 2: the end of the row). Everything is
 * clipped to the list window (s_list_scissor). `machine` is not used. */
/* @orig customize 0x000278F8 */
void cdisp_car_shop_cell(s16 x, s16 y, s16 z, s16 price, s16 machine, s16 locked, s16 is_new, s16 owned, u32 frame_id,
                         s16 left_edge, s16 right_edge) {
    FontSprite sprite;
    FontSpriteVertexFunc vertex_func = cdisp_vtx_scissor_list;
    f32 depth_back = (f32)(z - 20);
    s16 digit;

    (void)machine;

    /* the frame */
    sprite = g_font_sprite_default;
    sprite.id = frame_id;
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = 1.0f;
    sprite_put(&sprite);

    if (locked) {
        /* the lock */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x24);
        sprite.x = x;
        sprite.y = y - 10;
        sprite.z = z + 1;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    } else {
        /* the price: a ticket and two digits */
        price = price < 0 ? 0 : (price > 99 ? 99 : price);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x02);
        sprite.x = x - 27;
        sprite.y = y + 16;
        sprite.z = z + 1;
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.scale_y = 0.8f;
        sprite.scale_x = 0.8f;
        sprite.alpha = 1.0f;
        sprite_put(&sprite);

        digit = (price / 10) % 10;
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1F);
        sprite.x = x + 3;
        sprite.y = y + 16;
        sprite.z = z + 1;
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_grid_set(0, 0, 12, 16, 10, 1);
        sprite_set_grid_cell(&sprite, sprite.id, digit % 10, digit / 10);
        sprite_put(&sprite);

        digit = price % 10;
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1F);
        sprite.x = x + 15;
        sprite.y = y + 16;
        sprite.z = z + 1;
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_grid_set(0, 0, 12, 16, 10, 1);
        sprite_set_grid_cell(&sprite, sprite.id, digit % 10, digit / 10);
        sprite_put(&sprite);
    }

    if (is_new) {
        /* "new": turning once in 360 frames, pulsing twice as fast, over its background */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0C);
        sprite.x = x;
        sprite.y = y - 10;
        sprite.z = z + 1;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.rot_z = CDISP_TURN_ANGLE(g_frame_counter);
        sprite.scale_x = sprite.scale_y = 1.0f + 0.125f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 2u));
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0B);
        sprite.x = x;
        sprite.y = y - 10;
        sprite.z = depth_back;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }

    if (owned) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0F);
        sprite.x = x;
        sprite.y = y - 10;
        sprite.z = depth_back;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }

    /* the pieces of the row: a joint, or the end of the row */
    if (left_edge) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x23);
        sprite.x = x - 26;
        if (left_edge > 1) {
            sprite.x = x - 28;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x22);
        }
        sprite.y = y - 36;
        sprite.z = z;
        sprite.flags = SPRITE_ALIGN_END | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }
    if (right_edge) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x23);
        sprite.x = x + 26;
        if (right_edge > 1) {
            sprite.x = x + 28;
            sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x22);
        }
        sprite.y = y - 36;
        sprite.z = z;
        sprite.flags = SPRITE_FLAG_FLIP_U | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }
}

/* The cursor of a machine map (centred on x, y at depth z): sprite `id` in its four corners (16 x 2 pixels apart),
 * clipped to the list window. */
/* @orig customize 0x00028378 */
void cdisp_draw_cursor(s16 x, s16 y, s16 z, u32 id) {
    FontSprite sprite;
    FontSpriteVertexFunc vertex_func = cdisp_vtx_scissor_list;

    sprite = g_font_sprite_default;
    sprite.id = id;
    sprite.x = x - 8;
    sprite.y = y - 1;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_END | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = 1.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = id;
    sprite.x = x + 8;
    sprite.y = y - 1;
    sprite.z = z;
    sprite.flags = SPRITE_FLAG_FLIP_U | 1u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = 1.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = id;
    sprite.x = x - 8;
    sprite.y = y + 1;
    sprite.z = z;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_ALIGN_END | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = 1.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = id;
    sprite.x = x + 8;
    sprite.y = y + 1;
    sprite.z = z;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = 1.0f;
    sprite_put(&sprite);
}

/* CD_CarShopDisp (EventFunc of SMD_CUST_CAR_SHOP_MENU, the car shop): the machine map seen from above
 * (cdisp_car_shop_view_draw, scrolled with the rows) as a sprite in the list window, the background, frame, help bar
 * and title, the scroll arrows, the tickets, the price cells of the machine map (machines whose pilot can be bought;
 * with an AX pilot available the map has two more rows) with the cursor on the chosen machine, and the machine
 * information of the chosen machine. */
/* @orig customize 0x000286BC */
void cdisp_car_shop_draw(void* arg) {
    Vec center = {0.0f, -20.0f, 0.0f};
    CarView* view = &g_customize_views[0];
    FontSprite sprite;
    MachineMapCell* row_cells;
    MachineMapCell* cell;
    s16 first_row;
    s16 last_row;
    s16 ax_pilot;
    s16 i;
    s16 dir;
    s16 scroll;
    s16 rows;
    s16 row;
    s16 col;
    s16 cell_x;
    s16 cell_y;
    s16 machine;
    s16 locked;
    s16 owned;
    s16 is_new;
    s16 left_edge;
    s16 right_edge;
    u32 frame_id;
    f32 xfb_scale;

    (void)arg;
    /* is an AX pilot available? */
    ax_pilot = 0;
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        if ((car_pilot_get_flags(i) & CAR_PILOT_FLAG_AX) && progress_is_pilot_available(i) != 0) {
            ax_pilot = 1;
            break;
        }
    }

    /* the scroll of the map: 76 pixels a row */
    if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
        (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL)) {
        dir = 1;
        if (g_customize_work.trans.step > 0) {
            dir = -1;
        }
        scroll = (s32)(76.0f * (f32)(g_customize_edit.map_scroll - dir) + 76.0f * (f32)dir * CDISP_TRANS_T());
    } else {
        scroll = g_customize_edit.map_scroll * 76;
    }

    /* the machine map, as a sprite clipped to the list window */
    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    s_list_scissor.width = 640;
    s_list_scissor.left = 0;
    s_list_scissor.height = (s32)(229.0f * xfb_scale);
    s_list_scissor.top = (s32)(74.0f * xfb_scale);
    sprite = g_font_sprite_default;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.x = 320.0f;
    sprite.y = 299.0f + (f32)scroll;
    sprite.z = 80.0f;
    sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
    sprite.vertex_func = cdisp_vtx_scissor_list;
    view->copy_clear = 1;
    view->clear_far = 1;
    view->vp_top = 0.0f;
    view->vp_left = 0.0f;
    view->vp_width = view->sc_width;
    view->vp_height = view->sc_height;
    view->aspect = 1.3333334f;
    car_view_render_sprite(view, &sprite, cdisp_car_shop_view_draw, &center);

    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x10);
    sprite.x = 63.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);

    /* the scroll arrows */
    rows = 3;
    if (ax_pilot == 1) {
        rows = 5;
    }
    customize_get_visible_rows(&first_row, &last_row, 3);
    if (first_row > 0 ||
        ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
         (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end < 0)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0D);
        sprite.x = 320.0f;
        sprite.y = 69.0f;
        sprite.z = 85.0f;
        sprite.scale_y = 1.0f;
        sprite.scale_x = 1.0f;
        sprite.alpha = 1.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_SHOP, 0x0D), 0, 0, 20, 12);
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end < 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    if (last_row < rows ||
        ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
         (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end > 0)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0D);
        sprite.x = 320.0f;
        sprite.y = 309.0f;
        sprite.z = 85.0f;
        sprite.scale_y = 1.0f;
        sprite.scale_x = 1.0f;
        sprite.alpha = 1.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_SHOP, 0x0D), 20, 0, 20, 12);
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end > 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }

    cdisp_draw_tickets(552, 25, 5, 15, g_game_progress.tickets);

    /* the cells of the machine map: 82 x 76 pixels */
    row_cells = g_customize_machine_map[0];
    for (row = 0; row < CUSTOMIZE_MAP_ROWS; row++, row_cells += CUSTOMIZE_MAP_COLS) {
        cell = row_cells;
        for (col = 0; col < CUSTOMIZE_MAP_COLS; col++, cell++) {
            left_edge = 0;
            machine = cell->machine;
            locked = cell->flags >> 31;
            owned = (cell->flags & MACHINE_MAP_UNLOCKED_PILOT) ? 1 : 0;
            is_new = progress_is_pilot_new(machine);
            frame_id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x05);
            if (owned == 1) {
                is_new = 0;
            }
            if (car_pilot_get_flags(machine) & CAR_PILOT_FLAG_AX) {
                frame_id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x06);
            }
            if (machine == -1 || (cell->flags & MACHINE_MAP_HIDDEN)) {
                continue;
            }
            cell_x = 74 + col * 82;
            cell_y = 113 + row * 76;
            if (col == 0) {
                left_edge = 2;
            }
            if (col == CUSTOMIZE_MAP_COLS - 1) {
                right_edge = 2;
            } else if ((ax_pilot == 0 && machine == 30) || (ax_pilot == 1 && machine == 40)) {
                right_edge = 2;
            } else {
                right_edge = 1;
            }
            cdisp_car_shop_cell(cell_x, cell_y + scroll, 90, car_pilot_get_price(machine), machine, locked, is_new,
                                owned, frame_id, left_edge, right_edge);
            if (machine == g_customize_fzcar_machine) {
                cdisp_draw_cursor(cell_x, cell_y + scroll - 10, 81, BITMAP_ID(BITMAP_CTGR_SHOP, 0x0E));
            }
        }
    }
    cdisp_machine_info_stock(
        progress_is_pilot_available(g_customize_fzcar_machine) != 0 ? g_customize_fzcar_machine : -1, NULL, 1.0f);
}

/* One machine of the F-Zero machine choice's machine map (cdisp_fzcar_draw; centred on x, y at depth z): as
 * cdisp_car_shop_cell without price or owned mark: the frame, the lock of a locked pilot, a turning "new" mark and the
 * end pieces of the row. Clipped to the list window. `machine` is not used. */
/* @orig customize 0x00028EBC */
void cdisp_fzcar_cell(s16 x, s16 y, s16 z, s16 machine, s16 locked, s16 is_new, u32 frame_id, s16 left_edge,
                      s16 right_edge) {
    FontSprite sprite;
    FontSpriteVertexFunc vertex_func = cdisp_vtx_scissor_list;
    f32 depth_back = (f32)(z - 20);

    (void)machine;

    /* the frame */
    sprite = g_font_sprite_default;
    sprite.id = frame_id;
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    CDISP_SPRITE_VTX(sprite, vertex_func);
    sprite.alpha = 1.0f;
    sprite_put(&sprite);

    if (locked) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x2A);
        sprite.x = x;
        sprite.y = y;
        sprite.z = z + 1;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }

    if (is_new) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x08);
        sprite.x = x;
        sprite.y = y;
        sprite.z = z + 1;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.rot_z = CDISP_TURN_ANGLE(g_frame_counter);
        sprite.scale_x = sprite.scale_y = 1.0f + 0.125f * mathutil_sin(CDISP_TURN_ANGLE((u32)g_frame_counter * 2u));
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x07);
        sprite.x = x;
        sprite.y = y;
        sprite.z = depth_back;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }

    /* the pieces of the row */
    if (left_edge) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x23);
        sprite.x = x - 26;
        if (left_edge > 1) {
            sprite.x = x - 28;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x22);
        }
        sprite.y = y - 36;
        sprite.z = z;
        sprite.flags = SPRITE_ALIGN_END | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }
    if (right_edge) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x23);
        sprite.x = x + 26;
        if (right_edge > 1) {
            sprite.x = x + 28;
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x22);
        }
        sprite.y = y - 36;
        sprite.z = z;
        sprite.flags = SPRITE_FLAG_FLIP_U | 1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        CDISP_SPRITE_VTX(sprite, vertex_func);
        sprite.alpha = 1.0f;
        sprite_put(&sprite);
    }
}

/* CD_FZCarSelDisp (EventFunc of SMD_CUST_FZCAR_SEL, the F-Zero machine choice): the machine map seen from above
 * (cdisp_fzcar_view_draw) as a sprite in the list window, the background, frame, help bar and title, the scroll
 * arrows, the cells of the machine map (with an AX pilot unlocked the map has one more row) with the cursor on the
 * chosen machine, and the machine information of the chosen machine. */
/* @orig customize 0x00029508 */
void cdisp_fzcar_draw(void* arg) {
    Vec center = {0.0f, -20.0f, 0.0f};
    CarView* view = &g_customize_views[0];
    FontSprite sprite;
    MachineMapCell* row_cells;
    MachineMapCell* cell;
    s16 first_row;
    s16 last_row;
    s16 ax_pilot;
    s16 i;
    s16 dir;
    s16 scroll;
    s16 rows;
    s16 row;
    s16 col;
    s16 cell_x;
    s16 cell_y;
    s16 machine;
    s16 locked;
    s16 left_edge;
    s16 right_edge;
    f32 xfb_scale;

    (void)arg;
    /* is an AX pilot unlocked? */
    ax_pilot = 0;
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        if ((car_pilot_get_flags(i) & CAR_PILOT_FLAG_AX) && progress_is_pilot_unlocked(i) != 0) {
            ax_pilot = 1;
            break;
        }
    }

    /* the scroll of the map: 76 pixels a row */
    if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
        (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL)) {
        dir = 1;
        if (g_customize_work.trans.step > 0) {
            dir = -1;
        }
        scroll = (s32)(76.0f * (f32)(g_customize_edit.map_scroll - dir) + 76.0f * (f32)dir * CDISP_TRANS_T());
    } else {
        scroll = g_customize_edit.map_scroll * 76;
    }

    /* the machine map, as a sprite clipped to the list window */
    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    s_list_scissor.width = 640;
    s_list_scissor.left = 0;
    s_list_scissor.height = (s32)(229.0f * xfb_scale);
    s_list_scissor.top = (s32)(74.0f * xfb_scale);
    sprite = g_font_sprite_default;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.x = 320.0f;
    sprite.y = 308.0f + (f32)scroll;
    sprite.z = 80.0f;
    view->copy_clear = 1;
    view->clear_far = 1;
    view->vp_top = 0.0f;
    view->vp_left = 0.0f;
    view->vp_width = view->sc_width;
    view->vp_height = view->sc_height;
    sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
    sprite.vertex_func = cdisp_vtx_scissor_list;
    view->aspect = 1.3333334f;
    car_view_render_sprite(view, &sprite, cdisp_fzcar_view_draw, &center);

    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER | SEL_HELP_SAVE);
    sel_disp_title_bar_full(cdisp_get_text(42, g_customize_work.language));
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0C);
    sprite.x = 95.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);

    /* the scroll arrows */
    rows = 4;
    if (ax_pilot == 1) {
        rows = 5;
    }
    customize_get_visible_rows(&first_row, &last_row, 3);
    if (first_row > 0 ||
        ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
         (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end < 0)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x09);
        sprite.x = 320.0f;
        sprite.y = 69.0f;
        sprite.z = 85.0f;
        sprite.scale_y = 1.0f;
        sprite.scale_x = 1.0f;
        sprite.alpha = 1.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x09), 0, 0, 20, 12);
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end < 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }
    if (last_row < rows ||
        ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
         (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end > 0)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x09);
        sprite.x = 320.0f;
        sprite.y = 309.0f;
        sprite.z = 85.0f;
        sprite.scale_y = 1.0f;
        sprite.scale_x = 1.0f;
        sprite.alpha = 1.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x09), 20, 0, 20, 12);
        if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
            (g_customize_work.trans.flags & CUSTOMIZE_TRANS_MAP_SCROLL) && g_customize_work.trans.end > 0) {
            cdisp_arrow_pulse(&sprite);
        }
        sprite_put(&sprite);
    }

    /* the cells of the machine map: 82 x 76 pixels */
    row_cells = g_customize_machine_map[0];
    for (row = 0; row < CUSTOMIZE_MAP_ROWS; row++, row_cells += CUSTOMIZE_MAP_COLS) {
        cell = row_cells;
        for (col = 0; col < CUSTOMIZE_MAP_COLS; col++, cell++) {
            machine = cell->machine;
            left_edge = 0;
            locked = cell->flags >> 31;
            if (machine == -1 || (cell->flags & MACHINE_MAP_HIDDEN)) {
                continue;
            }
            cell_x = 74 + col * 82;
            cell_y = 113 + row * 76;
            if (col == 0) {
                left_edge = 2;
            }
            if (col == CUSTOMIZE_MAP_COLS - 1) {
                right_edge = 2;
            } else if ((ax_pilot == 0 && machine == 30) || (ax_pilot == 1 && machine == 40)) {
                right_edge = 2;
            } else {
                right_edge = 1;
            }
            cdisp_fzcar_cell(cell_x, cell_y + scroll, 90, machine, locked, 0, BITMAP_ID(BITMAP_CTGR_GAR, 0x05),
                             left_edge, right_edge);
            if (machine == g_customize_fzcar_machine) {
                cdisp_draw_cursor(cell_x, cell_y + scroll, 81, BITMAP_ID(BITMAP_CTGR_GAR, 0x0B));
            }
        }
    }
    cdisp_machine_info_stock(
        progress_is_pilot_unlocked(g_customize_fzcar_machine) != 0 ? g_customize_fzcar_machine : -1, NULL, 1.0f);
}

/* The machine information of garage slot `slot` (cdisp_garage_draw): an empty slot, a stock machine (its base machine)
 * or a machine built from parts. (The garage repeats this code.) */
static inline void cdisp_garage_slot_info(s16 slot, f32 alpha) {
    CustomMachine* machine = &g_customize_garage.machines[slot];

    if (!(machine->flags & CUSTOM_MACHINE_FLAG_VALID)) {
        cdisp_machine_info(-1, -1, -1, -1, NULL, alpha);
    } else if (!(machine->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        cdisp_machine_info(machine->base_machine, -1, -1, -1, NULL, alpha);
    } else {
        cdisp_machine_info(machine->base_machine, machine->parts[CDISP_PART_BODY].part_id,
                           machine->parts[CDISP_PART_COCKPIT].part_id, machine->parts[CDISP_PART_BOOSTER].part_id, NULL,
                           alpha);
    }
}

/* CD_SaveNoSel (EventFunc of SMD_CUST_GARAGE, the garage): the background, the four slots in g_customize_views[0]
 * (cdisp_garage_view_draw), the frame, help bar and title, the menu of the chosen slot (two buttons for an empty slot,
 * four for a machine; while it opens or closes too) or - on garage level 2 - a "Really?" question, the title sprite,
 * and the machine information of the slot clipped to a window that closes and opens again while the garage turns
 * (the information of the slot turned away fades out, that of the new slot fades in). */
/* @orig customize 0x00029C94 */
void cdisp_garage_draw(void* arg) {
    CarView* view = &g_customize_views[0];
    FontSprite sprite;
    CustomMachine* machine;
    GXColor red = {0xFF, 0x00, 0x00, 0x00};
    GXColor white1 = {0xFF, 0xFF, 0xFF, 0x00};
    GXColor white2 = {0xFF, 0xFF, 0xFF, 0x00};
    GXColor green = {0x00, 0xFF, 0x00, 0x00};
    GXColor white3 = {0xFF, 0xFF, 0xFF, 0x00};
    f32 xfb_scale;
    f32 t;
    f32 open;
    f32 fade;
    s16 dir;
    s16 slot;
    s16 i;

    (void)arg;
    sel_disp_bg(1);
    view->copy_clear = 0;
    view->clear_far = 0;
    view->vp_left = 0.0f;
    view->vp_top = -98.0f;
    view->vp_width = view->sc_width;
    view->vp_height = view->sc_height;
    view->aspect = prog_get_aspect();
    car_view_render_no_copy(view, cdisp_garage_view_draw, &g_customize_work.machine);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    sel_disp_title_bar_full(cdisp_get_text(43, g_customize_work.language));

    /* the menu of the slot */
    machine = &g_customize_garage.machines[g_customize_work.machine];
    if (!(machine->flags & CUSTOM_MACHINE_FLAG_VALID)) {
        if (g_customize_work.garage_level == CUSTOMIZE_GARAGE_MENU ||
            ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
             (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_OUT))) {
            cdisp_garage_menu(0);
        }
    } else if (g_customize_work.garage_level == CUSTOMIZE_GARAGE_MENU ||
               ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
                (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_OUT))) {
        if (!(machine->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            cdisp_garage_menu(2);
        } else {
            cdisp_garage_menu(1);
        }
    } else if (g_customize_work.garage_level == 2) {
        /* "Really?" YES / NO (an unused level) */
        s16 answers[2] = {2, 1};

        font_print_reset();
        font_print_set_align(FONT_ALIGN_CENTER);
        font_print_set_pos(320.0f, 240.0f);
        font_print_set_color(red);
        font_printf(cdisp_get_text(0, g_customize_work.language));
        font_print_set_color(white1);
        for (i = 0; i <= 1; i++) {
            font_print_set_color(white2);
            if (g_customize_work.garage_cursor[g_customize_work.garage_level] == i) {
                font_print_set_color(green);
            }
            font_printf(cdisp_get_text(answers[i], g_customize_work.language));
            font_print_set_color(white3);
        }
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0C);
    sprite.x = 95.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);

    /* the window of the machine information: closes over the first half of a turn of the garage, opens over the
     * second half */
    xfb_scale = (f32)video_get_xfb_height() / 480.0f;
    t = (f32)(fabs((f32)(g_customize_work.trans.end - g_customize_work.trans.pos)) / 90.0);
    open = (f32)fabs(mathutil_sin((s16)((s32)(CDISP_DEG_TO_S16 * (180.0f * t)) + 0x4000)));
    fade = (f32)fabs(mathutil_sin((s16)(s32)(CDISP_DEG_TO_S16 * (90.0f * t))));
    s_garage_scissor.height = (s32)(100.0f * open);
    s_garage_scissor.width = 640;
    s_garage_scissor.left = (s32)(320.0f - (f32)s_garage_scissor.width * 0.5f);
    s_garage_scissor.top = (s32)((362.0f - (f32)s_garage_scissor.height * 0.5f) * xfb_scale);

    if ((g_customize_work.trans.flags & CUSTOMIZE_TRANS_ACTIVE) &&
        (g_customize_work.trans.flags & CUSTOMIZE_TRANS_GARAGE_TURN)) {
        /* the slot turned away, then the new one */
        dir = 1;
        if (g_customize_work.trans.end > g_customize_work.trans.pos) {
            dir = -1;
        }
        slot = (g_customize_work.machine + (dir + 4)) % CUSTOMIZE_MACHINE_NUM;
        /* port: the console passes dir (still in r4, never 0) as the second argument */
        customize_edit_load_machine(slot, 1);
        cdisp_garage_slot_info(slot, fade);
        /* port: the console passes an unset register (what cdisp_machine_info left in r4) as the second
         * argument */
        customize_edit_load_machine(g_customize_work.machine, 1);
        cdisp_garage_slot_info(g_customize_work.machine, 1.0f - fade);
    } else {
        cdisp_garage_slot_info(g_customize_work.machine, 1.0f);
    }
}

/* One digit of the ticket counter (cell `digit` of the 10 x 1 digit sheet of 16 x 20 pixels). (The counter repeats this
 * code.) */
static inline void cdisp_ticket_digit(s32 x, s32 y, s32 z, s32 digit) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x00);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite_grid_set(0, 0, 16, 20, 10, 1);
    sprite_set_grid_cell(&sprite, sprite.id, digit % 10, digit / 10);
    sprite_put(&sprite);
}

/* The ticket counter of the shops (the ticket at x - 50, five digits `step` pixels apart from x - step + 3 on). The
 * number shown (g_customize_tickets) follows `tickets` (clamped to 0..99999): it jumps up at once and counts down by
 * one a frame. */
/* @orig customize 0x0002A2F8 */
void cdisp_draw_tickets(s16 x, s16 y, s16 z, s16 step, s32 tickets) {
    FontSprite sprite;
    s32 shown;

    shown = tickets < 0 ? 0 : (tickets > 99999 ? 99999 : tickets);
    if ((s32)(g_customize_tickets - 1) > shown) {
        shown = g_customize_tickets - 1;
    }
    g_customize_tickets = shown;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x02);
    sprite.x = x - 50;
    sprite.y = y;
    sprite.z = z - 1;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x11);
    sprite.x = x - 63;
    sprite.y = y - 15;
    sprite.z = z;
    sprite_put(&sprite);

    /* ones, tens, hundreds, thousands, ten thousands */
    cdisp_ticket_digit(x + (step * 3 + 3), y, z - 2, (s32)g_customize_tickets % 10);
    cdisp_ticket_digit(x + (step * 2 + 3), y, z - 2, (s32)g_customize_tickets / 10 % 10);
    cdisp_ticket_digit(x + (step + 3), y, z - 2, (s32)g_customize_tickets / 100 % 10);
    cdisp_ticket_digit(x + 3, y, z - 2, (s32)g_customize_tickets / 1000 % 10);
    cdisp_ticket_digit(x - step + 3, y, z - 2, (s32)g_customize_tickets / 10000 % 10);
}

/* CD_ShopTopDisp (EventFunc of SMD_CUST_SHOP_TOP, the shop top): the title, the tickets and the three shops (car shop,
 * parts shop, item shop; 98 pixels apart), each a button (pulsing under the cursor g_customize_shop_cursor) with its
 * icon, name and help text; then the background, frame and help bar. */
/* @orig customize 0x0002AAF4 */
void cdisp_shop_top_draw(void* arg) {
    FontSprite sprite;
    FontSprite button;
    s16 language = g_customize_work.language;
    s16 i;
    s32 chosen;

    (void)arg;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x10);
    sprite.x = 63.0f;
    sprite.y = 17.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);
    cdisp_draw_tickets(552, 25, 5, 15, g_game_progress.tickets);

    for (i = 0; i < 3; i++) {
        u32 icons[3] = {BITMAP_ID(BITMAP_CTGR_SHOP, 0x09), BITMAP_ID(BITMAP_CTGR_SHOP, 0x07),
                        BITMAP_ID(BITMAP_CTGR_SHOP, 0x08)};
        u32 names[3] = {BITMAP_ID(BITMAP_CTGR_SHOP, 0x1C), BITMAP_ID(BITMAP_CTGR_SHOP, 0x18),
                        BITMAP_ID(BITMAP_CTGR_SHOP, 0x1A)};
        u32 name_shadows[3] = {BITMAP_ID(BITMAP_CTGR_SHOP, 0x1D), BITMAP_ID(BITMAP_CTGR_SHOP, 0x19),
                               BITMAP_ID(BITMAP_CTGR_SHOP, 0x1B)};
        GXColor black = {0x00, 0x00, 0x00, 0x00};
        GXColor shadow = {0xFF, 0xF2, 0x00, 0xFF};

        chosen = g_customize_shop_cursor == i;

        /* the button: its highlight ... */
        button = g_font_sprite_default;
        button.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x1E);
        button.x = 317.0f;
        button.y = 138 + i * 98;
        button.z = 200.0f;
        button.scale_x = button.scale_x * 56.350002f;
        button.scale_y = button.scale_y * 9.45f;
        button.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        if (chosen) {
            button.color.r = CDISP_PULSE(40.0f);
            button.color.g = CDISP_PULSE(80.0f);
            button.color.b = CDISP_PULSE(80.0f);
        } else {
            button.color = black;
        }
        button.alpha = 0.5f;
        sprite_put(&button);

        /* ... and its frame */
        button = g_font_sprite_default;
        button.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x0A);
        button.x = 317.0f;
        button.y = 138 + i * 98;
        button.z = 199.0f;
        button.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_put_frame_tiled(&button, 30, 28, 460, 84);

        /* the icon in its frame */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x20);
        sprite.x = 131.0f;
        sprite.y = 112 + i * 98;
        sprite.z = 190.0f;
        sprite_put_frame(&sprite, 72.0f, 54.0f, 8.0f, 8.0f);

        sprite = g_font_sprite_default;
        sprite.id = icons[i];
        sprite.x = 167.0f;
        sprite.y = 139 + i * 98;
        sprite.z = 180.0f;
        sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_put(&sprite);

        /* the name and its shadow */
        sprite = g_font_sprite_default;
        sprite.id = names[i];
        sprite.x = 211.0f;
        sprite.y = 119 + i * 98;
        sprite.z = 190.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = name_shadows[i];
        sprite.x = 211.0f;
        sprite.y = 119 + i * 98;
        sprite.z = 190.1f;
        sprite.color = shadow;
        sprite.alpha = 0.5f;
        sprite_put(&sprite);

        /* the help text */
        font_print_reset();
        font_print_set_pos(211.0f, 149 + i * 98);
        font_print_set_z(190.0f);
        switch (g_customize_work.language) {
            case 0:
                font_print_set_space_scale(0.5f);
                font_print_set_gap(-2.0f, 0.0f);
                font_print_set_scale(0.4862745f, 0.6117647f);
                break;
            default:
                font_print_set_scale(0.5f, 0.5f);
                break;
        }
        switch (i) {
            case 0:
                font_printf(cdisp_get_text(18, language));
                break;
            case 1:
                font_printf(cdisp_get_text(19, language));
                break;
            case 2:
                font_printf(cdisp_get_text(20, language));
                break;
        }
    }
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
}

/* CD_ItemShopDisp (EventFunc of SMD_CUST_ITEM_SHOP, the item shop): the background, the item under the cursor in
 * g_customize_views[0], the tickets, the scroll bar and the list of the items, the frame, help bar and title; without
 * any item the message "There is no item" in a window that slides in from the right and fades in over the first 25
 * frames of the scene. */
/* @orig customize 0x0002B268 */
void cdisp_item_shop_draw(void* arg) {
    CarView* view = &g_customize_views[0];
    FontSprite sprite;
    GXColor window_color = {0xFF, 0xFF, 0xFF, 0xFF};
    s16 first_row;
    s16 last_row;
    f32 bar;
    f32 pos;
    f32 t;
    f32 alpha;

    (void)arg;
    sel_disp_bg(1);
    view->copy_clear = 0;
    view->clear_far = 0;
    view->vp_left = 0.0f;
    view->vp_top = -71.0f;
    view->vp_width = view->sc_width;
    view->vp_height = view->sc_height;
    view->aspect = prog_get_aspect();
    car_view_render_no_copy(view, cdisp_item_shop_view_draw, NULL);
    cdisp_draw_tickets(552, 25, 5, 15, g_game_progress.tickets);

    /* the scroll bar: 5 of the items are shown */
    bar = 5.0f / (f32)g_customize_shop_item_count;
    bar = CDISP_CLAMP01(bar);
    customize_get_visible_rows(&first_row, &last_row, 5);
    pos = ((f32)(first_row + last_row) * 0.5f) / ((f32)g_customize_shop_item_count - 1.0f);
    /* (inlined on the console) */
    cdisp_draw_scroll_bar(594, 250, 10, 16.0f, 152.0f, pos, bar);
    cdisp_item_shop_list(303, 326, 200);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SHOP, 0x10);
    sprite.x = 63.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);

    if (g_customize_shop_item_count == 0) {
        alpha = 1.0f;
        if ((u32)g_submode_frame_count < 25) {
            t = (f32)(u32)g_submode_frame_count / 25.0f;
            sprite_set_global_offset((s32)(320.0f * (alpha - t) * (alpha - t)), 0);
            alpha = t * t;
        } else {
            sprite_set_global_offset(0, 0);
        }
        /* (the global opacity is left set) */
        sprite_set_global_alpha(alpha);
        font_draw_window(&window_color, 320.0f, 240.0f, 300.0f, 100.0f, 0.1f);
        font_print_reset();
        font_print_set_shadow();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_set_pos(320.0f, 240.0f);
        font_print_set_z(0.001f);
        font_print_set_alpha(alpha);
        font_print_set_scale(0.75f, 0.75f);
        font_printf(cdisp_get_text(50, g_customize_work.language));
        sprite_set_global_offset(0, 0);
    }
}

/* Text ids of the module's text table (cdisp_get_text). */
#define CDISP_TEXT_NUM 55

/* .data 0x4648 (strings .data 0x3D50..0x4647): the texts of the garage scenes by language (only English and Japanese
 * are filled in; the comments give the Japanese text). Indices: CDISP_TEXT_* and the ids the scenes pass. */
static const char* const s_texts[CDISP_TEXT_NUM][CUSTOMIZE_LANG_NUM] = {
    /* 0: まじで?\n */
    {"Really?\n", "", "", "", "", "\x82\xDC\x82\xB6\x82\xC5?\n"},
    /* 1: はい\n */
    {"YES\n", "", "", "", "", "\x82\xCD\x82\xA2\n"},
    /* 2: いいえ\n */
    {"NO\n", "", "", "", "", "\x82\xA2\x82\xA2\x82\xA6\n"},
    /* 3: c0x83a4 説明 */
    {"c0x83a4 Help", "c0x83a4", "c0x83a4", "c0x83a4", "c0x83a4", "c0x83a4 \x90\xE0\x96\xBE"},
    /* 4: ガレージ登録できるマシンは、\n(1) パーツで組み立てたオリジナルマシン\n(2) 使用できるキャラクタ専用マシ ... */
    {"Help Msg", "", "", "", "",
     "\x83K\x83\x8C\x81[\x83W\x93o\x98^\x82\xC5\x82\xAB\x82\xE9\x83}\x83V\x83\x93\x82\xCD\x81"
     "A\n(1) \x83p\x81[\x83"
     "c\x82\xC5\x91g\x82\xDD\x97\xA7\x82\xC4\x82\xBD\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93\n(2) "
     "\x8Eg\x97p\x82\xC5\x82\xAB\x82\xE9\x83L\x83\x83\x83\x89\x83N\x83^\x90\xEA\x97p\x83}"
     "\x83V\x83\x93\n\x82\xC6\x82\xC8\x82\xE8\x82\xDC\x82\xB7\x81"
     "B\n\x8D\xC5\x91\xE5%d\x82\xC2\x82\xDC\x82\xC5\x93o\x98^"
     "\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B\n\n\x83K\x83\x8C\x81[\x83W\x93o\x98^\x82\xB5\x82\xBD\x83}\x83V\x83\x93\x82\xCD\x81"
     "A\x83"
     "A\x81[\x83P\x81["
     "\x83h\x94\xC5\x82\xC9\x82\xC4\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xA4"
     "\x81"
     "B\n(\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x91}"
     "\x93\xFC\x82\xB5\x82\xBD\x8F\xEA\x8D\x87\x82\xCC\x82\xDD)"},
    /* 5: パーツを交換してください\n */
    {"You can change colors. ", "", "", "", "",
     "\x83p\x81[\x83"
     "c\x82\xF0\x8C\xF0\x8A\xB7\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\n"},
    /* 6: カラーを変えてください\n */
    {"Help Msg", "", "", "", "",
     "\x83J\x83\x89\x81[\x82\xF0\x95\xCF\x82\xA6\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\n"},
    /* 7: ドライバを選んでください\n */
    {"Help Msg", "", "", "", "",
     "\x83h\x83\x89\x83"
     "C\x83o\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\n"},
    /* 8: ここで買ったくるまはゲーム中に使えるようになります\n */
    {"Help Msg", "", "", "", "",
     "\x82\xB1\x82\xB1\x82\xC5\x94\x83\x82\xC1\x82\xBD\x82\xAD\x82\xE9\x82\xDC\x82\xCD\x83Q\x81["
     "\x83\x80\x92\x86\x82\xC9\x8Eg\x82\xA6\x82\xE9\x82\xE6\x82\xA4\x82\xC9\x82\xC8\x82\xE8\x82\xDC\x82\xB7\n"},
    /* 9: ここでパーツを買ってからパーツカーを組め。\n */
    {"Help Msg", "", "", "", "",
     "\x82\xB1\x82\xB1\x82\xC5\x83p\x81[\x83"
     "c\x82\xF0\x94\x83\x82\xC1\x82\xC4\x82\xA9\x82\xE7\x83p\x81[\x83"
     "c\x83J\x81[\x82\xF0\x91g\x82\xDF\x81"
     "B\n"},
    /* 10: アイテムを買い ゲームをしましょう。\n */
    {"Help Msg", "", "", "", "",
     "\x83"
     "A\x83"
     "C\x83"
     "e\x83\x80\x82\xF0\x94\x83\x82\xA2 \x83Q\x81[\x83\x80\x82\xF0\x82\xB5\x82\xDC\x82\xB5\x82\xE5\x82\xA4\x81"
     "B\n"},
    /* 11: パーツチェンジ\n */
    {"Change Parts\n", "", "", "", "",
     "\x83p\x81[\x83"
     "c\x83`\x83"
     "F\x83\x93\x83W\n"},
    /* 12: カラーチェンジ\n */
    {"Change Color\n", "", "", "", "",
     "\x83J\x83\x89\x81[\x83`\x83"
     "F\x83\x93\x83W\n"},
    /* 13: エンブレムを貼る\n */
    {"Attach\nEmblem\n", "", "", "", "", "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x93\\\x82\xE9\n"},
    /* 14: 登録クリア\n */
    {"Clear\nRegistration\n", "", "", "", "",
     "\x93o\x98^\x83N\x83\x8A\x83"
     "A\n"},
    /* 15: データがありません\n */
    {"No Data\n", "", "", "", "",
     "\x83"
     "f\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\n"},
    /* 16: オリジナルマシンを作成して登録\n */
    {"Create and\nRegister an\nOriginal Machine\n", "", "", "", "",
     "\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93\x82\xF0\x8D\xEC\x90\xAC\x82\xB5\x82\xC4\x93o\x98^\n"},
    /* 17: パイロット専用マシンを登録\n */
    {"Register a\nPilot-Exclusive\nMachine\n", "", "", "", "",
     "\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g\x90\xEA\x97p\x83}\x83V\x83\x93\x82\xF0\x93o\x98^\n"},
    /* 18: パイロット専用マシンを手に入れることができます\n */
    {"Pilot-exclusive machine available!\n", "", "", "", "",
     "\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g\x90\xEA\x97p\x83}"
     "\x83V\x83\x93\x82\xF0\x8E\xE8\x82\xC9\x93\xFC\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82"
     "\xB7\n"},
    /* 19: オリジナルマシン専用パーツを手に入れることができます\n */
    {"Original machine parts available!\n", "", "", "", "",
     "\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93\x90\xEA\x97p\x83p\x81[\x83"
     "c\x82\xF0\x8E\xE8\x82\xC9\x93\xFC\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\n"},
    /* 20: いろいろなアイテムを手に入れることができます\n */
    {"You can get various items\n", "", "", "", "",
     "\x82\xA2\x82\xEB\x82\xA2\x82\xEB\x82\xC8\x83"
     "A\x83"
     "C\x83"
     "e\x83\x80\x82\xF0\x8E\xE8\x82\xC9\x93\xFC\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7"
     "\n"},
    /* 21: アイテム */
    {"Item\n", "", "", "", "",
     "\x83"
     "A\x83"
     "C\x83"
     "e\x83\x80"},
    /* 22: パーツ */
    {"Parts\n", "", "", "", "",
     "\x83p\x81[\x83"
     "c"},
    /* 23: ボディパーツ */
    {"Body Parts\n", "", "", "", "",
     "\x83{\x83"
     "f\x83"
     "B\x83p\x81[\x83"
     "c"},
    /* 24: コックピットパーツ */
    {"Cockpit Parts\n", "", "", "", "",
     "\x83R\x83"
     "b\x83N\x83s\x83"
     "b\x83g\x83p\x81[\x83"
     "c"},
    /* 25: ブースターパーツ */
    {"Booster Parts\n", "", "", "", "",
     "\x83u\x81[\x83X\x83^\x81[\x83p\x81[\x83"
     "c"},
    /* 26: ボディ */
    {"BODY", "", "", "", "",
     "\x83{\x83"
     "f\x83"
     "B"},
    /* 27: グリップ */
    {"GRIP", "", "", "", "",
     "\x83O\x83\x8A\x83"
     "b\x83v"},
    /* 28: コックピット */
    {"COCKPIT", "", "", "", "",
     "\x83R\x83"
     "b\x83N\x83s\x83"
     "b\x83g"},
    /* 29: ブースター */
    {"BOOST", "", "", "", "", "\x83u\x81[\x83X\x83^\x81["},
    /* 30: ブースター */
    {"BOOSTER", "", "", "", "", "\x83u\x81[\x83X\x83^\x81["},
    /* 31: パイロット */
    {"Pilot\n", "", "", "", "",
     "\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g"},
    /* 32: 重量 */
    {"Weight\n", "", "", "", "",
     "\x8F"
     "d\x97\xCA"},
    /* 33: 性能 */
    {"Strength", "", "", "", "", "\x90\xAB\x94\\"},
    /* 34: チケット */
    {"Ticket\n", "", "", "", "",
     "\x83`\x83P\x83"
     "b\x83g"},
    /* 35 */
    {"R", "", "", "", "", "R"},
    /* 36 */
    {"G", "", "", "", "", "G"},
    /* 37 */
    {"B", "", "", "", "", "B"},
    /* 38: パイロットを選んでください。 */
    {"Select a Pilot", "", "", "", "",
     "\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* 39: パーツを選んでください。 */
    {"Select Parts", "", "", "", "",
     "\x83p\x81[\x83"
     "c\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* 40: パーツを買ってください。 */
    {"Buy Parts", "", "", "", "",
     "\x83p\x81[\x83"
     "c\x82\xF0\x94\x83\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* 41: アイテムを買ってください。 */
    {"Buy Items", "", "", "", "",
     "\x83"
     "A\x83"
     "C\x83"
     "e\x83\x80\x82\xF0\x94\x83\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* 42: パイロット専用マシンを登録します。 */
    {"Registering a pilot-specific machine. ", "", "", "", "",
     "\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g\x90\xEA\x97p\x83}\x83V\x83\x93\x82\xF0\x93o\x98^\x82\xB5\x82\xDC\x82\xB7\x81"
     "B"},
    /* 43: ガレージデータに4台までマシンを登録できます。 */
    {"You can register Garage Data for up to four machines. ", "", "", "", "",
     "\x83K\x83\x8C\x81[\x83W\x83"
     "f\x81[\x83^\x82\xC9"
     "4\x91\xE4\x82\xDC\x82\xC5\x83}\x83V\x83\x93\x82\xF0\x93o\x98^\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B"},
    /* 44: マシンを買うことができます。 */
    {"You can buy a machine!", "", "", "", "",
     "\x83}\x83V\x83\x93\x82\xF0\x94\x83\x82\xA4\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B"},
    /* 45: パーツの色を変えることができます。 */
    {"You can change part colors. ", "", "", "", "",
     "\x83p\x81[\x83"
     "c\x82\xCC\x90"
     "F\x82\xF0\x95\xCF\x82\xA6\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B"},
    /* 46: ガレージ */
    {"Garage", "", "", "", "", "\x83K\x83\x8C\x81[\x83W"},
    /* 47: エンブレムエディタ */
    {"Emblem Editor", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x83G\x83"
     "f\x83"
     "B\x83^"},
    /* 48: F-ZEROショップ */
    {"F-ZERO Shop", "", "", "", "",
     "F-ZERO\x83V\x83\x87\x83"
     "b\x83v"},
    /* 49: c0x83adかc0x83b5で項目を選んでください。 */
    {"Use c0x83ad or c0x83b5 to select. ", "", "", "", "",
     "c0x83ad\x82\xA9"
     "c0x83b5\x82\xC5\x8D\x80\x96\xDA\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* 50: アイテムは1つもありません\n */
    {"There is no item", "", "", "", "",
     "\x83"
     "A\x83"
     "C\x83"
     "e\x83\x80\x82\xCD"
     "1\x82\xC2\x82\xE0\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\n"},
    /* 51: ヘルプメッセージ */
    {"Help Message", "Help Message", "Help Mssage", "Help Mssage", "Help Mssage",
     "\x83w\x83\x8B\x83v\x83\x81\x83"
     "b\x83Z\x81[\x83W"},
    /* 52: メモリーカードにアクセス中です。    */
    {"Accessing the Memory Card", "", "", "", "",
     "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83"
     "A\x83N\x83Z\x83X\x92\x86\x82\xC5\x82\xB7\x81"
     "B   "},
    /* 53 */
    {"in Slot A.", "", "", "", "", ""},
    /* 54 */
    {"in Slot B.", "", "", "", "", ""},
};

/* The text `text` of the module's text table in `language`. */
/* @orig customize 0x0002B750 */
const char* cdisp_get_text(s16 text, s16 language) { return s_texts[text][language]; }

/* Called by customize_frame every frame; empty. */
/* @orig customize 0x0002B774 */
void cdisp_frame_update(void) {}

/* Text ids of the top menu buttons (Japanese only: the English names are part of the button images). */
#define CDISP_TEXT_TOP_GARAGE 46 /* "ガレージ" */
#define CDISP_TEXT_TOP_EMBLEM 47 /* "エンブレムエディタ" */
#define CDISP_TEXT_TOP_SHOP 48   /* "F-ZEROショップ" */

/* A button of the top menu (cdisp_top_draw; item 0 garage, 1 emblem editor, 2 F-Zero shop) centred on x, y at depth
 * z: the highlight (pulsing on the chosen button, transparent black otherwise), the tiled frame, the two layers of the
 * title image, the Japanese name, the picture and its frame. Nothing is drawn while the memory card is busy. */
/* @orig customize 0x0002B778 */
void cdisp_top_button(s16 x, s16 y, s16 z, s16 item, s32 chosen) {
    FontSprite sprite;
    s16 left = x - 90;
    s16 top = y - 112;

    if (memcard_get_busy()) {
        return;
    }

    /* the highlight */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x00, 0x12);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    if (chosen == 1) {
        sprite.color.r = CDISP_PULSE(40.0f);
        sprite.color.g = CDISP_PULSE(80.0f);
        sprite.color.b = CDISP_PULSE(80.0f);
    } else {
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    }
    sprite.alpha = 0.5f;
    sprite.scale_x = 20.0f;
    sprite.scale_y = 27.0f;
    sprite_put(&sprite);

    /* the frame */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xA1, 0x09);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)(z - 1);
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_tiled(&sprite, 30, 28, 180, 224);

    /* the title image */
    sprite = g_font_sprite_default;
    switch (item) {
        case 0:
            sprite.id = BITMAP_ID(0x85, 0x06);
            break;
        case 1:
            sprite.id = BITMAP_ID(0x85, 0x04);
            break;
        case 2:
            sprite.id = BITMAP_ID(0x85, 0x08);
            break;
        default:
            sprite.id = BITMAP_ID(0x85, 0x06);
            break;
    }
    sprite.x = (f32)(left + 90);
    sprite.y = (f32)(top + 53);
    sprite.z = (f32)(z - 3);
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put(&sprite);

    /* its second layer, tinted orange and half transparent */
    sprite = g_font_sprite_default;
    switch (item) {
        case 0:
            sprite.id = BITMAP_ID(0x85, 0x07);
            break;
        case 1:
            sprite.id = BITMAP_ID(0x85, 0x05);
            break;
        case 2:
            sprite.id = BITMAP_ID(0x85, 0x09);
            break;
        default:
            sprite.id = BITMAP_ID(0x85, 0x07);
            break;
    }
    sprite.x = (f32)(left + 90);
    sprite.y = (f32)(top + 53);
    sprite.z = (f32)(z - 2);
    sprite.color = (GXColor){0xFF, 0xD0, 0x00, 0x00};
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.alpha = 0.5f;
    sprite_put(&sprite);

    /* the Japanese name */
    if (g_customize_work.language == CUSTOMIZE_LANG_JAPANESE) {
        font_print_reset();
        font_print_set_shadow();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_pos((f32)(left + 90), (f32)(top + 92));
        font_print_set_z((f32)(z - 2));
        switch (item) {
            case 0:
                font_printf(s_texts[CDISP_TEXT_TOP_GARAGE][g_customize_work.language]);
                break;
            case 1:
                font_printf(s_texts[CDISP_TEXT_TOP_EMBLEM][g_customize_work.language]);
                break;
            case 2:
                font_printf(s_texts[CDISP_TEXT_TOP_SHOP][g_customize_work.language]);
                break;
            default:
                font_printf(s_texts[CDISP_TEXT_TOP_GARAGE][g_customize_work.language]);
                break;
        }
    }

    /* the picture */
    sprite = g_font_sprite_default;
    switch (item) {
        case 0:
            sprite.id = BITMAP_ID(0x85, 0x01);
            break;
        case 1:
            sprite.id = BITMAP_ID(0x85, 0x00);
            break;
        case 2:
            sprite.id = BITMAP_ID(0x85, 0x02);
            break;
        default:
            sprite.id = BITMAP_ID(0x85, 0x01);
            break;
    }
    sprite.x = (f32)(left + 90);
    sprite.y = (f32)(top + 154);
    sprite.z = (f32)(z - 3);
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put(&sprite);

    /* its frame */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x00, 0x0C);
    sprite.x = (f32)(left + 90);
    sprite.y = (f32)(top + 154);
    sprite.z = (f32)(z - 2);
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, 136.0f, 100.0f, 8.0f, 8.0f);
}

/* Text ids of the memory card scene. */
#define CDISP_TEXT_CARD_ACCESS 52 /* "Accessing the Memory Card" */
#define CDISP_TEXT_CARD_SLOT_A 53 /* "in Slot A." */
#define CDISP_TEXT_CARD_SLOT_B 54 /* "in Slot B." */
#define CDISP_TEXT_TOP_HELP 49    /* "Use c0x83ad or c0x83b5 to select. " */

/* CustomizeMemcardDisp (EventFunc of the memory card load / save scenes of customize.c): the background, the frame,
 * the title sprite and the title bar "Accessing the Memory Card" - in English with the slot being accessed. */
/* @orig customize 0x0002BFB4 */
void cdisp_memcard_draw(void* arg) {
    char text[0x108];
    FontSprite sprite;
    u8 busy;

    (void)arg;
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_help(0);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x85, 0x03);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 10.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put(&sprite);
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    if (g_language == LANGUAGE_ENGLISH) {
        busy = memcard_get_busy();
        if (busy & 1) {
            sprintf(text, "%s %s", s_texts[CDISP_TEXT_CARD_ACCESS][(s16)g_language],
                    s_texts[CDISP_TEXT_CARD_SLOT_A][(s16)g_language]);
        } else if (busy & 2) {
            sprintf(text, "%s %s", s_texts[CDISP_TEXT_CARD_ACCESS][(s16)g_language],
                    s_texts[CDISP_TEXT_CARD_SLOT_B][(s16)g_language]);
        } else {
            sprintf(text, "%s.", s_texts[CDISP_TEXT_CARD_ACCESS][(s16)g_language]);
        }
    } else {
        sprintf(text, "%s.", s_texts[CDISP_TEXT_CARD_ACCESS][(s16)g_language]);
    }
    sel_disp_title_bar_full(text);
}

/* CustomizeTopDisp (EventFunc of SMD_CUST_MENU, the top menu of the module): the three menu buttons (garage, emblem,
 * shop; 192 pixels apart, the one under CustomizeWork.menu_cursor chosen), the background, frame, help bar, the title
 * sprite and the help text in the title bar. */
/* @orig customize 0x0002C164 */
void cdisp_top_draw(void* arg) {
    FontSprite sprite;
    s16 i;

    (void)arg;
    for (i = 0; i < 3; i++) {
        cdisp_top_button(128 + i * 192, 236, 10, i, g_customize_work.menu_cursor == i);
    }
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x85, 0x03);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 10.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put(&sprite);
    /* (cdisp_get_text inlined on the console) */
    sel_disp_title_bar_full(cdisp_get_text(CDISP_TEXT_TOP_HELP, g_customize_work.language));
}

/* The machine view of the emblem paste editor (CarViewDrawFunc; arg: the SelCustomView of the machine): the camera of
 * cdisp_paste_view_render (s_paste_camera), the menu light, the garage's front turntable slot - its floor (faded while
 * s_paste_frame is negative, not drawn below -1) and the machine (its part models for a machine built from parts)
 * turning on it, with its emblems. */
/* @orig customize 0x0002C290 */
s32 cdisp_paste_view_draw(void* arg) {
    SelCustomView* view = (SelCustomView*)arg;
    SelMachineModel* model = view->model;
    Vec pos;
    Mtx saved;
    f32 angle;
    s16 deg;
    s32 fade;

    mathutil_mtxA_from_lookat_roll(&s_paste_camera.eye, &s_paste_camera.at, 0);
    mathutil_mtxA_to_mtxB();
    cdisp_load_light();

    /* the front slot of the garage turntable (as cdisp_garage_view_draw: slot at 0 degrees) */
    deg = 0;
    pos.y = 0.0f;
    angle = CDISP_DEG_TO_S16 * (f32)deg;
    pos.x = -5.211765f * mathutil_sin((s16)(s32)angle);
    pos.z = -5.211765f * mathutil_sin((s16)((s32)angle + 0x4000));

    /* the floor */
    mathutil_mtxA_from_mtxB();
    pos.y = pos.y - 0.5f;
    mathutil_mtxA_translate(&pos);
    mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE_BACK(g_frame_counter));
    fade = -s_paste_frame;
    fade = fade < 0 ? 0 : (fade > 15 ? 15 : fade);
    avdisp_set_alpha(1.0f - (f32)fade / 15.0f);
    if (s_paste_frame >= -1) {
        /* (inlined on the console) */
        cdisp_draw_floor();
    }
    avdisp_set_alpha(1.0f);

    /* the machine */
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&pos);
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
        mathutil_mtxA_to_mtx(saved);
        sel_machine_disp_draw(model->custom, 0, 1.0f);
        mathutil_mtxA_from_mtx(saved);
        emblem_draw_view(view);
    } else {
        mathutil_mtxA_rotate_y(CDISP_TURN_ANGLE(g_frame_counter));
        car_model_draw(model, 0, model, 0, 4, 1.0f);
        emblem_draw_view(view);
    }
    /* port: the console returns whatever emblem_draw_view left in r3 (car_view_render_no_copy passes it on; the
     * caller does not use it) */
    return 0;
}

/* Renders the machine view of the emblem paste editor into g_customize_views[0] (cdisp_paste_view_draw): the camera
 * moves from eye_start to eye_end over `frames` frames (frame clamped to 0..frames) looking at the origin, and the
 * view slides in from the left / top over the first 10 frames; `rot` (y: the rotation of the slot's emblem, x and z
 * 0) is kept in g_cdisp_paste_rot but not used for the drawing; a machine built from parts gets the custom colours
 * of `machine`. */
/* @orig customize 0x0002C73C */
void cdisp_paste_view_render(CustomMachine* machine, SelCustomView* view, const Vec* eye_start, const Vec* eye_end,
                             const S16Vec* rot, f32 frame, f32 frames) {
    Vec at = {0.0f, 0.0f, 0.0f};
    SelMachineModel* model = view->model;
    CarView* car_view = &g_customize_views[0];
    f32 f;
    f32 t;

    f = frame < 0.0f ? 0.0f : (frame > frames ? frames : frame);
    t = f / frames;
    g_cdisp_paste_rot = *rot;
    s_paste_camera.eye.x = eye_start->x * (1.0f - t) + eye_end->x * t;
    s_paste_camera.eye.y = eye_start->y * (1.0f - t) + eye_end->y * t;
    s_paste_camera.eye.z = eye_start->z * (1.0f - t) + eye_end->z * t;
    s_paste_camera.at = at;
    s_paste_frame = (s32)f;
    car_view->copy_clear = 0;
    car_view->clear_far = 0;
    car_view->vp_left = 14.0f * (f < 0.0f ? 0.0f : (f > 10.0f ? 10.0f : f));
    car_view->vp_top = -99.0f + 4.3f * (f < 0.0f ? 0.0f : (f > frames ? frames : f));
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        machine_color_set_custom(machine);
    }
    car_view_render_no_copy(car_view, cdisp_paste_view_draw, view);
}
