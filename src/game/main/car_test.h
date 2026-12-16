/* car_test.h - main.rel "car_test.c": the machine viewer debug mode (CAR TEST: select a machine and model
 * slot, toggle its parts, show its textures, move the light, change the specular / background colours;
 * nothing calls it in the retail game), the fog of the current screen (screen_fog_*) and the drawing of
 * the emblem models of a machine (car_emblem_draw_*, bg_cas.c). */
/* Subsystem document: docs/game/race.md */
#ifndef FZGX_MAIN_CAR_TEST_H
#define FZGX_MAIN_CAR_TEST_H

#include "game.h"

#define UNIT_main_rel_car_test

struct SelMachineModel;

/* ---- the fog of the screens ---- */

/* The fog of one screen. screen_fog_reset / screen_fog_set copy the entry of the current screen into the
 * fog that is applied (s_fog, .bss 0x6D7F4, then objput 0x5634C); bg_lig.c (background 6, Lightning)
 * replaces it with a dark fog while a lightning flash lights the sky and restores it afterwards.
 * screen_effect.c (stage_update) blends each screen's fog over 32 frames towards the fog of the course or,
 * inside course boxes with flag 0x4000, the fog of the background (stage_init_fog). */
typedef struct ScreenFog {
    /* 0x00 */ s8 type; /* GXFogType; bg_lig.c keeps -1 in its saved copy while nothing is saved */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ f32 start_z;
    /* 0x08 */ f32 end_z;
    /* 0x0C */ u8 r, g, b;                     /* colour */
    /* 0x0F */ s8 enable;                      /* non-zero (or blend_frames below 32): fog on */
    /* 0x10 */ s32 blend_frames;               /* frames of the blend towards `target` done (32: finished) */
    /* 0x14 */ const struct ScreenFog* target; /* the fog this one is blended towards (screen_effect.c) */
} ScreenFog;                                   /* size = 0x18 (console) */

/* Screens with a fog (g_screen_fog). */
#define SCREEN_FOG_NUM 4

/* g_screen_fog: the fog of every screen. dtk's object is 0x138 bytes: the four screen
 * entries, then screen_effect.c's own fogs (see stage_update). It lies between screen_effect.c's .bss
 * objects 0x6D600 and 0x6D758 (screen_effect.c addresses it from 0x6D600), so it belongs to screen_effect.c,
 * not to car_test.c (which only reads it); screen_effect.c defines it. */
extern ScreenFog g_screen_fog[SCREEN_FOG_NUM];

/* Applies the fog of screen 0 (no course: the fog off) and lets screen_fog_set follow the screens again
 * (screen_effect.c). */
void screen_fog_reset(void);
/* Takes the fog of the current camera view into the applied fog and switches it on or off (objput and GX;
 * the game.c event "fog main", the winning and interview modules). */
void screen_fog_set(void);
/* Switches the fog of the model renderer off (the game.c event "fog off", the winning module). */
void screen_fog_off(void);
/* Programs the applied fog into GX (gxutil). */
void screen_fog_apply_gx(void);

/* ---- emblems ---- */

/* car_emblem_draw_part flags */
#define CAR_EMBLEM_DRAW_POSE                                                             \
    0x80000000u /* move the emblem to its part and pose it like the part (Fire Stingray: \
                   turned by Car.angular_momentum_y; Rainbow Phoenix: the wings open) */
#define CAR_EMBLEM_DRAW_OFFSET                                                      \
    0x40000000u /* move the emblem to its part (parts machines: the position of the \
                   cockpit / booster on the body) */

/* Draws the body emblem of a machine (its emblem set of the model slot SelMachineModel.model_slot; the Fire Stingray's
 * is model 1), scaled a little towards the viewer so it lies on the body. `alpha` is not used. */
void car_emblem_draw_body(struct SelMachineModel* model, f32 alpha);
/* Draws the emblem of part `part` (1..) of a machine (parts machines, Fire Stingray, Rainbow Phoenix; other
 * machines draw nothing), see CAR_EMBLEM_DRAW_*. */
void car_emblem_draw_part(struct SelMachineModel* model, s16 part, u32 flags);
/* car_emblem_draw_part with CAR_EMBLEM_DRAW_POSE / CAR_EMBLEM_DRAW_OFFSET / none; `alpha` is not used. */
void car_emblem_draw_part_posed(struct SelMachineModel* model, s16 part, f32 alpha);
void car_emblem_draw_part_offset(struct SelMachineModel* model, s16 part, f32 alpha);
void car_emblem_draw_part_in_place(struct SelMachineModel* model, s16 part, f32 alpha);

