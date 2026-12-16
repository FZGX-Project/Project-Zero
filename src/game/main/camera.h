/* camera.h - camera.c of main.rel: the camera manager of a scene. It owns the game cameras (one per
 * player screen, they follow a machine), the live camera (live_camera.c) and the fixed camera
 * (bg_for.c), splits the screen into views by the camera mode, sets the viewport, the view matrices
 * and the projection of each view before it is drawn (camera_set_view), the camera shakes, and the
 * positional sound of the machines as heard from the camera of the view (camera_sound_update).
 * Also the look-at camera of the menu modules (CameraState) with its debug controls and camera editor.
 * Fully decompiled (main_rel 0x5124-0xDA33). */
/* Subsystem document: docs/game/cameras.md */
#ifndef FZGX_MAIN_CAMERA_H
#define FZGX_MAIN_CAMERA_H

#include "game.h"
#include "main/font.h"

#define UNIT_main_rel_camera

struct EventList;  /* main/_prolog.h */
struct LiveCamera; /* main/live_camera.h */

/* Game cameras (s_game_cameras) and views (screen parts) of a scene. */
#define CAMERA_GAME_NUM 4
#define CAMERA_VIEW_NUM 4
/* Event ids the manager keeps per event list (CameraManager.exec_events / disp_events). */
#define CAMERA_EVENT_NUM 15
/* Rows of the zoom table (Camera.zoom) and keys per row. */
#define CAMERA_ZOOM_NUM 6
#define CAMERA_ZOOM_KEY_NUM 3

/* CameraManager.type: what the cameras of the scene follow (camera_set_type). */
enum {
    CAMERA_TYPE_PLAYER = 0,    /* a game camera per machine that has a camera (car_get_camera_index) */
    CAMERA_TYPE_LIVE = 1,      /* the live camera */
    CAMERA_TYPE_LIVE_PIP = 2,  /* the live camera, and the game camera of its machine in a small window */
    CAMERA_TYPE_FIX = 3,       /* the fixed camera of bg_for.c (g_fix_camera) */
    CAMERA_TYPE_LIVE_TABLE = 4 /* the live camera playing its scripted table (live_camera_init table mode) */
};

/* CameraManager.mode: the screen layout and the cameras of the views (set by camera_set_type). Unless
 * noted, view n shows game camera n. */
enum {
    CAMERA_MODE_1P = 0,            /* one view, full screen */
    CAMERA_MODE_2P_TOP_BOTTOM = 1, /* two views: top and bottom half (layout_2p 0) */
    CAMERA_MODE_2P_LEFT_RIGHT = 2, /* two views: left and right half (layout_2p 1) */
    CAMERA_MODE_3P_TOP = 3,        /* three views: top half, bottom left, bottom right (layout_3p 0) */
    CAMERA_MODE_3P_TOP_P2 = 4,     /* three views: bottom left, top half, bottom right (layout_3p 1): view 1 (the
                                      second player) has the top half */
    CAMERA_MODE_3P_BOTTOM = 5,     /* three views: top left, top right, bottom half (layout_3p 2) */
    CAMERA_MODE_3P_LIVE = 6,       /* four quarters: three game cameras and the live camera in view 3
                                      (layout_3p 3 and 4) */
    CAMERA_MODE_3P_QUARTERS = 7,   /* three quarters, the bottom right one empty (not set in the retail
                                      program) */
    CAMERA_MODE_4P = 8,            /* four quarters */
    CAMERA_MODE_LIVE = 9,          /* the live camera, full screen */
    CAMERA_MODE_LIVE_PIP = 10,     /* the live camera full screen (depth 0.2..1) and game camera 0 in a small
                                      window at the bottom right (view 1, depth 0..0.2) */
    CAMERA_MODE_FIX = 11           /* the fixed camera (g_fix_camera) */
};

/* CameraManager.flags: the views use the look-at camera of the menu modules (CameraState) instead of the
 * game / live cameras. No code of the game sets it. */
#define CAMERA_MGR_FLAG_STATE 0x80000000u

/* The cut flag (camera_set_cut): LiveCamera.flags / CameraState.flags bit 31; the game cameras have only
 * a byte of flags, the original sets the bit there too (which does nothing). */
