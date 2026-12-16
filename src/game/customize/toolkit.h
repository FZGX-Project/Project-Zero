/* toolkit.h - toolkit.c of the garage module (fze.customize.rel): the tool palette of the emblem editor
 * (SMD_CUST_EMB_MAKER) and the drawing tools behind it.
 *
 * The palette is a 3 x 6 grid of tool buttons on the left of the editor (s_tools, cursor moved with the control pad,
 * A chooses, B asks "Is it OK to quit?"); the chosen tool's name is printed under the editor. The editor runs the
 * tool through g_toolkit_tool_funcs[tool] with its state (EmblemEditor, customize/emblem.h). Drawing tools (draw,
 * erase, fill, line, circle, rectangle, ...) close the palette and work on the editor's image; the tools from
 * TOOLKIT_TOOL_SAMPLE on keep the palette and run once per frame from toolkit_input until they end (questions, the
 * sample list, undo / redo, the memory card load / save of emb_memcard.c).
 *
 * Source file: the string "toolkit.c" (the file name of its allocations, .data 0x3D14). Its text runs from 0x1857C
 * to 0x1C277 (toolkit_fill_circle), its .data from 0x3618 (after editor.c's string "editor.c" at 0x35B0 and
 * editor.c's colour table at 0x35C0) to 0x3D4F, its .rodata from 0x6A0 (float pool) to 0x767 and its .bss is
 * 0xA2438..0xA245F. The functions funcdb puts in this unit from 0x1C278 on belong to another source file (no name
 * string): they use their own float pool (.rodata 0x768), CustomizeWork (.bss 0xF0), .data from 0x3D50 ("Really?\n")
 * and .bss from 0xA2460 (s_list_scissor, s_view_camera, s_garage_scissor and the state of the emblem paste editor's
 * machine view up to 0xA24B5). They draw the scenes of customize.c (the CD_*Disp events and the machine views);
 * toolkit.c holds them after its own functions, prefixed cdisp_ ("customize display", as the CD_ event names). Their
 * texts are the module's text table (.data 0x4648: 55 texts in 6 languages, cdisp_get_text; its strings are .data
 * 0x3D50..0x4647).
 * Declares the palette's records (Toolkit, ToolkitTool), the garage machine records (CustomMachine, SelCustomView) and
 * toolkit.c's functions, the cdisp_ ones included; used by every .c file of the module but emb_memcard.c. The module:
 * customize/customize.h; how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CUSTOMIZE_TOOLKIT_H
#define FZGX_CUSTOMIZE_TOOLKIT_H

#define UNIT_customize_toolkit

#include "game.h"
#include "customize/emblem.h"
#include "main/font.h"

/* The tools (ToolkitTool.tool, EmblemEditor.tool, index of g_toolkit_tool_funcs). */
typedef enum ToolkitToolId {
    TOOLKIT_TOOL_DRAW = 0,         /* "Draw" (a dot of the pen size) */
    TOOLKIT_TOOL_ERASE = 1,        /* "Erase" */
    TOOLKIT_TOOL_FILL = 2,         /* "Fill" (flood fill) */
    TOOLKIT_TOOL_LINE = 3,         /* "Draw a Line" */
    TOOLKIT_TOOL_CIRCLE = 4,       /* "Draw a Circle" */
    TOOLKIT_TOOL_RECT = 5,         /* "Draw a Rectangle" */
    TOOLKIT_TOOL_ZOOM = 6,         /* "Enlarge the Edit Screen" */
    TOOLKIT_TOOL_FILL_CIRCLE = 7,  /* "Draw and Fill a Circle" */
    TOOLKIT_TOOL_FILL_RECT = 8,    /* "Draw and Fill a Rectangle" */
    TOOLKIT_TOOL_ROTATE = 9,       /* "Rotate Emblem" (left / right) */
    TOOLKIT_TOOL_INVERT = 10,      /* "Invert Emblem" (up / down: vertically, left / right: horizontally) */
    TOOLKIT_TOOL_SAMPLE = 11,      /* "Load a Sample" */
    TOOLKIT_TOOL_CLEAR = 12,       /* "Clear Emblem" */
    TOOLKIT_TOOL_UNDO = 13,        /* "Undo Operation" */
    TOOLKIT_TOOL_REDO = 14,        /* "Redo Operation" */
    TOOLKIT_TOOL_LOAD = 15,        /* "Load Emblem" (memory card) */
    TOOLKIT_TOOL_SAVE = 16,        /* "Save Emblem" (memory card) */
    TOOLKIT_TOOL_QUIT = 17,        /* "Close the Editor" */
    TOOLKIT_TOOL_NUM
} ToolkitToolId;

