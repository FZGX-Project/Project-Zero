/* main.c - main.dol main.c: game_main, the start-up of the console libraries and of the AV engine,
 * the start-up logo screen, the start of the main program (main.rel), and the disc error screen
 * that is shown while a disc read waits. */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "dol/main.h"
#include "dol/avfile.h"
#include "dol/mmu.h"
#include "dol/main_data.h"
#include "dol/screen.h"
#include "dol/mathutil.h"
#include "dol/screen2d.h"
#include "dol/gxutil.h"
#include "main/_prolog.h"
#include "dol/lcmem.h"
/* clang-format on */

/* OSGetResetCode() after a reset with the reset button (hot reset). */
#define MAIN_RESET_CODE_HOT 0x80000000u

/* The start-up logo image: 640x480 texels, GX_TF_CMPR (4 bits per texel). */
#define BOOT_LOGO_WIDTH 640
#define BOOT_LOGO_HEIGHT 480
#define BOOT_LOGO_IMAGE_SIZE (BOOT_LOGO_WIDTH * BOOT_LOGO_HEIGHT / 2)

/* Bytes of the system font data and of the work memory OSLoadFont needs (ANSI / Shift-JIS font). */
#define DVDERR_FONT_DATA_SIZE_ANSI 0x10120
#define DVDERR_FONT_TEMP_SIZE_ANSI 0x3000
#define DVDERR_FONT_DATA_SIZE_SJIS 0x90EE4
#define DVDERR_FONT_TEMP_SIZE_SJIS 0x4D000

/* Glyphs of the disc error screen: 24x24 texel I4 images. */
#define DVDERR_GLYPH_SIZE 24
#define DVDERR_GLYPH_IMAGE_SIZE (DVDERR_GLYPH_SIZE * DVDERR_GLYPH_SIZE / 2)
#define DVDERR_GLYPH_STRIDE 6 /* OSGetFontTexel stride for the 24 texel wide images */
#define DVDERR_GLYPH_MAX 128

/* Buttons held together on a controller (for more than 30 frames) to reset from the disc error
 * screen. */
#define DVDERR_RESET_BUTTONS (PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_START)

/* The messages of the disc error screen (rows of s_dvderr_message_table). */
enum {
    DVDERR_MSG_NONE = -1,  /* no message: the drive is idle */
    DVDERR_MSG_COVER_OPEN, /* DVD_STATE_COVER_OPEN */
    DVDERR_MSG_NO_DISK,    /* DVD_STATE_NO_DISK */
    DVDERR_MSG_WRONG_DISK, /* DVD_STATE_WRONG_DISK */
    DVDERR_MSG_RETRY,      /* DVD_STATE_RETRY */
    DVDERR_MSG_FATAL,      /* DVD_STATE_FATAL_ERROR */
    DVDERR_MSG_READING,    /* busy after one of the above */
    DVDERR_MSG_NUM
};

/* A message: its lines, drawn centred one below the other. */
typedef struct DvdErrMessage {
    /* 0x00 */ const char* const* lines;
    /* 0x04 */ s32 count;
} DvdErrMessage; /* size = 0x8 (console) */

/* A character of the messages, rendered from the system font at start-up. */
typedef struct DvdErrGlyph {
    /* 0x00 */ void* image; /* DVDERR_GLYPH_IMAGE_SIZE bytes, GX_TF_I4 */
    /* 0x04 */ u16 code;    /* the character: 1 byte, or a Shift-JIS pair read big-endian */
    /* 0x06 */ u16 width;   /* advance width in texels */
} DvdErrGlyph;              /* size = 0x8 (console) */

