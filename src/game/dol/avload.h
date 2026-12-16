/* avload.h - avload.c of main.dol (0x80070D60-0x80071D30): the AV library's model (GMA, GCMF) and
 * texture (TPL) file loading, the texture object set-up of the models' textures and the loaders'
 * memory and file access functions.
 *
 * The GMA layout below follows the GMA/GCMF file format; the bytes of the file records that the game
 * never uses are named unused_<offset>. Users: avdisp.c draws the models, avdisp_mat.c sets up their
 * materials, and main.rel's mdlload.c, face.c and cloth.c load model and texture files with these
 * functions.
 *
 * port: native model data. On the console the loaders read a GMA file into one block (the Gma header in
 * front, then the file image) and the GMA set-up (avdisp_init_gma, main.dol 0x80078DA8, and avdisp_init_model,
 * 0x80078F0C, per model) relocates the image in place: model offsets become pointers, flags are written into
 * the GCMF headers, and the display code then draws the meshes and display lists straight from the image. The
 * loaders here hand the set-up the file image exactly as read from the disc (big-endian, 32-byte aligned), but
 * natively the image is never used as structures: GmaModelEntry, GmaModel and GmaTexture hold pointers (and the
 * native GXTexObj is a larger opaque object), so their native sizes (0x10, 0x50, 0x28 and 0x40 with 64-bit
 * pointers; GmaMesh 0x70) differ from the file records / console structures (GMA_MODEL_ENTRY_FILE_SIZE,
 * GMA_MODEL_FILE_SIZE, GMA_TEXTURE_FILE_SIZE, 0x20); the offset comments of the structures below are the
 * console (file) offsets.
 * avdisp.c parses the image (read_be_*) and builds the native structures (avdisp_init_gma, avdisp_build_model):
 * the native model table, the native models and the texture objects of all models of a GMA are ONE block that
 * is always Gma.tex_obj_block (so avload_free_gma frees it with the console's code); per model: GmaModel (tag =
 * GMA_MODEL_TAG in host byte order, gma_model_is_native), its GmaTexture array (gma_model_textures, stride
 * sizeof(GmaTexture)), default matrices (gma_model_mtxs), then at GmaModel.mesh_offset (the native offset) the mesh
 * area: for ordinary models the GmaMesh headers one after the other (gma_mesh_next), each pointing at its display
 * lists (and GmaMeshExtra block) where they are in the file image (GmaMesh.dl_data, gma_mesh_display_lists),
 * which the set-up converts to host byte order in place (as gx.h requires; the console changes the image in place
 * too); for effective models the GmaSkinHeader block, the GmaMesh array and copies of the weight entries /
 * vertices / strip index lists at the header's (native) offsets. All in host byte order; the model names point
 * into the file image as well, so the image stays allocated as long as the models. A single model file
 * (avload_load_model) becomes one block: the native model followed by the file image.
 * Memory: the console needs the file image plus 0x20 bytes per texture object; natively the image plus the
 * native block, about 5% more for the game's GMA files (headers with pointers, 0x40-byte GXTexObj), but
 * about twice as much for the models with a GmaSkinHeader (their vertex data is copied: the u32 offsets of
 * the header cannot reach the image), i.e. the chara/ GMAs. A heap of a fixed console size that holds them
 * could need more room natively.
 *
 * TPL files stay as they are on the disc: the texture images are used in their GX format (gx.h) and
 * the descriptors are read with the tpl_desc_* accessors (big-endian).
 * Disc data as native structures: docs/ARCHITECTURE.md "Memory and pointers". */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_DOL_AVLOAD_H
#define FZGX_DOL_AVLOAD_H
#define UNIT_main_avload

#include "game.h"

/* Sizes of the records in a GMA file, which are also the sizes of the console structures (the console
 * uses the file image in place): the strides the native GMA set-up parses the image with. The native
 * structures are larger (pointer fields): never overlay them on the file image (see the port note above). */
