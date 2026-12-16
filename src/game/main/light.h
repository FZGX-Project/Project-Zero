/* light.c - registry of GX light objects, specular light directions and "light sets" (which light
 * object is bound to each of the 8 GX light slots plus the active light mask), so that renderers can
 * switch the whole hardware lighting state with one call. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_LIGHT_H
#define FZGX_MAIN_LIGHT_H

#define UNIT_main_rel_light

#include "game.h"

/* Number of GX light slots (GX_LIGHT0 .. GX_LIGHT7). */
#define LIGHT_SLOT_NUM 8
/* slot_obj[] value of a slot no light object was registered for. */
#define LIGHT_OBJ_NONE 0xFFFF

/* One light set: the GX light objects bound to the slots of `mask` and the specular light. */
typedef struct LightSet {
    /* 0x00 */ u16 mask;                /* GX light mask (bit n = GX_LIGHT<n>) */
    /* 0x02 */ u16 spec;                /* index into LightWork.specs */
    /* 0x04 */ u16 obj[LIGHT_SLOT_NUM]; /* index into LightWork.objs per slot (only mask bits set) */
} LightSet;                             /* size = 0x14 */

/* State of the light registry. The buffers are carved out of one block given to light_init:
 * objs, then specs, then sets, with the capacities set by light_set_limits.
 * port: dtk splits this block in two symbols (g_light_work size 0x18, lbl_1_bss_6D7C0 size 0x28)
 * because light_get_last_set addresses set_count directly; every other access is base + offset. */
typedef struct LightWork {
    /* 0x00 */ u16 obj_max;  /* capacity of objs */
    /* 0x02 */ u16 spec_max; /* capacity of specs */
    /* 0x04 */ u16 set_max;  /* capacity of sets */
    /* 0x06 */ u8 pad_06[2];
    /* 0x08 */ u32 objs_size;  /* obj_max * sizeof(GXLightObj) */
    /* 0x0C */ u32 specs_size; /* spec_max * sizeof(Vec) */
    /* 0x10 */ u32 sets_size;  /* set_max * sizeof(LightSet) */
    /* 0x14 */ u16 obj_count;  /* light objects registered */
    /* 0x16 */ u16 spec_count; /* specular lights registered; light_apply_set also stores the
                                  index of the specular light it loaded here */
    /* 0x18 */ u16 set_count;  /* light sets created */
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ GXLightObj* objs;             /* [obj_max] */
    /* 0x20 */ Vec* specs;                   /* [spec_max] specular light directions */
    /* 0x24 */ LightSet* sets;               /* [set_max] */
    /* 0x28 */ u16 slot_obj[LIGHT_SLOT_NUM]; /* light object currently loaded in each GX slot (LIGHT_OBJ_NONE) */
    /* 0x38 */ s32 cur_mask;                 /* light mask light.c last passed to avdisp_set_light_mask
                                                (sel_static_disp.c also sets the mask, without it) */
} LightWork;                                 /* size = 0x3C (the next .bss symbol follows at +0x40) */

/* Description of one GX light as the scenes define it. A light list is a NULL-terminated array of
 * LightDesc pointers; light_load_list (spline unit) turns every entry (at most 32) into a GXLightObj
 * (position and direction transformed by matrix B, or untransformed with its `identity` argument) and
 * registers it with light_add_obj. The first entry of a list also gives the ambient colour and the
 * specular light direction (its direction negated). */
typedef struct LightDesc {
    /* 0x00 */ Vec pos;           /* position; used when dist_func or spot_func is set, otherwise the
                                     light is directional and its position is derived from dir */
    /* 0x0C */ Vec dir;           /* direction (GXInitLightDir; negated: the specular direction of a first
                                     light) */
    /* 0x18 */ GXColor amb_color; /* ambient colour (first light of a list only) */
    /* 0x1C */ GXColor color;     /* light colour (GXInitLightColor) */
    /* 0x20 */ s8 dist_func;      /* GXDistAttnFn (GXInitLightDistAttn) */
    /* 0x21 */ u8 pad_21[3];
    /* 0x24 */ f32 ref_dist;   /* GXInitLightDistAttn reference distance */
    /* 0x28 */ f32 ref_bright; /* GXInitLightDistAttn reference brightness */
    /* 0x2C */ s8 spot_func;   /* GXSpotFn (GXInitLightSpot) */
    /* 0x2D */ u8 pad_2D[3];
    /* 0x30 */ f32 cutoff; /* GXInitLightSpot cutoff angle (degrees) */
} LightDesc;               /* size = 0x34 */

extern LightWork g_light_work;

