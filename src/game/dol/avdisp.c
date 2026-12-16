/* avdisp.c - the model display of the AV library of main.dol (0x800777D4-0x800791A4): drawing the meshes of
 * GMA models, the skin matrix pool, the deformation of effective models and the set-up of loaded GMA files;
 * see avdisp.h. The material set-up of the meshes is avdisp_mat.c.
 *
 * port: the console draws straight from the GMA file image relocated in place. Natively avdisp_init_gma builds
 * native model headers from the file image (avdisp_build_model, below avdisp_end_model): the same layout as the
 * console structures, but with native headers (GmaModel, GmaTexture, GmaMesh hold pointers and are larger) and
 * all data in host byte order. The display lists stay in the file image, converted to host byte order in place
 * (as gx.h requires), and the native meshes point at them (GmaMesh.dl_data); the draw code walks the meshes
 * with the native sizes (gma_mesh_next). So a GMA costs about as much memory as on the console (see the native
 * model data note of avload.h; only effective models are copied whole). */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
/* clang-format on */

/* The native structures that keep the console layout (the draw code addresses vertices by byte offsets). */
_Static_assert(sizeof(GmaSkinHeader) == GMA_SKIN_HEADER_BLOCK_SIZE, "GmaSkinHeader");
_Static_assert(sizeof(GmaSkinVtx) == GMA_SKIN_VTX_FILE_SIZE, "GmaSkinVtx");
_Static_assert(sizeof(GmaSkinVtx16) == GMA_SKIN_VTX_FILE_SIZE, "GmaSkinVtx16");
_Static_assert(sizeof(GmaSkinEntry) == GMA_SKIN_ENTRY_FILE_SIZE, "GmaSkinEntry");
_Static_assert(sizeof(GmaMeshExtra) == GMA_MESH_EXTRA_FILE_SIZE, "GmaMeshExtra");

/* .data 0x8015AD88 (inside the .data block at 0x8015AD48, after the strings "Warning: not effective model.\n" and
 * the unused "Warning: not skinning model.\n"): the number of components of each vertex attribute, GX_VA_PNMTXIDX ..
 * GX_VA_TEX7. Nothing in main.dol reads it. */
const u32 g_avdisp_attr_comp_count[21] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 3, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2};

/* .sdata 0x801A6628: the name of the model table entries without a model (.data 0x8015AD38) */
static const char* s_invalid_model_name = "Invalid Model";

/* .sbss */
static AvdispMeshFunc s_mesh_func; /* 0x801A6D90: replaces the material set-up of the meshes (NULL: none) */
static s32 s_skip_material;        /* 0x801A6D94: draw without the material set-up (avdisp_draw_model_geometry) */
static s32 s_cull_invert;          /* 0x801A6D98: 0, or 3 to swap the culled sides (avdisp_set_cull_invert) */
static s32 s_cur_cull;             /* 0x801A6D9C: the hardware cull mode set last (genMode reject field: 1 culls
                                    * what GX_CULL_BACK culls, 2 what GX_CULL_FRONT culls) */
static s32 s_mtx_pool_from_heap;   /* 0x801A6DA0: the matrix pool was allocated (not taken from the arena); never
                                    * read */
static MtxPtr* s_mtx_ptrs;         /* 0x801A6DA4: the skin matrices: bone n of the model drawn is s_mtx_ptrs[n] */
static Mtx* s_mtx_pool;            /* 0x801A6DA8: the matrices loaded into the GX matrix slots (view * bone) */

static void avdisp_call_display_list(const void* list, u32 size);
static u8* avdisp_draw_skin_mesh(GmaMesh* mesh, GmaTexture* textures, GmaSkinHeader* hdr, u8* indices, GmaModel* model);
static void avdisp_skin_deform(GmaSkinHeader* hdr);
static void avdisp_draw_skin_meshes(GmaModel* model, GmaSkinHeader* hdr, GmaTexture* textures);
static void avdisp_draw_skin_meshes_part(GmaModel* model, GmaSkinHeader* hdr, GmaTexture* textures, s32 opaque);
static void avdisp_draw_skin_strips(u32 attrs, const u8* vtxs, const u32* list, s32 count);
static void avdisp_draw_skin_strips16(u32 attrs, const u8* vtxs, const u16* list, s32 count);
static GmaMesh* avdisp_draw_mesh(GmaModel* model, GmaMesh* mesh, GmaTexture* textures);
static void avdisp_load_mesh_mtxs(const u8* mtx_ids);
static void avdisp_load_model_mtxs(GmaModel* model);
static void avdisp_end_model(s32 skinned);
static void avdisp_load_gen_mode(s32 cull);
static void avdisp_set_cull_hw(s32 cull);

/* The hardware cull mode for the models drawn from now on, from the GX state cache's GXCullMode (the console
 * swaps GX_CULL_FRONT and GX_CULL_BACK with an xor; GX_CULL_ALL becomes 0). Inlined by the draw functions. */
static inline s32 avdisp_cull_from_cache(void) {
    s32 cull = (s32)g_gx_state_cache->cull_mode;

    if (cull != 0) {
        cull ^= 3;
    }
    return cull;
}

/* Initialises the model display: the GX state cache, the material set-up and its colours, the matrix pool and
 * the default memory and file functions of the loaders. */
/* @orig main 0x800777D4 */
void avdisp_init(void) {
    gxutil_init_state_cache();
    g_avdisp_alpha = 1.0f;
    avdisp_set_post_mult_color(1.0f, 1.0f, 1.0f, 1.0f);
    avdisp_set_post_add_color(0.0f, 0.0f, 0.0f, 0.0f);
    s_mesh_func = NULL;
    s_cull_invert = 0;
    s_skip_material = FALSE;
    avdisp_mat_init();
    avdisp_clear_mtx_pool();
    avload_set_default_mem_funcs();
    avload_set_default_file_funcs();
}

/* Forgets the matrix pool (the heap it was in is gone). */
/* @orig main 0x80077848 */
void avdisp_clear_mtx_pool(void) {
    s_mtx_pool = NULL;
    s_mtx_ptrs = NULL;
    s_mtx_pool_from_heap = FALSE;
    (void)s_mtx_pool_from_heap; /* port: never read by the game; silences -Wunused-but-set-global */
}

/* Sets up the matrix pool for `count` matrices: from the top of the arena (which is lowered; the matrix table is
 * not filled then) or allocated with the loaders' allocation function (the table then points at the pool
 * matrices). Returns the skin matrix table. */
/* @orig main 0x8007785C */
MtxPtr* avdisp_init_mtx_pool(u32 count, s32 from_arena) {
    u32 i;

    if (from_arena) {
        u8* hi = OSGetArenaHi();

        s_mtx_pool_from_heap = FALSE;
        /* both sizes are rounded down to 32 bytes (as on the console: the blocks overlap for an odd count).
         * port: sizeof(MtxPtr) instead of the console's 4-byte pointers */
        s_mtx_pool = (Mtx*)(void*)(hi - ((count * sizeof(Mtx)) & ~(size_t)0x1F));
        s_mtx_ptrs = (MtxPtr*)(void*)((u8*)s_mtx_pool - ((count * sizeof(MtxPtr)) & ~(size_t)0x1F));
        OSSetArenaHi(s_mtx_ptrs);
    } else {
        s_mtx_pool = avload_alloc((u32)(count * sizeof(Mtx)));
        s_mtx_ptrs = avload_alloc((u32)(count * sizeof(MtxPtr)));
        s_mtx_pool_from_heap = TRUE;
        for (i = 0; i < count; i++) {
            s_mtx_ptrs[i] = s_mtx_pool[i];
        }
    }
    return s_mtx_ptrs;
}

/* The skin matrix table (bone n -> matrix): the game points its entries at the bone matrices of a model before
 * drawing it. */
/* @orig main 0x80077A18 */
MtxPtr* avdisp_get_mtx_ptrs(void) { return s_mtx_ptrs; }

/* The default (rest pose) matrices of `model`: with `dst` NULL the skin matrix table is pointed at them,
 * otherwise they are copied to the matrices dst[0..]. Returns them. */
/* @orig main 0x80077A20 */
Mtx* avdisp_use_model_mtxs(GmaModel* model, MtxPtr* dst) {
    Mtx* mtxs = gma_model_mtxs(model);
    Mtx* mtx = mtxs;
    u8 i;

    if (dst == NULL) {
        MtxPtr* ptr = s_mtx_ptrs;

        for (i = 0; i < model->mtx_count; i++) {
            *ptr = *mtx;
            mtx++;
            ptr++;
        }
    } else {
        for (i = 0; i < model->mtx_count; i++) {
            mathutil_mtx_copy(*mtx, *dst);
            mtx++;
            dst++;
        }
    }
    return mtxs;
}

