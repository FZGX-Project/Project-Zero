/* avload.c - the AV library's model (GMA) and texture (TPL) file loading of main.dol (0x80070D60-
 * 0x80071D30); see avload.h. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "dol/avload.h"
#include "dolphin/ar.h"
#include "dol/osalloc.h"
#include "dol/avdisp.h"
/* clang-format on */

/* The DVD library priority of the default reads. */
#define AVLOAD_DVD_PRIO 2

/* The file access functions (AvLoadFileFuncs, one variable each; .sbss). */
static void* (*s_file_get_handle)(void);                                  /* 0x801A6D24 */
static BOOL (*s_file_open)(const char* name, void* handle);               /* 0x801A6D20 */
static u32 (*s_file_get_size)(void* handle);                              /* 0x801A6D1C */
static s32 (*s_file_read)(void* handle, void* buf, s32 size, s32 offset); /* 0x801A6D18 */
static BOOL (*s_file_close)(void* handle);                                /* 0x801A6D14 */
static void (*s_file_release)(void* handle);                              /* 0x801A6D10 */

/* The memory functions (.sbss). */
static AvLoadAllocFunc s_alloc; /* 0x801A6D0C */
static AvLoadFreeFunc s_free;   /* 0x801A6D08 */

/* .bss */
static DVDFileInfo s_dvd_file_info; /* 0x8019E210: the file the default file functions read */

/* The start of the file data in a block allocated by the TPL loaders: the first 32-byte boundary after
 * the header. port: the console computes it on the address ((tpl + 0x3F) & ~0x1F). */
static inline u8* avload_tpl_file_start(Tpl* tpl) {
    uintptr_t addr = (uintptr_t)tpl + AVLOAD_TPL_HEAD_SIZE;

    return (u8*)tpl + (((addr + 0x1F) & ~(uintptr_t)0x1F) - (uintptr_t)tpl);
}

static void avload_panic(const char* fmt, const char* arg);
static void avload_init_tex_obj(GmaTexture* tex, const TplDesc* desc, const Tpl* tpl);
static void* avload_heap_alloc(u32 size);
static void avload_heap_free(void* ptr);
static void* avload_dvd_get_handle(void);
static BOOL avload_dvd_open(const char* name, void* handle);
static u32 avload_dvd_get_size(void* handle);
static s32 avload_dvd_read(void* handle, void* buf, s32 size, s32 offset);
static BOOL avload_dvd_close(void* handle);
static void avload_dvd_release(void* handle);

/* Replaces the file access functions of the loaders. */
/* @orig main 0x80070D60 */
void avload_set_file_funcs(const AvLoadFileFuncs* funcs) {
    s_file_get_handle = funcs->get_handle;
    s_file_open = funcs->open;
    s_file_get_size = funcs->get_size;
    s_file_read = funcs->read;
    s_file_close = funcs->close;
    s_file_release = funcs->release;
}

/* The default file access functions: the DVD library. */
/* @orig main 0x80070D94 */
void avload_set_default_file_funcs(void) {
    s_file_get_handle = avload_dvd_get_handle;
    s_file_open = avload_dvd_open;
    s_file_get_size = avload_dvd_get_size;
    s_file_read = avload_dvd_read;
    s_file_close = avload_dvd_close;
    s_file_release = avload_dvd_release;
}

/* Sets the allocation function of the loaders; returns the previous one. */
/* @orig main 0x80070DE0 */
AvLoadAllocFunc avload_set_alloc_func(AvLoadAllocFunc func) {
    AvLoadAllocFunc old = s_alloc;

    s_alloc = func;
    return old;
}

/* Sets the free function of the loaders; returns the previous one. */
/* @orig main 0x80070DF0 */
AvLoadFreeFunc avload_set_free_func(AvLoadFreeFunc func) {
    AvLoadFreeFunc old = s_free;

    s_free = func;
    return old;
}