/* Light descriptors and light lists (light.c .data, see there). vNN = light index of a course
 * (g_course_venue[course]); game lists are the GameCalcLight table entries (g_bg_game_light_lists),
 * car lists the CarCalcLight table entries (g_bg_car_light_lists). */
extern LightDesc g_light_game_desc_v00;
extern LightDesc g_light_sub_desc;
extern LightDesc g_light_menu_desc;
extern LightDesc g_light_game_desc_v01;
extern LightDesc g_light_game_desc_v02;
extern LightDesc g_light_game_desc_v03;
extern LightDesc g_light_game_desc_v04;
extern LightDesc g_light_game_desc_v06;
extern LightDesc g_light_game_desc_v07;
extern LightDesc g_light_game_desc_v08;
extern LightDesc g_light_game_desc_v09;
extern LightDesc g_light_game_desc_v10;
extern LightDesc g_light_game_desc_v11;
extern LightDesc g_light_game_desc_v12;
extern LightDesc g_light_game_desc_v13;
extern LightDesc g_light_game_desc_v14;
extern LightDesc g_light_game_desc_v15;
extern LightDesc g_light_game_desc_special;
extern LightDesc g_light_game_desc_v16;
extern LightDesc g_light_game_desc_v19;
extern LightDesc* g_light_game_list_v00[3];
extern LightDesc* g_light_game_list_v01[3];
extern LightDesc* g_light_game_list_v02[3];
extern LightDesc* g_light_game_list_v03[3];
extern LightDesc* g_light_game_list_v04[3];
extern LightDesc* g_light_game_list_v05[3];
extern LightDesc* g_light_game_list_v06[3];
extern LightDesc* g_light_game_list_v07[3];
extern LightDesc* g_light_game_list_v08[3];
extern LightDesc* g_light_game_list_v09[3];
extern LightDesc* g_light_game_list_v10[3];
extern LightDesc* g_light_game_list_v11[3];
extern LightDesc* g_light_game_list_v12[3];
extern LightDesc* g_light_game_list_v13[3];
extern LightDesc* g_light_game_list_v14[3];
extern LightDesc* g_light_game_list_v15[3];
extern LightDesc* g_light_game_list_special[3];
extern LightDesc* g_light_game_list_v16[3];
extern LightDesc* g_light_game_list_v17[3];
extern LightDesc* g_light_game_list_v18[3];
extern LightDesc* g_light_game_list_v19[3];
extern LightDesc* g_light_game_list_v20[3];
extern LightDesc g_light_car_desc_v00;
extern LightDesc g_light_car_desc_v01;
extern LightDesc g_light_car_desc_v02;
extern LightDesc g_light_car_desc_v03;
extern LightDesc g_light_car_desc_v04;
extern LightDesc g_light_car_desc_v05;
extern LightDesc g_light_car_desc_v06;
extern LightDesc g_light_car_desc_v08;
extern LightDesc g_light_car_desc_v10;
extern LightDesc g_light_car_desc_v11;
extern LightDesc g_light_car_desc_v13;
extern LightDesc g_light_car_desc_v14;
extern LightDesc g_light_car_desc_v15;
extern LightDesc g_light_car_desc_v16;
extern LightDesc* g_light_car_list_v00[3];
extern LightDesc* g_light_car_list_v01[3];
extern LightDesc* g_light_car_list_v02[3];
extern LightDesc* g_light_car_list_v03[3];
extern LightDesc* g_light_car_list_v04[3];
extern LightDesc* g_light_car_list_v05[3];
extern LightDesc* g_light_car_list_v06[3];
extern LightDesc* g_light_car_list_v07[3];
extern LightDesc* g_light_car_list_v08[3];
extern LightDesc* g_light_car_list_v09[3];
extern LightDesc* g_light_car_list_v10[3];
extern LightDesc* g_light_car_list_v11[3];
extern LightDesc* g_light_car_list_v12[3];
extern LightDesc* g_light_car_list_v13[3];
extern LightDesc* g_light_car_list_v14[3];
extern LightDesc* g_light_car_list_v15[3];
extern LightDesc* g_light_car_list_v16[3];
extern LightDesc* g_light_car_list_v17[3];
extern LightDesc* g_light_car_list_v18[3];
extern LightDesc* g_light_car_list_v19[3];
extern LightDesc* g_light_car_list_v20[3];

u32 light_set_limits(u16 obj_max, u16 spec_max, u16 set_max);
void light_init(void* buf);
void light_reset(void* buf);
void light_add_obj(const GXLightObj* obj, u32 mask);
void light_add_spec(const Vec* dir);
s32 light_create_set(u32 mask);
u16 light_get_last_set(void);
void light_apply_set(u16 set_id);

#endif
