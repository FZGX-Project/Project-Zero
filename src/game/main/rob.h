/* rob.h - rob.c of main.rel (main_rel 0x8E4A4-0x981C4; the file name string "rob.c" is at 0x27C00): the
 * skeleton-animated pilot models ("robs") of the machine set-up screen and of the menu modules
 * (interview, winning, profile, pilot points). A model is a SelCar (types in main/archive.h): its model
 * sets come from the pilot's archives "/chara/arc/<pilot>_sel[_<lod>].arc.lz" (or the disc), its motions
 * play in motion slots (body, hands, face, lips, eyes and up to 20 props) that a motion assignment list
 * (".mal", motasglist.c) keeps in step with the body motion; rob.c also runs the lip sync of the interview
 * voices, draws the parts of the models and has a debug viewer of the models and motions. */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_MAIN_ROB_H
#define FZGX_MAIN_ROB_H

#define UNIT_main_rel_rob

#include "game.h"
#include "main/archive.h"
#include "main/car.h"
#include "main/motasglist.h"
#include "main/sel_static_disp.h"

/* Model ids of the pilot tables of rob.c (g_pilot_file_names, ...): the 41 pilots and the extra models
 * 41..44 (the second "GOMA" / "SAN" / "GEN" figures and the interviewer). */
#define ROB_PILOT_NUM 45
#define ROB_PILOT_GUSTER 16   /* swaps his helmet / hair models during the interview motion "INT_14" */
#define ROB_PILOT_ARROW 19    /* no owl prop with the "_1000" model set on the 4-player set-up screen (rob 0x95950) */
#define ROB_PILOT_SHIO 21     /* SEL_MACHINE_VARIANT_A (extra model 41): a pilot of several figures */
#define ROB_PILOT_TANAKA 25   /* his "_MEKA" part gets its own effect (rob 0x977BC) */
#define ROB_PILOT_DIGIBOY 32  /* draws four turning wheels at his feet */
#define ROB_PILOT_DAI 33      /* SEL_MACHINE_VARIANT_B (extra models 42, 43): a pilot of several figures */
#define ROB_PILOT_SPADE 34    /* only some of his 16 props are loaded on the 4-player set-up screen and the podium */
#define ROB_PILOT_DAIGOROH 35 /* draws a figure in his hand during the interview motion "INT_15" */
#define ROB_PILOT_GOMA 41
#define ROB_PILOT_SAN 42
#define ROB_PILOT_GEN 43
#define ROB_PILOT_INTERVIEWER 44 /* the interviewer: no archive (rob 0x8F198); its voices are the interview's
                                    ("int_02", ...) */

/* s_rob_pilot_flags (per model id): which motion files the pilot has. */
#define ROB_PILOT_FLAG_HAND 0x40000000u /* "<pilot>_hand.mta" (both hand slots) */
#define ROB_PILOT_FLAG_FACE 0x20000000u /* "<pilot>_face.mta" */
#define ROB_PILOT_FLAG_LIP 0x10000000u  /* "<pilot>_lip.mta" */
#define ROB_PILOT_FLAG_EYE 0x08000000u  /* "<pilot>_eye.mta" */
#define ROB_PILOT_FLAG_ACCE 0x04000000u /* prop motions (s_rob_acce_motions) */

/* A bit of SelCar.gma_mask / color_mask: model set or colour variant n. */
#define ROB_MASK_BIT(n) (0x80000000u >> (n))

/* One prop of a pilot (rob.c's prop motion table, 66 entries): prop `index` of model id `model` plays the
 * motion file "<file>.mta" in SelCar.acce[index]; its motions are named "<body motion>_<model_name>". */
typedef struct RobAcceMotion {
    /* 0x0 */ u16 model;
    /* 0x2 */ u16 index;
    /* 0x4 */ const char* file;       /* e.g. "gazelle_board" */
    /* 0x8 */ const char* model_name; /* e.g. "BOARD" */
} RobAcceMotion; /* size = 0xC (console) */

/* Number of motions the debug viewer's motion list holds. */
#define ROB_MOTION_LIST_MAX 10

/* The motion list of the debug viewer (rob 0x913FC): plays the body motions motion[0..count-1] one
 * after the other, each blended in over blend[i] frames; motion[count] is the next entry being chosen
 * (the motion count of the model stands for "[END]"). */
typedef struct RobMotionList {
    /* 0x00 */ u8 count;
    /* 0x01 */ u8 current; /* the entry playing */
    /* 0x02 */ u16 motion[ROB_MOTION_LIST_MAX + 1];
    /* 0x18 */ f32 blend[ROB_MOTION_LIST_MAX];  /* frames of the blend into the next entry */
    /* 0x40 */ f32 length[ROB_MOTION_LIST_MAX]; /* frames of each entry (rob 0x95238) */
    /* 0x68 */ f32 time;                        /* frames played since the start of the list */
    /* 0x6C */ f32 total;                       /* sum of length (0: not started) */
} RobMotionList; /* size = 0x70 */

