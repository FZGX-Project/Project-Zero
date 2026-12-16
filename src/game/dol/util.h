/* util.h - small helpers of the AV engine (main.dol 0x80007CDC-0x80007F6C and 0x80008BA8-0x80008E33):
 * checks for non-finite vectors and matrices, aligned fast memory copy/fill, a camera matrix from a
 * position and a direction, rotation interpolation between two matrices.
 * The original source file name is not known (these functions share it with screen.c, between mmu.c
 * and osalloc.c); the file is named after its purpose.
 * Declares util.c's functions; used by many files of main.dol, main.rel and the menu modules. */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_UTIL_H
#define FZGX_DOL_UTIL_H

#define UNIT_main_util

#include "game.h"

BOOL vec_is_not_finite(const Vec* v);
BOOL mtx_is_not_finite(const Mtx m);
void mem_copy_fast(void* dst, const void* src, u32 size);
void mem_set_fast(void* dst, s32 value, u32 size);
void mtxa_from_pos_dir_up(const Vec* pos, const Vec* up, const Vec* dir);
void mtx_slerp_rotation(const Mtx a, const Mtx b, Mtx out, f32 t);
void debug_nop(const void* arg);

#endif