#define GMA_MODEL_ENTRY_FILE_SIZE 0x8u /* GmaModelEntry: model offset (-1: none), name offset */
#define GMA_MODEL_FILE_SIZE 0x40u      /* GmaModel (the GCMF header); its GmaTexture records follow it */
#define GMA_TEXTURE_FILE_SIZE 0x20u    /* GmaTexture */
#define GMA_MTX_FILE_SIZE 0x30u        /* a default matrix of a model (Mtx, after the GmaTexture records) */
#define GMA_MESH_FILE_SIZE 0x60u       /* GmaMesh (followed by its display lists) */
#define GMA_MESH_EXTRA_FILE_SIZE 0x20u /* GmaMeshExtra (the native one has the same size) */
#define GMA_SKIN_ENTRY_FILE_SIZE 0x20u /* GmaSkinEntry (the same natively) */
#define GMA_SKIN_VTX_FILE_SIZE 0x40u   /* GmaSkinVtx / GmaSkinVtx16 (the same natively) */

/* The "GCMF" tag at the start of a model: big-endian in the file; the native GMA set-up stores it in
 * GmaModel.tag in host byte order (gma_model_is_native). */
#define GMA_MODEL_TAG 0x47434D46u

/* One model of a GMA file (its GCMF header) as kept in memory after loading; the texture descriptors
 * (gma_model_textures) and the meshes of the model (gma_model_first_mesh) follow the header. */
typedef struct GmaModel {
    /* 0x00 */ u32 tag;    /* "GCMF" (GMA_MODEL_TAG; host byte order in the native structure) */
    /* 0x04 */ u32 flags;  /* attribute flags (GMA_MODEL_*) */
    /* 0x08 */ Vec center; /* centre of the bounding sphere */
    /* 0x14 */ f32 radius; /* radius of the bounding sphere */
    /* 0x18 */ u16 tex_count;              /* number of textures (GmaTexture records after the header) */
    /* 0x1A */ u16 opaque_mesh_count;      /* number of opaque meshes (drawn first) */
    /* 0x1C */ u16 translucent_mesh_count; /* number of translucent meshes (after the opaque ones) */
    /* 0x1E */ u8 mtx_count;               /* number of default matrices (gma_model_mtxs) */
    /* 0x1F */ u8 unused_1F;               /* not used by the game; avdisp.c's GMA loader copies it */
    /* 0x20 */ u32 mesh_offset;            /* size of the header with the texture descriptors, i.e. the offset of the
                                              meshes (natively: of the native header, GmaTexture array and matrices) */
    /* 0x24 */ GXTexObj* tex_objs; /* the model's textures (texture object array, set at load) */
    /* 0x28 */ u8 mtx_ids[8];      /* GMA_MODEL_SKIN: the pool matrix loaded into GX matrix slot 1-8 (0xFF: none)
                                      when the model is drawn (avdisp.c) */
    /* 0x30 */ u8* dl_buf;         /* GMA_MODEL_DL_RECORD: where the next recorded display list goes (set by the
                                      game, advanced by avdisp.c) */
    /* 0x34 */ u32 dl_buf_size;    /* bytes recorded there so far */
    /* 0x38 */ u8 unused_38[8];    /* not used by the game; avdisp.c's GMA loader copies it */
} GmaModel; /* size = 0x40 on the console (GMA_MODEL_FILE_SIZE); larger natively (pointers) */

/* GmaModel.flags (attribute flags; GMA_MODEL_EFFECTIVE further down) */
#define GMA_MODEL_16BIT 0x1u  /* 16-bit vertex data (GX_VTXFMT1 display lists, GmaSkinVtx16, 16-bit strip lists) */
#define GMA_MODEL_SKIN 0x4u   /* the meshes use the skin matrices (avdisp.c loads them into GX matrix slots 1-8) */
#define GMA_MODEL_DEFORM 0x8u /* effective model whose vertices avdisp.c computes from weighted bones */
/* effective model whose vertices are used as they are (no weighted bones; main.rel cloth.c moves them) */
#define GMA_MODEL_VTX 0x10u
/* effective models: the next draw records the strips into display lists at GmaModel.dl_buf (cleared by it) */
#define GMA_MODEL_DL_RECORD 0x20u
/* effective models: the next draw calls the recorded display lists instead (cleared by it) */
#define GMA_MODEL_DL_PLAYBACK 0x40u

/* port: TRUE if `model` is a native GmaModel built by the GMA set-up. A model still in the file layout
 * (relocated in place as on the console) has the tag in big-endian byte order, which reads differently
 * on the little-endian hosts the port runs on. */
static inline BOOL gma_model_is_native(const GmaModel* model) { return model->tag == GMA_MODEL_TAG; }

