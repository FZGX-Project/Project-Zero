/* coli_file.h - port: the course collision file (stage/COLI_COURSE<nn>.lz) as native structures.
 *
 * The decompressed file is the console's memory image of a ColiCourse and of everything it points to
 * (big-endian, 32-bit offsets from the start of the file in the pointer fields); the console used it in
 * place after turning the offsets into pointers (coli_course_load). The converter builds the same
 * structures natively (main/stcoli.h types: host byte order, real pointers) in one new block. */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_COLI_FILE_H
#define FZGX_MAIN_COLI_FILE_H

#include "game.h"
#include "main/stcoli.h"

/* Allocates the native block (`size` bytes, aligned for any structure); NULL when out of memory. */
typedef void* (*ColiFileAllocFunc)(u32 size, void* user);

/* What a conversion did (coli_file_convert). */
typedef struct ColiFileInfo {
    u32 native_size;   /* bytes of the native block (the ColiCourse is at its start) */
    s32 object_count;  /* structures / arrays in the native block */
    s32 view_count;    /* references into the middle of an array another reference created */
    s32 dropped_count; /* non-zero offsets of structures whose layout is unknown, left NULL (none on the
                        * disc; nothing reads them) */
    const char* error; /* NULL: converted; else why the file was rejected (nothing is allocated; only an
                        * internal error of the converter after the allocation would leave the block
                        * allocated) */
    u32 error_offset;  /* file offset the error is about */
} ColiFileInfo;

/* Converts the decompressed course collision file `file` (`size` bytes) into native structures in a
 * block from `alloc`. Returns the ColiCourse at the start of the block, or NULL (see info->error;
 * `info` may be NULL). The file is only read. */
ColiCourse* coli_file_convert(const void* file, u32 size, ColiFileAllocFunc alloc, void* user, ColiFileInfo* info);

/* coli_file_convert into a block from g_main_heap (alloc_malloc; freed with alloc_free on the returned
 * pointer, like the console freed the file). Panics on a broken file. */
ColiCourse* coli_file_to_native(const void* file, u32 size);

#endif