/* Points the skin matrix table at the matrices mtxs[0..] (as many as `model` has); returns that number. Unused
 * by the game. */
/* @orig main 0x80077AD0 */
u8 avdisp_set_mtx_ptrs(GmaModel* model, Mtx* mtxs) {
    s32 i;

    for (i = 0; i < model->mtx_count; i++) {
        s_mtx_ptrs[i] = *mtxs;
        mtxs++;
    }
    return model->mtx_count;
}

/* Sets the opacity factor of the models drawn next (reset to 1.0 after every model). */
/* @orig main 0x80077B04 */
void avdisp_set_alpha(f32 alpha) { g_avdisp_alpha = alpha; }

/* The vertices of an effective model (NULL with a warning for other models). */
/* @orig main 0x80077B14 */
GmaSkinVtx* avdisp_get_skin_vtxs(GmaModel* model) {
    GmaSkinHeader* hdr = (GmaSkinHeader*)(void*)gma_model_first_mesh(model);

    if (model->flags & GMA_MODEL_EFFECTIVE) {
        return (GmaSkinVtx*)(void*)((u8*)hdr + hdr->vtx_offset);
    }
    OSReport("Warning: not effective model.\n");
    return NULL;
}

/* The skin header of an effective model (NULL with a warning for other models). */
/* @orig main 0x80077B64 */
GmaSkinHeader* avdisp_get_skin_header(GmaModel* model) {
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        return (GmaSkinHeader*)(void*)gma_model_first_mesh(model);
    }
    OSReport("Warning: not effective model.\n");
    return NULL;
}

/* Sets the mesh function (NULL: the material set-up of the meshes); returns the previous one. */
/* @orig main 0x80077BAC */
AvdispMeshFunc avdisp_set_mesh_func(AvdispMeshFunc func) {
    AvdispMeshFunc old = s_mesh_func;

    s_mesh_func = func;
    return old;
}

/* Swaps the culled sides of the models drawn from now on (for mirrored matrices). */
/* @orig main 0x80077BBC */
void avdisp_set_cull_invert(s32 on) { s_cull_invert = on != 0 ? 3 : 0; }

/* A vertex data size of all models of `gma` (main.rel adds it to its memory statistics): for ordinary meshes the
 * display list bytes divided by the vertex size, for effective meshes the strip index counts times the vertex
 * size (float vertex sizes, gxutil_get_vtx_size).
 * The console walks the meshes of an effective model from the skin header instead of the first mesh (0x20 bytes
 * early), so its sums for such models are garbage (the attributes of the first one are the model flags, the
 * "sizes" the ambient and specular colours of the real mesh); natively the same fields are read (the GmaMesh
 * offsets up to 0x48 are the console ones), but the colours are byte arrays read as host words. */
/* @orig main 0x80077BD4 */
u32 avdisp_get_gma_vtx_size(Gma* gma) {
    u32 total = 0;
    u32 i;

    for (i = 0; i < gma->model_count; i++) {
        GmaModel* model = gma->models[i].model;

        if (model != NULL) {
            u32 size = 0;
            u32 k;
            GmaMesh* mesh = gma_model_first_mesh(model);

            for (k = 0; k < (u32)(model->opaque_mesh_count + model->translucent_mesh_count); k++) {
                u32 vtx_size = gxutil_get_vtx_size(mesh->vtx_attrs, 0);

                if (model->flags & GMA_MODEL_EFFECTIVE) {
                    if (mesh->dl_size[0] != 0) {
                        size += vtx_size * mesh->dl_size[0];
                    }
                    if (mesh->dl_size[1] != 0) {
                        size += vtx_size * mesh->dl_size[1];
                    }
                    mesh++;
                } else {
                    /* port: divwu by 0 gives an undefined result on the console; 0 here */
                    if (mesh->dl_size[0] != 0) {
                        size += vtx_size != 0 ? mesh->dl_size[0] / vtx_size : 0;
                    }
                    if (mesh->dl_size[1] != 0) {
                        size += vtx_size != 0 ? mesh->dl_size[1] / vtx_size : 0;
                    }
                    mesh = gma_mesh_next(mesh);
                }
            }
            total += size;
        }
    }
    return total;
}

/* The texture buffer bytes of all textures of `tpl` (GXGetTexBufferSize with the mipmap levels the texture
 * objects of avload.c would use). */
/* @orig main 0x80077D40 */
u32 avdisp_get_tpl_size(Tpl* tpl) {
    u32 size = 0;
    u32 i;

    for (i = 0; i < tpl->count; i++) {
        const TplDesc* desc = &tpl_descs(tpl)[i];
        s32 lod;
        u16 max_lod;

        if (tpl_desc_format(desc) & TPL_DESC_INVALID) {
            continue;
        }
        lod = avload_tex_max_lod(tpl_desc_width(desc), tpl_desc_height(desc));
        if (lod == -1) {
            lod = 0;
        }
        /* the console compares this u16 with -1 as well (always unequal) */
        max_lod = tpl_desc_max_lod(desc);
        if ((u32)max_lod < (u32)lod) {
            lod = max_lod;
        }
        size += GXGetTexBufferSize(tpl_desc_width(desc), tpl_desc_height(desc), tpl_desc_format(desc) & 0x1F, lod != 0,
                                   (u8)lod);
    }
    return size;
}

/* Sets up the material of the first mesh of `model` (starting the model, unless a mesh function is set) without
 * drawing anything. For an effective model the skin header is passed as the mesh (as on the console). */
/* @orig main 0x80077E0C */
void avdisp_set_model_material(GmaModel* model) {
    GmaTexture* textures = gma_model_textures(model);
    GmaMesh* mesh = gma_model_first_mesh(model);

    s_cur_cull = avdisp_cull_from_cache();
    if (s_mesh_func == NULL) {
        avdisp_mat_begin_model(model, mesh);
    }
    avdisp_mat_setup(mesh, textures);
}

/* Draws all meshes of `model` with matrix A without the material set-up (the GX state the caller set). */
/* @orig main 0x80077E7C */
void avdisp_draw_model_geometry(GmaModel* model) {
    GmaTexture* textures = gma_model_textures(model);
    GmaMesh* mesh = gma_model_first_mesh(model);
    s32 i;

    s_cur_cull = avdisp_cull_from_cache();
    if (model->flags & GMA_MODEL_SKIN) {
        avdisp_load_model_mtxs(model);
    } else if ((model->flags & GMA_MODEL_DEFORM) && !(model->flags & GMA_MODEL_DL_PLAYBACK)) {
        avdisp_skin_deform((GmaSkinHeader*)(void*)mesh);
    }
    s_skip_material = TRUE;
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        avdisp_draw_skin_meshes(model, (GmaSkinHeader*)(void*)mesh, textures);
    } else {
        for (i = 0; i < model->opaque_mesh_count + model->translucent_mesh_count; i++) {
            mesh = avdisp_draw_mesh(model, mesh, textures);
        }
    }
    s_skip_material = FALSE;
    model->flags &= ~(GMA_MODEL_DL_RECORD | GMA_MODEL_DL_PLAYBACK);
    avdisp_end_model((model->flags >> 2) & 1);
}

/* Draws all meshes of `model` with matrix A (the skinned ones with the skin matrices, the effective ones
 * deformed first). */
/* @orig main 0x80077F8C */
void avdisp_draw_model(GmaModel* model) {
    GmaTexture* textures = gma_model_textures(model);
    GmaMesh* mesh = gma_model_first_mesh(model);
    s32 i;

    s_cur_cull = avdisp_cull_from_cache();
    if (model->flags & GMA_MODEL_SKIN) {
        avdisp_load_model_mtxs(model);
    } else if ((model->flags & GMA_MODEL_DEFORM) && !(model->flags & GMA_MODEL_DL_PLAYBACK)) {
        avdisp_skin_deform((GmaSkinHeader*)(void*)mesh);
    }
    if (s_mesh_func == NULL) {
        avdisp_mat_begin_model(model, mesh);
    }
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        avdisp_draw_skin_meshes(model, (GmaSkinHeader*)(void*)mesh, textures);
    } else {
        for (i = 0; i < model->opaque_mesh_count + model->translucent_mesh_count; i++) {
            mesh = avdisp_draw_mesh(model, mesh, textures);
        }
    }
    model->flags &= ~(GMA_MODEL_DL_RECORD | GMA_MODEL_DL_PLAYBACK);
    avdisp_end_model((model->flags >> 2) & 1);
}