/* lbl_80121EC0, lbl_80121ED8, lbl_80121EFC (table s_dvderr_cover_open_lines) */
static const char* const s_dvderr_cover_open_lines[] = {
    "The Disc Cover is open.",
    "If you want to continue the game,",
    "please close the Disc Cover.",
};
/* lbl_80121F28, lbl_80121F38 (table s_dvderr_no_disk_lines) */
static const char* const s_dvderr_no_disk_lines[] = {
    "Please insert",
    "the F-ZERO GX Game Disc.",
};
/* the same strings (table s_dvderr_wrong_disk_lines) */
static const char* const s_dvderr_wrong_disk_lines[] = {
    "Please insert",
    "the F-ZERO GX Game Disc.",
};
/* lbl_80121F54, lbl_801A63E8 (""), lbl_80121F78, lbl_80121F84, lbl_80121FB0 (table s_dvderr_retry_lines) */
static const char* const s_dvderr_retry_lines[] = {
    "The Game Disc could not be read.",
    "",
    "Please read",
    "the Nintendo GameCube Instruction Booklet",
    "for more information.",
};
/* lbl_80121FDC, lbl_801A63E8 (""), lbl_80121FF4, lbl_80121F84, lbl_80122014 (table s_dvderr_fatal_lines) */
static const char* const s_dvderr_fatal_lines[] = {
    "An error has occurred.",
    "",
    "Turn the power off and refer to",
    "the Nintendo GameCube Instruction Booklet",
    "for further instructions.",
};
/* lbl_80122044 (table s_dvderr_reading_lines) */
static const char* const s_dvderr_reading_lines[] = {
    "Reading the Game Disc.",
};

/* s_dvderr_message_table */
static const DvdErrMessage s_dvderr_message_table[DVDERR_MSG_NUM] = {
    {s_dvderr_cover_open_lines, 3},
    {s_dvderr_no_disk_lines, 2},
    {s_dvderr_wrong_disk_lines, 2},
    {s_dvderr_retry_lines, 5},
    {s_dvderr_fatal_lines, 5},
    {s_dvderr_reading_lines, 1},
};

/* port: a black GX_TF_CMPR image (all blocks zero): the fallback when the application could not read the
 * logo from the user's sys/main.dol (main.h). */
static _Alignas(32) u8 s_boot_logo_placeholder[BOOT_LOGO_IMAGE_SIZE];

/* g_boot_logo_image (main.dol .sdata 0x801A63D0 -> .data 0x80095EC0): see main.h. */
const void* g_boot_logo_image = s_boot_logo_placeholder;
/* s_boot_logo_tex */
static GXTexObj s_boot_logo_tex;
/* s_dvderr_glyphs */
static DvdErrGlyph s_dvderr_glyphs[DVDERR_GLYPH_MAX];
/* s_boot_pad_init_count: boot_init_pad ran (count). */
static u8 s_boot_pad_init_count;
/* g_reboot_flags (declared in dol/main_data.h) */
u8 g_reboot_flags[4];
/* g_rand_seed (declared in dol/main_data.h; main.dol .sdata 0x801A63C0, the first .sdata object, right before
 * main.c's): only main.rel and the menu modules use it, so no unit owns it by the heuristics; defined here with its
 * initial value. */
u32 g_rand_seed = 1;
/* g_language */
s32 g_language;
/* g_lc_work */
void* g_lc_work;
/* s_dvderr_in_wait_func: the wait function of the disc error screen is running. */
static u8 s_dvderr_in_wait_func;
/* s_dvderr_reset_hold: frames the reset buttons were held (DVDERR_RESET_HOLD_SWITCH after the reset switch was
 * released). */
static u8 s_dvderr_reset_hold;
/* s_dvderr_reset_hold after a press and release of the reset switch: above any count, so the console resets at once. */
#define DVDERR_RESET_HOLD_SWITCH 0xFF
/* s_dvderr_reset_pressed: the reset switch was pressed. */
static u8 s_dvderr_reset_pressed;
/* s_dvderr_read_busy: a dvderr_read is in progress. */
static s8 s_dvderr_read_busy;
/* s_dvderr_skip_func */
static DvdErrSkipFunc s_dvderr_skip_func;
/* s_dvderr_wait_func */
static DvdErrFunc s_dvderr_wait_func;
/* s_dvderr_end_func */
static DvdErrFunc s_dvderr_end_func;
/* s_dvderr_begin_func */
static DvdErrFunc s_dvderr_begin_func;
/* s_dvderr_glyph_count: glyphs in s_dvderr_glyphs. */
static s16 s_dvderr_glyph_count;
/* s_dvderr_message_count: messages in s_dvderr_messages. */
static s32 s_dvderr_message_count;
/* s_dvderr_messages */
static const DvdErrMessage* s_dvderr_messages;

