/* live_camera.h - live_camera.c of main.rel: the "live" (TV-style) camera of replays, the title demo
 * races and the winning demos, plus the replay HUD around it (camera mode / view names, the speed
 * meter, the choice of the music). camera.c allocates the LiveCamera (0x1E0 bytes, main_rel 0x5124,
 * pointer s_live_camera) and calls live_camera_init / live_camera_update (registered as a task) /
 * live_camera_draw_hud; this file does everything else with it.
 *
 * A live camera has a mode (how it chooses its shots, LIVE_CAMERA_MODE_*) and a current type (the kind
 * of shot, LIVE_CAMERA_TYPE_*): every type has an init function (called when the type or the shot of
 * the type changes) and an update function (every frame). Types 4 (course cameras) and 5 (scripted
 * table) use tables from the disc: cam/livecam_stage_<course>.bin, cam/livecam_<course>.bin and
 * cam/livecam_ball_<course>.bin (live_camera_load_tables). */
/* Subsystem document: docs/game/cameras.md */
#ifndef FZGX_MAIN_LIVE_CAMERA_H
#define FZGX_MAIN_LIVE_CAMERA_H

#include "game.h"
#include "main/font.h"

#define UNIT_main_rel_live_camera

/* LiveCamera.mode: how the shots are chosen (names from the unreferenced table g_live_camera_mode_names). */
enum {
    LIVE_CAMERA_MODE_AUTO = 0,       /* "AUTO CAMERA": a new random shot on the music's beat or after 240 frames */
    LIVE_CAMERA_MODE_COURSE = 1,     /* "COURSE CAMERA": the course cameras (type 4) where the course has them */
    LIVE_CAMERA_MODE_CAR = 2,        /* "CAR CAMERA": cameras around the machine (types 0..2) */
    LIVE_CAMERA_MODE_SELECT = 3,     /* "SELECT CAMERA": the type (stick up/down) and shot (left/right) are chosen
                                        by the player */
    LIVE_CAMERA_MODE_MAX = 4,        /* "LIVECAM MODE MAX": the number of modes the A button cycles through */
    LIVE_CAMERA_MODE_OLD_RANDOM = 5, /* "OLD RANDOM CAMERA": random shots when the shot timer runs out */
    LIVE_CAMERA_MODE_TABLE = 6       /* "TABLE MODE": the scripted table of livecam_stage_<n>.bin (type 5) */
};

/* LiveCamera.type: the kind of shot (index of the init / update function tables). */
enum {
    LIVE_CAMERA_TYPE_CHASE = 0,   /* fixed offsets from the machine (6 shots) */
    LIVE_CAMERA_TYPE_ONBOARD = 1, /* cameras mounted on the machine (20 shots) */
    LIVE_CAMERA_TYPE_SIDE = 2,    /* moving offsets around the machine (9 shots) */
    LIVE_CAMERA_TYPE_RIVAL = 3,   /* from the nearest other machine towards the followed one (shots 0..4; 0
                                     and 1 are chosen at random) */
    LIVE_CAMERA_TYPE_COURSE = 4,  /* fixed course cameras of livecam_<course>.bin */
    LIVE_CAMERA_TYPE_TABLE = 5,   /* the scripted entries of livecam_stage_<course>.bin */
    LIVE_CAMERA_TYPE_ERROR = 6,   /* "livecam error" (OSPanic) */
    LIVE_CAMERA_TYPE_NUM = 7
};

/* LiveCamera.view: what the replay shows (A button, live_camera_cycle_view). */
enum {
    LIVE_CAMERA_VIEW_LIVE = 0,     /* the live camera (its mode name is shown) */
    LIVE_CAMERA_VIEW_GAME = 1,     /* "GAME CAMERA": the race camera of the followed machine */
    LIVE_CAMERA_VIEW_LIVE_GAME = 2 /* "LIVE WITH GAME CAMERA" */
};

/* LiveCamera.flags */
#define LIVE_CAMERA_FLAG_COURSE_CAMERAS 0x00080000u /* the course has course cameras (type 4) */
#define LIVE_CAMERA_FLAG_HOLD_SHOT 0x00200000u      /* a course camera shot holds until its timer runs out */
#define LIVE_CAMERA_FLAG_00100000 0x00100000u      /* set by camera.c (camera_setup_live_mode) when the camera
                                                       mode is set up while LiveCamera.cut is set */
/* bit 31 is CAMERA_FLAG_CUT (camera.h: camera_set_cut sets it, live_camera_update clears it every update) */