/* GmaTexture.flags */
#define GMA_TEX_WRAP_S_SHIFT 2  /* 2 bits: 1 GX_REPEAT, 2 GX_MIRROR, otherwise GX_CLAMP */
#define GMA_TEX_WRAP_T_SHIFT 4  /* 2 bits, the same for T */
#define GMA_TEX_EDGE_LOD 0x40u  /* edge LOD (GXInitTexObjLOD do_edge_lod) */
#define GMA_TEX_MAX_LOD_SHIFT 7 /* 4 bits: highest mipmap level to use (15: as many as the image has) */
#define GMA_TEX_NEAREST 0x800u  /* point sampling (otherwise bilinear) */
/* The texture is not taken from the model's TPL at load: avload_gma_bind_textures binds it later
 * (e.g. the machines' colour variants). */
#define GMA_TEX_DEFERRED 0x200000u
/* The texture flags the material set-up of avdisp_mat.c (main.dol 0x80076CD4) reads. A texture
 * with none of the GMA_TEX_TEV_SPECIAL flags is an ordinary texture layer (GmaTexture.tev_modes). */
#define GMA_TEX_ENV_MAP 0x1u         /* environment (reflection) map stage */
#define GMA_TEX_BUMP 0x2u            /* emboss bump map (two stages, GX_TG_BUMP0) */
#define GMA_TEX_ALPHA_ONLY 0x2000u   /* only the alpha of the layer: one texture channel (GMA_TEX_ALPHA_CHAN) */
#define GMA_TEX_SPECULAR 0x8000u     /* specular highlight stage (without ENV_MAP / BUMP / ALPHA_ONLY) */
#define GMA_TEX_ALWAYS_LOAD 0x10000u /* load the texture object for every mesh (not only when it changes) */
#define GMA_TEX_TEX_MTX 0x20000u     /* the coordinates go through a texture matrix (GmaTexture.tev_modes) */
#define GMA_TEX_ALPHA_CHAN_SHIFT 18  /* 2 bits: GMA_TEX_ALPHA_ONLY channel: 0 red, 1 green, 2 blue, 3 alpha */
#define GMA_TEX_ALPHA_CHAN_MASK 0xC0000u
#define GMA_TEX_ENV_LEVEL 0x100000u    /* GMA_TEX_ENV_MAP strength from GmaTexture.env_level (else 0x80) */
#define GMA_TEX_ENV_MODULATE 0x400000u /* GMA_TEX_ENV_MAP multiplies the colour instead of adding to it */
#define GMA_TEX_TEV_SPECIAL                                                                            \
    (GMA_TEX_ENV_MODULATE | GMA_TEX_ENV_LEVEL | GMA_TEX_SPECULAR | GMA_TEX_ALPHA_ONLY | GMA_TEX_BUMP | \
     GMA_TEX_ENV_MAP) /* 0x50A003 */

/* GmaTexture.tev_modes: how an ordinary texture layer combines with the colour so far */
#define GMA_TEX_COLOR_MODE_MASK 0xFu /* 0 multiply, 1 add, 2 subtract, 3 ignore the texture, 4 decal */
#define GMA_TEX_ALPHA_MODE_SHIFT 4   /* 4 bits: 0 multiply, 1 add, 2 subtract, 3 keep, 4 texture, 5 opaque */
#define GMA_TEX_ALPHA_MODE_MASK 0xFu
#define GMA_TEX_MTX_SHIFT 8 /* 2 bits: with GMA_TEX_TEX_MTX, 0 GX_TEXMTX2 (custom matrix 0), 1-3 GX_TEXMTX7-9 */
#define GMA_TEX_MTX_MASK 0x3u

/* A texture descriptor of a GmaModel (GmaModel.tex_count of them follow the header). */
typedef struct GmaTexture {
    /* 0x00 */ u32 flags;         /* GMA_TEX_*; bit 0 tested by stcoli.c coli_course_link_models */
    /* 0x04 */ u16 tpl_index;     /* index of the texture in the TPL */
    /* 0x06 */ s8 lod_bias;       /* LOD bias in tenths */
    /* 0x07 */ u8 max_aniso;      /* GXAnisotropy */
    /* 0x08 */ GXTexObj* tex_obj; /* the texture object (one of GmaModel.tex_objs); NULL: no texture */
    /* 0x0C */ u8 env_level;      /* strength of a GMA_TEX_ENV_MAP layer with GMA_TEX_ENV_LEVEL */
    /* 0x0D */ u8 user_data[3];   /* for the game's own use: [0] == 1 marks a texture main.rel bg_common.c replaces
                                     at run time (the lap and position panels); [1], [2] not used */
    /* 0x10 */ u32 tev_modes; /* GMA_TEX_COLOR_MODE_MASK etc. */
    /* 0x14 */ void* image;   /* the image in the TPL file (set with the texture object) */
    /* 0x18 */ u8 unused_18[8]; /* not used by the game; avdisp.c's GMA loader copies it */
} GmaTexture; /* size = 0x20 on the console (GMA_TEXTURE_FILE_SIZE); larger natively (pointers) */