/* The file's own functions, in address order. */
static void boot_init(void);
static void boot_init_render_state(void);
static void boot_init_lc_work(void);
static void boot_restore_reboot_flags(void);
static void boot_load_string_table(void);
static void boot_init_pad(void);
static void boot_run_program(void);
static void boot_show_logo(void);
static void boot_init_logo_texture(GXTexObj* tex);
static void boot_draw_logo(GXTexObj* tex);
static void dvderr_set_draw_state(void);
static void dvderr_draw_text(const char* text, f32 x, f32 y, f32 z);
static BOOL dvderr_is_sjis_lead(const char* c);
static void dvderr_read_callback(s32 result, DVDFileInfo* file_info);
static void dvderr_init(void);
static void dvderr_check_reset(void);

/* The glyph of character `code`, NULL if the messages have no such character. */
static inline DvdErrGlyph* dvderr_find_glyph(u32 code) {
    DvdErrGlyph* glyph = s_dvderr_glyphs;
    s32 n;

    for (n = s_dvderr_glyph_count; n > 0; n--, glyph++) {
        if (glyph->code == code) {
            return glyph;
        }
    }
    return NULL;
}

/* The program's entry point (main). */
/* @orig main 0x800055E0 */
void game_main(void) {
    if (OSGetResetCode() == MAIN_RESET_CODE_HOT) {
        boot_restore_reboot_flags();
    }
    /* port: the console writes "rfi" (0x4C000064) over the exception vectors 0x200 (machine check),
     * 0x300 (DSI), 0x400 (ISI), 0x600 (alignment), 0x700 (program), 0xC00 (system call),
     * 0xD00 (trace), 0x1000, 0x1100, 0x1200 and 0x1300, so that these exceptions return at once */
    PORT_NOTE("exception vector patches removed");
    g_language = 0;
    boot_init();
    boot_run_program();
}

/* Starts the console libraries and the AV engine, shows the logo screen, loads the string table. */
/* @orig main 0x80005660 */
static void boot_init(void) {
    OSInit();
    DVDInit();
    avfile_init();
    avfile_set_read_func(dvderr_read);
    VIInit();
    mathutil_init();
    av_init_locked_cache(1);
    av_set_single_xfb(1);
    av_set_single_buffer(1);
    av_init_memory();
    mmu_init();
    if (OSGetResetCode() == MAIN_RESET_CODE_HOT && OSGetProgressiveMode() != 0) {
        av_init_render_mode(1);
    } else {
        av_init_render_mode(0);
    }
    av_init_gx(1, 0xC0000, 1);
    av_init_draw();
    screen2d_init();
    screen2d_set_height(480.0f);
    av_init_mtx_stack(32, 1);
    boot_init_render_state();
    boot_init_lc_work();
    boot_init_pad();
    dvderr_init();
    boot_show_logo();
    boot_load_string_table();
}

/* Default perspective, Z compare before texturing, alpha blending, alpha test (> 0), no destination
 * alpha, black screen fade at alpha 0. */
/* @orig main 0x80005738 */
static void boot_init_render_state(void) {
    GXColor black = {0x00, 0x00, 0x00, 0x00}; /* lbl_801A7900 */

    gxutil_set_perspective(55.0f, 1.3333334f, 0.1f, 90000.0f);
    gxutil_set_z_comp_loc(GX_TRUE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GXSetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_GREATER, 0);
    GXSetDstAlpha(GX_FALSE, 0);
    screen_init_clear_color();
    screen2d_set_fade_color(black);
    screen2d_set_fade_alpha(0.0f);
}

/* Reserves 3 KB of the locked cache for main.rel (g_lc_work). */
/* @orig main 0x800057CC */
static void boot_init_lc_work(void) {
    g_lc_work = av_lc_alloc(3);
    lcmem_init();
}