/* avdisp_draw_model for the opaque meshes only. */
/* @orig main 0x800780A4 */
void avdisp_draw_model_opaque(GmaModel* model) {
    GmaTexture* textures = gma_model_textures(model);
    GmaMesh* mesh = gma_model_first_mesh(model);
    s32 i;

    s_cur_cull = avdisp_cull_from_cache();
    if (model->flags & GMA_MODEL_SKIN) {
        avdisp_load_model_mtxs(model);
    } else if ((model->flags & GMA_MODEL_DEFORM) && !(model->flags & GMA_MODEL_DL_PLAYBACK)) {
        avdisp_skin_deform((GmaSkinHeader*)(void*)mesh);
    }
    if (s_mesh_func == NULL) {
        avdisp_mat_begin_model(model, mesh);
    }
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        avdisp_draw_skin_meshes_part(model, (GmaSkinHeader*)(void*)mesh, textures, TRUE);
    } else {
        for (i = 0; i < model->opaque_mesh_count; i++) {
            mesh = avdisp_draw_mesh(model, mesh, textures);
        }
    }
    model->flags &= ~(GMA_MODEL_DL_RECORD | GMA_MODEL_DL_PLAYBACK);
    avdisp_end_model((model->flags >> 2) & 1);
}

/* avdisp_draw_model for the translucent meshes only. */
/* @orig main 0x800781B8 */
void avdisp_draw_model_translucent(GmaModel* model) {
    GmaTexture* textures = gma_model_textures(model);
    GmaMesh* mesh = gma_model_first_mesh(model);
    s32 i;

    s_cur_cull = avdisp_cull_from_cache();
    if (model->flags & GMA_MODEL_SKIN) {
        avdisp_load_model_mtxs(model);
    } else if ((model->flags & GMA_MODEL_DEFORM) && !(model->flags & GMA_MODEL_DL_PLAYBACK)) {
        avdisp_skin_deform((GmaSkinHeader*)(void*)mesh);
    }
    if (s_mesh_func == NULL) {
        avdisp_mat_begin_model(model, mesh);
    }
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        avdisp_draw_skin_meshes_part(model, (GmaSkinHeader*)(void*)mesh, textures, FALSE);
    } else {
        for (i = model->opaque_mesh_count; i > 0; i--) {
            mesh = gma_mesh_next(mesh);
        }
        for (i = 0; i < model->translucent_mesh_count; i++) {
            mesh = avdisp_draw_mesh(model, mesh, textures);
        }
    }
    model->flags &= ~(GMA_MODEL_DL_RECORD | GMA_MODEL_DL_PLAYBACK);
    avdisp_end_model((model->flags >> 2) & 1);
}

/* Draws the display list `list` of `size` bytes. */
/* @orig main 0x80078344 */
static void avdisp_call_display_list(const void* list, u32 size) {
    /* port: the console writes the call display list command (0x40, address, size) into the FIFO itself */
    GXCallDisplayList(list, size);
}

/* Draws mesh `mesh` of the effective model `model` (skin header `hdr`) from its triangle strip index lists at
 * `indices` (16-bit lists for GMA_MODEL_16BIT models); with GMA_MODEL_DL_RECORD the strips are recorded into
 * display lists at GmaModel.dl_buf as well, with GMA_MODEL_DL_PLAYBACK the recorded lists are drawn instead.
 * Returns the index lists of the next mesh. */
/* @orig main 0x80078360 */
static u8* avdisp_draw_skin_mesh(GmaMesh* mesh, GmaTexture* textures, GmaSkinHeader* hdr, u8* indices,
                                 GmaModel* model) {
    const u8* vtxs = (const u8*)hdr + hdr->vtx_offset;
    s32 cull = s_cull_invert ^ 2;
    u8 draw;
    s32 i;

    if (mesh->flags & GMA_MESH_DOUBLE_SIDED) {
        cull = 0;
    }
    gxutil_set_vtx_desc_direct(mesh->vtx_attrs);
    if (s_mesh_func != NULL) {
        AvdispMatCallbackArgs args;

        memset(&args, 0, sizeof(args)); /* port: the console leaves the other fields uninitialised */
        args.mesh = mesh;
        args.textures = textures;
        draw = s_mesh_func(&args);
    } else {
        if (!s_skip_material) {
            avdisp_mat_setup(mesh, textures);
        }
        draw = TRUE;
    }
    if (!draw) {
        return indices;
    }
    __GXSetDirtyState();
    for (i = 0; i < 2; i++) {
        if (mesh->dl_flags & (1 << i)) {
            avdisp_set_cull_hw(cull);
            if (model->flags & GMA_MODEL_DL_PLAYBACK) {
                avdisp_call_display_list(mesh->dl_cache[i], mesh->dl_cache_size[i]);
            } else {
                if (model->flags & GMA_MODEL_DL_RECORD) {
                    /* the next 32-byte boundary of the record buffer */
                    mesh->dl_cache[i] = model->dl_buf + ((0x20 - ((uintptr_t)model->dl_buf & 0x1F)) & 0x1F);
                    gxutil_begin_display_list(mesh->dl_cache[i], AVDISP_DL_RECORD_SIZE);
                    GXResetWriteGatherPipe();
                }
                if (hdr->model_flags & GMA_MODEL_16BIT) {
                    avdisp_draw_skin_strips16(mesh->vtx_attrs, vtxs, (const u16*)(const void*)indices,
                                              (s32)mesh->dl_size[i]);
                    indices += mesh->dl_size[i] * sizeof(u16);
                } else {
                    avdisp_draw_skin_strips(mesh->vtx_attrs, vtxs, (const u32*)(const void*)indices,
                                            (s32)mesh->dl_size[i]);
                    indices += mesh->dl_size[i] * sizeof(u32);
                }
                if (model->flags & GMA_MODEL_DL_RECORD) {
                    mesh->dl_cache_size[i] = gxutil_end_display_list();
                    avdisp_call_display_list(mesh->dl_cache[i], mesh->dl_cache_size[i]);
                    model->dl_buf = mesh->dl_cache[i] + mesh->dl_cache_size[i];
                    model->dl_buf_size += mesh->dl_cache_size[i];
                }
            }
        }
        if (cull != 0) {
            cull = s_cull_invert ^ 1;
        }
    }
    return indices;
}

/* Deforms an effective model (GMA_MODEL_DEFORM): every vertex becomes the sum of its weighted bone entries
 * (GmaSkinVtx.weight_count of them, in vertex order) transformed by the skin matrices: position = sum of
 * weight * (matrix * entry position), normal = sum of (3x3 matrix * entry normal).
 * port: hand-written paired-single code on the console that streams the entries through the locked cache
 * (a 2 KB ring at 0xE0003800 refilled by DMA 1 KB at a time, waiting on HID2); natively they are read from the
 * model in the same order. The fused multiply-adds are the paired-single lanes of the original (ps_madd: the
 * lane (m02, m03) * (z, 1) + (m00 * x, m01 * y) of each matrix row; ps_madds0: the weighted sums (px, py) and
 * (pz, pw), whose second lane pw is never stored). */
/* @orig main 0x80078538 */
static void avdisp_skin_deform(GmaSkinHeader* hdr) {
    const GmaSkinEntry* entry = (const GmaSkinEntry*)(const void*)((u8*)hdr + hdr->entry_offset);
    GmaSkinVtx* vtx = (GmaSkinVtx*)(void*)((u8*)hdr + hdr->vtx_offset);
    MtxPtr* mtxs = s_mtx_ptrs;
    u32 vtx_left = hdr->vtx_count;

    do {
        s32 left = vtx->weight_count;
        f32 px = 0.0f;
        f32 py = 0.0f;
        f32 pz = 0.0f;
        f32 nx = 0.0f;
        f32 ny = 0.0f;
        f32 nz = 0.0f;
        f32 pw = 0.0f;

        do { /* at least one entry, also for a count of 0 (as on the console) */
            MtxPtr m = mtxs[entry->bone];
            f32 x = entry->pos.x;
            f32 y = entry->pos.y;
            f32 z = entry->pos.z;
            f32 ex = entry->nrm.x;
            f32 ey = entry->nrm.y;
            f32 ez = entry->nrm.z;
            f32 w = entry->weight;
            f32 tx = ppc_fmadds(m[0][2], z, m[0][0] * x) + ppc_fmadds(m[0][3], 1.0f, m[0][1] * y);
            f32 ty = ppc_fmadds(m[1][2], z, m[1][0] * x) + ppc_fmadds(m[1][3], 1.0f, m[1][1] * y);
            f32 tz_b = ppc_fmadds(m[2][3], 1.0f, m[2][1] * y);
            f32 tz = ppc_fmadds(m[2][2], z, m[2][0] * x) + tz_b;
            f32 tnx = m[0][2] * ez + (m[0][0] * ex + m[0][1] * ey);
            f32 tny = m[1][2] * ez + (m[1][0] * ex + m[1][1] * ey);
            f32 tnz = m[2][2] * ez + (m[2][0] * ex + m[2][1] * ey);

            px = ppc_fmadds(tx, w, px);
            py = ppc_fmadds(ty, w, py);
            pz = ppc_fmadds(tz, w, pz);
            pw = ppc_fmadds(tz_b, w, pw);
            nx = tnx + nx;
            ny = tny + ny;
            nz = tnz + nz;
            entry++;
        } while (--left > 0);
        (void)pw;
        vtx->pos.x = px;
        vtx->pos.y = py;
        vtx->pos.z = pz;
        vtx->nrm.x = nx;
        vtx->nrm.y = ny;
        vtx->nrm.z = nz;
        vtx++;
    } while (--vtx_left != 0);
}

