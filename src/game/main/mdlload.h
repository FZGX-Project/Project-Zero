/* mdlload.h - mdlload.c of main.rel: model (GMA) and texture (TPL) loading. Plain files go through
 * the AV library loaders of main.dol (avload.c); ".lz"-compressed files (som.c) are decoded into one
 * heap block that holds the loader's header followed by the file data, so that freeing the model or
 * texture frees everything.
 *
 * The code after mdlload.c in main.rel (0xD3C00-0xD5C68, background types 6 and 7) belongs to
 * bg_lig.c (tools/decomp/unit_overrides.csv). */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_MDLLOAD_H
#define FZGX_MAIN_MDLLOAD_H

#define UNIT_main_rel_mdlload

#include "game.h"
#include "dol/avload.h"

/* g_mdlload_high_model_count: number of models of the GMA files loaded by this file's model loaders
 * that lie above the top of the arena (OSGetArenaHi); a debug statistic, nothing reads it. */
extern u8 g_mdlload_high_model_count;

/* Loads the model file `path` from the disc (main.dol 0x80070F44: one block holding the Gma header
 * and the file; `tpl` (the textures; NULL: none) goes to the GMA setup 0x80078DA8). NULL if the file does not exist. */
Gma* mdlload_gma(const char* path, Tpl* tpl);

/* Sets up the model file already in memory at `data` (main.dol 0x80071100); `gma` is the header to
 * fill in (NULL: allocated by the loader). */
Gma* mdlload_gma_from_data(void* data, Gma* gma, Tpl* tpl);

/* Loads the compressed model file `path` (".lz"): the compressed file is read into a temporary
 * block and decoded from memory. NULL if the file cannot be read or a block cannot be allocated. */
Gma* mdlload_gma_lz(const char* path, Tpl* tpl);

/* The same as mdlload_gma_lz, but the file is decoded while it is read (som_load), without a block
 * for the compressed data. */
Gma* mdlload_gma_lz_stream(const char* path, Tpl* tpl);

/* Loads the texture file `path` from the disc (main.dol 0x80071484). NULL if it does not exist. */
Tpl* mdlload_tpl(const char* path);

/* Sets up the texture file already in memory at `data` (main.dol 0x80071678); `tpl` is the header
 * to fill in (NULL: allocated by the loader). */
Tpl* mdlload_tpl_from_data(void* data, Tpl* tpl);

/* mdlload_gma_lz for a compressed texture file. */
Tpl* mdlload_tpl_lz(const char* path);

/* mdlload_gma_lz_stream for a compressed texture file. */
Tpl* mdlload_tpl_lz_stream(const char* path);

#endif