/* After a hot reset: takes back the bytes main.rel left in the OS save region (g_reboot_flags). */
/* @orig main 0x800057F8 */
static void boot_restore_reboot_flags(void) {
    void* start;
    void* end;

    OSGetSaveRegion(&start, &end);
    if (start == NULL || end == NULL) {
        memset(g_reboot_flags, 0, sizeof(g_reboot_flags));
    } else {
        memcpy(g_reboot_flags, start, sizeof(g_reboot_flags));
    }
}

/* Loads the string table of the modules' symbol names ("fze.str") for OSLink. */
/* @orig main 0x80005858 */
static void boot_load_string_table(void) {
    DVDFileInfo file_info;
    u32 size;
    void* buf;

    if (DVDOpen("fze.str", &file_info)) {
        size = (file_info.length + 31) & ~31u;
        buf = OSAllocFromArenaHi(size, 32);
        if (dvderr_read(&file_info, buf, (s32)size, 0) != 0) {
            OSSetStringTable(buf);
        }
        DVDClose(&file_info);
    }
}

/* Starts the controllers (once). */
/* @orig main 0x800058D8 */
static void boot_init_pad(void) {
    if (s_boot_pad_init_count == 0) {
        PADInit();
        PADSetAnalogMode(PAD_MODE_3);
        steer_init();
        s_boot_pad_init_count++;
    }
}

/* Starts the main program. On the console: reads the loader module "fze.sample.rel" into a block of
 * its size rounded up to 32 bytes plus 32..1024 bytes ((OSGetTick() & 31) + 1) * 32, so that the
 * program lands at a different address each time) taken from the top of the arena, links it
 * (OSLink, no separate .bss), calls its _prolog, which decrypts and links the main program
 * (enemy_line/line__.bin -> main.rel) and returns main.rel's _prolog, unlinks the loader and calls
 * lcmem_fill(loader, (u8)block size, 0) - value and size are swapped, so nothing is cleared -, gives
 * the block back (OSSetArenaHi) and calls the returned entry point. */
/* @orig main 0x8000591C */
static void boot_run_program(void) {
    void* arena_hi = OSGetArenaHi();

    /* port: main.rel is part of the executable (decrypted by the extractor at installation); there
     * is no loader module to read, link, call or unlink */
    PORT_NOTE("fze.sample.rel loader replaced by a direct call of main.rel's _prolog");
    OSSetArenaHi(arena_hi);
    main_prolog();
}

/* Shows the "Nintendo / SEGA" logo screen for 5 frames between pauses. */
/* @orig main 0x80005A08 */
static void boot_show_logo(void) {
    void* arena_lo = OSGetArenaLo();
    void* arena_hi = OSGetArenaHi();
    s32 i;

    boot_init_logo_texture(&s_boot_logo_tex);
    for (i = 0; i < 20; i++) {
        boot_burn_time();
    }
    for (i = 0; i < 5; i++) {
        av_end_frame();
        boot_draw_logo(&s_boot_logo_tex);
        boot_burn_time();
        boot_burn_time();
        av_wait_draw_done();
        av_swap_buffers();
    }
    for (i = 0; i < 20; i++) {
        boot_burn_time();
    }
    /* port: on the console the logo stays on screen long after its 5 frames: its single frame buffer
     * keeps showing it through these busy loops and through boot_load_string_table and the loader
     * module's disc reads, decryption and linking of the main program (boot_run_program), until
     * main.rel shows its first picture. The port has no busy loops and no loader, so the platform
     * layer keeps presenting it for the measured difference (dolphin/vi.h; 0 in deterministic runs). */
    VIHoldBootLogo();
    OSSetArenaLo(arena_lo);
    OSSetArenaHi(arena_hi);
}

