/* editor.c - the drawing area of the emblem editor of the garage module (fze.customize.rel), followed (from 0x17098)
 * by the colour palette of the editor, which comes from another, unnamed source file. See customize/editor.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "customize/editor.h"
#include "customize/emblem.h"
#include "customize/toolkit.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/bitmap.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/relocation.h"
#include "main/sound.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* The drawing area (editor.c)                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* FontSprite.flags anchors. */
#define EDITOR_SPRITE_TOP_LEFT (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define EDITOR_SPRITE_CENTERED (SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* Sound effects (sound_se_play). */
#define EDITOR_SE_CANCEL 0xA9150500u /* B: back to the palette */

/* EditorCanvas.mode */
#define EDITOR_MODE_ACTIVE 0x80000000u /* the drawing area takes the input */
#define EDITOR_MODE_ARMED 0x40000000u  /* Draw / Erase were chosen: the next A press only switches to ..._ACTIVE */
#define EDITOR_MODE_IDLE 0x20000000u   /* the palette has the input */

/* EditorCanvas.focus counts up to this while the drawing area has the input. */
#define EDITOR_FOCUS_MAX 5

/* Draw / Erase record an undo step after this many dots that changed the emblem. */
#define EDITOR_DOTS_PER_RECORD 40

#define EDITOR_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

/* The state of the drawing area (editor.c .bss 0xA23EC). */
typedef struct EditorCanvas {
    /* 0x00 */ u8 page; /* the overlay image of this frame is overlay[(page + 1) % 2]; editor_draw flips it */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ u8* overlay[2];   /* EMBLEM_IMAGE_BYTES each: what the tool would draw (the pen dot under the cursor,
                                    the line / circle / rectangle being drawn), drawn over the emblem */
    /* 0x0C */ u32 mode;         /* EDITOR_MODE_* */
    /* 0x10 */ u8 shape_started; /* line / circle / rectangle: A set the start point (EmblemEditor.start_x / _y) */
    /* 0x11 */ u8 zoom;          /* 1, 2 or 4 */
    /* 0x12 */ u8 chan;          /* the controller port (0) */
    /* 0x13 */ u8 pad_13;
    /* 0x14 */ s16 focus;    /* 0..EDITOR_FOCUS_MAX: rises while the drawing area has the input (the corners of
                                its frame light up), falls while the palette has it */
    /* 0x16 */ u8 dot_count; /* Draw / Erase dots that changed the emblem since the last undo record */
    /* 0x17 */ u8 overlay_x; /* the x offset of the overlay's part shown (times the zoom); never set, so 0 */
    /* 0x18 */ u8 overlay_y; /* ... the y offset */
    /* 0x19 */ u8 pad_19[3];
} EditorCanvas; /* size = 0x1C (console) */

/* The key repeat of the cursor (editor.c .bss 0xA2408). */
typedef struct EditorCursor {
    /* 0x0 */ u8 repeat; /* frames since the cursor last moved: a stick held out moves it every few frames */
    /* 0x1 */ u8 pad_1;
    /* 0x2 */ s16 view_x; /* follows the cursor (never read) */
    /* 0x4 */ s16 view_y;
    /* 0x6 */ u8 pad_6[2];
} EditorCursor; /* size = 0x8 */

static const char s_file_name[] = "editor.c";

/* g_editor_cursor_moved (.bss 0xA23E8): set when the cursor moved, never read. */
u8 g_editor_cursor_moved;
static EditorCanvas s_editor;
static EditorCursor s_editor_cursor;

/* The overlay image of this frame. */
#define EDITOR_OVERLAY (s_editor.overlay[(s_editor.page + 1) % 2])

static void editor_vtx_checker(FontSprite* sprite, FontVertex* vertices);
static void editor_move_cursor(void);
static void editor_draw_grid(s16 x, s16 y);
static void editor_clear_border(u8* image);

/* Sets up the drawing area when the emblem maker (SMD_CUST_EMB_MAKER) starts: the cursor in the middle of the
 * emblem, zoom 1, idle, and two cleared overlay images. */
/* @orig customize 0x0001552C */
void editor_init(void) {
    EmblemEditor* editor = emblem_get_editor();

    editor->cursor_x = EMBLEM_WIDTH / 2;
    editor->cursor_y = EMBLEM_HEIGHT / 2;
    s_editor.zoom = 1;
    s_editor.mode = EDITOR_MODE_IDLE;
    s_editor.dot_count = 0;
    s_editor.page = 0;
    s_editor.overlay[0] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 74);
    s_editor.overlay[1] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 75);
    mem_set_fast(s_editor.overlay[0], 0, EMBLEM_IMAGE_BYTES);
    mem_set_fast(s_editor.overlay[1], 0, EMBLEM_IMAGE_BYTES);
    s_editor_cursor.repeat = 0;
}

/* A tool other than Draw / Erase was chosen in the palette (toolkit_input). */
/* @orig customize 0x0001560C */
void editor_activate(void) { s_editor.mode = EDITOR_MODE_ACTIVE; }

/* Draw / Erase were chosen in the palette (toolkit_input). */
/* @orig customize 0x00015620 */
void editor_activate_brush(void) {
    s_editor.shape_started = FALSE;
    s_editor.mode = EDITOR_MODE_ARMED;
}

/* Frees the two overlay images of the drawing area when the emblem maker (SMD_CUST_EMB_MAKER) ends. */
/* @orig customize 0x0001563C */
void editor_free(void) {
    alloc_free(g_main_heap, s_editor.overlay[0], s_file_name, 113);
    alloc_free(g_main_heap, s_editor.overlay[1], s_file_name, 114);
}

/* TOOLKIT_TOOL_ZOOM (toolkit_tool_zoom). */
/* @orig customize 0x000156A8 */
void editor_next_zoom(void) {
    s_editor.zoom *= 2;
    if (s_editor.zoom > 6) {
        s_editor.zoom = 1;
    }
}

/* "emblem_maker_calc" while the palette is closed: moves the cursor, runs the tool on A, picks the colour under the
 * cursor on X, draws the overlay (the pen dot, or the shape from its start point to the cursor) and goes back to the
 * palette on B. */
