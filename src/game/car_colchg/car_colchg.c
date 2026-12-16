/* car_colchg.c - the car colour change module (fze.car_colchg.rel, mode MD_CARCOLCHG; source file "car_colchg.c",
 * the file name of its allocations), a debug tool: choose a machine, one of its colour patches (g_car_color_patches,
 * car.h) and change the patch's R, G, B values while two views show the machine turning (seen from above and from
 * below). Entry points car_colchg_prolog / car_colchg_epilog, the driver hooks and the submodes' scene table
 * (s_colchg_scenes, ColchgScene); the editing state is ColchgState. See car_colchg.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "car_colchg/car_colchg.h"
#include "dol/avdisp_mat.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/light.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Event lists of the module (event_init), the screen fades (frames) and the level of the display events. */
#define COLCHG_TASK_NUM 0x80
#define COLCHG_FADE_FRAMES 15
#define COLCHG_DISP_LEVEL 8

/* The two machine views (rendered into 512x512 textures, drawn as sprites on the top and bottom half). */
#define COLCHG_VIEW_NUM 2
#define COLCHG_VIEW_SIZE 512

/* The colour components CHGCOL changes (ColchgState.component): R, G, B of a 0xRRGGBBxx colour. */
#define COLCHG_COMPONENT_NUM 3
#define COLCHG_COMPONENT_MAX 255

/* Width the machine name is scaled to (colchg_selcar_disp). */
#define COLCHG_NAME_WIDTH 250.0f

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0: the language of the machine names colchg_selcar_disp shows (car_get_display_name). */
static s16 s_colchg_name_language = CAR_LANGUAGE_JAPANESE;

/* .data 0x4 (the strings "LightMain" and "light_calc" follow in the same block) */
static const char s_colchg_file_name[] = "car_colchg.c";

/* .data 0x1B8: the submodes SMD_CARCOLCHG_TOP .. SMD_CARCOLCHG_BOTTOM (colchg_scene_start). The SELMATE entry is
 * named "SMD_CARCOLCHG_SELTEX" in the original. */
