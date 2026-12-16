/* avsystem.c - the AV engine's system layer of main.dol (0x8006FCB4-0x80070D60): frame end / draw
 * done / buffer swap, the double-buffered GX FIFO, the locked cache allocator, arena and extended
 * memory set-up, the render mode and the GX / video start-up; see avsystem.h.
 * The file also had ArenaAllocateDirection, SetSimulate24MB and SetAbsolute24MB set-up functions
 * (their messages "...: no effect this call." are in its .data); the game does not use them and they
 * are not in the program. */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
/* clang-format on */

/* The locked cache (console 0xE0000000, natively LCGetBase()): 16 blocks of 1 KB. */
#define AV_LC_SIZE 0x4000
#define AV_LC_BLOCK_SIZE 0x400
#define AV_LC_BLOCK_COUNT 16

/* s_lc_block_map values: 0 free, 0xFF used by the fixed blocks of av_init_locked_cache, 1 reserved
 * (the last two blocks: the locked-cache copy / fill routines of main.dol work there); blocks taken by
 * av_lc_alloc hold the number of blocks left in their allocation (n, n-1, ..., 1). */
#define AV_LC_BLOCK_FREE 0
#define AV_LC_BLOCK_RESERVED 1
#define AV_LC_BLOCK_SYSTEM 0xFF

/* The vertex attribute formats av_set_vtx_attr_fmts gives GX_VTXFMT0, 1 and 7 (main.dol .data
 * 0x8015A860, three lists in one block). */
static GXVtxAttrFmtList s_vtx_attr_fmt0[12] = {
    {GX_VA_POS, GX_POS_XYZ, GX_F32, 0}, {GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0}, {GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0},
    {GX_VA_TEX0, GX_TEX_ST, GX_F32, 0}, {GX_VA_TEX1, GX_TEX_ST, GX_F32, 0}, {GX_VA_TEX2, GX_TEX_ST, GX_F32, 0},
    {GX_VA_TEX3, GX_TEX_ST, GX_F32, 0}, {GX_VA_TEX4, GX_TEX_ST, GX_F32, 0}, {GX_VA_TEX5, GX_TEX_ST, GX_F32, 0},
    {GX_VA_TEX6, GX_TEX_ST, GX_F32, 0}, {GX_VA_TEX7, GX_TEX_ST, GX_F32, 0}, {GX_VA_NULL, GX_POS_XYZ, GX_F32, 0},
};
static GXVtxAttrFmtList s_vtx_attr_fmt1[12] = {
    {GX_VA_POS, GX_POS_XYZ, GX_S16, 13}, {GX_VA_NRM, GX_NRM_XYZ, GX_S16, 14}, {GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0},
    {GX_VA_TEX0, GX_TEX_ST, GX_S16, 13}, {GX_VA_TEX1, GX_TEX_ST, GX_S16, 13}, {GX_VA_TEX2, GX_TEX_ST, GX_S16, 13},
    {GX_VA_TEX3, GX_TEX_ST, GX_F32, 0},  {GX_VA_TEX4, GX_TEX_ST, GX_F32, 0},  {GX_VA_TEX5, GX_TEX_ST, GX_F32, 0},
    {GX_VA_TEX6, GX_TEX_ST, GX_F32, 0},  {GX_VA_TEX7, GX_TEX_ST, GX_F32, 0},  {GX_VA_NULL, GX_POS_XYZ, GX_F32, 0},
};
static GXVtxAttrFmtList s_vtx_attr_fmt7[3] = {
    {GX_VA_POS, GX_POS_XYZ, GX_F32, 0},
    {GX_VA_TEX0, GX_TEX_ST, GX_F32, 0},
    {GX_VA_NULL, GX_POS_XYZ, GX_F32, 0},
};

/* .bss */
static u8 s_lc_block_map[AV_LC_BLOCK_COUNT]; /* 0x8019E140 */
GXRenderModeObj g_render_mode_obj;           /* 0x8019E150 */
static GXFifoObj s_fifo_obj_2;               /* 0x8019E18C: the second GX FIFO (AV_FLAG_DOUBLE_FIFO) */