/* ---- the CAR TEST debug mode ---- */

/* CarTestWork.mode (the screens; s_car_test_mode_names) */
#define CAR_TEST_MODE_TOP 0    /* "CAR_TESTTOP": menu of the other modes */
#define CAR_TEST_MODE_SELECT 1 /* "CAR_SELECT": machine, part, model slot, part toggles, textures */
#define CAR_TEST_MODE_CHECK 2  /* "CAR_CHECK": the machine with the light; specular colour on pad 2 */
#define CAR_TEST_MODE_LIGHT 3  /* "LIGHT_CHG": specular colour */
#define CAR_TEST_MODE_BGCOL 4  /* "BGCOL_CHG": background colour */
#define CAR_TEST_MODE_ALL 5    /* "ALL_DISP": every machine in a grid, turning */
#define CAR_TEST_MODE_NUM 6

/* CarTestWork.flags */
#define CAR_TEST_FLAG_NO_TEX 0x80000000u  /* draw the machines without textures (pad 2 Z) */
#define CAR_TEST_FLAG_NO_HEAP 0x40000000u /* the machines did not fit into the heap: only a message is shown */

/* Model slots of a machine the viewer steps through (SelMachineModel.gmas, CARLOD_HI..CARLOD_CRASH). */
#define CAR_TEST_SLOT_NUM 5
/* Lights of the viewer (only the first is used). */
#define CAR_TEST_LIGHT_NUM 2

/* A light of the viewer: a direction given by two angles, at a distance from the machine. */
typedef struct CarTestLight {
    /* 0x0 */ GXColor* color; /* its colour (allocated, 4 bytes): the specular colour scale too */
    /* 0x4 */ f32 dist;       /* 0.01 .. 17.32 */
    /* 0x8 */ s16 rot_y;      /* turned around y, then */
    /* 0xA */ s16 rot_z;      /* around z */
} CarTestLight;               /* size = 0xC (console) */

/* The state of the viewer (s_car_test, allocated by car_test_init). */
typedef struct CarTestWork {
    /* 0x00 */ struct SelMachineModel* models; /* the SEL_MACHINE_NUM machine models */
    /* 0x04 */ s8 menu_cursor;                 /* CAR_TEST_MODE_TOP: the mode chosen (1..4) */
    /* 0x05 */ s8 sub_cursor;                  /* the colour component changed (0..2, background 0..3) */
    /* 0x06 */ s8 mode;                        /* CAR_TEST_MODE_* */
    /* 0x07 */ s8 machine;                     /* the machine shown (0..SEL_MACHINE_NUM - 1) */
    /* 0x08 */ s8 part; /* the part (model) shown; the number of models of the slot: all of them */
    /* 0x09 */ u8 pad_09[3];
    /* 0x0C */ u32* part_masks;           /* per machine: bit n set: part n is drawn */
    /* 0x10 */ const char** mode_names;   /* s_car_test_mode_names */
    /* 0x14 */ const char** mode_help;    /* s_car_test_mode_help */
    /* 0x18 */ GXColor* bg_color;         /* the background colour (allocated, 4 bytes) */
    /* 0x1C */ CarTestLight* lights;      /* CAR_TEST_LIGHT_NUM (allocated) */
    /* 0x20 */ u32 flags;                 /* CAR_TEST_FLAG_* */
    /* 0x24 */ s8 slot;                   /* the model slot shown (0..CAR_TEST_SLOT_NUM - 1) */
    /* 0x25 */ s8 tex[CAR_TEST_SLOT_NUM]; /* per model slot: the texture shown with pad 2 Y */
    /* 0x2A */ u8 pad_2A[2];
} CarTestWork; /* size = 0x2C (console) */

void car_test_init(struct SelMachineModel* models, s8 heap_ok);
void car_test_create_cars(struct SelMachineModel* models);
void car_test_init_lights(CarTestLight* lights);
void car_test_draw_machine(struct SelMachineModel* model);
void car_test_print(CarTestWork* work);
void car_test_check_machine(struct SelMachineModel* model);
void car_test_input(CarTestWork* work);
void car_test_update_light(void);
void car_test_free(CarTestWork* work);

#endif