#define COLCHG_SCENE_NUM (SMD_CARCOLCHG_BOTTOM - SMD_CARCOLCHG_TOP + 1)
static const ColchgScene s_colchg_scenes[COLCHG_SCENE_NUM] = {
    {"SMD_CARCOLCHG_TOP", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_CARCOLCHG_MENU", colchg_menu_init, colchg_menu_update, colchg_menu_exit},
    {"SMD_CARCOLCHG_SELCAR", colchg_selcar_init, colchg_selcar_update, colchg_selcar_exit},
    {"SMD_CARCOLCHG_LOAD", colchg_load_init, colchg_load_update, colchg_load_exit},
    {"SMD_CARCOLCHG_SAVE", colchg_save_init, colchg_save_update, colchg_save_exit},
    {"SMD_CARCOLCHG_SELTEX", colchg_selmate_init, colchg_selmate_update, colchg_selmate_exit},
    {"SMD_CARCOLCHG_CHGCOL", colchg_chgcol_init, colchg_chgcol_update, colchg_chgcol_exit},
    {"SMD_CARCOLCHG_EZSEL", colchg_ezsel_init, colchg_ezsel_update, colchg_ezsel_exit},
    {"SMD_CARCOLCHG_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
};

/* ---------------------------------------------------------------------------------------------- */
/* .bss (zero-initialised)                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* .bss 0x0: the light registry's buffer (light_init; "LightMain" event). */
static void* s_colchg_light_work;
/* .bss 0x4: the display models of all machines (SEL_MACHINE_NUM; loaded by colchg_load_models). */
static SelMachineModel* s_colchg_models;
/* .bss 0x8: the editing state. */
static ColchgState* s_colchg_state;
/* .bss 0xC / 0x10: the two event lists of the module. */
static EventList* s_colchg_tasks;
static EventList* s_colchg_tasks2;
/* .bss 0x14: the two machine views. */
static CarView s_colchg_views[COLCHG_VIEW_NUM];
/* .bss 0xDC: the display event of the current submode (event_add). */
static s16 s_colchg_disp_event;
/* .bss 0xE0: the colour of the chosen patch while SELMATE blinks it. */
static u32 s_colchg_saved_color;

/* ---------------------------------------------------------------------------------------------- */
/* Functions                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the state, the machine models (not loaded yet), the lights, the event lists and the camera, the
 * two views; the first submode is the menu. */
/* @orig car_colchg 0x00000000 */
void car_colchg_prolog(void) {
    s16 i;

    s_colchg_state = alloc_calloc(g_main_heap, sizeof(ColchgState), s_colchg_file_name, 147);
    /* port: the console allocates 0xAE40 bytes (SEL_MACHINE_NUM models of 0x440 bytes). */
    s_colchg_models =
        alloc_calloc(g_main_heap, (u32)(sizeof(SelMachineModel) * SEL_MACHINE_NUM), s_colchg_file_name, 148);
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        s_colchg_models[i].archive = -1;
    }
    s_colchg_light_work = alloc_malloc(g_main_heap, light_set_limits(32, 32, 64), s_colchg_file_name, 150);
    light_init(s_colchg_light_work);
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_colchg_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(COLCHG_TASK_NUM), s_colchg_file_name, 151);
    event_init(s_colchg_tasks, COLCHG_TASK_NUM);
    s_colchg_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(COLCHG_TASK_NUM), s_colchg_file_name, 152);
    event_init(s_colchg_tasks2, COLCHG_TASK_NUM);
    camera_create(s_colchg_tasks, s_colchg_tasks2);
    g_submode_timer = 0;
    g_submode_cursor = SMD_CARCOLCHG_MENU;
    g_game_next_submode = SMD_CARCOLCHG_MENU;
    screen2d_set_fade_alpha(0.0f);
    avdisp_set_ambient(0.25f, 0.25f, 0.25f);
    event_set_list(s_colchg_tasks2);
    event_add("LightMain", light_reset, s_colchg_light_work, 2);
    event_add("light_calc", colchg_light_calc, NULL, 3);
    for (i = 0; i < COLCHG_VIEW_NUM; i++) {
        car_view_init(&s_colchg_views[i], COLCHG_VIEW_SIZE, COLCHG_VIEW_SIZE);
        car_view_alloc_tex(&s_colchg_views[i]);
    }
    g_driver_module_frame = colchg_frame;
    g_driver_module_tasks = colchg_run_tasks;
    g_driver_scene_start = colchg_scene_start;
}

/* Driver hook, every frame: START goes to the save submode. */
/* @orig car_colchg 0x00000298 */
void colchg_frame(void) {
    if (fade_is_active() == 0 && (g_pad_buttons_all.pressed & PAD_BUTTON_START)) {
        g_game_next_submode = SMD_CARCOLCHG_SAVE;
    }
}

/* Driver hook: runs the two event lists. */
/* @orig car_colchg 0x000002E0 */
void colchg_run_tasks(void) {
    event_set_list(s_colchg_tasks);
    event_run();
    debug_set_event_flag();
    event_set_list(s_colchg_tasks2);
    event_run();
}

/* Module end. As on the console, the models array and the two event lists are not given back (the
 * machine models are freed). */
/* @orig car_colchg 0x00000328 */
void car_colchg_epilog(void) {
    s16 i;

    car_models_free_all(s_colchg_models);
    for (i = 0; i < COLCHG_VIEW_NUM; i++) {
        car_view_free_tex(&s_colchg_views[i]);
    }
    event_set_list(s_colchg_tasks);
    event_kill_all();
    event_set_list(s_colchg_tasks2);
    event_kill_all();
    alloc_free(g_main_heap, s_colchg_light_work, s_colchg_file_name, 218);
    camera_destroy();
    alloc_free(g_main_heap, s_colchg_state, s_colchg_file_name, 220);
}