/* GmaMesh.flags (read by the material set-up of avdisp_mat.c) */
#define GMA_MESH_UNLIT 0x1u        /* no lighting: the material colour goes through TEV register 0 */
#define GMA_MESH_NO_FOG 0x4u       /* the fog is off for the mesh */
#define GMA_MESH_MAT_COLORS 0x8u   /* use mat_color / amb_color (otherwise white) */
#define GMA_MESH_BLEND_SRC 0x20u   /* blend source factor from GmaMesh.blend (otherwise GX_BL_SRCALPHA) */
#define GMA_MESH_BLEND_DST 0x40u   /* blend destination factor from GmaMesh.blend (otherwise GX_BL_INVSRCALPHA) */
#define GMA_MESH_COLOR_ONLY 0x80u  /* no texture layers; uses mat_color like GMA_MESH_MAT_COLORS */
#define GMA_MESH_VTX_COLORS 0x100u /* the vertices have colours (GX_SRC_VTX material colour) */
/* indirect-texture distortion stage (only with avdisp_mat.c's refraction switch, which nothing turns on) */
#define GMA_MESH_REFRACTION 0x200u
/* drawn without culling (avdisp.c; otherwise display list 0 is drawn with the front faces culled, list 1 with
 * the back faces culled) */
#define GMA_MESH_DOUBLE_SIDED 0x2u

/* GmaMesh.dl_flags: the display lists that follow the mesh header */
#define GMA_MESH_DL0 0x1u      /* list 0 (GmaMesh.dl_size[0] bytes) */
#define GMA_MESH_DL1 0x2u      /* list 1 (dl_size[1] bytes, after list 0) */
#define GMA_MESH_DL_EXTRA 0xCu /* a GmaMeshExtra block with two more lists (after list 1) */

/* The header of a mesh of a GmaModel (the first one is GmaModel.mesh_offset bytes after the start of the
 * model, after the texture descriptors; for a GMA_MODEL_EFFECTIVE model after the GmaSkinHeader block). The
 * display lists of a mesh of an ordinary model follow the header (gma_mesh_display_lists, gma_mesh_next); the
 * meshes of an effective model have none (their dl_size are strip index list lengths, GmaSkinHeader).
 * port: the native structure keeps the console offsets up to 0x48; the display list caches are pointers, and
 * dl_data points at the display lists (natively they stay in the file image, see the port note above), so
 * the native mesh headers of a model follow each other (gma_mesh_next). */