/* Draws all meshes (opaque, then translucent) of the effective model `model`. */
/* @orig main 0x800786B0 */
static void avdisp_draw_skin_meshes(GmaModel* model, GmaSkinHeader* hdr, GmaTexture* textures) {
    GmaMesh* mesh = gma_skin_first_mesh((GmaMesh*)(void*)hdr);
    u8* indices = (u8*)hdr + hdr->index_offset;
    s32 i;

    GXInvalidateVtxCache();
    for (i = 0; i < model->opaque_mesh_count; i++) {
        indices = avdisp_draw_skin_mesh(mesh, textures, hdr, indices, model);
        mesh++;
    }
    for (i = 0; i < model->translucent_mesh_count; i++) {
        indices = avdisp_draw_skin_mesh(mesh, textures, hdr, indices, model);
        mesh++;
    }
}

/* Draws the opaque (`opaque`) or the translucent meshes of the effective model `model`. The translucent meshes
 * start with the index lists of the first mesh (the console does not skip the opaque meshes' lists). */
/* @orig main 0x80078768 */
static void avdisp_draw_skin_meshes_part(GmaModel* model, GmaSkinHeader* hdr, GmaTexture* textures, s32 opaque) {
    GmaMesh* mesh = gma_skin_first_mesh((GmaMesh*)(void*)hdr);
    u8* indices = (u8*)hdr + hdr->index_offset;
    s32 i;

    GXInvalidateVtxCache();
    if (opaque) {
        for (i = 0; i < model->opaque_mesh_count; i++) {
            indices = avdisp_draw_skin_mesh(mesh, textures, hdr, indices, model);
            mesh++;
        }
        return;
    }
    for (i = 0; i < model->opaque_mesh_count; i++) {
        mesh++;
    }
    for (i = 0; i < model->translucent_mesh_count; i++) {
        indices = avdisp_draw_skin_mesh(mesh, textures, hdr, indices, model);
        mesh++;
    }
}

/* Draws `count` words of triangle strip lists (a vertex count n, then n byte offsets of GmaSkinVtx in `vtxs`) in
 * GX_VTXFMT0: position and normal, then the colour and texture coordinates 0-2 the attributes `attrs` have. */
/* @orig main 0x80078884 */
static void avdisp_draw_skin_strips(u32 attrs, const u8* vtxs, const u32* list, s32 count) {
    /* port: the console writes GXBegin and the vertices into the FIFO itself */
    do {
        s32 left = (s32)*list;
        s32 used = left + 1;
        const u32* index = list + 1;

        GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, (u16)left);
        do { /* at least one vertex (as on the console) */
            const GmaSkinVtx* vtx = (const GmaSkinVtx*)(const void*)(vtxs + *index);

            index++;
            GXPosition3f32(vtx->pos.x, vtx->pos.y, vtx->pos.z);
            GXNormal3f32(vtx->nrm.x, vtx->nrm.y, vtx->nrm.z);
            if (attrs & (1u << GX_VA_CLR0)) {
                GXColor4u8(vtx->color.r, vtx->color.g, vtx->color.b, vtx->color.a);
            }
            if (attrs & (1u << GX_VA_TEX0)) {
                GXTexCoord2f32(vtx->tex[0][0], vtx->tex[0][1]);
            }
            if (attrs & (1u << GX_VA_TEX1)) {
                GXTexCoord2f32(vtx->tex[1][0], vtx->tex[1][1]);
            }
            if (attrs & (1u << GX_VA_TEX2)) {
                GXTexCoord2f32(vtx->tex[2][0], vtx->tex[2][1]);
            }
        } while (--left > 0);
        list = index;
        count -= used;
    } while (count > 0);
}

/* avdisp_draw_skin_strips for 16-bit models: 16-bit strip lists and GX_VTXFMT1 vertices (GmaSkinVtx16: 16-bit
 * position, normal and texture coordinates). The console tests GX_VA_CLR1 for the colour here (GX_VA_CLR0 in the
 * float version). */
/* @orig main 0x80078944 */
static void avdisp_draw_skin_strips16(u32 attrs, const u8* vtxs, const u16* list, s32 count) {
    /* port: the console writes GXBegin and the vertices into the FIFO itself (position and normal as three
     * words) */
    do {
        s32 left = *list;
        s32 used = left + 1;
        const u16* index = list + 1;

        GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT1, (u16)left);
        do { /* at least one vertex (as on the console) */
            const GmaSkinVtx16* vtx = (const GmaSkinVtx16*)(const void*)(vtxs + *index);

            index++;
            GXPosition3s16(vtx->pos[0], vtx->pos[1], vtx->pos[2]);
            GXNormal3s16(vtx->nrm[0], vtx->nrm[1], vtx->nrm[2]);
            if (attrs & (1u << GX_VA_CLR1)) {
                GXColor4u8(vtx->color.r, vtx->color.g, vtx->color.b, vtx->color.a);
            }
            if (attrs & (1u << GX_VA_TEX0)) {
                GXTexCoord2s16(vtx->tex[0][0], vtx->tex[0][1]);
            }
            if (attrs & (1u << GX_VA_TEX1)) {
                GXTexCoord2s16(vtx->tex[1][0], vtx->tex[1][1]);
            }
            if (attrs & (1u << GX_VA_TEX2)) {
                GXTexCoord2s16(vtx->tex[2][0], vtx->tex[2][1]);
            }
        } while (--left > 0);
        list = index;
        count -= used;
    } while (count > 0);
}

/* Draws mesh `mesh` of the ordinary model `model`: its display lists (the first with the front faces culled,
 * the second with the back faces culled, unless the mesh is GMA_MESH_DOUBLE_SIDED; the extra pair with their
 * own skin matrices). Returns the next mesh. */
/* @orig main 0x800789D8 */
static GmaMesh* avdisp_draw_mesh(GmaModel* model, GmaMesh* mesh, GmaTexture* textures) {
    s32 cull = s_cull_invert ^ 2;
    u8* dl;
    u8 draw;
    s32 i;

    if (mesh->flags & GMA_MESH_DOUBLE_SIDED) {
        cull = 0;
    }
    if (model->flags & GMA_MODEL_SKIN) {
        avdisp_load_mesh_mtxs(mesh->mtx_ids);
    }
    gxutil_set_vtx_desc_direct(mesh->vtx_attrs);
    dl = gma_mesh_display_lists(mesh);
    if (s_mesh_func != NULL) {
        AvdispMatCallbackArgs args;

        memset(&args, 0, sizeof(args)); /* port: the console leaves the other fields uninitialised */
        args.mesh = mesh;
        args.textures = textures;
        draw = s_mesh_func(&args);
    } else {
        if (!s_skip_material) {
            avdisp_mat_setup(mesh, textures);
        }
        draw = TRUE;
    }
    if (!draw) {
        return gma_mesh_next(mesh);
    }
    __GXSetDirtyState();
    for (i = 0; i < 2; i++) {
        if (mesh->dl_flags & (1 << i)) {
            avdisp_set_cull_hw(cull);
            avdisp_call_display_list(dl, mesh->dl_size[i]);
            dl += mesh->dl_size[i];
        }
        if (cull != 0) {
            cull = s_cull_invert ^ 1;
        }
    }
    if (mesh->dl_flags & GMA_MESH_DL_EXTRA) {
        GmaMeshExtra* extra = (GmaMeshExtra*)(void*)dl;

        avdisp_load_mesh_mtxs(extra->mtx_ids);
        dl = (u8*)(extra + 1);
        for (i = 0; i < 2; i++) {
            if (i == 0) {
                avdisp_set_cull_hw(s_cull_invert ^ 2);
            } else {
                avdisp_set_cull_hw(s_cull_invert ^ 1);
            }
            avdisp_call_display_list(dl, extra->dl_size[i]);
            dl += extra->dl_size[i];
        }
    }
    /* port: the console returns the end of the display lists, where the next mesh header is; natively the
     * display lists are elsewhere (GmaMesh.dl_data) and the headers follow each other */
    return gma_mesh_next(mesh);
}