/* SMD_CARCOLCHG_MENU start. */
/* @orig car_colchg 0x000003F0 */
void colchg_menu_init(void) {
    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event = (s16)event_add("colchg_menu_disp", colchg_menu_disp, NULL, COLCHG_DISP_LEVEL);
    fade_start(1, COLCHG_FADE_FRAMES, s_colchg_tasks2);
}

/* The menu (cursor g_submode_cursor: the submode of the entry; the only entry is the machine select): up / down
 * move the cursor, A opens the entry, B goes to the save submode. */
/* @orig car_colchg 0x00000454 */
void colchg_menu_update(void) {
    s32 entry;
    s8 dir;

    if (fade_is_active() != 0) {
        return;
    }
    dir = 0;
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_UP) || (g_pad_buttons_all.stick_repeat & PAD_STICK_UP)) {
        dir = -1;
    }
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) || (g_pad_buttons_all.stick_repeat & PAD_STICK_DOWN)) {
        dir++;
    }
    entry = g_submode_cursor + dir;
    g_submode_cursor = (u8)(entry > SMD_CARCOLCHG_SELCAR   ? SMD_CARCOLCHG_SELCAR
                             : entry < SMD_CARCOLCHG_SELCAR ? SMD_CARCOLCHG_SELCAR
                                                            : entry);
    if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
        g_game_next_submode = g_submode_cursor;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_B) {
        g_game_next_submode = SMD_CARCOLCHG_SAVE;
    }
}

/* SMD_CARCOLCHG_MENU end. */
/* @orig car_colchg 0x00000534 */
void colchg_menu_exit(void) {
    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
}

/* SMD_CARCOLCHG_SELCAR start: loads all machine models. */
/* @orig car_colchg 0x00000570 */
void colchg_selcar_init(void) {
    colchg_load_models();
    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event = (s16)event_add("colchg_selcar_disp", colchg_selcar_disp, s_colchg_models, COLCHG_DISP_LEVEL);
    fade_start(1, COLCHG_FADE_FRAMES, s_colchg_tasks2);
}

/* The machine select: left / right change the machine (wrapping around), A chooses it if it has colour patches,
 * B goes back to the menu. */
/* @orig car_colchg 0x000005D8 */
void colchg_selcar_update(void) {
    CarColorPatch* patches;
    s32 machine;
    s8 dir;

    if (fade_is_active() != 0) {
        return;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_B) {
        g_game_next_submode = SMD_CARCOLCHG_MENU;
    }
    dir = 0;
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_LEFT)) {
        dir = -1;
    }
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_RIGHT)) {
        dir++;
    }
    if (dir != 0) {
        machine = s_colchg_state->machine + dir;
        s_colchg_state->machine = (s16)(machine > SEL_MACHINE_NUM - 1 ? 0
                                        : machine < 0                 ? SEL_MACHINE_NUM - 1
                                                                      : machine);
    }
    patches = g_car_color_patches[0][s_colchg_state->machine];
    if ((g_pad_buttons_all.pressed & PAD_BUTTON_A) && patches[0].mat_id != -1) {
        g_game_next_submode = SMD_CARCOLCHG_SELMATE;
    }
}

/* SMD_CARCOLCHG_SELCAR end. */
/* @orig car_colchg 0x000006F0 */
void colchg_selcar_exit(void) {
    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
}

/* SMD_CARCOLCHG_SELMATE start: the chosen patch's material and colour (given back when the patch changes or the
 * submode ends). */
/* @orig car_colchg 0x0000072C */
void colchg_selmate_init(void) {
    CarColorPatch* patches = g_car_color_patches[0][s_colchg_state->machine];

    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event =
        (s16)event_add("colchg_selmate_disp", colchg_selmate_disp, s_colchg_models, COLCHG_DISP_LEVEL);
    fade_start(1, COLCHG_FADE_FRAMES, s_colchg_tasks2);
    s_colchg_state->mat_id = patches[s_colchg_state->patch].mat_id;
    s_colchg_saved_color = patches[s_colchg_state->patch].color;
}