/* @orig customize 0x000156D0 */
void editor_update(void) {
    EmblemEditor* editor = emblem_get_editor();
    u8* image;
    GXColor color;

    mem_set_fast(EDITOR_OVERLAY, 0, EMBLEM_IMAGE_BYTES);

    if (!(s_editor.mode & EDITOR_MODE_IDLE)) {
        if (toolkit_get_tool() == TOOLKIT_TOOL_ROTATE || toolkit_get_tool() == TOOLKIT_TOOL_INVERT) {
            editor->tool = toolkit_get_tool();
        } else {
            editor_move_cursor();
        }

        /* Draw / Erase: the first A press only starts drawing */
        if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_A) && (s_editor.mode & EDITOR_MODE_ARMED)) {
            editor = emblem_get_editor();
            image = editor->image;
            editor->image = EDITOR_OVERLAY;
            editor->color = emb_palette_get_color();
            g_toolkit_tool_funcs[TOOLKIT_TOOL_DRAW](editor);
            editor->image = image;
            s_editor.mode = EDITOR_MODE_ACTIVE;
            return;
        }

        /* Draw / Erase: A draws a dot of the pen; every EDITOR_DOTS_PER_RECORD dots an undo step is recorded */
        if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_A) && (s_editor.mode & EDITOR_MODE_ACTIVE)) {
            switch (editor->tool) {
                case TOOLKIT_TOOL_ERASE:
                    editor->color = emb_palette_get_color();
                    g_toolkit_tool_funcs[editor->tool](editor);
                    if (s_editor.dot_count > EDITOR_DOTS_PER_RECORD - 1) {
                        editor->flags |= EMBLEM_EDITOR_FLAG_RECORD;
                        emblem_history_record();
                        s_editor.dot_count = 0;
                    } else if (!emblem_history_is_unchanged()) {
                        s_editor.dot_count++;
                    }
                    break;
                case TOOLKIT_TOOL_DRAW:
                    editor->color = emb_palette_get_color();
                    g_toolkit_tool_funcs[editor->tool](editor);
                    if (s_editor.dot_count > EDITOR_DOTS_PER_RECORD - 1) {
                        editor->flags |= EMBLEM_EDITOR_FLAG_RECORD;
                        emblem_history_record();
                        s_editor.dot_count = 0;
                    } else if (!emblem_history_is_unchanged()) {
                        s_editor.dot_count++;
                    }
                    return;
            }
        }

        /* Fill on A; the shapes: the first A sets the start point, the second one draws the shape */
        if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_A) && (s_editor.mode & EDITOR_MODE_ACTIVE)) {
            editor->color = emb_palette_get_color();
            switch (editor->tool) {
                case TOOLKIT_TOOL_FILL:
                    g_toolkit_tool_funcs[editor->tool](editor);
                    emblem_history_record();
                    break;
                case TOOLKIT_TOOL_LINE:
                case TOOLKIT_TOOL_CIRCLE:
                case TOOLKIT_TOOL_RECT:
                case TOOLKIT_TOOL_FILL_CIRCLE:
                case TOOLKIT_TOOL_FILL_RECT:
                    if (!s_editor.shape_started) {
                        editor->start_x = editor->cursor_x;
                        editor->start_y = editor->cursor_y;
                        s_editor.shape_started = TRUE;
                    } else {
                        s_editor.shape_started = FALSE;
                        DCInvalidateRange(EDITOR_OVERLAY, EMBLEM_IMAGE_BYTES);
                        g_toolkit_tool_funcs[editor->tool](editor);
                        DCStoreRange(EDITOR_OVERLAY, EMBLEM_IMAGE_BYTES);
                        emblem_history_record();
                    }
                    break;
            }
        }

        /* Rotate Emblem: left / right (control pad or stick) turn it */
        if (editor->tool == TOOLKIT_TOOL_ROTATE) {
            if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_LEFT) ||
                (g_pad_buttons[s_editor.chan].stick_pressed & PAD_STICK_LEFT)) {
                editor->dirs |= EMBLEM_DIR_LEFT;
            }
            if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_RIGHT) ||
                (g_pad_buttons[s_editor.chan].stick_pressed & PAD_STICK_RIGHT)) {
                editor->dirs |= EMBLEM_DIR_RIGHT;
            }
            g_toolkit_tool_funcs[toolkit_get_tool()](editor);
        }
        /* Invert Emblem: left / right mirror it horizontally, up / down vertically */
        if (editor->tool == TOOLKIT_TOOL_INVERT) {
            if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_LEFT) ||
                (g_pad_buttons[s_editor.chan].stick_pressed & PAD_STICK_LEFT)) {
                editor->dirs |= EMBLEM_DIR_LEFT;
            }
            if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_RIGHT) ||
                (g_pad_buttons[s_editor.chan].stick_pressed & PAD_STICK_RIGHT)) {
                editor->dirs |= EMBLEM_DIR_RIGHT;
            }
            if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_UP) ||
                (g_pad_buttons[s_editor.chan].stick_pressed & PAD_STICK_UP)) {
                editor->dirs |= EMBLEM_DIR_UP;
            }
            if ((g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_DOWN) ||
                (g_pad_buttons[s_editor.chan].stick_pressed & PAD_STICK_DOWN)) {
                editor->dirs |= EMBLEM_DIR_DOWN;
            }
            g_toolkit_tool_funcs[toolkit_get_tool()](editor);
        }
    }

    /* X: the pen takes the colour under the cursor (unless it is transparent) */
    if (g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_X) {
        color = toolkit_pick_color(editor->image, editor->cursor_x, editor->cursor_y);
        editor->color = color;
        if (color.a != 0) {
            emb_palette_begin_pick();
            emb_palette_set_color(color);
        }
    }

    /* the overlay: the shape being drawn (filled ones as outlines), else the pen dot under the cursor */
    switch (editor->tool) {
        case TOOLKIT_TOOL_LINE:
        case TOOLKIT_TOOL_CIRCLE:
        case TOOLKIT_TOOL_RECT:
        case TOOLKIT_TOOL_FILL_CIRCLE:
        case TOOLKIT_TOOL_FILL_RECT:
            if (s_editor.shape_started) {
                image = editor->image;
                editor->image = EDITOR_OVERLAY;
                editor->color = emb_palette_get_color();
                DCInvalidateRange(EDITOR_OVERLAY, EMBLEM_IMAGE_BYTES);
                if (editor->tool == TOOLKIT_TOOL_FILL_CIRCLE) {
                    g_toolkit_tool_funcs[TOOLKIT_TOOL_CIRCLE](editor);
                } else if (editor->tool == TOOLKIT_TOOL_FILL_RECT) {
                    g_toolkit_tool_funcs[TOOLKIT_TOOL_RECT](editor);
                } else {
                    g_toolkit_tool_funcs[editor->tool](editor);
                }
                editor_clear_border(EDITOR_OVERLAY);
                DCStoreRange(EDITOR_OVERLAY, EMBLEM_IMAGE_BYTES);
                editor->image = image;
            } else {
                editor->color = emb_palette_get_color();
                image = editor->image;
                editor->image = EDITOR_OVERLAY;
                g_toolkit_tool_funcs[TOOLKIT_TOOL_DRAW](editor);
                editor->image = image;
            }
            break;
        default:
            image = editor->image;
            editor->color = emb_palette_get_color();
            editor->image = EDITOR_OVERLAY;
            g_toolkit_tool_funcs[TOOLKIT_TOOL_DRAW](editor);
            editor->image = image;
            break;
    }

    /* B: drops the shape being drawn, else back to the palette */
    if (g_pad_buttons[s_editor.chan].pressed & PAD_BUTTON_B) {
        sound_se_play(EDITOR_SE_CANCEL);
        switch (editor->tool) {
            case TOOLKIT_TOOL_LINE:
            case TOOLKIT_TOOL_CIRCLE:
            case TOOLKIT_TOOL_RECT:
            case TOOLKIT_TOOL_FILL_CIRCLE:
            case TOOLKIT_TOOL_FILL_RECT:
                if (!s_editor.shape_started) {
                    s_editor.shape_started = FALSE;
                    s_editor.mode = EDITOR_MODE_IDLE;
                    toolkit_open();
                } else {
                    s_editor.shape_started = FALSE;
                }
                break;
            case TOOLKIT_TOOL_DRAW:
            case TOOLKIT_TOOL_ERASE:
            case TOOLKIT_TOOL_ROTATE:
            case TOOLKIT_TOOL_INVERT:
                emblem_history_record();
                /* fall through */
            default:
                s_editor.shape_started = FALSE;
                s_editor.mode = EDITOR_MODE_IDLE;
                toolkit_select();
                break;
        }
    }
    editor->dirs = 0;
}