/* The default memory functions: the current heap. */
/* @orig main 0x80070E00 */
void avload_set_default_mem_funcs(void) {
    s_alloc = avload_heap_alloc;
    s_free = avload_heap_free;
}

/* Loads a file that holds a single model (a GCMF block, no GMA header) and sets it up with the
 * textures of `tpl`. NULL if the file does not exist or is not a model (the block is not freed then,
 * as on the console). Unused by the game.
 * port: the console sets the file image up in place and returns it. Natively the model is built
 * (avdisp_build_model, see avload.h) at the start of one block that holds the native model followed by a
 * copy of the file image (its display lists and name stay there), so the returned model is again the start
 * of the one block the model needs; the block the file was read into is freed after the copy. */
/* @orig main 0x80070E1C */
void* avload_load_model(const char* path, Tpl* tpl) {
    void* handle;
    u32 size;
    void* file;
    u32 native_size;
    u8* block;
    GmaModel* model;

    handle = s_file_get_handle();
    if (!s_file_open(path, handle)) {
        return NULL;
    }
    size = s_file_get_size(handle);
    file = s_alloc((size + 0x1F) & ~0x1Fu);
    if (file == NULL) {
        avload_panic("alloc: <%s> not enough memory.", path);
    }
    s_file_read(handle, file, (s32)size, 0);
    s_file_close(handle);
    s_file_release(handle);
    if (read_be_u32(file) != GMA_MODEL_TAG) {
        OSReport("invalid model format<%s>\n", path);
        return NULL;
    }
    /* port: the native model block (32-byte multiple) followed by the file image */
    native_size = avdisp_native_model_size(file);
    block = s_alloc(native_size + ((size + 0x1F) & ~0x1Fu));
    if (block == NULL) {
        avload_panic("alloc: <%s> not enough memory.", path);
    }
    memcpy(block + native_size, file, size);
    s_free(file);
    model = avdisp_build_model(block + native_size, block);
    avdisp_init_model(model, tpl, NULL, "Single Load Model");
    return model;
}

/* Loads the model file (GMA) `path`: one block with the Gma header followed by the file, set up with
 * the textures of `tpl` (NULL: the textures stay unset). NULL if the file does not exist. */
/* @orig main 0x80070F44 */
Gma* avload_load_gma(const char* path, Tpl* tpl) {
    void* handle;
    u32 size;
    Gma* gma;
    void* data;

    handle = s_file_get_handle();
    if (!s_file_open(path, handle)) {
        return NULL;
    }
    size = s_file_get_size(handle);
    gma = s_alloc(((size + 0x1F) & ~0x1Fu) + AVLOAD_GMA_HEAD_SIZE);
    if (gma == NULL) {
        avload_panic("alloc: <%s> not enough memory.", path);
    }
    data = (u8*)gma + AVLOAD_GMA_HEAD_SIZE;
    s_file_read(handle, data, (s32)size, 0);
    s_file_close(handle);
    s_file_release(handle);
    avdisp_init_gma(gma, data, tpl);
    return gma;
}

/* avload_load_gma for a model file of `size` bytes at `aram_addr` in ARAM. Unused by the game. */
/* @orig main 0x80071044 */
Gma* avload_load_gma_from_aram(u32 aram_addr, u32 size, Tpl* tpl) {
    u32 aligned_size = (size + 0x1F) & ~0x1Fu;
    Gma* gma;
    void* data;

    gma = s_alloc(aligned_size + AVLOAD_GMA_HEAD_SIZE);
    if (gma == NULL) {
        avload_panic("alloc: <%s> not enough memory.", "from ARAM");
    }
    data = (u8*)gma + AVLOAD_GMA_HEAD_SIZE;
    DCInvalidateRange(data, aligned_size);
    while (ARGetDMAStatus() != 0) {
    }
    ARStartDMA(ARAM_DIR_ARAM_TO_MRAM, (uintptr_t)data, aram_addr, size);
    while (ARGetDMAStatus() != 0) { /* port: never loops natively (the DMA has finished on return) */
    }
    avdisp_init_gma(gma, data, tpl);
    return gma;
}

