/* msl_stdlib.c - the console C library's (Metrowerks MSL) stdlib functions that main.dol links and the game calls: rand
 * and qsort (see msl_stdlib.h). Written from the assembly of main.dol; the numbers and the orders of equal elements are
 * the console's on every PC, where the host's C library has its own random number generator and sorts equal elements
 * into its own order (UCRT's quicksort and glibc's merge sort differ from each other too; docs/CODING.md). */
/* Subsystem document: docs/game/support.md */
#include "game.h"
#include "dol/msl_stdlib.h"

/* ---- rand -------------------------------------------------------------------------------------------------------- */

/* rand's state (main.dol .sdata 0x801A6638, initial value 1). Only rand reads and writes it (0x8008290C, 0x8008291C):
 * main.dol has no srand, so the sequence starts from 1 at every start of the program, like a console reset. One state
 * for the whole program, as on the console: its only caller (the sound driver's key-on) runs on whichever game
 * context holds the baton, so a state per host thread would split the sequence. */
u32 g_msl_rand_next = 1;

/* The next random number, 0..32767: next = next * 0x41C64E6D + 0x3039 (mullw, addi), returned as bits 16..30
 * (extrwi r3, r0, 15, 1). */
/* @orig main 0x80082908 */
s32 msl_rand(void) {
    g_msl_rand_next = g_msl_rand_next * 0x41C64E6Du + 0x3039u;
    return (s32)((g_msl_rand_next >> 16) & 0x7FFFu);
}

/* ---- qsort ------------------------------------------------------------------------------------------------------- */

/* Sorts `num` elements of `size` bytes at `base`: a heapsort in the "hpsort" shape (l = num / 2 + 1, ir = num). Each
 * step either moves l down (building the heap) or exchanges the root with the last element of the heap and shortens it
 * (returning when one element is left); then the element at l sinks: of two children the right one is taken when
 * compare(left, right) < 0, and the sinking stops when compare(parent, child) >= 0. Elements are exchanged byte by
 * byte, `size` bytes (lbz / stb loops). Not stable: elements that compare equal end up in the order this leaves them
 * in (n equal elements: the first one last, [1, 2, ..., n - 1, 0]), which decides e.g. the computer machines' places on
 * the start grid (car.c) and which of two queued sprites of the same depth is drawn on top (font.c). compare is
 * always called with the two arguments in this order, which matters for comparators that are not consistent (a NaN
 * distance in camera.c's answers 1 both ways). The console's num and size are 32-bit; size_t holds them unchanged. */
/* @orig main 0x8008279C */
void msl_qsort(void* base, size_t num, size_t size, int (*compare)(const void*, const void*)) {
    u8* bytes = base;
    u8* top;
    u8* last;
    u8* parent;
    u8* child;
    size_t l;
    size_t ir;
    size_t i;
    size_t k;
    u8 tmp;

    if (num < 2) {
        return;
    }
    l = (num >> 1) + 1;
    ir = num;
    top = bytes + size * (l - 1);
    last = bytes + size * (num - 1);
    for (;;) {
        if (l > 1) {
            top -= size;
            l--;
        } else {
            /* the root (top == base) to the end of the heap */
            for (k = 0; k < size; k++) {
                tmp = top[k];
                top[k] = last[k];
                last[k] = tmp;
            }
            ir--;
            if (ir == 1) {
                return;
            }
            last -= size;
        }
        /* sift element l down */
        i = l;
        child = bytes + size * (l - 1);
        while (i * 2 <= ir) {
            i *= 2;
            parent = child;
            child = bytes + size * (i - 1);
            if (i < ir && compare(child, child + size) < 0) {
                child += size;
                i++;
            }
            if (compare(parent, child) >= 0) {
                break;
            }
            for (k = 0; k < size; k++) {
                tmp = child[k];
                child[k] = parent[k];
                parent[k] = tmp;
            }
        }
    }
}