/* The patch select: left / right choose the patch (wrapping around), A changes its colour, B goes back to the
 * machine select. The chosen patch blinks black / white (its colour is kept in s_colchg_saved_color). */
/* @orig car_colchg 0x000007DC */
void colchg_selmate_update(void) {
    CarColorPatch* patches = g_car_color_patches[0][s_colchg_state->machine];
    CarColorPatch* patch;
    s32 index;
    s32 last;
    s16 count;
    s8 dir;

    if (fade_is_active() != 0) {
        return;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
        g_game_next_submode = SMD_CARCOLCHG_CHGCOL;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_B) {
        g_game_next_submode = SMD_CARCOLCHG_SELCAR;
    }
    dir = 0;
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_LEFT)) {
        dir = -1;
    }
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_RIGHT)) {
        dir++;
    }
    if (dir != 0) {
        count = 0;
        for (patch = g_car_color_patches[0][s_colchg_state->machine]; patch->mat_id != -1; patch++) {
            count++;
        }
        patches[s_colchg_state->patch].color = s_colchg_saved_color;
        last = count - 1;
        index = s_colchg_state->patch + dir;
        s_colchg_state->patch = (s16)(index > last ? 0 : index < 0 ? last : index);
        if (patches[s_colchg_state->patch].mat_id == -1) {
            index = s_colchg_state->patch - dir;
            s_colchg_state->patch = (s16)(index > last ? 0 : index < 0 ? last : index);
        }
        s_colchg_state->mat_id = patches[s_colchg_state->patch].mat_id;
        s_colchg_saved_color = patches[s_colchg_state->patch].color;
    }
    if (g_frame_counter & 1) {
        patches[s_colchg_state->patch].color = 0;
    } else {
        patches[s_colchg_state->patch].color = 0xFFFFFFFFu;
    }
}

/* SMD_CARCOLCHG_SELMATE end: the patch gets its colour back. */
/* @orig car_colchg 0x00000A18 */
void colchg_selmate_exit(void) {
    CarColorPatch* patches = g_car_color_patches[0][s_colchg_state->machine];

    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
    patches[s_colchg_state->patch].color = s_colchg_saved_color;
}

/* SMD_CARCOLCHG_CHGCOL start. */
/* @orig car_colchg 0x00000A8C */
void colchg_chgcol_init(void) {
    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event = (s16)event_add("colchg_chgcol_disp", colchg_chgcol_disp, s_colchg_models, COLCHG_DISP_LEVEL);
    fade_start(1, COLCHG_FADE_FRAMES, s_colchg_tasks2);
}

/* The colour change: up / down choose the component (R, G, B, wrapping around), left / right change it by 1
 * (0..255, wrapping around), B goes back to the patch select; the values are printed on the debug text screen. */
