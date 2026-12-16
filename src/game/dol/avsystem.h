/* avsystem.h - avsystem.c of main.dol (0x8006FCB4-0x80070D60): the AV engine's system layer - frame
 * end, draw done and buffer swap, the (double-buffered) GX FIFO, the locked cache and its allocator,
 * arena and extended memory set-up, the render mode, GX / video start-up and the matrix stack.
 * Declares AvFrameBuffers, avsystem.c's functions and its globals; dol/main_data.h includes it, so most game files see
 * it. Presentation: docs/ARCHITECTURE.md "Video". */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_DOL_AVSYSTEM_H
#define FZGX_DOL_AVSYSTEM_H
#define UNIT_main_avsystem

#include "game.h"

/* The external frame buffers and GX FIFOs of the AV system. av_init_locked_cache places the block in
 * the locked cache (or the 16 KB the arena gives instead); av_init_gx fills it. */
typedef struct AvFrameBuffers {
    /* 0x00 */ void* xfb_next;     /* the frame buffer shown next (VISetNextFrameBuffer) */
    /* 0x04 */ void* xfb[2];       /* the two external frame buffers (the same one twice with a single
                                      buffer) */
    /* 0x0C */ u32 flip_count;     /* frame buffer flips (av_swap_buffers) */
    /* 0x10 */ u32 xfb_index;      /* xfb[] index of the buffer that becomes xfb_next (toggles) */
    /* 0x14 */ GXFifoObj* fifo[2]; /* the GX FIFOs, used alternately as CPU FIFO (av_end_frame) */
} AvFrameBuffers;                  /* size = 0x1C (console) */

/* Called when the GP does not finish a frame within a second (av_set_gp_timeout_func). */
typedef void (*AvGpTimeoutFunc)(void);

/* g_av_frame_buffers (.sbss 0x801A6D30): the AV system's frame buffers and FIFOs. */
extern AvFrameBuffers* g_av_frame_buffers;

/* g_av_flags (.sbss 0x801A6CE0): flags of the AV system. */
extern u32 g_av_flags;
/* The extended memory is the top of the arena (av_init_memory took it from there). */
#define AV_FLAG_EXT_MEM_IN_ARENA 0x1u
/* The locked cache is on (av_init_locked_cache). */
#define AV_FLAG_LOCKED_CACHE 0x2u
/* Two GX FIFOs: the CPU fills one while the GP reads the other (av_init_gx). */
#define AV_FLAG_DOUBLE_FIFO 0x4u
/* More than 24 MB of memory (development hardware); the memory above 24 MB is the "extended memory"
 * (g_av_ext_mem_hi). Set by av_init_memory. */
#define AV_FLAG_EXT_MEM 0x8u
/* Only one external frame buffer (av_set_single_xfb). */
#define AV_FLAG_SINGLE_XFB 0x10u
/* The frame buffers are not swapped: the game draws into the shown one (av_set_single_buffer). */
#define AV_FLAG_NO_XFB_SWAP 0x20u

/* g_av_ext_mem_hi (.sbss 0x801A6CF8): top of the free part of the extended memory (allocated
 * downwards; NULL without extended memory). mmu.c places its page table there. */
extern u8* g_av_ext_mem_hi;
/* g_av_ext_mem_lo (.sbss 0x801A6CFC): bottom of the free part of the extended memory (allocated
 * upwards by main.rel alloc_ext_mem_bottom; NULL without extended memory). */
extern u8* g_av_ext_mem_lo;

/* g_mtxa (.sbss 0x801A6D00): the mathutil current matrix ("matrix A"), the start of the mathutil block
 * at the start of the locked cache (natively mathutil_scratch()->mtxa), manipulated by the hand-written
 * mathutil routines (main.dol 0x8006D044-0x8006E200). */
extern MtxPtr g_mtxa;

/* g_render_mode (.sbss 0x801A6CF4): the render mode in use (av_init_render_mode points it at
 * g_render_mode_obj; main.rel prog.c init_system at its own adjusted copy). */
extern GXRenderModeObj* g_render_mode;

/* g_render_mode_obj (.bss 0x8019E150): the render mode object g_render_mode points at once the video
 * is set up: the SDK mode for the TV format (GXNtsc480IntDf, GXNtsc480Prog, GXPal528IntDf,
 * GXMpal480IntDf) adjusted for overscan by GXAdjustForOverscan (av_init_render_mode, main.rel prog.c
 * init_system). */
extern GXRenderModeObj g_render_mode_obj;

void av_init_draw(void);
void av_end_frame(void);
s32 av_wait_draw_done(void);
void av_swap_buffers(void);
void av_set_single_buffer(s32 enable);
u32 av_get_fifo_used(void);
void av_set_frame_interval(u32 retraces);
AvGpTimeoutFunc av_set_gp_timeout_func(AvGpTimeoutFunc func);
u16 av_draw_sync(void);
void av_init_locked_cache(s32 enable);
void* av_lc_alloc(u32 kbytes);
s32 av_lc_get_free_kbytes(void);
void av_init_memory(void);
void av_init_render_mode(s32 progressive);
void av_set_deflicker(s32 on);
void av_set_single_xfb(s32 enable);
void av_init_gx(s32 double_fifo, u32 fifo_size, s32 dst_alpha);
void av_init_mtx_stack(s32 depth, s32 use_lc);

#endif
