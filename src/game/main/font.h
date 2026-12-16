/* font.h - font.c of main.rel (main_rel 0x487EC-0x56664): text drawing with the bitmap fonts and the
 * ARAM glyph font (font.c), 2D sprites, the sprite queue, the sprite objects and the 2D ordering table
 * (the string "sprite.c" follows this part's .data, so the original file was probably sprite.c), and
 * the model drawing state of main.dol's model renderer (probably objput.c, see ModelDrawState).
 * port: one unit (main_rel/font) in this project. */
/* Subsystem document: docs/game/twod.md */
#ifndef FZGX_MAIN_FONT_H
#define FZGX_MAIN_FONT_H

#define UNIT_main_rel_font

#include "game.h"
#include "dol/avdisp_mat.h"
#include "dol/mathutil.h"

/* One corner of a sprite as handed to FontSprite.vertex_func (same layout as Vec). */
typedef struct FontVertex {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 z;
} FontVertex; /* size = 0xC */

typedef struct FontSprite FontSprite;

/* Called while a sprite is drawn (FontSprite.vertex_func); may change the GX state and the corners. */
typedef void (*FontSpriteVertexFunc)(FontSprite* sprite, FontVertex* vertices);

/* FontSprite.flags. */
#define SPRITE_FLAG_ALIGN_X_MASK 0x00000003   /* x anchor: 0/1 left edge at x, 2 centred, 3 right edge */
#define SPRITE_FLAG_ALIGN_Y_SHIFT 2           /* y anchor in bits 2-3: 0/1 top, 2 centred, 3 bottom */
#define SPRITE_ALIGN_START 1                  /* an anchor of SPRITE_ALIGN: the left / top edge at x / y */
#define SPRITE_ALIGN_CENTER 2                 /* centred on x / y */
#define SPRITE_ALIGN_END 3                    /* the right / bottom edge at x / y */
/* FontSprite.flags of the x anchor and the y anchor (SPRITE_ALIGN_START, _CENTER or _END). */
#define SPRITE_ALIGN(x, y) ((u32)(x) | ((u32)(y) << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define SPRITE_FLAG_IMMEDIATE 0x00020000      /* sprite_put draws it at once instead of queueing it */
#define SPRITE_FLAG_PERSPECTIVE 0x00040000    /* drawn with a 55 degree perspective (z = distance) */
#define SPRITE_FLAG_FLIP_U 0x00080000         /* mirror the texture horizontally */
#define SPRITE_FLAG_FLIP_V 0x00100000         /* mirror the texture vertically */
#define SPRITE_FLAG_GLYPH 0x00400000          /* queued glyph of the ARAM font (tex_spr_put_sub) */
#define SPRITE_FLAG_PIXELS 0x00800000         /* own image: format, width, height, pixels */
#define SPRITE_FLAG_SECONDARY 0x01000000      /* second texture stage from FontSprite.secondary */
#define SPRITE_FLAG_HIDDEN 0x02000000         /* not drawn */
#define SPRITE_FLAG_VERTEX_FUNC 0x04000000    /* call FontSprite.vertex_func before drawing */
#define SPRITE_FLAG_WIDE 0x08000000           /* 16:9 screen modes: squeeze x by 0.75 around wide_center_x */
#define SPRITE_FLAG_NO_INTENSITY 0x10000000   /* I4/I8 images are coloured like the others */

/* Parameters of a sprite draw (sprite_put, sprite_draw); callers start from a copy of
 * g_font_sprite_default. */
struct FontSprite {
    /* 0x00 */ u32 id; /* BITMAP_ID of the image; the top byte selects a corner offset style
                          (sprite_apply_style) */
    /* 0x04 */ f32 x;  /* position on the 640x480 screen */
    /* 0x08 */ f32 y;
    /* 0x0C */ f32 z;
    /* 0x10 */ f32 scale_x;
    /* 0x14 */ f32 scale_y;
    /* 0x18 */ f32 u0; /* texture coordinates */
    /* 0x1C */ f32 v0;
    /* 0x20 */ f32 u1;
    /* 0x24 */ f32 v1;
    /* 0x28 */ s16 rot_z;
    /* 0x2A */ s16 rot_y;
    /* 0x2C */ f32 alpha; /* opacity 0..1 */
    /* 0x30 */ u32 flags; /* SPRITE_FLAG_* */
    /* 0x34 */ f32 wide_center_x; /* SPRITE_FLAG_WIDE: x the squeeze is centred on (sprite_set_wide_center) */
    /* 0x38 */ GXColor color;     /* multiplied */
    /* 0x3C */ GXColor color_add; /* added */
    /* 0x40 */ u32 format;        /* GXTexFmt of SPRITE_FLAG_PIXELS images */
    /* 0x44 */ u16 width;
    /* 0x46 */ u16 height;
    /* 0x48 */ void* pixels;
    /* 0x4C */ FontSprite* secondary;
    /* 0x50 */ FontSpriteVertexFunc vertex_func;
    /* 0x54 */ f32 vertex_param; /* parameter of vertex_func (font_print_set_vertex_param sets it for the text
                                    sprites): the slant of sprite_vtx_slant and the title module's
                                    operation_text_slant, the outline style (0..8) of sprite_vtx_outline */
}; /* size = 0x58 (console) */

/* g_font_sprite_default (main_rel .rodata 0x26F8): the default sprite parameters (z 0.1, scale 1, the
 * whole texture, opaque white, flags 5). */
extern const FontSprite g_font_sprite_default;

/* FontInfo.bitmap_id of a font whose glyphs are single images read from ARAM (font_aram_read_glyph). */
#define FONT_BITMAP_ARAM (-1)