/* Sets up the start-up logo texture (640 x 480, compressed) for boot_show_logo. */
/* @orig main 0x80005AD0 */
static void boot_init_logo_texture(GXTexObj* tex) {
    GXInitTexObj(tex, g_boot_logo_image, BOOT_LOGO_WIDTH, BOOT_LOGO_HEIGHT, GX_TF_CMPR, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInvalidateTexAll();
}

/* Draws the logo texture over the whole 640x480 screen. */
/* @orig main 0x80005B10 */
static void boot_draw_logo(GXTexObj* tex) {
    GXColor color = {0x00, 0xFF, 0x00, 0xFF}; /* lbl_801A6E58 */
    GXColor fog_color = {0x00, 0x00, 0x00, 0x00}; /* lbl_801A7908 */
    Mtx44 proj;
    f32 center_x = 320.0f;
    f32 center_y = 240.0f;
    f32 x0;
    f32 x1;
    f32 y0;
    f32 y1;

    gxutil_reset_vtx_desc_cache();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    gxutil_reset_vtx_desc_cache();
    gxutil_set_num_chans(0);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_MODULATE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_C1);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_A0, GX_CA_TEXA, GX_CA_A1);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_CLAMP, GX_AF_NONE);
    GXSetTevColor(GX_TEVREG0, color);
    gxutil_set_z_mode(GX_TRUE, GX_LESS, GX_TRUE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GXSetFog(GX_FOG_NONE, 0.0f, 100.0f, 0.0f, 100.0f, fog_color);
    gxutil_set_cull_mode(GX_CULL_BACK);
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    C_MTXOrtho(proj, 0.0f, 480.0f, 0.0f, 640.0f, 0.0f, 20000.0f);
    gxutil_set_projection(proj, GX_ORTHOGRAPHIC);
    color.r = 0xFF;
    color.g = 0xFF;
    color.b = 0xFF;
    color.a = 0xFF;
    GXSetTevColor(GX_TEVREG0, color);
    color.r = 0x00;
    color.g = 0x00;
    color.b = 0x00;
    color.a = 0x00;
    GXSetTevColor(GX_TEVREG1, color);
    gxutil_load_tex_obj(tex, GX_TEXMAP0);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    x0 = (f32)(center_x - 320.0);
    y0 = (f32)(center_y - 240.0);
    x1 = (f32)(320.0 + center_x);
    y1 = (f32)(240.0 + center_y);
    GXPosition3f32(x0, y0, -0.5f);
    GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(x1, y0, -0.5f);
    GXTexCoord2f32(1.0f, 0.0f);
    GXPosition3f32(x1, y1, -0.5f);
    GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(x0, y1, -0.5f);
    GXTexCoord2f32(0.0f, 1.0f);
    GXEnd(); /* port: inline no-op on the console; the port's renderer submits the quad here */
}

/* Burns CPU time (title module and logo screen). The console runs 50 rounds of twice: 200 stores to
 * a variable through the uncached mirror (lbl_801A66D0), 1900 x 7 integer additions, 1900 x (2 IBAT
 * reads + 2 paired-single subtractions) - several milliseconds per call. */
/* @orig main 0x80005E0C */
void boot_burn_time(void) {
    /* port: nothing to wait for natively */
    PORT_NOTE("CPU busy loop removed");
}

/* GX state for the text of the disc error screen: one textured stage modulated by white, Z always,
 * blending, orthographic 640x480 projection (near 0, far 100). */
/* @orig main 0x80005EDC */
static void dvderr_set_draw_state(void) {
    GXColor color = {0x00, 0xFF, 0x00, 0xFF}; /* lbl_801A6E98 */
    Mtx44 proj;

    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    gxutil_set_num_chans(0);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_MODULATE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_C1);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_A0, GX_CA_TEXA, GX_CA_A1);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_CLAMP, GX_AF_NONE);
    GXSetTevColor(GX_TEVREG0, color);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_fog(GX_FOG_NONE, 0.0f, 100.0f);
    gxutil_set_cull_mode(GX_CULL_BACK);
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    C_MTXOrtho(proj, 0.0f, 480.0f, 0.0f, 640.0f, 0.0f, 100.0f);
    gxutil_set_projection(proj, GX_ORTHOGRAPHIC);
    color.r = 0xFF;
    color.g = 0xFF;
    color.b = 0xFF;
    color.a = 0xFF;
    GXSetTevColor(GX_TEVREG0, color);
    color.r = 0x00;
    color.g = 0x00;
    color.b = 0x00;
    color.a = 0x00;
    GXSetTevColor(GX_TEVREG1, color);
}