#define CAMERA_FLAG_CUT 0x80000000u

/* Size of a view as a fraction of the screen (CameraManager.view_size). */
typedef struct CameraViewSize {
    /* 0x0 */ f32 width;
    /* 0x4 */ f32 height;
} CameraViewSize;

/* The camera manager (s_camera_mgr, allocated by camera_create). */
typedef struct CameraManager {
    /* 0x00 */ u32 flags;                         /* CAMERA_MGR_FLAG_* */
    /* 0x04 */ s16 exec_events[CAMERA_EVENT_NUM]; /* events of the cameras in exec_list ("GameCameraExec",
                                                     "LiveCameraExec", "FixCameraExec") */
    /* 0x22 */ s16 exec_event_num;
    /* 0x24 */ s16 exec_event;                    /* "CameraExec" (camera_exec) */
    /* 0x26 */ s16 disp_events[CAMERA_EVENT_NUM]; /* events in disp_list (none are added) */
    /* 0x44 */ s16 disp_event_num;
    /* 0x46 */ s16 disp_event;  /* "CameraDisp" (camera_disp) */
    /* 0x48 */ s8 mode;         /* CAMERA_MODE_* */
    /* 0x49 */ u8 view_num;     /* views of the mode */
    /* 0x4A */ u8 current_view; /* the view being drawn (camera_set_view) */
    /* 0x4B */ u8 layout_2p;    /* layout of two views (s_camera_layout_2p when created) */
    /* 0x4C */ u8 layout_3p;    /* layout of three views (s_camera_layout_3p when created) */
    /* 0x4D */ s8 type;         /* CAMERA_TYPE_* */
    /* 0x4E */ u8 pad_4E[2];
    /* 0x50 */ struct EventList* exec_list;
    /* 0x54 */ struct EventList* disp_list;
    /* 0x58 */ CameraViewSize view_size[CAMERA_VIEW_NUM]; /* set by camera_set_view */
} CameraManager;                                          /* size = 0x78 (console) */

/* A key of the camera position behind the machine (CameraZoomKeys; the game camera moves between the
 * keys of its zoom row). */
typedef struct CameraZoomKey {
    /* 0x0 */ f32 height;   /* above the machine */
    /* 0x4 */ f32 distance; /* behind the machine */
    /* 0x8 */ s16 angle;    /* pitch (0x10000 = one turn) */
    /* 0xA */ u8 pad_A[2];
} CameraZoomKey; /* size = 0xC */

/* Camera.kind: how a game camera moves (the camera event sets it from the state of its machine,
 * camera_set_kind). */
enum {
    CAMERA_KIND_CHASE = 0, /* behind the machine, by the zoom keys of Camera.zoom */
    CAMERA_KIND_VIEWS = 1, /* a fixed view around the machine (s_camera_views[Camera.zoom], 12 views) */
    CAMERA_KIND_KEYS = 2,  /* scripted moves around the machine (CameraKey, Camera.zoom = the key): after the
                              goal (CAR_FLAG_FINISHED outside story mode) and in the winning module */
    CAMERA_KIND_RESET = 3, /* the machine is put back on the course (Car.respawn_timer counts down from 150) */
    CAMERA_KIND_HOLD = 4,  /* the camera does not move */
    CAMERA_KIND_FALL = 5,  /* the machine fell off the course: the camera stays and looks at it */
    CAMERA_KIND_COURSE = 6 /* blends to a view behind the machine along the course (zoom 5) */
};

/* Rows of the fixed views (CAMERA_KIND_VIEWS). */
#define CAMERA_VIEW_KEY_NUM 12

/* A fixed view around the machine (CAMERA_KIND_VIEWS, s_camera_views). */
typedef struct CameraFixedView {
    /* 0x00 */ Vec eye; /* in the machine's space */
    /* 0x0C */ Vec at;
    /* 0x18 */ s16 angle; /* yaw of the view around the machine (not read by the game) */
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ u32 unused_1C; /* 0 in every view; not used by the game */
} CameraFixedView;         /* size = 0x20 */