/* One font of g_font_table (font.c .data). */
typedef struct FontInfo {
    /* 0x00 */ s32 bitmap_id; /* BITMAP_ID of the sheet with all characters, FONT_BITMAP_ARAM */
    /* 0x04 */ u8 char_w;     /* width of a character cell in pixels (print.c advances by it) */
    /* 0x05 */ u8 char_h;     /* height of a character cell (line feed) */
    /* 0x06 */ u8 unused_06; /* not used by the game */
    /* 0x07 */ u8 unused_07; /* not used by the game */
    /* 0x08 */ s32 first_char; /* first and last character code on the sheet */
    /* 0x0C */ s32 last_char;
    /* 0x10 */ u8 columns; /* cells per row of the sheet */
    /* 0x11 */ u8 rows;
    /* 0x12 */ u8 unused_12[2]; /* not used by the game */
    /* 0x14 */ f32 cell_u;  /* width of a cell in texture coordinates */
    /* 0x18 */ f32 cell_v;  /* height of a cell in texture coordinates */
    /* 0x1C */ f32 texel_u; /* 1 / width of the sheet */
    /* 0x20 */ f32 texel_v; /* 1 / height of the sheet */
    /* 0x24 */ const char* name;
    /* 0x28 */ u16 glyph_size; /* FONT_BITMAP_ARAM: bytes of one glyph image (also its offset step in
                                  ARAM) */
    /* 0x2A */ u16 unused_2A; /* not used by the game */
    /* 0x2C */ const u16* codes; /* FONT_BITMAP_ARAM: Shift-JIS code of each glyph, 0-terminated */
    /* 0x30 */ s16* slots;       /* FONT_BITMAP_ARAM: glyph slot holding each glyph, -1: not loaded */
    /* 0x34 */ f32 scale;        /* scale of the cell size (font_print_set_scale) */
} FontInfo; /* size = 0x38 (console) */

/* Number of fonts (entries of g_font_table: the dtk object is 0x9A0 bytes). */
#define FONT_NUM 44
/* The ARAM font "asc_24x24" (24x24 I4 glyphs of ./font/fnt_asc_24x24.bin). */
#define FONT_ASCII_24 42
/* Number of glyph slots (= glyphs of fnt_asc_24x24.bin, all loaded at start-up by font_init). */
#define FONT_GLYPH_NUM 0x56B

/* g_font_table (g_font_table): the fonts, indexed by font id. */
extern FontInfo g_font_table[FONT_NUM];

/* FontPrintState.flags. The bits above the low four are also copied into FontSprite.flags of the
 * glyph sprites (so SPRITE_FLAG_* bits can be set here too). */
#define FONT_PRINT_FLAG_KERN 0x80000000      /* character widths and offsets from the font's width table */
#define FONT_PRINT_FLAG_SHADOW 0x40000000    /* draw a drop shadow (font_print_set_shadow) */
#define FONT_PRINT_FLAG_UPPERCASE 0x20000000 /* print a-z as A-Z */
#define FONT_PRINT_FLAG_Z_STEP 0x00010000    /* each character 0.01 further away than the previous one */

/* FontPrintState.align (font_print_set_align). */
#define FONT_ALIGN_X_MASK 0x03
#define FONT_ALIGN_CENTER 0x01  /* lines centred on x */
#define FONT_ALIGN_RIGHT 0x02   /* lines end at x */
#define FONT_ALIGN_JUSTIFY 0x04 /* characters spread over FontPrintState.justify_width */
#define FONT_ALIGN_Y_MASK 0x18
#define FONT_ALIGN_MIDDLE 0x08 /* the text block centred on y */
#define FONT_ALIGN_BOTTOM 0x10 /* the text block ends at y */

/* The text drawing state (font.c .bss 0x4B9CC), set by the font_print_* setters; font_print_reset
 * gives the defaults. */
typedef struct FontPrintState {
    /* 0x00 */ f32 line_x; /* x a new line starts at */
    /* 0x04 */ f32 x;      /* where the next character goes */
    /* 0x08 */ f32 y;
    /* 0x0C */ s16 font;  /* g_font_table index */
    /* 0x0E */ s16 rot_z; /* FontSprite.rot_z of the characters */
    /* 0x10 */ GXColor color;
    /* 0x14 */ GXColor color_add; /* FontSprite.color_add of the characters */
    /* 0x18 */ f32 z;
    /* 0x1C */ f32 scale_x; /* character scale (already multiplied by FontInfo.scale) */
    /* 0x20 */ f32 scale_y;
    /* 0x24 */ f32 space_scale; /* width of ' ' in character cells */
    /* 0x28 */ f32 alpha;
    /* 0x2C */ u32 flags; /* FONT_PRINT_FLAG_* */
    /* 0x30 */ s16 justify_width; /* FONT_ALIGN_JUSTIFY: width the lines are spread over */
    /* 0x32 */ s16 shadow_dx;
    /* 0x34 */ s16 shadow_dy;
    /* 0x36 */ u8 align; /* FONT_ALIGN_* */
    /* 0x37 */ u8 style; /* corner offset style of the ARAM font glyphs (top byte of FontSprite.id) */
    /* 0x38 */ f32 shadow_alpha;
    /* 0x3C */ f32 char_gap; /* extra space after every character */
    /* 0x40 */ f32 line_gap; /* extra space between the lines */
    /* 0x44 */ u8 queue;        /* characters go through the sprite queue (sprite_put), else drawn at once */
    /* 0x45 */ u8 fit_viewport; /* positions and scales mapped onto the current GX viewport */
    /* 0x46 */ u8 in_2d;        /* the caller has set up 2D drawing (sprite_begin_2d) */
    /* 0x47 */ u8 clip_enable;  /* characters outside the clip rectangle are not drawn */
    /* 0x48 */ s16 clip_x; /* rectangle (font_print_set_clip_rect; the screen by default) */
    /* 0x4A */ s16 clip_y;
    /* 0x4C */ s16 clip_w;
    /* 0x4E */ s16 clip_h;
    /* 0x50 */ f32 vertex_param;               /* FontSprite.vertex_param of the glyph sprites
                                                  (font_print_set_vertex_param) */
    /* 0x54 */ FontSpriteVertexFunc vertex_func; /* FontSprite.vertex_func of the glyph sprites
                                                    (font_print_set_vertex_func) */
    /* 0x58 */ u32 sprite_flags;               /* FontSprite.flags of the glyph sprites (5) */
} FontPrintState; /* size = 0x5C (console) */

/* The area covered by the text drawn since font_frame_begin (font.c .bss 0x4BA30); font_frame_draw
 * draws a window frame around it. Starts inverted (min 640x480, max 0). */