/* .sdata */
static u8 s_arena_alloc_from_hi = TRUE; /* 0x801A6620: av_arena_alloc takes from the top of the arena */
static u8 s_mem_config_open = TRUE;     /* 0x801A6621: cleared once av_init_memory ran (the stripped
                                         * set-up functions only had an effect before) */

/* .sbss */
static AvGpTimeoutFunc s_gp_timeout_func; /* 0x801A6CB0: called when the GP does not finish a frame */
static volatile u8 s_draw_done;           /* 0x801A6CB4: set by the draw done callback */
static u32 s_sync_tick;                   /* 0x801A6CB8: OSGetTick at the frame start */
static u16 s_long_interval_object;        /* 0x801A6CBC: draw sync number with the longest interval */
static u32 s_long_interval_ticks;         /* 0x801A6CC0: that interval (ticks) */
static u16 s_sync_token;                  /* 0x801A6CC4: next draw sync token (av_draw_sync) */
static u16 s_sync_done;                   /* 0x801A6CC6: draw sync tokens the GP reached */
static u32 s_frame_start_tick;            /* 0x801A6CC8: OSGetTick at the frame start */
static u32 s_frame_retrace;               /* 0x801A6CCC: VIGetRetraceCount at the frame start */
static u32 s_frame_interval;              /* 0x801A6CD0: retraces per frame (av_set_frame_interval) */
static u32 s_fifo_used;                   /* 0x801A6CD4: FIFO bytes the last frame used */
static void* s_fifo_write_start;          /* 0x801A6CD8: CPU FIFO write pointer at the frame start */
u32 g_av_flags;                           /* 0x801A6CE0 */
static u32 s_fifo_size;                   /* 0x801A6CE4: size of each GX FIFO */
static u8 s_ext_mem_above_sim;            /* 0x801A6CE8: extended memory = the memory above the simulated
                                           * size (instead of the top of the arena) */
static u8 s_no_ext_mem;                   /* 0x801A6CE9: ignore the memory above 24 MB */
static u8 s_deflicker;                    /* 0x801A6CEA: the copy filter in use is the deflicker one */
static u32 s_lc_used;                     /* 0x801A6CEC: bytes of the fixed locked-cache blocks */
static u8* s_lc_base;                     /* 0x801A6CF0: start of the locked cache */
GXRenderModeObj* g_render_mode;           /* 0x801A6CF4 */
u8* g_av_ext_mem_hi;                      /* 0x801A6CF8 */
u8* g_av_ext_mem_lo;                      /* 0x801A6CFC */
MtxPtr g_mtxa;                            /* 0x801A6D00 */
AvFrameBuffers* g_av_frame_buffers;       /* 0x801A6D30 */
GxStateCache* g_gx_state_cache;           /* 0x801A6D38 (owned here by use: set by av_init_locked_cache) */

static void av_reset_render_state(void);
static s32 av_swap_cpu_fifo(void);
static void av_wait_gp_read_idle(void);
static void av_draw_done_callback(void);
static void av_set_vtx_attr_fmts(void);
static void av_init_mathutil_consts(void);
static void* av_arena_alloc(u32 size);

/* Start of the display: video on, draw done callback, GX idle, frame counters, default vertex
 * formats and render state. */
/* @orig main 0x8006FCB4 */
void av_init_draw(void) {
    VISetBlack(FALSE);
    GXSetDrawDoneCallback(av_draw_done_callback);
    s_draw_done = 0;
    GXDrawDone();
    s_frame_interval = 1;
    s_frame_retrace = (u32)-1;
    s_sync_done = 0;
    s_sync_token = 0;
    av_set_vtx_attr_fmts();
    av_reset_render_state();
    s_fifo_used = 0;
}

/* End of a frame's drawing: asks the GP for draw done, with two FIFOs hands the filled CPU FIFO to the
 * GP and switches to the other one, copies the EFB to the next frame buffer and starts the next frame
 * (render state, vertex formats, counters). */
