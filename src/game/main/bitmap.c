/* bitmap.c - texture categories ("bitmaps") of main.rel: loading and unloading, the bitmap heaps,
 * sprite lookup by id (main.rel). */
/* Subsystem document: docs/game/twod.md */
/* clang-format off */
#include "game.h"
#include "main/bitmap.h"
#include "main/load.h"
#include "dol/main.h"
#include "dol/main_data.h"
#include "dol/osalloc.h"
#include "main/_prolog.h"
#include "main/som.h"
#include "main/font.h"
/* clang-format on */

/* Data starts at the first 32-byte boundary after the BitmapFile header of a buffer (console:
 * buffer + 0x20, the buffers are 32-byte aligned). */
#define BITMAP_FILE_DATA(bmp) ((u8*)(((uintptr_t)(bmp) + sizeof(BitmapFile) + 31) & ~(uintptr_t)31))
/* Size of a buffer for a file of `size` bytes (rounded to 32).
 * port: the console allocated size + 0x10 (compressed files) or size + 0x20 and relied on the
 * 32-byte alignment of the buffers (and, for + 0x10, on the allocators rounding sizes up to 32
 * bytes); this size fits header and data at any alignment and with the native header size. */
#define BITMAP_FILE_ALLOC_SIZE(size) ((size) + (u32)sizeof(BitmapFile) + 31)

/* s_bitmap_scene_lists */
static const BitmapSceneCtgr s_bitmap_scene_lists[BITMAP_SCENE_NUM][BITMAP_SCENE_CTGR_MAX] = {
    /*  0 */ {{-1, 0}},
    /*  1 */ {{154, 0}, {160, 0}, {155, 0}, {158, 0}, {159, 0}, {149, 0}, {-1, 0}},
    /*  2 */ {{187, 1}, {-1, 0}},
    /*  3 */ {{154, 0}, {144, 0}, {148, 0}, {-1, 0}},
    /*  4 */ {{-1, 0}},
    /*  5 */ {{134, 0}, {-1, 0}},
    /*  6 */ {{-1, 0}},
    /*  7 */ {{-1, 0}},
    /*  8 */ {{135, 0}, {-1, 0}},
    /*  9 */ {{187, 1}, {-1, 0}},
    /* 10 */ {{-1, 0}},
    /* 11 */ {{-1, 0}},
    /* 12 */ {{154, 0}, {150, 0}, {144, 0}, {-1, 0}},
    /* 13 */ {{154, 0}, {155, 0}, {157, 0}, {158, 0}, {146, 0}, {132, 0}, {149, 0}, {148, 0}, {-1, 0}},
    /* 14 */ {{161, 0}, {148, 0}, {-1, 0}},
};

/* s_bitmap_heaps */
static BitmapHeap s_bitmap_heaps[BITMAP_HEAP_NUM] = {
    {-1, NULL, 0},
    {-1, NULL, 1150000},
    {-1, NULL, 210000},
};

