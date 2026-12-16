/* profile.h - the profile module (fze.profile.rel, source file "profile.c"): the "character list"
 * of the pilots (SMD_PROFILE_MENU), a pilot's page with biography, machine data and the rotating
 * machine and pilot models (SMD_DRIVER_PROFILE), the machine viewer (SMD_MACHINE_PROFILE) and the
 * hand-over to the movie mode for a pilot's ending movie (SMD_MOVIE_PROFILE). Its state that
 * survives the module (the pilot shown, the camera, the pilot models) is g_profile_work in game.c
 * (main/game_c.h).
 * Declares ProfileScene, the text records (ProfileBio, ProfileMachineText, ProfileTextData) and profile.c's functions;
 * used by profile.c and the module table (dol/modules.c); how the menu modules are loaded and linked:
 * docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_PROFILE_PROFILE_H
#define FZGX_PROFILE_PROFILE_H

#define UNIT_profile_profile

#include "game.h"

struct FontSprite;
struct FontVertex;

/* Languages of the text tables (g_language): 0 English .. 5 Japanese. */
#define PROFILE_LANG_NUM 6
#define PROFILE_LANG_ENGLISH 0
#define PROFILE_LANG_JAPANESE 5

/* Pilots (= machines, CARDATA_MACHINE_NUM). */
#define PROFILE_PILOT_NUM 41
/* Captain Falcon: shown when no pilot was chosen yet. */
#define PROFILE_PILOT_DEFAULT 6
/* Deathborn: listed first and numbered 00 (profile_pilot_number). */
#define PROFILE_PILOT_FIRST 30

/* Size of one biography text (one language) and of one machine text. */
#define PROFILE_BIO_SIZE 0x800
#define PROFILE_MACHINE_TEXT_SIZE 0x40

/* The biography of one pilot in every language. */
typedef struct ProfileBio {
    /* 0x0000 */ char text[PROFILE_LANG_NUM][PROFILE_BIO_SIZE];
} ProfileBio; /* size = 0x3000 */

/* The engine and maker of one machine in every language. */
typedef struct ProfileMachineText {
    /* 0x000 */ char engine[PROFILE_LANG_NUM][PROFILE_MACHINE_TEXT_SIZE];
    /* 0x180 */ char maker[PROFILE_LANG_NUM][PROFILE_MACHINE_TEXT_SIZE];
} ProfileMachineText; /* size = 0x300 */

/* The texts of the module (.data 0x0). */
typedef struct ProfileTextData {
    /* 0x00000 */ ProfileBio bios[PROFILE_PILOT_NUM];
    /* 0x7B000 */ ProfileMachineText machines[PROFILE_PILOT_NUM];
} ProfileTextData; /* size = 0x82B00 */

/* One submode of the module (SMD_PROFILE_TOP .. SMD_PROFILE_BOTTOM): its name and functions. */
typedef struct ProfileScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ void (*init)(void);
    /* 0x24 */ void (*update)(void);
    /* 0x28 */ void (*exit)(void);
} ProfileScene; /* size = 0x2C */

/* Module entry points (called through the module table, see dol/modules.c). */
void profile_prolog(void);
void profile_epilog(void);

/* Hooks the module installs in main.rel's driver (g_driver_module_frame, g_driver_module_tasks,
 * g_driver_scene_start). */
void profile_frame(void);
void profile_run_tasks(void);
void profile_scene_start(void);

/* Scene functions (s_scenes). */
void profile_menu_init(void);
void profile_menu_update(void);
void profile_menu_exit(void);
void profile_driver_init(void);
void profile_driver_update(void);
void profile_driver_exit(void);
void profile_machine_init(void);
void profile_machine_update(void);
void profile_machine_exit(void);
void profile_movie_init(void);
void profile_movie_update(void);
void profile_movie_exit(void);

/* Module helpers: the screen animation, input of the scenes (-1: back, 1 / 2: decided). */
void profile_init_nop(void);
BOOL profile_is_busy(void);
void profile_anim_update(void);
s16 profile_menu_input(void);
s16 profile_driver_input(void);
s16 profile_machine_input(void);
s16 profile_movie_input(void);

/* Load-request callback (ProfileWork.load_func): the pilot archives have arrived. */
void profile_load_done(void* arg);

/* Parts of the screens. */
void profile_draw_name(s16 pilot);
void profile_draw_list_header(s16 pilot);
void profile_draw_title(s16 pilot, s16 x, s16 y);
void profile_draw_bio(s16 pilot);
void profile_draw_machine_data(s16 pilot, s16 x, s16 y);
void profile_draw_list_entry(s16 pilot, s16 x, s16 y, s16 z, f32 alpha, f32 scale, f32 icon_scale);
void profile_draw_pilot(void);
f32 profile_machine_scale(s16 pilot);

/* Display tasks (event functions) of the scenes. */
void profile_menu_draw(void* arg);
void profile_driver_draw(void* arg);
void profile_machine_draw(void* arg);
void profile_movie_draw(void* arg);

/* Draw callbacks of the model views (main_rel 0x8D3F8); `arg` is &g_profile_work. */
s32 profile_driver_view_draw(void* arg);
s32 profile_pilot_view_draw(void* arg);
s32 profile_machine_view_draw(void* arg);

/* A variable of the module that it only ever clears (kept as in the original). */
extern s32 g_profile_unk_B0B4;

/* Vertex callback of the clipped text and sprites: sets the scissor of the biography box. */
void profile_set_scissor(struct FontSprite* sprite, struct FontVertex* vertices);

#endif