/* Sets up the model file already in memory at `data` with the textures of `tpl`; `gma` is the header
 * to fill in (NULL: allocated here, and freed by avload_free_gma). */
/* @orig main 0x80071100 */
Gma* avload_gma_from_data(void* data, Gma* gma, Tpl* tpl) {
    s32 allocated = FALSE;

    if (gma == NULL) {
        gma = s_alloc(sizeof(Gma));
        if (gma == NULL) {
            avload_panic("alloc: <%s> not enough memory.", "from MEMORY");
        }
        allocated = TRUE;
    }
    avdisp_init_gma(gma, data, tpl);
    if (!allocated) {
        gma->flags |= GMA_FLAG_CALLER_HEADER;
    }
    return gma;
}

/* Frees a model file: the texture objects (one block per model, or the shared block) and the header
 * block unless the caller owns it.
 * port: natively the shared block (Gma.tex_obj_block) also holds the native model table and models (avdisp_init_gma),
 * so this frees them as well. */
/* @orig main 0x800711A8 */
void avload_free_gma(Gma* gma) {
    s32 i;

    for (i = 0; i < (s32)gma->model_count; i++) {
        GmaModel* model = gma->models[i].model;

        if (model != NULL) {
        }
        if (gma->tex_obj_block == NULL && model != NULL && model->tex_objs != NULL) {
            s_free(model->tex_objs);
        }
    }
    if (gma->tex_obj_block != NULL) {
        s_free(gma->tex_obj_block);
    }
    if (!(gma->flags & GMA_FLAG_CALLER_HEADER)) {
        s_free(gma);
    }
}

/* The first model of `gma` whose name contains `name`; NULL if there is none. */
/* @orig main 0x80071268 */
GmaModel* avload_find_model(Gma* gma, const char* name) {
    s32 i;

    for (i = 0; i < (s32)gma->model_count; i++) {
        GmaModelEntry* entry = &gma->models[i];

        if (strstr(entry->name, name) != NULL) {
            return entry->model;
        }
    }
    return NULL;
}

/* Binds the textures of `gma` that were left for later (GMA_TEX_DEFERRED) to textures of `tpl`; the
 * TPL index of a texture is looked up in `remap` first (the texture the entry maps it to is used). */
/* @orig main 0x800712E4 */
void avload_gma_bind_textures(Gma* gma, Tpl* tpl, const GmaTexRemap* remap) {
    s32 i;

    for (i = 0; i < (s32)gma->model_count; i++) {
        GmaModel* model = gma->models[i].model;

        if (model != NULL) {
            GmaTexture* tex;
            s32 k;

            tex = gma_model_textures(model);

            for (k = 0; k < model->tex_count; k++, tex++) {
                if (tex->flags & GMA_TEX_DEFERRED) {
                    u16 index = tex->tpl_index;
                    const GmaTexRemap* entry = remap;
                    s32 j = 0;

                    while (entry->from != 0xFFFF) {
                        if (index == entry->from) {
                            index = remap[j].to;
                            break;
                        }
                        entry++;
                        j++;
                    }
                    tex->tex_obj = &model->tex_objs[k];
                    avload_init_tex_obj(tex, &tpl_descs(tpl)[index], tpl);
                }
            }
        }
    }
}

/* Sets up the texture objects of all textures of `gma` with the textures of `tpl`. */
/* @orig main 0x800713E0 */
void avload_gma_init_textures(Gma* gma, Tpl* tpl) {
    s32 i;

    for (i = 0; i < (s32)gma->model_count; i++) {
        GmaModel* model = gma->models[i].model;

        if (model != NULL) {
            GmaTexture* tex;
            s32 k;

            tex = gma_model_textures(model);

            for (k = 0; k < model->tex_count; k++, tex++) {
                avload_init_gma_texture(tex, tpl);
            }
        }
    }
}

