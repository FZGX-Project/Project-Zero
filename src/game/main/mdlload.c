/* mdlload.c - model (GMA) and texture (TPL) loading of main.rel (see mdlload.h). */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/mdlload.h"
#include "main/_prolog.h"
#include "main/load.h"
#include "main/som.h"
#include "main/stcoli.h"
#include "dol/osalloc.h"
/* clang-format on */

/* Bytes in front of the decoded file data for the Gma / Tpl header that the AV loaders fill in
 * (0x20 on the console). port: the native headers hold 64-bit pointers and can be larger, so the
 * room is sizeof() rounded up to 32 bytes (the file data stays 32-byte aligned). */
#define MDLLOAD_GMA_HEAD_SIZE ((u32)((sizeof(Gma) + 0x1F) & ~(size_t)0x1F))
#define MDLLOAD_TPL_HEAD_SIZE ((u32)((sizeof(Tpl) + 0x1F) & ~(size_t)0x1F))

/* Gma.flags bit 0: the header was passed in to main.dol 0x80071100 (not freed with the model). */
#define MDLLOAD_GMA_FLAG_CALLER_HEADER 1u

/* g_mdlload_high_model_count (g_mdlload_high_model_count, 8 bytes, 1 used): see mdlload.h (mdlload_count_models). */
u8 g_mdlload_high_model_count;

static Gma* mdlload_count_models(Gma* gma);
static void mdlload_count_model(const char* name);

/* The two words of the 8-byte ".lz" header (compressed size, decompressed size) are little-endian
 * (lwbrx). */
static inline u32 mdlload_read_le_u32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* Loads the model file `path` with the textures `tpl` (avload_load_gma) and passes it to mdlload_count_models.
 * Callers: archive_load_model_ex, game_load_common_models, game_load_efcmdl, game_load_model_files. */
/* @orig main_rel 0x000D358C */
Gma* mdlload_gma(const char* path, Tpl* tpl) { return mdlload_count_models(avload_load_gma(path, tpl)); }

/* mdlload_gma for a model file already in memory (`data`, header `gma`). Caller: archive_load_model_ex. */
/* @orig main_rel 0x000D35B0 */
Gma* mdlload_gma_from_data(void* data, Gma* gma, Tpl* tpl) {
    return mdlload_count_models(avload_gma_from_data(data, gma, tpl));
}

/* Error paths return without closing the file or freeing the blocks (as on the console). */
/* @orig main_rel 0x000D35D4 */
Gma* mdlload_gma_lz(const char* path, Tpl* tpl) {
    LoadFile file;
    u32 packed_size;
    u32 size;
    void* block;
    u8* data;
    void* packed;
    Gma* gma;

    if (!load_open(path, &file)) {
        return NULL;
    }
    if (load_read(&file, g_file_header_buf, sizeof(g_file_header_buf), 0) < 0) {
        return NULL;
    }
    /* the whole compressed file: its header and the compressed data, rounded up to 32 bytes */
    packed_size = (mdlload_read_le_u32(&g_file_header_buf[0]) + SOM_HEADER_SIZE + 0x1F) & ~0x1Fu;
    size = (mdlload_read_le_u32(&g_file_header_buf[4]) + 0x1F) & ~0x1Fu;
    block = alloc_malloc(g_main_heap, ((size + 0x1F) & ~0x1Fu) + MDLLOAD_GMA_HEAD_SIZE, "mdlload.c", 122);
    /* port: the console tests block + 0x20 against NULL (never true); test the block itself */
    if (block == NULL) {
        return NULL;
    }
    data = (u8*)block + MDLLOAD_GMA_HEAD_SIZE;
    packed = alloc_malloc(g_main_heap, packed_size, "mdlload.c", 128);
    if (packed == NULL) {
        return NULL;
    }
    if (load_read(&file, packed, (s32)packed_size, 0) < 0) {
        return NULL;
    }
    if (!load_close(&file)) {
        return NULL;
    }
    som_decode(packed, data);
    alloc_free(g_main_heap, packed, "mdlload.c", 142);
    DCFlushRange(data, size);
    gma = avload_gma_from_data(data, block, tpl);
    /* the header is the start of the model's block: freed with it */
    gma->flags &= ~MDLLOAD_GMA_FLAG_CALLER_HEADER;
    return mdlload_count_models(gma);
}

/* Loads the compressed model file `path` into one block: header room, then the data, decoded while the file is
 * read (som_load); the header is the start of that block. Callers: bg_load, stage_load. */
/* @orig main_rel 0x000D3768 */
Gma* mdlload_gma_lz_stream(const char* path, Tpl* tpl) {
    LoadFile file;
    u32 size;
    void* block;
    u8* data;
    Gma* gma;

    if (!load_open(path, &file)) {
        return NULL;
    }
    if (load_read(&file, g_file_header_buf, sizeof(g_file_header_buf), 0) < 0) {
        return NULL;
    }
    /* (the console also reads the compressed size, word 0, and does not use it) */
    size = (mdlload_read_le_u32(&g_file_header_buf[4]) + 0x1F) & ~0x1Fu;
    block = alloc_malloc(g_main_heap, ((size + 0x1F) & ~0x1Fu) + MDLLOAD_GMA_HEAD_SIZE, "mdlload.c", 122);
    /* port: the console tests block + 0x20 against NULL (never true); test the block itself */
    if (block == NULL) {
        return NULL;
    }
    data = (u8*)block + MDLLOAD_GMA_HEAD_SIZE;
    if (!load_close(&file)) {
        return NULL;
    }
    som_load(path, data);
    DCFlushRange(data, size);
    gma = avload_gma_from_data(data, block, tpl);
    gma->flags &= ~MDLLOAD_GMA_FLAG_CALLER_HEADER;
    return mdlload_count_models(gma);
}

