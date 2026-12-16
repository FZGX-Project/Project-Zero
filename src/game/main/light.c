/* light.c - GX light object / specular light / light set registry (main.rel). */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/light.h"
#include "dol/lcmem.h"
#include "dol/avdisp_mat.h"
/* clang-format on */

/* g_light_work (+ lbl_1_bss_6D7C0 at offset 0x18): see LightWork. */
LightWork g_light_work;

/* ---- Light descriptors and light lists (.data 0x1E558-0x1EE43) ----
 * This is light.c's own initialised .data: light_add_obj / light_create_set address this file's
 * assert strings (0x1EE44, 0x1EE70) as offsets from 0x1E558 (MWCC section base), and the previous
 * unit's data ends at 0x1E558. Only other units use these objects:
 * - g_light_game_list_vNN: entries of the GameCalcLight table g_bg_game_light_lists, g_light_car_list_vNN:
 *   entries of the CarCalcLight table g_bg_car_light_lists (both registered by game_setup_course in the game
 *   unit); vNN = light index of the course, g_course_venue[course]. Courses 5 and 0x15 use
 *   g_light_game_list_special for GameCalcLight. The car unit also reads the ambient colour of the
 *   first light of the game list.
 * - g_light_menu_desc: the single light of the menu / selection screens (light_load_single).
 * - g_light_sub_desc: second light of every list (loaded into GX_LIGHT1).
 * Descriptors that several lists share carry the name of the first list using them. */