/* The image of texture `index` of the TPL file data `tpl_file`. */
/* @orig main 0x80071470 */
void* avload_tpl_get_tex_data(void* tpl_file, s32 index) {
    const TplFile* file = tpl_file;

    return (u8*)tpl_file + tpl_desc_data_offset(&file->descs[index]);
}

/* Loads the texture file (TPL) `path`: one block with the Tpl header followed by the file. NULL if the
 * file does not exist. */
/* @orig main 0x80071484 */
Tpl* avload_load_tpl(const char* path) {
    void* handle;
    u32 size;
    Tpl* tpl;
    u8* file;

    handle = s_file_get_handle();
    if (!s_file_open(path, handle)) {
        return NULL;
    }
    size = s_file_get_size(handle);
    tpl = s_alloc(((size + 0x1F) & ~0x1Fu) + AVLOAD_TPL_HEAD_SIZE);
    if (tpl == NULL) {
        avload_panic("alloc: tex:<%s> not enough memory.", path);
    }
    file = avload_tpl_file_start(tpl);
    s_file_read(handle, file, (s32)size, 0);
    s_file_close(handle);
    s_file_release(handle);
    tpl->count = read_be_u32(((const TplFile*)(const void*)file)->count);
    tpl->descs = ((TplFile*)(void*)file)->descs;
    tpl->file = file;
    tpl->flags = 0;
    return tpl;
}

/* avload_load_tpl for a texture file of `size` bytes at `aram_addr` in ARAM. Unused by the game. */
/* @orig main 0x800715A0 */
Tpl* avload_load_tpl_from_aram(u32 aram_addr, u32 size) {
    u32 aligned_size = (size + 0x1F) & ~0x1Fu;
    Tpl* tpl;
    u8* file;

    tpl = s_alloc(aligned_size + AVLOAD_TPL_HEAD_SIZE);
    if (tpl == NULL) {
        avload_panic("alloc: tex:<%s> not enough memory.", "from ARAM");
    }
    file = avload_tpl_file_start(tpl);
    DCInvalidateRange(file, aligned_size);
    while (ARGetDMAStatus() != 0) {
    }
    ARStartDMA(ARAM_DIR_ARAM_TO_MRAM, (uintptr_t)file, aram_addr, size);
    while (ARGetDMAStatus() != 0) { /* port: never loops natively (the DMA has finished on return) */
    }
    tpl->count = read_be_u32(((const TplFile*)(const void*)file)->count);
    tpl->descs = ((TplFile*)(void*)file)->descs;
    tpl->file = file;
    tpl->flags = 0;
    return tpl;
}

/* Sets up the texture file already in memory at `data`; `tpl` is the header to fill in (NULL:
 * allocated here, and freed by avload_free_tpl). */
/* @orig main 0x80071678 */
Tpl* avload_tpl_from_data(void* data, Tpl* tpl) {
    s32 allocated = FALSE;

    if (tpl == NULL) {
        tpl = s_alloc(sizeof(Tpl));
        if (tpl == NULL) {
            avload_panic("alloc: tex:<%s> not enough memory.", "from MEMORY");
        }
        allocated = TRUE;
    }
    tpl->count = read_be_u32(((const TplFile*)data)->count);
    tpl->descs = ((TplFile*)data)->descs;
    tpl->file = data;
    if (!allocated) {
        tpl->flags = TPL_FLAG_CALLER_HEADER;
    } else {
        tpl->flags = 0;
    }
    return tpl;
}

/* Frees a texture file loaded here (the header block, with the file when they share it), unless the
 * caller owns the header. */
/* @orig main 0x80071718 */
void avload_free_tpl(Tpl* tpl) {
    if (!(tpl->flags & TPL_FLAG_CALLER_HEADER)) {
        s_free(tpl);
    }
}

