/* avdisp.h - avdisp.c of main.dol (0x800777D4-0x800791A4): the model display of the AV library. It draws the
 * meshes of GMA models (dol/avload.h): the display lists of ordinary models, the skin matrices of skinned
 * models, the vertices of "effective" (deformable) models drawn from triangle strip index lists (deformed
 * through weighted bones, optionally recorded into display lists); it keeps the matrix pool of the skinned
 * models and sets up the models of a loaded GMA file (avdisp_init_gma; natively it builds the native model
 * headers from the big-endian file image, whose display lists it converts in place, see avload.h).
 * The material set-up of the meshes is avdisp_mat.c
 * (avdisp_mat.h). File name from the assert of main.dol 0x80078F0C ("avdisp.c"); its float pool starts at
 * .sdata2 0x801A74A8.
 * Declares avdisp.c's functions; used by avload.c and the drawing code of main.rel and the menu modules. The GX calls
 * it makes: docs/RENDERER.md. */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_DOL_AVDISP_H
#define FZGX_DOL_AVDISP_H
#define UNIT_main_avdisp

#include "game.h"
#include "dol/avload.h"

/* The mesh function of avdisp_set_mesh_func: called for every mesh drawn instead of the material set-up
 * (avdisp_mat_setup) with an AvdispMatCallbackArgs (avdisp_mat.h) whose mesh and textures are set; the mesh is
 * drawn when it returns non-zero. (The parameter is untyped so that main.rel's ModelMaterialFunc fits.) */
typedef u8 (*AvdispMeshFunc)(void* args);

/* The display list space avdisp.c gives GXBeginDisplayList when it records the meshes of an effective model
 * (GMA_MODEL_DL_RECORD) at GmaModel.dl_buf. */
#define AVDISP_DL_RECORD_SIZE 0x80000u

/* g_avdisp_attr_comp_count (.data 0x8015AD88): the component count of each vertex attribute GX_VA_PNMTXIDX ..
 * GX_VA_TEX7; nothing in main.dol reads it. */
extern const u32 g_avdisp_attr_comp_count[21];

void avdisp_init(void);
void avdisp_clear_mtx_pool(void);
MtxPtr* avdisp_init_mtx_pool(u32 count, s32 from_arena);
MtxPtr* avdisp_get_mtx_ptrs(void);
Mtx* avdisp_use_model_mtxs(GmaModel* model, MtxPtr* dst);
u8 avdisp_set_mtx_ptrs(GmaModel* model, Mtx* mtxs);
void avdisp_set_alpha(f32 alpha);
GmaSkinVtx* avdisp_get_skin_vtxs(GmaModel* model);
GmaSkinHeader* avdisp_get_skin_header(GmaModel* model);
AvdispMeshFunc avdisp_set_mesh_func(AvdispMeshFunc func);
void avdisp_set_cull_invert(s32 on);
u32 avdisp_get_gma_vtx_size(Gma* gma);
u32 avdisp_get_tpl_size(Tpl* tpl);
void avdisp_set_model_material(GmaModel* model);
void avdisp_draw_model_geometry(GmaModel* model);
void avdisp_draw_model(GmaModel* model);
void avdisp_draw_model_opaque(GmaModel* model);
void avdisp_draw_model_translucent(GmaModel* model);
void avdisp_init_gma(Gma* gma, void* data, Tpl* tpl);
GXTexObj* avdisp_init_model(GmaModel* model, Tpl* tpl, GXTexObj* tex_objs, const char* name);

/* port: building a native model from a GCMF model of a file image (big-endian; see the native model data note
 * of avload.h).
 * avdisp_native_model_size gives the bytes of the native model block, avdisp_build_model fills such a block
 * (32-byte aligned) and returns the model in it; avdisp_init_model then sets its textures up as on the console.
 * The native meshes of an ordinary model use its display lists where they are in the image: avdisp_build_model
 * converts them to host byte order in place (once per model; the image must stay allocated as long as the
 * model), so the block holds only the headers. Effective models are copied whole into the block. */
u32 avdisp_native_model_size(const void* gcmf);
GmaModel* avdisp_build_model(void* gcmf, void* block);

#endif
