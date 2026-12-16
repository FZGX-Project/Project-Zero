/* objput.h - objput.c of main.rel: object (model) placement and drawing helpers of the main program. Holds the
 * allocation hooks the program installs into main.dol's model loader and the last small helpers of
 * the file (matrix pool size, destination alpha, a material callback). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_OBJPUT_H
#define FZGX_MAIN_OBJPUT_H

#define UNIT_main_rel_objput

#include "game.h"

/* Allocation hooks of main.dol's model loader (installed by font.c's objput_init through
 * avload_set_alloc_func / avload_set_free_func, replacing the loader's default g_main_heap hooks): the
 * loader asks for its file blocks rounded up to 32 bytes (some with a header or a block in front), for
 * record sizes (sizeof(Gma), sizeof(Tpl)) and, through avload_alloc, for the sizes main.dol's model
 * renderer gives, and frees what it got back. Both use g_main_heap and report this file's name and
 * line to the heap diagnostics. */
void* objput_alloc(u32 size);
void objput_free(void* ptr);

/* Number of 48-byte matrices main.dol's model renderer reserves for its matrix pool when the scene
 * heap is reset (avdisp_init_mtx_pool). Only objput_init writes it. */
/* Matrices main.dol's model renderer reserves for its matrix pool (objput_init sets 0x60). */
extern u32 g_objput_mtx_pool_size;
u32 objput_get_mtx_pool_size(void);

/* Sets the destination alpha (GXSetDstAlpha) and remembers it in g_model_draw_state. */
void objput_set_dst_alpha(BOOL enable, u8 alpha);

/* Model renderer material callback (ModelMaterialFunc) that skips the meshes' own material setup and
 * draws every mesh with the GX state set by the caller (shadow map rendering). */
u8 objput_material_none(void* draw_info);

#endif /* FZGX_MAIN_OBJPUT_H */