/* Out of memory: stops with the message `fmt` (one %s: `arg`). */
/* @orig main 0x8007174C */
static void avload_panic(const char* fmt, const char* arg) {
    char msg[1024];

    sprintf(msg, fmt, arg);
    GAME_PANIC_AT("avload.c", 498, msg);
}

/* Allocates with the loaders' allocation function (used by the GMA set-up of avdisp.c). */
/* @orig main 0x80071794 */
void* avload_alloc(u32 size) { return s_alloc(size); }

/* The highest mipmap level a texture of width x height can use (the smaller side halved while it is
 * larger than 4); -1 if a side is not a power of two (only bits 0-9 are looked at). */
/* @orig main 0x800717BC */
s32 avload_tex_max_lod(s32 width, s32 height) {
    s32 width_bits = 0;
    s32 height_bits = 0;
    s32 i;
    s32 lod;

    for (i = 0; i < 10; i++) {
        if (width & (1 << i)) {
            width_bits++;
        }
        if (height & (1 << i)) {
            height_bits++;
        }
    }
    if (width_bits > 1 || height_bits > 1) {
        return -1;
    }
    if (width > height) {
        width = height;
    }
    for (lod = 0; width > 4; lod++) {
        width >>= 1;
    }
    return lod;
}

/* Initialises the texture object of `tex` with texture `desc` of `tpl`: wrap modes, mipmapping and
 * filters from the texture's flags (textures that are not a power of two in size get no mipmaps and
 * clamping), LOD bias and anisotropy from the texture. */
/* @orig main 0x800718BC */
static void avload_init_tex_obj(GmaTexture* tex, const TplDesc* desc, const Tpl* tpl) {
    u8* image = (u8*)tpl->file + tpl_desc_data_offset(desc);
    u32 flags;
    GXTexWrapMode wrap_s;
    GXTexWrapMode wrap_t;
    u8 max_lod;
    u8 lod;
    u16 lod_limit;
    u32 format;
    GXTexFilter min_filter;
    GXTexFilter mag_filter;

    /* An empty descriptor slot (TPL_DESC_INVALID): report it; the texture gets no texture object. */
    if (tpl_desc_format(desc) & TPL_DESC_INVALID) {
        OSReport("invalid texture!\n");
        tex->tex_obj = NULL;
        return;
    }
    flags = tex->flags;
    /* Read the S and T wrap modes from the texture flags. */
    switch ((flags >> GMA_TEX_WRAP_S_SHIFT) & 3) {
        case 2:
            wrap_s = GX_MIRROR;
            break;
        case 1:
            wrap_s = GX_REPEAT;
            break;
        default:
            wrap_s = GX_CLAMP;
            break;
    }
    switch ((flags >> GMA_TEX_WRAP_T_SHIFT) & 3) {
        case 2:
            wrap_t = GX_MIRROR;
            break;
        case 1:
            wrap_t = GX_REPEAT;
            break;
        default:
            wrap_t = GX_CLAMP;
            break;
    }
    /* Mipmap levels: the flags' count (15: as many as the size allows), never more than the size allows. */
    max_lod = (u8)((flags >> GMA_TEX_MAX_LOD_SHIFT) & 0xF);
    lod = (u8)avload_tex_max_lod(tpl_desc_width(desc), tpl_desc_height(desc));
    if (lod == 0xFF) {
        if (wrap_t != GX_CLAMP || wrap_s != GX_CLAMP) {
            OSReport("Warning: texture init : %dx%d texture not support repeat or mirror.\n", tpl_desc_width(desc),
                     tpl_desc_height(desc));
        }
        wrap_s = GX_CLAMP;
        wrap_t = GX_CLAMP;
        max_lod = 0;
    } else if (max_lod == 15 || lod < max_lod) {
        max_lod = lod;
    }
    /* the console compares this u16 with -1 as well (always unequal) */
    lod_limit = tpl_desc_max_lod(desc);
    if (lod_limit < max_lod) {
        max_lod = (u8)lod_limit;
    }
    /* I4 and compressed formats lose one mipmap level. */
    format = tpl_desc_format(desc) & 0x1F;
    switch (format) {
        case GX_TF_I4:
        case GX_TF_CMPR:
            if (max_lod != 0) {
                max_lod--;
            }
            break;
        default:
            break;
    }
    /* Create the texture object and remember the image pointer. */
    GXInitTexObj(tex->tex_obj, image, tpl_desc_width(desc), tpl_desc_height(desc), (GXTexFmt)format, wrap_s, wrap_t,
                 max_lod != 0);
    tex->image = image;
    /* GMA_TEX_NEAREST: nearest filtering, else linear; with mipmaps, linear between the levels. */
    if (tex->flags & GMA_TEX_NEAREST) {
        mag_filter = GX_NEAR;
        min_filter = max_lod != 0 ? GX_NEAR_MIP_LIN : GX_NEAR_MIP_NEAR;
    } else {
        mag_filter = GX_LINEAR;
        min_filter = max_lod != 0 ? GX_LIN_MIP_LIN : GX_LIN_MIP_NEAR;
    }
    GXInitTexObjLOD(tex->tex_obj, min_filter, mag_filter, 0.0f, (f32)max_lod, (f32)tex->lod_bias / 10.0f, GX_FALSE,
                    (tex->flags >> 6) & 1, (GXAnisotropy)tex->max_aniso);
}