typedef struct FontTextBounds {
    /* 0x00 */ s32 active;
    /* 0x04 */ f32 min_x;
    /* 0x08 */ f32 max_x;
    /* 0x0C */ f32 min_y;
    /* 0x10 */ f32 max_y;
} FontTextBounds; /* size = 0x14 */

/* A sprite object (sprite.c .bss 0x4C688, SPRITE_OBJ_NUM of them): a sprite that is updated and drawn
 * every frame (sprite_obj_update_all / sprite_obj_draw_all) until it is freed. */
typedef struct SpriteObj SpriteObj;
typedef void (*SpriteObjFunc)(SpriteObj* obj);
struct SpriteObj {
    /* 0x00 */ s32 active;
    /* 0x04 */ u8 unk_04; /* 0 after sprite_obj_alloc */
    /* 0x05 */ u8 pad_05;
    /* 0x06 */ s16 frames; /* frames counted by the update function (0 after sprite_obj_alloc) */
    /* 0x08 */ FontSprite sprite;
    /* 0x60 */ s32 index; /* read by the update function (hud_wrong_way_update: the machine) */
    /* 0x64 */ s32 unk_64;
    /* 0x68 */ s32 unk_68;
    /* 0x6C */ f32 unk_6C;
    /* 0x70 */ f32 unk_70;
    /* 0x74 */ f32 unk_74;
    /* 0x78 */ SpriteObjFunc update; /* NULL: not updated */
    /* 0x7C */ SpriteObjFunc draw;   /* NULL: `sprite` is drawn with sprite_put */
}; /* size = 0x80 (console) */
#define SPRITE_OBJ_NUM 64

/* Capacity of the sprite queue (sprite.c .data 0x1C500). */
#define SPRITE_QUEUE_MAX 0x400

/* The part of the mathutil scratch (MathutilScratch.work, console g_mtxa + 0x98) the sprite code uses.
 * Other main.rel files read `perspective` too (main_rel 0x231EC, 0x26FA4, 0x83830). */
typedef struct SpriteMtxScratch {
    /* 0x00 */ FontVertex corners[4]; /* of the sprite being drawn: top left, top right, bottom left,
                                         bottom right */
    /* 0x30 */ Mtx44 projection;      /* g_mtxa + 0xC8 */
    /* 0x70 */ u8 pad_70[0x8F]; /* not used by the sprite code */
    /* 0xFF */ u8 perspective; /* g_mtxa + 0x197: 1 while a SPRITE_FLAG_PERSPECTIVE sprite is drawn, 0
                                  for the others, 0xFF while the 2D state is set but nothing drawn */
} SpriteMtxScratch; /* size = 0x100 (= MathutilScratch.work) */

/* The sprite code's part of the mathutil scratch. */
static inline SpriteMtxScratch* sprite_mtx_scratch(void) { return (SpriteMtxScratch*)mathutil_scratch()->work; }

/* The camera view used for culling and screen projection: 0x84 bytes kept in the locked-cache work
 * area (g_lc_work + 0x50). view_frustum_set sets it from the eye position, the rotation and the projection
 * (and computes the frustum side planes), view_frustum_get copies it out. */
typedef struct ViewFrustum {
    /* 0x00 */ Vec eye;           /* camera position */
    /* 0x0C */ Vec side_world[4]; /* normals of the frustum side planes (two horizontal, then two
                                     vertical), rotated by the camera matrix into world space */
    /* 0x3C */ Vec side_view[4];  /* the same normals in view space (from the plane angles) */
    /* 0x6C */ S16Vec rot;        /* camera rotation (0x10000 = 360 degrees; applied y, x, z) */
    /* 0x72 */ u8 pad_72[2];
    /* 0x74 */ f32 fovy;    /* vertical field of view, degrees */
    /* 0x78 */ f32 aspect;  /* width / height */
    /* 0x7C */ f32 shift_x; /* horizontal offset of the frustum centre (fraction of the half width, 0:
                               centred) */
    /* 0x80 */ f32 shift_y; /* vertical offset of the frustum centre (fraction of the half height) */
} ViewFrustum;              /* size = 0x84 */

/* The part of main.rel's locked-cache work area (g_lc_work, 3 KB) the sprite code uses.
 * port: on the console g_lc_work + 0x30..0x4F holds the 2D ordering table state (SpriteOrderTable) and
 * + 0x1A0..0x1AF the work buffer state (SpriteWorkBuffer). Natively their pointers are 8 bytes, which
 * would move the fields after them that other units address at fixed offsets (the view frustum here,
 * the scratch vector at 0xD4, the collision work at 0x1B0), so both are native globals (g_sprite_order,
 * g_sprite_work) and their console bytes stay unused here. */
typedef struct SpriteLcWork {
    /* 0x000 */ u8 pad_000[0x50]; /* the view matrix (0x00, other units) */
    /* 0x050 */ ViewFrustum frustum;
    /* 0x0D4 */ Vec test_pos;          /* the sphere centre in view space (view_frustum_test_sphere_scaled) */
    /* 0x0E0 */ Mtx tex_mtx[4];        /* the custom texture matrices (objput_set_custom_tex_mtx) */
    /* 0x1A0 */ u8 pad_1A0[0x8B8 - 0x1A0]; /* other units' part (the collision work at 0x1B0) */
    /* 0x8B8 */ u16 queue_order[SPRITE_QUEUE_MAX]; /* sprite_queue_draw: queue indices sorted far to near.
                                                      A queue of more than 420 sprites runs past the 3 KB
                                                      (as on the console). */
} SpriteLcWork;

/* One bucket of the 2D ordering table: sprite.c sorts the 2D draws of a frame by depth into these
 * buckets (sprite_order_link chains the buckets from the last one down, sprite_order_draw draws the
 * used range and resets the table every frame). The draws themselves are linked into the chain right
 * after their bucket (main_rel 0x5489C); they start with the same two fields (AvLineObj,
 * BgForGlowNode, ...), and sprite_order_draw_chain calls `draw` of every node that has one (the
 * buckets have none). */
typedef struct FontOrderNode FontOrderNode;
typedef void (*FontOrderDrawFunc)(FontOrderNode* node);
struct FontOrderNode {
    /* 0x00 */ FontOrderNode* next;
    /* 0x04 */ FontOrderDrawFunc draw; /* NULL in the buckets */
}; /* size = 0x8 (console) */