/* @orig car_colchg 0x00000AF0 */
void colchg_chgcol_update(void) {
    const char* labels[COLCHG_COMPONENT_NUM] = {"R", "G", "B"};
    CarColorPatch* patches;
    s16 rgb[COLCHG_COMPONENT_NUM];
    u32 color;
    u32 shift;
    s32 value;
    s8 dir;
    s8 i;

    if (fade_is_active() != 0) {
        return;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_B) {
        g_game_next_submode = SMD_CARCOLCHG_SELMATE;
    }
    dir = 0;
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_UP) || (g_pad_buttons_all.stick_repeat & PAD_STICK_UP)) {
        dir = -1;
    }
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) || (g_pad_buttons_all.stick_repeat & PAD_STICK_DOWN)) {
        dir++;
    }
    patches = g_car_color_patches[0][s_colchg_state->machine];
    if (dir != 0) {
        value = s_colchg_state->component + dir;
        s_colchg_state->component = (s16)(value > COLCHG_COMPONENT_NUM - 1 ? 0
                                          : value < 0                      ? COLCHG_COMPONENT_NUM - 1
                                                                           : value);
    }
    color = patches[s_colchg_state->patch].color;
    rgb[0] = (s16)(color >> 24);
    rgb[1] = (s16)((color >> 16) & 0xFF);
    rgb[2] = (s16)((color >> 8) & 0xFF);
    dir = 0;
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_LEFT)) {
        dir = -1;
    }
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_RIGHT)) {
        dir++;
    }
    if (dir != 0) {
        value = rgb[s_colchg_state->component] + dir;
        rgb[s_colchg_state->component] = (s16)(value > COLCHG_COMPONENT_MAX ? 0
                                               : value < 0                  ? COLCHG_COMPONENT_MAX
                                                                            : value);
    }
    /* the component's byte of the 0xRRGGBBxx colour */
    shift = (u32)(3 - s_colchg_state->component) * 8;
    patches[s_colchg_state->patch].color &= ~(0xFFu << shift);
    patches[s_colchg_state->patch].color |= (u32)rgb[s_colchg_state->component] << shift;
    print_locate(2, 20);
    for (i = 0; i < COLCHG_COMPONENT_NUM; i++) {
        print_printf("%s%s:%d\n", (i == s_colchg_state->component) ? ">" : " ", labels[i], rgb[i]);
    }
}

/* SMD_CARCOLCHG_CHGCOL end. */
/* @orig car_colchg 0x00000DC0 */
void colchg_chgcol_exit(void) {
    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
}

/* SMD_CARCOLCHG_EZSEL start (no fade). */
/* @orig car_colchg 0x00000DFC */
void colchg_ezsel_init(void) {
    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event = (s16)event_add("colchg_ezsel_disp", colchg_ezsel_disp, NULL, COLCHG_DISP_LEVEL);
}

/* The text-only machine select: left / right change the machine (wrapping around), A goes to the patch select,
 * B back to the menu. */
/* @orig car_colchg 0x00000E4C */
void colchg_ezsel_update(void) {
    s32 machine;
    s8 dir;

    if (fade_is_active() != 0) {
        return;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_B) {
        g_game_next_submode = SMD_CARCOLCHG_MENU;
    }
    dir = 0;
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_LEFT)) {
        dir = -1;
    }
    if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_RIGHT)) {
        dir++;
    }
    if (dir != 0) {
        machine = s_colchg_state->machine + dir;
        s_colchg_state->machine = (s16)(machine > SEL_MACHINE_NUM - 1 ? 0
                                        : machine < 0                 ? SEL_MACHINE_NUM - 1
                                                                      : machine);
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
        g_game_next_submode = SMD_CARCOLCHG_SELMATE;
    }
}

/* SMD_CARCOLCHG_EZSEL end. */
/* @orig car_colchg 0x00000F38 */
void colchg_ezsel_exit(void) {
    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
}

/* SMD_CARCOLCHG_SAVE start: nothing is saved ("Save?" is shown); the game goes back to the title screen. */
/* @orig car_colchg 0x00000F74 */
void colchg_save_init(void) {
    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event = (s16)event_add("colchg_save_disp", colchg_save_disp, NULL, COLCHG_DISP_LEVEL);
    g_game_next_mode = MD_TITLE;
}

/* The save submode: B goes back to the title screen as well. */
/* @orig car_colchg 0x00000FD0 */
void colchg_save_update(void) {
    if (fade_is_active() == 0 && (g_pad_buttons_all.pressed & PAD_BUTTON_B)) {
        g_game_next_mode = MD_TITLE;
    }
}

/* SMD_CARCOLCHG_SAVE end. */
/* @orig car_colchg 0x00001018 */
void colchg_save_exit(void) {
    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
}