/* The live camera (allocated and zeroed by camera.c main_rel 0x5124, 0x1E0 bytes). */
typedef struct LiveCamera {
    /* 0x000 */ u8 mode;             /* LIVE_CAMERA_MODE_* */
    /* 0x001 */ u8 view;             /* LIVE_CAMERA_VIEW_* */
    /* 0x002 */ s16 type;            /* current LIVE_CAMERA_TYPE_* (-1: none) */
    /* 0x004 */ s16 shot;            /* current shot of the type */
    /* 0x006 */ s16 target;          /* followed machine, -1: none */
    /* 0x008 */ s16 selected_target; /* machine chosen by the player (C stick) */
    /* 0x00A */ u8 pad_00A[2];
    /* 0x00C */ u32 flags;       /* LIVE_CAMERA_FLAG_* */
    /* 0x010 */ u16 table_index; /* entry of the scripted table (mode TABLE) */
    /* 0x012 */ s16 next_type;   /* type to switch to */
    /* 0x014 */ s16 next_shot;   /* shot to switch to */
    /* 0x016 */ u8 pad_016[2];
    /* 0x018 */ s32 cut; /* 1 when the shot changed abruptly (read by camera.c) */
    /* 0x01C */ Vec eye;
    /* 0x028 */ Vec prev_eye;   /* eye of the previous frame */
    /* 0x034 */ Vec eye_offset; /* eye in the machine's space (types 1 and 2) */
    /* 0x040 */ u8 unused_040[0xC]; /* not used by the game */
    /* 0x04C */ Vec at;   /* point looked at */
    /* 0x058 */ f32 fovy; /* vertical field of view, degrees */
    /* 0x05C */ s16 roll; /* rotation about the view axis (0x10000 = one turn) */
    /* 0x05E */ u8 pad_05E[2];
    /* 0x060 */ f32 aspect;      /* width / height of the view */
    /* 0x064 */ u16 timer;       /* frames left in the shot (counts down by the frame step) */
    /* 0x066 */ u16 hold_timer;  /* course cameras: frames before LIVE_CAMERA_FLAG_HOLD_SHOT is dropped */
    /* 0x068 */ s16 unk_068;     /* set to 2 by the onboard init */
    /* 0x06A */ u16 idle_frames; /* mode AUTO: frames since the last cut */
    /* 0x06C */ u8 unused_06C[2]; /* not used by the game */
    /* 0x06E */ s16 unk_06E;      /* cleared by the onboard init */
    /* 0x070 */ Vec up;           /* up vector of the shot: set from a machine's Car.ground_up (car_get_up) or
                                     moved toward it (live_camera_smooth_up); onboard shots: the y axis of
                                     target_mtx (live_camera_onboard_update) */
    /* 0x07C */ Mtx target_mtx;   /* (smoothed) matrix of the machine */
    /* 0x0AC */ s32 shake_active; /* live_camera_set_shake (camera.c main_rel 0x8770) sets it */
    /* 0x0B0 */ s32 shake_frames; /* frames left of the shake (-1: endless) */
    /* 0x0B4 */ Vec shake_base;   /* eye without the shake */
    /* 0x0C0 */ Vec shake_offset;
    /* 0x0CC */ Vec shake_velocity;
    /* 0x0D8 */ u8 unused_0D8[0xC]; /* not used by the game */
    /* 0x0E4 */ Vec unk_0E4; /* cleared with the shake by camera.c main_rel 0x8840 */
    /* 0x0F0 */ u8 unused_0F0[0xC]; /* not used by the game */
    /* 0x0FC */ Mtx prev_view_mtx; /* view_mtx of the previous frame */
    /* 0x12C */ Mtx view_mtx;      /* the view (look-at) matrix */
    /* 0x15C */ ViewFrustum frustum;
} LiveCamera; /* size = 0x1E0 (console) */

/* One end of a scripted shot (LiveCameraTableEntry.start / end). */
typedef struct LiveCameraKey {
    /* 0x00 */ u32 unused_00; /* not used by the game; live_camera_key_from_be copies it */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at;
    /* 0x1C */ f32 fovy;
    /* 0x20 */ s16 roll;
    /* 0x22 */ u8 pad_22[2];
} LiveCameraKey; /* size = 0x24 */

/* LiveCameraTableEntry.interp */
enum {
    LIVE_CAMERA_INTERP_LINEAR = 0, /* start -> end over `frames` */
    LIVE_CAMERA_INTERP_HOLD = 1,   /* nothing moves: the camera stays at `start` (set by live_camera_table_init) */
    LIVE_CAMERA_INTERP_EXP = 2,    /* the camera moves `rate` of the way to `end` every frame */
    LIVE_CAMERA_INTERP_EASE = 3    /* start -> end, accelerating then braking */
};

/* An entry of the scripted table (file cam/livecam_stage_<n>.bin, big-endian, converted to this native
 * layout when loaded). */
typedef struct LiveCameraTableEntry {
    /* 0x00 */ u32 frames; /* length of the shot */
    /* 0x04 */ f32 rate;   /* LIVE_CAMERA_INTERP_EXP */
    /* 0x08 */ LiveCameraKey start;
    /* 0x2C */ LiveCameraKey end;
    /* 0x50 */ s16 interp; /* LIVE_CAMERA_INTERP_* */
    /* 0x52 */ u8 pad_52[2];
} LiveCameraTableEntry; /* size = 0x54 */