typedef struct GmaMesh {
    /* 0x00 */ u32 flags;          /* GMA_MESH_* */
    /* 0x04 */ GXColor mat_color;  /* material colour (rgb) */
    /* 0x08 */ GXColor amb_color;  /* ambient colour (rgb) */
    /* 0x0C */ GXColor spec_color; /* specular highlight colour (rgb; 0,0,0: white) */
    /* 0x10 */ u8 unused_10;       /* not used by the game; avdisp.c's GMA loader copies it */
    /* 0x11 */ u8 alpha;           /* opacity (0-255) */
    /* 0x12 */ u8 tex_count;       /* textures of the mesh (up to 3) */
    /* 0x13 */ u8 dl_flags;        /* GMA_MESH_DL* */
    /* 0x14 */ u8 unused_14;       /* not used by the game; avdisp.c's GMA loader copies it */
    /* 0x15 */ u8 user_tag;        /* for the game's own use: the main.rel material callbacks pick meshes by it (the
                                      colour index of car.c and bg_aur.c, the animated layers of bg_cas.c, the
                                      ripple kinds of bg_lig.c) */
    /* 0x16 */ u16 tex_index[3]; /* indices of the mesh's textures in the model's GmaTexture array */
    /* 0x1C */ u32 vtx_attrs;    /* the vertex attributes (bit n = GXAttr n, all GX_DIRECT) */
    /* 0x20 */ u8 mtx_ids[8];    /* GMA_MODEL_SKIN: the pool matrix loaded into GX matrix slot 1-8 for the mesh
                                    (0xFF: unchanged) */
    /* 0x28 */ u32 dl_size[2];   /* bytes of display lists 0 and 1; effective models: words of strip index list
                                    0 and 1 */
    /* 0x30 */ Vec center;
    /* 0x3C */ f32 refraction; /* strength of the GMA_MESH_REFRACTION distortion */
    /* 0x40 */ u32 blend;      /* GXBlendFactor: source in bits 0-3, destination in bits 4-7 */
    /* 0x44 */ u8 unused_44[4];      /* not used by the game; avdisp.c's GMA loader copies it */
    /* 0x48 */ u8* dl_cache[2];      /* effective models: the display lists recorded for list 0 and 1
                                        (GMA_MODEL_DL_RECORD) */
    /* 0x50 */ u32 dl_cache_size[2]; /* their bytes */
    /* 0x58 */ u8 unused_58[8];      /* not used by the game; avdisp.c's GMA loader copies it */
    /* port: the display lists 0 and 1 (and the GmaMeshExtra block with its two lists) of a mesh of an ordinary
     * model, which on the console follow the header (NULL for the meshes of an effective model). After the
     * console fields, so that they keep their console offsets. */
    u8* dl_data;
} GmaMesh; /* size = 0x60 on the console (GMA_MESH_FILE_SIZE, without dl_data); larger natively (pointers) */

/* The block after display list 1 of a mesh with GMA_MESH_DL_EXTRA: two more display lists (they follow the
 * block), drawn with their own pool matrices (avdisp.c). */
typedef struct GmaMeshExtra {
    /* 0x00 */ u8 mtx_ids[8];  /* the pool matrix loaded into GX matrix slot 1-8 (0xFF: unchanged) */
    /* 0x08 */ u32 dl_size[2]; /* bytes of the two display lists */
    /* 0x10 */ u8 unused_10[0x10]; /* not used by the game */
} GmaMeshExtra; /* size = 0x20 (GMA_MESH_EXTRA_FILE_SIZE) */

/* The display lists of a mesh of a model that is not GMA_MODEL_EFFECTIVE: list 0, list 1 (as dl_flags says),
 * then the GmaMeshExtra block and its two lists (GMA_MESH_DL_EXTRA).
 * port: on the console they follow the mesh header; natively GmaMesh.dl_data points at them. */
static inline u8* gma_mesh_display_lists(GmaMesh* mesh) { return mesh->dl_data; }

/* The mesh after `mesh` in a model that is not GMA_MODEL_EFFECTIVE (inlined by avdisp.c).
 * port: the console steps 0x60 bytes over the header and then over the display lists and the extra block that
 * follow it; natively the mesh headers follow each other (the display lists are at GmaMesh.dl_data). */
static inline GmaMesh* gma_mesh_next(GmaMesh* mesh) { return mesh + 1; }

/* The texture descriptors of a model (GmaModel.tex_count of them), right after the model header.
 * port: on the console they are the file records (at GMA_MODEL_FILE_SIZE, stride GMA_TEXTURE_FILE_SIZE);
 * natively the GMA set-up builds them as a GmaTexture array right after the native GmaModel (stride
 * sizeof(GmaTexture)), which is what this accessor and the loops over it rely on. Only valid for a
 * native model (gma_model_is_native). */
static inline GmaTexture* gma_model_textures(GmaModel* model) { return (GmaTexture*)(void*)(model + 1); }

/* The default (rest pose) matrices of a model (GmaModel.mtx_count of them), right after its texture descriptors
 * (the console computes them from GmaModel.tex_count, so after a texture count reset to 0 by the GMA set-up it
 * finds the descriptors there; natively the same). */
static inline Mtx* gma_model_mtxs(GmaModel* model) {
    return (Mtx*)(void*)(gma_model_textures(model) + model->tex_count);
}

/* The first mesh of a model (at GmaModel.mesh_offset bytes from the start of the model). */
static inline GmaMesh* gma_model_first_mesh(GmaModel* model) {
    return (GmaMesh*)(void*)((u8*)model + model->mesh_offset);
}