/* g_font_order_nodes (0x8000 bytes = 0x1000 entries): the entries of the ordering table, handed to
 * sprite_order_init at start-up by main_prolog. */
#define FONT_ORDER_NODE_NUM 0x1000
extern FontOrderNode g_font_order_nodes[FONT_ORDER_NODE_NUM];

/* The 2D ordering table (console g_lc_work + 0x30, see SpriteLcWork; the offsets below are relative to the
 * table). */
typedef struct SpriteOrderTable {
    /* 0x00 */ FontOrderNode* nodes;
    /* 0x04 */ u32 node_num;
    /* 0x08 */ f32 z_offset; /* added to -z before the bucket is chosen (main_rel 0x54384) */
    /* 0x0C */ f32 z_near;
    /* 0x10 */ f32 z_far;
    /* 0x14 */ FontOrderNode* lowest;  /* lowest bucket used this frame (reset: the last bucket) */
    /* 0x18 */ FontOrderNode* highest; /* highest bucket used this frame (reset: the first bucket) */
    /* 0x1C */ f32 z_range;            /* z_far - z_near */
} SpriteOrderTable;
extern SpriteOrderTable g_sprite_order;

/* A buffer handed out in pieces during a frame (console g_lc_work + 0x1A0, see SpriteLcWork; main_prolog
 * gives it g_main_work_buffer). The offsets below are relative to the buffer record. */
typedef struct SpriteWorkBuffer {
    /* 0x00 */ u8* cur;  /* next free byte */
    /* 0x04 */ u8* base;
    /* 0x08 */ u32 size;
    /* 0x0C */ u32 left; /* bytes left after cur */
} SpriteWorkBuffer;
extern SpriteWorkBuffer g_sprite_work;

/* g_sprite_wide_enabled / g_sprite_wide_center_x (sprite.c .bss 0x4E6A8 / 0x4E6AC, also read by
 * enemy_ctrl.c): while set, sprite_draw adds SPRITE_FLAG_WIDE with this centre x to every sprite. */
extern s32 g_sprite_wide_enabled;
extern s32 g_sprite_wide_center_x;

/* Material callback of main.dol's model renderer (installed with avdisp_set_mesh_func, which returns the
 * previous one): when set, it is called for every mesh instead of the model's own material setup
 * (avdisp_mat_setup) with a pointer to a small draw-info block on the stack; the mesh is drawn when it
 * returns non-zero. */
typedef u8 (*ModelMaterialFunc)(void* draw_info);

/* g_model_draw_state (g_model_draw_state): the drawing state the main program keeps for main.dol's model
 * renderer. Each setter (objput_set_color_mul, objput_set_color_add_rgba, objput_set_color_add, objput_set_fog_enable, objput_set_fog, objput_set_fog_color,
 * objput_set_mat_callback, objput_set_mesh_func, objput_set_z_mode, objput_set_dst_alpha) stores its value here and most pass it
 * on at once; objput_restore_draw_state re-applies all of it, objput_apply_draw_state / objput_apply_saved_state apply a saved copy;
 * objput_init sets the defaults.
 * port: by the .data order (the objects used by sprite_put, sprite_tex_bytes_per_pixel and font_ordinal_suffix come right
 * before the string "objput.c") the functions that use it are probably objput.c, not font.c. */
typedef struct ModelDrawState {
    /* 0x00 */ GXColor color_mul;    /* avdisp_set_post_mult_gxcolor: multiplied into the model colours (white: off) */
    /* 0x04 */ GXColor color_add;    /* avdisp_set_post_add_gxcolor: added to the model colours (black: off) */
    /* 0x08 */ f32 alpha;            /* avdisp_set_alpha; 1.0 after objput_reset_draw */
    /* 0x0C */ u8 z_compare_enable;  /* gxutil_set_z_mode (cached GXSetZMode) */
    /* 0x0D */ u8 z_func;            /* GXCompare */
    /* 0x0E */ u8 z_update_enable;
    /* 0x0F */ u8 cull_invert;            /* avdisp_set_cull_invert (non-zero -> 3) */
    /* 0x10 */ u8 dst_alpha_enable;  /* GXSetDstAlpha */
    /* 0x11 */ u8 dst_alpha;
    /* 0x12 */ u8 fog_enable;        /* fog is only set while material_func is NULL */
    /* 0x13 */ u8 fog_type;          /* GXFogType (gxutil_set_fog = GXSetFog wrapper) */
    /* 0x14 */ GXColor fog_color;    /* gxutil_set_fog_color; objput_set_fog_color sets r, g, b */
    /* 0x18 */ f32 fog_start;
    /* 0x1C */ f32 fog_end;
    /* 0x20 */ AvdispMatCallback mat_callback; /* avdisp_set_mat_callback */
    /* 0x24 */ ModelMaterialFunc material_func; /* avdisp_set_mesh_func */
} ModelDrawState;                    /* size = 0x28 (console) */

extern ModelDrawState g_model_draw_state;

/* ---- font.c ---- */
/* g_font_glyph_count (.bss 0x40BB8, no symbol of its own): number of glyphs font_init loaded (nothing
 * reads it). */
extern s32 g_font_glyph_count;
void font_init(void);
s32 font_glyph_load(s32 index, s32 font_id, FontInfo* font, BOOL permanent);
/* Frees the glyph slots of an ARAM font that were loaded from the main heap (font_glyph_load with
 * permanent FALSE); slots another ARAM font also uses are only forgotten by this font. */
void font_glyph_unload(s32 font_id);
void tex_spr_put_sub(FontSprite* sprite);
void font_sprite_apply_style(FontSprite* sprite, FontVertex* vertices);
void font_print_reset(void);
/* The following characters go through the sprite queue (on, the default) or are drawn at once (off;
 * FontPrintState.queue). */