/* LiveCameraShot.kind (also returned by live_camera_get_shot_kind) */
enum {
    LIVE_CAMERA_SHOT_ZOOM = 0,  /* fixed; zooms out while the machine comes closer, in while it leaves */
    LIVE_CAMERA_SHOT_TELE = 1,  /* drifts to `at`, zooms in to 4 degrees */
    LIVE_CAMERA_SHOT_DRIFT = 2, /* drifts to `at` */
    LIVE_CAMERA_SHOT_SHAKE = 3, /* fixed, looks at `at`; shakes when a machine passes close */
    LIVE_CAMERA_SHOT_DOLLY = 4, /* moves from `eye` to `at` */
    LIVE_CAMERA_SHOT_FIXED = 5  /* drifts to `at`, the field of view does not change */
};

/* A course camera (file cam/livecam_<n>.bin, big-endian, converted when loaded). */
typedef struct LiveCameraShot {
    /* 0x00 */ u32 ball; /* index of the zone (cam/livecam_ball_<n>.bin) it films */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at; /* end of the movement or point looked at, depending on the kind */
    /* 0x1C */ s16 roll;
    /* 0x1E */ u8 pad_1E[2];
    /* 0x20 */ f32 fovy;
    /* 0x24 */ u8 kind; /* LIVE_CAMERA_SHOT_* */
    /* 0x25 */ u8 pad_25[3];
} LiveCameraShot; /* size = 0x28 */

/* An entry of the unreferenced built-in table g_live_camera_builtin_table (an older form of the
 * scripted table entries). */
typedef struct LiveCameraBuiltinEntry {
    /* 0x00 */ Vec start_eye;
    /* 0x0C */ Vec start_at;
    /* 0x18 */ f32 start_fovy;
    /* 0x1C */ Vec end_eye;
    /* 0x28 */ Vec end_at;
    /* 0x34 */ f32 end_fovy;
    /* 0x38 */ f32 rate;
    /* 0x3C */ u16 frames;
    /* 0x3E */ u8 interp;
    /* 0x3F */ u8 pad_3F;
} LiveCameraBuiltinEntry; /* size = 0x40 */

#define LIVE_CAMERA_EVENT_NAME_NUM 8
#define LIVE_CAMERA_BUILTIN_TABLE_NUM 23
#define LIVE_CAMERA_SHAKE_DIR_NUM 9

/* Data of live_camera.c that no code uses. */
/* g_live_camera_event_names (gap_04_00004400_data): "OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT",
 * "SIDEBYSIDE", "START", "GOAL", "LAP". */
extern const char* const g_live_camera_event_names[LIVE_CAMERA_EVENT_NAME_NUM];
/* g_live_camera_unk_4478 (end of s_live_camera_type_init) */
extern const u8 g_live_camera_unk_4478[12];
/* g_live_camera_shake_dirs (end of s_onboard_presets): eight directions and zero. */
extern const Vec g_live_camera_shake_dirs[LIVE_CAMERA_SHAKE_DIR_NUM];
/* g_live_camera_builtin_table (end of s_side_presets) */
extern const LiveCameraBuiltinEntry g_live_camera_builtin_table[LIVE_CAMERA_BUILTIN_TABLE_NUM];
/* g_live_camera_space_chars (inside lbl_1_data_4568): "\t\n\v\f\r" */
extern const char g_live_camera_space_chars[6];

/* C stick: follow the next / previous machine (replays; skips the machines that are out). */
void live_camera_switch_target(LiveCamera* cam);
/* A button: cycles the live camera modes and the game camera views (replays). */
void live_camera_cycle_view(LiveCamera* cam);
/* Builds the list of the music the replay can play (pilot themes the player has, the covers). */
void live_camera_bgm_init(void);
/* The music choice of the replay (R / L) and the HUD panels (Z). */
void live_camera_bgm_update(void);
/* Starts the live camera following `target` (table_mode: play the scripted table). */
void live_camera_init(LiveCamera* cam, s16 target, s32 table_mode, f32 aspect);
/* Runs the init of the current type again. */
void live_camera_restart_type(LiveCamera* cam);
/* Every frame: chooses the shots, moves the camera and sets the view matrix and frustum. */
void live_camera_update(LiveCamera* cam);
/* Draws the replay HUD (mode / view name, speed, the music). */
void live_camera_draw_hud(LiveCamera* cam);
/* Loads the camera tables of the current course (cam/livecam_*.bin). */
void live_camera_load_tables(void);
/* Frees the tables of live_camera_load_tables. */
void live_camera_free_tables(void);
/* Total length in frames of the scripted table (-1 before live_camera_init). */
s32 live_camera_get_table_length(void);
/* Queues the camera tables of `course` for loading in advance. */
void live_camera_request_tables(s32 course);
/* LIVE_CAMERA_SHOT_* of the current course camera shot. */
u8 live_camera_get_shot_kind(void);

#endif