/* The vertex block of a model with GmaModel.flags & 0x18 (skinned / deformable models), at
 * GmaModel.mesh_offset bytes from the start of the model: main.dol 0x80077B64 returns it, 0x80077B14 its
 * vertices (both report an error and return NULL for other models). */
typedef struct GmaSkinHeader {
    /* 0x00 */ u32 vtx_count;
    /* 0x04 */ u32 entry_offset; /* offset of the GmaSkinEntry array (GMA_MODEL_DEFORM) from this header */
    /* 0x08 */ u32 vtx_offset;   /* offset of the GmaSkinVtx array from this header */
    /* 0x0C */ u32 index_offset; /* offset of the strip index lists of all meshes (u32 words, or u16 with
                                    GMA_MODEL_16BIT: per list a vertex count n and n byte offsets of vertices) */
    /* 0x10 */ u32 unused_10;    /* another offset in the file; not used by the game; avdisp.c's GMA loader
                                    copies it (natively the data it points at is not copied) */
    /* 0x14 */ u8 unused_14[8];  /* not used by the game; avdisp.c's GMA loader copies it */
    /* 0x1C */ u32 model_flags; /* GmaModel.flags, stored by the GMA set-up */
} GmaSkinHeader;                /* size = 0x20 (GMA_SKIN_HEADER_BLOCK_SIZE; the same natively) */

/* A weighted bone of a vertex of a GMA_MODEL_DEFORM model: avdisp.c sets each vertex to the sum of its entries
 * (GmaSkinVtx.weight_count of them, in vertex order) transformed by the skin matrix of their bone. */
typedef struct GmaSkinEntry {
    /* 0x00 */ Vec pos;  /* position in the bone's space (multiplied by the weight) */
    /* 0x0C */ Vec nrm;  /* normal in the bone's space (added unweighted) */
    /* 0x18 */ u16 bone; /* index in the skin matrix table (avdisp_get_mtx_ptrs) */
    /* 0x1A */ u16 unused_1A; /* not used by the game; avdisp.c's GMA loader copies it */
    /* 0x1C */ f32 weight;
} GmaSkinEntry; /* size = 0x20 */

/* GmaModel.flags: the model has a GmaSkinHeader block at GmaModel.mesh_offset ("effective" model in main.dol's
 * messages: skinned / deformable) and its meshes follow that block. */
#define GMA_MODEL_EFFECTIVE 0x18u

/* Bytes of the GmaSkinHeader block in front of the meshes of a GMA_MODEL_EFFECTIVE model (the material
 * set-up of avdisp_mat.c, main.dol 0x800756B0, skips them to reach the first mesh).
 * port: a native model loader has to keep the meshes this many bytes after the skin header (or change
 * gma_skin_first_mesh). */
#define GMA_SKIN_HEADER_BLOCK_SIZE 0x20u

/* The first mesh of a GMA_MODEL_EFFECTIVE model, given the start of its mesh area (gma_model_first_mesh,
 * where the GmaSkinHeader block is). */
static inline GmaMesh* gma_skin_first_mesh(GmaMesh* mesh_area) {
    return (GmaMesh*)(void*)((u8*)mesh_area + GMA_SKIN_HEADER_BLOCK_SIZE);
}

/* A vertex of a skinned / deformable model (GmaSkinHeader). main.rel accessory.c moves the positions
 * and normals of the pilots' clothes and hair. */
typedef struct GmaSkinVtx {
    /* 0x00 */ Vec pos;
    /* 0x0C */ Vec nrm;
    /* 0x18 */ f32 tex[3][2]; /* texture coordinates 0-2 */
    /* 0x30 */ GXColor color;
    /* 0x34 */ u8 weight_count; /* GmaSkinEntry records of the vertex (GMA_MODEL_DEFORM) */
    /* 0x35 */ u8 flags;        /* bit 0: accessory.c simulates the vertex (otherwise it follows its bone) */
    /* 0x36 */ u8 unused_36[0xA]; /* not used by the game */
} GmaSkinVtx; /* size = 0x40 */

/* A vertex of a GMA_MODEL_16BIT effective model (GX_VTXFMT1 components). */
typedef struct GmaSkinVtx16 {
    /* 0x00 */ s16 pos[3];
    /* 0x06 */ s16 nrm[3];
    /* 0x0C */ s16 tex[3][2]; /* texture coordinates 0-2 */
    /* 0x18 */ u8 unused_18[0x18]; /* not used by the game */
    /* 0x30 */ GXColor color;
    /* 0x34 */ u8 weight_count;
    /* 0x35 */ u8 flags;
    /* 0x36 */ u8 unused_36[0xA]; /* not used by the game */
} GmaSkinVtx16; /* size = 0x40 */