void font_print_set_queue(u8 on);
void font_print_set_font(s16 font);
void font_print_set_color(GXColor color);
void font_print_set_color_add(GXColor color);
/* Rotation of the following characters (FontSprite.rot_z; 0x10000 = 360 degrees). */
void font_print_set_rot_z(s16 rot_z);
void font_print_set_z(f32 z);
void font_print_set_scale(f32 scale_x, f32 scale_y);
void font_print_set_space_scale(f32 scale);
void font_print_set_alpha(f32 alpha);
void font_print_add_flags(u32 flags);
void font_print_set_align(u8 align);
/* Drop shadow on for the following text, dx / dy pixels away at opacity alpha (times the text's). */
void font_print_set_shadow_params(s16 dx, s16 dy, f32 alpha);
/* Drop shadow on for the following text (FONT_PRINT_FLAG_SHADOW). */
void font_print_set_shadow(void);
void font_print_clear_shadow(void);
/* a-z of the following text printed as A-Z (FONT_PRINT_FLAG_UPPERCASE); the second function ends it. */
void font_print_set_uppercase(void);
void font_print_clear_uppercase(void);
/* Corner offset style of the following ARAM font glyphs (FontPrintState.style). */
void font_print_set_style(u8 style);
void font_print_set_gap(f32 char_gap, f32 line_gap);
/* Position of the following text in character cells of the current font (also where new lines start). */
void font_print_set_cell_pos(f32 column, f32 row);
void font_print_set_pos(f32 x, f32 y);
/* Position of the following text, with new lines starting at line_x. */
void font_print_set_pos_line(f32 x, f32 y, f32 line_x);
/* Positions and scales of the following text mapped onto the current GX viewport (FontPrintState.fit_viewport). */
void font_print_set_fit_viewport(u8 on);
void font_print_set_clip_enable(u8 on);
void font_print_set_clip_rect(s16 x, s16 y, s16 w, s16 h);
/* FontSprite.vertex_func of the following glyph sprites (NULL: none). Callers pass the function cast to
 * void*. */
void font_print_set_vertex_func(FontSpriteVertexFunc func);
/* FontSprite.vertex_param of the following glyph sprites. */
void font_print_set_vertex_param(f32 param);
/* The caller has set up 2D drawing (sprite_begin_2d) for the following immediately drawn glyphs
 * (FontPrintState.in_2d). */
void font_print_set_in_2d(u8 on);
u16 font_ascii_to_sjis(u16 c);
u16 font_parse_char(const char* text);
/* Packed character advance: (s16)offset_x << 16 | (u16)width (font_char_width). */
s32 font_char_width(u16 c, const FontPrintState* state, const FontInfo* font);
/* The inline commands of the text: "/bcRRGGBB/" colour, "/ocRRGGBB/" added colour, "/trAA/" opacity
 * (hexadecimal). Applies the command at `text` to `state` (NULL: only measures) and returns the number
 * of characters it takes after the '/' (0: not a command). */
s8 font_parse_command(const char* text, FontPrintState* state);
void font_print(const char* text);
void font_print_glyph(const FontSprite* sprite);
void font_printf(const char* format, ...);
void font_set_spacing(f32 spacing);
s32 font_set_proportional(s32 on);
/* Whether the ruby text of the ruby mode is drawn at all (also sets the ruby offset back to 0); returns
 * the previous setting. */
s32 font_set_ruby_display(s32 on);
/* font_print / font_printf with the ruby mode on for this call (offset 0). */
void font_print_ruby(const char* text);
void font_printf_ruby(const char* format, ...);
f32 font_get_line_width(const char* text);
f32 font_get_text_width(const char* text);
f32 font_get_text_height(const char* text);
s32 font_get_line_count(const char* text);
s32 font_get_line_chars(const char* text);
/* font_measure modes. */
#define FONT_MEASURE_LINE_WIDTH 0  /* width of the first line */
#define FONT_MEASURE_WIDTH 1       /* width of the widest line */
#define FONT_MEASURE_LINES 2       /* number of lines (always 1 for the bitmap fonts) */
#define FONT_MEASURE_LINE_CHARS 3  /* characters of the first line */
#define FONT_MEASURE_MAX_CHARS 4   /* characters of the longest line */
f32 font_measure(s32 mode, const char* text);
void font_text_bounds_add(const FontSprite* sprite, const FontPrintState* state, const FontInfo* font, f32 width);
void font_glow_bounds_add(const FontSprite* sprite, const FontPrintState* state, const FontInfo* font, f32 width);
/* sprintf(dst, format, n) with n = strlen(str) + the number of characters of the first line of
 * text + strlen(str) (a field width for a "%*"-style format). */
void font_format_width(char* dst, const char* format, const char* text, const char* str);
void font_aram_init(void);
void font_aram_read_glyph(u8 font_id, s32 index, void* dst);
/* The ARAM font test screen (submode SMD_TEST_ARAMFONT of the debug menu; the retail submode table does
 * not use these functions): every glyph of a font, the selected one large with its code. */
void font_test_init(void);
void font_test_exit(void);
void font_test_update(void);
void font_test_draw(void);
/* Size of a character cell of the current font in pixels (unscaled). */
void font_print_get_cell_size(f32* width, f32* height);
/* font_print, squeezed horizontally so that the widest line fits into max_width pixels. */
void font_print_fit_width(const char* text, f32 max_width);
/* font_print_fit_width of a printf-formatted text.
 * port: max_width is an f32 in the original; a variadic function's last named parameter must not be a
 * type that undergoes default argument promotion (va_start), so it is passed as f64 (same value). */
void font_printf_fit_width(const char* format, f64 max_width, ...);
void font_frame_begin(void);
/* Like font_frame_draw / font_frame_draw_z, but the frame is the window of font_draw_panel (bitmap 12). */
void font_frame_draw_panel(GXColor color, f32 margin);
void font_frame_draw_panel_z(const GXColor* color, f32 z, f32 margin);
/* port: the original takes the GXColor by value (CodeWarrior passes a pointer to a copy). */
void font_frame_draw(const GXColor* color, f32 margin);
void font_frame_draw_z(const GXColor* color, f32 z, f32 margin);
void font_glow_frame_begin(void);
void font_glow_frame_draw(GXColor color, f32 z, f32 margin);
/* Word-wraps a printf-formatted text into lines of at most `width` pixels (font_measure with the current
 * font) and copies them, each ending in '\n', to `out` (terminated by two NULs). word_wrap: lines break
 * between words (letters, digits and - " ' ( ) stay together); hyphenate: a '-' is added where a line
 * breaks between two letters or digits; kinsoku: ". , \x81\x41 \x81\x42 \x81\x76" never start a line.
 * Returns the end of the output (its first NUL). */
