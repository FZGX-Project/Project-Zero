/* bitmap.c - the game's 2D textures ("bitmaps"): 188 categories, each one texture file per language
 * (bmp_<lang>/bmp_<name>.tpl[.lz]) that is loaded on demand into the main heap, the OS arena or one
 * of two bitmap heaps, with a GX texture object per image. A sprite is addressed by an id made of
 * its category and its image number in the file (BITMAP_ID). Also the per-scene category lists and
 * a debug name table of every sprite. */
/* Subsystem document: docs/game/twod.md */
#ifndef FZGX_MAIN_BITMAP_H
#define FZGX_MAIN_BITMAP_H

#define UNIT_main_rel_bitmap

#include "game.h"

/* Number of categories (ctgr). Category 0 (bmp_com) is common and never unloaded. */
#define BITMAP_CTGR_NUM 188
/* bitmap_unload argument: every category but 0. */
#define BITMAP_CTGR_ALL BITMAP_CTGR_NUM
/* File names per category: g_language 0 English (bmp_e), 1 German (bmp_g), 2 French (bmp_f),
 * 3 Spanish (bmp_s), 4 Italian (bmp_i), 5 Japanese (bmp); [6] is the category's symbolic name in
 * capitals (e.g. "BMP_COM"), not a file. */
#define BITMAP_LANG_NUM 7
/* Heaps a category can be loaded into: 0 = the main heap (g_main_heap), 1 and 2 = OS heaps of
 * their own, created on demand inside the main heap (bitmap_heap_create). */
#define BITMAP_HEAP_NUM 3
/* BitmapHeap.heap of a heap that does not exist. */
#define BITMAP_HEAP_NONE (-1)
/* Scene lists (bitmap_load_scene / bitmap_free_scene): number of lists and entries per list. */
#define BITMAP_SCENE_NUM 15
#define BITMAP_SCENE_CTGR_MAX 10
/* BitmapSceneCtgr.ctgr ending a scene list. */
#define BITMAP_SCENE_END (-1)
/* End marker of a sprite number list (bitmap_get_name). */
#define BITMAP_ID_END (-1)
/* Number of entries of g_bitmap_cha_ctgrs. */
#define BITMAP_CHA_NUM 44

/* Sprite id: category in bits 8-23, image number in the category's file in bits 0-7. */
#define BITMAP_ID(ctgr, image) (((u32)(ctgr) << 8) | (u32)(image))

/* Category ids (bitmap_load_ctgr, BITMAP_ID) of g_bitmap_ctgrs that the menu modules use, named after the
 * category's symbolic name ([6], "BMP_<name>"). */
#define BITMAP_CTGR_COM 0x00             /* "BMP_COM": images shared by every module (never unloaded) */
#define BITMAP_CTGR_ADV 0x01             /* "BMP_ADV": the title's copyright and "PRESS START"; movie overlays */
#define BITMAP_CTGR_ADVGC 0x03           /* "BMP_ADVGC": the title logo */
#define BITMAP_CTGR_CARDT_CUSTOM 0x09    /* "BMP_CARDT_CUSTOM": the card logo of a custom machine */
#define BITMAP_CTGR_CARNAME_BFALCON 0x30 /* "BMP_CARNAME_BFALCON" */
#define BITMAP_CTGR_CHA_FALCON 0x64      /* "BMP_CHA_FALCON" */
#define BITMAP_CTGR_CUS 0x85             /* "BMP_CUS": the customize top menu and memory card screens */
#define BITMAP_CTGR_EMB 0x86             /* "BMP_EMB": the emblem editor's images (its palette's too) */
#define BITMAP_CTGR_END 0x87             /* "BMP_END": the images of the movie BMP command */
#define BITMAP_CTGR_GAR 0x89             /* "BMP_GAR": window frames, scroll bars, the pilot list */
#define BITMAP_CTGR_GRA 0x8B             /* "BMP_GRA" */
#define BITMAP_CTGR_INT 0x8C             /* "BMP_INT": the interview's pictures */
#define BITMAP_CTGR_LOGO 0x8E            /* "BMP_LOGO": the start-up logos */
#define BITMAP_CTGR_NAME 0x8F            /* "BMP_NAME": the name entry */
#define BITMAP_CTGR_PAS 0x91             /* "BMP_PAS" */
#define BITMAP_CTGR_PRO 0x93             /* "BMP_PRO": frames, panels and arrows of the pilot profiles */
#define BITMAP_CTGR_RAC 0x94             /* "BMP_RAC": the button icons of the controls explanation */
#define BITMAP_CTGR_RANK 0x95            /* "BMP_RANK" */
#define BITMAP_CTGR_REP 0x96             /* "BMP_REP": the replay menu */
#define BITMAP_CTGR_RES 0x97             /* "BMP_RES" */
#define BITMAP_CTGR_RESAC 0x98           /* "BMP_RESAC" */
#define BITMAP_CTGR_RESGC 0x99           /* "BMP_RESGC" */
#define BITMAP_CTGR_SEL 0x9A             /* "BMP_SEL" */
#define BITMAP_CTGR_SEL1P 0x9B           /* "BMP_SEL1P" */
#define BITMAP_CTGR_SEL1W 0x9C           /* "BMP_SEL1W" */
#define BITMAP_CTGR_SEL4P 0x9D           /* "BMP_SEL4P" */
#define BITMAP_CTGR_SELAC 0x9E           /* "BMP_SELAC" */
#define BITMAP_CTGR_SELAF 0x9F           /* "BMP_SELAF" */
#define BITMAP_CTGR_SELFA 0xA0           /* "BMP_SELFA": the pilots' faces (6 x 7 cells of 120 x 120) */
#define BITMAP_CTGR_SELGF 0xA1           /* "BMP_SELGF": the cup emblems */
#define BITMAP_CTGR_SELTA 0xA2           /* "BMP_SELTA" */
#define BITMAP_CTGR_SHOP 0xA3            /* "BMP_SHOP": the parts shop */
#define BITMAP_CTGR_STO 0xBA             /* "BMP_STO": the story mode's menus */
#define BITMAP_CTGR_VIEW 0xBB            /* "BMP_VIEW" */

