/* lcmem.c - memory copy and fill through the locked cache (main.dol 0x800791A4-0x80079653); see
 * lcmem.h. */
/* Subsystem document: docs/game/support.md */
/* clang-format off */
#include "game.h"
#include "dol/lcmem.h"
#include "dol/avsystem.h"
/* clang-format on */

/* Size of one locked-cache DMA step (32 blocks of 32 bytes). */
#define LCMEM_KBYTE 0x400u
#define LCMEM_BLOCK_SIZE 32u
/* LCQueueWait argument: wait until at most 14 DMA requests are queued (one more fits). */
#define LCMEM_QUEUE_ROOM 14

static u8* s_lcmem_buf;     /* 0x801A6DB0: the staging buffer in the locked cache */
static u8 s_lcmem_kbytes;   /* 0x801A6DB4: its size in kilobytes */
static s32 s_lcmem_enabled; /* 0x801A6DB8: a buffer was taken */

/* Takes every locked-cache kilobyte still free as the staging buffer of lcmem_copy and lcmem_fill
 * (boot_init_lc_work calls it after reserving g_lc_work); with none free they copy and fill with the CPU. */
/* @orig main 0x800791A4 */
void lcmem_init(void) {
    s_lcmem_kbytes = (u8)av_lc_get_free_kbytes();
    s_lcmem_buf = av_lc_alloc(s_lcmem_kbytes);
    if (s_lcmem_kbytes != 0) {
        s_lcmem_enabled = TRUE;
    }
}

/* Moves `kbytes` kilobytes from `src` into the buffer and then from the buffer to `dst`. */
static void lcmem_copy_kbytes(u8** dst, const u8** src, u32 kbytes) {
    u8* buf = s_lcmem_buf;
    u8* out = buf;
    u32 i;

    for (i = 0; i < kbytes; i++) {
        LCQueueWait(LCMEM_QUEUE_ROOM);
        LCLoadBlocks(buf, (void*)*src, LCMEM_KBYTE / LCMEM_BLOCK_SIZE);
        buf += LCMEM_KBYTE;
        *src += LCMEM_KBYTE;
    }
    for (i = 0; i < kbytes; i++) {
        LCQueueWait(LCMEM_QUEUE_ROOM);
        LCStoreBlocks(*dst, out, LCMEM_KBYTE / LCMEM_BLOCK_SIZE);
        *dst += LCMEM_KBYTE;
        out += LCMEM_KBYTE;
    }
}

/* The size splits into whole kilobytes (in rounds of the buffer size, then the remaining kilobytes),
 * 32-byte blocks of the last kilobyte (one DMA each way) and a tail below 32 bytes (CPU copy). */
/* @orig main 0x800791E8 */
void lcmem_copy(void* dst, const void* src, u32 size) {
    u8* out = dst;
    const u8* in = src;
    u32 kbytes;
    u32 rounds;
    u32 tail;
    u32 blocks;
    u32 i;

    if (!s_lcmem_enabled) {
        lcmem_copy_words(dst, src, size);
        return;
    }
    kbytes = size >> 10;
    tail = size & (LCMEM_BLOCK_SIZE - 1);
    blocks = ((size - (size & ~(LCMEM_KBYTE - 1))) - tail) / LCMEM_BLOCK_SIZE;
    rounds = kbytes / s_lcmem_kbytes;
    kbytes -= rounds * s_lcmem_kbytes;
    DCFlushRange((void*)src, size);
    DCFlushRangeNoSync(dst, size);
    for (i = 0; i < rounds; i++) {
        lcmem_copy_kbytes(&out, &in, s_lcmem_kbytes);
    }
    lcmem_copy_kbytes(&out, &in, kbytes);
    if (blocks != 0) {
        u8* buf = s_lcmem_buf + kbytes * LCMEM_KBYTE;

        LCQueueWait(LCMEM_QUEUE_ROOM);
        LCLoadBlocks(buf, (void*)in, blocks);
        in += blocks * LCMEM_BLOCK_SIZE;
        LCQueueWait(LCMEM_QUEUE_ROOM);
        LCStoreBlocks(out, buf, blocks);
        out += blocks * LCMEM_BLOCK_SIZE;
    }
    if (tail != 0) {
        lcmem_copy_words(out, in, tail);
    }
    LCQueueWait(0);
}

/* The first kilobyte of the buffer is filled once (by the CPU) and stored to every whole kilobyte;
 * the 32-byte blocks of the last kilobyte the same way, the tail below 32 bytes by the CPU. */
/* @orig main 0x800793D4 */
void lcmem_fill(void* dst, u8 value, u32 size) {
    u8* out = dst;
    s32 buf_filled = FALSE;
    u32 tail;
    u32 blocks;
    u32 kbytes;
    u32 i;

    if (!s_lcmem_enabled) {
        memset(dst, value, size);
        return;
    }
    tail = size & (LCMEM_BLOCK_SIZE - 1);
    blocks = ((size - (size & ~(LCMEM_KBYTE - 1))) - tail) / LCMEM_BLOCK_SIZE;
    kbytes = size >> 10;
    DCFlushRangeNoSync(dst, size);
    if (kbytes != 0) {
        memset(s_lcmem_buf, value, LCMEM_KBYTE);
        buf_filled = TRUE;
        for (i = 0; i < kbytes; i++) {
            LCQueueWait(LCMEM_QUEUE_ROOM);
            LCStoreBlocks(out, s_lcmem_buf, LCMEM_KBYTE / LCMEM_BLOCK_SIZE);
            out += LCMEM_KBYTE;
        }
    }
    if (blocks != 0) {
        if (!buf_filled) {
            memset(s_lcmem_buf, value, blocks * LCMEM_BLOCK_SIZE);
        }
        LCQueueWait(LCMEM_QUEUE_ROOM);
        LCStoreBlocks(out, s_lcmem_buf, blocks);
        out += blocks * LCMEM_BLOCK_SIZE;
    }
    if (tail != 0) {
        memset(out, value, tail);
    }
    LCQueueWait(0);
}

/* port: the console copies 64- and 16-byte groups with lwz/stw (unrolled) and the rest with lbz/stb,
 * front to back; the result is that of memcpy. The size is taken as signed: a "negative" size copies
 * only its low 4 bits' worth of bytes. */
/* @orig main 0x800794F0 */
void lcmem_copy_words(void* dst, const void* src, u32 size) {
    u32 groups = (s32)size > 0 ? size & ~15u : 0;

    memcpy(dst, src, groups);
    memcpy((u8*)dst + groups, (const u8*)src + groups, size & 15);
}