/* g_bitmap_ctgrs */
BitmapCtgr g_bitmap_ctgrs[BITMAP_CTGR_NUM] = {
    /*   0 */ {0,
               {"bmp_e/bmp_com.tpl.lz", "bmp_g/bmp_com.tpl.lz", "bmp_f/bmp_com.tpl.lz", "bmp_s/bmp_com.tpl.lz",
                "bmp_i/bmp_com.tpl.lz", "bmp/bmp_com.tpl.lz", "BMP_COM"},
               NULL,
               0, {0}},
    /*   1 */
    {0,
     {"bmp_e/bmp_adv.tpl.lz", "bmp_g/bmp_adv.tpl.lz", "bmp_f/bmp_adv.tpl.lz", "bmp_s/bmp_adv.tpl.lz",
      "bmp_i/bmp_adv.tpl.lz", "bmp/bmp_adv.tpl.lz", "BMP_ADV"},
     NULL,
     0, {0}},
    /*   2 */
    {0,
     {"bmp_e/bmp_advac.tpl.lz", "bmp_g/bmp_advac.tpl.lz", "bmp_f/bmp_advac.tpl.lz", "bmp_s/bmp_advac.tpl.lz",
      "bmp_i/bmp_advac.tpl.lz", "bmp/bmp_advac.tpl.lz", "BMP_ADVAC"},
     NULL,
     0, {0}},
    /*   3 */
    {0,
     {"bmp_e/bmp_advgc.tpl.lz", "bmp_g/bmp_advgc.tpl.lz", "bmp_f/bmp_advgc.tpl.lz", "bmp_s/bmp_advgc.tpl.lz",
      "bmp_i/bmp_advgc.tpl.lz", "bmp/bmp_advgc.tpl.lz", "BMP_ADVGC"},
     NULL,
     0, {0}},
    /*   4 */
    {0,
     {"bmp_e/cardt/bmp_cardt_arobin.tpl", "bmp_g/cardt/bmp_cardt_arobin.tpl", "bmp_f/cardt/bmp_cardt_arobin.tpl",
      "bmp_s/cardt/bmp_cardt_arobin.tpl", "bmp_i/cardt/bmp_cardt_arobin.tpl", "bmp/cardt/bmp_cardt_arobin.tpl",
      "BMP_CARDT_AROBIN"},
     NULL,
     0, {0}},
    /*   5 */
    {0,
     {"bmp_e/cardt/bmp_cardt_bbull.tpl", "bmp_g/cardt/bmp_cardt_bbull.tpl", "bmp_f/cardt/bmp_cardt_bbull.tpl",
      "bmp_s/cardt/bmp_cardt_bbull.tpl", "bmp_i/cardt/bmp_cardt_bbull.tpl", "bmp/cardt/bmp_cardt_bbull.tpl",
      "BMP_CARDT_BBULL"},
     NULL,
     0, {0}},
    /*   6 */
    {0,
     {"bmp_e/cardt/bmp_cardt_bfalcon.tpl", "bmp_g/cardt/bmp_cardt_bfalcon.tpl", "bmp_f/cardt/bmp_cardt_bfalcon.tpl",
      "bmp_s/cardt/bmp_cardt_bfalcon.tpl", "bmp_i/cardt/bmp_cardt_bfalcon.tpl", "bmp/cardt/bmp_cardt_bfalcon.tpl",
      "BMP_CARDT_BFALCON"},
     NULL,
     0, {0}},
    /*   7 */
    {0,
     {"bmp_e/cardt/bmp_cardt_bfang.tpl", "bmp_g/cardt/bmp_cardt_bfang.tpl", "bmp_f/cardt/bmp_cardt_bfang.tpl",
      "bmp_s/cardt/bmp_cardt_bfang.tpl", "bmp_i/cardt/bmp_cardt_bfang.tpl", "bmp/cardt/bmp_cardt_bfang.tpl",
      "BMP_CARDT_BFANG"},
     NULL,
     0, {0}},
    /*   8 */
    {0,
     {"bmp_e/cardt/bmp_cardt_cbear.tpl", "bmp_g/cardt/bmp_cardt_cbear.tpl", "bmp_f/cardt/bmp_cardt_cbear.tpl",
      "bmp_s/cardt/bmp_cardt_cbear.tpl", "bmp_i/cardt/bmp_cardt_cbear.tpl", "bmp/cardt/bmp_cardt_cbear.tpl",
      "BMP_CARDT_CBEAR"},
     NULL,
     0, {0}},
    /*   9 */
    {0,
     {"bmp_e/cardt/bmp_cardt_custom.tpl", "bmp_g/cardt/bmp_cardt_custom.tpl", "bmp_f/cardt/bmp_cardt_custom.tpl",
      "bmp_s/cardt/bmp_cardt_custom.tpl", "bmp_i/cardt/bmp_cardt_custom.tpl", "bmp/cardt/bmp_cardt_custom.tpl",
      "BMP_CARDT_CUSTOM"},
     NULL,
     0, {0}},
    /*  10 */
    {0,
     {"bmp_e/cardt/bmp_cardt_danc.tpl", "bmp_g/cardt/bmp_cardt_danc.tpl", "bmp_f/cardt/bmp_cardt_danc.tpl",
      "bmp_s/cardt/bmp_cardt_danc.tpl", "bmp_i/cardt/bmp_cardt_danc.tpl", "bmp/cardt/bmp_cardt_danc.tpl",
      "BMP_CARDT_DANC"},
     NULL,
     0, {0}},
    /*  11 */
    {0,
     {"bmp_e/cardt/bmp_cardt_darks.tpl", "bmp_g/cardt/bmp_cardt_darks.tpl", "bmp_f/cardt/bmp_cardt_darks.tpl",
      "bmp_s/cardt/bmp_cardt_darks.tpl", "bmp_i/cardt/bmp_cardt_darks.tpl", "bmp/cardt/bmp_cardt_darks.tpl",
      "BMP_CARDT_DARKS"},
     NULL,
     0, {0}},
    /*  12 */
    {0,
     {"bmp_e/cardt/bmp_cardt_dclaw.tpl", "bmp_g/cardt/bmp_cardt_dclaw.tpl", "bmp_f/cardt/bmp_cardt_dclaw.tpl",
      "bmp_s/cardt/bmp_cardt_dclaw.tpl", "bmp_i/cardt/bmp_cardt_dclaw.tpl", "bmp/cardt/bmp_cardt_dclaw.tpl",
      "BMP_CARDT_DCLAW"},
     NULL,
     0, {0}},
    /*  13 */
    {0,
     {"bmp_e/cardt/bmp_cardt_fats.tpl", "bmp_g/cardt/bmp_cardt_fats.tpl", "bmp_f/cardt/bmp_cardt_fats.tpl",
      "bmp_s/cardt/bmp_cardt_fats.tpl", "bmp_i/cardt/bmp_cardt_fats.tpl", "bmp/cardt/bmp_cardt_fats.tpl",
      "BMP_CARDT_FATS"},
     NULL,
     0, {0}},
    /*  14 */
    {0,
     {"bmp_e/cardt/bmp_cardt_fsting.tpl", "bmp_g/cardt/bmp_cardt_fsting.tpl", "bmp_f/cardt/bmp_cardt_fsting.tpl",
      "bmp_s/cardt/bmp_cardt_fsting.tpl", "bmp_i/cardt/bmp_cardt_fsting.tpl", "bmp/cardt/bmp_cardt_fsting.tpl",
      "BMP_CARDT_FSTING"},
     NULL,
     0, {0}},
    /*  15 */
    {0,
     {"bmp_e/cardt/bmp_cardt_gfox.tpl", "bmp_g/cardt/bmp_cardt_gfox.tpl", "bmp_f/cardt/bmp_cardt_gfox.tpl",
      "bmp_s/cardt/bmp_cardt_gfox.tpl", "bmp_i/cardt/bmp_cardt_gfox.tpl", "bmp/cardt/bmp_cardt_gfox.tpl",
      "BMP_CARDT_GFOX"},
     NULL,
     0, {0}},
    /*  16 */
    {0,
     {"bmp_e/cardt/bmp_cardt_gpan.tpl", "bmp_g/cardt/bmp_cardt_gpan.tpl", "bmp_f/cardt/bmp_cardt_gpan.tpl",
      "bmp_s/cardt/bmp_cardt_gpan.tpl", "bmp_i/cardt/bmp_cardt_gpan.tpl", "bmp/cardt/bmp_cardt_gpan.tpl",
      "BMP_CARDT_GPAN"},
     NULL,
     0, {0}},
    /*  17 */
    {0,
     {"bmp_e/cardt/bmp_cardt_gstar.tpl", "bmp_g/cardt/bmp_cardt_gstar.tpl", "bmp_f/cardt/bmp_cardt_gstar.tpl",
      "bmp_s/cardt/bmp_cardt_gstar.tpl", "bmp_i/cardt/bmp_cardt_gstar.tpl", "bmp/cardt/bmp_cardt_gstar.tpl",
      "BMP_CARDT_GSTAR"},
     NULL,
     0, {0}},
    /*  18 */
    {0,
     {"bmp_e/cardt/bmp_cardt_gtaxi.tpl", "bmp_g/cardt/bmp_cardt_gtaxi.tpl", "bmp_f/cardt/bmp_cardt_gtaxi.tpl",
      "bmp_s/cardt/bmp_cardt_gtaxi.tpl", "bmp_i/cardt/bmp_cardt_gtaxi.tpl", "bmp/cardt/bmp_cardt_gtaxi.tpl",
      "BMP_CARDT_GTAXI"},
     NULL,
     0, {0}},
    /*  19 */
    {0,
     {"bmp_e/cardt/bmp_cardt_hhawk.tpl", "bmp_g/cardt/bmp_cardt_hhawk.tpl", "bmp_f/cardt/bmp_cardt_hhawk.tpl",
      "bmp_s/cardt/bmp_cardt_hhawk.tpl", "bmp_i/cardt/bmp_cardt_hhawk.tpl", "bmp/cardt/bmp_cardt_hhawk.tpl",
      "BMP_CARDT_HHAWK"},
     NULL,
     0, {0}},
    /*  20 */
    {0,
     {"bmp_e/cardt/bmp_cardt_hspeed.tpl", "bmp_g/cardt/bmp_cardt_hspeed.tpl", "bmp_f/cardt/bmp_cardt_hspeed.tpl",
      "bmp_s/cardt/bmp_cardt_hspeed.tpl", "bmp_i/cardt/bmp_cardt_hspeed.tpl", "bmp/cardt/bmp_cardt_hspeed.tpl",
      "BMP_CARDT_HSPEED"},
     NULL,
     0, {0}},
    /*  21 */
    {0,
     {"bmp_e/cardt/bmp_cardt_itiger.tpl", "bmp_g/cardt/bmp_cardt_itiger.tpl", "bmp_f/cardt/bmp_cardt_itiger.tpl",
      "bmp_s/cardt/bmp_cardt_itiger.tpl", "bmp_i/cardt/bmp_cardt_itiger.tpl", "bmp/cardt/bmp_cardt_itiger.tpl",
      "BMP_CARDT_ITIGER"},
     NULL,
     0, {0}},
    /*  22 */
    {0,
     {"bmp_e/cardt/bmp_cardt_kmete.tpl", "bmp_g/cardt/bmp_cardt_kmete.tpl", "bmp_f/cardt/bmp_cardt_kmete.tpl",
      "bmp_s/cardt/bmp_cardt_kmete.tpl", "bmp_i/cardt/bmp_cardt_kmete.tpl", "bmp/cardt/bmp_cardt_kmete.tpl",
      "BMP_CARDT_KMETE"},
     NULL,
     0, {0}},
    /*  23 */
    {0,
     {"bmp_e/cardt/bmp_cardt_lwy.tpl", "bmp_g/cardt/bmp_cardt_lwy.tpl", "bmp_f/cardt/bmp_cardt_lwy.tpl",
      "bmp_s/cardt/bmp_cardt_lwy.tpl", "bmp_i/cardt/bmp_cardt_lwy.tpl", "bmp/cardt/bmp_cardt_lwy.tpl", "BMP_CARDT_LWY"},
     NULL,
     0, {0}},
    /*  24 */
    {0,
     {"bmp_e/cardt/bmp_cardt_mgull.tpl", "bmp_g/cardt/bmp_cardt_mgull.tpl", "bmp_f/cardt/bmp_cardt_mgull.tpl",
      "bmp_s/cardt/bmp_cardt_mgull.tpl", "bmp_i/cardt/bmp_cardt_mgull.tpl", "bmp/cardt/bmp_cardt_mgull.tpl",
      "BMP_CARDT_MGULL"},
     NULL,
     0, {0}},
    /*  25 */
    {0,
     {"bmp_e/cardt/bmp_cardt_mhurr.tpl", "bmp_g/cardt/bmp_cardt_mhurr.tpl", "bmp_f/cardt/bmp_cardt_mhurr.tpl",
      "bmp_s/cardt/bmp_cardt_mhurr.tpl", "bmp_i/cardt/bmp_cardt_mhurr.tpl", "bmp/cardt/bmp_cardt_mhurr.tpl",
      "BMP_CARDT_MHURR"},
     NULL,
     0, {0}},
    /*  26 */
    {0,
     {"bmp_e/cardt/bmp_cardt_mty.tpl", "bmp_g/cardt/bmp_cardt_mty.tpl", "bmp_f/cardt/bmp_cardt_mty.tpl",
      "bmp_s/cardt/bmp_cardt_mty.tpl", "bmp_i/cardt/bmp_cardt_mty.tpl", "bmp/cardt/bmp_cardt_mty.tpl", "BMP_CARDT_MTY"},
     NULL,
     0, {0}},
    /*  27 */
    {0,
     {"bmp_e/cardt/bmp_cardt_mwolf.tpl", "bmp_g/cardt/bmp_cardt_mwolf.tpl", "bmp_f/cardt/bmp_cardt_mwolf.tpl",
      "bmp_s/cardt/bmp_cardt_mwolf.tpl", "bmp_i/cardt/bmp_cardt_mwolf.tpl", "bmp/cardt/bmp_cardt_mwolf.tpl",
      "BMP_CARDT_MWOLF"},
     NULL,
     0, {0}},
    /*  28 */
    {0,
     {"bmp_e/cardt/bmp_cardt_nthun.tpl", "bmp_g/cardt/bmp_cardt_nthun.tpl", "bmp_f/cardt/bmp_cardt_nthun.tpl",
      "bmp_s/cardt/bmp_cardt_nthun.tpl", "bmp_i/cardt/bmp_cardt_nthun.tpl", "bmp/cardt/bmp_cardt_nthun.tpl",
      "BMP_CARDT_NTHUN"},
     NULL,
     0, {0}},
    /*  29 */
    {0,
     {"bmp_e/cardt/bmp_cardt_pinks.tpl", "bmp_g/cardt/bmp_cardt_pinks.tpl", "bmp_f/cardt/bmp_cardt_pinks.tpl",
      "bmp_s/cardt/bmp_cardt_pinks.tpl", "bmp_i/cardt/bmp_cardt_pinks.tpl", "bmp/cardt/bmp_cardt_pinks.tpl",
      "BMP_CARDT_PINKS"},
     NULL,
     0, {0}},
    /*  30 */
    {0,
     {"bmp_e/cardt/bmp_cardt_prabbit.tpl", "bmp_g/cardt/bmp_cardt_prabbit.tpl", "bmp_f/cardt/bmp_cardt_prabbit.tpl",
      "bmp_s/cardt/bmp_cardt_prabbit.tpl", "bmp_i/cardt/bmp_cardt_prabbit.tpl", "bmp/cardt/bmp_cardt_prabbit.tpl",
      "BMP_CARDT_PRABBIT"},
     NULL,
     0, {0}},
    /*  31 */
    {0,
     {"bmp_e/cardt/bmp_cardt_qmete.tpl", "bmp_g/cardt/bmp_cardt_qmete.tpl", "bmp_f/cardt/bmp_cardt_qmete.tpl",
      "bmp_s/cardt/bmp_cardt_qmete.tpl", "bmp_i/cardt/bmp_cardt_qmete.tpl", "bmp/cardt/bmp_cardt_qmete.tpl",
      "BMP_CARDT_QMETE"},
     NULL,
     0, {0}},
    /*  32 */
    {0,
     {"bmp_e/cardt/bmp_cardt_rainp.tpl", "bmp_g/cardt/bmp_cardt_rainp.tpl", "bmp_f/cardt/bmp_cardt_rainp.tpl",
      "bmp_s/cardt/bmp_cardt_rainp.tpl", "bmp_i/cardt/bmp_cardt_rainp.tpl", "bmp/cardt/bmp_cardt_rainp.tpl",
      "BMP_CARDT_RAINP"},
     NULL,
     0, {0}},
    /*  33 */
    {0,
     {"bmp_e/cardt/bmp_cardt_rgaze.tpl", "bmp_g/cardt/bmp_cardt_rgaze.tpl", "bmp_f/cardt/bmp_cardt_rgaze.tpl",
      "bmp_s/cardt/bmp_cardt_rgaze.tpl", "bmp_i/cardt/bmp_cardt_rgaze.tpl", "bmp/cardt/bmp_cardt_rgaze.tpl",
      "BMP_CARDT_RGAZE"},
     NULL,
     0, {0}},
    /*  34 */
    {0,
     {"bmp_e/cardt/bmp_cardt_rrock.tpl", "bmp_g/cardt/bmp_cardt_rrock.tpl", "bmp_f/cardt/bmp_cardt_rrock.tpl",
      "bmp_s/cardt/bmp_cardt_rrock.tpl", "bmp_i/cardt/bmp_cardt_rrock.tpl", "bmp/cardt/bmp_cardt_rrock.tpl",
      "BMP_CARDT_RROCK"},
     NULL,
     0, {0}},
    /*  35 */
    {0,
     {"bmp_e/cardt/bmp_cardt_sang.tpl", "bmp_g/cardt/bmp_cardt_sang.tpl", "bmp_f/cardt/bmp_cardt_sang.tpl",
      "bmp_s/cardt/bmp_cardt_sang.tpl", "bmp_i/cardt/bmp_cardt_sang.tpl", "bmp/cardt/bmp_cardt_sang.tpl",
      "BMP_CARDT_SANG"},
     NULL,
     0, {0}},
    /*  36 */
    {0,
     {"bmp_e/cardt/bmp_cardt_scarp.tpl", "bmp_g/cardt/bmp_cardt_scarp.tpl", "bmp_f/cardt/bmp_cardt_scarp.tpl",
      "bmp_s/cardt/bmp_cardt_scarp.tpl", "bmp_i/cardt/bmp_cardt_scarp.tpl", "bmp/cardt/bmp_cardt_scarp.tpl",
      "BMP_CARDT_SCARP"},
     NULL,
     0, {0}},
    /*  37 */
    {0,
     {"bmp_e/cardt/bmp_cardt_smoon.tpl", "bmp_g/cardt/bmp_cardt_smoon.tpl", "bmp_f/cardt/bmp_cardt_smoon.tpl",
      "bmp_s/cardt/bmp_cardt_smoon.tpl", "bmp_i/cardt/bmp_cardt_smoon.tpl", "bmp/cardt/bmp_cardt_smoon.tpl",
      "BMP_CARDT_SMOON"},
     NULL,
     0, {0}},
    /*  38 */
    {0,
     {"bmp_e/cardt/bmp_cardt_sphan.tpl", "bmp_g/cardt/bmp_cardt_sphan.tpl", "bmp_f/cardt/bmp_cardt_sphan.tpl",
      "bmp_s/cardt/bmp_cardt_sphan.tpl", "bmp_i/cardt/bmp_cardt_sphan.tpl", "bmp/cardt/bmp_cardt_sphan.tpl",
      "BMP_CARDT_SPHAN"},
     NULL,
     0, {0}},
    /*  39 */
    {0,
     {"bmp_e/cardt/bmp_cardt_spira.tpl", "bmp_g/cardt/bmp_cardt_spira.tpl", "bmp_f/cardt/bmp_cardt_spira.tpl",
      "bmp_s/cardt/bmp_cardt_spira.tpl", "bmp_i/cardt/bmp_cardt_spira.tpl", "bmp/cardt/bmp_cardt_spira.tpl",
      "BMP_CARDT_SPIRA"},
     NULL,
     0, {0}},
    /*  40 */
    {0,
     {"bmp_e/cardt/bmp_cardt_srat.tpl", "bmp_g/cardt/bmp_cardt_srat.tpl", "bmp_f/cardt/bmp_cardt_srat.tpl",
      "bmp_s/cardt/bmp_cardt_srat.tpl", "bmp_i/cardt/bmp_cardt_srat.tpl", "bmp/cardt/bmp_cardt_srat.tpl",
      "BMP_CARDT_SRAT"},
     NULL,
     0, {0}},
    /*  41 */
    {0,
     {"bmp_e/cardt/bmp_cardt_tnori.tpl", "bmp_g/cardt/bmp_cardt_tnori.tpl", "bmp_f/cardt/bmp_cardt_tnori.tpl",
      "bmp_s/cardt/bmp_cardt_tnori.tpl", "bmp_i/cardt/bmp_cardt_tnori.tpl", "bmp/cardt/bmp_cardt_tnori.tpl",
      "BMP_CARDT_TNORI"},
     NULL,
     0, {0}},
    /*  42 */
    {0,
     {"bmp_e/cardt/bmp_cardt_wboar.tpl", "bmp_g/cardt/bmp_cardt_wboar.tpl", "bmp_f/cardt/bmp_cardt_wboar.tpl",
      "bmp_s/cardt/bmp_cardt_wboar.tpl", "bmp_i/cardt/bmp_cardt_wboar.tpl", "bmp/cardt/bmp_cardt_wboar.tpl",
      "BMP_CARDT_WBOAR"},
     NULL,
     0, {0}},
    /*  43 */
    {0,
     {"bmp_e/cardt/bmp_cardt_wcat.tpl", "bmp_g/cardt/bmp_cardt_wcat.tpl", "bmp_f/cardt/bmp_cardt_wcat.tpl",
      "bmp_s/cardt/bmp_cardt_wcat.tpl", "bmp_i/cardt/bmp_cardt_wcat.tpl", "bmp/cardt/bmp_cardt_wcat.tpl",
      "BMP_CARDT_WCAT"},
     NULL,
     0, {0}},
    /*  44 */
    {0,
     {"bmp_e/cardt/bmp_cardt_wgoose.tpl", "bmp_g/cardt/bmp_cardt_wgoose.tpl", "bmp_f/cardt/bmp_cardt_wgoose.tpl",
      "bmp_s/cardt/bmp_cardt_wgoose.tpl", "bmp_i/cardt/bmp_cardt_wgoose.tpl", "bmp/cardt/bmp_cardt_wgoose.tpl",
      "BMP_CARDT_WGOOSE"},
     NULL,
     0, {0}},
    /*  45 */
    {0,
     {"bmp_e/cardt/bmp_cardt_wwasp.tpl", "bmp_g/cardt/bmp_cardt_wwasp.tpl", "bmp_f/cardt/bmp_cardt_wwasp.tpl",
      "bmp_s/cardt/bmp_cardt_wwasp.tpl", "bmp_i/cardt/bmp_cardt_wwasp.tpl", "bmp/cardt/bmp_cardt_wwasp.tpl",
      "BMP_CARDT_WWASP"},
     NULL,
     0, {0}},
    /*  46 */
    {0,
     {"bmp_e/carname/bmp_carname_arobin.tpl", "bmp_g/carname/bmp_carname_arobin.tpl",
      "bmp_f/carname/bmp_carname_arobin.tpl", "bmp_s/carname/bmp_carname_arobin.tpl",
      "bmp_i/carname/bmp_carname_arobin.tpl", "bmp/carname/bmp_carname_arobin.tpl", "BMP_CARNAME_AROBIN"},
     NULL,
     0, {0}},
    /*  47 */
    {0,
     {"bmp_e/carname/bmp_carname_bbull.tpl", "bmp_g/carname/bmp_carname_bbull.tpl",
      "bmp_f/carname/bmp_carname_bbull.tpl", "bmp_s/carname/bmp_carname_bbull.tpl",
      "bmp_i/carname/bmp_carname_bbull.tpl", "bmp/carname/bmp_carname_bbull.tpl", "BMP_CARNAME_BBULL"},
     NULL,
     0, {0}},
    /*  48 */
    {0,
     {"bmp_e/carname/bmp_carname_bfalcon.tpl", "bmp_g/carname/bmp_carname_bfalcon.tpl",
      "bmp_f/carname/bmp_carname_bfalcon.tpl", "bmp_s/carname/bmp_carname_bfalcon.tpl",
      "bmp_i/carname/bmp_carname_bfalcon.tpl", "bmp/carname/bmp_carname_bfalcon.tpl", "BMP_CARNAME_BFALCON"},
     NULL,
     0, {0}},
    /*  49 */
    {0,
     {"bmp_e/carname/bmp_carname_bfang.tpl", "bmp_g/carname/bmp_carname_bfang.tpl",
      "bmp_f/carname/bmp_carname_bfang.tpl", "bmp_s/carname/bmp_carname_bfang.tpl",
      "bmp_i/carname/bmp_carname_bfang.tpl", "bmp/carname/bmp_carname_bfang.tpl", "BMP_CARNAME_BFANG"},
     NULL,
     0, {0}},
    /*  50 */
    {0,
     {"bmp_e/carname/bmp_carname_cbear.tpl", "bmp_g/carname/bmp_carname_cbear.tpl",
      "bmp_f/carname/bmp_carname_cbear.tpl", "bmp_s/carname/bmp_carname_cbear.tpl",
      "bmp_i/carname/bmp_carname_cbear.tpl", "bmp/carname/bmp_carname_cbear.tpl", "BMP_CARNAME_CBEAR"},
     NULL,
     0, {0}},
    /*  51 */
    {0,
     {"bmp_e/carname/bmp_carname_danc.tpl", "bmp_g/carname/bmp_carname_danc.tpl", "bmp_f/carname/bmp_carname_danc.tpl",
      "bmp_s/carname/bmp_carname_danc.tpl", "bmp_i/carname/bmp_carname_danc.tpl", "bmp/carname/bmp_carname_danc.tpl",
      "BMP_CARNAME_DANC"},
     NULL,
     0, {0}},
    /*  52 */
    {0,
     {"bmp_e/carname/bmp_carname_darks.tpl", "bmp_g/carname/bmp_carname_darks.tpl",
      "bmp_f/carname/bmp_carname_darks.tpl", "bmp_s/carname/bmp_carname_darks.tpl",
      "bmp_i/carname/bmp_carname_darks.tpl", "bmp/carname/bmp_carname_darks.tpl", "BMP_CARNAME_DARKS"},
     NULL,
     0, {0}},
    /*  53 */
    {0,
     {"bmp_e/carname/bmp_carname_dclaw.tpl", "bmp_g/carname/bmp_carname_dclaw.tpl",
      "bmp_f/carname/bmp_carname_dclaw.tpl", "bmp_s/carname/bmp_carname_dclaw.tpl",
      "bmp_i/carname/bmp_carname_dclaw.tpl", "bmp/carname/bmp_carname_dclaw.tpl", "BMP_CARNAME_DCLAW"},
     NULL,
     0, {0}},
    /*  54 */
    {0,
     {"bmp_e/carname/bmp_carname_fats.tpl", "bmp_g/carname/bmp_carname_fats.tpl", "bmp_f/carname/bmp_carname_fats.tpl",
      "bmp_s/carname/bmp_carname_fats.tpl", "bmp_i/carname/bmp_carname_fats.tpl", "bmp/carname/bmp_carname_fats.tpl",
      "BMP_CARNAME_FATS"},
     NULL,
     0, {0}},
    /*  55 */
    {0,
     {"bmp_e/carname/bmp_carname_fsting.tpl", "bmp_g/carname/bmp_carname_fsting.tpl",
      "bmp_f/carname/bmp_carname_fsting.tpl", "bmp_s/carname/bmp_carname_fsting.tpl",
      "bmp_i/carname/bmp_carname_fsting.tpl", "bmp/carname/bmp_carname_fsting.tpl", "BMP_CARNAME_FSTING"},
     NULL,
     0, {0}},
    /*  56 */
    {0,
     {"bmp_e/carname/bmp_carname_gfox.tpl", "bmp_g/carname/bmp_carname_gfox.tpl", "bmp_f/carname/bmp_carname_gfox.tpl",
      "bmp_s/carname/bmp_carname_gfox.tpl", "bmp_i/carname/bmp_carname_gfox.tpl", "bmp/carname/bmp_carname_gfox.tpl",
      "BMP_CARNAME_GFOX"},
     NULL,
     0, {0}},
    /*  57 */
    {0,
     {"bmp_e/carname/bmp_carname_gpan.tpl", "bmp_g/carname/bmp_carname_gpan.tpl", "bmp_f/carname/bmp_carname_gpan.tpl",
      "bmp_s/carname/bmp_carname_gpan.tpl", "bmp_i/carname/bmp_carname_gpan.tpl", "bmp/carname/bmp_carname_gpan.tpl",
      "BMP_CARNAME_GPAN"},
     NULL,
     0, {0}},
    /*  58 */
    {0,
     {"bmp_e/carname/bmp_carname_gstar.tpl", "bmp_g/carname/bmp_carname_gstar.tpl",
      "bmp_f/carname/bmp_carname_gstar.tpl", "bmp_s/carname/bmp_carname_gstar.tpl",
      "bmp_i/carname/bmp_carname_gstar.tpl", "bmp/carname/bmp_carname_gstar.tpl", "BMP_CARNAME_GSTAR"},
     NULL,
     0, {0}},
    /*  59 */
    {0,
     {"bmp_e/carname/bmp_carname_gtaxi.tpl", "bmp_g/carname/bmp_carname_gtaxi.tpl",
      "bmp_f/carname/bmp_carname_gtaxi.tpl", "bmp_s/carname/bmp_carname_gtaxi.tpl",
      "bmp_i/carname/bmp_carname_gtaxi.tpl", "bmp/carname/bmp_carname_gtaxi.tpl", "BMP_CARNAME_GTAXI"},
     NULL,
     0, {0}},
    /*  60 */
    {0,
     {"bmp_e/carname/bmp_carname_hhawk.tpl", "bmp_g/carname/bmp_carname_hhawk.tpl",
      "bmp_f/carname/bmp_carname_hhawk.tpl", "bmp_s/carname/bmp_carname_hhawk.tpl",
      "bmp_i/carname/bmp_carname_hhawk.tpl", "bmp/carname/bmp_carname_hhawk.tpl", "BMP_CARNAME_HHAWK"},
     NULL,
     0, {0}},
    /*  61 */
    {0,
     {"bmp_e/carname/bmp_carname_hspeed.tpl", "bmp_g/carname/bmp_carname_hspeed.tpl",
      "bmp_f/carname/bmp_carname_hspeed.tpl", "bmp_s/carname/bmp_carname_hspeed.tpl",
      "bmp_i/carname/bmp_carname_hspeed.tpl", "bmp/carname/bmp_carname_hspeed.tpl", "BMP_CARNAME_HSPEED"},
     NULL,
     0, {0}},
    /*  62 */
    {0,
     {"bmp_e/carname/bmp_carname_itiger.tpl", "bmp_g/carname/bmp_carname_itiger.tpl",
      "bmp_f/carname/bmp_carname_itiger.tpl", "bmp_s/carname/bmp_carname_itiger.tpl",
      "bmp_i/carname/bmp_carname_itiger.tpl", "bmp/carname/bmp_carname_itiger.tpl", "BMP_CARNAME_ITIGER"},
     NULL,
     0, {0}},
    /*  63 */
    {0,
     {"bmp_e/carname/bmp_carname_kmete.tpl", "bmp_g/carname/bmp_carname_kmete.tpl",
      "bmp_f/carname/bmp_carname_kmete.tpl", "bmp_s/carname/bmp_carname_kmete.tpl",
      "bmp_i/carname/bmp_carname_kmete.tpl", "bmp/carname/bmp_carname_kmete.tpl", "BMP_CARNAME_KMETE"},
     NULL,
     0, {0}},
    /*  64 */
    {0,
     {"bmp_e/carname/bmp_carname_lwy.tpl", "bmp_g/carname/bmp_carname_lwy.tpl", "bmp_f/carname/bmp_carname_lwy.tpl",
      "bmp_s/carname/bmp_carname_lwy.tpl", "bmp_i/carname/bmp_carname_lwy.tpl", "bmp/carname/bmp_carname_lwy.tpl",
      "BMP_CARNAME_LWY"},
     NULL,
     0, {0}},
    /*  65 */
    {0,
     {"bmp_e/carname/bmp_carname_mgull.tpl", "bmp_g/carname/bmp_carname_mgull.tpl",
      "bmp_f/carname/bmp_carname_mgull.tpl", "bmp_s/carname/bmp_carname_mgull.tpl",
      "bmp_i/carname/bmp_carname_mgull.tpl", "bmp/carname/bmp_carname_mgull.tpl", "BMP_CARNAME_MGULL"},
     NULL,
     0, {0}},
    /*  66 */
    {0,
     {"bmp_e/carname/bmp_carname_mhurr.tpl", "bmp_g/carname/bmp_carname_mhurr.tpl",
      "bmp_f/carname/bmp_carname_mhurr.tpl", "bmp_s/carname/bmp_carname_mhurr.tpl",
      "bmp_i/carname/bmp_carname_mhurr.tpl", "bmp/carname/bmp_carname_mhurr.tpl", "BMP_CARNAME_MHURR"},
     NULL,
     0, {0}},
    /*  67 */
    {0,
     {"bmp_e/carname/bmp_carname_mty.tpl", "bmp_g/carname/bmp_carname_mty.tpl", "bmp_f/carname/bmp_carname_mty.tpl",
      "bmp_s/carname/bmp_carname_mty.tpl", "bmp_i/carname/bmp_carname_mty.tpl", "bmp/carname/bmp_carname_mty.tpl",
      "BMP_CARNAME_MTY"},
     NULL,
     0, {0}},
    /*  68 */
    {0,
     {"bmp_e/carname/bmp_carname_mwolf.tpl", "bmp_g/carname/bmp_carname_mwolf.tpl",
      "bmp_f/carname/bmp_carname_mwolf.tpl", "bmp_s/carname/bmp_carname_mwolf.tpl",
      "bmp_i/carname/bmp_carname_mwolf.tpl", "bmp/carname/bmp_carname_mwolf.tpl", "BMP_CARNAME_MWOLF"},
     NULL,
     0, {0}},
    /*  69 */
    {0,
     {"bmp_e/carname/bmp_carname_nthun.tpl", "bmp_g/carname/bmp_carname_nthun.tpl",
      "bmp_f/carname/bmp_carname_nthun.tpl", "bmp_s/carname/bmp_carname_nthun.tpl",
      "bmp_i/carname/bmp_carname_nthun.tpl", "bmp/carname/bmp_carname_nthun.tpl", "BMP_CARNAME_NTHUN"},
     NULL,
     0, {0}},
    /*  70 */
    {0,
     {"bmp_e/carname/bmp_carname_pinks.tpl", "bmp_g/carname/bmp_carname_pinks.tpl",
      "bmp_f/carname/bmp_carname_pinks.tpl", "bmp_s/carname/bmp_carname_pinks.tpl",
      "bmp_i/carname/bmp_carname_pinks.tpl", "bmp/carname/bmp_carname_pinks.tpl", "BMP_CARNAME_PINKS"},
     NULL,
     0, {0}},
    /*  71 */
    {0,
     {"bmp_e/carname/bmp_carname_prabbit.tpl", "bmp_g/carname/bmp_carname_prabbit.tpl",
      "bmp_f/carname/bmp_carname_prabbit.tpl", "bmp_s/carname/bmp_carname_prabbit.tpl",
      "bmp_i/carname/bmp_carname_prabbit.tpl", "bmp/carname/bmp_carname_prabbit.tpl", "BMP_CARNAME_PRABBIT"},
     NULL,
     0, {0}},
    /*  72 */
    {0,
     {"bmp_e/carname/bmp_carname_qmete.tpl", "bmp_g/carname/bmp_carname_qmete.tpl",
      "bmp_f/carname/bmp_carname_qmete.tpl", "bmp_s/carname/bmp_carname_qmete.tpl",
      "bmp_i/carname/bmp_carname_qmete.tpl", "bmp/carname/bmp_carname_qmete.tpl", "BMP_CARNAME_QMETE"},
     NULL,
     0, {0}},
    /*  73 */
    {0,
     {"bmp_e/carname/bmp_carname_rainp.tpl", "bmp_g/carname/bmp_carname_rainp.tpl",
      "bmp_f/carname/bmp_carname_rainp.tpl", "bmp_s/carname/bmp_carname_rainp.tpl",
      "bmp_i/carname/bmp_carname_rainp.tpl", "bmp/carname/bmp_carname_rainp.tpl", "BMP_CARNAME_RAINP"},
     NULL,
     0, {0}},
    /*  74 */
    {0,
     {"bmp_e/carname/bmp_carname_rgaze.tpl", "bmp_g/carname/bmp_carname_rgaze.tpl",
      "bmp_f/carname/bmp_carname_rgaze.tpl", "bmp_s/carname/bmp_carname_rgaze.tpl",
      "bmp_i/carname/bmp_carname_rgaze.tpl", "bmp/carname/bmp_carname_rgaze.tpl", "BMP_CARNAME_RGAZE"},
     NULL,
     0, {0}},
    /*  75 */
    {0,
     {"bmp_e/carname/bmp_carname_rrock.tpl", "bmp_g/carname/bmp_carname_rrock.tpl",
      "bmp_f/carname/bmp_carname_rrock.tpl", "bmp_s/carname/bmp_carname_rrock.tpl",
      "bmp_i/carname/bmp_carname_rrock.tpl", "bmp/carname/bmp_carname_rrock.tpl", "BMP_CARNAME_RROCK"},
     NULL,
     0, {0}},
    /*  76 */
    {0,
     {"bmp_e/carname/bmp_carname_sang.tpl", "bmp_g/carname/bmp_carname_sang.tpl", "bmp_f/carname/bmp_carname_sang.tpl",
      "bmp_s/carname/bmp_carname_sang.tpl", "bmp_i/carname/bmp_carname_sang.tpl", "bmp/carname/bmp_carname_sang.tpl",
      "BMP_CARNAME_SANG"},
     NULL,
     0, {0}},
    /*  77 */
    {0,
     {"bmp_e/carname/bmp_carname_scarp.tpl", "bmp_g/carname/bmp_carname_scarp.tpl",
      "bmp_f/carname/bmp_carname_scarp.tpl", "bmp_s/carname/bmp_carname_scarp.tpl",
      "bmp_i/carname/bmp_carname_scarp.tpl", "bmp/carname/bmp_carname_scarp.tpl", "BMP_CARNAME_SCARP"},
     NULL,
     0, {0}},
    /*  78 */
    {0,
     {"bmp_e/carname/bmp_carname_smoon.tpl", "bmp_g/carname/bmp_carname_smoon.tpl",
      "bmp_f/carname/bmp_carname_smoon.tpl", "bmp_s/carname/bmp_carname_smoon.tpl",
      "bmp_i/carname/bmp_carname_smoon.tpl", "bmp/carname/bmp_carname_smoon.tpl", "BMP_CARNAME_SMOON"},
     NULL,
     0, {0}},
    /*  79 */
    {0,
     {"bmp_e/carname/bmp_carname_sphan.tpl", "bmp_g/carname/bmp_carname_sphan.tpl",
      "bmp_f/carname/bmp_carname_sphan.tpl", "bmp_s/carname/bmp_carname_sphan.tpl",
      "bmp_i/carname/bmp_carname_sphan.tpl", "bmp/carname/bmp_carname_sphan.tpl", "BMP_CARNAME_SPHAN"},
     NULL,
     0, {0}},
    /*  80 */
    {0,
     {"bmp_e/carname/bmp_carname_spira.tpl", "bmp_g/carname/bmp_carname_spira.tpl",
      "bmp_f/carname/bmp_carname_spira.tpl", "bmp_s/carname/bmp_carname_spira.tpl",
      "bmp_i/carname/bmp_carname_spira.tpl", "bmp/carname/bmp_carname_spira.tpl", "BMP_CARNAME_SPIRA"},
     NULL,
     0, {0}},
    /*  81 */
    {0,
     {"bmp_e/carname/bmp_carname_srat.tpl", "bmp_g/carname/bmp_carname_srat.tpl", "bmp_f/carname/bmp_carname_srat.tpl",
      "bmp_s/carname/bmp_carname_srat.tpl", "bmp_i/carname/bmp_carname_srat.tpl", "bmp/carname/bmp_carname_srat.tpl",
      "BMP_CARNAME_SRAT"},
     NULL,
     0, {0}},
    /*  82 */
    {0,
     {"bmp_e/carname/bmp_carname_tnori.tpl", "bmp_g/carname/bmp_carname_tnori.tpl",
      "bmp_f/carname/bmp_carname_tnori.tpl", "bmp_s/carname/bmp_carname_tnori.tpl",
      "bmp_i/carname/bmp_carname_tnori.tpl", "bmp/carname/bmp_carname_tnori.tpl", "BMP_CARNAME_TNORI"},
     NULL,
     0, {0}},
    /*  83 */
    {0,
     {"bmp_e/carname/bmp_carname_wboar.tpl", "bmp_g/carname/bmp_carname_wboar.tpl",
      "bmp_f/carname/bmp_carname_wboar.tpl", "bmp_s/carname/bmp_carname_wboar.tpl",
      "bmp_i/carname/bmp_carname_wboar.tpl", "bmp/carname/bmp_carname_wboar.tpl", "BMP_CARNAME_WBOAR"},
     NULL,
     0, {0}},
    /*  84 */
    {0,
     {"bmp_e/carname/bmp_carname_wcat.tpl", "bmp_g/carname/bmp_carname_wcat.tpl", "bmp_f/carname/bmp_carname_wcat.tpl",
      "bmp_s/carname/bmp_carname_wcat.tpl", "bmp_i/carname/bmp_carname_wcat.tpl", "bmp/carname/bmp_carname_wcat.tpl",
      "BMP_CARNAME_WCAT"},
     NULL,
     0, {0}},
    /*  85 */
    {0,
     {"bmp_e/carname/bmp_carname_wgoose.tpl", "bmp_g/carname/bmp_carname_wgoose.tpl",
      "bmp_f/carname/bmp_carname_wgoose.tpl", "bmp_s/carname/bmp_carname_wgoose.tpl",
      "bmp_i/carname/bmp_carname_wgoose.tpl", "bmp/carname/bmp_carname_wgoose.tpl", "BMP_CARNAME_WGOOSE"},
     NULL,
     0, {0}},
    /*  86 */
    {0,
     {"bmp_e/carname/bmp_carname_wwasp.tpl", "bmp_g/carname/bmp_carname_wwasp.tpl",
      "bmp_f/carname/bmp_carname_wwasp.tpl", "bmp_s/carname/bmp_carname_wwasp.tpl",
      "bmp_i/carname/bmp_carname_wwasp.tpl", "bmp/carname/bmp_carname_wwasp.tpl", "BMP_CARNAME_WWASP"},
     NULL,
     0, {0}},
    /*  87 */
    {0,
     {"bmp_e/bmp_cha_arrow.tpl.lz", "bmp_g/bmp_cha_arrow.tpl.lz", "bmp_f/bmp_cha_arrow.tpl.lz",
      "bmp_s/bmp_cha_arrow.tpl.lz", "bmp_i/bmp_cha_arrow.tpl.lz", "bmp/bmp_cha_arrow.tpl.lz", "BMP_CHA_ARROW"},
     NULL,
     0, {0}},
    /*  88 */
    {0,
     {"bmp_e/bmp_cha_baba.tpl.lz", "bmp_g/bmp_cha_baba.tpl.lz", "bmp_f/bmp_cha_baba.tpl.lz",
      "bmp_s/bmp_cha_baba.tpl.lz", "bmp_i/bmp_cha_baba.tpl.lz", "bmp/bmp_cha_baba.tpl.lz", "BMP_CHA_BABA"},
     NULL,
     0, {0}},
    /*  89 */
    {0,
     {"bmp_e/bmp_cha_beastman.tpl.lz", "bmp_g/bmp_cha_beastman.tpl.lz", "bmp_f/bmp_cha_beastman.tpl.lz",
      "bmp_s/bmp_cha_beastman.tpl.lz", "bmp_i/bmp_cha_beastman.tpl.lz", "bmp/bmp_cha_beastman.tpl.lz",
      "BMP_CHA_BEASTMAN"},
     NULL,
     0, {0}},
    /*  90 */
    {0,
     {"bmp_e/bmp_cha_billy.tpl.lz", "bmp_g/bmp_cha_billy.tpl.lz", "bmp_f/bmp_cha_billy.tpl.lz",
      "bmp_s/bmp_cha_billy.tpl.lz", "bmp_i/bmp_cha_billy.tpl.lz", "bmp/bmp_cha_billy.tpl.lz", "BMP_CHA_BILLY"},
     NULL,
     0, {0}},
    /*  91 */
    {0,
     {"bmp_e/bmp_cha_blood.tpl.lz", "bmp_g/bmp_cha_blood.tpl.lz", "bmp_f/bmp_cha_blood.tpl.lz",
      "bmp_s/bmp_cha_blood.tpl.lz", "bmp_i/bmp_cha_blood.tpl.lz", "bmp/bmp_cha_blood.tpl.lz", "BMP_CHA_BLOOD"},
     NULL,
     0, {0}},
    /*  92 */
    {0,
     {"bmp_e/bmp_cha_boss.tpl.lz", "bmp_g/bmp_cha_boss.tpl.lz", "bmp_f/bmp_cha_boss.tpl.lz",
      "bmp_s/bmp_cha_boss.tpl.lz", "bmp_i/bmp_cha_boss.tpl.lz", "bmp/bmp_cha_boss.tpl.lz", "BMP_CHA_BOSS"},
     NULL,
     0, {0}},
    /*  93 */
    {0,
     {"bmp_e/bmp_cha_clash.tpl.lz", "bmp_g/bmp_cha_clash.tpl.lz", "bmp_f/bmp_cha_clash.tpl.lz",
      "bmp_s/bmp_cha_clash.tpl.lz", "bmp_i/bmp_cha_clash.tpl.lz", "bmp/bmp_cha_clash.tpl.lz", "BMP_CHA_CLASH"},
     NULL,
     0, {0}},
    /*  94 */
    {0,
     {"bmp_e/bmp_cha_dai.tpl.lz", "bmp_g/bmp_cha_dai.tpl.lz", "bmp_f/bmp_cha_dai.tpl.lz", "bmp_s/bmp_cha_dai.tpl.lz",
      "bmp_i/bmp_cha_dai.tpl.lz", "bmp/bmp_cha_dai.tpl.lz", "BMP_CHA_DAI"},
     NULL,
     0, {0}},
    /*  95 */
    {0,
     {"bmp_e/bmp_cha_daigoroh.tpl.lz", "bmp_g/bmp_cha_daigoroh.tpl.lz", "bmp_f/bmp_cha_daigoroh.tpl.lz",
      "bmp_s/bmp_cha_daigoroh.tpl.lz", "bmp_i/bmp_cha_daigoroh.tpl.lz", "bmp/bmp_cha_daigoroh.tpl.lz",
      "BMP_CHA_DAIGOROH"},
     NULL,
     0, {0}},
    /*  96 */
    {0,
     {"bmp_e/bmp_cha_digiboy.tpl.lz", "bmp_g/bmp_cha_digiboy.tpl.lz", "bmp_f/bmp_cha_digiboy.tpl.lz",
      "bmp_s/bmp_cha_digiboy.tpl.lz", "bmp_i/bmp_cha_digiboy.tpl.lz", "bmp/bmp_cha_digiboy.tpl.lz", "BMP_CHA_DIGIBOY"},
     NULL,
     0, {0}},
    /*  97 */
    {0,
     {"bmp_e/bmp_cha_don.tpl.lz", "bmp_g/bmp_cha_don.tpl.lz", "bmp_f/bmp_cha_don.tpl.lz", "bmp_s/bmp_cha_don.tpl.lz",
      "bmp_i/bmp_cha_don.tpl.lz", "bmp/bmp_cha_don.tpl.lz", "BMP_CHA_DON"},
     NULL,
     0, {0}},
    /*  98 */
    {0,
     {"bmp_e/bmp_cha_draq.tpl.lz", "bmp_g/bmp_cha_draq.tpl.lz", "bmp_f/bmp_cha_draq.tpl.lz",
      "bmp_s/bmp_cha_draq.tpl.lz", "bmp_i/bmp_cha_draq.tpl.lz", "bmp/bmp_cha_draq.tpl.lz", "BMP_CHA_DRAQ"},
     NULL,
     0, {0}},
    /*  99 */
    {0,
     {"bmp_e/bmp_cha_ead.tpl.lz", "bmp_g/bmp_cha_ead.tpl.lz", "bmp_f/bmp_cha_ead.tpl.lz", "bmp_s/bmp_cha_ead.tpl.lz",
      "bmp_i/bmp_cha_ead.tpl.lz", "bmp/bmp_cha_ead.tpl.lz", "BMP_CHA_EAD"},
     NULL,
     0, {0}},
    /* 100 */
    {0,
     {"bmp_e/bmp_cha_falcon.tpl.lz", "bmp_g/bmp_cha_falcon.tpl.lz", "bmp_f/bmp_cha_falcon.tpl.lz",
      "bmp_s/bmp_cha_falcon.tpl.lz", "bmp_i/bmp_cha_falcon.tpl.lz", "bmp/bmp_cha_falcon.tpl.lz", "BMP_CHA_FALCON"},
     NULL,
     0, {0}},
    /* 101 */
    {0,
     {"bmp_e/bmp_cha_gazelle.tpl.lz", "bmp_g/bmp_cha_gazelle.tpl.lz", "bmp_f/bmp_cha_gazelle.tpl.lz",
      "bmp_s/bmp_cha_gazelle.tpl.lz", "bmp_i/bmp_cha_gazelle.tpl.lz", "bmp/bmp_cha_gazelle.tpl.lz", "BMP_CHA_GAZELLE"},
     NULL,
     0, {0}},
    /* 102 */
    {0,
     {"bmp_e/bmp_cha_gen.tpl.lz", "bmp_g/bmp_cha_gen.tpl.lz", "bmp_f/bmp_cha_gen.tpl.lz", "bmp_s/bmp_cha_gen.tpl.lz",
      "bmp_i/bmp_cha_gen.tpl.lz", "bmp/bmp_cha_gen.tpl.lz", "BMP_CHA_GEN"},
     NULL,
     0, {0}},
    /* 103 */
    {0,
     {"bmp_e/bmp_cha_goma.tpl.lz", "bmp_g/bmp_cha_goma.tpl.lz", "bmp_f/bmp_cha_goma.tpl.lz",
      "bmp_s/bmp_cha_goma.tpl.lz", "bmp_i/bmp_cha_goma.tpl.lz", "bmp/bmp_cha_goma.tpl.lz", "BMP_CHA_GOMA"},
     NULL,
     0, {0}},
    /* 104 */
    {0,
     {"bmp_e/bmp_cha_gordon.tpl.lz", "bmp_g/bmp_cha_gordon.tpl.lz", "bmp_f/bmp_cha_gordon.tpl.lz",
      "bmp_s/bmp_cha_gordon.tpl.lz", "bmp_i/bmp_cha_gordon.tpl.lz", "bmp/bmp_cha_gordon.tpl.lz", "BMP_CHA_GORDON"},
     NULL,
     0, {0}},
    /* 105 */
    {0,
     {"bmp_e/bmp_cha_goroh.tpl.lz", "bmp_g/bmp_cha_goroh.tpl.lz", "bmp_f/bmp_cha_goroh.tpl.lz",
      "bmp_s/bmp_cha_goroh.tpl.lz", "bmp_i/bmp_cha_goroh.tpl.lz", "bmp/bmp_cha_goroh.tpl.lz", "BMP_CHA_GOROH"},
     NULL,
     0, {0}},
    /* 106 */
    {0,
     {"bmp_e/bmp_cha_guster.tpl.lz", "bmp_g/bmp_cha_guster.tpl.lz", "bmp_f/bmp_cha_guster.tpl.lz",
      "bmp_s/bmp_cha_guster.tpl.lz", "bmp_i/bmp_cha_guster.tpl.lz", "bmp/bmp_cha_guster.tpl.lz", "BMP_CHA_GUSTER"},
     NULL,
     0, {0}},
    /* 107 */
    {0,
     {"bmp_e/bmp_cha_jack.tpl.lz", "bmp_g/bmp_cha_jack.tpl.lz", "bmp_f/bmp_cha_jack.tpl.lz",
      "bmp_s/bmp_cha_jack.tpl.lz", "bmp_i/bmp_cha_jack.tpl.lz", "bmp/bmp_cha_jack.tpl.lz", "BMP_CHA_JACK"},
     NULL,
     0, {0}},
    /* 108 */
    {0,
     {"bmp_e/bmp_cha_james.tpl.lz", "bmp_g/bmp_cha_james.tpl.lz", "bmp_f/bmp_cha_james.tpl.lz",
      "bmp_s/bmp_cha_james.tpl.lz", "bmp_i/bmp_cha_james.tpl.lz", "bmp/bmp_cha_james.tpl.lz", "BMP_CHA_JAMES"},
     NULL,
     0, {0}},
    /* 109 */
    {0,
     {"bmp_e/bmp_cha_jody.tpl.lz", "bmp_g/bmp_cha_jody.tpl.lz", "bmp_f/bmp_cha_jody.tpl.lz",
      "bmp_s/bmp_cha_jody.tpl.lz", "bmp_i/bmp_cha_jody.tpl.lz", "bmp/bmp_cha_jody.tpl.lz", "BMP_CHA_JODY"},
     NULL,
     0, {0}},
    /* 110 */
    {0,
     {"bmp_e/bmp_cha_kate.tpl.lz", "bmp_g/bmp_cha_kate.tpl.lz", "bmp_f/bmp_cha_kate.tpl.lz",
      "bmp_s/bmp_cha_kate.tpl.lz", "bmp_i/bmp_cha_kate.tpl.lz", "bmp/bmp_cha_kate.tpl.lz", "BMP_CHA_KATE"},
     NULL,
     0, {0}},
    /* 111 */
    {0,
     {"bmp_e/bmp_cha_leon.tpl.lz", "bmp_g/bmp_cha_leon.tpl.lz", "bmp_f/bmp_cha_leon.tpl.lz",
      "bmp_s/bmp_cha_leon.tpl.lz", "bmp_i/bmp_cha_leon.tpl.lz", "bmp/bmp_cha_leon.tpl.lz", "BMP_CHA_LEON"},
     NULL,
     0, {0}},
    /* 112 */
    {0,
     {"bmp_e/bmp_cha_lily.tpl.lz", "bmp_g/bmp_cha_lily.tpl.lz", "bmp_f/bmp_cha_lily.tpl.lz",
      "bmp_s/bmp_cha_lily.tpl.lz", "bmp_i/bmp_cha_lily.tpl.lz", "bmp/bmp_cha_lily.tpl.lz", "BMP_CHA_LILY"},
     NULL,
     0, {0}},
    /* 113 */
    {0,
     {"bmp_e/bmp_cha_michael.tpl.lz", "bmp_g/bmp_cha_michael.tpl.lz", "bmp_f/bmp_cha_michael.tpl.lz",
      "bmp_s/bmp_cha_michael.tpl.lz", "bmp_i/bmp_cha_michael.tpl.lz", "bmp/bmp_cha_michael.tpl.lz", "BMP_CHA_MICHAEL"},
     NULL,
     0, {0}},
    /* 114 */
    {0,
     {"bmp_e/bmp_cha_mrs.tpl.lz", "bmp_g/bmp_cha_mrs.tpl.lz", "bmp_f/bmp_cha_mrs.tpl.lz", "bmp_s/bmp_cha_mrs.tpl.lz",
      "bmp_i/bmp_cha_mrs.tpl.lz", "bmp/bmp_cha_mrs.tpl.lz", "BMP_CHA_MRS"},
     NULL,
     0, {0}},
    /* 115 */
    {0,
     {"bmp_e/bmp_cha_neelsen.tpl.lz", "bmp_g/bmp_cha_neelsen.tpl.lz", "bmp_f/bmp_cha_neelsen.tpl.lz",
      "bmp_s/bmp_cha_neelsen.tpl.lz", "bmp_i/bmp_cha_neelsen.tpl.lz", "bmp/bmp_cha_neelsen.tpl.lz", "BMP_CHA_NEELSEN"},
     NULL,
     0, {0}},
    /* 116 */
    {0,
     {"bmp_e/bmp_cha_octman.tpl.lz", "bmp_g/bmp_cha_octman.tpl.lz", "bmp_f/bmp_cha_octman.tpl.lz",
      "bmp_s/bmp_cha_octman.tpl.lz", "bmp_i/bmp_cha_octman.tpl.lz", "bmp/bmp_cha_octman.tpl.lz", "BMP_CHA_OCTMAN"},
     NULL,
     0, {0}},
    /* 117 */
    {0,
     {"bmp_e/bmp_cha_pico.tpl.lz", "bmp_g/bmp_cha_pico.tpl.lz", "bmp_f/bmp_cha_pico.tpl.lz",
      "bmp_s/bmp_cha_pico.tpl.lz", "bmp_i/bmp_cha_pico.tpl.lz", "bmp/bmp_cha_pico.tpl.lz", "BMP_CHA_PICO"},
     NULL,
     0, {0}},
    /* 118 */
    {0,
     {"bmp_e/bmp_cha_pj.tpl.lz", "bmp_g/bmp_cha_pj.tpl.lz", "bmp_f/bmp_cha_pj.tpl.lz", "bmp_s/bmp_cha_pj.tpl.lz",
      "bmp_i/bmp_cha_pj.tpl.lz", "bmp/bmp_cha_pj.tpl.lz", "BMP_CHA_PJ"},
     NULL,
     0, {0}},
    /* 119 */
    {0,
     {"bmp_e/bmp_cha_prisia.tpl.lz", "bmp_g/bmp_cha_prisia.tpl.lz", "bmp_f/bmp_cha_prisia.tpl.lz",
      "bmp_s/bmp_cha_prisia.tpl.lz", "bmp_i/bmp_cha_prisia.tpl.lz", "bmp/bmp_cha_prisia.tpl.lz", "BMP_CHA_PRISIA"},
     NULL,
     0, {0}},
    /* 120 */
    {0,
     {"bmp_e/bmp_cha_qqq.tpl.lz", "bmp_g/bmp_cha_qqq.tpl.lz", "bmp_f/bmp_cha_qqq.tpl.lz", "bmp_s/bmp_cha_qqq.tpl.lz",
      "bmp_i/bmp_cha_qqq.tpl.lz", "bmp/bmp_cha_qqq.tpl.lz", "BMP_CHA_QQQ"},
     NULL,
     0, {0}},
    /* 121 */
    {0,
     {"bmp_e/bmp_cha_rex.tpl.lz", "bmp_g/bmp_cha_rex.tpl.lz", "bmp_f/bmp_cha_rex.tpl.lz", "bmp_s/bmp_cha_rex.tpl.lz",
      "bmp_i/bmp_cha_rex.tpl.lz", "bmp/bmp_cha_rex.tpl.lz", "BMP_CHA_REX"},
     NULL,
     0, {0}},
    /* 122 */
    {0,
     {"bmp_e/bmp_cha_roger.tpl.lz", "bmp_g/bmp_cha_roger.tpl.lz", "bmp_f/bmp_cha_roger.tpl.lz",
      "bmp_s/bmp_cha_roger.tpl.lz", "bmp_i/bmp_cha_roger.tpl.lz", "bmp/bmp_cha_roger.tpl.lz", "BMP_CHA_ROGER"},
     NULL,
     0, {0}},
    /* 123 */
    {0,
     {"bmp_e/bmp_cha_san.tpl.lz", "bmp_g/bmp_cha_san.tpl.lz", "bmp_f/bmp_cha_san.tpl.lz", "bmp_s/bmp_cha_san.tpl.lz",
      "bmp_i/bmp_cha_san.tpl.lz", "bmp/bmp_cha_san.tpl.lz", "BMP_CHA_SAN"},
     NULL,
     0, {0}},
    /* 124 */
    {0,
     {"bmp_e/bmp_cha_shadow.tpl.lz", "bmp_g/bmp_cha_shadow.tpl.lz", "bmp_f/bmp_cha_shadow.tpl.lz",
      "bmp_s/bmp_cha_shadow.tpl.lz", "bmp_i/bmp_cha_shadow.tpl.lz", "bmp/bmp_cha_shadow.tpl.lz", "BMP_CHA_SHADOW"},
     NULL,
     0, {0}},
    /* 125 */
    {0,
     {"bmp_e/bmp_cha_sherlock.tpl.lz", "bmp_g/bmp_cha_sherlock.tpl.lz", "bmp_f/bmp_cha_sherlock.tpl.lz",
      "bmp_s/bmp_cha_sherlock.tpl.lz", "bmp_i/bmp_cha_sherlock.tpl.lz", "bmp/bmp_cha_sherlock.tpl.lz",
      "BMP_CHA_SHERLOCK"},
     NULL,
     0, {0}},
    /* 126 */
    {0,
     {"bmp_e/bmp_cha_shio.tpl.lz", "bmp_g/bmp_cha_shio.tpl.lz", "bmp_f/bmp_cha_shio.tpl.lz",
      "bmp_s/bmp_cha_shio.tpl.lz", "bmp_i/bmp_cha_shio.tpl.lz", "bmp/bmp_cha_shio.tpl.lz", "BMP_CHA_SHIO"},
     NULL,
     0, {0}},
    /* 127 */
    {0,
     {"bmp_e/bmp_cha_spade.tpl.lz", "bmp_g/bmp_cha_spade.tpl.lz", "bmp_f/bmp_cha_spade.tpl.lz",
      "bmp_s/bmp_cha_spade.tpl.lz", "bmp_i/bmp_cha_spade.tpl.lz", "bmp/bmp_cha_spade.tpl.lz", "BMP_CHA_SPADE"},
     NULL,
     0, {0}},
    /* 128 */
    {0,
     {"bmp_e/bmp_cha_stewart.tpl.lz", "bmp_g/bmp_cha_stewart.tpl.lz", "bmp_f/bmp_cha_stewart.tpl.lz",
      "bmp_s/bmp_cha_stewart.tpl.lz", "bmp_i/bmp_cha_stewart.tpl.lz", "bmp/bmp_cha_stewart.tpl.lz", "BMP_CHA_STEWART"},
     NULL,
     0, {0}},
    /* 129 */
    {0,
     {"bmp_e/bmp_cha_tanaka.tpl.lz", "bmp_g/bmp_cha_tanaka.tpl.lz", "bmp_f/bmp_cha_tanaka.tpl.lz",
      "bmp_s/bmp_cha_tanaka.tpl.lz", "bmp_i/bmp_cha_tanaka.tpl.lz", "bmp/bmp_cha_tanaka.tpl.lz", "BMP_CHA_TANAKA"},
     NULL,
     0, {0}},
    /* 130 */
    {0,
     {"bmp_e/bmp_cha_zoda.tpl.lz", "bmp_g/bmp_cha_zoda.tpl.lz", "bmp_f/bmp_cha_zoda.tpl.lz",
      "bmp_s/bmp_cha_zoda.tpl.lz", "bmp_i/bmp_cha_zoda.tpl.lz", "bmp/bmp_cha_zoda.tpl.lz", "BMP_CHA_ZODA"},
     NULL,
     0, {0}},
    /* 131 */
    {0,
     {"bmp_e/bmp_compo.tpl.lz", "bmp_g/bmp_compo.tpl.lz", "bmp_f/bmp_compo.tpl.lz", "bmp_s/bmp_compo.tpl.lz",
      "bmp_i/bmp_compo.tpl.lz", "bmp/bmp_compo.tpl.lz", "BMP_COMPO"},
     NULL,
     0, {0}},
    /* 132 */
    {0,
     {"bmp_e/bmp_conf.tpl.lz", "bmp_g/bmp_conf.tpl.lz", "bmp_f/bmp_conf.tpl.lz", "bmp_s/bmp_conf.tpl.lz",
      "bmp_i/bmp_conf.tpl.lz", "bmp/bmp_conf.tpl.lz", "BMP_CONF"},
     NULL,
     0, {0}},
    /* 133 */
    {0,
     {"bmp_e/bmp_cus.tpl.lz", "bmp_g/bmp_cus.tpl.lz", "bmp_f/bmp_cus.tpl.lz", "bmp_s/bmp_cus.tpl.lz",
      "bmp_i/bmp_cus.tpl.lz", "bmp/bmp_cus.tpl.lz", "BMP_CUS"},
     NULL,
     0, {0}},
    /* 134 */
    {0,
     {"bmp_e/bmp_emb.tpl.lz", "bmp_g/bmp_emb.tpl.lz", "bmp_f/bmp_emb.tpl.lz", "bmp_s/bmp_emb.tpl.lz",
      "bmp_i/bmp_emb.tpl.lz", "bmp/bmp_emb.tpl.lz", "BMP_EMB"},
     NULL,
     0, {0}},
    /* 135 */
    {0,
     {"bmp_e/bmp_end.tpl.lz", "bmp_g/bmp_end.tpl.lz", "bmp_f/bmp_end.tpl.lz", "bmp_s/bmp_end.tpl.lz",
      "bmp_i/bmp_end.tpl.lz", "bmp/bmp_end.tpl.lz", "BMP_END"},
     NULL,
     0, {0}},
    /* 136 */
    {0,
     {"bmp_e/bmp_face.tpl.lz", "bmp_g/bmp_face.tpl.lz", "bmp_f/bmp_face.tpl.lz", "bmp_s/bmp_face.tpl.lz",
      "bmp_i/bmp_face.tpl.lz", "bmp/bmp_face.tpl.lz", "BMP_FACE"},
     NULL,
     0, {0}},
    /* 137 */
    {0,
     {"bmp_e/bmp_gar.tpl.lz", "bmp_g/bmp_gar.tpl.lz", "bmp_f/bmp_gar.tpl.lz", "bmp_s/bmp_gar.tpl.lz",
      "bmp_i/bmp_gar.tpl.lz", "bmp/bmp_gar.tpl.lz", "BMP_GAR"},
     NULL,
     0, {0}},
    /* 138 */
    {0,
     {"bmp_e/bmp_gov.tpl.lz", "bmp_g/bmp_gov.tpl.lz", "bmp_f/bmp_gov.tpl.lz", "bmp_s/bmp_gov.tpl.lz",
      "bmp_i/bmp_gov.tpl.lz", "bmp/bmp_gov.tpl.lz", "BMP_GOV"},
     NULL,
     0, {0}},
    /* 139 */
    {0,
     {"bmp_e/bmp_gra.tpl.lz", "bmp_g/bmp_gra.tpl.lz", "bmp_f/bmp_gra.tpl.lz", "bmp_s/bmp_gra.tpl.lz",
      "bmp_i/bmp_gra.tpl.lz", "bmp/bmp_gra.tpl.lz", "BMP_GRA"},
     NULL,
     0, {0}},
    /* 140 */
    {0,
     {"bmp_e/bmp_int.tpl.lz", "bmp_g/bmp_int.tpl.lz", "bmp_f/bmp_int.tpl.lz", "bmp_s/bmp_int.tpl.lz",
      "bmp_i/bmp_int.tpl.lz", "bmp/bmp_int.tpl.lz", "BMP_INT"},
     NULL,
     0, {0}},
    /* 141 */
    {0,
     {"bmp_e/bmp_item.tpl.lz", "bmp_g/bmp_item.tpl.lz", "bmp_f/bmp_item.tpl.lz", "bmp_s/bmp_item.tpl.lz",
      "bmp_i/bmp_item.tpl.lz", "bmp/bmp_item.tpl.lz", "BMP_ITEM"},
     NULL,
     0, {0}},
    /* 142 */
    {0,
     {"bmp_e/bmp_logo.tpl.lz", "bmp_g/bmp_logo.tpl.lz", "bmp_f/bmp_logo.tpl.lz", "bmp_s/bmp_logo.tpl.lz",
      "bmp_i/bmp_logo.tpl.lz", "bmp/bmp_logo.tpl.lz", "BMP_LOGO"},
     NULL,
     0, {0}},
    /* 143 */
    {0,
     {"bmp_e/bmp_name.tpl.lz", "bmp_g/bmp_name.tpl.lz", "bmp_f/bmp_name.tpl.lz", "bmp_s/bmp_name.tpl.lz",
      "bmp_i/bmp_name.tpl.lz", "bmp/bmp_name.tpl.lz", "BMP_NAME"},
     NULL,
     0, {0}},
    /* 144 */
    {0,
     {"bmp_e/bmp_opt.tpl.lz", "bmp_g/bmp_opt.tpl.lz", "bmp_f/bmp_opt.tpl.lz", "bmp_s/bmp_opt.tpl.lz",
      "bmp_i/bmp_opt.tpl.lz", "bmp/bmp_opt.tpl.lz", "BMP_OPT"},
     NULL,
     0, {0}},
    /* 145 */
    {0,
     {"bmp_e/bmp_pas.tpl.lz", "bmp_g/bmp_pas.tpl.lz", "bmp_f/bmp_pas.tpl.lz", "bmp_s/bmp_pas.tpl.lz",
      "bmp_i/bmp_pas.tpl.lz", "bmp/bmp_pas.tpl.lz", "BMP_PAS"},
     NULL,
     0, {0}},
    /* 146 */
    {0,
     {"bmp_e/bmp_pil.tpl.lz", "bmp_g/bmp_pil.tpl.lz", "bmp_f/bmp_pil.tpl.lz", "bmp_s/bmp_pil.tpl.lz",
      "bmp_i/bmp_pil.tpl.lz", "bmp/bmp_pil.tpl.lz", "BMP_PIL"},
     NULL,
     0, {0}},
    /* 147 */
    {0,
     {"bmp_e/bmp_pro.tpl.lz", "bmp_g/bmp_pro.tpl.lz", "bmp_f/bmp_pro.tpl.lz", "bmp_s/bmp_pro.tpl.lz",
      "bmp_i/bmp_pro.tpl.lz", "bmp/bmp_pro.tpl.lz", "BMP_PRO"},
     NULL,
     0, {0}},
    /* 148 */
    {0,
     {"bmp_e/bmp_rac.tpl.lz", "bmp_g/bmp_rac.tpl.lz", "bmp_f/bmp_rac.tpl.lz", "bmp_s/bmp_rac.tpl.lz",
      "bmp_i/bmp_rac.tpl.lz", "bmp/bmp_rac.tpl.lz", "BMP_RAC"},
     NULL,
     0, {0}},
    /* 149 */
    {0,
     {"bmp_e/bmp_rank.tpl.lz", "bmp_g/bmp_rank.tpl.lz", "bmp_f/bmp_rank.tpl.lz", "bmp_s/bmp_rank.tpl.lz",
      "bmp_i/bmp_rank.tpl.lz", "bmp/bmp_rank.tpl.lz", "BMP_RANK"},
     NULL,
     0, {0}},
    /* 150 */
    {0,
     {"bmp_e/bmp_rep.tpl.lz", "bmp_g/bmp_rep.tpl.lz", "bmp_f/bmp_rep.tpl.lz", "bmp_s/bmp_rep.tpl.lz",
      "bmp_i/bmp_rep.tpl.lz", "bmp/bmp_rep.tpl.lz", "BMP_REP"},
     NULL,
     0, {0}},
    /* 151 */
    {0,
     {"bmp_e/bmp_res.tpl.lz", "bmp_g/bmp_res.tpl.lz", "bmp_f/bmp_res.tpl.lz", "bmp_s/bmp_res.tpl.lz",
      "bmp_i/bmp_res.tpl.lz", "bmp/bmp_res.tpl.lz", "BMP_RES"},
     NULL,
     0, {0}},
    /* 152 */
    {0,
     {"bmp_e/bmp_resac.tpl.lz", "bmp_g/bmp_resac.tpl.lz", "bmp_f/bmp_resac.tpl.lz", "bmp_s/bmp_resac.tpl.lz",
      "bmp_i/bmp_resac.tpl.lz", "bmp/bmp_resac.tpl.lz", "BMP_RESAC"},
     NULL,
     0, {0}},
    /* 153 */
    {0,
     {"bmp_e/bmp_resgc.tpl.lz", "bmp_g/bmp_resgc.tpl.lz", "bmp_f/bmp_resgc.tpl.lz", "bmp_s/bmp_resgc.tpl.lz",
      "bmp_i/bmp_resgc.tpl.lz", "bmp/bmp_resgc.tpl.lz", "BMP_RESGC"},
     NULL,
     0, {0}},
    /* 154 */
    {0,
     {"bmp_e/bmp_sel.tpl.lz", "bmp_g/bmp_sel.tpl.lz", "bmp_f/bmp_sel.tpl.lz", "bmp_s/bmp_sel.tpl.lz",
      "bmp_i/bmp_sel.tpl.lz", "bmp/bmp_sel.tpl.lz", "BMP_SEL"},
     NULL,
     0, {0}},
    /* 155 */
    {0,
     {"bmp_e/bmp_sel1p.tpl.lz", "bmp_g/bmp_sel1p.tpl.lz", "bmp_f/bmp_sel1p.tpl.lz", "bmp_s/bmp_sel1p.tpl.lz",
      "bmp_i/bmp_sel1p.tpl.lz", "bmp/bmp_sel1p.tpl.lz", "BMP_SEL1P"},
     NULL,
     0, {0}},
    /* 156 */
    {0,
     {"bmp_e/bmp_sel1w.tpl.lz", "bmp_g/bmp_sel1w.tpl.lz", "bmp_f/bmp_sel1w.tpl.lz", "bmp_s/bmp_sel1w.tpl.lz",
      "bmp_i/bmp_sel1w.tpl.lz", "bmp/bmp_sel1w.tpl.lz", "BMP_SEL1W"},
     NULL,
     0, {0}},
    /* 157 */
    {0,
     {"bmp_e/bmp_sel4p.tpl.lz", "bmp_g/bmp_sel4p.tpl.lz", "bmp_f/bmp_sel4p.tpl.lz", "bmp_s/bmp_sel4p.tpl.lz",
      "bmp_i/bmp_sel4p.tpl.lz", "bmp/bmp_sel4p.tpl.lz", "BMP_SEL4P"},
     NULL,
     0, {0}},
    /* 158 */
    {0,
     {"bmp_e/bmp_selac.tpl.lz", "bmp_g/bmp_selac.tpl.lz", "bmp_f/bmp_selac.tpl.lz", "bmp_s/bmp_selac.tpl.lz",
      "bmp_i/bmp_selac.tpl.lz", "bmp/bmp_selac.tpl.lz", "BMP_SELAC"},
     NULL,
     0, {0}},
    /* 159 */
    {0,
     {"bmp_e/bmp_selaf.tpl.lz", "bmp_g/bmp_selaf.tpl.lz", "bmp_f/bmp_selaf.tpl.lz", "bmp_s/bmp_selaf.tpl.lz",
      "bmp_i/bmp_selaf.tpl.lz", "bmp/bmp_selaf.tpl.lz", "BMP_SELAF"},
     NULL,
     0, {0}},
    /* 160 */
    {0,
     {"bmp_e/bmp_selfa.tpl.lz", "bmp_g/bmp_selfa.tpl.lz", "bmp_f/bmp_selfa.tpl.lz", "bmp_s/bmp_selfa.tpl.lz",
      "bmp_i/bmp_selfa.tpl.lz", "bmp/bmp_selfa.tpl.lz", "BMP_SELFA"},
     NULL,
     0, {0}},
    /* 161 */
    {0,
     {"bmp_e/bmp_selgf.tpl.lz", "bmp_g/bmp_selgf.tpl.lz", "bmp_f/bmp_selgf.tpl.lz", "bmp_s/bmp_selgf.tpl.lz",
      "bmp_i/bmp_selgf.tpl.lz", "bmp/bmp_selgf.tpl.lz", "BMP_SELGF"},
     NULL,
     0, {0}},
    /* 162 */
    {0,
     {"bmp_e/bmp_selta.tpl.lz", "bmp_g/bmp_selta.tpl.lz", "bmp_f/bmp_selta.tpl.lz", "bmp_s/bmp_selta.tpl.lz",
      "bmp_i/bmp_selta.tpl.lz", "bmp/bmp_selta.tpl.lz", "BMP_SELTA"},
     NULL,
     0, {0}},
    /* 163 */
    {0,
     {"bmp_e/bmp_shop.tpl.lz", "bmp_g/bmp_shop.tpl.lz", "bmp_f/bmp_shop.tpl.lz", "bmp_s/bmp_shop.tpl.lz",
      "bmp_i/bmp_shop.tpl.lz", "bmp/bmp_shop.tpl.lz", "BMP_SHOP"},
     NULL,
     0, {0}},
    /* 164 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto01.tpl", "bmp_g/sstg/bmp_sstg_sto01.tpl", "bmp_f/sstg/bmp_sstg_sto01.tpl",
      "bmp_s/sstg/bmp_sstg_sto01.tpl", "bmp_i/sstg/bmp_sstg_sto01.tpl", "bmp/sstg/bmp_sstg_sto01.tpl",
      "BMP_SSTG_STO01"},
     NULL,
     0, {0}},
    /* 165 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto02.tpl", "bmp_g/sstg/bmp_sstg_sto02.tpl", "bmp_f/sstg/bmp_sstg_sto02.tpl",
      "bmp_s/sstg/bmp_sstg_sto02.tpl", "bmp_i/sstg/bmp_sstg_sto02.tpl", "bmp/sstg/bmp_sstg_sto02.tpl",
      "BMP_SSTG_STO02"},
     NULL,
     0, {0}},
    /* 166 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto03.tpl", "bmp_g/sstg/bmp_sstg_sto03.tpl", "bmp_f/sstg/bmp_sstg_sto03.tpl",
      "bmp_s/sstg/bmp_sstg_sto03.tpl", "bmp_i/sstg/bmp_sstg_sto03.tpl", "bmp/sstg/bmp_sstg_sto03.tpl",
      "BMP_SSTG_STO03"},
     NULL,
     0, {0}},
    /* 167 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto04.tpl", "bmp_g/sstg/bmp_sstg_sto04.tpl", "bmp_f/sstg/bmp_sstg_sto04.tpl",
      "bmp_s/sstg/bmp_sstg_sto04.tpl", "bmp_i/sstg/bmp_sstg_sto04.tpl", "bmp/sstg/bmp_sstg_sto04.tpl",
      "BMP_SSTG_STO04"},
     NULL,
     0, {0}},
    /* 168 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto05.tpl", "bmp_g/sstg/bmp_sstg_sto05.tpl", "bmp_f/sstg/bmp_sstg_sto05.tpl",
      "bmp_s/sstg/bmp_sstg_sto05.tpl", "bmp_i/sstg/bmp_sstg_sto05.tpl", "bmp/sstg/bmp_sstg_sto05.tpl",
      "BMP_SSTG_STO05"},
     NULL,
     0, {0}},
    /* 169 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto06.tpl", "bmp_g/sstg/bmp_sstg_sto06.tpl", "bmp_f/sstg/bmp_sstg_sto06.tpl",
      "bmp_s/sstg/bmp_sstg_sto06.tpl", "bmp_i/sstg/bmp_sstg_sto06.tpl", "bmp/sstg/bmp_sstg_sto06.tpl",
      "BMP_SSTG_STO06"},
     NULL,
     0, {0}},
    /* 170 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto07.tpl", "bmp_g/sstg/bmp_sstg_sto07.tpl", "bmp_f/sstg/bmp_sstg_sto07.tpl",
      "bmp_s/sstg/bmp_sstg_sto07.tpl", "bmp_i/sstg/bmp_sstg_sto07.tpl", "bmp/sstg/bmp_sstg_sto07.tpl",
      "BMP_SSTG_STO07"},
     NULL,
     0, {0}},
    /* 171 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto08.tpl", "bmp_g/sstg/bmp_sstg_sto08.tpl", "bmp_f/sstg/bmp_sstg_sto08.tpl",
      "bmp_s/sstg/bmp_sstg_sto08.tpl", "bmp_i/sstg/bmp_sstg_sto08.tpl", "bmp/sstg/bmp_sstg_sto08.tpl",
      "BMP_SSTG_STO08"},
     NULL,
     0, {0}},
    /* 172 */
    {0,
     {"bmp_e/sstg/bmp_sstg_sto09.tpl", "bmp_g/sstg/bmp_sstg_sto09.tpl", "bmp_f/sstg/bmp_sstg_sto09.tpl",
      "bmp_s/sstg/bmp_sstg_sto09.tpl", "bmp_i/sstg/bmp_sstg_sto09.tpl", "bmp/sstg/bmp_sstg_sto09.tpl",
      "BMP_SSTG_STO09"},
     NULL,
     0, {0}},
    /* 173 */
    {0,
     {"bmp_e/stg/bmp_stg_big.tpl", "bmp_g/stg/bmp_stg_big.tpl", "bmp_f/stg/bmp_stg_big.tpl",
      "bmp_s/stg/bmp_stg_big.tpl", "bmp_i/stg/bmp_stg_big.tpl", "bmp/stg/bmp_stg_big.tpl", "BMP_STG_BIG"},
     NULL,
     0, {0}},
    /* 174 */
    {0,
     {"bmp_e/stg/bmp_stg_cas.tpl", "bmp_g/stg/bmp_stg_cas.tpl", "bmp_f/stg/bmp_stg_cas.tpl",
      "bmp_s/stg/bmp_stg_cas.tpl", "bmp_i/stg/bmp_stg_cas.tpl", "bmp/stg/bmp_stg_cas.tpl", "BMP_STG_CAS"},
     NULL,
     0, {0}},
    /* 175 */
    {0,
     {"bmp_e/stg/bmp_stg_com.tpl", "bmp_g/stg/bmp_stg_com.tpl", "bmp_f/stg/bmp_stg_com.tpl",
      "bmp_s/stg/bmp_stg_com.tpl", "bmp_i/stg/bmp_stg_com.tpl", "bmp/stg/bmp_stg_com.tpl", "BMP_STG_COM"},
     NULL,
     0, {0}},
    /* 176 */
    {0,
     {"bmp_e/stg/bmp_stg_ele.tpl", "bmp_g/stg/bmp_stg_ele.tpl", "bmp_f/stg/bmp_stg_ele.tpl",
      "bmp_s/stg/bmp_stg_ele.tpl", "bmp_i/stg/bmp_stg_ele.tpl", "bmp/stg/bmp_stg_ele.tpl", "BMP_STG_ELE"},
     NULL,
     0, {0}},
    /* 177 */
    {0,
     {"bmp_e/stg/bmp_stg_fir.tpl", "bmp_g/stg/bmp_stg_fir.tpl", "bmp_f/stg/bmp_stg_fir.tpl",
      "bmp_s/stg/bmp_stg_fir.tpl", "bmp_i/stg/bmp_stg_fir.tpl", "bmp/stg/bmp_stg_fir.tpl", "BMP_STG_FIR"},
     NULL,
     0, {0}},
    /* 178 */
    {0,
     {"bmp_e/stg/bmp_stg_for.tpl", "bmp_g/stg/bmp_stg_for.tpl", "bmp_f/stg/bmp_stg_for.tpl",
      "bmp_s/stg/bmp_stg_for.tpl", "bmp_i/stg/bmp_stg_for.tpl", "bmp/stg/bmp_stg_for.tpl", "BMP_STG_FOR"},
     NULL,
     0, {0}},
    /* 179 */
    {0,
     {"bmp_e/stg/bmp_stg_lig.tpl", "bmp_g/stg/bmp_stg_lig.tpl", "bmp_f/stg/bmp_stg_lig.tpl",
      "bmp_s/stg/bmp_stg_lig.tpl", "bmp_i/stg/bmp_stg_lig.tpl", "bmp/stg/bmp_stg_lig.tpl", "BMP_STG_LIG"},
     NULL,
     0, {0}},
    /* 180 */
    {0,
     {"bmp_e/stg/bmp_stg_met.tpl", "bmp_g/stg/bmp_stg_met.tpl", "bmp_f/stg/bmp_stg_met.tpl",
      "bmp_s/stg/bmp_stg_met.tpl", "bmp_i/stg/bmp_stg_met.tpl", "bmp/stg/bmp_stg_met.tpl", "BMP_STG_MET"},
     NULL,
     0, {0}},
    /* 181 */
    {0,
     {"bmp_e/stg/bmp_stg_mut.tpl", "bmp_g/stg/bmp_stg_mut.tpl", "bmp_f/stg/bmp_stg_mut.tpl",
      "bmp_s/stg/bmp_stg_mut.tpl", "bmp_i/stg/bmp_stg_mut.tpl", "bmp/stg/bmp_stg_mut.tpl", "BMP_STG_MUT"},
     NULL,
     0, {0}},
    /* 182 */
    {0,
     {"bmp_e/stg/bmp_stg_por.tpl", "bmp_g/stg/bmp_stg_por.tpl", "bmp_f/stg/bmp_stg_por.tpl",
      "bmp_s/stg/bmp_stg_por.tpl", "bmp_i/stg/bmp_stg_por.tpl", "bmp/stg/bmp_stg_por.tpl", "BMP_STG_POR"},
     NULL,
     0, {0}},
    /* 183 */
    {0,
     {"bmp_e/stg/bmp_stg_rai.tpl", "bmp_g/stg/bmp_stg_rai.tpl", "bmp_f/stg/bmp_stg_rai.tpl",
      "bmp_s/stg/bmp_stg_rai.tpl", "bmp_i/stg/bmp_stg_rai.tpl", "bmp/stg/bmp_stg_rai.tpl", "BMP_STG_RAI"},
     NULL,
     0, {0}},
    /* 184 */
    {0,
     {"bmp_e/stg/bmp_stg_san.tpl", "bmp_g/stg/bmp_stg_san.tpl", "bmp_f/stg/bmp_stg_san.tpl",
      "bmp_s/stg/bmp_stg_san.tpl", "bmp_i/stg/bmp_stg_san.tpl", "bmp/stg/bmp_stg_san.tpl", "BMP_STG_SAN"},
     NULL,
     0, {0}},
    /* 185 */
    {0,
     {"bmp_e/stg/bmp_stg_tow.tpl", "bmp_g/stg/bmp_stg_tow.tpl", "bmp_f/stg/bmp_stg_tow.tpl",
      "bmp_s/stg/bmp_stg_tow.tpl", "bmp_i/stg/bmp_stg_tow.tpl", "bmp/stg/bmp_stg_tow.tpl", "BMP_STG_TOW"},
     NULL,
     0, {0}},
    /* 186 */
    {0,
     {"bmp_e/bmp_sto.tpl.lz", "bmp_g/bmp_sto.tpl.lz", "bmp_f/bmp_sto.tpl.lz", "bmp_s/bmp_sto.tpl.lz",
      "bmp_i/bmp_sto.tpl.lz", "bmp/bmp_sto.tpl.lz", "BMP_STO"},
     NULL,
     0, {0}},
    /* 187 */
    {0,
     {"bmp_e/bmp_view.tpl.lz", "bmp_g/bmp_view.tpl.lz", "bmp_f/bmp_view.tpl.lz", "bmp_s/bmp_view.tpl.lz",
      "bmp_i/bmp_view.tpl.lz", "bmp/bmp_view.tpl.lz", "BMP_VIEW"},
     NULL,
     0, {0}},
};