/* One entry of a GMA file's model table. */
typedef struct GmaModelEntry {
    /* 0x00 */ GmaModel* model; /* NULL: no model at this index (name "Invalid Model") */
    /* 0x04 */ const char* name;
} GmaModelEntry; /* size = 0x8 on the console (GMA_MODEL_ENTRY_FILE_SIZE); larger natively (pointers) */

/* A loaded GMA file (model archive). */
typedef struct Gma {
    /* 0x00 */ u32 model_count;       /* number of models (entries of the model table) */
    /* 0x04 */ void* model_data;      /* base of the model data (the model offsets of the file count from it) */
    /* 0x08 */ GmaModelEntry* models; /* the model table */
    /* 0x0C */ char* names;           /* base of the model names (the name offsets count from it) */
    /* 0x10 */ u32 flags;             /* bit 0: the header was passed in by the caller of avload_gma_from_data (not
                                         allocated by the loader, not freed by avload_free_gma); main.rel mdlload.c
                                         clears it when the header and the file share one block */
    /* 0x14 */ void* tex_obj_block;   /* the texture objects of all models in one block (allocated with
                                         avload_alloc by the GMA set-up 0x80078DA8 when it is given a TPL);
                                         NULL: each model has its own GmaModel.tex_objs block. port: natively
                                         always (for a GMA with models) the one block of the native model
                                         table, models and texture objects (avdisp_init_gma) */
    /* 0x18 */ u8 unused_18[8];       /* not used by the game */
} Gma; /* size = 0x20 (console: avload_gma_from_data allocates 0x20 bytes for it) */

/* Gma.flags */
#define GMA_FLAG_CALLER_HEADER 1u

/* One texture descriptor of a TPL file as stored on the disc (big-endian: read the fields with the
 * tpl_desc_* accessors). */
typedef struct TplDesc {
    /* 0x00 */ u8 format[4];      /* GXTexFmt in bits 0-4; TPL_DESC_INVALID: no texture */
    /* 0x04 */ u8 data_offset[4]; /* offset of the image from the start of the file */
    /* 0x08 */ u8 width[2];
    /* 0x0A */ u8 height[2];
    /* 0x0C */ u8 max_lod[2]; /* caps the mipmap level used by the texture objects */
    /* 0x0E */ u8 unused_0E[2]; /* not used by the game */
} TplDesc; /* size = 0x10 */

/* tpl_desc_format: the slot has no texture */
#define TPL_DESC_INVALID 0x100u

/* The start of a TPL file as stored on the disc: the number of textures and their descriptors; the
 * images follow. */
typedef struct TplFile {
    /* 0x00 */ u8 count[4];
    /* 0x04 */ TplDesc descs[];
} TplFile;

/* The descriptor's format word: the GXTexFmt in bits 0-4, TPL_DESC_INVALID for a slot without a texture. */
static inline u32 tpl_desc_format(const TplDesc* desc) { return read_be_u32(desc->format); }
/* The offset of the texture's image from the start of the TPL file. */
static inline u32 tpl_desc_data_offset(const TplDesc* desc) { return read_be_u32(desc->data_offset); }
/* The texture's width in pixels. */
static inline u16 tpl_desc_width(const TplDesc* desc) { return read_be_u16(desc->width); }
/* The texture's height in pixels. */
static inline u16 tpl_desc_height(const TplDesc* desc) { return read_be_u16(desc->height); }
/* The descriptor's mipmap level cap: avload_init_tex_obj and avdisp_get_tpl_size use no level above it. */
static inline u16 tpl_desc_max_lod(const TplDesc* desc) { return read_be_u16(desc->max_lod); }

/* A loaded TPL texture file (avload_load_tpl loads one, avload_free_tpl frees it, main.dol 0x80077D40
 * returns the size of its texture data, avload_tpl_get_tex_data the address of texture n's data in
 * `file`). */