/* @orig main 0x8006FD1C */
void av_end_frame(void) {
    void* read_ptr;
    void* write_ptr;

    s_draw_done = 0;
    GXSetDrawDone();
    if (g_av_flags & AV_FLAG_DOUBLE_FIFO) {
        GXGetFifoPtrs(GXGetGPFifo(), &read_ptr, &write_ptr);
        GXSaveCPUFifo(GXGetCPUFifo());
        av_wait_gp_read_idle();
        GXSetGPFifo(g_av_frame_buffers->fifo[av_swap_cpu_fifo()]);
    }
    GXGetFifoPtrs(GXGetCPUFifo(), &read_ptr, &write_ptr);
    s_fifo_write_start = write_ptr;
    gxutil_set_color_update(GX_TRUE); /* gxutil: GXSetColorUpdate */
    av_reset_render_state();
    GXCopyDisp(g_av_frame_buffers->xfb_next, GX_TRUE);
    av_set_vtx_attr_fmts();
    s_frame_retrace = VIGetRetraceCount();
    s_frame_start_tick = OSGetTick();
    s_sync_done = 0;
    s_sync_token = 0;
    s_sync_tick = OSGetTick();
    s_long_interval_ticks = 0;
    s_long_interval_object = 0;
    (void)s_sync_tick;        /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_frame_start_tick; /* port: never read by the game */
}

/* Waits until the GP has finished the frame (draw done). After one second it reports a timeout,
 * calls the timeout function and gives up. Also measures the FIFO bytes the frame used. Returns
 * TRUE on a timeout. */