char* font_wrap_text(s32 word_wrap, s32 hyphenate, s32 kinsoku, s16 width, char* out, const char* format, ...);
/* Saves / restores the text drawing state (one level). g_font_print_state_is_saved (.bss 0x4BB3C): set
 * while a state is saved (nothing reads it). */
extern u8 g_font_print_state_is_saved;
void font_print_save_state(void);
void font_print_restore_state(void);
/* FontSprite.flags of the following glyph sprites (FontPrintState.sprite_flags); returns the previous ones. */
u32 font_print_set_sprite_flags(u32 flags);

/* ---- sprite.c ---- */
/* Pointers to the fields of the first sprite object (unused). */
f32* sprite_obj0_x_ptr(void);
f32* sprite_obj0_y_ptr(void);
f32* sprite_obj0_z_ptr(void);
f32* sprite_obj0_scale_x_ptr(void);
f32* sprite_obj0_scale_y_ptr(void);
s16* sprite_obj0_rot_z_ptr(void);
f32* sprite_obj0_alpha_ptr(void);
u8* sprite_obj0_color_r_ptr(void);
u8* sprite_obj0_color_g_ptr(void);
u8* sprite_obj0_color_b_ptr(void);
u8* sprite_obj0_color_add_r_ptr(void);
u8* sprite_obj0_color_add_g_ptr(void);
u8* sprite_obj0_color_add_b_ptr(void);
s16* sprite_obj0_frames_ptr(void);
s32* sprite_obj0_index_ptr(void);
void sprite_obj_clear_all(void);
/* Frees every sprite object (same as sprite_obj_clear_all). */
void sprite_obj_free_all(void);
void sprite_obj_update_all(void);
void sprite_obj_draw_all(void);
/* A free sprite object, cleared (default sprite, no functions); NULL if all are in use. */
SpriteObj* sprite_obj_alloc(void);
/* Frees every sprite object (a third copy of sprite_obj_clear_all). */
void sprite_obj_reset_all(void);
/* The GX state of the 2D sprites (see sprite_set_gx_state in font.c). */
void sprite_setup_gx(void);
/* Sets up a second texture stage from a sprite (FontSprite.secondary): its image as texture map
 * tex_map, its position, scale and rotation as texture matrix tex_mtx, the stage taking the previous
 * colour masked by the texture. */
void sprite_setup_secondary_stage(FontSprite* sprite, u8 tev_stage, u8 tex_coord, u8 tex_map, u8 tex_mtx);
void sprite_begin_2d(void);
void sprite_set_projection(BOOL perspective);
void sprite_end_2d(void);
s32 sprite_draw(const FontSprite* sprite);
/* sprite_draw of a sprite with its own image (SPRITE_FLAG_PIXELS: format, width x height pixels). */
s32 sprite_draw_with_pixels(const FontSprite* sprite, u32 format, u16 width, u16 height, void* pixels);
s32 sprite_draw_bitmap(FontSprite* sprite);
s32 sprite_draw_pixels(FontSprite* sprite);
void sprite_draw_quad(FontSprite* sprite, f32 width, f32 height);
void sprite_queue_clear(void);
s32 sprite_put(const FontSprite* sprite);
/* Queues a sprite with its own image (SPRITE_FLAG_PIXELS: format, width x height pixels). Returns 0 if
 * nothing was queued. */
s32 sprite_put_pixels(const FontSprite* sprite, u32 format, u16 width, u16 height, void* pixels);
void sprite_queue_draw(void);
void sprite_put_frame(const FontSprite* sprite, f32 width, f32 height, f32 border_x, f32 border_y);
void sprite_put_frame_ex(const FontSprite* sprite, f32 width, f32 height, f32 left, f32 right, f32 top,
                         f32 bottom);
/* Fills width x height pixels from the sprite's position with copies of its image (scaled by the sprite
 * scale), the last row and column cut short. */
void sprite_put_tiled(const FontSprite* sprite, f32 width, f32 height);
/* A window frame of width x height pixels with corners of corner_w x corner_h pixels of the sprite's
 * image, the edges repeated along the sides and the middle stretched; anchored as the sprite. */
void sprite_put_frame_tiled(const FontSprite* sprite, s32 corner_w, s32 corner_h, s32 width, s32 height);
/* The cell grid of an image sheet used by sprite_set_grid_cell: the first cell at x, y, cells of cell_w x cell_h
 * pixels, columns x rows of them. */
void sprite_grid_set(s16 x, s16 y, s16 cell_w, s16 cell_h, s16 columns, s16 rows);
/* Makes the sprite show cell (column, row) of image `id` (sprite_set_sub_image; the cell clamped to the
 * grid of sprite_grid_set). */
void sprite_set_grid_cell(FontSprite* sprite, u32 id, s16 column, s16 row);
void sprite_set_sub_image(FontSprite* sprite, u32 id, s16 x, s16 y, s16 width, s16 height);
/* sprite_set_sub_image for an image of image_w x image_h pixels (the sprite keeps its id). */
void sprite_set_sub_image_sized(FontSprite* sprite, s16 x, s16 y, s16 width, s16 height, s16 image_w,
                                s16 image_h);
/* Queues a hidden copy of the sprite and remembers its queue entry: sprite_use_secondary makes a following sprite
 * use it as its second texture stage (a mask). */
void sprite_put_secondary(const FontSprite* sprite);
void sprite_use_secondary(FontSprite* sprite);
/* Bytes per texel of a GXTexFmt (0 for the formats sprites do not use). */
f32 sprite_tex_bytes_per_pixel(u32 format);
/* A 640x480 screen x / y position or x / y scale mapped onto the current GX viewport (relative to the
 * frame buffer size). */