/* The palette grid. */
#define TOOLKIT_COLUMNS 3
#define TOOLKIT_ROWS 6

/* Pen sizes (Toolkit.pen_size: a square of 2 * size + 1 pixels). */
#define TOOLKIT_PEN_SIZE_NUM 5

/* The sample list of TOOLKIT_TOOL_SAMPLE: 5 x 4 samples shown, scrolled by rows. */
#define TOOLKIT_SAMPLE_COLUMNS 5
#define TOOLKIT_SAMPLE_ROWS 4

/* Toolkit.mode */
#define TOOLKIT_MODE_OPEN 0x80000000u   /* the palette is shown (toolkit_open, toolkit_init) */
#define TOOLKIT_MODE_SELECT 0x40000000u /* the palette is shown again after a tool of its own ended */
#define TOOLKIT_MODE_CLOSED 0x20000000u /* a drawing tool is in use, the palette takes no input */

/* Toolkit.flags */
#define TOOLKIT_FLAG_QUERY 0x40000000u /* a YES / NO question is shown ("Is it OK to quit?", "Load a sample?") */

/* One button of the palette (toolkit.c .data 0x3618). */
typedef struct ToolkitTool {
    /* 0x0 */ u16 tool; /* ToolkitToolId */
    /* 0x2 */ u16 pad_2;
    /* 0x4 */ u32 icon; /* BITMAP_ID of the button */
    /* 0x8 */ u32 back; /* BITMAP_ID of the glow behind it */
    /* 0xC */ u16 glow; /* 0..40: grows while the cursor is on the button, shrinks otherwise */
    /* 0xE */ u16 pad_E;
} ToolkitTool; /* size = 0x10 */

/* The state of the palette (toolkit.c .bss 0xA2438; dtk splits it into lbl_3_bss_A2438 / _A2454 / _A2458 because
 * functions address work_image and card_idle directly). */
typedef struct Toolkit {
    /* 0x00 */ u8 chan;          /* the controller port that controls the palette (0) */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ u32 mode;         /* TOOLKIT_MODE_* */
    /* 0x08 */ u32 flags;        /* TOOLKIT_FLAG_* */
    /* 0x0C */ u8 pen_size;      /* 0..TOOLKIT_PEN_SIZE_NUM-1 */
    /* 0x0D */ u8 unk_0D;        /* cleared by toolkit_init, never read */
    /* 0x0E */ u8 tool;          /* the chosen tool (ToolkitToolId) */
    /* 0x0F */ u8 cursor;        /* the button under the cursor (row * TOOLKIT_COLUMNS + column) */
    /* 0x10 */ u8 choice;        /* the answer of a question: 1 YES, 0 NO */
    /* 0x11 */ u8 pad_11;
    /* 0x12 */ s16 sample_scroll; /* the first sample shown (a multiple of TOOLKIT_SAMPLE_COLUMNS) */
    /* 0x14 */ u8 sample_x;      /* the sample cursor (column, row of the list shown) */
    /* 0x15 */ u8 sample_y;
    /* 0x16 */ s16 cursor_glow;  /* 0..10: the cursor glows while the palette takes input */
    /* 0x18 */ s16 arrow_up;     /* 0..10: the pulse of the "more samples above" arrow */
    /* 0x1A */ s16 arrow_down;   /* ... below */
    /* 0x1C */ u8* work_image;   /* EMBLEM_IMAGE_BYTES bytes: the emblem before a memory card load, the rotations */
    /* 0x20 */ u8 card_idle;     /* no memory card load / save is running (the next one may start) */
    /* 0x21 */ u8 pad_21[3];
} Toolkit; /* size = 0x24 (console) */