/* Sprite names of each category (debug: bitmap_get_name), lbl_1_data_11A34 .. lbl_1_data_19094. */
/* Each table is named after its category's own string in g_bitmap_ctgrs ("BMP_COM": s_bitmap_names_com). */
static const char* const s_bitmap_names_com[] = {
    "bmp_com_cursor",
    "bmp_com_icon_memca",
    "bmp_com_window",
    "bmp_asc_sel12x16",
    "bmp_asc_sel24x24",
    "bmp_com_gradation_chip",
    "bmp_com_mask",
    "bmp_asc_14x16",
    "bmp_asc_18x18",
    "bmp_com_icon_memca_arrow",
    "bmp_com_icon_memca_arrow2",
    "bmp_com_read_waku",
    "bmp_com_waku",
    "bmp_sprtest_arrow",
    "bmp_asc12x12",
    "bmp_asc_ball8x16_02",
    "bmp_com_read_bar",
    "bmp_com_read_car",
    "bmp_white_mask8x8",
};
static const char* const s_bitmap_names_adv[] = {
    "bmp_adv_chosaku",
    "bmp_adv_logo_gc_s",
    "bmp_adv_start",
    "bmp_adv_logo_gc_w_s",
};
static const char* const s_bitmap_names_advac[] = {
    "bmp_advac_credit",        "bmp_advac_credit_num",  "bmp_advac_logo_ac",       "bmp_advac_logo_ac_s",
    "bmp_advac_start",         "bmp_advac_start_num",   "bmp_advac_taisen",        "bmp_advac_taisen_num2",
    "bmp_advac_taisen_num2_w", "bmp_advac_taisen_num3", "bmp_advac_taisen_num3_w", "bmp_advac_taisen_num4",
    "bmp_advac_taisen_num4_w", "bmp_advac_taisen_w",    "bmp_advac_logo_ac_w",     "bmp_advac_logo_ac_w_s",
};
static const char* const s_bitmap_names_advgc[] = {
    "bmp_advgc_logo_gc",
    "bmp_advgc_hardware",
    "bmp_advgc_logo_gc_w",
};
static const char* const s_bitmap_names_cardt_arobin[] = {
    "bmp_cardt_arobin",
};
static const char* const s_bitmap_names_cardt_bbull[] = {
    "bmp_cardt_bbull",
};
static const char* const s_bitmap_names_cardt_bfalcon[] = {
    "bmp_cardt_bfalcon",
};
static const char* const s_bitmap_names_cardt_bfang[] = {
    "bmp_cardt_bfang",
};
static const char* const s_bitmap_names_cardt_cbear[] = {
    "bmp_cardt_cbear",
};
static const char* const s_bitmap_names_cardt_custom[] = {
    "bmp_cardt_custom",
};
static const char* const s_bitmap_names_cardt_danc[] = {
    "bmp_cardt_danc",
};
static const char* const s_bitmap_names_cardt_darks[] = {
    "bmp_cardt_darks",
};
static const char* const s_bitmap_names_cardt_dclaw[] = {
    "bmp_cardt_dclaw",
};
static const char* const s_bitmap_names_cardt_fats[] = {
    "bmp_cardt_fats",
};
static const char* const s_bitmap_names_cardt_fsting[] = {
    "bmp_cardt_fsting",
};
static const char* const s_bitmap_names_cardt_gfox[] = {
    "bmp_cardt_gfox",
};
static const char* const s_bitmap_names_cardt_gpan[] = {
    "bmp_cardt_gpan",
};
static const char* const s_bitmap_names_cardt_gstar[] = {
    "bmp_cardt_gstar",
};
static const char* const s_bitmap_names_cardt_gtaxi[] = {
    "bmp_cardt_gtaxi",
};
static const char* const s_bitmap_names_cardt_hhawk[] = {
    "bmp_cardt_hhawk",
};
static const char* const s_bitmap_names_cardt_hspeed[] = {
    "bmp_cardt_hspeed",
};
static const char* const s_bitmap_names_cardt_itiger[] = {
    "bmp_cardt_itiger",
};
static const char* const s_bitmap_names_cardt_kmete[] = {
    "bmp_cardt_kmete",
};
static const char* const s_bitmap_names_cardt_lwy[] = {
    "bmp_cardt_lwy",
};
static const char* const s_bitmap_names_cardt_mgull[] = {
    "bmp_cardt_mgull",
};
static const char* const s_bitmap_names_cardt_mhurr[] = {
    "bmp_cardt_mhurr",
};
static const char* const s_bitmap_names_cardt_mty[] = {
    "bmp_cardt_mty",
};
static const char* const s_bitmap_names_cardt_mwolf[] = {
    "bmp_cardt_mwolf",
};
static const char* const s_bitmap_names_cardt_nthun[] = {
    "bmp_cardt_nthun",
};
static const char* const s_bitmap_names_cardt_pinks[] = {
    "bmp_cardt_pinks",
};
static const char* const s_bitmap_names_cardt_prabbit[] = {
    "bmp_cardt_prabbit",
};
static const char* const s_bitmap_names_cardt_qmete[] = {
    "bmp_cardt_qmete",
};
static const char* const s_bitmap_names_cardt_rainp[] = {
    "bmp_cardt_rainp",
};
static const char* const s_bitmap_names_cardt_rgaze[] = {
    "bmp_cardt_rgaze",
};
static const char* const s_bitmap_names_cardt_rrock[] = {
    "bmp_cardt_rrock",
};
static const char* const s_bitmap_names_cardt_sang[] = {
    "bmp_cardt_sang",
};
static const char* const s_bitmap_names_cardt_scarp[] = {
    "bmp_cardt_scarp",
};
static const char* const s_bitmap_names_cardt_smoon[] = {
    "bmp_cardt_smoon",
};
static const char* const s_bitmap_names_cardt_sphan[] = {
    "bmp_cardt_sphan",
};
static const char* const s_bitmap_names_cardt_spira[] = {
    "bmp_cardt_spira",
};
static const char* const s_bitmap_names_cardt_srat[] = {
    "bmp_cardt_srat",
};
static const char* const s_bitmap_names_cardt_tnori[] = {
    "bmp_cardt_tnori",
};
static const char* const s_bitmap_names_cardt_wboar[] = {
    "bmp_cardt_wboar",
};
static const char* const s_bitmap_names_cardt_wcat[] = {
    "bmp_cardt_wcat",
};
static const char* const s_bitmap_names_cardt_wgoose[] = {
    "bmp_cardt_wgoose",
};
static const char* const s_bitmap_names_cardt_wwasp[] = {
    "bmp_cardt_wwasp",
};
static const char* const s_bitmap_names_carname_arobin[] = {
    "bmp_sel_carname_arobin",
};
static const char* const s_bitmap_names_carname_bbull[] = {
    "bmp_sel_carname_bbull",
};
static const char* const s_bitmap_names_carname_bfalcon[] = {
    "bmp_sel_carname_bfalcon",
};
static const char* const s_bitmap_names_carname_bfang[] = {
    "bmp_sel_carname_bfang",
};
static const char* const s_bitmap_names_carname_cbear[] = {
    "bmp_sel_carname_cbear",
};
static const char* const s_bitmap_names_carname_danc[] = {
    "bmp_sel_carname_danc",
};
static const char* const s_bitmap_names_carname_darks[] = {
    "bmp_sel_carname_darks",
};
static const char* const s_bitmap_names_carname_dclaw[] = {
    "bmp_sel_carname_dclaw",
};
static const char* const s_bitmap_names_carname_fats[] = {
    "bmp_sel_carname_fats",
};
static const char* const s_bitmap_names_carname_fsting[] = {
    "bmp_sel_carname_fsting",
};
static const char* const s_bitmap_names_carname_gfox[] = {
    "bmp_sel_carname_gfox",
};
static const char* const s_bitmap_names_carname_gpan[] = {
    "bmp_sel_carname_gpan",
};
static const char* const s_bitmap_names_carname_gstar[] = {
    "bmp_sel_carname_gstar",
};
static const char* const s_bitmap_names_carname_gtaxi[] = {
    "bmp_sel_carname_gtaxi",
};
static const char* const s_bitmap_names_carname_hhawk[] = {
    "bmp_sel_carname_hhawk",
};
static const char* const s_bitmap_names_carname_hspeed[] = {
    "bmp_sel_carname_hspeed",
};
static const char* const s_bitmap_names_carname_itiger[] = {
    "bmp_sel_carname_itiger",
};
static const char* const s_bitmap_names_carname_kmete[] = {
    "bmp_sel_carname_kmete",
};
static const char* const s_bitmap_names_carname_lwy[] = {
    "bmp_sel_carname_lwy",
};
static const char* const s_bitmap_names_carname_mgull[] = {
    "bmp_sel_carname_mgull",
};
static const char* const s_bitmap_names_carname_mhurr[] = {
    "bmp_sel_carname_mhurr",
};
static const char* const s_bitmap_names_carname_mty[] = {
    "bmp_sel_carname_mty",
};
static const char* const s_bitmap_names_carname_mwolf[] = {
    "bmp_sel_carname_mwolf",
};
static const char* const s_bitmap_names_carname_nthun[] = {
    "bmp_sel_carname_nthun",
};
static const char* const s_bitmap_names_carname_pinks[] = {
    "bmp_sel_carname_pinks",
};
static const char* const s_bitmap_names_carname_prabbit[] = {
    "bmp_sel_carname_prabbit",
};
static const char* const s_bitmap_names_carname_qmete[] = {
    "bmp_sel_carname_qmete",
};
static const char* const s_bitmap_names_carname_rainp[] = {
    "bmp_sel_carname_rainp",
};
static const char* const s_bitmap_names_carname_rgaze[] = {
    "bmp_sel_carname_rgaze",
};
static const char* const s_bitmap_names_carname_rrock[] = {
    "bmp_sel_carname_rrock",
};
static const char* const s_bitmap_names_carname_sang[] = {
    "bmp_sel_carname_sang",
};
static const char* const s_bitmap_names_carname_scarp[] = {
    "bmp_sel_carname_scarp",
};
static const char* const s_bitmap_names_carname_smoon[] = {
    "bmp_sel_carname_smoon",
};
static const char* const s_bitmap_names_carname_sphan[] = {
    "bmp_sel_carname_sphan",
};
static const char* const s_bitmap_names_carname_spira[] = {
    "bmp_sel_carname_spira",
};
static const char* const s_bitmap_names_carname_srat[] = {
    "bmp_sel_carname_srat",
};
static const char* const s_bitmap_names_carname_tnori[] = {
    "bmp_sel_carname_tnori",
};
static const char* const s_bitmap_names_carname_wboar[] = {
    "bmp_sel_carname_wboar",
};
static const char* const s_bitmap_names_carname_wcat[] = {
    "bmp_sel_carname_wcat",
};
static const char* const s_bitmap_names_carname_wgoose[] = {
    "bmp_sel_carname_wgoose",
};
static const char* const s_bitmap_names_carname_wwasp[] = {
    "bmp_sel_carname_wwasp",
};
static const char* const s_bitmap_names_cha_arrow[] = {
    "bmp_chara_arrow0",
    "bmp_chara_arrow1",
    "bmp_chara_arrow2",
    "bmp_chara_arrow3",
};
static const char* const s_bitmap_names_cha_baba[] = {
    "bmp_chara_baba0",
    "bmp_chara_baba1",
    "bmp_chara_baba2",
    "bmp_chara_baba3",
};
static const char* const s_bitmap_names_cha_beastman[] = {
    "bmp_chara_beastman0",
    "bmp_chara_beastman1",
    "bmp_chara_beastman2",
    "bmp_chara_beastman3",
};
static const char* const s_bitmap_names_cha_billy[] = {
    "bmp_chara_billy0",
    "bmp_chara_billy1",
    "bmp_chara_billy2",
    "bmp_chara_billy3",
};
static const char* const s_bitmap_names_cha_blood[] = {
    "bmp_chara_blood0",
    "bmp_chara_blood1",
    "bmp_chara_blood2",
    "bmp_chara_blood3",
};
static const char* const s_bitmap_names_cha_boss[] = {
    "bmp_chara_boss0",
    "bmp_chara_boss1",
    "bmp_chara_boss2",
    "bmp_chara_boss3",
};
static const char* const s_bitmap_names_cha_clash[] = {
    "bmp_chara_clash0",
    "bmp_chara_clash1",
    "bmp_chara_clash2",
    "bmp_chara_clash3",
};
static const char* const s_bitmap_names_cha_dai[] = {
    "bmp_chara_dai0",
    "bmp_chara_dai1",
    "bmp_chara_dai2",
    "bmp_chara_dai3",
};
static const char* const s_bitmap_names_cha_daigoroh[] = {
    "bmp_chara_daigoroh0",
    "bmp_chara_daigoroh1",
    "bmp_chara_daigoroh2",
    "bmp_chara_daigoroh3",
};
static const char* const s_bitmap_names_cha_digiboy[] = {
    "bmp_chara_digiboy0",
    "bmp_chara_digiboy1",
    "bmp_chara_digiboy2",
    "bmp_chara_digiboy3",
};
static const char* const s_bitmap_names_cha_don[] = {
    "bmp_chara_don0",
    "bmp_chara_don1",
    "bmp_chara_don2",
    "bmp_chara_don3",
};
static const char* const s_bitmap_names_cha_draq[] = {
    "bmp_chara_draq0",
    "bmp_chara_draq1",
    "bmp_chara_draq2",
    "bmp_chara_draq3",
};
static const char* const s_bitmap_names_cha_ead[] = {
    "bmp_chara_ead0",
    "bmp_chara_ead1",
    "bmp_chara_ead2",
    "bmp_chara_ead3",
};
static const char* const s_bitmap_names_cha_falcon[] = {
    "bmp_chara_falcon0",
    "bmp_chara_falcon1",
    "bmp_chara_falcon2",
    "bmp_chara_falcon3",
};
static const char* const s_bitmap_names_cha_gazelle[] = {
    "bmp_chara_gazelle0",
    "bmp_chara_gazelle1",
    "bmp_chara_gazelle2",
    "bmp_chara_gazelle3",
};
static const char* const s_bitmap_names_cha_gen[] = {
    "bmp_chara_gen0",
    "bmp_chara_gen1",
    "bmp_chara_gen2",
    "bmp_chara_gen3",
};
static const char* const s_bitmap_names_cha_goma[] = {
    "bmp_chara_goma0",
    "bmp_chara_goma1",
    "bmp_chara_goma2",
    "bmp_chara_goma3",
};
static const char* const s_bitmap_names_cha_gordon[] = {
    "bmp_chara_gordon0",
    "bmp_chara_gordon1",
    "bmp_chara_gordon2",
    "bmp_chara_gordon3",
};
static const char* const s_bitmap_names_cha_goroh[] = {
    "bmp_chara_goroh0",
    "bmp_chara_goroh1",
    "bmp_chara_goroh2",
    "bmp_chara_goroh3",
};
static const char* const s_bitmap_names_cha_guster[] = {
    "bmp_chara_guster0",
    "bmp_chara_guster1",
    "bmp_chara_guster2",
    "bmp_chara_guster3",
};
static const char* const s_bitmap_names_cha_jack[] = {
    "bmp_chara_jack0",
    "bmp_chara_jack1",
    "bmp_chara_jack2",
    "bmp_chara_jack3",
};
static const char* const s_bitmap_names_cha_james[] = {
    "bmp_chara_james0",
    "bmp_chara_james1",
    "bmp_chara_james2",
    "bmp_chara_james3",
};
static const char* const s_bitmap_names_cha_jody[] = {
    "bmp_chara_jody0",
    "bmp_chara_jody1",
    "bmp_chara_jody2",
    "bmp_chara_jody3",
};
static const char* const s_bitmap_names_cha_kate[] = {
    "bmp_chara_kate0",
    "bmp_chara_kate1",
    "bmp_chara_kate2",
    "bmp_chara_kate3",
};
static const char* const s_bitmap_names_cha_leon[] = {
    "bmp_chara_leon0",
    "bmp_chara_leon1",
    "bmp_chara_leon2",
    "bmp_chara_leon3",
};
static const char* const s_bitmap_names_cha_lily[] = {
    "bmp_chara_lily0",
    "bmp_chara_lily1",
    "bmp_chara_lily2",
    "bmp_chara_lily3",
};
static const char* const s_bitmap_names_cha_michael[] = {
    "bmp_chara_michael0",
    "bmp_chara_michael1",
    "bmp_chara_michael2",
    "bmp_chara_michael3",
};
static const char* const s_bitmap_names_cha_mrs[] = {
    "bmp_chara_mrs0",
    "bmp_chara_mrs1",
    "bmp_chara_mrs2",
    "bmp_chara_mrs3",
};
static const char* const s_bitmap_names_cha_neelsen[] = {
    "bmp_chara_neelsen0",
    "bmp_chara_neelsen1",
    "bmp_chara_neelsen2",
    "bmp_chara_neelsen3",
};
static const char* const s_bitmap_names_cha_octman[] = {
    "bmp_chara_octman0",
    "bmp_chara_octman1",
    "bmp_chara_octman2",
    "bmp_chara_octman3",
};
static const char* const s_bitmap_names_cha_pico[] = {
    "bmp_chara_pico0",
    "bmp_chara_pico1",
    "bmp_chara_pico2",
    "bmp_chara_pico3",
};
static const char* const s_bitmap_names_cha_pj[] = {
    "bmp_chara_pj0",
    "bmp_chara_pj1",
    "bmp_chara_pj2",
    "bmp_chara_pj3",
};
static const char* const s_bitmap_names_cha_prisia[] = {
    "bmp_chara_prisia0",
    "bmp_chara_prisia1",
    "bmp_chara_prisia2",
    "bmp_chara_prisia3",
};
static const char* const s_bitmap_names_cha_qqq[] = {
    "bmp_chara_qqq0",
    "bmp_chara_qqq1",
    "bmp_chara_qqq2",
    "bmp_chara_qqq3",
};
static const char* const s_bitmap_names_cha_rex[] = {
    "bmp_chara_rex0",
    "bmp_chara_rex1",
    "bmp_chara_rex2",
    "bmp_chara_rex3",
};
static const char* const s_bitmap_names_cha_roger[] = {
    "bmp_chara_roger0",
    "bmp_chara_roger1",
    "bmp_chara_roger2",
    "bmp_chara_roger3",
};
static const char* const s_bitmap_names_cha_san[] = {
    "bmp_chara_san0",
    "bmp_chara_san1",
    "bmp_chara_san2",
    "bmp_chara_san3",
};
static const char* const s_bitmap_names_cha_shadow[] = {
    "bmp_chara_shadow0",
    "bmp_chara_shadow1",
    "bmp_chara_shadow2",
    "bmp_chara_shadow3",
};
static const char* const s_bitmap_names_cha_sherlock[] = {
    "bmp_chara_sherlock0",
    "bmp_chara_sherlock1",
    "bmp_chara_sherlock2",
    "bmp_chara_sherlock3",
};
static const char* const s_bitmap_names_cha_shio[] = {
    "bmp_chara_shio0",
    "bmp_chara_shio1",
    "bmp_chara_shio2",
    "bmp_chara_shio3",
};
static const char* const s_bitmap_names_cha_spade[] = {
    "bmp_chara_spade0",
    "bmp_chara_spade1",
    "bmp_chara_spade2",
    "bmp_chara_spade3",
};
static const char* const s_bitmap_names_cha_stewart[] = {
    "bmp_chara_stewart0",
    "bmp_chara_stewart1",
    "bmp_chara_stewart2",
    "bmp_chara_stewart3",
};
static const char* const s_bitmap_names_cha_tanaka[] = {
    "bmp_chara_tanaka0",
    "bmp_chara_tanaka1",
    "bmp_chara_tanaka2",
    "bmp_chara_tanaka3",
};
static const char* const s_bitmap_names_cha_zoda[] = {
    "bmp_chara_zoda0",
    "bmp_chara_zoda1",
    "bmp_chara_zoda2",
    "bmp_chara_zoda3",
};
static const char* const s_bitmap_names_compo[] = {
    "bmp_go_00000", "bmp_go_00001", "bmp_go_00002", "bmp_go_00003", "bmp_go_00004", "bmp_go_00005", "bmp_go_00006",
    "bmp_go_00007", "bmp_go_00008", "bmp_go_00009", "bmp_go_00010", "bmp_go_00011", "bmp_go_00012", "bmp_go_00013",
    "bmp_go_00014", "bmp_go_00015", "bmp_go_00016", "bmp_go_00017", "bmp_go_00018", "bmp_go_00019", "bmp_go_00020",
    "bmp_go_00021", "bmp_go_00022", "bmp_go_00023", "bmp_go_00024", "bmp_go_00025", "bmp_go_00026", "bmp_go_00027",
    "bmp_go_00028", "bmp_go_00029", "bmp_go_00030", "bmp_go_00031", "bmp_go_00032", "bmp_go_00033", "bmp_go_00034",
    "bmp_go_00035", "bmp_go_00036", "bmp_go_00037", "bmp_go_00038", "bmp_go_00039", "bmp_go_00040", "bmp_go_00041",
    "bmp_go_00042", "bmp_go_00043", "bmp_go_00044", "bmp_go_00045", "bmp_go_00046", "bmp_go_00047", "bmp_go_00048",
    "bmp_go_00049", "bmp_go_00050", "bmp_go_00051", "bmp_go_00052", "bmp_go_00053", "bmp_go_00054", "bmp_go_00055",
    "bmp_go_00056", "bmp_go_00057", "bmp_go_00058", "bmp_go_00059", "bmp_go_00060", "bmp_go_00061", "bmp_go_00062",
    "bmp_go_00063", "bmp_go_00064", "bmp_go_00065", "bmp_go_00066", "bmp_go_00067", "bmp_go_00068", "bmp_go_00069",
    "bmp_go_00070", "bmp_go_00071", "bmp_go_00072", "bmp_go_00073", "bmp_go_00074", "bmp_go_00075", "bmp_go_00076",
    "bmp_go_00077", "bmp_go_00078", "bmp_go_00079", "bmp_go_00080", "bmp_go_00081", "bmp_go_00082", "bmp_go_00083",
    "bmp_go_00084", "bmp_go_00085", "bmp_go_00086", "bmp_go_00087", "bmp_go_00088", "bmp_go_00089", "bmp_go_00090",
    "bmp_go_00091", "bmp_go_00092", "bmp_go_00093", "bmp_go_00094", "bmp_go_00095", "bmp_go_00096", "bmp_go_00097",
    "bmp_go_00098", "bmp_go_00099", "bmp_go_00100", "bmp_go_00101", "bmp_go_00102", "bmp_go_00103", "bmp_go_00104",
    "bmp_go_00105", "bmp_go_00106", "bmp_go_00107", "bmp_go_00108", "bmp_go_00109", "bmp_go_00110", "bmp_go_00111",
    "bmp_go_00112", "bmp_go_00113", "bmp_go_00114", "bmp_go_00115", "bmp_go_00116", "bmp_go_00117", "bmp_go_00118",
    "bmp_go_00119", "bmp_go_00120", "bmp_go_00121", "bmp_go_00122", "bmp_go_00123", "bmp_go_00124", "bmp_go_00125",
    "bmp_go_00126", "bmp_go_00127", "bmp_go_00128", "bmp_go_00129", "bmp_go_00130", "bmp_go_00131", "bmp_go_00132",
    "bmp_go_00133", "bmp_go_00134", "bmp_go_00135", "bmp_go_00136", "bmp_go_00137", "bmp_go_00138", "bmp_go_00139",
    "bmp_go_00140", "bmp_go_00141", "bmp_go_00142", "bmp_go_00143", "bmp_go_00144", "bmp_go_00145", "bmp_go_00146",
    "bmp_go_00147", "bmp_go_00148", "bmp_go_00149", "bmp_go_00150", "bmp_go_00151", "bmp_go_00152", "bmp_go_00153",
    "bmp_go_00154", "bmp_go_00155", "bmp_go_00156", "bmp_go_00157", "bmp_go_00158", "bmp_go_00159", "bmp_go_00160",
    "bmp_go_00161", "bmp_go_00162", "bmp_go_00163", "bmp_go_00164", "bmp_go_00165", "bmp_go_00166", "bmp_go_00167",
    "bmp_go_00168", "bmp_go_00169", "bmp_go_00170", "bmp_go_00171", "bmp_go_00172", "bmp_go_00173", "bmp_go_00174",
    "bmp_go_00175", "bmp_go_00176", "bmp_go_00177", "bmp_go_00178", "bmp_go_00179", "bmp_go_00180", "bmp_go_00181",
    "bmp_go_00182", "bmp_go_00183", "bmp_go_00184", "bmp_go_00185", "bmp_go_00186", "bmp_go_00187", "bmp_go_00188",
    "bmp_go_00189", "bmp_go_00190", "bmp_go_00191", "bmp_go_00192", "bmp_go_00193", "bmp_go_00194", "bmp_go_00195",
    "bmp_go_00196", "bmp_go_00197", "bmp_go_00198", "bmp_go_00199", "bmp_go_00200", "bmp_go_00201", "bmp_go_00202",
    "bmp_go_00203", "bmp_go_00204", "bmp_go_00205", "bmp_go_00206", "bmp_go_00207", "bmp_go_00208", "bmp_go_00209",
};
static const char* const s_bitmap_names_conf[] = {
    "bmp_conf_waku_graph", "bmp_conf_graph",      "bmp_conf_selector",   "bmp_conf_selector_w", "bmp_conf_w",
    "bmp_conf_waku_data",  "bmp_conf_waku_parts", "bmp_conf_waku_point", "bmp_conf_face",
};
static const char* const s_bitmap_names_cus[] = {
    "bmp_cus_icon_emblem", "bmp_cus_icon_garage",  "bmp_cus_icon_shop",  "bmp_cus_top_customize",
    "bmp_cus_asc_emblem",  "bmp_cus_asc_emblem_s", "bmp_cus_asc_garage", "bmp_cus_asc_garage_s",
    "bmp_cus_asc_shop",    "bmp_cus_asc_shop_s",
};
static const char* const s_bitmap_names_emb[] = {
    "bmp_emb_arrow",
    "bmp_emb_c",
    "bmp_emb_cont",
    "bmp_emb_cursor",
    "bmp_emb_selector",
    "bmp_emb_selector_l",
    "bmp_emb_top",
    "bmp_emb_waku04",
    "bmp_emb_waku_02",
    "bmp_emb_waku_05",
    "bmp_emb_color_16",
    "bmp_emb_color_custom",
    "bmp_emb_command",
    "bmp_emb_custom_color",
    "bmp_emb_icon_b_circle",
    "bmp_emb_icon_b_circle_f",
    "bmp_emb_icon_b_clear",
    "bmp_emb_icon_b_end",
    "bmp_emb_icon_b_eraser",
    "bmp_emb_icon_b_line",
    "bmp_emb_icon_b_load",
    "bmp_emb_icon_b_loupe",
    "bmp_emb_icon_b_paint",
    "bmp_emb_icon_b_pen",
    "bmp_emb_icon_b_redo",
    "bmp_emb_icon_b_reflect",
    "bmp_emb_icon_b_round",
    "bmp_emb_icon_b_sample",
    "bmp_emb_icon_b_save",
    "bmp_emb_icon_b_square",
    "bmp_emb_icon_b_square_f",
    "bmp_emb_icon_b_undo",
    "bmp_emb_icon_circle",
    "bmp_emb_icon_circle_f",
    "bmp_emb_icon_clear",
    "bmp_emb_icon_end",
    "bmp_emb_icon_eraser",
    "bmp_emb_icon_line",
    "bmp_emb_icon_load",
    "bmp_emb_icon_loupe",
    "bmp_emb_icon_paint",
    "bmp_emb_icon_pen",
    "bmp_emb_icon_pensize",
    "bmp_emb_icon_preview",
    "bmp_emb_icon_redo",
    "bmp_emb_icon_reflect",
    "bmp_emb_icon_round",
    "bmp_emb_icon_sample",
    "bmp_emb_icon_save",
    "bmp_emb_icon_square",
    "bmp_emb_icon_square_f",
    "bmp_emb_icon_undo",
    "bmp_emb_main_color",
    "bmp_emb_selector_16",
    "bmp_emb_selector_c",
    "bmp_emb_selwaku",
    "bmp_emb_selwaku_1",
    "bmp_emb_selwaku_2",
    "bmp_emb_w",
    "bmp_emb_waku_line_01",
    "bmp_emb_selwaku_col",
    "bmp_emb_selwaku_icon",
    "bmp_emb_waku_01",
    "bmp_emb_waku_03",
};
static const char* const s_bitmap_names_end[] = {
    "bmp_end_hardware", "bmp_end_mv_00", "bmp_end_mv_01", "bmp_end_mv_02", "bmp_end_mv_03", "bmp_end_mv_04",
    "bmp_end_mv_05",    "bmp_end_mv_06", "bmp_end_mv_07", "bmp_end_mv_08", "bmp_end_mv_09", "bmp_end_mv_10",
    "bmp_end_mv_11",    "bmp_end_mv_12", "bmp_end_mv_13", "bmp_end_mv_14", "bmp_end_mv_15", "bmp_end_mv_16",
    "bmp_end_mv_17",    "bmp_end_mv_18", "bmp_end_mv_19", "bmp_end_mv_20", "bmp_end_mv_21", "bmp_end_mv_22",
    "bmp_end_mv_23",    "bmp_end_mv_24", "bmp_end_mv_25", "bmp_end_mv_26", "bmp_end_mv_27", "bmp_end_mv_28",
    "bmp_end_mv_29",    "bmp_end_mv_30", "bmp_end_mv_31", "bmp_end_mv_32", "bmp_end_mv_33", "bmp_end_mv_34",
    "bmp_end_mv_35",    "bmp_end_mv_36", "bmp_end_mv_37", "bmp_end_mv_38", "bmp_end_mv_39", "bmp_end_mv_40",
};
static const char* const s_bitmap_names_face[] = {
    "bmp_falcon_cv0_0", "bmp_falcon_cv0_1", "bmp_falcon_cv0_2", "bmp_falcon_cv1_0",
    "bmp_falcon_cv1_1", "bmp_falcon_cv1_2", "bmp_falcon_cv2_0", "bmp_falcon_cv2_1",
    "bmp_falcon_cv2_2", "bmp_falcon_cv3_0", "bmp_falcon_cv3_1", "bmp_falcon_cv3_2",
};
static const char* const s_bitmap_names_gar[] = {
    "bmp_gar_arrow",
    "bmp_gar_arrow_b",
    "bmp_gar_cursor",
    "bmp_gar_data",
    "bmp_gar_data_waku_4",
    "bmp_gar_data_waku_b",
    "bmp_gar_graph",
    "bmp_gar_new",
    "bmp_gar_new_light",
    "bmp_gar_next",
    "bmp_gar_no_data",
    "bmp_gar_selector",
    "bmp_gar_top",
    "bmp_gar_arrow_grow",
    "bmp_gar_asc_8x10",
    "bmp_gar_circle",
    "bmp_gar_colorchange",
    "bmp_gar_cursor_2",
    "bmp_gar_data_waku_3",
    "bmp_gar_data_waku_light",
    "bmp_gar_emb_data",
    "bmp_gar_emb_select",
    "bmp_gar_new_data",
    "bmp_gar_no_data_2",
    "bmp_gar_parts_select",
    "bmp_gar_pilot_base",
    "bmp_gar_pilot_num",
    "bmp_gar_sample",
    "bmp_gar_slot_a",
    "bmp_gar_slot_b",
    "bmp_gar_w",
    "bmp_gar_data_2",
    "bmp_gar_data_waku",
    "bmp_gar_data_waku_2",
    "bmp_gar_data_waku_a",
    "bmp_gar_data_waku_c",
    "bmp_gar_data_waku_e",
    "bmp_gar_data_waku_e_2",
    "bmp_gar_data_waku_e_3",
    "bmp_gar_data_waku_e_4",
    "bmp_gar_machine_stand",
    "bmp_gar_window",
    "bmp_gar_question",
};
static const char* const s_bitmap_names_gov[] = {
    "bmp_gov_gameover",
    "bmp_gov_light_2",
};
static const char* const s_bitmap_names_gra[] = {
    "bmp_gra_dummy",
    "bmp_gra_bg",
};
static const char* const s_bitmap_names_int[] = {
    "bmp_int_adress", "bmp_int_asc_live", "bmp_int_live",       "bmp_int_next_time", "bmp_int_thanks",
    "bmp_int_bar",    "bmp_int_light",    "bmp_int_live_alpha", "bmp_int_window",    "bmp_int_w",
};
static const char* const s_bitmap_names_item[] = {
    "bmp_item_course00",  "bmp_item_course01",  "bmp_item_course02",  "bmp_item_course03",  "bmp_item_course04",
    "bmp_item_course05",  "bmp_item_machine00", "bmp_item_machine01", "bmp_item_machine02", "bmp_item_machine03",
    "bmp_item_machine04", "bmp_item_machine05", "bmp_item_machine06", "bmp_item_machine07", "bmp_item_machine08",
    "bmp_item_machine09", "bmp_item_music",     "bmp_item_part00",    "bmp_item_part01",    "bmp_item_part02",
    "bmp_item_shine",     "bmp_item_ticket",
};
static const char* const s_bitmap_names_logo[] = {
    "bmp_logo_nintendo", "bmp_logo_sega", "bmp_logo_adx_b", "bmp_logo_av", "bmp_logo_rating",
};
static const char* const s_bitmap_names_name[] = {
    "bmp_name_cursor_top", "bmp_name_cursor_under",  "bmp_name_down",          "bmp_name_guide", "bmp_name_lr",
    "bmp_name_monitor",    "bmp_name_monitor_metal", "bmp_name_monitor_moyo",  "bmp_name_moyo",  "bmp_name_point",
    "bmp_name_shadow",     "bmp_name_square",        "bmp_name_top_nameentry", "bmp_name_up",    "bmp_name_end_light",
};
static const char* const s_bitmap_names_opt[] = {
    "bmp_opt_cont",
    "bmp_opt_cursor",
    "bmp_opt_handle",
    "bmp_opt_pedal",
    "bmp_opt_top_option",
    "bmp_opt_cont_a",
    "bmp_opt_cont_juji",
    "bmp_opt_cont_lr",
    "bmp_opt_cont_x",
    "bmp_opt_cont_y",
    "bmp_opt_cont_z",
    "bmp_opt_handle_a",
    "bmp_opt_handle_handle",
    "bmp_opt_handle_juji",
    "bmp_opt_handle_lr",
    "bmp_opt_handle_x",
    "bmp_opt_pedal_a",
    "bmp_opt_pedal_b",
    "bmp_opt_monitor_vehicle_cv0",
};
static const char* const s_bitmap_names_pas[] = {
    "bmp_pas_area", "bmp_pas_course", "bmp_pas_graph",       "bmp_pas_graph_arrow",
    "bmp_pas_w",    "bmp_pas_waku",   "bmp_pas_vehicle_cv0",
};
static const char* const s_bitmap_names_pil[] = {
    "bmp_pil_cong",       "bmp_pil_gameover", "bmp_pil_great",       "bmp_pil_top_config", "bmp_pil_top_password",
    "bmp_pil_top_points", "bmp_pil_wonder",   "bmp_pil_gate_bottom", "bmp_pil_gate_top",
};
static const char* const s_bitmap_names_pro[] = {
    "bmp_pro_next",  "bmp_pro_top_profiles", "bmp_pro_scroll_bar", "bmp_pro_scroll_waku",
    "bmp_pro_dummy", "bmp_pro_top",          "bmp_pro_waku",
};
static const char* const s_bitmap_names_rac[] = {
    "bmp_rac_asc_energy",
    "bmp_rac_asc_kmh",
    "bmp_rac_asc_lap",
    "bmp_rac_asc_name",
    "bmp_rac_asc_nd",
    "bmp_rac_asc_pos",
    "bmp_rac_asc_rd",
    "bmp_rac_asc_rival",
    "bmp_rac_asc_st",
    "bmp_rac_asc_th",
    "bmp_rac_asc_time",
    "bmp_rac_boost",
    "bmp_rac_courseout",
    "bmp_rac_enemy_icon",
    "bmp_rac_enemy_icon_s",
    "bmp_rac_energy_light0",
    "bmp_rac_energy_light1",
    "bmp_rac_energy_light2",
    "bmp_rac_energy_light3",
    "bmp_rac_energy_light4",
    "bmp_rac_energy_light5",
    "bmp_rac_energy_light6",
    "bmp_rac_energy_pow",
    "bmp_rac_energy_waku",
    "bmp_rac_face_waku",
    "bmp_rac_fall",
    "bmp_rac_finallap",
    "bmp_rac_finish",
    "bmp_rac_icon_live",
    "bmp_rac_impressive",
    "bmp_rac_lap_slash",
    "bmp_rac_logo_gc_s",
    "bmp_rac_loser",
    "bmp_rac_player",
    "bmp_rac_player_circle",
    "bmp_rac_player_you",
    "bmp_rac_pos_123_th",
    "bmp_rac_pos_4p",
    "bmp_rac_pos_iron_th",
    "bmp_rac_rank_num",
    "bmp_rac_rank_num_s",
    "bmp_rac_rank_num_slash",
    "bmp_rac_replay",
    "bmp_rac_retire",
    "bmp_rac_speed_num",
    "bmp_rac_stock_icon",
    "bmp_rac_time_ac",
    "bmp_rac_time_chon_base",
    "bmp_rac_time_num_base",
    "bmp_rac_timeextension",
    "bmp_rac_timeup",
    "bmp_rac_vs_rank_num",
    "bmp_rac_winner",
    "bmp_reverse",
    "bmp_rac_energy_w",
    "bmp_rac_face_w",
    "bmp_rac_mark_player",
    "bmp_rac_mark_player_w",
    "bmp_rac_player_s",
    "bmp_rac_player_you_s",
    "bmp_rac_pos",
    "bmp_rac_time_ac_s",
    "bmp_rac_time_chon",
    "bmp_rac_time_chon2",
    "bmp_rac_time_num0",
    "bmp_rac_time_num1",
    "bmp_rac_time_num2",
    "bmp_rac_time_num3",
    "bmp_rac_time_num4",
    "bmp_rac_time_num5",
    "bmp_rac_time_num6",
    "bmp_rac_time_num7",
    "bmp_rac_time_num8",
    "bmp_rac_time_num9",
    "bmp_rac_time_num_minus",
    "bmp_rac_time_num_plus",
    "bmp_rac_face_mark",
    "bmp_rac_light",
    "bmp_rac_asc_time_num",
    "bmp_rac_check",
    "bmp_rac_energy_shine",
    "bmp_rac_energy_waku_shine",
    "bmp_rac_face_num",
    "bmp_rac_face_shine",
    "bmp_rac_face_waku_bg",
    "bmp_rac_icon_memca_arrow",
    "bmp_rac_icon_memca_arrow2",
    "bmp_rac_partition",
    "bmp_rac_4p_mask",
    "bmp_rac_pos_123",
    "bmp_rac_pos_iron",
};
static const char* const s_bitmap_names_rank[] = {
    "bmp_rank_icon",
};
static const char* const s_bitmap_names_rep[] = {
    "bmp_rep_arrow",      "bmp_rep_asc_kmh",  "bmp_rep_logo_gc_s", "bmp_rep_speed_num",
    "bmp_rep_top_replay", "bmp_rep_brackets", "bmp_rep_waku",      "bmp_rep_window",
};
static const char* const s_bitmap_names_res[] = {
    "bmp_res_arrow",
    "bmp_res_arrow_down",
    "bmp_res_arrow_up",
    "bmp_res_asc",
    "bmp_res_asc_kmh",
    "bmp_res_asc_th",
    "bmp_res_asc_top",
    "bmp_res_asc_vs",
    "bmp_res_bar",
    "bmp_res_center",
    "bmp_res_center_mizo",
    "bmp_res_data_arrow",
    "bmp_res_data_waku",
    "bmp_res_data_waku_bg",
    "bmp_res_data_waku_c",
    "bmp_res_data_waku_deco",
    "bmp_res_data_waku_l",
    "bmp_res_data_waku_mizo",
    "bmp_res_enemy_icon",
    "bmp_res_enemy_icon_s",
    "bmp_res_face_waku",
    "bmp_res_memori",
    "bmp_res_memori_arrow",
    "bmp_res_monitor",
    "bmp_res_monitor_l",
    "bmp_res_monitor_screen",
    "bmp_res_name_asc",
    "bmp_res_name_asc_s",
    "bmp_res_next",
    "bmp_res_para",
    "bmp_res_player",
    "bmp_res_player_cpu",
    "bmp_res_player_you",
    "bmp_res_pts",
    "bmp_res_replay",
    "bmp_res_side",
    "bmp_res_slide",
    "bmp_res_vs_rank_num",
    "bmp_res_window",
    "bmp_res_window_center",
    "bmp_res_face_w",
    "bmp_res_mark_player",
    "bmp_res_mark_player_w",
    "bmp_res_player_s",
    "bmp_res_player_you_s",
    "bmp_res_time_num",
    "bmp_res_time_num_s",
    "bmp_res_face_mark",
    "bmp_res_asc_rank",
    "bmp_res_asc_time_num",
    "bmp_res_check",
    "bmp_res_face_num",
    "bmp_res_face_waku_bg",
    "bmp_res_face_cover",
    "bmp_res_monitor_face_cv0",
    "bmp_res_monitor_face_cv1",
    "bmp_res_monitor_face_cv2",
    "bmp_res_monitor_face_cv3",
    "bmp_res_monitor_vehicle_cv0",
    "bmp_res_monitor_vehicle_cv1",
    "bmp_res_monitor_vehicle_cv2",
    "bmp_res_monitor_vehicle_cv3",
    "bmp_res_rank_asc",
};
static const char* const s_bitmap_names_resac[] = {
    "bmp_resac_area",      "bmp_resac_asc_cup_ac",  "bmp_resac_asc_this",   "bmp_resac_asc_time",
    "bmp_resac_asc_total", "bmp_resac_cleared",     "bmp_resac_course",     "bmp_resac_icon_best",
    "bmp_resac_icon_lose", "bmp_resac_icon_record", "bmp_resac_icon_win",   "bmp_resac_plate_2",
    "bmp_resac_retired",   "bmp_resac_asc_data",    "bmp_resac_asc_data_s", "bmp_resac_asc_record",
    "bmp_resac_data_waku", "bmp_resac_num",
};
static const char* const s_bitmap_names_resgc[] = {
    "bmp_res_asc_time_best", "bmp_resgc_asc_cup",       "bmp_resgc_asc_ss",
    "bmp_resgc_asc_time",    "bmp_resgc_asc_time_unit", "bmp_resgc_asc_y",
    "bmp_resgc_custom_font", "bmp_resgc_loop",          "bmp_resgc_medal",
    "bmp_resgc_plate",       "bmp_resgc_plate_asc",     "bmp_resgc_plate_asc_s",
    "bmp_resgc_v",           "bmp_resgc_v_asc",
};
static const char* const s_bitmap_names_sel[] = {
    "bmp_sel_arrow",
    "bmp_sel_bg_bottom",
    "bmp_sel_bg_bottom_mode",
    "bmp_sel_bg_bottom_wide",
    "bmp_sel_bg_top",
    "bmp_sel_bg_top2",
    "bmp_sel_bg_top_wide",
    "bmp_sel_custom_font",
    "bmp_sel_machine_stand_slot",
    "bmp_sel_selector",
    "bmp_sel_selector2",
    "bmp_sel_setting_arrow",
    "bmp_sel_setting_arrow_b",
    "bmp_sel_setting_arrow_bar",
    "bmp_sel_slot_asc",
    "bmp_sel_slot_waku",
    "bmp_sel_tomegane",
    "bmp_sel_top_course",
    "bmp_sel_top_course2",
    "bmp_sel_top_cup",
    "bmp_sel_top_machine",
    "bmp_sel_top_mode",
    "bmp_sel_top_sel",
    "bmp_sel_top_versus",
    "bmp_sel_wave",
    "bmp_sel_wide_rail",
    "bmp_sel_bg_wide_w",
    "bmp_sel_deco",
    "bmp_sel_moyo_top",
    "bmp_sel_moyo_under",
    "bmp_sel_name_asc",
    "bmp_sel_w",
    "bmp_sel_machine_spec",
    "bmp_sel_machine_spec_rank",
    "bmp_sel_machine_stand",
    "bmp_sel_setting_moji",
    "bmp_sel_weight",
    "bmp_sel_weight_kg",
    "bmp_sel_weight_num",
};
static const char* const s_bitmap_names_sel1p[] = {
    "bmp_sel1p_bottom_frame",
    "bmp_sel1p_bottom_frame_wide",
    "bmp_sel1p_deco_side_wide",
    "bmp_sel1p_setting",
};
static const char* const s_bitmap_names_sel1w[] = {
    "bmp_sel1p_window_cover_l", "bmp_sel1p_window_cover_r", "bmp_sel1p_window_l",
    "bmp_sel1p_window_r",       "bmp_sel1p_window_mask",
};
static const char* const s_bitmap_names_sel4p[] = {
    "bmp_sel4P_cross",         "bmp_sel4p_balance_2p",     "bmp_sel4p_balance_4p",     "bmp_sel4p_bar",
    "bmp_sel4p_bottom_circle", "bmp_sel4p_bottom_sel",     "bmp_sel4p_circle_cover_l", "bmp_sel4p_circle_cover_r",
    "bmp_sel4p_deco_key",      "bmp_sel4p_deco_side",      "bmp_sel4p_logo_gc",        "bmp_sel4p_player",
    "bmp_sel4p_waku_data",     "bmp_sel4p_window_cover_l", "bmp_sel4p_window_cover_r", "bmp_sel4p_bottom_circle_s",
    "bmp_sel4p_mask",          "bmp_sel4p_deco_bottom",    "bmp_sel4p_wide",
};
static const char* const s_bitmap_names_selac[] = {
    "bmp_selac_asc_other",
    "bmp_selac_bar",
    "bmp_selac_bg_bottom_mode_ac",
    "bmp_selac_bottom_frame",
    "bmp_selac_data_arrow",
    "bmp_selac_data_balance",
    "bmp_selac_icon_accel",
    "bmp_selac_icon_boostl",
    "bmp_selac_icon_brake",
    "bmp_selac_icon_handle",
    "bmp_selac_icon_jcard",
    "bmp_selac_icon_lr",
    "bmp_selac_icon_mcard",
    "bmp_selac_icon_mem",
    "bmp_selac_icon_ori",
    "bmp_selac_icon_ori_s",
    "bmp_selac_icon_paddle",
    "bmp_selac_icon_pedal",
    "bmp_selac_icon_updown",
    "bmp_selac_machine_icon_ori",
    "bmp_selac_other_num",
    "bmp_selac_other_waku",
    "bmp_selac_player",
    "bmp_selac_player_waku",
    "bmp_selac_time_waku",
    "bmp_selac_waiting",
    "bmp_selac_waiting_j",
    "bmp_selac_bg_deco",
    "bmp_selac_bg_obj",
    "bmp_selac_bg_obj_deco",
    "bmp_selac_bg_obj_deco2",
    "bmp_selac_bg_obj_mask",
    "bmp_selac_graph",
    "bmp_selac_icon_light",
    "bmp_selac_time_num",
    "bmp_selac_bg_wide",
    "bmp_selac_bg_wide2",
    "bmp_selac_course_icon_waku2",
    "bmp_selac_icon_card_s",
    "bmp_selac_time_num_s",
    "bmp_selac_data_asc",
    "bmp_selac_data_num",
    "bmp_selac_data_waku",
    "bmp_selac_data_waku2",
    "bmp_selac_machine_icon_aou",
    "bmp_selac_monitor_vehicle_cv0",
};
static const char* const s_bitmap_names_selaf[] = {
    "bmp_selaf_accelon",
    "bmp_selaf_arrow",
    "bmp_selaf_arrow_b",
    "bmp_selaf_b_play",
    "bmp_selaf_b_play_m_1",
    "bmp_selaf_b_play_m_2",
    "bmp_selaf_banner_arrow",
    "bmp_selaf_batu",
    "bmp_selaf_cardin",
    "bmp_selaf_coin",
    "bmp_selaf_coin_num",
    "bmp_selaf_coins",
    "bmp_selaf_course_race",
    "bmp_selaf_course_time",
    "bmp_selaf_credit_num",
    "bmp_selaf_data_waku_2",
    "bmp_selaf_difficulty_waku",
    "bmp_selaf_entry_num",
    "bmp_selaf_h_sinai",
    "bmp_selaf_h_suru",
    "bmp_selaf_icon",
    "bmp_selaf_icon_arrow",
    "bmp_selaf_icon_cube",
    "bmp_selaf_icon_handle",
    "bmp_selaf_icon_jcard",
    "bmp_selaf_icon_jcard_l",
    "bmp_selaf_icon_mcard",
    "bmp_selaf_licence",
    "bmp_selaf_licence_b",
    "bmp_selaf_maru",
    "bmp_selaf_mode_race",
    "bmp_selaf_mode_time",
    "bmp_selaf_push_button",
    "bmp_selaf_s_sinai",
    "bmp_selaf_s_suru",
    "bmp_selaf_uketuke",
    "bmp_selaf_vs",
    "bmp_selaf_waku",
    "bmp_selaf_waku_2",
    "bmp_selaf_waku_course",
    "bmp_selaf_waku_course_bar",
    "bmp_selaf_waku_ghost",
    "bmp_selaf_window",
    "bmp_selaf_window_deco",
    "bmp_selaf_arrow_handle",
    "bmp_selaf_data_waku",
    "bmp_selaf_data_waku_3",
    "bmp_selaf_difficulty_asc",
    "bmp_selaf_difficulty_w",
    "bmp_selaf_entry",
    "bmp_selaf_line_1",
    "bmp_selaf_line_2",
    "bmp_selaf_machine",
    "bmp_selaf_machine_sensor",
    "bmp_selaf_selector",
    "bmp_selaf_selector_w",
    "bmp_selaf_window_shine",
    "bmp_selaf_banner",
    "bmp_selaf_bg",
    "bmp_selaf_course_icon",
    "bmp_selaf_data_waku2",
    "bmp_selaf_data_waku_4",
    "bmp_selaf_data_waku_5",
    "bmp_selaf_ghost_asc",
    "bmp_selaf_ghost_asc_staff",
    "bmp_selaf_sensor",
    "bmp_selaf_w",
};
static const char* const s_bitmap_names_selfa[] = {
    "bmp_selfa_face",
};
static const char* const s_bitmap_names_selgf[] = {
    "bmp_selgf_course_icon",
    "bmp_selgf_course_icon_e3",
    "bmp_selgf_cup_icon_a",
    "bmp_selgf_cup_icon_b",
    "bmp_selgf_cup_icon_c",
    "bmp_selgf_cup_icon_d",
    "bmp_selgf_cup_icon_e",
    "bmp_selgf_level",
    "bmp_selgf_mode_bg_asc",
    "bmp_selgf_mode_waku",
    "bmp_selgf_mode_waku_bar",
    "bmp_selgf_music",
    "bmp_selgf_next",
    "bmp_selgf_next_waku",
    "bmp_selgf_window",
    "bmp_selgf_window_deco",
    "bmp_selgf_course_icon_waku",
    "bmp_selgf_cup_bg",
    "bmp_selgf_cup_w",
    "bmp_selgf_difficulty",
    "bmp_selgf_difficulty_s",
    "bmp_selgf_mode_asc_custom",
    "bmp_selgf_mode_asc_custom_s",
    "bmp_selgf_mode_asc_gp",
    "bmp_selgf_mode_asc_gp_s",
    "bmp_selgf_mode_asc_option",
    "bmp_selgf_mode_asc_option_s",
    "bmp_selgf_mode_asc_practice",
    "bmp_selgf_mode_asc_practice_s",
    "bmp_selgf_mode_asc_profile",
    "bmp_selgf_mode_asc_profile_s",
    "bmp_selgf_mode_asc_replay",
    "bmp_selgf_mode_asc_replay_s",
    "bmp_selgf_mode_asc_story",
    "bmp_selgf_mode_asc_story_s",
    "bmp_selgf_mode_asc_time",
    "bmp_selgf_mode_asc_time_s",
    "bmp_selgf_mode_asc_vs",
    "bmp_selgf_mode_asc_vs_s",
    "bmp_selgf_mode_select",
    "bmp_selgf_music_light",
    "bmp_selgf_player_asc",
    "bmp_selgf_player_asc_s",
    "bmp_selgf_selector",
    "bmp_selgf_selector_w",
    "bmp_selgf_time_asc",
    "bmp_selgf_time_asc_s",
    "bmp_selgf_window_shine",
    "bmp_selgf_course_icon_q",
};
static const char* const s_bitmap_names_selta[] = {
    "bmp_selta_arrow", "bmp_selta_graph", "bmp_selta_num", "bmp_selta_asc", "bmp_selta_waku",
};
static const char* const s_bitmap_names_shop[] = {
    "bmp_shop_asc",
    "bmp_shop_asc_waku",
    "bmp_shop_card",
    "bmp_shop_cursor",
    "bmp_shop_data_waku_3",
    "bmp_shop_data_waku_b",
    "bmp_shop_data_waku_b_2",
    "bmp_shop_icon_custom",
    "bmp_shop_icon_item",
    "bmp_shop_icon_machine",
    "bmp_shop_mode_waku",
    "bmp_shop_new",
    "bmp_shop_new_light",
    "bmp_shop_next",
    "bmp_shop_selector",
    "bmp_shop_soldout",
    "bmp_shop_top",
    "bmp_shop_top_waku",
    "bmp_shop_waku_b",
    "bmp_shop_waku_g",
    "bmp_shop_waku_m",
    "bmp_shop_waku_r",
    "bmp_shop_waku_y",
    "bmp_shop_arrow_grow",
    "bmp_shop_custom",
    "bmp_shop_custom_b",
    "bmp_shop_item",
    "bmp_shop_item_b",
    "bmp_shop_machine",
    "bmp_shop_machine_b",
    "bmp_shop_w",
    "bmp_shop_asc_s",
    "bmp_shop_data_waku",
    "bmp_shop_data_waku_2",
    "bmp_shop_data_waku_a",
    "bmp_shop_data_waku_c",
    "bmp_shop_question",
};
static const char* const s_bitmap_names_sstg_sto01[] = {
    "bmp_sstg_sto01",
};
static const char* const s_bitmap_names_sstg_sto02[] = {
    "bmp_sstg_sto02",
};
static const char* const s_bitmap_names_sstg_sto03[] = {
    "bmp_sstg_sto03",
};
static const char* const s_bitmap_names_sstg_sto04[] = {
    "bmp_sstg_sto04",
};
static const char* const s_bitmap_names_sstg_sto05[] = {
    "bmp_sstg_sto05",
};
static const char* const s_bitmap_names_sstg_sto06[] = {
    "bmp_sstg_sto06",
};
static const char* const s_bitmap_names_sstg_sto07[] = {
    "bmp_sstg_sto07",
};
static const char* const s_bitmap_names_sstg_sto08[] = {
    "bmp_sstg_sto08",
};
static const char* const s_bitmap_names_sstg_sto09[] = {
    "bmp_sstg_sto09",
};
static const char* const s_bitmap_names_stg_big[] = {
    "bmp_stg_big_bg",
};
static const char* const s_bitmap_names_stg_cas[] = {
    "bmp_stg_cas_bg",
};
static const char* const s_bitmap_names_stg_com[] = {
    "bmp_stg_com_bg",
};
static const char* const s_bitmap_names_stg_ele[] = {
    "bmp_stg_ele_bg",
};
static const char* const s_bitmap_names_stg_fir[] = {
    "bmp_stg_fir_bg",
};
static const char* const s_bitmap_names_stg_for[] = {
    "bmp_stg_for_bg",
};
static const char* const s_bitmap_names_stg_lig[] = {
    "bmp_stg_lig_bg",
};
static const char* const s_bitmap_names_stg_met[] = {
    "bmp_stg_met_bg",
};
static const char* const s_bitmap_names_stg_mut[] = {
    "bmp_stg_mut_bg",
};
static const char* const s_bitmap_names_stg_por[] = {
    "bmp_stg_por_bg",
};
static const char* const s_bitmap_names_stg_rai[] = {
    "bmp_stg_rai_bg",
};
static const char* const s_bitmap_names_stg_san[] = {
    "bmp_stg_san_bg",
};
static const char* const s_bitmap_names_stg_tow[] = {
    "bmp_stg_tow_bg",
};
static const char* const s_bitmap_names_sto[] = {
    "bmp_sto_900",       "bmp_sto_accelon",    "bmp_sto_arrow",       "bmp_sto_arrow_02",   "bmp_sto_asc",
    "bmp_sto_asc_02",    "bmp_sto_asc_km",     "bmp_sto_asc_kmh",     "bmp_sto_asc_m",      "bmp_sto_clear",
    "bmp_sto_count",     "bmp_sto_danger",     "bmp_sto_failed",      "bmp_sto_flag",       "bmp_sto_get",
    "bmp_sto_meter",     "bmp_sto_meter_waku", "bmp_sto_mission",     "bmp_sto_num",        "bmp_sto_rest",
    "bmp_sto_skeleton",  "bmp_sto_timeup",     "bmp_sto_top",         "bmp_sto_waku_b",     "bmp_sto_waku_g",
    "bmp_sto_waku_r",    "bmp_sto_waku_r_l",   "bmp_sto_meter_line",  "bmp_sto_waku_light", "bmp_sto_asc_2",
    "bmp_sto_asc_slash", "bmp_sto_data_waku",  "bmp_sto_meter_shine", "bmp_sto_waku_01",    "bmp_sto_window",
};
static const char* const s_bitmap_names_view[] = {
    "bmp_view_area", "bmp_view_lap", "bmp_view_lap_num", "bmp_view_asc_record", "bmp_view_num",
};