/* One end of a scripted camera move (CameraKey). */
typedef struct CameraKeyPose {
    /* 0x00 */ f32 unused_00; /* 0 in every key; not used by the game */
    /* 0x04 */ Vec eye;    /* in the machine's space */
    /* 0x10 */ Vec at;
    /* 0x1C */ f32 fovy;
    /* 0x20 */ s16 roll;
    /* 0x22 */ u8 pad_22[2];
} CameraKeyPose; /* size = 0x24 */

/* CameraKey.mode: how the camera moves from `from` to `to` (the names of the camera editor). */
enum {
    CAMERA_KEY_MODE_NORMAL = 0,     /* at constant speed */
    CAMERA_KEY_MODE_EASE_OUT = 2,   /* `rate` of the remaining way every frame (from the current position) */
    CAMERA_KEY_MODE_EASE_IN_OUT = 3 /* accelerating for the first half of the frames, braking for the second */
    /* other modes: the camera stays */
};

/* A scripted camera move of CAMERA_KIND_KEYS (s_camera_keys, s_camera_keys_winning). */
typedef struct CameraKey {
    /* 0x00 */ s32 frames; /* length of the move */
    /* 0x04 */ f32 rate;   /* CAMERA_KEY_MODE_EASE */
    /* 0x08 */ CameraKeyPose from;
    /* 0x2C */ CameraKeyPose to;
    /* 0x50 */ s16 mode; /* CAMERA_KEY_MODE_* */
    /* 0x52 */ u8 pad_52[2];
} CameraKey; /* size = 0x54 */

/* The key the camera editor plays (the debug "CAM editor" of the menu camera, s_camera_editor). */
typedef struct CameraEditorKey {
    /* 0x0 */ s32 timer;  /* frames of the preview so far */
    /* 0x4 */ s32 mode;   /* CAMERA_KEY_MODE_* of the preview */
    /* 0x8 */ s32 frames; /* CameraKey.frames (0..1000) */
    /* 0xC */ f32 rate;   /* CameraKey.rate (0..0.5) */
} CameraEditorKey;        /* size = 0x10 */

/* A move of `value` to `to` in `frames` frames, accelerating for the first half and braking for the second
 * (the EASE_IN_OUT preview of the camera editor, s_camera_editor_ease). */
typedef struct CameraEase {
    /* 0x00 */ f32 value;
    /* 0x04 */ f32 to;
    /* 0x08 */ f32 frames_left;
    /* 0x0C */ f32 frames;
    /* 0x10 */ f32 speed;
    /* 0x14 */ f32 accel; /* (to - value) / (frames * frames / 4) */
} CameraEase;             /* size = 0x18 */

/* One game camera (s_game_cameras[CAMERA_GAME_NUM], 0x1FC bytes each; camera_get_game_cameras returns the
 * first one). It follows machine `target`; the layout of the shake fields is that of LiveCamera.shake_*
 * moved by 0x60. */