/* A tool (g_toolkit_tool_funcs): runs it on the editor's state. */
typedef void (*ToolkitToolFunc)(EmblemEditor* editor);

/* g_toolkit_tool_funcs (toolkit.c .data 0x3738): the tools by ToolkitToolId (the editor runs them too). */
extern ToolkitToolFunc g_toolkit_tool_funcs[TOOLKIT_TOOL_NUM];

/* ---- functions ---- */

/* The palette. */
void toolkit_init(void);
void toolkit_input(void);
void toolkit_draw(s16 frame);
void toolkit_free(void);
u8 toolkit_get_tool(void);
void toolkit_open(void);
void toolkit_close(void);
void toolkit_select(void);
u8 toolkit_is_open(void);
void toolkit_next_pen_size(void);
GXColor toolkit_pick_color(u8* image, s16 x, s16 y);

/* The tools (g_toolkit_tool_funcs). */
void toolkit_tool_draw(EmblemEditor* editor);
void toolkit_tool_erase(EmblemEditor* editor);
void toolkit_tool_invert(EmblemEditor* editor);
void toolkit_tool_rotate(EmblemEditor* editor);
void toolkit_tool_rect(EmblemEditor* editor);
void toolkit_tool_fill_rect(EmblemEditor* editor);
void toolkit_tool_fill(EmblemEditor* editor);
void toolkit_tool_line(EmblemEditor* editor);
void toolkit_tool_circle(EmblemEditor* editor);
void toolkit_tool_fill_circle(EmblemEditor* editor);
void toolkit_tool_save(EmblemEditor* editor);
void toolkit_tool_load(EmblemEditor* editor);
void toolkit_tool_zoom(EmblemEditor* editor);
void toolkit_tool_undo(EmblemEditor* editor);
void toolkit_tool_redo(EmblemEditor* editor);
void toolkit_tool_quit(EmblemEditor* editor);
void toolkit_tool_clear(EmblemEditor* editor);
void toolkit_tool_sample(EmblemEditor* editor);

/* Drawing on an emblem image (EMBLEM_WIDTH x EMBLEM_HEIGHT; rectangles from (x0, y0) to (x1, y1)). */
void toolkit_draw_brush(u8* image, s16 x, s16 y, GXColor color);
void toolkit_draw_rect(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color);
void toolkit_fill_rect(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color);
void toolkit_flip_vertical(u8* image, s16 x0, s16 y0, s16 x1, s16 y1);
void toolkit_flip_horizontal(u8* image, s16 x0, s16 y0, s16 x1, s16 y1);
void toolkit_rotate_left(u8* image, s16 x0, s16 y0, s16 x1, s16 y1);
void toolkit_rotate_right(u8* image, s16 x0, s16 y0, s16 x1, s16 y1);
void toolkit_flood_fill(u8* image, s16 x, s16 y, GXColor color);
void toolkit_draw_line(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color);
void toolkit_draw_circle(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color);
void toolkit_fill_circle(u8* image, s16 x0, s16 y0, s16 x1, s16 y1, GXColor color);


/* ---- The display functions of the garage scenes (customize .text 0x1C278 on, another source file; see toolkit.c)
 * ---- */

/* The machine views (CarViewDrawFunc: return 0). */
s32 cdisp_parts_shop_view_draw(void* arg);
s32 cdisp_item_shop_view_draw(void* arg);
s32 cdisp_parts_sel_view_draw(void* arg);
s32 cdisp_colch_view_draw(void* arg);
s32 cdisp_car_shop_view_draw(void* arg);
s32 cdisp_fzcar_view_draw(void* arg);
s32 cdisp_garage_view_draw(void* arg);
void cdisp_draw_floor(void);

/* The scenes (EventFunc of the CD_*Disp events of customize.c). */
void cdisp_parts_shop_draw(void* arg);

/* The garage menu (mode 0: two buttons, 1: four, 2: four with the first two dimmed). */
void cdisp_garage_menu(s16 mode);