/* SMD_CARCOLCHG_LOAD start: loads all machine models; nothing else is loaded ("Select Load Data" is shown). */
/* @orig car_colchg 0x00001054 */
void colchg_load_init(void) {
    colchg_load_models();
    event_set_list(s_colchg_tasks2);
    s_colchg_disp_event = (s16)event_add("colchg_load_disp", colchg_load_disp, NULL, COLCHG_DISP_LEVEL);
    fade_start(1, COLCHG_FADE_FRAMES, s_colchg_tasks2);
}

/* The load submode: goes on to the machine select once the fade is over (B: the menu, A: the patch select). */
/* @orig car_colchg 0x000010BC */
void colchg_load_update(void) {
    if (fade_is_active() != 0) {
        return;
    }
    g_game_next_submode = SMD_CARCOLCHG_SELCAR;
    if (g_pad_buttons_all.pressed & PAD_BUTTON_B) {
        g_game_next_submode = SMD_CARCOLCHG_MENU;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
        g_game_next_submode = SMD_CARCOLCHG_SELMATE;
    }
}

/* SMD_CARCOLCHG_LOAD end. */
/* @orig car_colchg 0x00001124 */
void colchg_load_exit(void) {
    event_set_list(s_colchg_tasks2);
    event_kill(s_colchg_disp_event);
}

/* Display event of the menu: "[ MENU ]" and its entries (the cursor entry marked with "*"). */
/* @orig car_colchg 0x00001160 */
void colchg_menu_disp(void* arg) {
    s8 entry;

    (void)arg;
    font_print_set_pos(160.0f, 50.0f);
    font_printf("[ \x83\x81\x83j\x83\x85\x81[ ]\n\n"); /* "[ メニュー ]" */
    for (entry = SMD_CARCOLCHG_MENU; entry < SMD_CARCOLCHG_BOTTOM; entry++) {
        switch (entry) {
            case SMD_CARCOLCHG_SELCAR:
                /* "%sマシンセレクト" (machine select) */
                font_printf("%s\x83}\x83V\x83\x93\x83Z\x83\x8C\x83N\x83g\n", (g_submode_cursor == entry) ? "*" : " ");
                break;
        }
    }
}

/* View 0 (top half of the screen): the machine at 10 units, turned around and tilted by -45 degrees, turning
 * once every 360 frames. */
/* @orig car_colchg 0x0000120C */
s32 colchg_draw_view_top(void* arg) {
    SelMachineModel* model = arg;
    s16 slot = s_colchg_state->slot;

    mathutil_mtxA_from_translate_xyz(0.0f, 0.0f, -10.0f);
    mathutil_mtxA_rotate_y(-0x8000);
    mathutil_mtxA_rotate_x(-0x2000);
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360)));
    mathutil_mtxA_scale_s(2.0f);
    gxutil_load_mtxa();
    car_model_draw(model, (s8)slot, model, 0, (u8)model->color, 1.0f);
    return 0;
}

/* View 1 (bottom half): as view 0, tilted by +45 degrees. */
/* @orig car_colchg 0x00001310 */
s32 colchg_draw_view_bottom(void* arg) {
    SelMachineModel* model = arg;
    s16 slot = s_colchg_state->slot;

    mathutil_mtxA_from_translate_xyz(0.0f, 0.0f, -10.0f);
    mathutil_mtxA_rotate_y(-0x8000);
    mathutil_mtxA_rotate_x(0x2000);
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360)));
    mathutil_mtxA_scale_s(2.0f);
    gxutil_load_mtxa();
    car_model_draw(model, (s8)slot, model, 0, (u8)model->color, 1.0f);
    return 0;
}

/* Display event of the machine select (argument: the machine models): the machine's name (Japanese, scaled to
 * COLCHG_NAME_WIDTH) and number, with A held a notice when the machine has no colour patches, and the two
 * views of the machine. */
