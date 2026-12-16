/* som.h - som.c of main.rel: the decoder of the game's ".lz" files (LZSS with a 4 KB ring buffer,
 * matches of 3 to 18 bytes, behind an 8-byte header: compressed size and decompressed size, both
 * little-endian words). It decodes from memory, from a file read in synchronous chunks through a
 * work buffer, or from a file streamed through two buffers with asynchronous reads. */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_SOM_H
#define FZGX_MAIN_SOM_H

#define UNIT_main_rel_som

#include "game.h"
#include "main/load.h"

/* Size of the .lz header (compressed size, decompressed size; little-endian u32 each). */
#define SOM_HEADER_SIZE 8

u32 som_decode(const void* src, void* dst);
u32 som_read_file(const char* path, void* dst, void* work);
u32 som_load(const char* path, void* dst);
u32 som_load_open(const LoadFile* file, void* dst);
BOOL som_is_busy(void);

#endif