/* Draws `text` with its top left corner at (x, y), depth -z, with the glyphs made by dvderr_init;
 * characters without a glyph are skipped, a space advances 8 texels. */
/* @orig main 0x800060D8 */
static void dvderr_draw_text(const char* text, f32 x, f32 y, f32 z) {
    GXTexObj tex;
    f64 bottom = 24.0 + y;
    f32 depth = -z;

    while (*text != '\0') {
        u32 code;
        DvdErrGlyph* glyph;
        f32 right;
        f32 y1;

        if (dvderr_is_sjis_lead(text)) {
            code = read_be_u16(text);
            text += 2;
        } else {
            code = (u8)*text;
            text += 1;
        }
        if (code == ' ') {
            x = (f32)(x + 8.0);
            continue;
        }
        glyph = dvderr_find_glyph(code);
        if (glyph == NULL) {
            continue;
        }
        GXInitTexObj(&tex, glyph->image, DVDERR_GLYPH_SIZE, DVDERR_GLYPH_SIZE, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GXInvalidateTexAll();
        gxutil_load_tex_obj(&tex, GX_TEXMAP0);
        y1 = (f32)bottom;
        right = x + (f32)glyph->width;
        GXBegin(GX_QUADS, GX_VTXFMT7, 4);
        GXPosition3f32(x, y, depth);
        GXTexCoord2f32(0.0f, 0.0f);
        GXPosition3f32(right, y, depth);
        GXTexCoord2f32((f32)(glyph->width / 24.0), 0.0f);
        GXPosition3f32(right, y1, depth);
        GXTexCoord2f32((f32)(glyph->width / 24.0), 1.0f);
        GXPosition3f32(x, y1, depth);
        GXTexCoord2f32(0.0f, 1.0f);
        GXEnd(); /* port: inline no-op on the console; draws the quad while its glyph is bound */
        x = x + (f32)glyph->width;
    }
}

/* Non-zero if `c` is the first byte of a 2-byte (Shift-JIS) character. */
/* @orig main 0x80006334 */
static BOOL dvderr_is_sjis_lead(const char* c) { return ((u8)*c >> 7) & 1; }

/* Completion callback of dvderr_read: ends the wait (s_dvderr_read_busy) unless the read failed fatally. */
/* @orig main 0x80006340 */
static void dvderr_read_callback(s32 result, DVDFileInfo* file_info) {
    (void)file_info;
    if (result != DVD_RESULT_FATAL_ERROR) {
        s_dvderr_read_busy = 0;
    }
}

/* Reads `length` bytes at `offset` of the file and waits for the end, showing the disc error screen
 * meanwhile when needed. Returns the file's length. (avfile's read function, also used directly by
 * main.rel.) */
/* @orig main 0x80006354 */
s32 dvderr_read(DVDFileInfo* file_info, void* addr, s32 length, s32 offset) {
    s_dvderr_read_busy = 1;
    DVDReadAsyncPrio(file_info, addr, length, offset, dvderr_read_callback, 2);
    while (s_dvderr_read_busy != 0) {
        dvderr_check();
        /* port: safe point - dvderr_read_callback runs as a posted event; dvderr_check reaches none
         * when the skip function returns non-zero (main.rel's skip function never does) */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    return (s32)file_info->length;
}

/* Renders the characters of all messages from the system font into glyph textures (the font itself
 * is only borrowed from the top of the arena) and installs the reset check as wait function. */
/* @orig main 0x800063AC */
static void dvderr_init(void) {
    void* arena_hi;
    void* font_data;
    void* font_temp;
    s32 msg;

    /* the same table for both encodings in this version */
    if (OSGetFontEncode() == OS_FONT_ENCODE_SJIS) {
        s_dvderr_message_count = DVDERR_MSG_NUM;
        s_dvderr_messages = s_dvderr_message_table;
    } else {
        s_dvderr_message_count = DVDERR_MSG_NUM;
        s_dvderr_messages = s_dvderr_message_table;
    }
    arena_hi = OSGetArenaHi();
    if (OSGetFontEncode() == OS_FONT_ENCODE_SJIS) {
        font_data = OSAllocFromArenaHi(DVDERR_FONT_DATA_SIZE_SJIS, 32);
        font_temp = OSAllocFromArenaHi(DVDERR_FONT_TEMP_SIZE_SJIS, 32);
    } else {
        font_data = OSAllocFromArenaHi(DVDERR_FONT_DATA_SIZE_ANSI, 32);
        font_temp = OSAllocFromArenaHi(DVDERR_FONT_TEMP_SIZE_ANSI, 32);
    }
    OSLoadFont(font_data, font_temp);
    for (msg = 0; msg < s_dvderr_message_count; msg++) {
        const DvdErrMessage* message = &s_dvderr_messages[msg];
        s32 line;

        for (line = 0; line < message->count; line++) {
            const char* p = message->lines[line];
            s32 count = s_dvderr_glyph_count;
            u32 code;

            while ((code = (u8)*p) != 0) {
                const char* start = p;
                DvdErrGlyph* glyph;
                s32 i;
                s32 width;

                if (code & 0x80) {
                    code = read_be_u16(p);
                    p += 2;
                } else {
                    p += 1;
                }
                if (code == ' ') {
                    continue;
                }
                glyph = s_dvderr_glyphs;
                for (i = 0; i < count; i++, glyph++) {
                    if (glyph->code == code) {
                        break;
                    }
                }
                if (i < count) {
                    continue;
                }
                glyph->code = (u16)code;
                glyph->image = OSAllocFromArenaLo(DVDERR_GLYPH_IMAGE_SIZE, 32);
                OSGetFontTexel(start, glyph->image, 0, DVDERR_GLYPH_STRIDE, &width);
                DCStoreRange(glyph->image, DVDERR_GLYPH_IMAGE_SIZE);
                count++;
                glyph->width = (u16)width;
            }
            s_dvderr_glyph_count = (s16)count;
        }
    }
    OSSetArenaHi(arena_hi);
    dvderr_set_wait_func(dvderr_check_reset);
    dvderr_set_skip_func(NULL);
}

/* Waits while the drive reports a problem, showing the matching message (and calling the begin/end
 * functions around it); returns at once when the skip function says so or the drive is idle. */
/* @orig main 0x8000659C */
void dvderr_check(void) {
    s32 status;
    s32 message;
    BOOL shown;
    BOOL done;

    if (s_dvderr_skip_func != NULL && s_dvderr_skip_func() != 0) {
        return;
    }
    message = DVDERR_MSG_NONE;
    shown = FALSE;
    do {
        status = DVDGetDriveStatus();
        if (status != DVD_STATE_FATAL_ERROR) {
            s_dvderr_in_wait_func = TRUE;
            s_dvderr_wait_func();
            s_dvderr_in_wait_func = FALSE;
        }
        switch (status) {
            case DVD_STATE_NO_DISK:
                message = DVDERR_MSG_NO_DISK;
                break;
            case DVD_STATE_COVER_OPEN:
                message = DVDERR_MSG_COVER_OPEN;
                break;
            case DVD_STATE_WRONG_DISK:
                message = DVDERR_MSG_WRONG_DISK;
                break;
            case DVD_STATE_RETRY:
                message = DVDERR_MSG_RETRY;
                break;
            case DVD_STATE_FATAL_ERROR:
                message = DVDERR_MSG_FATAL;
                break;
            case DVD_STATE_END:
                message = DVDERR_MSG_NONE;
                break;
            default:
                /* message keeps its value otherwise */
                if (shown) {
                    message = DVDERR_MSG_READING;
                }
                break;
        }
        if (message >= 0) {
            if (!shown) {
                if (s_dvderr_begin_func != NULL) {
                    s_dvderr_begin_func();
                }
                shown = TRUE;
            }
            screen_set_clear_color_black();
            if (message >= 0) {
                const DvdErrMessage* lines;
                s32 i;

                dvderr_set_draw_state();
                lines = &s_dvderr_messages[message];
                for (i = 0; i < lines->count; i++) {
                    const char* p = lines->lines[i];
                    s32 width = 0;

                    /* width of the line without a final full stop / comma (Shift-JIS) */
                    while (*p != '\0') {
                        u32 code;

                        if (strcmp(p, "\x81\x42") == 0 || strcmp(p, "\x81\x41") == 0) {
                            break;
                        }
                        code = (u8)*p;
                        if (code & 0x80) {
                            code = read_be_u16(p);
                            p += 2;
                        } else {
                            p += 1;
                        }
                        if (code == ' ') {
                            width = (s32)(width + 8.0);
                        } else {
                            DvdErrGlyph* glyph = dvderr_find_glyph(code);

                            if (glyph != NULL) {
                                width += glyph->width;
                            }
                        }
                    }
                    dvderr_draw_text(lines->lines[i], (f32)(320.0 - 0.5 * (f64)width),
                                     (f32)(240.0 - 0.5 * (24.0 * (f64)lines->count) + 24.0 * (f64)i), 10.0f);
                }
            }
            av_wait_draw_done();
            av_swap_buffers();
            av_end_frame();
        }
        if (status == DVD_STATE_END) {
            done = TRUE;
        } else if (!shown && status == DVD_STATE_BUSY) {
            done = TRUE;
        } else {
            done = FALSE;
        }
    } while (!done);
    if (shown && s_dvderr_end_func != NULL) {
        s_dvderr_end_func();
    }
}

/* Sets the function called when the disc error screen appears; returns the previous one. */
/* @orig main 0x800068F4 */
DvdErrFunc dvderr_set_begin_func(DvdErrFunc func) {
    DvdErrFunc old = s_dvderr_begin_func;

    s_dvderr_begin_func = func;
    return old;
}

/* Sets the function called when the disc error screen goes away; returns the previous one. */
/* @orig main 0x80006904 */
DvdErrFunc dvderr_set_end_func(DvdErrFunc func) {
    DvdErrFunc old = s_dvderr_end_func;

    s_dvderr_end_func = func;
    return old;
}

/* Sets the function called on each check of the drive (must not be NULL). */
/* @orig main 0x80006914 */
void dvderr_set_wait_func(DvdErrFunc func) { s_dvderr_wait_func = func; }

/* The default wait function: resets the console when the reset switch was pressed and released, or
 * when B + X + START were held on a controller for more than 30 checks. */
/* @orig main 0x8000691C */
static void dvderr_check_reset(void) {
    PADStatus status[PAD_MAX_CONTROLLERS];
    PadInputRecord pads[PAD_MAX_CONTROLLERS];
    s32 i;

    PADRead(status);
    steer_read(pads);
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (pads[i].err != PAD_ERR_NO_CONTROLLER) {
            status[i].err = PAD_ERR_NONE;
            status[i].button = pads[i].button;
        }
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (status[i].err == PAD_ERR_TRANSFER) {
            status[i].button = 0;
        }
    }
    if (s_dvderr_reset_pressed == 1 && !OSGetResetSwitchState()) {
        s_dvderr_reset_hold = DVDERR_RESET_HOLD_SWITCH;
    }
    if (OSGetResetSwitchState()) {
        s_dvderr_reset_pressed = 1;
    }
    if (s_dvderr_reset_hold > 30.0) {
        VIWaitForRetrace();
        VISetBlack(TRUE);
        av_set_gp_timeout_func(NULL);
        av_wait_draw_done();
        av_swap_buffers();
        OSResetSystem(OS_RESET_RESTART, 0, FALSE);
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if ((status[i].button & DVDERR_RESET_BUTTONS) == DVDERR_RESET_BUTTONS) {
            s_dvderr_reset_hold++;
            break;
        }
    }
    if (i == PAD_MAX_CONTROLLERS) {
        s_dvderr_reset_hold = 0;
    }
}

/* Sets the function that can skip dvderr_check (non-zero result). */
/* @orig main 0x80006AEC */
void dvderr_set_skip_func(DvdErrSkipFunc func) { s_dvderr_skip_func = func; }

/* Non-zero while the wait function runs (main.rel's reset code asks). */
/* @orig main 0x80006AF4 */
u8 dvderr_is_in_wait_func(void) { return s_dvderr_in_wait_func; }