/* ---- loading and freeing ---- */

/* Queues the files of model `model` (model sets / colour variants in gma_mask / color_mask) for loading
 * (load_request_file), so that a later rob_create finds them. */
void rob_preload_files(s32 model, u32 gma_mask, u32 color_mask);
/* Applies colour variant `color` (0..3) to the textures of every model set, if that variant is loaded. */
void rob_set_color(SelCar* car, u8 color);
/* Sets `car` up as model `model` from the files of its archives / the disc (rob_create does the loading). */
void rob_setup(SelCar* car, s32 model, u32 gma_mask, u32 color_mask);
/* Loads the archives of model `model` (one per model set in gma_mask except set 4, none for the
 * interviewer; 0 means the full model only), keeps only the textures of the colour variant when color_mask
 * (0: variant 0) holds a single one (with several all stay) and sets `car` up. */
void rob_create(SelCar* car, s32 model, u32 gma_mask, u32 color_mask);
/* rob_setup without archives (the files come from the disc). */
void rob_create_from_disc(SelCar* car, s32 model, u32 gma_mask, u32 color_mask);
/* Frees everything rob_create / rob_create_from_disc loaded. */
void rob_free(SelCar* car);
/* Frees the motion files and the motion assignment list. */
void rob_free_motions(SelCar* car);

/* ---- updating and drawing ---- */

/* The "RobExec" event of a model (argument: its SelCar): advances its motions and accessories. Also called
 * directly by interview_rob_place, sel_magcard_data_update, rob_debug_update and rob_debug_update_list. */
void rob_update(void* arg);
/* Draws a model. */
void rob_draw(SelCar* car);
/* The "RobDispClip" event (argument: its SelCar): draws a model, skipping the parts out of view. Also
 * called directly by interview_prop_draw. */
void rob_draw_clipped(void* arg);
/* Draws a model; with `clip` the parts out of view are skipped (and the accessories drawn with
 * accessory_draw_visible). */
void rob_draw_ex(SelCar* car, s32 clip);

/* ---- motions ---- */

/* Starts motion `index` in slot `anim` (for the body slot also the matching hand / face / lip / eye /
 * prop motions). */
void rob_anim_set(SelCar* car, SelCarAnim* anim, u16 index);
/* rob_anim_set by motion name (an unknown name plays motion 0). */
void rob_anim_set_by_name(SelCar* car, SelCarAnim* anim, const char* name);
/* rob_anim_set by motion name, blending from the current pose over `blend` frames. */
void rob_anim_blend_by_name(SelCar* car, SelCarAnim* anim, const char* name, f32 blend);
/* Starts the hand / face / lip / eye / prop motions that go with body motion `name`. */
void rob_anim_set_sub(SelCar* car, const char* name);
/* rob_anim_set_sub with blended hand motions. */
void rob_anim_blend_sub(SelCar* car, const char* name, f32 blend);
/* The name of the motion playing in `anim` (NULL for no slot). */
const char* rob_anim_get_name(const SelCarAnim* anim);
/* TRUE once the motion playing in `anim` has reached its last frame. */
s32 rob_anim_is_done(const SelCarAnim* anim);
/* Moves SelCar.pos (x and z) to the root of the body motion's skeleton. */
void rob_update_root(SelCar* car);

/* ---- debug viewer ---- */

/* Prints a motion slot (">" marks the selected line). */
void rob_debug_print_anim(SelCar* car, SelCarAnim* anim, s32 selected);
/* TRUE while the debug viewer's menu is open. */
s32 rob_debug_is_menu_open(void);
/* Resets the debug viewer. */
void rob_debug_init(void);
/* The debug viewer: pick a model, its model set, colour, motions, voices (pad: A opens, B closes the
 * menu, X plays the voice, Y ...). */
void rob_debug_update(SelCar* car);
/* The debug viewer in motion list mode. */
void rob_debug_update_list(SelCar* car);
/* The debug viewer's background colour (grey when chosen). */
void rob_debug_set_clear_color(void);
/* The motion list of the debug viewer. */
void rob_motion_list_clear(RobMotionList* list);
void rob_motion_list_start(SelCar* car, RobMotionList* list);
void rob_motion_list_update(SelCar* car, RobMotionList* list);
void rob_motion_list_advance(RobMotionList* list);

/* Queues the skeleton (".skl") files of model `model` for loading. */
void rob_preload_skeletons(s32 model, u32 gma_mask);

/* ---- loading and freeing the parts of a model (main_rel 0x95950-0x96664, 0x966A0-0x968FC) ---- */