/* s_bitmap_names */
static const char* const* const s_bitmap_names[BITMAP_CTGR_NUM] = {
    s_bitmap_names_com, s_bitmap_names_adv, s_bitmap_names_advac, s_bitmap_names_advgc, s_bitmap_names_cardt_arobin,
    s_bitmap_names_cardt_bbull, s_bitmap_names_cardt_bfalcon, s_bitmap_names_cardt_bfang, s_bitmap_names_cardt_cbear, s_bitmap_names_cardt_custom,
    s_bitmap_names_cardt_danc, s_bitmap_names_cardt_darks, s_bitmap_names_cardt_dclaw, s_bitmap_names_cardt_fats, s_bitmap_names_cardt_fsting,
    s_bitmap_names_cardt_gfox, s_bitmap_names_cardt_gpan, s_bitmap_names_cardt_gstar, s_bitmap_names_cardt_gtaxi, s_bitmap_names_cardt_hhawk,
    s_bitmap_names_cardt_hspeed, s_bitmap_names_cardt_itiger, s_bitmap_names_cardt_kmete, s_bitmap_names_cardt_lwy, s_bitmap_names_cardt_mgull,
    s_bitmap_names_cardt_mhurr, s_bitmap_names_cardt_mty, s_bitmap_names_cardt_mwolf, s_bitmap_names_cardt_nthun, s_bitmap_names_cardt_pinks,
    s_bitmap_names_cardt_prabbit, s_bitmap_names_cardt_qmete, s_bitmap_names_cardt_rainp, s_bitmap_names_cardt_rgaze, s_bitmap_names_cardt_rrock,
    s_bitmap_names_cardt_sang, s_bitmap_names_cardt_scarp, s_bitmap_names_cardt_smoon, s_bitmap_names_cardt_sphan, s_bitmap_names_cardt_spira,
    s_bitmap_names_cardt_srat, s_bitmap_names_cardt_tnori, s_bitmap_names_cardt_wboar, s_bitmap_names_cardt_wcat, s_bitmap_names_cardt_wgoose,
    s_bitmap_names_cardt_wwasp, s_bitmap_names_carname_arobin, s_bitmap_names_carname_bbull, s_bitmap_names_carname_bfalcon, s_bitmap_names_carname_bfang,
    s_bitmap_names_carname_cbear, s_bitmap_names_carname_danc, s_bitmap_names_carname_darks, s_bitmap_names_carname_dclaw, s_bitmap_names_carname_fats,
    s_bitmap_names_carname_fsting, s_bitmap_names_carname_gfox, s_bitmap_names_carname_gpan, s_bitmap_names_carname_gstar, s_bitmap_names_carname_gtaxi,
    s_bitmap_names_carname_hhawk, s_bitmap_names_carname_hspeed, s_bitmap_names_carname_itiger, s_bitmap_names_carname_kmete, s_bitmap_names_carname_lwy,
    s_bitmap_names_carname_mgull, s_bitmap_names_carname_mhurr, s_bitmap_names_carname_mty, s_bitmap_names_carname_mwolf, s_bitmap_names_carname_nthun,
    s_bitmap_names_carname_pinks, s_bitmap_names_carname_prabbit, s_bitmap_names_carname_qmete, s_bitmap_names_carname_rainp, s_bitmap_names_carname_rgaze,
    s_bitmap_names_carname_rrock, s_bitmap_names_carname_sang, s_bitmap_names_carname_scarp, s_bitmap_names_carname_smoon, s_bitmap_names_carname_sphan,
    s_bitmap_names_carname_spira, s_bitmap_names_carname_srat, s_bitmap_names_carname_tnori, s_bitmap_names_carname_wboar, s_bitmap_names_carname_wcat,
    s_bitmap_names_carname_wgoose, s_bitmap_names_carname_wwasp, s_bitmap_names_cha_arrow, s_bitmap_names_cha_baba, s_bitmap_names_cha_beastman,
    s_bitmap_names_cha_billy, s_bitmap_names_cha_blood, s_bitmap_names_cha_boss, s_bitmap_names_cha_clash, s_bitmap_names_cha_dai,
    s_bitmap_names_cha_daigoroh, s_bitmap_names_cha_digiboy, s_bitmap_names_cha_don, s_bitmap_names_cha_draq, s_bitmap_names_cha_ead,
    s_bitmap_names_cha_falcon, s_bitmap_names_cha_gazelle, s_bitmap_names_cha_gen, s_bitmap_names_cha_goma, s_bitmap_names_cha_gordon,
    s_bitmap_names_cha_goroh, s_bitmap_names_cha_guster, s_bitmap_names_cha_jack, s_bitmap_names_cha_james, s_bitmap_names_cha_jody,
    s_bitmap_names_cha_kate, s_bitmap_names_cha_leon, s_bitmap_names_cha_lily, s_bitmap_names_cha_michael, s_bitmap_names_cha_mrs,
    s_bitmap_names_cha_neelsen, s_bitmap_names_cha_octman, s_bitmap_names_cha_pico, s_bitmap_names_cha_pj, s_bitmap_names_cha_prisia,
    s_bitmap_names_cha_qqq, s_bitmap_names_cha_rex, s_bitmap_names_cha_roger, s_bitmap_names_cha_san, s_bitmap_names_cha_shadow,
    s_bitmap_names_cha_sherlock, s_bitmap_names_cha_shio, s_bitmap_names_cha_spade, s_bitmap_names_cha_stewart, s_bitmap_names_cha_tanaka,
    s_bitmap_names_cha_zoda, s_bitmap_names_compo, s_bitmap_names_conf, s_bitmap_names_cus, s_bitmap_names_emb,
    s_bitmap_names_end, s_bitmap_names_face, s_bitmap_names_gar, s_bitmap_names_gov, s_bitmap_names_gra,
    s_bitmap_names_int, s_bitmap_names_item, s_bitmap_names_logo, s_bitmap_names_name, s_bitmap_names_opt,
    s_bitmap_names_pas, s_bitmap_names_pil, s_bitmap_names_pro, s_bitmap_names_rac, s_bitmap_names_rank,
    s_bitmap_names_rep, s_bitmap_names_res, s_bitmap_names_resac, s_bitmap_names_resgc, s_bitmap_names_sel,
    s_bitmap_names_sel1p, s_bitmap_names_sel1w, s_bitmap_names_sel4p, s_bitmap_names_selac, s_bitmap_names_selaf,
    s_bitmap_names_selfa, s_bitmap_names_selgf, s_bitmap_names_selta, s_bitmap_names_shop, s_bitmap_names_sstg_sto01,
    s_bitmap_names_sstg_sto02, s_bitmap_names_sstg_sto03, s_bitmap_names_sstg_sto04, s_bitmap_names_sstg_sto05, s_bitmap_names_sstg_sto06,
    s_bitmap_names_sstg_sto07, s_bitmap_names_sstg_sto08, s_bitmap_names_sstg_sto09, s_bitmap_names_stg_big, s_bitmap_names_stg_cas,
    s_bitmap_names_stg_com, s_bitmap_names_stg_ele, s_bitmap_names_stg_fir, s_bitmap_names_stg_for, s_bitmap_names_stg_lig,
    s_bitmap_names_stg_met, s_bitmap_names_stg_mut, s_bitmap_names_stg_por, s_bitmap_names_stg_rai, s_bitmap_names_stg_san,
    s_bitmap_names_stg_tow, s_bitmap_names_sto, s_bitmap_names_view,
};