/* BitmapImage.format: the GXTexFmt and a flag for table entries without an image. */
#define BITMAP_IMAGE_FORMAT_MASK 0x1F
#define BITMAP_IMAGE_EMPTY 0x100

/* One entry of the image table of a texture file. The file stores it big-endian; bitmap.c
 * converts the table to native byte order after loading (port), the image data stays in GX
 * texture format. */
typedef struct BitmapImage {
    /* 0x00 */ u32 format; /* GXTexFmt (BITMAP_IMAGE_FORMAT_MASK) | BITMAP_IMAGE_EMPTY */
    /* 0x04 */ u32 offset; /* offset of the image data from the start of the file */
    /* 0x08 */ u16 width;
    /* 0x0A */ u16 height;
    /* 0x0C */ u16 unused_0C; /* not used by the game; bitmap.c's byte-order conversion copies it */
    /* 0x0E */ u16 unused_0E; /* as unused_0C */
} BitmapImage; /* size = 0x10 */

/* A loaded texture file: this header, then (at the next 32-byte boundary) the file itself. */
typedef struct BitmapFile {
    /* 0x00 */ u32 count;           /* number of images (first word of the file) */
    /* 0x04 */ BitmapImage* images; /* [count] the file's image table (file + 4) */
    /* 0x08 */ u32 unused_08;       /* not used by the game */
    /* 0x0C */ GXTexObj* texobjs;   /* [count] texture objects (left uninitialised for images
                                       that are empty or have a zero size) */
} BitmapFile;                       /* size = 0x10 */

/* One category. */
typedef struct BitmapCtgr {
    /* 0x00 */ s32 loaded;                              /* 1 while the file is loaded */
    /* 0x04 */ const char* file_names[BITMAP_LANG_NUM]; /* per g_language */
    /* 0x20 */ BitmapFile* file;                        /* buffer of the file (kept after unloading) */
    /* 0x24 */ u8 heap_id;                              /* heap the file was loaded into */
    /* 0x25 */ u8 pad_25[3];
} BitmapCtgr; /* size = 0x28 */

/* A heap categories can be loaded into. */
typedef struct BitmapHeap {
    /* 0x00 */ s32 heap;  /* OS heap handle, BITMAP_HEAP_NONE */
    /* 0x04 */ void* buf; /* the heap's memory, allocated from the main heap */
    /* 0x08 */ u32 size;  /* size of buf */
} BitmapHeap;             /* size = 0xC */

/* One entry of a scene list: a category and the heap to load it into. */
typedef struct BitmapSceneCtgr {
    /* 0x00 */ s32 ctgr; /* BITMAP_SCENE_END ends the list */
    /* 0x04 */ s32 heap_id;
} BitmapSceneCtgr; /* size = 0x8 */

/* g_bitmap_ctgrs: every category. */
extern BitmapCtgr g_bitmap_ctgrs[BITMAP_CTGR_NUM];
/* g_bitmap_cha_ctgrs: the category of the bmp_cha_<name> texture file of each of 44 characters
 * (categories 87 .. 130), read by game.c and sel_static_disp.c. */
extern s32 g_bitmap_cha_ctgrs[BITMAP_CHA_NUM];

void bitmap_init(void);
void bitmap_load_scene(s32 scene);
void bitmap_free_scene(s32 scene);
void bitmap_prefetch_ctgr(s32 ctgr);
void bitmap_load_ctgr_to_arena(s32 ctgr);
void bitmap_load_ctgr(s32 ctgr);
void bitmap_load_ctgr_to_heap(s32 ctgr, s32 heap_id);
void bitmap_unload_ctgr_keep_heap(s32 ctgr);
void bitmap_unload_ctgr(s32 ctgr);
void bitmap_unload_heap_ctgrs(s32 heap_id);
void bitmap_unload_ctgr_and_reset(s32 ctgr);
void bitmap_unload(s32 ctgr, BOOL keep_heap);
void bitmap_heap_create(s32 heap_id);
void bitmap_heap_destroy(s32 heap_id);
BOOL bitmap_is_loaded(s32 ctgr);
void bitmap_select_ctgr(s32 ctgr);
const char* bitmap_get_name(s32 ctgr, s32 image);
u16 bitmap_get_width(u32 id);
u16 bitmap_get_height(u32 id);
GXTexFmt bitmap_get_format(u32 id);
BitmapImage* bitmap_get_image(u32 id);
void bitmap_on_load(void);
void bitmap_reload_all(void);

#endif