/* Loads the pool matrices `mtx_ids` (8 entries, 0xFF: none) into the GX matrix slots 1-8. */
/* @orig main 0x80078BC4 */
static void avdisp_load_mesh_mtxs(const u8* mtx_ids) {
    s32 i;

    for (i = 0; i < 8; i++, mtx_ids++) {
        if (*mtx_ids != 0xFF) {
            gxutil_load_pos_nrm_mtx(s_mtx_pool[*mtx_ids], (u32)(i + 1));
        }
    }
}

/* Sets the pool matrices of a skinned model (matrix A * skin matrix n for each of its matrices) and loads its
 * default ones (GmaModel.mtx_ids) into the GX matrix slots 1-8. */
/* @orig main 0x80078C28 */
static void avdisp_load_model_mtxs(GmaModel* model) {
    u32 i;
    s32 j;

    for (i = 0; i < model->mtx_count; i++) {
        mathutil_mtx_mult(g_mtxa, s_mtx_ptrs[i], s_mtx_pool[i]);
    }
    for (j = 0; j < 8; j++) {
        if (model->mtx_ids[j] != 0xFF) {
            gxutil_load_pos_nrm_mtx(s_mtx_pool[model->mtx_ids[j]], (u32)(j + 1));
        }
    }
}

/* Ends a model: GX_PNMTX0 again after a skinned one, the opacity factor back to 1.0, the cull mode set last into
 * the GX state cache, float normals for GX_VTXFMT0. */
/* @orig main 0x80078CDC */
static void avdisp_end_model(s32 skinned) {
    s32 cull;

    if (skinned) {
        GXSetCurrentMtx(GX_PNMTX0);
    }
    cull = s_cur_cull;
    g_avdisp_alpha = 1.0f;
    if (cull != 0) {
        cull ^= 3;
    }
    g_gx_state_cache->cull_mode = (GXCullMode)cull;
    gxutil_set_vtx_attr_fmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
}

/* Loads the GX general mode register with the hardware cull mode `cull`.
 * port: the console writes the BP register (0x61, the genMode value of avdisp_set_cull_hw) into the FIFO itself
 * and takes that value; natively it takes the cull mode and calls GXSetCullMode with the GXCullMode that has
 * that hardware value. */
/* @orig main 0x80078D48 */
static void avdisp_load_gen_mode(s32 cull) {
    GXCullMode mode;

    switch (cull) {
        case 1:
            mode = GX_CULL_BACK;
            break;
        case 2:
            mode = GX_CULL_FRONT;
            break;
        case 3:
            mode = GX_CULL_ALL;
            break;
        default:
            mode = GX_CULL_NONE;
            break;
    }
    GXSetCullMode(mode);
}

/* Sets the hardware cull mode `cull` unless it is set already (bypassing GXSetCullMode and the state cache). */
/* @orig main 0x80078D60 */
static void avdisp_set_cull_hw(s32 cull) {
    if (s_cur_cull != cull) {
        s_cur_cull = cull;
        /* port: the console puts cull << 14 into the reject field of the SDK's genMode copy (__GXData + 0x204)
         * and passes that to avdisp_load_gen_mode */
        avdisp_load_gen_mode(cull);
    }
}

/* ---- port: native models (see the native model data note of avload.h) ----------------------------------- */

/* Rounds size up to a multiple of 32 bytes: each part of a native model block (model entries, texture objects,
 * model head, skin data) starts on a 32-byte boundary. */
static inline u32 avdisp_align32(u32 size) { return (size + 0x1F) & ~0x1Fu; }

/* The bytes of the native GmaModel, GmaTexture array and default matrices (the native GmaModel.mesh_offset). */
static u32 avdisp_native_head_size(u32 tex_count, u32 mtx_count) {
    return avdisp_align32((u32)(sizeof(GmaModel) + tex_count * sizeof(GmaTexture) + mtx_count * sizeof(Mtx)));
}

/* What the effective part of a GCMF model in the file holds besides the meshes. */
typedef struct AvdispSkinSizes {
    u32 entry_count; /* GmaSkinEntry records (read only for GMA_MODEL_DEFORM models) */
    u32 index_bytes; /* the triangle strip index lists of all meshes */
} AvdispSkinSizes;

/* Counts what the effective part of a GCMF model holds besides the meshes: the GmaSkinEntry records and the
 * bytes of all strip index lists. Used by avdisp_native_model_size and avdisp_build_skin. */
static void avdisp_skin_sizes(const u8* gcmf, AvdispSkinSizes* sizes) {
    /* The mesh count: opaque plus translucent meshes. */
    u32 flags = read_be_u32(gcmf + 0x04);
    u32 mesh_count = (u32)read_be_u16(gcmf + 0x1A) + read_be_u16(gcmf + 0x1C);
    const u8* hdr = gcmf + read_be_u32(gcmf + 0x20);
    const u8* mesh = hdr + GMA_SKIN_HEADER_BLOCK_SIZE;
    u32 index_count = 0;
    u32 i;

    sizes->entry_count = 0;
    /* Only GMA_MODEL_DEFORM models have skin entries: byte 0x34 of each skin vertex is its entry count. */
    if (flags & GMA_MODEL_DEFORM) {
        const u8* vtx = hdr + read_be_u32(hdr + 0x08);
        u32 vtx_count = read_be_u32(hdr + 0x00);

        for (i = 0; i < vtx_count; i++, vtx += GMA_SKIN_VTX_FILE_SIZE) {
            u8 count = vtx[0x34];

            sizes->entry_count += count != 0 ? count : 1; /* avdisp_skin_deform reads at least one */
        }
    }
    /* Add up the strip index counts of each mesh's lists 0 and 1 (GMA_MESH_DL0 / GMA_MESH_DL1). */
    for (i = 0; i < mesh_count; i++, mesh += GMA_MESH_FILE_SIZE) {
        if (mesh[0x13] & GMA_MESH_DL0) {
            index_count += read_be_u32(mesh + 0x28);
        }
        if (mesh[0x13] & GMA_MESH_DL1) {
            index_count += read_be_u32(mesh + 0x2C);
        }
    }
    /* Strip indices are u16 for GMA_MODEL_16BIT models, u32 otherwise. */
    sizes->index_bytes = index_count * ((flags & GMA_MODEL_16BIT) ? (u32)sizeof(u16) : (u32)sizeof(u32));
}

/* The native block of an ordinary model holds only the headers (its display lists stay in the file image,
 * avdisp_build_meshes); that of an effective model also copies of the skin data. Reads only what
 * avdisp_build_model leaves unchanged, so it gives the same size before and after the build. */
u32 avdisp_native_model_size(const void* gcmf_data) {
    const u8* gcmf = gcmf_data;
    u32 flags = read_be_u32(gcmf + 0x04);
    u32 mesh_count = (u32)read_be_u16(gcmf + 0x1A) + read_be_u16(gcmf + 0x1C);
    u32 size = avdisp_native_head_size(read_be_u16(gcmf + 0x18), gcmf[0x1E]);

    if (flags & GMA_MODEL_EFFECTIVE) {
        const u8* src = gcmf + read_be_u32(gcmf + 0x20);
        AvdispSkinSizes sizes;

        avdisp_skin_sizes(gcmf, &sizes);
        size += avdisp_align32((u32)(GMA_SKIN_HEADER_BLOCK_SIZE + mesh_count * sizeof(GmaMesh)));
        size += avdisp_align32(sizes.entry_count * (u32)sizeof(GmaSkinEntry));
        size += avdisp_align32(read_be_u32(src + 0x00) * (u32)sizeof(GmaSkinVtx));
        size += avdisp_align32(sizes.index_bytes);
        return size;
    }
    return size + avdisp_align32((u32)(mesh_count * sizeof(GmaMesh)));
}

/* In-place byte order conversion of big-endian 16-bit and 32-bit values. */
static inline void avdisp_swap16(u8* p) {
    u16 value = read_be_u16(p);

    memcpy(p, &value, sizeof(value));
}

/* Converts the big-endian 32-bit value at p to host byte order in place (display list vertices and sizes, skin
 * vertices and strip indices). */
static inline void avdisp_swap32(u8* p) {
    u32 value = read_be_u32(p);

    memcpy(p, &value, sizeof(value));
}

/* The component size and count of attribute `attr` (bit n of a mesh's attributes = GXAttr n) of a display list
 * vertex in vertex format `fmt`: the formats avsystem.c gives GX_VTXFMT0 (floats) and GX_VTXFMT1 (16-bit
 * position, normal and texture coordinates 0-2); `nbt`: normals with binormal and tangent (9 components, the
 * GX_VA_NBT format the bump layers of avdisp_mat.c select). Returns FALSE for an attribute that is not vertex
 * data. */