/* Loads the skeleton (".skl") files of a model's motion slots and sets up their motion players (the
 * MotModel of each slot), as the model's gma_mask and the pilot's s_rob_pilot_flags select. */
void rob_load_skeletons(SelCar* car);
/* Frees the skeleton files and motion players of rob_load_skeletons. */
void rob_free_skeletons(SelCar* car);
/* Queues the motion file `path` (directory "motion") for loading. */
void rob_preload_motion_file(const char* path);
/* Loads the motion (".mta") file `path` (directory "motion") into a motion slot. */
void rob_anim_load_motion_file(SelCarAnim* anim, const char* path);
/* Frees the motion file of a motion slot. */
void rob_anim_free_motion_file(SelCarAnim* anim);
/* Loads (or with `preload` only queues, `car` unused then) the textures of the colour variants in color_mask
 * and the models of the model sets in gma_mask of pilot `model` (directory "chara"). */
void rob_load_models_ex(SelCar* car, s32 model, u32 gma_mask, u32 color_mask, BOOL preload);
/* rob_load_models_ex for a model. */
void rob_load_models(SelCar* car, u32 gma_mask, u32 color_mask);
/* rob_load_models_ex queueing the files only. */
void rob_preload_models(s32 model, u32 gma_mask, u32 color_mask);
/* Frees the textures and models of rob_load_models_ex. */
void rob_free_models(SelCar* car);
/* Loads the motion assignment list `path` (directory "motion") of a model and resolves its motion names. */
void rob_load_mal(SelCar* car, const char* path);
/* Frees the motion assignment list. */
void rob_free_mal(SelCar* car);

/* Motion name resolvers of the MotAsgList channels (mot_asg_list_resolve_motions, argument: the SelCar):
 * the number + 1 of the motion `name` in the slot's motion file (0: none); they also note the slot's rest
 * motion (SelCar.hand_rest ...). Channel 0 and 1 the hands, 2 the face, 3 the lips, 4 the eyes, 5 the props
 * (prop rob_load_mal's current index). */
s32 rob_mal_resolve_hand(void* arg, const char* name);
s32 rob_mal_resolve_face(void* arg, const char* name);
s32 rob_mal_resolve_eye(void* arg, const char* name);
s32 rob_mal_resolve_acce(void* arg, const char* name);
u16 rob_mal_resolve_acce_index(SelCar* car, const char* name, u32 index);
s32 rob_mal_resolve_lip(void* arg, const char* name);

/* ---- debug viewer helpers ---- */

/* Draws a chequered floor of 21 x 21 unit squares around the model (no caller in the game). */
void rob_debug_draw_floor(SelCar* car);
/* Moves the menu camera 0.15 of the way towards the place in front of the model where its bounding sphere
 * fills the view, keeping the view direction (debug viewer: every update while Y is held). */
void rob_debug_camera_fit(SelCar* car);

/* The track of entry `entry` of a MotAsgList whose motion is named `name` (-1: none). */
s32 rob_mal_find_track(MotAsgList* mal, s32 entry, const char* name);

/* ---- lip synchronisation of the voices (main_rel 0x97204-0x981C4) ---- */

/* Ends the lip sync, then starts the lip sync of voice `voice` from its ".ltt" file (rob_lip_load); the voice
 * itself (its ".ahx" file) starts on the second music player at the next rob_lip_update, so a voice without
 * a ".ltt" file is not played. */
void rob_voice_play(SelCar* car, const char* voice);
/* Ends the lip sync. */
void rob_voice_end(SelCar* car);
/* Advances the lip sync by a frame (starting the voice on the first). */
void rob_lip_update(SelCar* car);
/* JOHN TANAKA's "_MEKA" part: the eight flames of its jets, drawn with every body motion; in the motions
 * "WIN_3RD", "SEL_DEC", "WIN_1ST", "WIN_2ND" they are hidden and resized at fixed frames (motion: the slot
 * whose skeleton places them). */
void rob_draw_tanaka_flames(SelCar* car, SelCarMotion* motion);
/* Loads the archive of the lip files of pilot `model` ("lip/<pilot>.lip.arc"); returns its id (-1: none). */
s16 rob_lip_load_archive(SelCar* car, s16 model);
/* Starts the lip sync of voice `voice` from its ".ltt" file in the lip archive (FALSE: no voice / no file;
 * TRUE without a lip sync for the four voices the code lists as having no lip file). */
u8 rob_lip_load(SelCar* car, const char* voice);
/* Clears the lip sync state (frees the voice name); FALSE without a model. */
s16 rob_lip_clear(SelCar* car);
/* Frees a lip archive of rob_lip_load_archive (FALSE for -1). */
s32 rob_lip_free_archive(s16 arc_id);

#endif