f32 sprite_viewport_x(f32 x);
f32 sprite_viewport_y(f32 y);
f32 sprite_viewport_scale_x(f32 scale);
f32 sprite_viewport_scale_y(f32 scale);
/* Maps the position and scale of a sprite object's sprite onto the current GX viewport (in place). */
void sprite_obj_map_to_viewport(SpriteObj* obj);
/* sprite_put of a copy of the sprite with its position and scale mapped onto the current GX viewport. */
void sprite_put_viewport(const FontSprite* sprite);
/* A screen x position / width with the wide-screen squeeze (16:9 with sprite_set_wide_center on) applied. */
f32 sprite_wide_x(s32 x);
f32 sprite_wide_width(s32 width);
/* Vertex functions of the text sprites (FontSpriteVertexFunc, set with font_print_set_vertex_func).
 * sprite_vtx_slant moves the two top corners right by FontSprite.vertex_param (slanted text);
 * sprite_vtx_color_lerp colours the texture between color_add (black) and color (white);
 * sprite_vtx_outline draws an outline in style FontSprite.vertex_param first; sprite_vtx_pixels_point loads the
 * sprite's own pixels with point sampling; sprite_vtx_additive draws additively. */
void sprite_vtx_slant(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_color_lerp(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_outline(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_pixels_point(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_additive(FontSprite* sprite, FontVertex* vertices);
/* Vertex function (enemy_ctrl.c): masks the sprite with the image of the sprite_put_secondary sprite as
 * the second texture stage. */
void sprite_vtx_mask(FontSprite* sprite, FontVertex* vertices);
/* Draws a printf-formatted text at x, y four times with the glow vertex functions (z, z + 0.1, ...) and,
 * except in language 5, once more 3 pixels lower with sprite_vtx_glow_drop at z + 0.5. */
void font_printf_glow(s32 x, s32 y, f32 z, const char* format, ...);
/* Glow vertex functions: the texture sampled four times, FontSprite.vertex_param texels away in four directions
 * at right angles (rotated by 0, 22.5, 45 and 67.5 degrees), summed and coloured with TEV registers C0
 * (multiplied) and C1 (added); sprite_vtx_glow_drop samples a downward fan 0.125 lower. */
void sprite_vtx_glow_0(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_glow_1(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_glow_2(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_glow_3(FontSprite* sprite, FontVertex* vertices);
void sprite_vtx_glow_drop(FontSprite* sprite, FontVertex* vertices);
/* Outline of a width x height rectangle at x, y (top left), lines `thickness` pixels wide (bitmap 18).
 * port: the original takes the GXColor by value (CodeWarrior passes a pointer to a copy). */
void sprite_put_rect_outline(GXColor color, f32 x, f32 y, f32 z, f32 width, f32 height, f32 thickness);
/* Pulsing colours with the frame counter (period frames): during the first half `add` brightens up to
 * add_level and back (mul white), during the second half `mul` darkens down to min_mul and back (add
 * black). Both alphas 0. */
void sprite_color_pulse(u32 period, u8 add_level, GXColor* add, GXColor* mul, f32 min_mul);
/* a * t + b * (1 - t), per component. */
GXColor font_color_lerp(const GXColor* a, const GXColor* b, f32 t);
/* Puts a panel (bitmap 12, borders 8) of width x height centred on x, y; color NULL: white. */
void font_draw_panel(const GXColor* color, f32 x, f32 y, f32 width, f32 height, f32 z);
void sprite_set_wide_center(s32 center_x);
void sprite_clear_wide(void);
void sprite_push_wide(void);
void sprite_pop_wide(void);
void font_draw_window(const GXColor* color, f32 x, f32 y, f32 width, f32 height, f32 z);
void font_draw_text_window(const GXColor* color, const char* text, f32 x, f32 y, f32 z, f32 margin, f32 scale);
/* font_draw_text_window with a window of bitmap 2 (borders 13 / 26) around the text. */
void font_draw_title_window(const GXColor* color, const char* text, f32 x, f32 y, f32 z, f32 margin, f32 scale);
/* Puts cell `index` of an image sheet of 20x20 pixel cells (ten per row) with the sprite. */
void sprite_put_cell20(FontSprite* sprite, u8 index);
/* The ordinal suffix of n ("st", "nd", "rd", "th"; "." in languages 1-4, "" in 5 and for 0) in a language
 * (clamped to 0..5) / in g_language. */
const char* font_ordinal_suffix_lang(u32 n, s32 language);
const char* font_ordinal_suffix_cur(u32 n);
const char* font_ordinal_suffix(u32 n, s32 language);
void sprite_set_global_offset(s32 x, s32 y);
void sprite_set_global_alpha(f32 alpha);
s32 sprite_get_global_offset_x(void);
s32 sprite_get_global_offset_y(void);
f32 sprite_get_global_alpha(void);
void sprite_order_init(FontOrderNode* nodes, u32 node_num, f32 z_offset, f32 z_near, f32 z_far);
void sprite_order_reset(void);
/* The bucket of the ordering table for view-space depth z (sprite_order_bucket_z) or for a position transformed by
 * matrix A (sprite_order_bucket_pos, by its distance from the eye); widens the used range. */
FontOrderNode* sprite_order_bucket_z(f32 z);
FontOrderNode* sprite_order_bucket_pos(const Vec* pos);
/* Bucket `index` of the ordering table (0: the nearest); widens the used range. */
FontOrderNode* sprite_order_bucket_at(s32 index);
void sprite_order_draw(void);
void sprite_order_link(FontOrderNode* nodes, s32 node_num, BOOL down);
void sprite_order_draw_chain(FontOrderNode* node);
void sprite_work_reset(void);
void sprite_work_init(void* buffer, u32 size);
/* Links a draw node (starting with a FontOrderNode) right after a bucket. */
void sprite_order_insert(FontOrderNode* bucket, void* node);
/* size bytes of the work buffer (NULL when it is used up); given back every frame by sprite_order_reset. */
void* sprite_work_alloc(u32 size);
/* The index of a bucket of the ordering table, -1 if it is none. */
s32 sprite_order_bucket_index(const FontOrderNode* bucket);
/* Sets the view frustum of the culling (SpriteLcWork.frustum) from the eye, the camera rotation and the
 * projection; the second function copies it out. */
void view_frustum_set(const Vec* eye, const S16Vec* rot, f32 fovy, f32 aspect, f32 shift_x, f32 shift_y);
void view_frustum_get(ViewFrustum* dst);
/* Sets the view frustum from a copy (view_frustum_get). */
void view_frustum_load(const ViewFrustum* src);
/* Visibility of a sphere: centre transformed by matrix A into view space, radius (times scale): 0 if it is
 * behind the eye or outside a side plane of the frustum. */
s32 view_frustum_test_sphere(const Vec* center, f32 radius);
s32 view_frustum_test_sphere_scaled(const Vec* center, f32 radius, f32 scale);
/* Saves / restores the view frustum (one level). */
void view_frustum_save(void);
void view_frustum_restore(void);
/* port: ultrawide pictures (docs/WIDESCREEN.md; not in the original). view_frustum_port_set_display widens the side
 * planes of the current view frustum by `factor` (prog_port_wide_factor) for the culling of objects that are only
 * drawn: the *_display tests use them while that frustum is the current one (else, and at factor 1, they are the
 * tests above). Game code whose result changes anything but the picture keeps the tests above. */
void view_frustum_port_set_display(f32 factor);
s32 view_frustum_test_sphere_display(const Vec* center, f32 radius);
s32 view_frustum_test_sphere_scaled_display(const Vec* center, f32 radius, f32 scale);

/* ---- objput.c part ---- */
/* g_objput_heap (.bss 0x6C798): the heap when objput_init ran (nothing reads it). */
extern s32 g_objput_heap;
struct GmaModel;
void objput_init(void);
/* Draws a model with its translucent meshes sorted by depth: opaque, the opaque meshes at once and the
 * translucent ones through the 2D ordering table; with an alpha below 1 the whole model goes through the
 * table (objput_queue_model). */
void objput_draw_model_sorted(struct GmaModel* model);
void objput_draw_model_if_visible(struct GmaModel* model);
/* objput_draw_model_sorted (after loading matrix A into GX) if the model is in view (scaled by the model scale). */
void objput_draw_model_sorted_if_visible(struct GmaModel* model);
/* objput_draw_model_sorted / objput_queue_model into ordering table bucket `bucket_index`
 * (sprite_order_bucket_at) instead of the bucket of the model's centre. */
void objput_draw_model_sorted_at(struct GmaModel* model, s32 bucket_index);
void objput_queue_model_at(struct GmaModel* model, s32 bucket_index);
/* A custom model draw function (objput_draw_model_func): called with the model and the two arguments given with it
 * (bg_draw_skinned: the skeleton and the bone list). */
typedef void (*ObjputDrawFunc)(void* model, void* arg1, void* arg2);
/* Draws a model with a custom draw function `func(model, arg1, arg2)` and the current drawing state: at once
 * if the model is opaque (no translucent meshes, alpha 1), otherwise through the 2D ordering table (bucket
 * of the model's centre, drawn later by objput_order_draw_func with the state of now). Resets the per-draw settings. */
void objput_draw_model_func(ObjputDrawFunc func, struct GmaModel* model, void* arg1, void* arg2);
/* FontOrderNode.draw of the queued custom model draws (objput_draw_model_func). */
void objput_order_draw_func(FontOrderNode* node);
/* objput_draw_model if the model is in view (scaled by the model scale), optionally loading matrix A into
 * GX first; otherwise only the per-draw settings are reset. */
void objput_draw_model_direct_if_visible(struct GmaModel* model);
void objput_draw_model_direct_if_visible_mtxa(struct GmaModel* model);
/* Models with translucent meshes, and every model while the alpha is below 1, go through the 2D ordering
 * table (objput_queue_model); the others are drawn at once (objput_draw_model). */
void objput_draw_model_or_queue(struct GmaModel* model);
/* Draws only the geometry of a model (no materials) with the current drawing state. */
void objput_draw_model_geometry(struct GmaModel* model);
void objput_draw_model(struct GmaModel* model);
/* Puts a whole model draw (matrix A, light set, drawing state, custom texture matrices) into the 2D
 * ordering table. */
void objput_queue_model(struct GmaModel* model);
/* FontOrderNode.draw of the queued model draws: the whole model / its translucent meshes. */
void objput_order_draw_model(FontOrderNode* node);
void objput_order_draw_translucent(FontOrderNode* node);
/* Scale of the bounding sphere of the next model draw (objput_reset_draw sets it back to 1). */
void objput_set_model_scale(f32 scale);
/* Ambient light colour of the model renderer (components 0..1; passed on at once, not kept in
 * g_model_draw_state). */
void objput_set_ambient(f32 r, f32 g, f32 b);
void objput_set_alpha(f32 alpha);
void objput_set_z_mode(u8 compare_enable, u8 func, u8 update_enable);
/* Custom texture matrices off (enable 0: all forgotten) or on again; returns whether any was in use. */
s32 objput_enable_custom_tex_mtx(s32 enable);
void objput_set_custom_tex_mtx(s32 index, Mtx mtx);
/* Custom texture matrix `index` = a translation by u, v. */
void objput_set_tex_translate(s32 index, f32 u, f32 v);
/* Colour multiplied into (objput_set_color_mul) / added to (objput_set_color_add_rgba, objput_set_color_add) the following models; components
 * 0..1 for the f32 forms.
 * port: objput_set_color_add takes the GXColor by value in the original (CodeWarrior passes a pointer to it). */
void objput_set_color_mul(f32 r, f32 g, f32 b, f32 a);
void objput_set_color_add_rgba(f32 r, f32 g, f32 b, f32 a);
void objput_set_color_add(const GXColor* color);
/* Fog of the following models on / off (ModelDrawState.fog_enable). */
void objput_set_fog_enable(u8 on);
/* Fog type / range and colour of the following models (applied with the drawing state while the fog is on). */
void objput_set_fog(GXFogType type, f32 start_z, f32 end_z);
void objput_set_fog_color(u8 r, u8 g, u8 b);
/* Material callback / mesh function of the following models (kept in g_model_draw_state and passed on at
 * once); both return the previous one (the value the model renderer's setter returns). */
AvdispMatCallback objput_set_mat_callback(AvdispMatCallback func);
ModelMaterialFunc objput_set_mesh_func(ModelMaterialFunc func);
void objput_apply_draw_state(const ModelDrawState* state);
/* Applies all of a saved drawing state to the model renderer (objput_restore_draw_state re-applies
 * g_model_draw_state). */
void objput_apply_saved_state(const ModelDrawState* state);
void objput_reset_draw(void);
void objput_restore_draw_state(void);
void* objput_get_load_file(void);
void objput_release_load_file(void* handle);
void objput_set_file_funcs(void);


#endif