typedef struct Camera {
    /* 0x000 */ u8 unused_000[2];
    /* 0x002 */ s16 target; /* followed machine (-1: none) */
    /* 0x004 */ u8 flags;   /* camera_get_view_flags */
    /* 0x005 */ u8 unused_005;
    /* 0x006 */ s16 angle; /* pitch of the zoom key (CameraZoomKey.angle) */
    /* 0x008 */ f32 fovy;  /* the projection (camera.c reports these two when they are not finite);
                            * phys.c copies them into the view of its shadow texture */
    /* 0x00C */ f32 aspect;
    /* 0x010 */ Vec eye;
    /* 0x01C */ Vec prev_eye;   /* eye of the previous frame */
    /* 0x028 */ Vec at;         /* point looked at */
    /* 0x034 */ Mtx target_mtx; /* matrix of the followed machine */
    /* 0x064 */ Vec up;
    /* 0x070 */ f32 rise;      /* 0..1: how high the course 20 ahead of the machine is (game_camera_measure_rise);
                                  the chase view moves that far toward the third zoom key */
    /* 0x074 */ f32 wide_fovy; /* field of view the chase view widens to with CAR_FLAG_DASH_START / ACTION_Y */
    /* 0x078 */ s16 timer;     /* kind 0: frames with CAR_FLAG_AIRBORNE (up to 5); kind 2: frames left of the key */
    /* 0x07A */ u8 pad_07A[2];
    /* 0x07C */ f32 eye_drop;    /* the chase view's eye is this much lower in the machine's space */
    /* 0x080 */ f32 at_drop;     /* the point looked at is 0.7 x this much lower */
    /* 0x084 */ f32 prev_speed;  /* speed of the machine when the field of view last eased toward wide_fovy */
    /* 0x088 */ s32 fovy_frames; /* frames with CAR_FLAG_BOOSTING (counted up to 20, down to 0) */
    /* 0x08C */ Vec eye_offset;  /* eye in the machine's space */
    /* 0x098 */ Vec at_offset;   /* point looked at in the machine's space (kind 2) */
    union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        /* 0x0A4 */ s16 zoom; /* row of the zoom table (0: the cockpit view of the pilot's seat; while game
                                 camera 0's is 0, phys_shadow_draw draws no shadow volume of an object close to
                                 the machine's camera) */
    };
    /* 0x0A6 */ s16 prev_zoom;
    /* 0x0A8 */ s16 kind; /* CAMERA_KIND_* (camera_get_view_kind) */
    /* 0x0AA */ u8 pad_0AA[2];
    /* 0x0AC */ Mtx prev_view_mtx; /* view_mtx of the previous frame */
    /* 0x0DC */ Mtx view_mtx;      /* the view (look-at) matrix */
    /* 0x10C */ s32 shake_active;  /* game_camera_set_shake sets it */
    /* 0x110 */ s32 shake_frames;  /* frames left of the shake (-1: endless) */
    /* 0x114 */ Vec shake_base;
    /* 0x120 */ Vec shake_offset;
    /* 0x12C */ Vec shake_velocity;
    /* 0x138 */ Vec shake_at_base;     /* point looked at without the shake */
    /* 0x144 */ Vec shake_at_offset;   /* the shake of the point looked at (chase view only) */
    /* 0x150 */ Vec shake_at_velocity; /* game_camera_set_shake adds the impulse with x and z swapped */
    /* 0x15C */ ViewFrustum frustum;
    /* 0x1E0 */ s32 frames;      /* kind 2: frames since the keys started (0: start them) */
    /* 0x1E4 */ Vec start_eye;   /* kinds 2, 3, 6: the eye when the blend started */
    /* 0x1F0 */ f32 blend;       /* kinds 3, 6 and key mode 3: 0..1 from start_eye to the new eye */
    /* 0x1F4 */ f32 blend_speed; /* added to blend every frame (accelerates, then brakes) */
    /* 0x1F8 */ s16 blend_timer; /* kind 6: frames left of the blend (-1: start it) */
    /* 0x1FA */ s16 roll;        /* kind 2: roll of the view */
} Camera;                        /* size = 0x1FC (console) */

/* CameraState.flags: the view matrix is taken from main_rel 0xD9D8 instead of the look-at
 * (camera_state_load_view). */
#define CAMERA_STATE_FLAG_MTX 0x40000000u

/* The look-at camera that the menu modules drive (s_camera_state; main_rel 0xD960 returns it, 0xB724 sets
 * eye, target, roll and field of view, camera_state_load_view loads its view into matrix A). */
typedef struct CameraState {
    /* 0x00 */ u32 flags; /* CAMERA_STATE_FLAG_*, CAMERA_FLAG_CUT */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at;
    /* 0x1C */ f32 fovy;
    /* 0x20 */ s16 roll;
    /* 0x22 */ u8 pad_22[2];
} CameraState; /* size = 0x24 */

/* g_camera_event_names (gap_04_000032F0_data): "OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT", "SIDEBYSIDE",
 * "START", "GOAL", "LAP" (no code uses them). */
#define CAMERA_EVENT_NAME_NUM 8
extern const char* const g_camera_event_names[CAMERA_EVENT_NAME_NUM];
/* g_camera_selected_value (0xF74): set by camera_set_selected_value; no code of the game reads it. */
extern u8 g_camera_selected_value;

/* ---- manager -------------------------------------------------------------------------------- */

/* Creates the manager, the game cameras and the live camera; the camera events go to exec_list, the
 * live camera HUD to disp_list. */