static s32 avdisp_dl_attr(u32 attr, u32 fmt, s32 nbt, u32* comp_size, u32* comp_count) {
    u32 wide = fmt == GX_VTXFMT0 ? 4 : 2;

    if (attr <= GX_VA_TEX7MTXIDX) {
        *comp_size = 1;
        *comp_count = 1;
    } else if (attr == GX_VA_POS) {
        *comp_size = wide;
        *comp_count = 3;
    } else if (attr == GX_VA_NRM) {
        *comp_size = wide;
        *comp_count = nbt ? 9 : 3;
    } else if (attr == GX_VA_CLR0 || attr == GX_VA_CLR1) {
        *comp_size = 1; /* GX_RGBA8: a byte stream */
        *comp_count = 4;
    } else if (attr >= GX_VA_TEX0 && attr <= GX_VA_TEX2) {
        *comp_size = wide;
        *comp_count = 2;
    } else if (attr >= GX_VA_TEX3 && attr <= GX_VA_TEX7) {
        *comp_size = 4;
        *comp_count = 2;
    } else {
        return FALSE;
    }
    return TRUE;
}

/* The bytes of a display list vertex with the attributes `attrs` in vertex format `fmt` (0 for a format the
 * models do not use). */
static u32 avdisp_dl_vtx_size(u32 attrs, u32 fmt, s32 nbt) {
    u32 size = 0;
    u32 attr;

    if (fmt != GX_VTXFMT0 && fmt != GX_VTXFMT1) {
        return 0;
    }
    for (attr = 0; attr <= GX_VA_TEX7; attr++) {
        u32 comp_size;
        u32 comp_count;

        if ((attrs & (1u << attr)) && avdisp_dl_attr(attr, fmt, nbt, &comp_size, &comp_count)) {
            size += comp_size * comp_count;
        }
    }
    return size;
}

/* Converts a display list vertex to host byte order. */
static void avdisp_dl_vtx_to_host(u8* vtx, u32 attrs, u32 fmt, s32 nbt) {
    u32 attr;

    for (attr = 0; attr <= GX_VA_TEX7; attr++) {
        u32 comp_size;
        u32 comp_count;
        u32 k;

        if (!(attrs & (1u << attr)) || !avdisp_dl_attr(attr, fmt, nbt, &comp_size, &comp_count)) {
            continue;
        }
        for (k = 0; k < comp_count; k++, vtx += comp_size) {
            if (comp_size == 4) {
                avdisp_swap32(vtx);
            } else if (comp_size == 2) {
                avdisp_swap16(vtx);
            }
        }
    }
}

/* Walks a display list of a mesh (still in the file's byte order) and with `convert` converts it to host byte
 * order. TRUE if it consists of draw commands (whose vertices have the attributes `attrs`) and NOP padding that
 * end exactly at its end. */
static s32 avdisp_dl_walk(u8* dl, u32 size, u32 attrs, s32 nbt, s32 convert) {
    u32 pos = 0;

    if (attrs & (1u << GX_VA_NBT)) { /* the NBT normal takes the place of the normal */
        attrs = (attrs & ~(1u << GX_VA_NBT)) | (1u << GX_VA_NRM);
        nbt = TRUE;
    }
    while (pos < size) {
        u8 op = dl[pos];
        u32 fmt;
        u32 vtx_size;
        u32 count;
        u32 k;

        if (op == 0x00) { /* GX_NOP */
            pos++;
            continue;
        }
        if ((op & 0xC0) != 0x80 || size - pos < 3) { /* only draw commands (0x80-0xBF) */
            return FALSE;
        }
        fmt = op & 7;
        vtx_size = avdisp_dl_vtx_size(attrs, fmt, nbt);
        count = read_be_u16(dl + pos + 1);
        if (vtx_size == 0 || (size - pos - 3) / vtx_size < count) {
            return FALSE;
        }
        if (convert) {
            u16 host_count = (u16)count;

            memcpy(dl + pos + 1, &host_count, sizeof(host_count));
            for (k = 0; k < count; k++) {
                avdisp_dl_vtx_to_host(dl + pos + 3 + k * vtx_size, attrs, fmt, nbt);
            }
        }
        pos += 3 + count * vtx_size;
    }
    return TRUE;
}

/* Converts a display list of a mesh in the file image to host byte order in place. The normals are
 * binormal/tangent ones when a texture layer of the mesh is a bump map (`nbt_guess`); the other choice is tried
 * when the list does not parse with that one. */
static void avdisp_convert_display_list(u8* dl, u32 size, u32 attrs, s32 nbt_guess) {
    if (avdisp_dl_walk(dl, size, attrs, nbt_guess, FALSE)) {
        avdisp_dl_walk(dl, size, attrs, nbt_guess, TRUE);
    } else if (avdisp_dl_walk(dl, size, attrs, !nbt_guess, FALSE)) {
        avdisp_dl_walk(dl, size, attrs, !nbt_guess, TRUE);
    } else {
        OSReport("avdisp: display list of %u bytes (attributes %08X) not converted\n", size, attrs);
    }
}

/* TRUE if mesh `mesh` (converted) of the GCMF model `gcmf` has a bump map layer (so that the material set-up
 * switches GX_VTXFMT0 to NBT normals for it, avdisp_mat.c). */