typedef struct Tpl {
    /* 0x00 */ u32 count;    /* number of textures */
    /* 0x04 */ void* descs;  /* the texture descriptors in the file (TplDesc array, see tpl_descs) */
    /* 0x08 */ void* file;   /* the TPL file data the descriptors and texture data are in */
    /* 0x0C */ u32 flags;    /* bit 0 (TPL_FLAG_CALLER_HEADER): not freed by avload_free_tpl */
} Tpl;                       /* size >= 0x10 (console: avload_tpl_from_data allocates 0x20 bytes for it) */

/* Tpl.flags: the header was passed in by the caller of avload_tpl_from_data */
#define TPL_FLAG_CALLER_HEADER 1u

/* The descriptors of a loaded TPL. */
static inline const TplDesc* tpl_descs(const Tpl* tpl) { return (const TplDesc*)tpl->descs; }

/* Bytes in front of the file data for the Gma / Tpl header in the blocks the disc / ARAM loaders
 * allocate. port: 0x20 on the console; the native headers hold 64-bit pointers and can be larger, so
 * the room is their size rounded up to 32 bytes (the file data stays 32-byte aligned). */
#define AVLOAD_GMA_HEAD_SIZE ((u32)((sizeof(Gma) + 0x1F) & ~(size_t)0x1F))
#define AVLOAD_TPL_HEAD_SIZE ((u32)((sizeof(Tpl) + 0x1F) & ~(size_t)0x1F))

/* One entry of the texture index map of avload_gma_bind_textures; a `from` of 0xFFFF ends the map. */
typedef struct GmaTexRemap {
    /* 0x00 */ u16 from; /* GmaTexture.tpl_index */
    /* 0x02 */ u16 to;   /* the texture of the TPL to use instead */
} GmaTexRemap;           /* size = 0x4 */

/* The file access functions the model / texture loaders use (main.dol .sbss 0x801A6D10-0x801A6D24,
 * kept as six variables; the defaults go through the DVD library: a static DVDFileInfo, DVDOpen,
 * its length, DVDReadPrio with priority 2, DVDClose and nothing). avload_set_file_funcs replaces all six
 * (main.rel font.c installs its own). */
typedef struct AvLoadFileFuncs {
    /* 0x00 */ void* (*get_handle)(void);                    /* the handle to open the next file with */
    /* 0x04 */ BOOL (*open)(const char* name, void* handle); /* FALSE: not found */
    /* 0x08 */ u32 (*get_size)(void* handle);                /* size of the open file */
    /* 0x0C */ s32 (*read)(void* handle, void* buf, s32 size, s32 offset);
    /* 0x10 */ BOOL (*close)(void* handle);
    /* 0x14 */ void (*release)(void* handle); /* gives the handle back */
} AvLoadFileFuncs;                            /* size = 0x18 (console) */

/* The memory functions of the loaders (the defaults use heap_alloc / heap_free on g_main_heap). */
typedef void* (*AvLoadAllocFunc)(u32 size);
typedef void (*AvLoadFreeFunc)(void* ptr);

void avload_set_file_funcs(const AvLoadFileFuncs* funcs);
void avload_set_default_file_funcs(void);
AvLoadAllocFunc avload_set_alloc_func(AvLoadAllocFunc func);
AvLoadFreeFunc avload_set_free_func(AvLoadFreeFunc func);
void avload_set_default_mem_funcs(void);
void* avload_load_model(const char* path, Tpl* tpl);
Gma* avload_load_gma(const char* path, Tpl* tpl);
Gma* avload_load_gma_from_aram(u32 aram_addr, u32 size, Tpl* tpl);
Gma* avload_gma_from_data(void* data, Gma* gma, Tpl* tpl);
void avload_free_gma(Gma* gma);
GmaModel* avload_find_model(Gma* gma, const char* name);
void avload_gma_bind_textures(Gma* gma, Tpl* tpl, const GmaTexRemap* remap);
void avload_gma_init_textures(Gma* gma, Tpl* tpl);
void* avload_tpl_get_tex_data(void* tpl_file, s32 index);
Tpl* avload_load_tpl(const char* path);
Tpl* avload_load_tpl_from_aram(u32 aram_addr, u32 size);
Tpl* avload_tpl_from_data(void* data, Tpl* tpl);
void avload_free_tpl(Tpl* tpl);
void* avload_alloc(u32 size);
s32 avload_tex_max_lod(s32 width, s32 height);
void avload_init_gma_texture(GmaTexture* tex, const Tpl* tpl);

#endif