/* "emblem_maker_disp": the drawing area - the checkerboard, the frame, the grid (Y), the cursor, the emblem (the part
 * around the cursor, enlarged by the zoom) and the overlay over it (pulsing while the drawing area has the input), and
 * the emblem at its real size with its overlay right of the palette. */
/* @orig customize 0x00015F44 */
void editor_draw(s16 frame) {
    EmblemEditor* editor;
    FontSprite sprite;
    GXColor color;
    s32 focus;
    s16 view_x;
    s16 view_y;
    s16 half;
    u8 pulse;
    u8 ofs_x;
    u8 ofs_y;

    (void)frame;
    editor = emblem_get_editor();
    if (s_editor.mode & EDITOR_MODE_IDLE) {
        focus = s_editor.focus - 1;
        s_editor.focus = EDITOR_CLAMP(focus, 0, EDITOR_FOCUS_MAX);
    } else {
        focus = s_editor.focus + 1;
        s_editor.focus = EDITOR_CLAMP(focus, 0, EDITOR_FOCUS_MAX);
    }

    /* the part of the emblem shown: EMBLEM_WIDTH / zoom pixels around the cursor, kept inside the emblem */
    view_x = editor->cursor_x;
    view_y = editor->cursor_y;
    half = EMBLEM_WIDTH / s_editor.zoom / 2;
    if (view_x - half < 0) {
        view_x = half;
    } else if (view_x + half >= EMBLEM_WIDTH) {
        view_x = EMBLEM_WIDTH - half;
    }
    if (view_y - half < 0) {
        view_y = half;
    } else if (view_y + half >= EMBLEM_HEIGHT) {
        view_y = EMBLEM_HEIGHT - half;
    }

    /* an invisible sprite whose vertex function draws the checkerboard behind the emblem */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x3A);
    sprite.x = 192.0f;
    sprite.y = 105.0f;
    sprite.z = 90.0f;
    sprite.scale_x = 32.0f;
    sprite.scale_y = 32.0f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | EDITOR_SPRITE_CENTERED;
    sprite.alpha = 0.0f;
    sprite.vertex_func = editor_vtx_checker;
    sprite_put(&sprite);

    /* the frame, its right half mirrored */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x07);
    sprite.x = 184.0f;
    sprite.y = 86.0f;
    sprite.z = 100.0f;
    sprite.flags = EDITOR_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite.x = (f32)(bitmap_get_width(sprite.id) + 184);
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    if (editor->flags & EMBLEM_EDITOR_FLAG_GRID) {
        editor_draw_grid(192, 105);
    }

    /* the four corners of the frame, brighter while the drawing area has the input */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x05);
    sprite.x = 175.0f;
    sprite.y = 88.0f;
    sprite.z = 90.0f;
    sprite.flags = EDITOR_SPRITE_TOP_LEFT;
    sprite.alpha = 0.5f + s_editor.focus / 10.0f;
    sprite_put(&sprite);
    sprite.x = 420.0f;
    sprite.y = 88.0f;
    sprite.z = 90.0f;
    sprite.flags = SPRITE_FLAG_FLIP_U | EDITOR_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite.x = 175.0f;
    sprite.y = 334.0f;
    sprite.z = 90.0f;
    sprite.flags = SPRITE_FLAG_FLIP_V | EDITOR_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite.x = 420.0f;
    sprite.y = 334.0f;
    sprite.z = 90.0f;
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    /* the cursor (an emblem pixel is 4 * zoom screen pixels) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x03);
    sprite.x = (f32)(s_editor.zoom * (editor->cursor_x - view_x + half) * 4 + s_editor.zoom * 2 + 202);
    sprite.y = (f32)(s_editor.zoom * (editor->cursor_y - view_y + half) * 4 + s_editor.zoom * 2 + 94);
    sprite.z = 29.0f;
    sprite.flags = EDITOR_SPRITE_CENTERED;
    sprite_put(&sprite);

    GXInvalidateTexAll();

    /* the emblem */
    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 232.0f;
    sprite.z = 50.0f;
    sprite.scale_y = sprite.scale_x = 4.0f * s_editor.zoom;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | EDITOR_SPRITE_CENTERED;
    sprite.vertex_func = sprite_vtx_pixels_point;
    if (s_editor.zoom > 1) {
        sprite_set_sub_image_sized(&sprite, (s16)(view_x - half), (s16)(view_y - half), (s16)(half * 2),
                                   (s16)(half * 2), EMBLEM_WIDTH, EMBLEM_HEIGHT);
    }
    sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_WIDTH, EMBLEM_HEIGHT, editor->image);

    /* the emblem at its real size */
    sprite = g_font_sprite_default;
    sprite.x = 480.0f;
    sprite.y = 92.0f;
    sprite.z = 50.0f;
    sprite.scale_x = 1.0f;
    sprite.scale_y = 1.0714285f;
    sprite.flags = EDITOR_SPRITE_TOP_LEFT;
    sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_WIDTH, EMBLEM_HEIGHT, editor->image);

    /* the overlay: while the drawing area has the input it pulses (darker unless the pen is black, lighter unless it
     * is white; a 2 second cycle) */
    color = emb_palette_get_color();
    ofs_x = s_editor.overlay_x * s_editor.zoom;
    ofs_y = s_editor.overlay_y * s_editor.zoom;
    pulse = (u8)(s32)(64.0f * (1.0f + mathutil_sin((s16)(s32)(65535.0f * ((u32)g_frame_counter % 120) / 119.0f))));

    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 232.0f;
    sprite.z = 30.0f;
    sprite.scale_y = sprite.scale_x = 4.0f * s_editor.zoom;
    sprite.flags = EDITOR_SPRITE_CENTERED; /* (the vertex function is set but not enabled) */
    sprite.vertex_func = sprite_vtx_pixels_point;
    if (!(s_editor.mode & EDITOR_MODE_IDLE)) {
        if (color.r >= 8 || color.g >= 8 || color.b >= 8) {
            sprite.color.r = sprite.color.g = sprite.color.b = 255 - pulse;
        }
        if (color.r < 248 || color.g < 248 || color.b < 248) {
            sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = pulse;
        }
    } else {
        sprite.color.r = sprite.color.g = sprite.color.b = 255;
        sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = 0;
    }
    if (s_editor.zoom > 1) {
        sprite_set_sub_image_sized(&sprite, (s16)(ofs_x + (view_x - half)), (s16)(ofs_y + (view_y - half)),
                                   (s16)(half * 2), (s16)(half * 2), EMBLEM_WIDTH, EMBLEM_HEIGHT);
    }
    sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_WIDTH, EMBLEM_HEIGHT, EDITOR_OVERLAY);

    /* the overlay over the emblem at its real size (pulsing twice as strongly) */
    sprite = g_font_sprite_default;
    sprite.x = 480.0f;
    sprite.y = 92.0f;
    sprite.z = 30.0f;
    sprite.scale_x = 1.0f;
    sprite.scale_y = 1.0714285f;
    sprite.flags = EDITOR_SPRITE_TOP_LEFT;
    if (!(s_editor.mode & EDITOR_MODE_IDLE)) {
        sprite.color.r = sprite.color.g = sprite.color.b = 255 - pulse * 2;
        sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = pulse * 2;
    } else {
        sprite.color.r = sprite.color.g = sprite.color.b = 255;
        sprite.color.b = 0; /* (the original clears color.b here, not color_add.b: the idle overlay is yellow) */
        sprite.color_add.g = sprite.color_add.r = 0;
    }
    sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_WIDTH, EMBLEM_HEIGHT, EDITOR_OVERLAY);

    s_editor.page = (s_editor.page + 1) % 2;
}