void camera_create(struct EventList* exec_list, struct EventList* disp_list);
/* Layout of two views for the next managers (0: top / bottom, 1: left / right). */
void camera_set_layout_2p(u8 layout);
u8 camera_get_layout_2p(void);
/* Layout of three views for the next managers (CAMERA_MODE_3P_*: 0..2, 3 and 4: with the live camera). */
void camera_set_layout_3p(u8 layout);
u8 camera_get_layout_3p(void);
/* Sets what the cameras follow (CAMERA_TYPE_*; `target`: the machine of a single game camera or of the
 * live camera) and starts the cameras of the resulting mode. Returns the previous type (-1: no manager). */
s8 camera_set_type(s8 type, s16 target);
/* Starts the cameras of the current mode again (keeps what the live camera shows). */
void camera_restart(void);
/* Number of views (1 for the fixed camera and the menu camera, 0: no manager). */
u8 camera_get_view_num(void);
/* The view being drawn (0 with the menu camera or no manager). */
u8 camera_get_current_view(void);
/* Before view `view` is drawn: viewport, scissor, view matrices (matrix B and the locked-cache work
 * area), the view frustum and the projection of its camera, then the machine sounds of the view. */
void camera_set_view(u8 view);
/* After the views: the viewport and scissor back to the whole screen (split screens only). */
void camera_reset_viewport(u8 view);
void camera_destroy(void);
/* CAMERA_MODE_* (-1: no manager). */
s8 camera_get_mode(void);
/* camera_get_view_kind of the current view. */
s32 camera_get_current_view_kind(void);
/* What view `view` shows: 0 the menu camera, 1 a game camera chasing its machine (or any game camera of
 * the live-camera modes), 2 the live camera, 3..6 a game camera of Camera.kind 1/2, 3, 4, 5 (-1: no
 * manager or another kind). */
s32 camera_get_view_kind(s32 view);
/* CAMERA_MGR_FLAG_STATE of the manager (0: no manager). */
u32 camera_get_state_mode(void);
/* The menu camera's update: main_rel 0xBD54 with CAMERA_STATE_FLAG_MTX, else 0xB870. */
void camera_state_update(void);
/* Loads the view of `state` into matrix A (and matrix B). */
void camera_state_load_view(CameraState* state);
/* Non-zero if the sphere is inside the view frustum of any view (pos NULL: the translation of matrix A). */
s32 camera_test_sphere(const Vec* pos, f32 radius);
/* Eye, previous eye, point looked at, up vector and matrix of the followed machine of view `view` (the
 * live camera's in the live-camera modes). */
void camera_get_eye(u8 view, Vec* out);
void camera_get_prev_eye(u8 view, Vec* out);
void camera_get_at(u8 view, Vec* out);
void camera_get_up(u8 view, Vec* out);
void camera_get_target_mtx(u8 view, Mtx dst);
/* The machine the current view follows (-1: none). */
s16 camera_get_current_target(void);
/* The machine of the live camera when the current view is the live camera's quarter
 * (CAMERA_MODE_3P_LIVE), else -1. */
s16 camera_get_live_view_target(void);
/* The machine view `view` follows (-1: none, the fixed camera, the menu camera). */
s16 camera_get_target(s32 view);
/* Debug: the 1P game camera follows the next / previous machine (D-pad right / left of controller 1). */
void camera_switch_target_dpad(void);
/* The machine of game camera 0. */
void camera_set_target(s16 car);
/* camera_get_view_flags of the current view. */
u32 camera_get_current_flags(void);
/* Flags of the camera of view `view` (CAMERA_FLAG_CUT, ...). */
u32 camera_get_view_flags(s32 view);
/* Marks a cut of the camera of view `view` (CAMERA_FLAG_CUT: the view jumped). */
void camera_set_cut(u8 view);
/* Non-zero if view `view` is a game camera chasing its machine (Camera.kind 0). */
s32 camera_is_chase_view(u8 view);
/* Non-zero in CAMERA_MODE_FIX. */
s32 camera_is_fix_mode(void);
/* Non-zero while the live camera shows a course camera / its scripted table (live-camera modes). */
s32 camera_is_live_course_shot(void);
s32 camera_is_live_table_shot(void);
/* Non-zero if a view follows machine `car`. */
s32 camera_is_car_watched(u8 car);
void camera_set_kind(u8 view, s16 kind);
/* Sets the zoom row of game camera `view`; going into the cockpit view (0) and out of it changes the
 * engine sound of the player (SE command 0xA500). */