/* Loads the texture file `path` (avload_load_tpl). Callers: archive_load_tpl_ex, car_model_change_color,
 * customize_garage_load_model, customize_parts_load, customize_parts_shop_init, driver_copy_color_tpl,
 * game_load_common_models, game_load_efcmdl, game_load_model_files, sel_machine_disps_load,
 * sel_machine_models_load, sel_magcard_data_init. */
/* @orig main_rel 0x000D3884 */
Tpl* mdlload_tpl(const char* path) { return avload_load_tpl(path); }

/* mdlload_tpl for a texture file already in memory (`data`, header `tpl`). Caller: archive_load_tpl_ex. */
/* @orig main_rel 0x000D38A4 */
Tpl* mdlload_tpl_from_data(void* data, Tpl* tpl) { return avload_tpl_from_data(data, tpl); }

/* Error paths return without closing the file or freeing the blocks (as on the console). */
/* @orig main_rel 0x000D38C4 */
Tpl* mdlload_tpl_lz(const char* path) {
    LoadFile file;
    u32 packed_size;
    u32 size;
    void* block;
    u8* data;
    void* packed;
    Tpl* tpl;

    if (!load_open(path, &file)) {
        return NULL;
    }
    if (load_read(&file, g_file_header_buf, sizeof(g_file_header_buf), 0) < 0) {
        return NULL;
    }
    packed_size = (mdlload_read_le_u32(&g_file_header_buf[0]) + SOM_HEADER_SIZE + 0x1F) & ~0x1Fu;
    size = (mdlload_read_le_u32(&g_file_header_buf[4]) + 0x1F) & ~0x1Fu;
    block = alloc_malloc(g_main_heap, ((size + 0x1F) & ~0x1Fu) + MDLLOAD_TPL_HEAD_SIZE, "mdlload.c", 470);
    /* port: the console tests the rounded-up block + 0x20 against NULL (never true); test the block */
    if (block == NULL) {
        return NULL;
    }
    /* the texture data starts at the first 32-byte boundary after the header */
    data = (u8*)(((uintptr_t)block + MDLLOAD_TPL_HEAD_SIZE + 0x1F) & ~(uintptr_t)0x1F);
    packed = alloc_malloc(g_main_heap, packed_size, "mdlload.c", 476);
    if (packed == NULL) {
        return NULL;
    }
    if (load_read(&file, packed, (s32)packed_size, 0) < 0) {
        return NULL;
    }
    if (!load_close(&file)) {
        return NULL;
    }
    som_decode(packed, data);
    alloc_free(g_main_heap, packed, "mdlload.c", 490);
    DCFlushRange(data, size);
    tpl = avload_tpl_from_data(data, block);
    /* the header is the start of the texture's block: freed with it */
    tpl->flags = 0;
    return tpl;
}

/* mdlload_gma_lz_stream for the compressed texture file `path`: one block of header room and data, the data
 * starting at the first 32-byte boundary after the header room; the texture's flags are cleared. Callers:
 * bg_load, stage_load. */
/* @orig main_rel 0x000D3A4C */
Tpl* mdlload_tpl_lz_stream(const char* path) {
    LoadFile file;
    u32 size;
    void* block;
    u8* data;
    Tpl* tpl;

    if (!load_open(path, &file)) {
        return NULL;
    }
    if (load_read(&file, g_file_header_buf, sizeof(g_file_header_buf), 0) < 0) {
        return NULL;
    }
    /* (the console also reads the compressed size, word 0, and does not use it) */
    size = (mdlload_read_le_u32(&g_file_header_buf[4]) + 0x1F) & ~0x1Fu;
    block = alloc_malloc(g_main_heap, ((size + 0x1F) & ~0x1Fu) + MDLLOAD_TPL_HEAD_SIZE, "mdlload.c", 470);
    /* port: the console tests the rounded-up block + 0x20 against NULL (never true); test the block */
    if (block == NULL) {
        return NULL;
    }
    data = (u8*)(((uintptr_t)block + MDLLOAD_TPL_HEAD_SIZE + 0x1F) & ~(uintptr_t)0x1F);
    if (!load_close(&file)) {
        return NULL;
    }
    som_load(path, data);
    DCFlushRange(data, size);
    tpl = avload_tpl_from_data(data, block);
    tpl->flags = 0;
    return tpl;
}

/* Counts the models of `gma` if the file lies above the top of the arena; returns `gma`. */
/* @orig main_rel 0x000D3B6C */
static Gma* mdlload_count_models(Gma* gma) {
    s32 i;

    /* port: compares the addresses as integers (unsigned, as the console does) */
    if (gma != NULL && (uintptr_t)gma > (uintptr_t)OSGetArenaHi()) {
        for (i = 0; i < (s32)gma->model_count; i++) {
            mdlload_count_model(gma->models[i].name);
        }
    }
    return gma;
}

/* Called with the name of every counted model; the retail program only counts (the name is not
 * used). */
/* @orig main_rel 0x000D3BE8 */
static void mdlload_count_model(const char* name) {
    (void)name;
    g_mdlload_high_model_count++;
}