/* Vertex function of the invisible sprite editor_draw puts behind the emblem: draws the checkerboard that shows through
 * its transparent pixels (cells of 2 x 2 emblem pixels, starting at the sprite's position; in the 16:9 modes the
 * outer columns are left out). */
/* @orig customize 0x0001683C */
static void editor_vtx_checker(FontSprite* sprite, FontVertex* vertices) {
    GXColor dark = {0x00, 0x00, 0x00, 0x64};
    GXColor light = {0x37, 0x37, 0x37, 0x64};
    s16 x;
    s16 y;
    s16 size;
    s16 margin;
    u8 row;
    u8 col;

    (void)vertices;
    x = (s16)sprite->x;
    y = (s16)sprite->y;
    size = s_editor.zoom * 8;
    margin = 0;
    if (prog_is_wide_screen()) {
        margin = 4 / s_editor.zoom;
    }
    draw2d_begin();
    for (row = 0; row < 256 / size; row++) {
        for (col = (u8)margin; col < 256 / size - margin; col++) {
            if ((row % 2) ^ (col % 2)) {
                draw2d_rect_fill((s16)(x + size * col), (s16)(y + size * row), size, size, &dark);
            } else {
                draw2d_rect_fill((s16)(x + size * col), (s16)(y + size * row), size, size, &light);
            }
        }
    }
    draw2d_end();
    sprite_setup_gx();
}

/* Moves the cursor with the control stick (the further it is pushed, the faster; slower while zoomed in) or the
 * control pad (key repeat), inside the emblem without its border pixels. */
/* @orig customize 0x000169B8 */
static void editor_move_cursor(void) {
    EmblemEditor* editor;
    f32 stick_x;
    f32 stick_y;
    s32 pos;
    s16 half;
    u8 moved = FALSE;

    editor = emblem_get_editor();
    stick_x = g_pad_analog_f[s_editor.chan].stick_x;
    stick_y = g_pad_analog_f[s_editor.chan].stick_y;
    s_editor_cursor.repeat++;

    /* Left / right: faster the further the stick is pushed, slower while zoomed in; the control pad uses key repeat. */
    if ((stick_x < -0.25f && s_editor_cursor.repeat % (s_editor.zoom + 6) == 0) ||
        (stick_x < -0.6f && s_editor_cursor.repeat % (s_editor.zoom + 4) == 0) ||
        (stick_x < -0.95f && s_editor_cursor.repeat % 4 == 0) ||
        (g_pad_buttons[s_editor.chan].repeat & PAD_BUTTON_LEFT)) {
        moved = TRUE;
        pos = editor->cursor_x - 1;
        editor->cursor_x = EDITOR_CLAMP(pos, 1, EMBLEM_WIDTH - 2);
        g_editor_cursor_moved = TRUE;
    } else if ((stick_x > 0.25f && s_editor_cursor.repeat % (s_editor.zoom + 6) == 0) ||
               (stick_x > 0.6f && s_editor_cursor.repeat % (s_editor.zoom + 4) == 0) ||
               (stick_x > 0.95f && s_editor_cursor.repeat % 4 == 0) ||
               (g_pad_buttons[s_editor.chan].repeat & PAD_BUTTON_RIGHT)) {
        moved = TRUE;
        pos = editor->cursor_x + 1;
        editor->cursor_x = EDITOR_CLAMP(pos, 1, EMBLEM_WIDTH - 2);
        g_editor_cursor_moved = TRUE;
    }

    /* Up / down the same way. */
    if ((stick_y > 0.25f && s_editor_cursor.repeat % (s_editor.zoom + 6) == 0) ||
        (stick_y > 0.6f && s_editor_cursor.repeat % (s_editor.zoom + 4) == 0) ||
        (stick_y > 0.95f && s_editor_cursor.repeat % 4 == 0) || (g_pad_buttons[s_editor.chan].repeat & PAD_BUTTON_UP)) {
        moved = TRUE;
        pos = editor->cursor_y - 1;
        editor->cursor_y = EDITOR_CLAMP(pos, 1, EMBLEM_HEIGHT - 2);
        g_editor_cursor_moved = TRUE;
    } else if ((stick_y < -0.25f && s_editor_cursor.repeat % (s_editor.zoom + 6) == 0) ||
               (stick_y < -0.6f && s_editor_cursor.repeat % (s_editor.zoom + 4) == 0) ||
               (stick_y < -0.95f && s_editor_cursor.repeat % 4 == 0) ||
               (g_pad_buttons[s_editor.chan].repeat & PAD_BUTTON_DOWN)) {
        moved = TRUE;
        pos = editor->cursor_y + 1;
        editor->cursor_y = EDITOR_CLAMP(pos, 1, EMBLEM_HEIGHT - 2);
        g_editor_cursor_moved = TRUE;
    }

    if (moved) {
        s_editor_cursor.repeat = 1;
    }

    /* The view position follows the cursor (it is never read). */
    half = EMBLEM_WIDTH / s_editor.zoom / 2;
    if (s_editor_cursor.view_x + half / 2 < EMBLEM_WIDTH - 1 || s_editor_cursor.view_x - half / 2 > 0) {
        s_editor_cursor.view_x = editor->cursor_x;
    }
    if (s_editor_cursor.view_y + half / 2 < EMBLEM_HEIGHT - 1 || s_editor_cursor.view_y - half / 2 > 0) {
        s_editor_cursor.view_y = editor->cursor_y;
    }

    editor->tool = toolkit_get_tool();
}

