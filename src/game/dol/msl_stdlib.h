/* msl_stdlib.h - the functions of the console's C library (Metrowerks MSL) stdlib that main.dol links and whose results
 * the game depends on: rand and qsort. They are part of main.dol like the rest of the program, so they give the
 * console's numbers and orders on every PC (the host's C library has another random number generator and sorts equal
 * elements into another order, and Windows and Linux differ from each other too). Game code calls these, never the
 * host's rand, srand or qsort (docs/CODING.md; ctest game_libc_guard). The math functions are in dol/msl_math.h.
 * Used by msl_stdlib.c, sasnd_voice.c, main.rel and tests/game/test_msl_stdlib.c. */
/* Subsystem document: docs/game/support.md */
#ifndef FZGX_DOL_MSL_STDLIB_H
#define FZGX_DOL_MSL_STDLIB_H

#include "game.h"

#include <stddef.h>

/* rand's state (main.dol .sdata 0x801A6638): 1 at start, as on the console, where nothing calls srand. */
extern u32 g_msl_rand_next;

/* The next random number, 0..32767 (MSL rand). Its only caller is the sound driver's random detune of a key-on
 * (sasnd_voice.c). */
s32 msl_rand(void);

/* Sorts `num` elements of `size` bytes at `base` into the order of `compare` (MSL qsort: a heapsort, so elements that
 * compare equal end up in the console's order, not in the order they were in). Every sort of the game's code uses it:
 * the machines' sound order (camera.c), the sprite queue (font.c), the machine models and the start grid (car.c), the
 * placings (face.c), the part combinations (sel_static_disp.c), and the port's course collision converter
 * (coli_file.c). */
void msl_qsort(void* base, size_t num, size_t size, int (*compare)(const void*, const void*));

#endif