/* @orig car_colchg 0x00001410 */
void colchg_selcar_disp(void* arg) {
    SelMachineModel* models = arg;
    FontSprite sprite;
    CarColorPatch* patches;
    char name[0x20];
    char text[0x20];
    char longest[0x20];
    char format[0x20];
    s32 max_len;
    s32 len;
    s16 machine;
    s16 i;

    machine = s_colchg_state->machine;
    patches = g_car_color_patches[0][machine];
    font_print_set_pos(160.0f, 50.0f);
    font_printf("[ \x83}\x83V\x83\x93\x83Z\x83\x8C\x83N\x83g ]\n\n"); /* "[ マシンセレクト ]" */
    max_len = 0;
    car_get_display_name(s_colchg_state->machine, s_colchg_name_language, name);
    /* the longest of the names: the original measures the same name every time */
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        len = (s32)strlen(name);
        if (len > max_len) {
            max_len = len;
            strcpy(longest, name);
        }
    }
    font_format_width(format, "%%-%ds", longest, name);
    sprintf(text, format, name);
    font_print_set_scale(COLCHG_NAME_WIDTH / font_get_line_width(text), 1.0f);
    font_printf(text);
    font_print_set_scale(1.0f, 1.0f);
    font_print_set_scale(1.0f, 1.0f);
    font_printf("(%2d)\n", s_colchg_state->machine);
    if ((g_pad_buttons_all.held & PAD_BUTTON_A) && patches[0].mat_id == -1) {
        /* "このくるまはカラーチェンジできません" (this machine cannot change colours) */
        font_printf(
            "\x82\xB1\x82\xCC\x82\xAD\x82\xE9\x82\xDC\x82\xCD\x83J\x83\x89\x81[\x83`\x83"
            "F\x83\x93\x83W\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\n");
    }
    for (i = 0; i < COLCHG_VIEW_NUM; i++) {
        sprite = g_font_sprite_default;
        sprite.z = 255.0f;
        sprite.y = 0.5f * (480.0f * (f32)(i % 2));
        switch (i) {
            case 0:
                car_view_render_sprite(&s_colchg_views[i], &sprite, colchg_draw_view_top, &models[machine]);
                break;
            case 1:
                car_view_render_sprite(&s_colchg_views[i], &sprite, colchg_draw_view_bottom, &models[machine]);
                break;
        }
    }
}

/* Display event of the patch select (argument: the machine models): the chosen patch's material, its index and
 * the last index, and the two views of the machine. */
/* @orig car_colchg 0x000016B8 */
void colchg_selmate_disp(void* arg) {
    SelMachineModel* models = arg;
    FontSprite sprite;
    CarColorPatch* patch;
    s16 machine;
    s16 count;
    s16 i;

    machine = s_colchg_state->machine;
    font_print_set_pos(160.0f, 50.0f);
    count = 0;
    for (patch = g_car_color_patches[0][s_colchg_state->machine]; patch->mat_id != -1; patch++) {
        count++;
    }
    /* "[ マテリアルセレクト ]" (material select) */
    font_printf(
        "[ \x83}\x83"
        "e\x83\x8A\x83"
        "A\x83\x8B\x83Z\x83\x8C\x83N\x83g ]\n\n%2d(ID%d/%d))\n",
        s_colchg_state->mat_id, s_colchg_state->patch, count - 1);
    for (i = 0; i < COLCHG_VIEW_NUM; i++) {
        sprite = g_font_sprite_default;
        sprite.z = 255.0f;
        sprite.y = 0.5f * (480.0f * (f32)(i % 2));
        switch (i) {
            case 0:
                car_view_render_sprite(&s_colchg_views[i], &sprite, colchg_draw_view_top, &models[machine]);
                break;
            case 1:
                car_view_render_sprite(&s_colchg_views[i], &sprite, colchg_draw_view_bottom, &models[machine]);
                break;
        }
    }
}

/* Display event of the colour change (argument: the machine models): the title and the two views of the
 * machine (the R, G, B values are printed by colchg_chgcol_update). */