/* The grid over the emblem (EMBLEM_EDITOR_FLAG_GRID, Y): thin white lines between the cells of 64 / zoom screen
 * pixels (x and y are not used: the drawing area is at (192, 105)). */
/* @orig customize 0x00016E14 */
static void editor_draw_grid(s16 x, s16 y) {
    FontSprite sprite;
    u16 cell;
    u8 lines;
    u8 i;

    (void)x;
    (void)y;
    cell = EMBLEM_WIDTH / s_editor.zoom;
    lines = 256 / cell - 1;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 0x0C);
    sprite.z = 28.0f;
    sprite.color_add.r = 0xFF;
    sprite.color_add.g = 0xFF;
    sprite.color_add.b = 0xFF;
    sprite.color_add.a = 0xFF;
    sprite.flags = EDITOR_SPRITE_TOP_LEFT;
    for (i = 0; i < lines; i++) {
        /* vertical */
        sprite.x = (f32)((i + 1) * cell + 191);
        sprite.y = 105.0f;
        sprite.scale_x = 0.06f;
        sprite.scale_y = 10.68f;
        sprite_put(&sprite);
        /* horizontal (a few in the middle thinner) */
        sprite.x = 192.0f;
        sprite.y = (f32)((i + 1) * cell + 104);
        sprite.scale_x = 10.68f;
        if (i >= lines / 2 && i < lines / 2 + 5) {
            sprite.scale_y = 0.04f;
        } else {
            sprite.scale_y = 0.06f;
        }
        sprite_put(&sprite);
    }
}