/* Sprite numbers of each category, BITMAP_ID_END-terminated (lbl_1_data_19388 .. lbl_1_data_19FC0). */
/* Named like s_bitmap_names_<category> ("BMP_COM": s_bitmap_ids_com). */
static const s16 s_bitmap_ids_com[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, BITMAP_ID_END};
static const s16 s_bitmap_ids_adv[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_advac[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, BITMAP_ID_END};
static const s16 s_bitmap_ids_advgc[] = {0, 1, 2, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_arobin[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_bbull[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_bfalcon[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_bfang[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_cbear[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_custom[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_danc[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_darks[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_dclaw[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_fats[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_fsting[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_gfox[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_gpan[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_gstar[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_gtaxi[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_hhawk[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_hspeed[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_itiger[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_kmete[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_lwy[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_mgull[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_mhurr[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_mty[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_mwolf[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_nthun[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_pinks[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_prabbit[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_qmete[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_rainp[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_rgaze[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_rrock[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_sang[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_scarp[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_smoon[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_sphan[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_spira[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_srat[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_tnori[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_wboar[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_wcat[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_wgoose[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cardt_wwasp[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_arobin[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_bbull[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_bfalcon[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_bfang[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_cbear[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_danc[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_darks[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_dclaw[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_fats[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_fsting[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_gfox[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_gpan[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_gstar[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_gtaxi[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_hhawk[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_hspeed[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_itiger[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_kmete[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_lwy[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_mgull[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_mhurr[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_mty[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_mwolf[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_nthun[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_pinks[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_prabbit[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_qmete[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_rainp[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_rgaze[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_rrock[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_sang[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_scarp[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_smoon[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_sphan[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_spira[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_srat[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_tnori[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_wboar[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_wcat[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_wgoose[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_carname_wwasp[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_arrow[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_baba[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_beastman[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_billy[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_blood[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_boss[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_clash[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_dai[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_daigoroh[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_digiboy[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_don[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_draq[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_ead[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_falcon[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_gazelle[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_gen[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_goma[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_gordon[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_goroh[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_guster[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_jack[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_james[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_jody[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_kate[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_leon[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_lily[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_michael[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_mrs[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_neelsen[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_octman[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_pico[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_pj[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_prisia[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_qqq[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_rex[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_roger[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_san[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_shadow[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_sherlock[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_shio[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_spade[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_stewart[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_tanaka[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_cha_zoda[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_compo[] = {
    0,   1,   2,   3,   4,   5,   6,   7,   8,   9,   10,           11,  12,  13,  14,  15,  16,  17,  18,  19,
    20,  21,  22,  23,  24,  25,  26,  27,  28,  29,  30,           31,  32,  33,  34,  35,  36,  37,  38,  39,
    40,  41,  42,  43,  44,  45,  46,  47,  48,  49,  50,           51,  52,  53,  54,  55,  56,  57,  58,  59,
    60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,           71,  72,  73,  74,  75,  76,  77,  78,  79,
    80,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,           91,  92,  93,  94,  95,  96,  97,  98,  99,
    100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110,          111, 112, 113, 114, 115, 116, 117, 118, 119,
    120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130,          131, 132, 133, 134, 135, 136, 137, 138, 139,
    140, 141, 142, 143, 144, 145, 146, 147, 148, 149, 150,          151, 152, 153, 154, 155, 156, 157, 158, 159,
    160, 161, 162, 163, 164, 165, 166, 167, 168, 169, 170,          171, 172, 173, 174, 175, 176, 177, 178, 179,
    180, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190,          191, 192, 193, 194, 195, 196, 197, 198, 199,
    200, 201, 202, 203, 204, 205, 206, 207, 208, 209, BITMAP_ID_END};
static const s16 s_bitmap_ids_conf[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, BITMAP_ID_END};
static const s16 s_bitmap_ids_cus[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, BITMAP_ID_END};
static const s16 s_bitmap_ids_emb[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,           14, 15, 16,
                                       17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30,           31, 32, 33,
                                       34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,           48, 49, 50,
                                       51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, BITMAP_ID_END};
static const s16 s_bitmap_ids_end[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12,           13, 14,
                                       15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,           28, 29,
                                       30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, BITMAP_ID_END};
static const s16 s_bitmap_ids_face[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, BITMAP_ID_END};
static const s16 s_bitmap_ids_gar[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,           14,
                                       15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28,           29,
                                       30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, BITMAP_ID_END};
static const s16 s_bitmap_ids_gov[] = {0, 1, BITMAP_ID_END};
static const s16 s_bitmap_ids_gra[] = {0, 1, BITMAP_ID_END};
static const s16 s_bitmap_ids_int[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, BITMAP_ID_END};
static const s16 s_bitmap_ids_item[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,           11,
                                       12, 13, 14, 15, 16, 17, 18, 19, 20, 21, BITMAP_ID_END};
static const s16 s_bitmap_ids_logo[] = {0, 1, 2, 3, 4, BITMAP_ID_END};
static const s16 s_bitmap_ids_name[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, BITMAP_ID_END};
static const s16 s_bitmap_ids_opt[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, BITMAP_ID_END};
static const s16 s_bitmap_ids_pas[] = {0, 1, 2, 3, 4, 5, 6, BITMAP_ID_END};
static const s16 s_bitmap_ids_pil[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, BITMAP_ID_END};
static const s16 s_bitmap_ids_pro[] = {0, 1, 2, 3, 4, 5, 6, BITMAP_ID_END};
static const s16 s_bitmap_ids_rac[] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
    23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45,
    46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68,
    69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, BITMAP_ID_END};
static const s16 s_bitmap_ids_rank[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_rep[] = {0, 1, 2, 3, 4, 5, 6, 7, BITMAP_ID_END};
static const s16 s_bitmap_ids_res[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                       16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
                                       32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
                                       48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, BITMAP_ID_END};
static const s16 s_bitmap_ids_resac[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, BITMAP_ID_END};
static const s16 s_bitmap_ids_resgc[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, BITMAP_ID_END};
static const s16 s_bitmap_ids_sel[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,           12, 13,
                                       14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,           26, 27,
                                       28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, BITMAP_ID_END};
static const s16 s_bitmap_ids_sel1p[] = {0, 1, 2, 3, BITMAP_ID_END};
static const s16 s_bitmap_ids_sel1w[] = {0, 1, 2, 3, 4, BITMAP_ID_END};
static const s16 s_bitmap_ids_sel4p[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, BITMAP_ID_END};
static const s16 s_bitmap_ids_selac[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14,           15,
                                       16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30,           31,
                                       32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, BITMAP_ID_END};
static const s16 s_bitmap_ids_selaf[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16,
                                       17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33,
                                       34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50,
                                       51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, BITMAP_ID_END};
static const s16 s_bitmap_ids_selfa[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_selgf[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,           16,
                                       17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32,           33,
                                       34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, BITMAP_ID_END};
static const s16 s_bitmap_ids_selta[] = {0, 1, 2, 3, 4, BITMAP_ID_END};
static const s16 s_bitmap_ids_shop[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,           12,
                                       13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,           25,
                                       26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto01[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto02[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto03[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto04[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto05[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto06[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto07[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto08[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sstg_sto09[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_big[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_cas[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_com[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_ele[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_fir[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_for[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_lig[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_met[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_mut[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_por[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_rai[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_san[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_stg_tow[] = {0, BITMAP_ID_END};
static const s16 s_bitmap_ids_sto[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,
                                       12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23,
                                       24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, BITMAP_ID_END};
static const s16 s_bitmap_ids_view[] = {0, 1, 2, 3, 4, BITMAP_ID_END};

/* s_bitmap_ids */
static const s16* const s_bitmap_ids[BITMAP_CTGR_NUM] = {
    s_bitmap_ids_com, s_bitmap_ids_adv, s_bitmap_ids_advac, s_bitmap_ids_advgc, s_bitmap_ids_cardt_arobin, s_bitmap_ids_cardt_bbull,
    s_bitmap_ids_cardt_bfalcon, s_bitmap_ids_cardt_bfang, s_bitmap_ids_cardt_cbear, s_bitmap_ids_cardt_custom, s_bitmap_ids_cardt_danc, s_bitmap_ids_cardt_darks,
    s_bitmap_ids_cardt_dclaw, s_bitmap_ids_cardt_fats, s_bitmap_ids_cardt_fsting, s_bitmap_ids_cardt_gfox, s_bitmap_ids_cardt_gpan, s_bitmap_ids_cardt_gstar,
    s_bitmap_ids_cardt_gtaxi, s_bitmap_ids_cardt_hhawk, s_bitmap_ids_cardt_hspeed, s_bitmap_ids_cardt_itiger, s_bitmap_ids_cardt_kmete, s_bitmap_ids_cardt_lwy,
    s_bitmap_ids_cardt_mgull, s_bitmap_ids_cardt_mhurr, s_bitmap_ids_cardt_mty, s_bitmap_ids_cardt_mwolf, s_bitmap_ids_cardt_nthun, s_bitmap_ids_cardt_pinks,
    s_bitmap_ids_cardt_prabbit, s_bitmap_ids_cardt_qmete, s_bitmap_ids_cardt_rainp, s_bitmap_ids_cardt_rgaze, s_bitmap_ids_cardt_rrock, s_bitmap_ids_cardt_sang,
    s_bitmap_ids_cardt_scarp, s_bitmap_ids_cardt_smoon, s_bitmap_ids_cardt_sphan, s_bitmap_ids_cardt_spira, s_bitmap_ids_cardt_srat, s_bitmap_ids_cardt_tnori,
    s_bitmap_ids_cardt_wboar, s_bitmap_ids_cardt_wcat, s_bitmap_ids_cardt_wgoose, s_bitmap_ids_cardt_wwasp, s_bitmap_ids_carname_arobin, s_bitmap_ids_carname_bbull,
    s_bitmap_ids_carname_bfalcon, s_bitmap_ids_carname_bfang, s_bitmap_ids_carname_cbear, s_bitmap_ids_carname_danc, s_bitmap_ids_carname_darks, s_bitmap_ids_carname_dclaw,
    s_bitmap_ids_carname_fats, s_bitmap_ids_carname_fsting, s_bitmap_ids_carname_gfox, s_bitmap_ids_carname_gpan, s_bitmap_ids_carname_gstar, s_bitmap_ids_carname_gtaxi,
    s_bitmap_ids_carname_hhawk, s_bitmap_ids_carname_hspeed, s_bitmap_ids_carname_itiger, s_bitmap_ids_carname_kmete, s_bitmap_ids_carname_lwy, s_bitmap_ids_carname_mgull,
    s_bitmap_ids_carname_mhurr, s_bitmap_ids_carname_mty, s_bitmap_ids_carname_mwolf, s_bitmap_ids_carname_nthun, s_bitmap_ids_carname_pinks, s_bitmap_ids_carname_prabbit,
    s_bitmap_ids_carname_qmete, s_bitmap_ids_carname_rainp, s_bitmap_ids_carname_rgaze, s_bitmap_ids_carname_rrock, s_bitmap_ids_carname_sang, s_bitmap_ids_carname_scarp,
    s_bitmap_ids_carname_smoon, s_bitmap_ids_carname_sphan, s_bitmap_ids_carname_spira, s_bitmap_ids_carname_srat, s_bitmap_ids_carname_tnori, s_bitmap_ids_carname_wboar,
    s_bitmap_ids_carname_wcat, s_bitmap_ids_carname_wgoose, s_bitmap_ids_carname_wwasp, s_bitmap_ids_cha_arrow, s_bitmap_ids_cha_baba, s_bitmap_ids_cha_beastman,
    s_bitmap_ids_cha_billy, s_bitmap_ids_cha_blood, s_bitmap_ids_cha_boss, s_bitmap_ids_cha_clash, s_bitmap_ids_cha_dai, s_bitmap_ids_cha_daigoroh,
    s_bitmap_ids_cha_digiboy, s_bitmap_ids_cha_don, s_bitmap_ids_cha_draq, s_bitmap_ids_cha_ead, s_bitmap_ids_cha_falcon, s_bitmap_ids_cha_gazelle,
    s_bitmap_ids_cha_gen, s_bitmap_ids_cha_goma, s_bitmap_ids_cha_gordon, s_bitmap_ids_cha_goroh, s_bitmap_ids_cha_guster, s_bitmap_ids_cha_jack,
    s_bitmap_ids_cha_james, s_bitmap_ids_cha_jody, s_bitmap_ids_cha_kate, s_bitmap_ids_cha_leon, s_bitmap_ids_cha_lily, s_bitmap_ids_cha_michael,
    s_bitmap_ids_cha_mrs, s_bitmap_ids_cha_neelsen, s_bitmap_ids_cha_octman, s_bitmap_ids_cha_pico, s_bitmap_ids_cha_pj, s_bitmap_ids_cha_prisia,
    s_bitmap_ids_cha_qqq, s_bitmap_ids_cha_rex, s_bitmap_ids_cha_roger, s_bitmap_ids_cha_san, s_bitmap_ids_cha_shadow, s_bitmap_ids_cha_sherlock,
    s_bitmap_ids_cha_shio, s_bitmap_ids_cha_spade, s_bitmap_ids_cha_stewart, s_bitmap_ids_cha_tanaka, s_bitmap_ids_cha_zoda, s_bitmap_ids_compo,
    s_bitmap_ids_conf, s_bitmap_ids_cus, s_bitmap_ids_emb, s_bitmap_ids_end, s_bitmap_ids_face, s_bitmap_ids_gar,
    s_bitmap_ids_gov, s_bitmap_ids_gra, s_bitmap_ids_int, s_bitmap_ids_item, s_bitmap_ids_logo, s_bitmap_ids_name,
    s_bitmap_ids_opt, s_bitmap_ids_pas, s_bitmap_ids_pil, s_bitmap_ids_pro, s_bitmap_ids_rac, s_bitmap_ids_rank,
    s_bitmap_ids_rep, s_bitmap_ids_res, s_bitmap_ids_resac, s_bitmap_ids_resgc, s_bitmap_ids_sel, s_bitmap_ids_sel1p,
    s_bitmap_ids_sel1w, s_bitmap_ids_sel4p, s_bitmap_ids_selac, s_bitmap_ids_selaf, s_bitmap_ids_selfa, s_bitmap_ids_selgf,
    s_bitmap_ids_selta, s_bitmap_ids_shop, s_bitmap_ids_sstg_sto01, s_bitmap_ids_sstg_sto02, s_bitmap_ids_sstg_sto03, s_bitmap_ids_sstg_sto04,
    s_bitmap_ids_sstg_sto05, s_bitmap_ids_sstg_sto06, s_bitmap_ids_sstg_sto07, s_bitmap_ids_sstg_sto08, s_bitmap_ids_sstg_sto09, s_bitmap_ids_stg_big,
    s_bitmap_ids_stg_cas, s_bitmap_ids_stg_com, s_bitmap_ids_stg_ele, s_bitmap_ids_stg_fir, s_bitmap_ids_stg_for, s_bitmap_ids_stg_lig,
    s_bitmap_ids_stg_met, s_bitmap_ids_stg_mut, s_bitmap_ids_stg_por, s_bitmap_ids_stg_rai, s_bitmap_ids_stg_san, s_bitmap_ids_stg_tow,
    s_bitmap_ids_sto, s_bitmap_ids_view,
};

/* g_bitmap_cha_ctgrs */
s32 g_bitmap_cha_ctgrs[BITMAP_CHA_NUM] = {
    101, 109, 128, 88,  105, 117, 100, 116, 99, 108, 90, 110, 130, 107, 121, 104, 106, 89,  111, 87,  114, 126,
    115, 113, 91,  129, 98,  122, 93,  124, 92, 97,  96, 94,  127, 95,  119, 112, 118, 120, 125, 103, 123, 102,
};

/* s_bitmap_lz_header: the first 32 bytes of a compressed file, read to size the buffers: two
 * little-endian words, the size of the compressed data after the file's 8-byte header and the
 * size of the decompressed file. */
static u8 s_bitmap_lz_header[0x20];
/* s_bitmap_selected: file of the category last passed to bitmap_select_ctgr (nothing reads it). */
static BitmapFile* s_bitmap_selected;
/* s_bitmap_name_buf: bitmap_get_name's result. */
static char s_bitmap_name_buf[0x34];

/* Range check of a category number (inlined in every public entry point). */
static inline BOOL bitmap_ctgr_is_valid(s32 ctgr) {
    BOOL valid;

    if (ctgr > BITMAP_CTGR_NUM - 1) {
        valid = FALSE;
    } else {
        valid = ctgr >= 0;
    }
    return valid;
}

/* lwbrx: a little-endian word. */
static inline u32 bitmap_read_le_u32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* port: the image table of a texture file is big-endian; convert it in place to native byte order
 * so that the game reads BitmapImage directly (the console used the file bytes as they are). The
 * image data stays in GX texture format. */
static void bitmap_images_to_native(BitmapImage* images, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) {
        const u8* raw = (const u8*)&images[i];
        u32 format = read_be_u32(raw + 0x0);
        u32 offset = read_be_u32(raw + 0x4);
        u16 width = read_be_u16(raw + 0x8);
        u16 height = read_be_u16(raw + 0xA);
        u16 unused_0C = read_be_u16(raw + 0xC);
        u16 unused_0E = read_be_u16(raw + 0xE);

        images[i].format = format;
        images[i].offset = offset;
        images[i].width = width;
        images[i].height = height;
        images[i].unused_0C = unused_0C;
        images[i].unused_0E = unused_0E;
    }
}

/* Loads category 0 (common sprites) into the OS arena, selects it and marks every bitmap heap as
 * not created. */
/* @orig main_rel 0x000479B0 */
void bitmap_init(void) {
    bitmap_load_ctgr_to_arena(0);
    bitmap_select_ctgr(0);
    s_bitmap_heaps[0].heap = BITMAP_HEAP_NONE;
    s_bitmap_heaps[1].heap = BITMAP_HEAP_NONE;
    s_bitmap_heaps[2].heap = BITMAP_HEAP_NONE;
}

/* Loads the categories of a scene list (each into its heap; already loaded ones are skipped). */
/* @orig main_rel 0x000479F0 */
void bitmap_load_scene(s32 scene) {
    const BitmapSceneCtgr* entry = s_bitmap_scene_lists[(s16)scene];
    s32 i;

    for (i = 0; i < BITMAP_SCENE_CTGR_MAX; i++, entry++) {
        if (entry->ctgr == BITMAP_SCENE_END) {
            break;
        }
        bitmap_load_ctgr_to_heap(entry->ctgr, entry->heap_id);
    }
}

/* Unloads the categories of a scene list (destroying bitmap heaps that become empty); at the end
 * of the list also resets two font.c states (sprite_obj_clear_all, sprite_queue_clear). */
/* @orig main_rel 0x00047A60 */
void bitmap_free_scene(s32 scene) {
    const BitmapSceneCtgr* entry = s_bitmap_scene_lists[(s16)scene];
    s32 i;

    for (i = 0; i < BITMAP_SCENE_CTGR_MAX; i++, entry++) {
        if (entry->ctgr == BITMAP_SCENE_END) {
            sprite_obj_clear_all();
            sprite_queue_clear();
            break;
        }
        bitmap_unload_ctgr(entry->ctgr);
    }
}

/* Loads the texture file of a category for g_language and creates a GX texture object for each
 * image. `use_arena`: buffers from the OS arena (a compressed file is read into a temporary buffer
 * at the top of the arena), otherwise from the category's heap. `alloc`: allocate a new buffer,
 * otherwise reuse ctgr->file (reload). Returns FALSE if the file cannot be opened or read. */
/* @orig main_rel 0x00047AD4 */
static BOOL bitmap_load_file(BitmapCtgr* ctgr, s32 heap_id, BOOL use_arena, BOOL alloc) {
    LoadFile file;
    const char* path;
    s32 heap;
    s32 path_len;
    u32 packed_size;
    u32 size;
    void* arena_hi = NULL; /* port: initialised; only set and used with use_arena && alloc */
    void* packed = NULL;   /* port: initialised; only set and used with use_arena && alloc */
    BitmapFile* bmp;
    u8* data;
    u32 i;

    av_wait_draw_done();
    path = ctgr->file_names[g_language];
    if (!load_open(path, &file)) {
        return FALSE;
    }
    if (heap_id == 0) {
        s_bitmap_heaps[heap_id].heap = g_main_heap;
    }
    heap = s_bitmap_heaps[heap_id].heap;
    path_len = (s32)strlen(path);
    if (path_len >= 3 && strncmp(path + path_len - 3, ".lz", 3) == 0) {
        if (load_read(&file, s_bitmap_lz_header, sizeof(s_bitmap_lz_header), 0) < 0) {
            return FALSE;
        }
        /* whole compressed file (8-byte header + data) and decompressed file, rounded to 32 */
        packed_size = (bitmap_read_le_u32(&s_bitmap_lz_header[0]) + 8 + 31) & ~31u;
        size = (bitmap_read_le_u32(&s_bitmap_lz_header[4]) + 31) & ~31u;
        if (alloc) {
            if (use_arena) {
                arena_hi = OSGetArenaHi();
                bmp = OSAllocFromArenaLo(BITMAP_FILE_ALLOC_SIZE(size), 32);
                packed = OSAllocFromArenaHi(packed_size, 32);
            } else {
                bmp = alloc_malloc(heap, BITMAP_FILE_ALLOC_SIZE(size), "bitmap.c", 303);
            }
        } else {
            bmp = ctgr->file;
        }
        data = BITMAP_FILE_DATA(bmp);
        if (use_arena) {
            if (load_read(&file, packed, (s32)packed_size, 0) < 0) {
                return FALSE;
            }
            if (!load_close(&file)) {
                return FALSE;
            }
            som_decode(packed, data);
        } else if (som_load(path, data) == 0) {
            return FALSE;
        }
        DCFlushRange(data, size);
        if (use_arena) {
            OSSetArenaHi(arena_hi); /* frees the compressed copy */
        }
    } else {
        size = (u32)(load_get_length(&file) + 31) & ~31u;
        if (alloc) {
            if (use_arena) {
                bmp = OSAllocFromArenaLo(BITMAP_FILE_ALLOC_SIZE(size), 32);
            } else {
                bmp = alloc_malloc(heap, BITMAP_FILE_ALLOC_SIZE(size), "bitmap.c", 342);
            }
        } else {
            bmp = ctgr->file;
        }
        data = BITMAP_FILE_DATA(bmp);
        load_read(&file, data, (s32)size, 0);
        load_close(&file);
    }

    bmp->count = read_be_u32(data);
    bmp->images = (BitmapImage*)(data + 4);
    bitmap_images_to_native(bmp->images, bmp->count); /* port: see bitmap_images_to_native */
    if (use_arena) {
        bmp->texobjs = OSAllocFromArenaLo(bmp->count * (u32)sizeof(GXTexObj), 32);
    } else {
        bmp->texobjs = alloc_malloc(heap, bmp->count * (u32)sizeof(GXTexObj), "bitmap.c", 360);
    }
    for (i = 0; i < bmp->count; i++) {
        const BitmapImage* image = &bmp->images[i];
        u8* image_data = data + image->offset;

        if (!(image->format & BITMAP_IMAGE_EMPTY) && image->width != 0 && image->height != 0) {
            GXInitTexObj(&bmp->texobjs[i], image_data, image->width, image->height,
                         (GXTexFmt)(image->format & BITMAP_IMAGE_FORMAT_MASK), GX_CLAMP, GX_CLAMP, GX_FALSE);
        }
    }
    GXInvalidateTexAll();
    ctgr->heap_id = (u8)heap_id;
    ctgr->loaded = TRUE;
    ctgr->file = bmp;
    bitmap_on_load();
    return TRUE;
}

/* Queues the texture file of a category with load.c's load_request_file (kind 1). */
/* @orig main_rel 0x00047E54 */
void bitmap_prefetch_ctgr(s32 ctgr) {
    if (!bitmap_ctgr_is_valid(ctgr)) {
        GAME_PANIC_AT("bitmap.c", 396, "Error! : ctgr is wrong.\n");
    }
    load_request_file(g_bitmap_ctgrs[ctgr].file_names[g_language], 1);
}

/* Loads a category into the OS arena (if not loaded). */
/* @orig main_rel 0x00047EE4 */
void bitmap_load_ctgr_to_arena(s32 ctgr) {
    BitmapCtgr* entry;

    if (!bitmap_ctgr_is_valid(ctgr)) {
        GAME_PANIC_AT("bitmap.c", 424, "Error! : ctgr is wrong.\n");
    }
    entry = &g_bitmap_ctgrs[ctgr];
    if (entry->loaded == 0) {
        bitmap_load_file(entry, 0, TRUE, TRUE);
    }
}

/* Loads a category into the main heap (if not loaded). */
/* @orig main_rel 0x00047F74 */
void bitmap_load_ctgr(s32 ctgr) {
    BitmapCtgr* entry;

    if (!bitmap_ctgr_is_valid(ctgr)) {
        GAME_PANIC_AT("bitmap.c", 437, "Error! : ctgr is wrong.\n");
    }
    entry = &g_bitmap_ctgrs[ctgr];
    if (entry->loaded == 0) {
        bitmap_load_file(entry, 0, FALSE, TRUE);
    }
}

/* Loads a category (if not loaded) into the main heap (heap_id 0) or into bitmap heap 1 or 2,
 * creating that heap first if needed. */
/* @orig main_rel 0x00048004 */
void bitmap_load_ctgr_to_heap(s32 ctgr, s32 heap_id) {
    BitmapCtgr* entry;

    if (!bitmap_ctgr_is_valid(ctgr)) {
        GAME_PANIC_AT("bitmap.c", 453, "Error! : ctgr is wrong.\n");
    }
    entry = &g_bitmap_ctgrs[ctgr];
    if (entry->loaded == 0) {
        if (heap_id == 0) {
            /* bitmap_load_ctgr, inlined */
            if (!bitmap_ctgr_is_valid(ctgr)) {
                GAME_PANIC_AT("bitmap.c", 437, "Error! : ctgr is wrong.\n");
            }
            if (entry->loaded == 0) {
                bitmap_load_file(entry, 0, FALSE, TRUE);
            }
        } else {
            bitmap_heap_create(heap_id);
            bitmap_load_file(entry, heap_id, FALSE, TRUE);
        }
    }
}

/* Unloads a category (BITMAP_CTGR_ALL: all but 0) without destroying its bitmap heap. */
/* @orig main_rel 0x0004811C */
void bitmap_unload_ctgr_keep_heap(s32 ctgr) { bitmap_unload(ctgr, TRUE); }

/* Unloads a category (BITMAP_CTGR_ALL: all but 0) and destroys its bitmap heap if that becomes
 * empty. */
/* @orig main_rel 0x00048140 */
void bitmap_unload_ctgr(s32 ctgr) { bitmap_unload(ctgr, FALSE); }

/* Unloads every category (but 0) loaded into a heap, keeping the heap. */
/* @orig main_rel 0x00048164 */
void bitmap_unload_heap_ctgrs(s32 heap_id) {
    BitmapCtgr* entry = &g_bitmap_ctgrs[1];
    s16 ctgr;

    for (ctgr = 1; ctgr < BITMAP_CTGR_NUM; ctgr++, entry++) {
        if (entry->loaded != 0 && entry->heap_id == heap_id) {
            bitmap_unload(ctgr, TRUE);
        }
    }
}

/* bitmap_unload_ctgr, then resets two font.c states (sprite_obj_clear_all, sprite_queue_clear). */
/* @orig main_rel 0x000481E8 */
void bitmap_unload_ctgr_and_reset(s32 ctgr) {
    bitmap_unload(ctgr, FALSE);
    sprite_obj_clear_all();
    sprite_queue_clear();
}

/* Unloads a category, or with BITMAP_CTGR_ALL every category but 0 (category 0 is never
 * unloaded): frees its texture objects and file buffer and, unless keep_heap, destroys its bitmap
 * heap when no loaded category uses it any more. The buffer pointer stays in ctgr->file. */
/* @orig main_rel 0x00048214 */
void bitmap_unload(s32 ctgr, BOOL keep_heap) {
    BitmapCtgr* entry;
    s16 i;
    s16 end;

    av_wait_draw_done();
    if (ctgr == BITMAP_CTGR_ALL) {
        i = 1;
        end = BITMAP_CTGR_NUM;
    } else {
        i = (s16)(ctgr >= 1 ? ctgr : 1);
        end = (s16)(ctgr + 1);
    }
    for (entry = &g_bitmap_ctgrs[i]; i < end; i++, entry++) {
        if (entry->loaded == 0) {
            continue;
        }
        if (entry->heap_id == 0) {
            alloc_free(g_main_heap, entry->file->texobjs, "bitmap.c", 542);
            alloc_free(g_main_heap, entry->file, "bitmap.c", 543);
            entry->loaded = 0;
        } else {
            alloc_free(s_bitmap_heaps[entry->heap_id].heap, entry->file->texobjs, "bitmap.c", 547);
            alloc_free(s_bitmap_heaps[entry->heap_id].heap, entry->file, "bitmap.c", 548);
            entry->loaded = 0;
            if (!keep_heap) {
                BOOL in_use = FALSE;
                s32 j;

                for (j = 0; j < BITMAP_CTGR_NUM; j++) {
                    if (g_bitmap_ctgrs[j].loaded != 0 && g_bitmap_ctgrs[j].heap_id == entry->heap_id) {
                        in_use = TRUE;
                    }
                }
                if (!in_use) {
                    bitmap_heap_destroy(entry->heap_id);
                }
            }
        }
    }
}

/* Creates bitmap heap 1 or 2 inside the main heap (if it does not exist). */
/* @orig main_rel 0x00048418 */
void bitmap_heap_create(s32 heap_id) {
    BitmapHeap* heap;
    BOOL valid;

    if (heap_id > BITMAP_HEAP_NUM - 1) {
        valid = FALSE;
    } else {
        valid = heap_id >= 0;
    }
    if (!valid) {
        GAME_PANIC_AT("bitmap.c", 584, "Error : heap_id is wrong.");
    }
    heap = &s_bitmap_heaps[heap_id];
    if (heap->heap == BITMAP_HEAP_NONE) {
        heap->buf = alloc_malloc(g_main_heap, heap->size, "bitmap.c", 592);
        heap->heap = heap_create_sub(heap->buf, (u8*)heap->buf + heap->size);
    }
}

/* Destroys a bitmap heap (if it exists) after unloading the categories in it, and frees its
 * memory. */
/* @orig main_rel 0x000484CC */
void bitmap_heap_destroy(s32 heap_id) {
    BitmapHeap* heap = &s_bitmap_heaps[heap_id];
    BitmapCtgr* entry;
    s16 ctgr;

    if (heap->heap != BITMAP_HEAP_NONE) {
        av_wait_draw_done();
        /* bitmap_unload_heap_ctgrs, inlined */
        entry = &g_bitmap_ctgrs[1];
        for (ctgr = 1; ctgr < BITMAP_CTGR_NUM; ctgr++, entry++) {
            if (entry->loaded != 0 && entry->heap_id == heap_id) {
                bitmap_unload(ctgr, TRUE);
            }
        }
        heap_destroy(heap->heap);
        alloc_free(g_main_heap, heap->buf, "bitmap.c", 613);
        heap->heap = BITMAP_HEAP_NONE;
    }
}

/* TRUE while category ctgr's file is loaded. */
/* @orig main_rel 0x000485A8 */
BOOL bitmap_is_loaded(s32 ctgr) { return g_bitmap_ctgrs[ctgr].loaded != 0; }

/* Keeps the file of category ctgr in s_bitmap_selected. */
/* @orig main_rel 0x000485C8 */
void bitmap_select_ctgr(s32 ctgr) {
    s_bitmap_selected = g_bitmap_ctgrs[ctgr].file;
    (void)s_bitmap_selected; /* port: never read by the game; silences -Wunused-but-set-global */
}

/* Debug: the name of image `image` of a category ("none" if unknown), in a static buffer. Not
 * called by the game. */
/* @orig main_rel 0x000485E8 */
const char* bitmap_get_name(s32 ctgr, s32 image) {
    s32 i;

    for (i = 0; s_bitmap_ids[ctgr][i] != BITMAP_ID_END; i++) {
        if (image == s_bitmap_ids[ctgr][i]) {
            strcpy(s_bitmap_name_buf, s_bitmap_names[ctgr][i]);
            return s_bitmap_name_buf;
        }
    }
    strcpy(s_bitmap_name_buf, "none");
    return s_bitmap_name_buf;
}

/* Width of a sprite (8 if its category is not loaded). */
/* @orig main_rel 0x00048690 */
u16 bitmap_get_width(u32 id) {
    BitmapImage* image = bitmap_get_image(id);

    if (image != NULL) {
        return image->width;
    }
    return 8;
}

/* Height of a sprite (8 if its category is not loaded). */
/* @orig main_rel 0x000486C4 */
u16 bitmap_get_height(u32 id) {
    BitmapImage* image = bitmap_get_image(id);

    if (image != NULL) {
        return image->height;
    }
    return 8;
}

/* Texture format of a sprite (GX_TF_I4 if its category is not loaded). */
/* @orig main_rel 0x000486F8 */
GXTexFmt bitmap_get_format(u32 id) {
    BitmapImage* image = bitmap_get_image(id);

    if (image != NULL) {
        return (GXTexFmt)(image->format & BITMAP_IMAGE_FORMAT_MASK);
    }
    return (GXTexFmt)0;
}

/* Image table entry of a sprite, NULL if its category is not loaded. */
/* @orig main_rel 0x00048730 */
BitmapImage* bitmap_get_image(u32 id) {
    BitmapCtgr* ctgr = &g_bitmap_ctgrs[(u16)(id >> 8)];

    if (ctgr != NULL && ctgr->loaded == 1 && ctgr->file != NULL) {
        return &ctgr->file->images[(u8)id];
    }
    return NULL;
}

/* Called after a texture file was loaded; empty. */
/* @orig main_rel 0x0004877C */
void bitmap_on_load(void) {}

/* Reads the files of all loaded categories (but 0) again into their buffers. */
/* @orig main_rel 0x00048780 */
void bitmap_reload_all(void) {
    BitmapCtgr* entry = &g_bitmap_ctgrs[1];
    s32 ctgr;

    for (ctgr = 1; ctgr < BITMAP_CTGR_NUM; ctgr++, entry++) {
        if (entry->loaded != 0) {
            bitmap_load_file(entry, entry->heap_id, FALSE, FALSE);
        }
    }
}