/* @orig car_colchg 0x00001890 */
void colchg_chgcol_disp(void* arg) {
    SelMachineModel* models = arg;
    FontSprite sprite;
    s16 machine;
    s16 i;

    machine = s_colchg_state->machine;
    font_print_set_pos(160.0f, 50.0f);
    font_printf(
        "[ \x83J\x83\x89\x81[\x83`\x83"
        "F\x83\x93\x83W ]\n"); /* "[ カラーチェンジ ]" (colour change) */
    for (i = 0; i < COLCHG_VIEW_NUM; i++) {
        sprite = g_font_sprite_default;
        sprite.z = 255.0f;
        sprite.y = 0.5f * (480.0f * (f32)(i % 2));
        switch (i) {
            case 0:
                car_view_render_sprite(&s_colchg_views[i], &sprite, colchg_draw_view_top, &models[machine]);
                break;
            case 1:
                car_view_render_sprite(&s_colchg_views[i], &sprite, colchg_draw_view_bottom, &models[machine]);
                break;
        }
    }
}

/* Display event of the text-only machine select: the machine's number, the number of machines and its name (in
 * language 0) on the debug text screen. */
/* @orig car_colchg 0x00001A20 */
void colchg_ezsel_disp(void* arg) {
    char name[0x20];
    char* text;

    (void)arg;
    print_locate(20, 20);
    text = car_get_display_name(s_colchg_state->machine, 0, name);
    print_printf("%2d/%2d [%-16s]", s_colchg_state->machine, SEL_MACHINE_NUM, text);
}

/* Display event of the save submode: "Save?" on the debug text screen. */
/* @orig car_colchg 0x00001A8C */
void colchg_save_disp(void* arg) {
    (void)arg;
    print_locate(20, 20);
    print_printf("Save?\n");
}

/* Display event of the load submode: "Select Load Data" on the debug text screen. */
/* @orig car_colchg 0x00001AC4 */
void colchg_load_disp(void* arg) {
    (void)arg;
    print_locate(20, 10);
    print_printf("Select Load Data\n");
}

/* "light_calc" event: one white light at (200, 200, 200) transformed by matrix B (the camera's view matrix),
 * then the ambient colour. */
/* @orig car_colchg 0x00001AFC */
void colchg_light_calc(void* arg) {
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};
    GXLightObj light_obj;
    Vec pos;

    (void)arg;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point_xyz(&pos, 200.0f, 200.0f, 200.0f);
    light_add_spec(&pos);
    GXInitLightPos(&light_obj, pos.x, pos.y, pos.z);
    GXInitLightDir(&light_obj, pos.x, pos.y, pos.z);
    GXInitLightSpot(&light_obj, 0.0f, GX_SP_OFF);
    GXInitLightColor(&light_obj, white);
    GXInitLightDistAttn(&light_obj, 0.0f, 0.0f, GX_DA_OFF);
    light_add_obj(&light_obj, 1);
    light_create_set(1);
    avdisp_set_ambient(0.6f, 0.6f, 0.6f);
}

/* Fills s_colchg_models with the models of all machines: model slot 0 of each (colour 0, the defaults of
 * car_model_params_init), sorted by machine. */
/* @orig car_colchg 0x00001BCC */
void colchg_load_models(void) {
    CarModelParams params[SEL_MACHINE_NUM];
    CarModelParams* p = params;
    s8 i;

    for (i = 0; i < SEL_MACHINE_NUM; i++, p++) {
        car_model_params_init(i, p);
        p->gma_mask = 1;
        p->player = i;
    }
    car_models_load(s_colchg_models, params, SEL_MACHINE_NUM);
}

/* Driver hook g_driver_scene_start: installs the update and exit of the submode g_game_submode and runs its
 * init. */
/* @orig car_colchg 0x00001C54 */
void colchg_scene_start(void) {
    const ColchgScene* scene = &s_colchg_scenes[g_game_submode - SMD_CARCOLCHG_TOP];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}