/* Clears the border pixels of an overlay image (a shape may reach them; the cursor cannot). */
/* @orig customize 0x00016FD0 */
static void editor_clear_border(u8* image) {
    GXColor clear = {0x00, 0x00, 0x00, 0x00};
    u32 i;

    for (i = 0; i < EMBLEM_WIDTH; i++) {
        emblem_set_pixel(image, (s16)i, 0, clear);
        emblem_set_pixel(image, (s16)i, EMBLEM_HEIGHT - 1, clear);
    }
    for (i = 0; i < EMBLEM_HEIGHT; i++) {
        emblem_set_pixel(image, 0, (s16)i, clear);
        emblem_set_pixel(image, EMBLEM_WIDTH - 1, (s16)i, clear);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* The colour palette (from 0x17098: another source file without a name string, see editor.h)     */
/* ---------------------------------------------------------------------------------------------- */

/* FontSprite.flags anchor of all the palette's sprites. */
#define EMB_PALETTE_SPRITE_TOP_LEFT (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* The colour grid. */
#define EMB_PALETTE_COLUMNS 4
#define EMB_PALETTE_ROWS 4
#define EMB_PALETTE_COLOR_NUM (EMB_PALETTE_COLUMNS * EMB_PALETTE_ROWS)

/* The R / G / B sliders (EmbPalette.cursor while EMB_PALETTE_MODE_RGB). */
#define EMB_PALETTE_SLIDER_NUM 3

/* EmbPalette.mode */
#define EMB_PALETTE_MODE_RGB 0x80000000u    /* the cursor is on the sliders */
#define EMB_PALETTE_MODE_GRID 0x40000000u   /* the cursor is on the colour grid */
#define EMB_PALETTE_MODE_PICKED 0x20000000u /* the pen colour came from outside (emb_palette_begin_pick): the sliders follow it */

/* Sound effects (sound_se_play). */
#define EMB_PALETTE_SE_CURSOR 0xA9150600u /* the cursor moved */
#define EMB_PALETTE_SE_VALUE 0xA9150700u  /* a slider value changed */

#define EMB_PALETTE_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

/* The state of the palette (.bss 0xA2410). */
typedef struct EmbPalette {
    /* 0x00 */ GXColor prev;    /* the colour the preview blends from */
    /* 0x04 */ GXColor color;   /* the pen colour */
    /* 0x08 */ u32 mode;        /* EMB_PALETTE_MODE_* */
    /* 0x0C */ u8 cursor;       /* EMB_PALETTE_MODE_GRID: the colour (row * EMB_PALETTE_COLUMNS + column); else the
                                   slider (0 R, 1 G, 2 B) */
    /* 0x0D */ u8 chan;         /* the controller port (0) */
    /* 0x0E */ s16 grid_cursor; /* the grid cursor while the sliders have the cursor */
    /* 0x10 */ u16 rgb[EMB_PALETTE_SLIDER_NUM]; /* the slider values 0..255 */
    /* 0x16 */ u16 alpha;                       /* 0xFF, never read */
    /* 0x18 */ s16 rgb_fade; /* 0..10: the frame of the sliders lights up while they have the cursor */
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ f32 blend; /* 0..1: the preview blends from prev to the colour (+0.1 per frame) */
    /* 0x20 */ s16 hold;  /* frames the C stick has been held far left / right on a slider: it speeds up */
    /* 0x22 */ u8 pad_22[6];
} EmbPalette; /* size = 0x28 */

/* The colours of the grid (.data 0x35C0). */
static const GXColor s_emb_palette_colors[EMB_PALETTE_COLOR_NUM] = {
    {0xED, 0x1C, 0x24, 0xFF}, {0xF7, 0x94, 0x1D, 0xFF}, {0xFF, 0xF2, 0x00, 0xFF}, {0x8D, 0xC6, 0x3F, 0xFF},
    {0x39, 0xB5, 0x4A, 0xFF}, {0x00, 0xAE, 0xEF, 0xFF}, {0x00, 0x54, 0xA6, 0xFF}, {0x66, 0x2D, 0x91, 0xFF},
    {0xEC, 0x00, 0x8C, 0xFF}, {0x9E, 0x0B, 0x0E, 0xFF}, {0x82, 0x7B, 0x00, 0xFF}, {0x00, 0x5E, 0x20, 0xFF},
    {0x00, 0x36, 0x63, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, {0x81, 0x81, 0x81, 0xFF}, {0x00, 0x00, 0x00, 0xFF},
};

static EmbPalette s_emb_palette;

static void emb_palette_input(void);

/* Resets the palette when the emblem maker starts: the cursor on the first grid colour, which becomes the pen
 * colour; the sliders at 0. */
/* @orig customize 0x00017098 */
void emb_palette_init(void) {
    s_emb_palette.mode = EMB_PALETTE_MODE_GRID;
    s_emb_palette.cursor = 0;
    s_emb_palette.color = s_emb_palette_colors[s_emb_palette.cursor];
    s_emb_palette.rgb[0] = 0;
    s_emb_palette.rgb[1] = 0;
    s_emb_palette.rgb[2] = 0;
    s_emb_palette.alpha = 0xFF;
    s_emb_palette.hold = 0;
}

/* The palette's update: its input (emb_palette_input). emblem_maker_calc calls it while none of the toolkit's
 * save, load, clear, quit and sample tools runs. */
/* @orig customize 0x000170E0 */
void emb_palette_update(void) { emb_palette_input(); }

/* The palette's input (C stick): on the colour grid it moves the cursor (up from the top row to the sliders, onto B)
 * and makes the colour under it the pen colour; on the sliders up / down choose one (down from B back to the grid)
 * and left / right change its value (key repeat, then faster and faster while held far). */
/* @orig customize 0x00017100 */
static void emb_palette_input(void) {
    s32 value;
    s16 old;
    s16 step;

    /* The colour grid. */
    if (s_emb_palette.mode & EMB_PALETTE_MODE_GRID) {
        /* Up: one row up, or from the top row to the sliders. */
        if (g_pad_buttons[s_emb_palette.chan].stick_repeat & PAD_SUBSTICK_UP) {
            if (s_emb_palette.cursor - EMB_PALETTE_COLUMNS < 0) {
                /* from the top row to the sliders: the pen takes the slider colour */
                s_emb_palette.color.r = s_emb_palette.rgb[0];
                s_emb_palette.color.g = s_emb_palette.rgb[1];
                s_emb_palette.color.b = s_emb_palette.rgb[2];
                s_emb_palette.prev = s_emb_palette_colors[s_emb_palette.cursor];
                sound_se_play(EMB_PALETTE_SE_CURSOR);
                s_emb_palette.grid_cursor = s_emb_palette.cursor;
                s_emb_palette.cursor = EMB_PALETTE_SLIDER_NUM - 1;
                s_emb_palette.mode = EMB_PALETTE_MODE_RGB;
                s_emb_palette.blend = 0.0f;
            } else {
                /* Otherwise one row up; that colour becomes the pen colour. */
                s_emb_palette.mode = EMB_PALETTE_MODE_GRID;
                s_emb_palette.prev = s_emb_palette_colors[s_emb_palette.cursor];
                sound_se_play(EMB_PALETTE_SE_CURSOR);
                s_emb_palette.cursor -= EMB_PALETTE_COLUMNS;
                s_emb_palette.blend = 0.0f;
                emb_palette_set_color(s_emb_palette_colors[s_emb_palette.cursor]);
            }
        }
        /* Down: one row down (not past the bottom row); the colour under the cursor becomes the pen colour. */
        if (g_pad_buttons[s_emb_palette.chan].stick_repeat & PAD_SUBSTICK_DOWN) {
            if (s_emb_palette.cursor + EMB_PALETTE_COLUMNS < EMB_PALETTE_COLOR_NUM) {
                s_emb_palette.mode = EMB_PALETTE_MODE_GRID;
                s_emb_palette.prev = s_emb_palette_colors[s_emb_palette.cursor];
                sound_se_play(EMB_PALETTE_SE_CURSOR);
                s_emb_palette.cursor += EMB_PALETTE_COLUMNS;
                s_emb_palette.blend = 0.0f;
            }
            emb_palette_set_color(s_emb_palette_colors[s_emb_palette.cursor]);
        }
        /* Left: one column left (not past the grid's edge); the colour under the cursor becomes the pen colour. */
        if (g_pad_buttons[s_emb_palette.chan].stick_repeat & PAD_SUBSTICK_LEFT) {
            if (s_emb_palette.cursor % EMB_PALETTE_COLUMNS != 0) {
                s_emb_palette.mode = EMB_PALETTE_MODE_GRID;
                s_emb_palette.prev = s_emb_palette_colors[s_emb_palette.cursor];
                sound_se_play(EMB_PALETTE_SE_CURSOR);
                s_emb_palette.blend = 0.0f;
                s_emb_palette.cursor--;
            }
            emb_palette_set_color(s_emb_palette_colors[s_emb_palette.cursor]);
        }
        /* Right: one column right (not past the grid's edge); the colour under the cursor becomes the pen colour. */
        if (g_pad_buttons[s_emb_palette.chan].stick_repeat & PAD_SUBSTICK_RIGHT) {
            if (s_emb_palette.cursor % EMB_PALETTE_COLUMNS != EMB_PALETTE_COLUMNS - 1) {
                s_emb_palette.mode = EMB_PALETTE_MODE_GRID;
                s_emb_palette.prev = s_emb_palette_colors[s_emb_palette.cursor];
                sound_se_play(EMB_PALETTE_SE_CURSOR);
                s_emb_palette.blend = 0.0f;
                s_emb_palette.cursor++;
            }
            emb_palette_set_color(s_emb_palette_colors[s_emb_palette.cursor]);
        }
    } else {
        /* Not on the grid: the sliders. */
        /* Up: the slider above (none above R); the pen takes the slider colour. */
        if (g_pad_buttons[s_emb_palette.chan].stick_repeat & PAD_SUBSTICK_UP) {
            GXColor color = {0x00, 0x00, 0x00, 0xFF};

            s_emb_palette.hold = 0;
            if (s_emb_palette.cursor - 1 >= 0) {
                s_emb_palette.mode = EMB_PALETTE_MODE_RGB;
                sound_se_play(EMB_PALETTE_SE_CURSOR);
                s_emb_palette.cursor--;
            }
            color.r = s_emb_palette.rgb[0];
            color.g = s_emb_palette.rgb[1];
            color.b = s_emb_palette.rgb[2];
            emb_palette_set_color(color);
        }
        /* Down: the next slider, or back to the grid below B. */
        if (g_pad_buttons[s_emb_palette.chan].stick_repeat & PAD_SUBSTICK_DOWN) {
            s_emb_palette.hold = 0;
            s_emb_palette.cursor++;
            sound_se_play(EMB_PALETTE_SE_CURSOR);
            if (s_emb_palette.cursor >= EMB_PALETTE_SLIDER_NUM) {
                /* below B: back to the grid colour the cursor came from */
                s_emb_palette.cursor = s_emb_palette.grid_cursor;
                s_emb_palette.mode = EMB_PALETTE_MODE_GRID;
                s_emb_palette.prev.r = s_emb_palette.rgb[0];
                s_emb_palette.prev.g = s_emb_palette.rgb[1];
                s_emb_palette.prev.b = s_emb_palette.rgb[2];
                s_emb_palette.blend = 0.0f;
                emb_palette_set_color(s_emb_palette_colors[s_emb_palette.cursor]);
            } else {
                /* Still on a slider: the pen takes the slider colour. */
                GXColor color = {0x00, 0x00, 0x00, 0xFF};

                color.r = s_emb_palette.rgb[0];
                color.g = s_emb_palette.rgb[1];
                color.b = s_emb_palette.rgb[2];
                s_emb_palette.mode = EMB_PALETTE_MODE_RGB;
                emb_palette_set_color(color);
            }
        }
        /* Left / right (stick held): change the value of the slider. */
        if ((g_pad_buttons[s_emb_palette.chan].stick & PAD_SUBSTICK_LEFT) ||
            (g_pad_buttons[s_emb_palette.chan].stick & PAD_SUBSTICK_RIGHT)) {
            GXColor color = {0x00, 0x00, 0x00, 0xFF};

            color.r = s_emb_palette.rgb[0];
            color.g = s_emb_palette.rgb[1];
            color.b = s_emb_palette.rgb[2];
            old = s_emb_palette.rgb[s_emb_palette.cursor];
            emb_palette_set_color(color);

            /* The step grows while the stick is held far out: 1, then 4 after 20 frames, 8 after 40. */
            if (s_emb_palette.hold > 40) {
                step = g_pad_analog_f[s_emb_palette.chan].substick_x < 0.0f ? -8 : 8;
            } else if (s_emb_palette.hold > 20) {
                step = g_pad_analog_f[s_emb_palette.chan].substick_x < 0.0f ? -4 : 4;
            } else {
                step = g_pad_analog_f[s_emb_palette.chan].substick_x < 0.0f ? -1 : 1;
            }
            /* From 20 held frames on the value changes every frame, before that on key repeat (of any controller). */
            if (s_emb_palette.hold >= 20) {
                value = s_emb_palette.rgb[s_emb_palette.cursor] + step;
                s_emb_palette.rgb[s_emb_palette.cursor] = EMB_PALETTE_CLAMP(value, 0, 255);
            } else if ((g_pad_buttons_all.stick_repeat & PAD_SUBSTICK_RIGHT) ||
                       (g_pad_buttons_all.stick_repeat & PAD_SUBSTICK_LEFT)) {
                value = s_emb_palette.rgb[s_emb_palette.cursor] + step;
                s_emb_palette.rgb[s_emb_palette.cursor] = EMB_PALETTE_CLAMP(value, 0, 255);
            }

            /* Count the frames the stick is held far out (0.8); back to 0 when it comes back. */
            if (fabs(g_pad_analog_f[s_emb_palette.chan].substick_x) >= 0.8f) {
                s_emb_palette.hold++;
            } else {
                s_emb_palette.hold = 0;
            }

            /* The value sound plays when the value changed and is not 0 or 255. */
            if (s_emb_palette.rgb[s_emb_palette.cursor] != 0 && s_emb_palette.rgb[s_emb_palette.cursor] != 255 &&
                old != s_emb_palette.rgb[s_emb_palette.cursor]) {
                sound_se_play(EMB_PALETTE_SE_VALUE);
            }
        }
    }
}

/* Sets the pen colour. While the pen colour comes from outside (EMB_PALETTE_MODE_PICKED), the sliders take its
 * r, g, b and the old slider values become prev, the colour the preview blends from. */
/* @orig customize 0x000177AC */
void emb_palette_set_color(GXColor color) {
    GXColor prev = {0x00, 0x00, 0x00, 0xFF};

    s_emb_palette.color = color;
    if (s_emb_palette.mode & EMB_PALETTE_MODE_PICKED) {
        prev.r = s_emb_palette.rgb[0];
        prev.g = s_emb_palette.rgb[1];
        prev.b = s_emb_palette.rgb[2];
        s_emb_palette.rgb[0] = color.r;
        s_emb_palette.prev = prev;
        s_emb_palette.rgb[1] = color.g;
        s_emb_palette.rgb[2] = color.b;
    }
}

/* The pen colour; the drawing area, the emblem maker and the toolkit read it. */
/* @orig customize 0x00017820 */
GXColor emb_palette_get_color(void) { return s_emb_palette.color; }

/* Marks the pen colour as coming from outside the palette (EMB_PALETTE_MODE_PICKED: the sliders follow it) and
 * restarts the preview blend. Called before emb_palette_set_color when the pen takes the colour under the cursor
 * (X) or the colour of an undo step. */
/* @orig customize 0x00017830 */
void emb_palette_begin_pick(void) {
    s_emb_palette.blend = 0.0f;
    s_emb_palette.mode |= EMB_PALETTE_MODE_PICKED;
}

/* "emblem_maker_disp": the palette - its panel, the frames of the sliders and of the grid, the colour preview (blending
 * to the new colour), the slider colour, the slider knobs, the blinking cursor, the colour grid, the slider values and
 * the slider bars (each one shows its component from 0 to 248 with the other two as set). */
/* @orig customize 0x00017854 */
void emb_palette_draw(s16 frame) {
    FontSprite sprite;
    s32 fade;
    f32 blend;
    f32 alpha;
    u32 t;
    u8 i;
    u8 j;

    (void)frame;
    if (s_emb_palette.mode & EMB_PALETTE_MODE_RGB) {
        fade = s_emb_palette.rgb_fade + 1;
        s_emb_palette.rgb_fade = EMB_PALETTE_CLAMP(fade, 0, 10);
    } else {
        fade = s_emb_palette.rgb_fade - 1;
        s_emb_palette.rgb_fade = EMB_PALETTE_CLAMP(fade, 0, 10);
    }
    blend = 0.1f + s_emb_palette.blend;
    s_emb_palette.blend = EMB_PALETTE_CLAMP(blend, 0.0f, 1.0f);

    /* the panel */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x09);
    sprite.x = 456.0f;
    sprite.y = 86.0f;
    sprite.z = 75.0f;
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    /* the yellow frames of the sliders (while they have the cursor) and of the grid (else) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x0B);
    sprite.x = 474.0f;
    sprite.y = 141.0f;
    sprite.z = 60.0f;
    sprite.color.r = 0xFF;
    sprite.color.g = 0xF2;
    sprite.color.b = 0x00;
    sprite.color.a = 0xFF;
    alpha = s_emb_palette.rgb_fade / 10.0f;
    sprite.alpha = EMB_PALETTE_CLAMP(alpha, 0.0f, 1.0f);
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x0A);
    sprite.x = 474.0f;
    sprite.y = 294.0f;
    sprite.z = 60.0f;
    sprite.color.r = 0xFF;
    sprite.color.g = 0xF2;
    sprite.color.b = 0x00;
    sprite.color.a = 0xFF;
    alpha = 1.0f - s_emb_palette.rgb_fade / 10.0f;
    sprite.alpha = EMB_PALETTE_CLAMP(alpha, 0.0f, 1.0f);
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    /* the colour preview, its right half mirrored */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x34);
    sprite.x = 564.0f;
    sprite.y = 91.0f;
    sprite.z = 40.0f;
    if ((s_emb_palette.mode & EMB_PALETTE_MODE_GRID) && !(s_emb_palette.mode & EMB_PALETTE_MODE_PICKED)) {
        sprite.color.r = (u8)(s32)(s_emb_palette.prev.r * (1.0f - s_emb_palette.blend) +
                                   s_emb_palette.blend * s_emb_palette_colors[s_emb_palette.cursor].r);
        sprite.color.g = (u8)(s32)(s_emb_palette.prev.g * (1.0f - s_emb_palette.blend) +
                                   s_emb_palette.blend * s_emb_palette_colors[s_emb_palette.cursor].g);
        sprite.color.b = (u8)(s32)(s_emb_palette.prev.b * (1.0f - s_emb_palette.blend) +
                                   s_emb_palette.blend * s_emb_palette_colors[s_emb_palette.cursor].b);
    } else if (s_emb_palette.mode & (EMB_PALETTE_MODE_RGB | EMB_PALETTE_MODE_PICKED)) {
        sprite.color.r =
            (u8)(s32)(s_emb_palette.prev.r * (1.0f - s_emb_palette.blend) + s_emb_palette.rgb[0] * s_emb_palette.blend);
        sprite.color.g =
            (u8)(s32)(s_emb_palette.prev.g * (1.0f - s_emb_palette.blend) + s_emb_palette.rgb[1] * s_emb_palette.blend);
        sprite.color.b =
            (u8)(s32)(s_emb_palette.prev.b * (1.0f - s_emb_palette.blend) + s_emb_palette.rgb[2] * s_emb_palette.blend);
        sprite.color.a = 0xFF;
    }
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite.x = 587.0f;
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    /* the slider colour, its right half mirrored */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x0D);
    sprite.x = 565.0f;
    sprite.y = 152.0f;
    sprite.z = 50.0f;
    sprite.color.r = s_emb_palette.rgb[0];
    sprite.color.g = s_emb_palette.rgb[1];
    sprite.color.b = s_emb_palette.rgb[2];
    sprite.color.a = 0xFF;
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    sprite.x = 585.0f;
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    /* the slider knobs */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x00);
    for (i = 0; i < EMB_PALETTE_SLIDER_NUM; i++) {
        sprite.x = (f32)(s_emb_palette.rgb[i] * 124 / 255 + 479);
        sprite.y = (f32)(i * 40 + 203);
        sprite.z = 50.0f;
        sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
    }

    /* the grid cursor (blinking) */
    if (s_emb_palette.mode & EMB_PALETTE_MODE_GRID) {
        sprite = g_font_sprite_default;
        t = (u32)g_frame_counter % 60;
        sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x35);
        sprite.x = (f32)(s_emb_palette.cursor % EMB_PALETTE_COLUMNS * 33 +
                         s_emb_palette.cursor % EMB_PALETTE_COLUMNS / 2 + 474);
        sprite.y = (f32)(s_emb_palette.cursor / EMB_PALETTE_COLUMNS * 24 + 297);
        sprite.z = 40.0f;
        sprite.alpha = 1.0f - mathutil_sin((s16)(s32)(65535.0f * t / 120.0f)) * 0.5f;
        sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
    }

    /* the arrows left and right of the slider with the cursor (blinking) */
    if ((s_emb_palette.mode & EMB_PALETTE_MODE_RGB) && s_emb_palette.cursor < EMB_PALETTE_SLIDER_NUM) {
        sprite = g_font_sprite_default;
        t = (u32)g_frame_counter % 60;
        sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x36);
        sprite.x = 472.0f;
        sprite.y = (f32)(s_emb_palette.cursor * 40 + 186);
        sprite.z = 40.0f;
        sprite.alpha = 1.0f - mathutil_sin((s16)(s32)(65535.0f * t / 120.0f)) * 0.5f;
        sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
        sprite.x = 544.0f;
        sprite.y = (f32)(s_emb_palette.cursor * 40 + 186);
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
    }

    /* the colour grid */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x3A);
    for (i = 0; i < EMB_PALETTE_ROWS; i++) {
        for (j = 0; j < EMB_PALETTE_COLUMNS; j++) {
            sprite.x = (f32)(j * 33 + j / 2 + 482);
            sprite.y = (f32)(i * 24 + 303);
            sprite.z = 40.0f;
            sprite.scale_x = 3.0f;
            sprite.scale_y = 1.5f;
            sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
            sprite.color = s_emb_palette_colors[j + i * EMB_PALETTE_COLUMNS];
            sprite_put(&sprite);
        }
    }

    /* the slider values */
    font_print_reset();
    font_print_set_z(30.0f);
    font_print_set_pos(484.0f, 174.0f);
    font_print_set_align(0);
    font_print_set_scale(0.5f, 0.5f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_printf("R%3u", s_emb_palette.rgb[0]);
    font_print_reset();
    font_print_set_z(30.0f);
    font_print_set_pos(484.0f, 215.0f);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_align(0);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_printf("G%3u", s_emb_palette.rgb[1]);
    font_print_reset();
    font_print_set_z(30.0f);
    font_print_set_pos(484.0f, 255.0f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_align(0);
    font_print_set_scale(0.5f, 0.5f);
    font_printf("B%3u", s_emb_palette.rgb[2]);

    /* the slider bars: 31 steps of 8 of their component (the sprite keeps the last grid colour's alpha) */
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x3A);
    sprite.z = 30.0f;
    sprite.scale_x = 0.5f;
    sprite.scale_y = 1.5f;
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    for (i = 0; i < EMB_PALETTE_SLIDER_NUM; i++) {
        sprite.y = (f32)(i * 40 + 191);
        for (j = 0; j < 31; j++) {
            sprite.x = (f32)(j * 4 + 482);
            switch (i) {
                case 0:
                    sprite.color.r = j * 8;
                    sprite.color.g = s_emb_palette.rgb[1];
                    sprite.color.b = s_emb_palette.rgb[2];
                    break;
                case 1:
                    sprite.color.r = s_emb_palette.rgb[0];
                    sprite.color.g = j * 8;
                    sprite.color.b = s_emb_palette.rgb[2];
                    break;
                case 2:
                    sprite.color.r = s_emb_palette.rgb[0];
                    sprite.color.g = s_emb_palette.rgb[1];
                    sprite.color.b = j * 8;
                    break;
            }
            sprite_put(&sprite);
        }
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_EMB, 0x01);
    sprite.x = 594.0f;
    sprite.y = 92.0f;
    sprite.z = 30.0f;
    sprite.flags = EMB_PALETTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
}