/* clang-format off */
/* 0x1E558 */ LightDesc g_light_game_desc_v00 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E58C */ LightDesc g_light_sub_desc = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E5C0 */ LightDesc g_light_menu_desc = {{0.0f, 0.0f, 0.0f}, {-2.0f, -1.0f, -1.5f},
    {0x87, 0x87, 0x87, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E5F4 */ LightDesc g_light_game_desc_v01 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E628 */ LightDesc g_light_game_desc_v02 = {{0.0f, 0.0f, 0.0f}, {-4.0f, -6.0f, 1.0f},
    {0x55, 0x55, 0x5A, 0xFF}, {0xFF, 0xEB, 0xC8, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E65C */ LightDesc g_light_game_desc_v03 = {{0.0f, 0.0f, 0.0f}, {-4.0f, 5.0f, -1.0f},
    {0x55, 0x46, 0x37, 0xFF}, {0x64, 0x6E, 0x78, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E690 */ LightDesc g_light_game_desc_v04 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E6C4 */ LightDesc g_light_game_desc_v06 = {{0.0f, 0.0f, 0.0f}, {-2.5f, 3.0f, -2.5f},
    {0x1C, 0x15, 0x23, 0xFF}, {0xFF, 0x32, 0x00, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E6F8 */ LightDesc g_light_game_desc_v07 = {{0.0f, 0.0f, 0.0f}, {-2.5f, 3.0f, -2.5f},
    {0x1C, 0x15, 0x4B, 0xFF}, {0xFF, 0x32, 0x00, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E72C */ LightDesc g_light_game_desc_v08 = {{0.0f, 0.0f, 0.0f}, {-22.5f, -30.8f, 31.5f},
    {0x9B, 0x87, 0x50, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E760 */ LightDesc g_light_game_desc_v09 = {{0.0f, 0.0f, 0.0f}, {-35.0f, -50.0f, -30.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E794 */ LightDesc g_light_game_desc_v10 = {{0.0f, 0.0f, 0.0f}, {0.5f, -1.5f, 0.5f},
    {0x5F, 0x69, 0x4A, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E7C8 */ LightDesc g_light_game_desc_v11 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0xB4, 0x69, 0x50, 0xFF}, {0x55, 0x46, 0x40, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E7FC */ LightDesc g_light_game_desc_v12 = {{0.0f, 0.0f, 0.0f}, {3.0f, 4.5f, -1.0f},
    {0x73, 0x69, 0x4B, 0xFF}, {0x8C, 0x46, 0x40, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E830 */ LightDesc g_light_game_desc_v13 = {{0.0f, 250.0f, 0.0f}, {0.0f, -1.0f, 0.0f},
    {0xA0, 0xA0, 0xAC, 0xFF}, {0xC0, 0xF0, 0x90, 0xFF}, GX_DA_GENTLE, {0}, 1000.0f, 0.5f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E864 */ LightDesc g_light_game_desc_v14 = {{0.0f, 0.0f, 0.0f}, {-2.5f, -5.0f, -2.5f},
    {0x50, 0x5A, 0x50, 0xFF}, {0xBE, 0x78, 0x5A, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E898 */ LightDesc g_light_game_desc_v15 = {{0.0f, 0.0f, 0.0f}, {35.0f, -30.0f, 9.0f},
    {0x46, 0x46, 0x46, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E8CC */ LightDesc g_light_game_desc_special = {{0.0f, 0.0f, 0.0f}, {35.0f, -30.0f, 9.0f},
    {0x78, 0x78, 0x78, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E900 */ LightDesc g_light_game_desc_v16 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1E934 */ LightDesc g_light_game_desc_v19 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x3C, 0x3C, 0x3C, 0xFF}, {0x5A, 0x5A, 0x5A, 0xFF}, GX_DA_GENTLE, {0}, 1000.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* clang-format on */
/* 0x1E968 */ LightDesc* g_light_game_list_v00[3] = {&g_light_game_desc_v00, &g_light_sub_desc, NULL};
/* 0x1E974 */ LightDesc* g_light_game_list_v01[3] = {&g_light_game_desc_v01, &g_light_sub_desc, NULL};
/* 0x1E980 */ LightDesc* g_light_game_list_v02[3] = {&g_light_game_desc_v02, &g_light_sub_desc, NULL};
/* 0x1E98C */ LightDesc* g_light_game_list_v03[3] = {&g_light_game_desc_v03, &g_light_sub_desc, NULL};
/* 0x1E998 */ LightDesc* g_light_game_list_v04[3] = {&g_light_game_desc_v04, &g_light_sub_desc, NULL};
/* 0x1E9A4 */ LightDesc* g_light_game_list_v05[3] = {&g_light_game_desc_v04, &g_light_sub_desc, NULL};
/* 0x1E9B0 */ LightDesc* g_light_game_list_v06[3] = {&g_light_game_desc_v06, &g_light_sub_desc, NULL};
/* 0x1E9BC */ LightDesc* g_light_game_list_v07[3] = {&g_light_game_desc_v07, &g_light_sub_desc, NULL};
/* 0x1E9C8 */ LightDesc* g_light_game_list_v08[3] = {&g_light_game_desc_v08, &g_light_sub_desc, NULL};
/* 0x1E9D4 */ LightDesc* g_light_game_list_v09[3] = {&g_light_game_desc_v09, &g_light_sub_desc, NULL};
/* 0x1E9E0 */ LightDesc* g_light_game_list_v10[3] = {&g_light_game_desc_v10, &g_light_sub_desc, NULL};
/* 0x1E9EC */ LightDesc* g_light_game_list_v11[3] = {&g_light_game_desc_v11, &g_light_sub_desc, NULL};
/* 0x1E9F8 */ LightDesc* g_light_game_list_v12[3] = {&g_light_game_desc_v12, &g_light_sub_desc, NULL};
/* 0x1EA04 */ LightDesc* g_light_game_list_v13[3] = {&g_light_game_desc_v13, &g_light_sub_desc, NULL};
/* 0x1EA10 */ LightDesc* g_light_game_list_v14[3] = {&g_light_game_desc_v14, &g_light_sub_desc, NULL};
/* 0x1EA1C */ LightDesc* g_light_game_list_v15[3] = {&g_light_game_desc_v15, &g_light_sub_desc, NULL};
/* 0x1EA28 */ LightDesc* g_light_game_list_special[3] = {&g_light_game_desc_special, &g_light_sub_desc, NULL};
/* 0x1EA34 */ LightDesc* g_light_game_list_v16[3] = {&g_light_game_desc_v16, &g_light_sub_desc, NULL};
/* 0x1EA40 */ LightDesc* g_light_game_list_v17[3] = {&g_light_game_desc_v01, &g_light_sub_desc, NULL};
/* 0x1EA4C */ LightDesc* g_light_game_list_v18[3] = {&g_light_game_desc_v01, &g_light_sub_desc, NULL};
/* 0x1EA58 */ LightDesc* g_light_game_list_v19[3] = {&g_light_game_desc_v19, &g_light_sub_desc, NULL};
/* 0x1EA64 */ LightDesc* g_light_game_list_v20[3] = {&g_light_game_desc_v01, &g_light_sub_desc, NULL};
/* clang-format off */
/* 0x1EA70 */ LightDesc g_light_car_desc_v00 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EAA4 */ LightDesc g_light_car_desc_v01 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EAD8 */ LightDesc g_light_car_desc_v02 = {{0.0f, 0.0f, 0.0f}, {-4.0f, -6.0f, 1.0f},
    {0x73, 0x73, 0x78, 0xFF}, {0xFF, 0xEB, 0xC8, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EB0C */ LightDesc g_light_car_desc_v03 = {{0.0f, 0.0f, 0.0f}, {-4.0f, -1.0f, -1.0f},
    {0x55, 0x46, 0x37, 0xFF}, {0xFA, 0xC8, 0x64, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EB40 */ LightDesc g_light_car_desc_v04 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EB74 */ LightDesc g_light_car_desc_v05 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -5.0f, -1.0f},
    {0xE1, 0xB4, 0x96, 0xFF}, {0xFF, 0xE6, 0x64, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EBA8 */ LightDesc g_light_car_desc_v06 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x5A, 0x50, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EBDC */ LightDesc g_light_car_desc_v08 = {{0.0f, 0.0f, 0.0f}, {-22.5f, -30.8f, 31.5f},
    {0x9B, 0x87, 0x50, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EC10 */ LightDesc g_light_car_desc_v10 = {{0.0f, 0.0f, 0.0f}, {0.5f, -1.5f, 0.5f},
    {0x5F, 0x69, 0x4A, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EC44 */ LightDesc g_light_car_desc_v11 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0xF0, 0xA0, 0x50, 0xFF}, {0x87, 0x78, 0x69, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1EC78 */ LightDesc g_light_car_desc_v13 = {{0.0f, 250.0f, 0.0f}, {0.0f, -1.0f, 0.0f},
    {0xA0, 0xA0, 0xAC, 0xFF}, {0xC0, 0xF0, 0x90, 0xFF}, GX_DA_GENTLE, {0}, 1000.0f, 0.5f, GX_SP_OFF, {0}, 90.0f};
/* 0x1ECAC */ LightDesc g_light_car_desc_v14 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0xCD, 0xB4, 0xA0, 0xFF}, {0x55, 0x46, 0x40, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1ECE0 */ LightDesc g_light_car_desc_v15 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x1ED14 */ LightDesc g_light_car_desc_v16 = {{0.0f, 0.0f, 0.0f}, {-1.0f, -1.0f, -1.0f},
    {0x64, 0x64, 0x64, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* clang-format on */
/* 0x1ED48 */ LightDesc* g_light_car_list_v00[3] = {&g_light_car_desc_v00, &g_light_sub_desc, NULL};
/* 0x1ED54 */ LightDesc* g_light_car_list_v01[3] = {&g_light_car_desc_v01, &g_light_sub_desc, NULL};
/* 0x1ED60 */ LightDesc* g_light_car_list_v02[3] = {&g_light_car_desc_v02, &g_light_sub_desc, NULL};
/* 0x1ED6C */ LightDesc* g_light_car_list_v03[3] = {&g_light_car_desc_v03, &g_light_sub_desc, NULL};
/* 0x1ED78 */ LightDesc* g_light_car_list_v04[3] = {&g_light_car_desc_v04, &g_light_sub_desc, NULL};
/* 0x1ED84 */ LightDesc* g_light_car_list_v05[3] = {&g_light_car_desc_v05, &g_light_sub_desc, NULL};
/* 0x1ED90 */ LightDesc* g_light_car_list_v06[3] = {&g_light_car_desc_v06, &g_light_sub_desc, NULL};
/* 0x1ED9C */ LightDesc* g_light_car_list_v07[3] = {&g_light_car_desc_v06, &g_light_sub_desc, NULL};
/* 0x1EDA8 */ LightDesc* g_light_car_list_v08[3] = {&g_light_car_desc_v08, &g_light_sub_desc, NULL};
/* 0x1EDB4 */ LightDesc* g_light_car_list_v09[3] = {&g_light_car_desc_v08, &g_light_sub_desc, NULL};
/* 0x1EDC0 */ LightDesc* g_light_car_list_v10[3] = {&g_light_car_desc_v10, &g_light_sub_desc, NULL};
/* 0x1EDCC */ LightDesc* g_light_car_list_v11[3] = {&g_light_car_desc_v11, &g_light_sub_desc, NULL};
/* 0x1EDD8 */ LightDesc* g_light_car_list_v12[3] = {&g_light_car_desc_v11, &g_light_sub_desc, NULL};
/* 0x1EDE4 */ LightDesc* g_light_car_list_v13[3] = {&g_light_car_desc_v13, &g_light_sub_desc, NULL};
/* 0x1EDF0 */ LightDesc* g_light_car_list_v14[3] = {&g_light_car_desc_v14, &g_light_sub_desc, NULL};
/* 0x1EDFC */ LightDesc* g_light_car_list_v15[3] = {&g_light_car_desc_v15, &g_light_sub_desc, NULL};
/* 0x1EE08 */ LightDesc* g_light_car_list_v16[3] = {&g_light_car_desc_v16, &g_light_sub_desc, NULL};
/* 0x1EE14 */ LightDesc* g_light_car_list_v17[3] = {&g_light_car_desc_v01, &g_light_sub_desc, NULL};
/* 0x1EE20 */ LightDesc* g_light_car_list_v18[3] = {&g_light_car_desc_v01, &g_light_sub_desc, NULL};
/* 0x1EE2C */ LightDesc* g_light_car_list_v19[3] = {&g_light_car_desc_v01, &g_light_sub_desc, NULL};
/* 0x1EE38 */ LightDesc* g_light_car_list_v20[3] = {&g_light_car_desc_v01, &g_light_sub_desc, NULL};

/* The PowerPC cntlzw instruction: number of leading zero bits, 32 for 0. */
static inline s32 light_cntlzw(u32 x) {
    s32 n = 0;

    if (x == 0) {
        return 32;
    }
    while (!(x & 0x80000000u)) {
        x <<= 1;
        n++;
    }
    return n;
}

/* Slot number (0..7) of the highest bit of a GX light mask (inlined, line 48 of light.c). */
static inline s32 light_mask_to_slot(u32 mask) {
    s32 slot = 31 - light_cntlzw(mask);

    if (slot > 7 || slot < 0) {
        OSPanic("light.c", 48, "illegal light mask.");
    }
    return slot;
}

/* Sets the capacities of the registry (light objects, specular lights, light sets) and returns the
 * size in bytes of the work buffer they need; the caller allocates it and passes it to light_init. */
/* @orig main_rel 0x0007BA08 */
u32 light_set_limits(u16 obj_max, u16 spec_max, u16 set_max) {
    LightWork* work = &g_light_work;

    work->obj_max = obj_max;
    work->spec_max = spec_max;
    work->set_max = set_max;
    work->objs_size = obj_max * (u32)sizeof(GXLightObj);
    work->specs_size = spec_max * (u32)sizeof(Vec);
    work->sets_size = set_max * (u32)sizeof(LightSet);
    return work->objs_size + work->specs_size + work->sets_size;
}

/* Clears the work buffer `buf` (size from light_set_limits), carves it into the objs / specs / sets
 * arrays and empties the registry. */
/* @orig main_rel 0x0007BA48 */
void light_init(void* buf) {
    LightWork* work = &g_light_work;
    s32 slot;

    lcmem_fill(buf, 0, work->objs_size + work->specs_size + work->sets_size);
    work->set_count = 0;
    work->spec_count = 0;
    work->obj_count = 0;
    /* the arrays follow each other in the buffer; the stored sizes are byte counts */
    work->objs = (GXLightObj*)buf;
    work->specs = (Vec*)((u8*)buf + work->objs_size);
    work->sets = (LightSet*)((u8*)work->specs + work->specs_size);
    for (slot = 0; slot < LIGHT_SLOT_NUM; slot++) {
        work->slot_obj[slot] = LIGHT_OBJ_NONE;
    }
    work->cur_mask = 0;
}

/* Clears the work buffer `buf` and empties the registry, keeping the array pointers. Registered by
 * the scenes that call light_init as a callback (event_add) with the work buffer as argument. */
/* @orig main_rel 0x0007BAF8 */
void light_reset(void* buf) {
    LightWork* work = &g_light_work;
    s32 slot;

    lcmem_fill(buf, 0, work->objs_size + work->specs_size + work->sets_size);
    work->set_count = 0;
    work->spec_count = 0;
    work->obj_count = 0;
    for (slot = 0; slot < LIGHT_SLOT_NUM; slot++) {
        work->slot_obj[slot] = LIGHT_OBJ_NONE;
    }
    work->cur_mask = 0;
}

/* Registers a copy of a light object as the current light of the slot `mask` and loads it. */
/* @orig main_rel 0x0007BB80 */
void light_add_obj(const GXLightObj* obj, u32 mask) {
    LightWork* work = &g_light_work;
    s32 slot;

    if (work->obj_count >= work->obj_max) {
        OSPanic("light.c", 121, "light obj over.");
    }
    work->objs[work->obj_count] = *obj;
    slot = light_mask_to_slot(mask);
    work->slot_obj[slot] = work->obj_count;
    GXLoadLightObjImm(obj, (GXLightID)mask);
    work->obj_count++;
}

/* Registers a specular light direction and makes it the current one. */
/* @orig main_rel 0x0007BCCC */
void light_add_spec(const Vec* dir) {
    LightWork* work = &g_light_work;

    if (work->spec_count >= work->spec_max) {
        OSPanic("light.c", 143, "spec light over.");
    }
    work->specs[work->spec_count] = *dir;
    avdisp_set_spec_light_dir((void*)dir);
    work->spec_count++;
}

/* Creates a light set from the current light objects of the slots in `mask` and specular light
 * spec_count - 1 (the last registered one, unless light_apply_set stored a set's index in spec_count),
 * and activates `mask`. Returns the previously active light mask. */
/* @orig main_rel 0x0007BD6C */
s32 light_create_set(u32 mask) {
    LightWork* work = &g_light_work;
    LightSet* set;
    s32 old_mask;
    s32 slot;

    if (work->set_count >= work->set_max) {
        OSPanic("light.c", 165, "light mask over.");
    }
    set = &work->sets[work->set_count];
    set->mask = (u16)mask;
    set->spec = (u16)(work->spec_count - 1);
    work->cur_mask = (s32)mask;
    old_mask = avdisp_set_light_mask((s32)mask);

    slot = light_mask_to_slot(mask);
    while (slot >= 0) {
        if (work->slot_obj[slot] == LIGHT_OBJ_NONE) {
            OSPanic("light.c", 177, "no set light has used.");
        }
        mask &= ~(1u << slot);
        set->obj[slot] = work->slot_obj[slot];
        slot = 31 - light_cntlzw(mask);
    }

    work->set_count++;
    return old_mask;
}

/* Id of the light set created last. */
/* @orig main_rel 0x0007BE94 */
u16 light_get_last_set(void) { return (u16)(g_light_work.set_count - 1); }

/* Loads the GX light objects, specular light and light mask of a light set: the light object of each
 * slot that differs from the loaded one; the specular light when spec_count is not 0 and differs from the
 * set's (spec_count then holds the set's index); the light mask when it differs or a light object was
 * loaded. */
/* @orig main_rel 0x0007BEAC */
void light_apply_set(u16 set_id) {
    LightWork* work = &g_light_work;
    LightSet* set = &work->sets[set_id];
    BOOL changed = FALSE;
    u32 slot;

    for (slot = 0; slot < LIGHT_SLOT_NUM; slot++) {
        if (set->obj[slot] != work->slot_obj[slot]) {
            GXLoadLightObjImm(&work->objs[set->obj[slot]], (GXLightID)(1 << slot));
            changed = TRUE;
            work->slot_obj[slot] = set->obj[slot];
        }
    }

    /* the original compares/stores spec_count here (see LightWork.spec_count) */
    if (work->spec_count != set->spec && work->spec_count != 0) {
        avdisp_set_spec_light_dir(&work->specs[set->spec]);
        work->spec_count = set->spec;
    }

    if (work->cur_mask != set->mask || changed) {
        avdisp_set_light_mask(set->mask);
        work->cur_mask = set->mask;
    }
}