static s32 avdisp_mesh_has_bump(const u8* gcmf, const GmaMesh* mesh) {
    u32 tex_count = read_be_u16(gcmf + 0x18);
    u32 layers = mesh->tex_count < 3 ? mesh->tex_count : 3;
    u32 k;

    if (mesh->flags & GMA_MESH_COLOR_ONLY) {
        return FALSE;
    }
    for (k = 0; k < layers; k++) {
        if (mesh->tex_index[k] < tex_count) {
            u32 flags = read_be_u32(gcmf + GMA_MODEL_FILE_SIZE + mesh->tex_index[k] * GMA_TEXTURE_FILE_SIZE);

            if ((flags & GMA_TEX_BUMP) && !(flags & GMA_TEX_ALPHA_ONLY)) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* A mesh header from the file (display list caches cleared). */
static void avdisp_mesh_from_file(GmaMesh* mesh, const u8* src) {
    s32 i;

    mesh->flags = read_be_u32(src + 0x00);
    memcpy(&mesh->mat_color, src + 0x04, sizeof(GXColor));
    memcpy(&mesh->amb_color, src + 0x08, sizeof(GXColor));
    memcpy(&mesh->spec_color, src + 0x0C, sizeof(GXColor));
    mesh->unused_10 = src[0x10];
    mesh->alpha = src[0x11];
    mesh->tex_count = src[0x12];
    mesh->dl_flags = src[0x13];
    mesh->unused_14 = src[0x14];
    mesh->user_tag = src[0x15];
    for (i = 0; i < 3; i++) {
        mesh->tex_index[i] = read_be_u16(src + 0x16 + i * 2);
    }
    mesh->vtx_attrs = read_be_u32(src + 0x1C);
    memcpy(mesh->mtx_ids, src + 0x20, sizeof(mesh->mtx_ids));
    mesh->dl_size[0] = read_be_u32(src + 0x28);
    mesh->dl_size[1] = read_be_u32(src + 0x2C);
    mesh->center.x = read_be_f32(src + 0x30);
    mesh->center.y = read_be_f32(src + 0x34);
    mesh->center.z = read_be_f32(src + 0x38);
    mesh->refraction = read_be_f32(src + 0x3C);
    mesh->blend = read_be_u32(src + 0x40);
    memcpy(mesh->unused_44, src + 0x44, sizeof(mesh->unused_44));
    mesh->dl_cache[0] = NULL;
    mesh->dl_cache[1] = NULL;
    mesh->dl_cache_size[0] = read_be_u32(src + 0x50);
    mesh->dl_cache_size[1] = read_be_u32(src + 0x54);
    mesh->dl_data = NULL;
    memcpy(mesh->unused_58, src + 0x58, sizeof(mesh->unused_58));
}

/* The GmaMeshExtra block is used where it is in the file image (only its two sizes are words). */
_Static_assert(offsetof(GmaMeshExtra, dl_size) == 0x08, "GmaMeshExtra.dl_size");

/* The mesh headers of an ordinary model (one after the other at `mesh`). Their display lists and GmaMeshExtra
 * blocks stay in the file image after the mesh records (`src`), converted to host byte order in place, and
 * GmaMesh.dl_data points at them: the native block then needs only the headers (on the console the whole model
 * is the file image). */
static void avdisp_build_meshes(const u8* gcmf, u8* src, GmaMesh* mesh, u32 mesh_count) {
    u32 i;
    s32 k;

    for (i = 0; i < mesh_count; i++, mesh++) {
        s32 nbt;

        avdisp_mesh_from_file(mesh, src);
        nbt = avdisp_mesh_has_bump(gcmf, mesh);
        src += GMA_MESH_FILE_SIZE;
        mesh->dl_data = src;
        for (k = 0; k < 2; k++) {
            if (mesh->dl_flags & (1 << k)) {
                avdisp_convert_display_list(src, mesh->dl_size[k], mesh->vtx_attrs, nbt);
                src += mesh->dl_size[k];
            }
        }
        if (mesh->dl_flags & GMA_MESH_DL_EXTRA) {
            GmaMeshExtra* extra = (GmaMeshExtra*)(void*)src;

            for (k = 0; k < 2; k++) {
                avdisp_swap32((u8*)(void*)&extra->dl_size[k]);
            }
            src = (u8*)(extra + 1);
            for (k = 0; k < 2; k++) {
                avdisp_convert_display_list(src, extra->dl_size[k], mesh->vtx_attrs, nbt);
                src += extra->dl_size[k];
            }
        }
    }
}

/* The mesh area of an effective model: the skin header, the meshes, then the weight entries, the vertices and
 * the strip index lists (each 32-byte aligned; the header's offsets are the native ones). The data the file's
 * skin header word 0x10 points at is not used by main.dol and not copied. */
static void avdisp_build_skin(const u8* gcmf, const u8* src_hdr, u8* dst, u32 mesh_count) {
    GmaSkinHeader* hdr = (GmaSkinHeader*)(void*)dst;
    GmaMesh* mesh = gma_skin_first_mesh((GmaMesh*)(void*)hdr);
    u32 flags = read_be_u32(gcmf + 0x04);
    AvdispSkinSizes sizes;
    const u8* src;
    u32 offset;
    u32 i;

    avdisp_skin_sizes(gcmf, &sizes);
    hdr->vtx_count = read_be_u32(src_hdr + 0x00);
    hdr->unused_10 = read_be_u32(src_hdr + 0x10);
    memcpy(hdr->unused_14, src_hdr + 0x14, sizeof(hdr->unused_14));
    hdr->model_flags = read_be_u32(src_hdr + 0x1C);
    src = src_hdr + GMA_SKIN_HEADER_BLOCK_SIZE;
    for (i = 0; i < mesh_count; i++, src += GMA_MESH_FILE_SIZE) {
        avdisp_mesh_from_file(&mesh[i], src);
    }
    offset = avdisp_align32((u32)(GMA_SKIN_HEADER_BLOCK_SIZE + mesh_count * sizeof(GmaMesh)));

    hdr->entry_offset = offset;
    src = src_hdr + read_be_u32(src_hdr + 0x04);
    for (i = 0; i < sizes.entry_count; i++, src += GMA_SKIN_ENTRY_FILE_SIZE) {
        GmaSkinEntry* entry = (GmaSkinEntry*)(void*)(dst + offset) + i;

        entry->pos.x = read_be_f32(src + 0x00);
        entry->pos.y = read_be_f32(src + 0x04);
        entry->pos.z = read_be_f32(src + 0x08);
        entry->nrm.x = read_be_f32(src + 0x0C);
        entry->nrm.y = read_be_f32(src + 0x10);
        entry->nrm.z = read_be_f32(src + 0x14);
        entry->bone = read_be_u16(src + 0x18);
        entry->unused_1A = read_be_u16(src + 0x1A);
        entry->weight = read_be_f32(src + 0x1C);
    }
    offset += avdisp_align32(sizes.entry_count * (u32)sizeof(GmaSkinEntry));

    hdr->vtx_offset = offset;
    src = src_hdr + read_be_u32(src_hdr + 0x08);
    memcpy(dst + offset, src, hdr->vtx_count * GMA_SKIN_VTX_FILE_SIZE);
    for (i = 0; i < hdr->vtx_count; i++) {
        u8* vtx = dst + offset + i * GMA_SKIN_VTX_FILE_SIZE;
        u32 k;

        if (flags & GMA_MODEL_16BIT) { /* GmaSkinVtx16: position, normal, texture coordinates 0-2 */
            for (k = 0; k < 0x18; k += 2) {
                avdisp_swap16(vtx + k);
            }
        } else { /* GmaSkinVtx: position, normal, texture coordinates 0-2 */
            for (k = 0; k < 0x30; k += 4) {
                avdisp_swap32(vtx + k);
            }
        }
    }
    offset += avdisp_align32(hdr->vtx_count * (u32)sizeof(GmaSkinVtx));

    hdr->index_offset = offset;
    src = src_hdr + read_be_u32(src_hdr + 0x0C);
    memcpy(dst + offset, src, sizes.index_bytes);
    for (i = 0; i < sizes.index_bytes; i += (flags & GMA_MODEL_16BIT) ? 2 : 4) {
        if (flags & GMA_MODEL_16BIT) {
            avdisp_swap16(dst + offset + i);
        } else {
            avdisp_swap32(dst + offset + i);
        }
    }
}

/* Builds the native GmaModel in `block` from the GCMF model at gcmf_data (the big-endian file image) and returns
 * it. Called by avdisp_init_gma for each model of a GMA file (a model shared by entries only once) and by
 * avload_load_model. */
GmaModel* avdisp_build_model(void* gcmf_data, void* block) {
    u8* gcmf = gcmf_data;
    GmaModel* model = block;
    u32 mesh_count = (u32)read_be_u16(gcmf + 0x1A) + read_be_u16(gcmf + 0x1C);
    GmaTexture* tex;
    Mtx* mtx;
    const u8* src;
    u32 i;
    s32 r;
    s32 c;

    /* Copy the GCMF header fields into the native model. */
    model->tag = read_be_u32(gcmf + 0x00);
    model->flags = read_be_u32(gcmf + 0x04);
    model->center.x = read_be_f32(gcmf + 0x08);
    model->center.y = read_be_f32(gcmf + 0x0C);
    model->center.z = read_be_f32(gcmf + 0x10);
    model->radius = read_be_f32(gcmf + 0x14);
    model->tex_count = read_be_u16(gcmf + 0x18);
    model->opaque_mesh_count = read_be_u16(gcmf + 0x1A);
    model->translucent_mesh_count = read_be_u16(gcmf + 0x1C);
    model->mtx_count = gcmf[0x1E];
    model->unused_1F = gcmf[0x1F];
    model->mesh_offset = avdisp_native_head_size(model->tex_count, model->mtx_count);
    model->tex_objs = NULL;
    memcpy(model->mtx_ids, gcmf + 0x28, sizeof(model->mtx_ids));
    model->dl_buf = NULL;
    model->dl_buf_size = read_be_u32(gcmf + 0x34);
    memcpy(model->unused_38, gcmf + 0x38, sizeof(model->unused_38));

    /* Read the texture descriptors that follow the header. */
    tex = gma_model_textures(model);
    src = gcmf + GMA_MODEL_FILE_SIZE;
    for (i = 0; i < model->tex_count; i++, tex++, src += GMA_TEXTURE_FILE_SIZE) {
        tex->flags = read_be_u32(src + 0x00);
        tex->tpl_index = read_be_u16(src + 0x04);
        tex->lod_bias = (s8)src[0x06];
        tex->max_aniso = src[0x07];
        tex->tex_obj = NULL;
        tex->env_level = src[0x0C];
        memcpy(tex->user_data, src + 0x0D, sizeof(tex->user_data));
        tex->tev_modes = read_be_u32(src + 0x10);
        tex->image = NULL;
        memcpy(tex->unused_18, src + 0x18, sizeof(tex->unused_18));
    }
    /* Read the default matrices after the texture descriptors. */
    mtx = gma_model_mtxs(model);
    for (i = 0; i < model->mtx_count; i++, mtx++, src += GMA_MTX_FILE_SIZE) {
        for (r = 0; r < 3; r++) {
            for (c = 0; c < 4; c++) {
                (*mtx)[r][c] = read_be_f32(src + (r * 4 + c) * 4);
            }
        }
    }

    /* The mesh area: effective models get a copy of the skin data (avdisp_build_skin), the others convert their
     * mesh records and display lists in place (avdisp_build_meshes). */
    src = gcmf + read_be_u32(gcmf + 0x20);
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        avdisp_build_skin(gcmf, src, (u8*)model + model->mesh_offset, mesh_count);
    } else {
        avdisp_build_meshes(gcmf, gcmf + read_be_u32(gcmf + 0x20), gma_model_first_mesh(model), mesh_count);
    }
    return model;
}

/* port: the entry before entry `index` of the GMA model table `entries` (file layout) whose model is at
 * `offset` as well, or -1. On the console such entries share the model (the set-up turns the offsets into
 * pointers); natively the model is built once (avdisp_build_model converts its display lists in place, a second
 * build would convert them back) and shared too. The game's GMA files have no such entries. */
static s32 avdisp_find_shared_model(const u8* entries, u32 index, u32 offset) {
    u32 i;

    for (i = 0; i < index; i++) {
        if (read_be_u32(entries + i * GMA_MODEL_ENTRY_FILE_SIZE) == offset) {
            return (s32)i;
        }
    }
    return -1;
}

/* ---- end of the port functions --------------------------------------------------------------------- */

/* Sets up a loaded GMA file `data` in `gma`: its model table and models, the texture objects of all models
 * (textures from `tpl`; NULL: only the deferred textures of models that have no others, see avdisp_init_model).
 * port: the console relocates the file image in place (the model table and the models are the file records)
 * and allocates the texture objects of all models in one block (Gma.tex_obj_block, tex_total * 0x20 bytes) only with a
 * TPL. Natively the native model table, the native model headers (avdisp_build_model) and the texture objects
 * of all models are built in one block that is always Gma.tex_obj_block, so that avload_free_gma frees all of it. The
 * file image stays allocated as on the console: the model names point into it, and so do the native meshes of
 * the ordinary models (their display lists are converted in place, as the console changes the image in place
 * too; like the console's, the set-up must run only once per image). Memory: the block is about 5% of the
 * file for the game's GMA files, but about as large as the file for the effective models (copied whole), see
 * avload.h. */
/* @orig main 0x80078DA8 */
void avdisp_init_gma(Gma* gma, void* data, Tpl* tpl) {
    u8* file = data;
    const u8* entries = file + 8;
    u32 tex_total = 0;
    u32 block_size;
    u8* block;
    u8* model_block;
    GXTexObj* tex_objs;
    u32 i;

    gma->model_count = read_be_u32(file + 0x00);
    gma->model_data = file + read_be_u32(file + 0x04);
    gma->models = NULL;
    gma->names = (char*)data + 8 + gma->model_count * GMA_MODEL_ENTRY_FILE_SIZE;
    gma->flags = 0;
    gma->tex_obj_block = NULL;

    /* port: the sizes of the native block (model table, texture objects, model headers) */
    block_size = avdisp_align32((u32)(gma->model_count * sizeof(GmaModelEntry)));
    for (i = 0; i < gma->model_count; i++) {
        u32 offset = read_be_u32(entries + i * GMA_MODEL_ENTRY_FILE_SIZE);

        if (offset != 0xFFFFFFFF) {
            const u8* gcmf = (const u8*)gma->model_data + offset;

            tex_total += read_be_u16(gcmf + 0x18);
            if (avdisp_find_shared_model(entries, i, offset) < 0) {
                block_size += avdisp_native_model_size(gcmf);
            }
        }
    }
    block_size += avdisp_align32((u32)(tex_total * sizeof(GXTexObj)));
    if (block_size == 0) {
        return;
    }
    block = avload_alloc(block_size);
    if (block == NULL) {
        GAME_PANIC_AT("avdisp.c", 1319, "not enough memory for the native models.");
    }
    gma->tex_obj_block = block;
    gma->models = (GmaModelEntry*)(void*)block;
    tex_objs = (GXTexObj*)(void*)(block + avdisp_align32((u32)(gma->model_count * sizeof(GmaModelEntry))));
    model_block = (u8*)tex_objs + avdisp_align32((u32)(tex_total * sizeof(GXTexObj)));

    for (i = 0; i < gma->model_count; i++) {
        GmaModelEntry* entry = &gma->models[i];
        const u8* file_entry = entries + i * GMA_MODEL_ENTRY_FILE_SIZE;
        u32 offset = read_be_u32(file_entry);

        if (offset == 0xFFFFFFFF) {
            entry->model = NULL;
            entry->name = s_invalid_model_name;
        } else {
            s32 shared = avdisp_find_shared_model(entries, i, offset);

            if (shared >= 0) {
                entry->model = gma->models[shared].model;
            } else {
                u8* gcmf = (u8*)gma->model_data + offset;
                u32 model_size = avdisp_native_model_size(gcmf);

                entry->model = avdisp_build_model(gcmf, model_block);
                model_block += model_size;
            }
            entry->name = gma->names + read_be_u32(file_entry + 4);
        }
    }

    /* port: the console has a texture object block only with a TPL (without one, avdisp_init_model allocates
     * the texture objects of a model whose textures are all deferred, and avload_free_gma frees them only
     * while Gma.tex_obj_block is NULL); natively the texture objects always come from the block */
    if (tex_total == 0) {
        tex_objs = NULL;
    }
    for (i = 0; i < gma->model_count; i++) {
        GmaModelEntry* entry = &gma->models[i];

        if (entry->model != NULL) {
            avdisp_init_model(entry->model, tpl, tex_objs, entry->name);
            if (tex_total != 0) {
                tex_objs += entry->model->tex_count;
            }
        }
    }
}

/* Sets up the textures of a model: its texture objects (from `tex_objs`, or allocated when that is NULL) set up
 * from `tpl`, and the mesh flags derived from the vertex attributes and textures (GMA_MESH_VTX_COLORS,
 * GMA_MESH_COLOR_ONLY). Without a TPL a model whose textures are not all deferred loses its textures (texture
 * count 0, meshes colour-only). Returns the texture objects after the model's. */
/* @orig main 0x80078F0C */
GXTexObj* avdisp_init_model(GmaModel* model, Tpl* tpl, GXTexObj* tex_objs, const char* name) {
    GmaTexture* tex = gma_model_textures(model);
    s32 no_textures = FALSE;
    GmaMesh* mesh;
    s32 i;

    /* port: only native models (avdisp_build_model): avdisp_init_gma and avload_load_model build them; this
     * guard stops on a file image passed by mistake (the console has no such check) */
    if (!gma_model_is_native(model)) {
        OSReport("Error <%s>\n", name);
        GAME_PANIC_AT("avdisp.c", 1383, "model is not a native model (avdisp_build_model).");
        return tex_objs;
    }
    if (tpl == NULL) {
        s32 deferred = 0;
        GmaTexture* t = tex;

        for (i = model->tex_count; i > 0; i--, t++) {
            if (t->flags & GMA_TEX_DEFERRED) {
                deferred++;
            }
        }
        if (deferred != model->tex_count) {
            no_textures = TRUE;
            model->tex_count = 0;
        }
    }
    if (model->tex_count != 0) {
        if (tex_objs != NULL) {
            model->tex_objs = tex_objs;
            tex_objs += model->tex_count;
        } else {
            model->tex_objs = avload_alloc((u32)(model->tex_count * sizeof(GXTexObj)));
        }
        if (model->tex_objs == NULL) {
            OSReport("Error <%s>\n", name);
            GAME_PANIC_AT("avdisp.c", 2411, "not enough texobj memory.");
        }
    } else {
        model->tex_objs = NULL;
    }
    for (i = 0; i < model->tex_count; i++, tex++) {
        tex->tex_obj = &model->tex_objs[i];
        avload_init_gma_texture(tex, tpl);
        if (!(tex->flags & GMA_TEX_DEFERRED) && tex->tex_obj == NULL) {
            OSReport("Warning: texture init : model <%s> use texno <%d> in tpl invalid.\n", name, tex->tpl_index);
        }
    }
    mesh = gma_model_first_mesh(model);
    if (model->flags & GMA_MODEL_EFFECTIVE) {
        ((GmaSkinHeader*)(void*)mesh)->model_flags = model->flags;
        mesh = gma_skin_first_mesh(mesh);
    }
    for (i = 0; i < model->opaque_mesh_count + model->translucent_mesh_count; i++) {
        if (no_textures) {
            mesh->tex_count = 0;
        }
        if (model->flags & GMA_MODEL_EFFECTIVE) {
            GmaMesh* cur = mesh;

            mesh++;
            if (cur->vtx_attrs & (1u << GX_VA_CLR0)) {
                cur->flags |= GMA_MESH_VTX_COLORS;
            }
            if (cur->tex_count == 0) {
                cur->flags |= GMA_MESH_COLOR_ONLY;
            }
        } else {
            if (mesh->vtx_attrs & (1u << GX_VA_CLR0)) {
                mesh->flags |= GMA_MESH_VTX_COLORS;
            }
            if (mesh->tex_count == 0) {
                mesh->flags |= GMA_MESH_COLOR_ONLY;
            }
            mesh = gma_mesh_next(mesh);
        }
    }
    return tex_objs;
}