void camera_set_zoom(u8 view, s16 zoom);
s16 camera_get_kind(u8 view);
s16 camera_get_zoom(u8 view);
/* Every view: the positional sound of the machines heard from the camera of the current view. */
void camera_sound_update(void);
/* The positional sound of the `car_num` machines heard from `eye` (at most `player_max` sound slots). */
void camera_sound_update_cars(const Vec* eye, u8 car_num, u8 player_max);
/* port: the byte that the original's address `orig` (main_rel .bss 0x6F524..0x6F59B) holds in
 * s_camera_car_dist, as the console's big-endian floats keep it (sound.c sound_car_counter), else NULL. */
u8* camera_car_dist_orig_byte(u32 orig);
/* Set-up of the modes of the camera types (camera_set_type). */
void camera_setup_player_mode(s8 type);
void camera_setup_live_mode(s8 type);
void camera_setup_fix_mode(s8 type);
/* The machine of game camera `view`. */
s16 camera_get_game_target(u8 view);
void camera_set_selected_value(u8 value);
/* Narrower field of view in wide screen (0: none, 1: x cos 30 degrees, 2: x 0.75); kept between managers. */
void camera_set_wide_fov_mode(u8 mode);
/* Size of the current view / view `view` as a fraction of the screen (1: found, -1: no manager). */
s32 camera_get_current_view_size(f32* width, f32* height);
s32 camera_get_view_size(s32 view, f32* width, f32* height);
/* Shakes the live camera: adds `impulse` to the shake velocity, for `frames` frames (negative: endless). */
void live_camera_set_shake(s32 frames, const Vec* impulse);
void live_camera_stop_shake(void);
/* Shakes game camera `view` if it follows machine `car` (else stops its shake). */
void game_camera_set_shake(s16 view, s16 car, s32 frames, const Vec* impulse);
void game_camera_stop_shake(s16 view);
/* Starts game camera 0 again (main_rel 0x8D08 with the aspect of the screen). */
void camera_init_main(void);
struct LiveCamera* camera_get_live_camera(void);
Camera* camera_get_game_cameras(void);
/* The keys of the zoom row of `cam` (the pilot's seat in the cockpit view). */
void camera_get_zoom_keys(const Camera* cam, CameraZoomKey keys[CAMERA_ZOOM_KEY_NUM]);

/* ---- menu camera (CameraState) ----------------------------------------------------------------- */

/* Sets the menu camera (eye, point looked at, roll, field of view) and resets its debug tools. */
void camera_state_set(const Vec* eye, const Vec* at, s16 roll, f32 fovy);
/* Sets eye, point looked at and roll of the menu camera. */
void camera_state_set_eye_at(const Vec* eye, const Vec* at, s16 roll);
/* Alpha and scale of the debug marker drawn at the point the menu camera looks at. */
void camera_state_set_marker(f32 alpha, f32 scale);
/* The update of the menu camera: its debug controls (controller 1) or the camera editor. */
void camera_state_update_pad(void);
/* Debug drawing of the menu camera: the camera editor and the marker (not called by the game). */
void camera_state_draw_debug(void);
/* The menu camera. */
CameraState* camera_get_state(void);
/* Addresses of the coordinates of its eye and of the point it looks at (not called by the game). */
f32* camera_state_get_eye_x(void);
f32* camera_state_get_eye_y(void);
f32* camera_state_get_eye_z(void);
f32* camera_state_get_at_x(void);
f32* camera_state_get_at_y(void);
f32* camera_state_get_at_z(void);
/* Address of the distance from its eye to the point it looks at (not called by the game). */
f32* camera_state_get_distance(void);
/* The view matrix of the line camera (CAMERA_STATE_FLAG_MTX). */
MtxPtr camera_state_get_view_mtx(void);
/* Non-zero while the camera editor is open. */
u8 camera_editor_is_open(void);
/* The debug controls of the menu camera (controller 1) and its marker on / off. */
void camera_state_debug_on(void);
void camera_state_debug_off(void);
/* Non-zero while controller 1 moves the menu camera. */
u8 camera_state_is_pad_on(void);

#endif