/* Sets up the texture object of a model texture from `tpl` (none for a deferred texture or without a
 * TPL). */
/* @orig main 0x80071C04 */
void avload_init_gma_texture(GmaTexture* tex, const Tpl* tpl) {
    if (tex->flags & GMA_TEX_DEFERRED) {
        tex->tex_obj = NULL;
    } else if (tpl == NULL) {
        tex->tex_obj = NULL;
    } else {
        avload_init_tex_obj(tex, &tpl_descs(tpl)[tex->tpl_index], tpl);
    }
}

/* The default allocation function of the loaders (avload_set_default_mem_funcs): from the current heap. */
/* @orig main 0x80071C64 */
static void* avload_heap_alloc(u32 size) { return heap_alloc(g_main_heap, size); }

/* The default free function of the loaders (avload_set_default_mem_funcs): into the current heap. */
/* @orig main 0x80071C8C */
static void avload_heap_free(void* ptr) { heap_free(g_main_heap, ptr); }

/* The default file handle of the loaders (avload_set_default_file_funcs): the one DVDFileInfo s_dvd_file_info. */
/* @orig main 0x80071CB4 */
static void* avload_dvd_get_handle(void) { return &s_dvd_file_info; }

/* The default open function of the loaders (avload_set_default_file_funcs): DVDOpen of `name` into the handle's
 * DVDFileInfo; TRUE on success. */
/* @orig main 0x80071CC0 */
static BOOL avload_dvd_open(const char* name, void* handle) { return DVDOpen(name, handle); }

/* The default size function of the loaders (avload_set_default_file_funcs): the length of the opened DVD file. */
/* @orig main 0x80071CE0 */
static u32 avload_dvd_get_size(void* handle) { return ((DVDFileInfo*)handle)->length; }

/* The default read function of the loaders (avload_set_default_file_funcs): DVDReadPrio at priority
 * AVLOAD_DVD_PRIO; returns its result. */
/* @orig main 0x80071CE8 */
static s32 avload_dvd_read(void* handle, void* buf, s32 size, s32 offset) {
    return DVDReadPrio(handle, buf, size, offset, AVLOAD_DVD_PRIO);
}

/* The default close function of the loaders (avload_set_default_file_funcs): DVDClose; returns its result. */
/* @orig main 0x80071D0C */
static BOOL avload_dvd_close(void* handle) { return DVDClose(handle); }

/* The default release function of the loaders (avload_set_default_file_funcs): does nothing. */
/* @orig main 0x80071D2C */
static void avload_dvd_release(void* handle) { (void)handle; }
