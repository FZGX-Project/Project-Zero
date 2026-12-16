/* objput.c - object (model) placement and drawing helpers (main.rel). */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/objput.h"
#include "main/_prolog.h"
#include "main/font.h"
#include "dol/osalloc.h"
/* clang-format on */

/* port: lbl_1_data_1C650 is the file name string "objput.c" passed to the heap wrappers; it is the
 * string literal below. */

/* Model loader allocation hook: `size` bytes from the main heap. */
/* @orig main_rel 0x00056664 */
void* objput_alloc(u32 size) {
    return alloc_malloc(g_main_heap, size, "objput.c", 1273);
}

/* Model loader free hook: gives `ptr` back to the main heap. */
/* @orig main_rel 0x000566A0 */
void objput_free(void* ptr) {
    alloc_free(g_main_heap, ptr, "objput.c", 1281);
}

/* Size of the matrix pool of main.dol's model renderer (.bss 0x6C79C); objput_init sets 0x60. */
u32 g_objput_mtx_pool_size;

/* Number of 48-byte matrices main.dol's model renderer reserves for its matrix pool; asked by
 * alloc_reset_game_heap (_prolog.c) for avdisp_init_mtx_pool after the scene heap is rebuilt. */
/* @orig main_rel 0x000566DC */
u32 objput_get_mtx_pool_size(void) {
    return g_objput_mtx_pool_size;
}

/* Destination alpha for the following draws: remembered in g_model_draw_state (objput_restore_draw_state applies it
 * again when the whole state is restored) and set at once. */
/* @orig main_rel 0x000566EC */
void objput_set_dst_alpha(BOOL enable, u8 alpha) {
    g_model_draw_state.dst_alpha_enable = (u8)enable;
    g_model_draw_state.dst_alpha = alpha;
    GXSetDstAlpha((GXBool)enable, alpha);
}

/* Material callback for main.dol's model renderer (ModelMaterialFunc; shadowmap.c installs it with
 * avdisp_set_mesh_func): does no material setup at all, so every mesh is drawn with the GX state the caller
 * has set. */
/* @orig main_rel 0x00056724 */
u8 objput_material_none(void* draw_info) {
    (void)draw_info;
    return TRUE;
}