/* @orig main 0x8006FDEC */
s32 av_wait_draw_done(void) {
    s32 timed_out = FALSE;
    OSTime start = OSGetTime();
    void* read_ptr;
    void* write_ptr;
    u32 used;

    while (s_draw_done == 0) {
        if (OSGetTime() - start > OS_TIMER_CLOCK) {
            OSReport(
                "\t[warning]\tGP WAIT Timeout... (sending object %d/%d)\n\tlong interval object No.%d = %d "
                "micro sec.\n",
                s_sync_done, s_sync_token, s_long_interval_object, OSTicksToMicroseconds(s_long_interval_ticks));
            if (s_gp_timeout_func != NULL) {
                s_gp_timeout_func();
            }
            timed_out = TRUE;
            break;
        }
        /* port: safe point - the draw done callback runs as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    GXGetFifoPtrs(GXGetCPUFifo(), &read_ptr, &write_ptr);
    /* port: the console subtracts the 32-bit FIFO addresses */
    used = (u32)((uintptr_t)write_ptr - (uintptr_t)s_fifo_write_start);
    if ((uintptr_t)s_fifo_write_start > (uintptr_t)write_ptr) {
        used = (u32)(s_fifo_size + (uintptr_t)write_ptr - (uintptr_t)s_fifo_write_start);
    }
    s_fifo_used = used;
    return timed_out;
}

/* Waits until the frame has lasted its retraces, shows the frame buffer and, unless single-buffered,
 * makes the other buffer the next one. */
/* @orig main 0x8006FEFC */
void av_swap_buffers(void) {
    while (VIGetRetraceCount() - s_frame_retrace < s_frame_interval - 1) {
        /* port: safe point - the retrace counter advances in the VI service */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    VISetNextFrameBuffer(g_av_frame_buffers->xfb_next);
    VIFlush();
    VIWaitForRetrace();
    if (!(g_av_flags & AV_FLAG_NO_XFB_SWAP)) {
        g_av_frame_buffers->xfb_next = g_av_frame_buffers->xfb[g_av_frame_buffers->xfb_index];
        g_av_frame_buffers->xfb_index ^= 1;
    }
    g_av_frame_buffers->flip_count++;
}

/* Single buffering (draw into the shown frame buffer): on when asked or when there is only one frame
 * buffer. */
/* @orig main 0x8006FF8C */
void av_set_single_buffer(s32 enable) {
    if (enable != 0 || (g_av_flags & AV_FLAG_SINGLE_XFB)) {
        g_av_flags |= AV_FLAG_NO_XFB_SWAP;
    } else {
        g_av_flags &= ~AV_FLAG_NO_XFB_SWAP;
    }
}

/* The FIFO bytes the last finished frame used (measured by av_wait_draw_done); the main loop turns it
 * into g_main_fifo_free. */
/* @orig main 0x8006FFBC */
u32 av_get_fifo_used(void) { return s_fifo_used; }

/* Sets how many retraces a frame lasts at least (av_swap_buffers waits for them). */
/* @orig main 0x8006FFC4 */
void av_set_frame_interval(u32 retraces) { s_frame_interval = retraces; }

/* Sets the function called when the GP does not finish a frame; returns the previous one. */
/* @orig main 0x8006FFCC */
AvGpTimeoutFunc av_set_gp_timeout_func(AvGpTimeoutFunc func) {
    AvGpTimeoutFunc old = s_gp_timeout_func;

    s_gp_timeout_func = func;
    return old;
}

/* Puts the next draw sync token into the GX FIFO and returns it. */
/* @orig main 0x8006FFDC */
u16 av_draw_sync(void) {
    u16 token = s_sync_token;

    GXSetDrawSync(token);
    s_sync_token++;
    return token;
}

/* Z compare (less or equal, update on), alpha test off, Z compare before texturing. */
/* @orig main 0x8007001C */
static void av_reset_render_state(void) {
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    gxutil_set_z_comp_loc(GX_TRUE);
}

/* Makes the other FIFO the CPU FIFO; returns the index (in g_av_frame_buffers->fifo) of the one the
 * CPU used before. */
/* @orig main 0x80070068 */
static s32 av_swap_cpu_fifo(void) {
    if (GXGetCPUFifo() != g_av_frame_buffers->fifo[0]) {
        GXSetCPUFifo(g_av_frame_buffers->fifo[0]);
        return 1;
    }
    GXSetCPUFifo(g_av_frame_buffers->fifo[1]);
    return 0;
}

/* Waits until the GP has read all of its FIFO (natively GXGetGPStatus always reports idle). */
/* @orig main 0x800700B4 */
static void av_wait_gp_read_idle(void) {
    GXBool overflow;
    GXBool read_idle;
    GXBool cmd_idle;
    GXBool breakpoint;

    do {
        GXGetGPStatus(&overflow, &overflow, &read_idle, &cmd_idle, &breakpoint);
    } while (read_idle != GX_TRUE);
}

/* The GX draw done callback (installed by av_init_draw): marks the frame drawn for av_wait_draw_done. */
/* @orig main 0x800700F4 */
static void av_draw_done_callback(void) { s_draw_done = 1; }

/* Clears the vertex descriptors (and their cache) and gives GX_VTXFMT0, 1 and 7 their fixed attribute
 * formats; called by av_init_draw and at the end of every frame (av_end_frame). */
/* @orig main 0x80070100 */
static void av_set_vtx_attr_fmts(void) {
    GXClearVtxDesc();
    gxutil_reset_vtx_desc_cache();
    gxutil_set_vtx_attr_fmtv(GX_VTXFMT0, s_vtx_attr_fmt0);
    gxutil_set_vtx_attr_fmtv(GX_VTXFMT1, s_vtx_attr_fmt1);
    gxutil_set_vtx_attr_fmtv(GX_VTXFMT7, s_vtx_attr_fmt7);
}

/* Takes the locked cache (or 16 KB of the arena) and places the fixed blocks at its start: the
 * mathutil block (matrix A), the AV frame buffer block and the GX state cache.
 * port: the console's locked cache is at 0xE0000000; natively it is LCGetBase(), which the mathutil
 * routines also use (mathutil_scratch()), so g_mtxa is mathutil_scratch()->mtxa. The sizes are the
 * native ones (sizeof), not the console's (0x1C0, 0x1C, 0xCA0). With enable = 0 the mathutil block
 * would not be the one the mathutil routines use (as on the console); the game passes 1. */
/* @orig main 0x80070158 */
void av_init_locked_cache(s32 enable) {
    u32 offset;
    s32 i;

    if (enable) {
        LCEnable();
        s_lc_base = LCGetBase();
        g_av_flags |= AV_FLAG_LOCKED_CACHE;
    } else {
        s_lc_base = av_arena_alloc(AV_LC_SIZE);
    }
    s_lc_used = 0;
    g_mtxa = ((MathutilScratch*)(void*)(s_lc_base + s_lc_used))->mtxa;
    s_lc_used += sizeof(MathutilScratch);
    g_av_frame_buffers = (AvFrameBuffers*)(void*)(s_lc_base + s_lc_used);
    s_lc_used += sizeof(AvFrameBuffers);
    s_lc_used = (((s_lc_used - 1) >> 5) + 1) << 5;
    g_gx_state_cache = (GxStateCache*)(void*)(s_lc_base + s_lc_used);
    s_lc_used += GX_STATE_CACHE_SIZE;
    s_lc_used = (s_lc_used + (AV_LC_BLOCK_SIZE - 1)) & ~(u32)(AV_LC_BLOCK_SIZE - 1);
    /* the block that starts exactly at s_lc_used is marked used as well */
    for (i = 0, offset = 0; i < AV_LC_BLOCK_COUNT; i++, offset += AV_LC_BLOCK_SIZE) {
        if (i >= AV_LC_BLOCK_COUNT - 2) {
            s_lc_block_map[i] = AV_LC_BLOCK_RESERVED;
        } else if (offset > s_lc_used) {
            s_lc_block_map[i] = AV_LC_BLOCK_FREE;
        } else {
            s_lc_block_map[i] = AV_LC_BLOCK_SYSTEM;
        }
    }
}

/* Allocates `kbytes` consecutive free 1 KB blocks of the locked cache (first fit); panics when there
 * is no room. */
/* @orig main 0x800702E4 */
void* av_lc_alloc(u32 kbytes) {
    u8* block = s_lc_block_map;
    void* ptr = NULL;
    s32 i;

    for (i = 0; i < AV_LC_BLOCK_COUNT; i++, block++) {
        if (*block == AV_LC_BLOCK_FREE) {
            s32 j = i + 1;
            u32 left = kbytes - 1;
            u8* next = &s_lc_block_map[j];

            while (left != 0 && j < AV_LC_BLOCK_COUNT) {
                if (*next != AV_LC_BLOCK_FREE) {
                    break;
                }
                left--;
                next++;
                j++;
            }
            if (left == 0) {
                u32 k;

                ptr = s_lc_base + i * AV_LC_BLOCK_SIZE;
                for (k = 0; k < kbytes; k++) {
                    s_lc_block_map[i + k] = (u8)(kbytes - k);
                }
                break;
            }
        }
    }
    if (ptr == NULL) {
        GAME_PANIC_AT("avsystem.c", 158, "\n\n... Not enough Locked Cache.\n");
    }
    return ptr;
}

/* Number of free 1 KB blocks of the locked cache. */
/* @orig main 0x8007048C */
s32 av_lc_get_free_kbytes(void) {
    s32 used = 0;
    s32 i;

    for (i = 0; i < AV_LC_BLOCK_COUNT; i++) {
        if (s_lc_block_map[i] != AV_LC_BLOCK_FREE) {
            used++;
        }
    }
    return AV_LC_BLOCK_COUNT - used;
}

/* Memory set-up: with more than 24 MB (development hardware) the memory above 24 MB becomes the
 * extended memory (g_av_ext_mem_lo .. g_av_ext_mem_hi), taken from the top of the arena or, with
 * s_ext_mem_above_sim, above the simulated memory size. Then sets the mathutil constants. */
/* @orig main 0x80070538 */
void av_init_memory(void) {
    void* arena_lo = OSGetArenaLo();
    u8* arena_hi = OSGetArenaHi();
    u32 sim_size;
    u32 mem_size;

    g_av_ext_mem_hi = NULL;
    g_av_ext_mem_lo = NULL;
    sim_size = OSGetConsoleSimulatedMemSize();
    if (s_no_ext_mem == 0 && sim_size > 0x1800000) {
        mem_size = OSGetPhysicalMemSize();
    } else {
        mem_size = 0x1800000;
    }
    if (mem_size > 0x1800000) {
        g_av_flags |= AV_FLAG_EXT_MEM;
        if (s_ext_mem_above_sim == 0) {
            g_av_ext_mem_hi = arena_hi;
            g_av_flags |= AV_FLAG_EXT_MEM_IN_ARENA;
            arena_hi -= sim_size - 0x1800000;
            g_av_ext_mem_lo = arena_hi;
        } else {
            g_av_ext_mem_lo = arena_hi;
            g_av_ext_mem_hi = arena_hi + (mem_size - sim_size);
        }
    }
    s_mem_config_open = FALSE;
    (void)s_mem_config_open; /* port: only the stripped set-up functions read it */
    OSSetArenaLo(arena_lo);
    OSSetArenaHi(arena_hi);
    av_init_mathutil_consts();
}

/* Chooses the render mode of the TV format (progressive NTSC on request), adjusts it for overscan
 * into g_render_mode_obj and configures the video with it. */
/* @orig main 0x80070620 */
void av_init_render_mode(s32 progressive) {
    switch ((s32)VIGetTvFormat()) {
        case VI_NTSC:
            if (progressive) {
                g_render_mode = &GXNtsc480Prog;
            } else {
                g_render_mode = &GXNtsc480IntDf;
            }
            break;
        case VI_PAL:
            g_render_mode = &GXPal528IntDf;
            break;
        case VI_MPAL:
            g_render_mode = &GXMpal480IntDf;
            break;
        default:
            GAME_PANIC_AT("avsystem.c", 343, "init_system: invalid TV format\n");
            break;
    }
    GXAdjustForOverscan(g_render_mode, &g_render_mode_obj, 0, 16);
    g_render_mode = &g_render_mode_obj;
    VIConfigure(g_render_mode);
    s_deflicker = TRUE;
}

/* Switches the display copy filter between the deflicker one (GXNtsc480IntDf) and none
 * (GXNtsc480Int). */
/* @orig main 0x80070704 */
void av_set_deflicker(s32 on) {
    GXRenderModeObj* mode;

    if (on != s_deflicker) {
        s_deflicker = (u8)on;
        mode = &GXNtsc480Int;
        if (s_deflicker) {
            mode = &GXNtsc480IntDf;
        }
        GXSetCopyFilter(mode->aa, mode->sample_pattern, GX_TRUE, mode->vfilter);
    }
}

/* One external frame buffer only (always single-buffered); must be set before av_init_gx. */
/* @orig main 0x8007075C */
void av_set_single_xfb(s32 enable) {
    if (enable) {
        g_av_flags |= AV_FLAG_SINGLE_XFB | AV_FLAG_NO_XFB_SWAP;
    }
}

/* GX and video start-up: allocates the external frame buffers and the GX FIFO(s) (`fifo_size` bytes
 * each; a second one with `double_fifo`), initialises GX, the viewport, scissor and display copy for
 * the render mode, the pixel format (RGBA6 with destination alpha and dither when `dst_alpha`, else
 * RGB8), clears the frame buffers and shows the first one. */
/* @orig main 0x80070774 */
void av_init_gx(s32 double_fifo, u32 fifo_size, s32 dst_alpha) {
    /* the frame buffers are big enough for 528 lines (PAL) of the padded width, 2 bytes a pixel */
    u32 xfb_size = (u32)((u16)((g_render_mode->fbWidth + 15) & ~15) * 528) * 2;
    u32 flush_size;
    void* xfb_0;
    void* xfb_1 = NULL;
    void* fifo_base;

    xfb_0 = av_arena_alloc(xfb_size);
    flush_size = (xfb_size + 31) & ~31u;
    DCFlushRange(xfb_0, flush_size);
    if (!(g_av_flags & AV_FLAG_SINGLE_XFB)) {
        xfb_1 = av_arena_alloc(xfb_size);
        DCFlushRange(xfb_1, flush_size);
    }
    fifo_base = av_arena_alloc(fifo_size);
    s_fifo_size = fifo_size;
    g_av_frame_buffers->fifo[0] = GXInit(fifo_base, fifo_size);
    if (double_fifo) {
        g_av_flags |= AV_FLAG_DOUBLE_FIFO;
        g_av_frame_buffers->fifo[1] = &s_fifo_obj_2;
        fifo_base = av_arena_alloc(fifo_size);
        GXInitFifoBase(&s_fifo_obj_2, fifo_base, fifo_size);
        GXInitFifoPtrs(&s_fifo_obj_2, fifo_base, fifo_base);
    }
    g_av_frame_buffers->xfb[0] = xfb_0;
    if (g_av_flags & AV_FLAG_SINGLE_XFB) {
        g_av_frame_buffers->xfb[1] = xfb_0;
    } else {
        g_av_frame_buffers->xfb[1] = xfb_1;
    }
    g_av_frame_buffers->xfb_next = g_av_frame_buffers->xfb[1];
    g_av_frame_buffers->flip_count = 0;
    g_av_frame_buffers->xfb_index = 0;
    gxutil_init();
    GXSetViewport(0.0f, 0.0f, (f32)g_render_mode->fbWidth, (f32)g_render_mode->efbHeight, 0.0f, 1.0f);
    gxutil_set_scissor(0, 0, g_render_mode->fbWidth, g_render_mode->efbHeight); /* gxutil: GXSetScissor */
    gxutil_set_disp_copy_src(0, 0, g_render_mode->fbWidth, g_render_mode->efbHeight); /* gxutil: GXSetDispCopySrc */
    gxutil_set_disp_copy_dst(g_render_mode->fbWidth, g_render_mode->xfbHeight);       /* gxutil: GXSetDispCopyDst */
    GXSetDispCopyYScale((f32)g_render_mode->xfbHeight / (f32)g_render_mode->efbHeight);
    GXSetCopyFilter(g_render_mode->aa, g_render_mode->sample_pattern, GX_TRUE, g_render_mode->vfilter);
    if (dst_alpha) {
        GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);
        GXSetDither(GX_TRUE);
        GXSetDstAlpha(GX_TRUE, 0);
    } else {
        GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
        GXSetDither(GX_FALSE);
    }
    {
        GXColor clear_color = {0x00, 0x00, 0x00, 0x00}; /* main.dol 0x801A7918 */

        gxutil_set_copy_clear(clear_color, 0xFFFFFF);
    }
    GXCopyDisp(g_av_frame_buffers->xfb[0], GX_TRUE);
    GXCopyDisp(g_av_frame_buffers->xfb[1], GX_FALSE);
    GXCopyDisp(g_av_frame_buffers->xfb[0], GX_FALSE);
    GXSetDispCopyGamma(GX_GM_1_0);
    VIConfigure(g_render_mode);
    VISetNextFrameBuffer(xfb_0);
    VIFlush();
    VIWaitForRetrace();
    /* bit 0 of the TV mode: non-interlaced */
    if (g_render_mode->viTVmode & 1) {
        VIWaitForRetrace();
    }
}

/* The constants of the mathutil block (g_mtxa points at its start). */
/* @orig main 0x80070A58 */
static void av_init_mathutil_consts(void) {
    MathutilScratch* s = (MathutilScratch*)(void*)g_mtxa;

    s->zero = 0.0f;
    s->one = 1.0f;
    s->half = 0.5f;
    s->one_and_half = 1.5f;
    s->minus_one = -1;
    s->ps_consts[0] = 0;
    s->ps_consts[1] = 1;
    s->ps_consts[2] = 1;
    s->ps_consts[3] = 0;
}

/* Matrix A = matrix B = identity, and a matrix stack of `depth` matrices in the locked cache (when
 * `use_lc` and the locked cache is on) or in the arena. */
/* @orig main 0x80070AC0 */
void av_init_mtx_stack(s32 depth, s32 use_lc) {
    MathutilScratch* s;

    if (depth == 0) {
        GAME_PANIC_AT("avsystem.c", 514, "Matrix Stack is 0.\nnot support system.\n");
    }
    mathutil_mtxA_from_identity();
    mathutil_mtxA_to_mtxB();
    if (use_lc && !(g_av_flags & AV_FLAG_LOCKED_CACHE)) {
        use_lc = 0;
    }
    s = (MathutilScratch*)(void*)g_mtxa;
    if (use_lc) {
        s->mtx_stack_base = av_lc_alloc((u32)(depth * sizeof(Mtx) + (AV_LC_BLOCK_SIZE - 1)) >> 10);
    } else {
        s->mtx_stack_base = av_arena_alloc((u32)(depth * sizeof(Mtx)));
    }
    s->mtx_stack_top = s->mtx_stack_base + depth;
}

/* Takes `size` bytes (rounded up to 32) from the top or the bottom of the arena. */
/* @orig main 0x80070CF8 */
static void* av_arena_alloc(u32 size) {
    void* ptr;

    size = (size + 31) & ~31u;
    if (s_arena_alloc_from_hi) {
        ptr = (u8*)OSGetArenaHi() - size;
        OSSetArenaHi(ptr);
    } else {
        ptr = OSGetArenaLo();
        OSSetArenaLo((u8*)ptr + size);
    }
    return ptr;
}