/* Parts of the scenes. */
void cdisp_machine_info(s16 pilot, s16 body, s16 cockpit, s16 booster, FontSpriteVertexFunc vertex_func, f32 alpha);
void cdisp_machine_info_stock(s16 machine, FontSpriteVertexFunc vertex_func, f32 alpha);
void cdisp_parts_shop_list(s16 x, s16 y, s16 z);
void cdisp_item_shop_list(s16 x, s16 y, s16 z);
void cdisp_parts_sel_list(s16 x, s16 y, s16 z);
void cdisp_draw_part_tabs(s16 x, s16 y, s16 z, s16 step, s32 dim_pilot);
void cdisp_draw_scroll_bar(s16 x, s16 y, s16 z, f32 width, f32 height, f32 pos, f32 size);
/* The ticket counter of the shops at (x, y), its digits `step` pixels apart (tickets clamped to 0..99999). */
void cdisp_draw_tickets(s16 x, s16 y, s16 z, s16 step, s32 tickets);

/* Sprite vertex functions (FontSpriteVertexFunc) clipping to the scissor boxes of the scenes. */
void cdisp_vtx_scissor_list(FontSprite* sprite, FontVertex* vertices);
void cdisp_vtx_scissor_garage(FontSprite* sprite, FontVertex* vertices);
void cdisp_vtx_outline_list(FontSprite* sprite, FontVertex* vertices);

/* The pilot card of the pilot choice (face, number and name of `machine`'s pilot). */
void cdisp_pilot_card(s16 machine, s16 x, s16 y, s16 z, f32 alpha, f32 scale, f32 face_scale);

/* The text `text` of the module's text table (.data 0x4648) in `language`. */
const char* cdisp_get_text(s16 text, s16 language);

/* Called by customize_frame every frame; empty. */
void cdisp_frame_update(void);
/* A button of the top menu (cdisp_top_draw): item 0 garage, 1 emblem editor, 2 F-Zero shop, centred on x, y at depth z;
 * chosen == 1: its highlight pulses. */
void cdisp_top_button(s16 x, s16 y, s16 z, s16 item, s32 chosen);

/* The scenes (EventFunc of the events of customize.c: CD_PartsSelDisp, CD_ColChgDisp, CD_CarShopDisp,
 * CD_FZCarSelDisp, CD_SaveNoSel, CD_ShopTopDisp, CD_ItemShopDisp, CustomizeMemcardDisp, CustomizeTopDisp). */
void cdisp_parts_sel_draw(void* arg);
void cdisp_colch_draw(void* arg);
void cdisp_car_shop_draw(void* arg);
void cdisp_fzcar_draw(void* arg);
void cdisp_garage_draw(void* arg);
void cdisp_shop_top_draw(void* arg);
void cdisp_item_shop_draw(void* arg);
void cdisp_memcard_draw(void* arg);
void cdisp_top_draw(void* arg);

/* Parts of the scenes. */
void cdisp_vtx_color_bar(FontSprite* sprite, FontVertex* vertices);
void cdisp_colch_panel(s16 x, s16 y, s16 z);
void cdisp_car_shop_cell(s16 x, s16 y, s16 z, s16 price, s16 machine, s16 locked, s16 is_new, s16 owned, u32 frame_id,
                         s16 left_edge, s16 right_edge);
void cdisp_draw_cursor(s16 x, s16 y, s16 z, u32 id);
void cdisp_fzcar_cell(s16 x, s16 y, s16 z, s16 machine, s16 locked, s16 is_new, u32 frame_id, s16 left_edge,
                      s16 right_edge);

/* The machine view of the emblem paste editor (emb_paste_editor.c): renders it into g_customize_views[0]. */
typedef struct CustomMachine CustomMachine;
typedef struct SelCustomView SelCustomView;
/* part of .bss 0xA248C, at 0xA24B0: the rotation cdisp_paste_view_render was last given; nothing reads it. */
extern S16Vec g_cdisp_paste_rot;
s32 cdisp_paste_view_draw(void* arg);
void cdisp_paste_view_render(CustomMachine* machine, SelCustomView* view, const Vec* eye_start, const Vec* eye_end,
                             const S16Vec* rot, f32 frame, f32 frames);

#endif
