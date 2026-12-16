/* camera.c - the camera manager of a scene (main.rel): game cameras, the live camera and the fixed camera,
 * the split-screen views, camera shakes and the positional sound of the machines heard from the camera of
 * the view being drawn. See camera.h. */
/* Subsystem document: docs/game/cameras.md */
/* clang-format off */
#include "game.h"
#include "main/camera.h"
#include "dol/gxutil.h"
#include "dol/lcmem.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/msl_stdlib.h"
#include "dol/sasnd.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bg_for.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/get_line.h"
#include "main/live_camera.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/replay.h"
#include "main/screen_effect.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/stcoli.h"
/* clang-format on */

/* Event levels of the camera events. */
#define CAMERA_EVENT_LEVEL_CAMERA 0x14 /* "GameCameraExec", "LiveCameraExec", "FixCameraExec" */
#define CAMERA_EVENT_LEVEL_EXEC 0x15   /* "CameraExec" */
#define CAMERA_EVENT_LEVEL_DISP 0x18   /* "CameraDisp" */

/* The machine sounds test three Car flags3 bits (car_get_flags3, car.h): CAR_FLAG3_DIRT sends the machine's
 * sound to SE slot 4 too, CAR_FLAG3_DAMAGE to SE slot 5, CAR_FLAG3_JUMP_PLATE plays SE 0xA90A0700 above
 * CAMERA_SPEED_SE_MIN. */
/* Speed above which the machines on a jump plate (CAR_FLAG3_JUMP_PLATE) play their SE. */
#define CAMERA_SPEED_SE_MIN 850.0f
/* Machines (s_camera_car_dist / s_camera_car_order). */
#define CAMERA_CAR_NUM SOUND_CAR_NUM
/* g_debug_flags bits 0x40000000 and 0x10000000 (see alloc.h): the camera shakes do not move. */
#define CAMERA_DEBUG_FREEZE 0x50000000u
/* The last row of the camera editor (camera_editor_draw). */
#define CAMERA_EDITOR_ROW_LAST 38
/* Course (GameSettings.course) with the other pitch of the tube sound. */
#define CAMERA_COURSE_TUBE_PITCH_ALT 13

/* ---- .data -------------------------------------------------------------------------------------------- */

/* 0x32F0 (strings 0x32A8-0x32EF): not used. */
const char* const g_camera_event_names[CAMERA_EVENT_NAME_NUM] = {
    "OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT", "SIDEBYSIDE", "START", "GOAL", "LAP",
};

/* 0x3310: the camera of CAMERA_TYPE_FIX (bg_for.c's g_fix_camera). */
static FixCamera* s_fix_camera = &g_fix_camera;

/* 0x3314: layout of three views for the next managers (camera_set_layout_3p). */
static u8 s_camera_layout_3p = 3;

/* 0x35C8: volume of the other machines heard in the extra sound slots, by slot. */
static const f32 s_camera_sound_volume_scale[8] = {1.0f, 1.0f, 0.8f, 0.7f, 0.4f, 0.3f, 0.2f, 0.1f};

/* 0x36EC: the keys of the zoom rows (Camera.zoom; camera_get_zoom_keys). The dtk object s_camera_zoom_keys
 * is 0x2CC bytes: this table is its first 0xD8 bytes, then come s_camera_views (0x37C4) and the messages of
 * the camera event about a camera that is not finite (0x3944-0x39B7, string literals in game_camera_exec). */
static const CameraZoomKey s_camera_zoom_keys[CAMERA_ZOOM_NUM][CAMERA_ZOOM_KEY_NUM] = {
    {{1.5f, 0.0f, -0xD4, {0}}, {1.5f, 0.0f, -0xD4, {0}}, {1.5f, 0.0f, 0x1AAA, {0}}},
    {{2.94f, 7.19f, -0x811, {0}}, {4.0f, 5.0f, -0x600, {0}}, {3.24f, 8.92f, 0x900, {0}}},
    {{7.6f, 12.3f, -0xE00, {0}}, {8.8f, 5.9f, -0x1100, {0}}, {4.1f, 9.0f, 0x1000, {0}}},
    {{12.5f, 14.69f, -0x11F8, {0}}, {12.5f, 14.69f, -0x11F8, {0}}, {8.5f, 21.0f, 0x1300, {0}}},
    {{1.5f, 6.0f, -0x322, {0}}, {1.8f, 4.3f, 0x66, {0}}, {2.3f, 7.0f, 0x1105, {0}}},
    {{6.0f, 10.0f, -0xB07, {0}}, {6.0f, 10.3f, -0x2F8, {0}}, {4.57f, 15.07f, 0x1105, {0}}},
};

/* 0x37C4 (inside the dtk object s_camera_zoom_keys): the fixed views of CAMERA_KIND_VIEWS (Camera.zoom). */
static const CameraFixedView s_camera_views[CAMERA_VIEW_KEY_NUM] = {
    {{0.5f, 1.5f, 5.0f}, {0.5f, 1.5f, 0.0f}, 0x2000, {0}, 0},
    {{-0.5f, 1.5f, 5.0f}, {-0.5f, 1.5f, 0.0f}, -0x2000, {0}, 0},
    {{4.0f, 10.0f, -13.0f}, {0.0f, 0.2f, 13.0f}, 0x1555, {0}, 0},
    {{-4.0f, 10.0f, -13.0f}, {0.0f, 0.2f, 13.0f}, -0x1555, {0}, 0},
    {{4.0f, 0.5f, 5.0f}, {0.0f, 0.9f, 0.0f}, 0xE38, {0}, 0},
    {{-4.0f, 0.5f, 5.0f}, {-0.0f, 0.9f, 0.0f}, -0xE38, {0}, 0},
    {{8.0f, 3.0f, -5.0f}, {0.0f, 2.0f, 0.0f}, 0, {0}, 0},
    {{-8.0f, 3.0f, -5.0f}, {0.0f, 2.0f, 0.0f}, 0, {0}, 0},
    {{-2.5f, 2.0f, 8.0f}, {-1.0f, 1.8f, -1.0f}, 0, {0}, 0},
    {{2.5f, 2.0f, 8.0f}, {1.0f, 1.8f, -1.0f}, 0, {0}, 0},
    {{-1.5f, 2.0f, -3.8f}, {0.2f, 1.6f, 0.0f}, 0, {0}, 0},
    {{1.5f, 2.0f, -3.8f}, {-0.2f, 1.6f, 0.0f}, 0, {0}, 0},
};

/* 0x3A2C: the scripted moves of CAMERA_KIND_KEYS (Camera.zoom = the move). */
#define CAMERA_KEY_NUM 5
/* clang-format off */
static const CameraKey s_camera_keys[CAMERA_KEY_NUM] = {
    {57, 0.01f,
     {0.0f, {-2.341f, 0.694f, -4.335f}, {8.533f, 1.024f, 14.523f}, 35.0f, 0, {0}},
     {0.0f, {-3.513f, 2.371f, -3.625f}, {11.141f, -4.845f, 11.095f}, 41.0f, 0, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {82, 0.043f,
     {0.0f, {1.79f, 0.731f, -3.236f}, {-0.028f, 1.011f, 0.12f}, 75.0f, -0x1800, {0}},
     {0.0f, {1.971f, 4.075f, 2.274f}, {-1.087f, -1.77f, -0.117f}, 47.0f, 0, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {47, 0.01f,
     {0.0f, {-7.889f, 1.998f, -6.905f}, {3.096f, 1.195f, 2.176f}, 96.0f, -0x2000, {0}},
     {0.0f, {-3.131f, 0.747f, -2.232f}, {3.096f, 1.195f, 2.176f}, 61.0f, 0x1000, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {48, 0.079f,
     {0.0f, {6.808f, 10.837f, -12.734f}, {-1.771f, 0.822f, -0.011f}, 49.0f, -0x2800, {0}},
     {0.0f, {2.098f, 0.294f, 3.707f}, {0.305f, 0.852f, 0.384f}, 69.0f, 0, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {500, 0.013f,
     {0.0f, {-2.243f, 2.682f, 53.967f}, {1.904f, -5.061f, -3.885f}, 55.0f, -0x800, {0}},
     {0.0f, {-2.307f, 5.393f, -40.837f}, {0.123f, 0.406f, 1.485f}, 80.0f, 0x800, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
};
/* clang-format on */

/* 0x3BD0: the scripted moves of CAMERA_KIND_KEYS in the winning module (g_game_mode MD_WINNING). */
#define CAMERA_KEY_WINNING_NUM 14
/* clang-format off */
static const CameraKey s_camera_keys_winning[CAMERA_KEY_WINNING_NUM] = {
    {523, 0.01f,
     {0.0f, {0.215f, 3.702f, -107.092f}, {0.057f, 1.755f, 0.48f}, 55.0f, 0, {0}},
     {0.0f, {0.07f, 6.867f, -9.32f}, {0.05f, -0.314f, 2.314f}, 39.0f, 0, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {177, 0.01f,
     {0.0f, {1.013f, 5.241f, -19.046f}, {0.247f, 0.923f, 2.92f}, 71.0f, 0x6000, {0}},
     {0.0f, {-2.916f, 1.193f, -3.099f}, {3.089f, 1.073f, 1.95f}, 75.0f, 0x1000, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {345, 0.029f,
     {0.0f, {-11.314f, 4.044f, 8.687f}, {3.563f, 1.018f, -2.626f}, 80.0f, 0, {0}},
     {0.0f, {-3.851f, 7.992f, -1.417f}, {0.71f, -1.73f, 3.707f}, 55.0f, 0, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {174, 0.012f,
     {0.0f, {5.109f, 5.262f, -5.458f}, {0.845f, 0.437f, 2.336f}, 42.0f, 0, {0}},
     {0.0f, {-4.503f, 1.97f, -4.151f}, {1.644f, 0.061f, 1.493f}, 38.0f, -0x800, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {174, 0.01f,
     {0.0f, {-1.399f, 2.157f, -5.131f}, {-0.285f, 1.977f, 1.059f}, 49.0f, 0x1000, {0}},
     {0.0f, {-1.399f, 2.157f, -5.131f}, {-0.285f, 1.977f, 1.059f}, 49.0f, 0x1000, {0}},
     CAMERA_KEY_MODE_NORMAL, {0}},
    {173, 0.019f,
     {0.0f, {3.042f, 6.621f, 12.99f}, {0.274f, 0.166f, 3.781f}, 54.9f, -0x17CF, {0}},
     {0.0f, {-4.379f, 0.363f, 13.027f}, {-0.45f, 2.0f, 3.187f}, 46.9f, -0x17CF, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {174, 0.018f,
     {0.0f, {-4.86f, 5.473f, -12.329f}, {9.453f, -8.119f, 27.99f}, 55.0f, -0x3000, {0}},
     {0.0f, {0.638f, 2.55f, -8.823f}, {-4.77f, 6.595f, 31.603f}, 55.0f, 0x800, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {177, 0.019f,
     {0.0f, {-10.388f, 6.435f, 8.505f}, {1.297f, -0.952f, 2.291f}, 37.0f, 0x800, {0}},
     {0.0f, {-2.47f, 2.691f, -2.735f}, {2.019f, -0.493f, 1.712f}, 62.0f, 0, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {208, 0.025f,
     {0.0f, {-9.704f, 8.325f, 29.533f}, {0.997f, 1.847f, -0.79f}, 55.0f, 0x20C0, {0}},
     {0.0f, {3.359f, 1.546f, 15.076f}, {-1.407f, 4.971f, -1.743f}, 55.0f, -0x1000, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {300, 0.03f,
     {0.0f, {7.615f, 4.833f, 16.661f}, {1.411f, 2.023f, -0.448f}, 55.0f, 0, {0}},
     {0.0f, {-3.686f, 11.143f, -69.873f}, {-2.16f, 8.372f, 10.775f}, 42.0f, 0x800, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
    {200, 0.017f,
     {0.0f, {-1.381f, 7.294f, 22.1f}, {-0.271f, 2.383f, 4.848f}, 55.0f, 0x1000, {0}},
     {0.0f, {2.828f, 1.076f, 11.989f}, {-0.165f, 3.551f, 4.99f}, 75.0f, -0x1800, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {173, 0.013f,
     {0.0f, {2.133f, 1.224f, -4.659f}, {-0.756f, 2.553f, 3.824f}, 57.0f, -0x800, {0}},
     {0.0f, {2.833f, 1.224f, -4.659f}, {-0.756f, 2.553f, 3.824f}, 57.0f, -0x800, {0}},
     CAMERA_KEY_MODE_NORMAL, {0}},
    {194, 0.012f,
     {0.0f, {5.109f, 5.262f, -5.458f}, {0.845f, 0.437f, 2.336f}, 42.0f, 0, {0}},
     {0.0f, {-4.503f, 1.97f, -4.151f}, {1.644f, 0.061f, 1.493f}, 38.0f, -0x800, {0}},
     CAMERA_KEY_MODE_EASE_OUT, {0}},
    {318, 0.006f,
     {0.0f, {3.707f, 1.602f, 2.949f}, {-5.25f, 0.955f, -3.083f}, 66.0f, -0x2000, {0}},
     {0.0f, {2.629f, 1.814f, -3.274f}, {-4.068f, -0.256f, 4.691f}, 55.0f, 0x800, {0}},
     CAMERA_KEY_MODE_EASE_IN_OUT, {0}},
};
/* clang-format on */

/* 0x4068: pitch of the line camera (C stick y of controller 1; camera_state_update_line). */
static s16 s_camera_line_pitch = -0x1000;
/* 0x406A: where the camera editor's text is (0..15: column % 4 and row / 4 of a grid of 150 x 60). */
static u8 s_camera_editor_pos = 9;
/* 0x406B: the row of the camera editor's cursor (0..CAMERA_EDITOR_ROW_LAST). */
static u8 s_camera_editor_cursor = 3;

/* ---- .bss --------------------------------------------------------------------------------------------- */

/* 0xF68 */ static CameraManager* s_camera_mgr;
/* 0xF6C: CAMERA_GAME_NUM game cameras */
static Camera* s_game_cameras;
/* 0xF70 */ static LiveCamera* s_live_camera;
/* 0xF74: set by camera_set_selected_value, not read by the game. */
u8 g_camera_selected_value;
/* 0xF75: camera_set_wide_fov_mode */
static u8 s_camera_wide_fov_mode;
/* 0xF76: layout of two views for the next managers (camera_set_layout_2p). */
static u8 s_camera_layout_2p;
/* 0xF78 (first word of the 0x90-byte dtk object s_camera_cockpit_se): the cockpit view changed the engine sound
 * of a player (camera_set_zoom). */
static s32 s_camera_cockpit_se;
/* 0xF7C (inside s_camera_cockpit_se): machines of the scene (camera_setup_live_mode). */
static s8 s_camera_car_num;
/* 0x1008: moves of the current table of CAMERA_KIND_KEYS (CAMERA_KEY_NUM or CAMERA_KEY_WINNING_NUM). */
static s16 s_camera_key_num;
/* 0x1010: sideways offset of the line camera (C stick x of controller 1; camera_state_update_line). */
static f32 s_camera_line_x;
/* 0x1014: the camera editor is open (debug; nothing in the game opens it). */
static u8 s_camera_editor_open;
/* 0x1015: the camera editor plays its key (camera_editor_preview_update). */
static u8 s_camera_editor_playing;
/* 0x1018: the look-at camera of the menu modules (camera_get_state). */
static CameraState s_camera_state;
/* 0x103C: distance from its eye to the point it looks at. */
static f32 s_camera_state_distance;
/* 0x1040, 0x1044: alpha and scale of the debug marker at the point looked at (camera_state_set_marker). */
static f32 s_camera_marker_alpha;
static f32 s_camera_marker_scale;
/* 0x1048: the marker is drawn (X toggles it; camera_state_draw_debug). */
static u8 s_camera_marker_visible;
/* 0x1049: controller 1 moves the menu camera (camera_state_update_pad). */
static u8 s_camera_state_pad;
/* 0x104C (first 0x10 bytes of the dtk object): the key of the camera editor. */
static CameraEditorKey s_camera_editor;
/* 0x105C (rest of the dtk object s_camera_editor): orientation of the line camera (camera_state_update_line). */
static Mtx s_camera_line_mtx;
/* 0x108C: view matrix of the line camera (CAMERA_STATE_FLAG_MTX; main_rel 0xD9D8 returns it). */
static Mtx s_camera_state_view_mtx;
/* 0x10C0: the EASE_IN_OUT preview of the camera editor. */
static CameraEase s_camera_editor_ease;
/* 0x10D8: the camera editor's cameras A and B, and the menu camera before a preview (the 4 bytes after them,
 * 0x1144, are only compared by address in camera_editor_draw). */
static CameraState s_camera_editor_slots[3];
/* 0x6F520: the lap of the machine of each view (camera_sound_update_cars; not read). */
static u8 s_camera_lap[CAMERA_VIEW_NUM];
/* 0x6F524: squared distance of each machine from the camera (camera_sound_update_cars). */
static f32 s_camera_car_dist[CAMERA_CAR_NUM];
/* 0x6F59C (0x24 bytes): the machines sorted near to far. */
static u8 s_camera_car_order[CAMERA_CAR_NUM];

/* port: psq_st through GQR2 (u8, set by mathutil_init): clamped to 0..255, then truncated. */
static u8 camera_quantize_u8(f32 x) {
    if (!(x > 0.0f)) {
        return 0;
    }
    if (x >= 255.0f) {
        return 255;
    }
    return (u8)x;
}

/* The view matrix of the previous view: the start of the locked-cache work area (console g_lc_work + 0). */
static inline MtxPtr camera_lc_view_mtx(void) { return *(Mtx*)g_lc_work; }

/* Sets the translation of matrix A (the console stores to 0xE000000C/1C/2C after loading a rotation). */
static inline void camera_mtxA_set_translation(const Vec* v) {
    MathutilScratch* scratch = mathutil_scratch();

    scratch->mtxa[0][3] = v->x;
    scratch->mtxa[1][3] = v->y;
    scratch->mtxa[2][3] = v->z;
}

/* The point `dist` along the z axis of matrix A from its translation (inlined multiply-adds). */
static inline void camera_mtxA_get_point_z(Vec* out, f32 dist) {
    MathutilScratch* scratch = mathutil_scratch();

    out->x = ppc_fmadds(scratch->mtxa[0][2], dist, scratch->mtxa[0][3]);
    out->y = ppc_fmadds(scratch->mtxa[1][2], dist, scratch->mtxa[1][3]);
    out->z = ppc_fmadds(scratch->mtxa[2][2], dist, scratch->mtxa[2][3]);
}

/* Event "LiveCameraExec": the update of the live camera the event passes (port: an adapter, because calling
 * live_camera_update(LiveCamera*) through an EventFunc pointer would be undefined behaviour in C). */
static void camera_live_camera_exec(void* arg) { live_camera_update((LiveCamera*)arg); }

static void camera_exec(void* arg);
static void camera_disp(void* arg);
static int camera_sound_compare_dist(const void* a, const void* b);
static void game_camera_init(Camera* cam, f32 aspect);
static void game_camera_exec(void* arg);
static f32 game_camera_measure_rise(Camera* cam);
static void game_camera_update_kind(Camera* cam);
static void game_camera_update_zoom(Camera* cam);
static void camera_get_position_delta(u8 car, Vec* out);
static void game_camera_keys_start(Camera* cam);
static void game_camera_keys_update(Camera* cam);
static void game_camera_keys_set(Camera* cam);
static void game_camera_keys_move(Camera* cam);
static f32 game_camera_course_facing(Car* car);
static void game_camera_apply_shake(Camera* cam);
static void camera_state_update_line(void);
static void camera_editor_update(void);
static void camera_editor_draw(void);

/* Creates the scene's camera manager, its CAMERA_GAME_NUM game cameras and the live camera, each zeroed (OSPanic when
 * one is still there); stores `exec_list`, `disp_list` and the layouts last set (s_camera_layout_2p / _3p), adds
 * "CameraExec" and "CameraDisp" to them, then builds the replay music list (live_camera_bgm_init). Callers:
 * car_colchg_prolog, customize_prolog, game_setup_racers, sel_prolog, winning_setup. */
/* @orig main_rel 0x00005124 */
void camera_create(EventList* exec_list, EventList* disp_list) {
    if (s_camera_mgr != NULL) {
        OSPanic("camera.c", 0x69, "camera manager has already active. by teramoto\n");
    }
    /* port: sizeof instead of the console sizes (0x78, 0x7F0, 0x1E0) */
    s_camera_mgr = alloc_malloc(g_main_heap, sizeof(CameraManager), "camera.c", 0x6B);
    lcmem_fill(s_camera_mgr, 0, sizeof(CameraManager));
    if (s_game_cameras != NULL) {
        OSPanic("camera.c", 0x70, "game_camera has already active. by teramoto\n");
    }
    s_game_cameras = alloc_malloc(g_main_heap, sizeof(Camera) * CAMERA_GAME_NUM, "camera.c", 0x72);
    lcmem_fill(s_game_cameras, 0, sizeof(Camera) * CAMERA_GAME_NUM);
    if (s_live_camera != NULL) {
        OSPanic("camera.c", 0x78, "live_camera has already active. by teramoto\n");
    }
    s_live_camera = alloc_malloc(g_main_heap, sizeof(LiveCamera), "camera.c", 0x7A);
    lcmem_fill(s_live_camera, 0, sizeof(LiveCamera));
    s_camera_mgr->exec_list = exec_list;
    s_camera_mgr->disp_list = disp_list;
    s_camera_mgr->layout_2p = s_camera_layout_2p;
    s_camera_mgr->layout_3p = s_camera_layout_3p;
    event_set_list(s_camera_mgr->exec_list);
    s_camera_mgr->exec_event = event_add("CameraExec", camera_exec, NULL, CAMERA_EVENT_LEVEL_EXEC);
    event_set_list(s_camera_mgr->disp_list);
    s_camera_mgr->disp_event = event_add("CameraDisp", camera_disp, NULL, CAMERA_EVENT_LEVEL_DISP);
    live_camera_bgm_init();
}

/* Sets the layout of two views for the next managers (s_camera_layout_2p) and in the current one if there is one
 * (0: top / bottom, 1: left / right; camera_setup_player_mode). Caller: sel_setup_race. */
/* @orig main_rel 0x000052E0 */
void camera_set_layout_2p(u8 layout) {
    s_camera_layout_2p = layout;
    if (s_camera_mgr != NULL) {
        s_camera_mgr->layout_2p = layout;
    }
}

/* The current manager's layout of two views (0 without a manager). Caller: bg_san_init. */
/* @orig main_rel 0x00005300 */
u8 camera_get_layout_2p(void) {
    u8 layout;

    if (s_camera_mgr != NULL) {
        layout = s_camera_mgr->layout_2p;
    } else {
        layout = 0;
    }
    return layout;
}

/* Sets the layout of three views for the next managers (s_camera_layout_3p) and in the current one if there is one
 * (0..2: CAMERA_MODE_3P_TOP, _3P_TOP_P2, _3P_BOTTOM; 3 and 4: CAMERA_MODE_3P_LIVE; camera_setup_player_mode).
 * Caller: sel_setup_race. */
/* @orig main_rel 0x00005328 */
void camera_set_layout_3p(u8 layout) {
    s_camera_layout_3p = layout;
    if (s_camera_mgr != NULL) {
        s_camera_mgr->layout_3p = layout;
    }
}

/* The current manager's layout of three views (0 without a manager). Callers: hud_draw_split_view,
 * stage_draw_map_screens. */
/* @orig main_rel 0x00005348 */
u8 camera_get_layout_3p(void) {
    u8 layout;

    if (s_camera_mgr != NULL) {
        layout = s_camera_mgr->layout_3p;
    } else {
        layout = 0;
    }
    return layout;
}

/* Switches the scene to camera type `type` (CAMERA_TYPE_*): kills the events of the type before, sets up the mode
 * (camera_setup_player_mode, _live_mode or _fix_mode), starts the mode's game cameras (in CAMERA_MODE_1P following
 * machine `target`) and its live camera (following `target`, or with CAMERA_TYPE_LIVE_TABLE playing its scripted
 * table with no machine). Returns the type before, -1 without a manager. */
/* @orig main_rel 0x00005370 */
s8 camera_set_type(s8 type, s16 target) {
    EventList* prev_list;
    s8 prev_type;
    u32 game_num;
    u32 live_num;
    u32 i;
    Camera* cam;
    f32 aspect;
    s32 id;

    game_num = 0;
    live_num = 0;
    if (s_camera_mgr == NULL) {
        return -1;
    }
    prev_list = event_get_list();
    car_get_num();
    prev_type = s_camera_mgr->type;
    s_camera_mgr->type = type;

    /* Kill the exec and disp events of the type before. */
    event_set_list(s_camera_mgr->exec_list);
    for (i = 0; i < (u32)s_camera_mgr->exec_event_num; i++) {
        event_kill(s_camera_mgr->exec_events[i]);
    }
    s_camera_mgr->exec_event_num = 0;
    event_set_list(s_camera_mgr->disp_list);
    for (i = 0; i < (u32)s_camera_mgr->disp_event_num; i++) {
        event_kill(s_camera_mgr->disp_events[i]);
    }
    s_camera_mgr->disp_event_num = 0;

    switch (type) {
        case CAMERA_TYPE_PLAYER:
            camera_setup_player_mode(type);
            break;
        case CAMERA_TYPE_LIVE:
        case CAMERA_TYPE_LIVE_PIP:
        case CAMERA_TYPE_LIVE_TABLE:
            camera_setup_live_mode(type);
            break;
        case CAMERA_TYPE_FIX:
            camera_setup_fix_mode(type);
            break;
    }

    /* Game and live cameras of the mode; view_num is their sum. */
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_1P:
            game_num = 1;
            break;
        case CAMERA_MODE_2P_TOP_BOTTOM:
        case CAMERA_MODE_2P_LEFT_RIGHT:
            game_num = 2;
            break;
        case CAMERA_MODE_3P_TOP:
        case CAMERA_MODE_3P_TOP_P2:
        case CAMERA_MODE_3P_BOTTOM:
        case CAMERA_MODE_3P_QUARTERS:
            game_num = 3;
            break;
        case CAMERA_MODE_3P_LIVE:
            game_num = 3;
            live_num = 1;
            break;
        case CAMERA_MODE_4P:
            game_num = 4;
            break;
        case CAMERA_MODE_LIVE:
            live_num = 1;
            break;
        case CAMERA_MODE_LIVE_PIP:
            game_num = 1;
            live_num = 1;
            break;
        case CAMERA_MODE_FIX:
            game_num = 0;
            live_num = 0;
            break;
    }
    s_camera_mgr->view_num = game_num + live_num;

    /* Game cameras: the screen's aspect, doubled for the views that are a top or bottom half and halved for the
     * left / right halves, each with a "GameCameraExec" event. */
    cam = s_game_cameras;
    for (i = 0; i < game_num; i++, cam++) {
        aspect = prog_get_aspect();
        if (s_camera_mgr->mode == CAMERA_MODE_2P_TOP_BOTTOM || (i == 0 && s_camera_mgr->mode == CAMERA_MODE_3P_TOP) ||
            (i == 1 && s_camera_mgr->mode == CAMERA_MODE_3P_TOP_P2) ||
            (i == 2 && s_camera_mgr->mode == CAMERA_MODE_3P_BOTTOM)) {
            aspect = aspect * 2.0;
        }
        if (s_camera_mgr->mode == CAMERA_MODE_2P_LEFT_RIGHT) {
            aspect = aspect * 0.5;
        }
        if (s_camera_mgr->mode == CAMERA_MODE_1P) {
            cam->target = target;
        }
        game_camera_init(cam, aspect);
        event_set_list(s_camera_mgr->exec_list);
        id = event_add("GameCameraExec", game_camera_exec, cam, CAMERA_EVENT_LEVEL_CAMERA);
        s_camera_mgr->exec_events[s_camera_mgr->exec_event_num++] = id;
    }

    /* The live camera, with a "LiveCameraExec" event. */
    if (live_num != 0) {
        aspect = prog_get_aspect();
        if (type == CAMERA_TYPE_LIVE_TABLE) {
            live_camera_init(s_live_camera, -1, 1, aspect);
        } else {
            live_camera_init(s_live_camera, target, 0, aspect);
        }
        event_set_list(s_camera_mgr->exec_list);
        /* port: through camera_live_camera_exec (the original registers live_camera_update itself) */
        id = event_add("LiveCameraExec", camera_live_camera_exec, s_live_camera, CAMERA_EVENT_LEVEL_CAMERA);
        s_camera_mgr->exec_events[s_camera_mgr->exec_event_num++] = id;
    }
    event_set_list(prev_list);
    return prev_type;
}

/* Starts the cameras of the current mode again: each game camera from its start (game_camera_init with the aspect
 * of camera_set_type, shake stopped) and the live camera from live_camera_init keeping its mode, view, type, shot,
 * machines and next type and shot, then its type's init again (live_camera_restart_type). Needs a manager (no
 * test). Callers: game_reset_race, live_camera_switch_target. */
/* @orig main_rel 0x000056B8 */
void camera_restart(void) {
    u32 game_num;
    u32 live_num;
    u8 i;
    Camera* cam;
    f32 aspect;
    LiveCamera saved;

    game_num = 0;
    live_num = 0;
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_1P:
            game_num = 1;
            break;
        case CAMERA_MODE_2P_TOP_BOTTOM:
        case CAMERA_MODE_2P_LEFT_RIGHT:
            game_num = 2;
            break;
        case CAMERA_MODE_3P_TOP:
        case CAMERA_MODE_3P_TOP_P2:
        case CAMERA_MODE_3P_BOTTOM:
        case CAMERA_MODE_3P_QUARTERS:
            game_num = 3;
            break;
        case CAMERA_MODE_3P_LIVE:
            game_num = 3;
            live_num = 1;
            break;
        case CAMERA_MODE_4P:
            game_num = 4;
            break;
        case CAMERA_MODE_LIVE:
            live_num = 1;
            break;
        case CAMERA_MODE_LIVE_PIP:
            game_num = 1;
            live_num = 1;
            break;
        case CAMERA_MODE_FIX:
            game_num = 0;
            live_num = 0;
            break;
    }

    /* Game cameras: the aspects of camera_set_type. */
    cam = s_game_cameras;
    for (i = 0; i < game_num; i++, cam++) {
        aspect = prog_get_aspect();
        if (s_camera_mgr->mode == CAMERA_MODE_2P_TOP_BOTTOM || (i == 0 && s_camera_mgr->mode == CAMERA_MODE_3P_TOP) ||
            (i == 1 && s_camera_mgr->mode == CAMERA_MODE_3P_TOP_P2) ||
            (i == 2 && s_camera_mgr->mode == CAMERA_MODE_3P_BOTTOM)) {
            aspect = aspect * 2.0;
        }
        if (s_camera_mgr->mode == CAMERA_MODE_2P_LEFT_RIGHT) {
            aspect = aspect * 0.5;
        }
        game_camera_init(cam, aspect);
        game_camera_stop_shake(i);
    }

    /* The live camera: start again, then put the kept fields back. */
    if (live_num != 0) {
        aspect = prog_get_aspect();
        saved = *s_live_camera;
        live_camera_init(s_live_camera, 0, 0, aspect);
        s_live_camera->mode = saved.mode;
        s_live_camera->view = saved.view;
        s_live_camera->type = saved.type;
        s_live_camera->shot = saved.shot;
        s_live_camera->target = saved.target;
        s_live_camera->selected_target = saved.selected_target;
        s_live_camera->next_type = saved.next_type;
        s_live_camera->next_shot = saved.next_shot;
        live_camera_restart_type(s_live_camera);
    }
}

/* Number of views of the scene: 0 without a manager, 1 in CAMERA_MODE_FIX and with CAMERA_MGR_FLAG_STATE, else
 * view_num (camera_set_type). */
/* @orig main_rel 0x000058C4 */
u8 camera_get_view_num(void) {
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (s_camera_mgr->mode == CAMERA_MODE_FIX) {
        return 1;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 1;
    }
    return s_camera_mgr->view_num;
}

/* The view camera_set_view set last (CameraManager.current_view); 0 without a manager and with
 * CAMERA_MGR_FLAG_STATE. */
/* @orig main_rel 0x00005910 */
u8 camera_get_current_view(void) {
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 0;
    }
    return s_camera_mgr->current_view;
}

/* Makes `view` the view being drawn (CameraManager.current_view): its viewport and scissor, its camera's view matrix,
 * frustum and projection, then the camera sounds (camera_sound_update). Does nothing in CAMERA_MODE_FIX; with
 * CAMERA_MGR_FLAG_STATE it loads the menu camera (camera_get_state) instead, without viewport, scissor or sounds.
 * For example game_draw sets each of its views with it before that view's draws. */
/* @orig main_rel 0x00005948 */
void camera_set_view(u8 view) {
    CameraState* state;
    S16Vec rot;
    f32 fb_width;
    f32 fb_height;
    /* port: the original leaves the view rectangle undefined after a wrong mode or view (it stops in
     * OSPanic there) */
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 width = 0.0f;
    f32 height = 0.0f;
    f32 near_z = 0.0f;
    f32 far_z = 0.0f;
    f32 fovy;
    f32 aspect;
    f32 z_near;
    MtxPtr prev_view_mtx;
    MtxPtr view_mtx;
    Vec* eye;
    ViewFrustum* frustum;
    Camera* cam;

    if (s_camera_mgr->mode == CAMERA_MODE_FIX) {
        return;
    }
    s_camera_mgr->current_view = view;
    /* CAMERA_MGR_FLAG_STATE: the menu camera's view (camera_state_load_view), frustum and projection; no viewport. */
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        mathutil_mtx_copy(mathutil_scratch()->mtxb, camera_lc_view_mtx());
        state = camera_get_state();
        camera_state_load_view(state);
        mathutil_mtxA_to_euler(&rot);
        view_frustum_set(&state->eye, &rot, state->fovy, prog_get_aspect(), 0.0f, 0.0f);
        view_frustum_port_set_display(prog_port_wide_factor()); /* port: ultrawide (font.h) */
        prog_set_perspective(state->fovy, prog_get_aspect(), 0.1f, 90000.0f);
        return;
    }

    /* The view's rectangle as fractions of the frame buffer (x, y: its top left corner; width, height) and its depth
     * range near_z..far_z, by view and mode. */
    fb_width = (f32)video_get_fb_width();
    fb_height = (f32)video_get_xfb_height();
    switch (view) {
        case 0:
            switch (s_camera_mgr->mode) {
                case CAMERA_MODE_2P_TOP_BOTTOM:
                case CAMERA_MODE_3P_TOP:
                    y = 0.0f;
                    width = 1.0f;
                    height = 0.5f;
                    x = 0.0f;
                    s_camera_mgr->view_size[0].width = width;
                    near_z = 0.0f;
                    s_camera_mgr->view_size[0].height = height;
                    break;
                case CAMERA_MODE_2P_LEFT_RIGHT:
                    width = 0.5f;
                    y = 0.0f;
                    height = 1.0f;
                    x = 0.0f;
                    near_z = 0.0f;
                    break;
                case CAMERA_MODE_3P_TOP_P2:
                    y = 0.5f;
                    x = 0.0f;
                    height = 0.5f;
                    near_z = 0.0f;
                    width = 0.5f;
                    break;
                case CAMERA_MODE_3P_BOTTOM:
                case CAMERA_MODE_3P_LIVE:
                case CAMERA_MODE_3P_QUARTERS:
                case CAMERA_MODE_4P:
                    y = 0.0f;
                    height = 0.5f;
                    x = 0.0f;
                    width = 0.5f;
                    near_z = 0.0f;
                    break;
                /* CAMERA_MODE_LIVE_PIP: the live camera on the whole frame buffer, depth range 0.2..1. */
                case CAMERA_MODE_LIVE_PIP:
                    height = 1.0f;
                    y = 0.0f;
                    width = 1.0f;
                    near_z = 0.2f;
                    x = 0.0f;
                    break;
                case CAMERA_MODE_1P:
                case CAMERA_MODE_LIVE:
                    break;
                default:
                    OSReport("loop: %d, mode: %d\n", view, s_camera_mgr->mode);
                    OSPanic("camera.c", 0x252, "camera mode is wrong. by teramoto");
                    break;
            }
            far_z = 1.0f;
            break;
        /* View 1: every mode but CAMERA_MODE_1P, CAMERA_MODE_LIVE and CAMERA_MODE_FIX. */
        case 1:
            switch (s_camera_mgr->mode) {
                case CAMERA_MODE_2P_TOP_BOTTOM:
                    y = 0.5f;
                    width = 1.0f;
                    height = 0.5f;
                    x = 0.0f;
                    far_z = 1.0f;
                    break;
                case CAMERA_MODE_2P_LEFT_RIGHT:
                    height = 1.0f;
                    x = 0.5f;
                    far_z = 1.0f;
                    y = 0.0f;
                    width = 0.5f;
                    break;
                case CAMERA_MODE_3P_TOP:
                    x = 0.0f;
                    y = 0.5f;
                    far_z = 1.0f;
                    height = 0.5f;
                    width = 0.5f;
                    break;
                case CAMERA_MODE_3P_TOP_P2:
                    width = 1.0f;
                    y = 0.0f;
                    far_z = 1.0f;
                    height = 0.5f;
                    x = 0.0f;
                    break;
                case CAMERA_MODE_3P_BOTTOM:
                case CAMERA_MODE_3P_LIVE:
                case CAMERA_MODE_3P_QUARTERS:
                case CAMERA_MODE_4P:
                    y = 0.0f;
                    x = 0.5f;
                    far_z = 1.0f;
                    height = 0.5f;
                    width = 0.5f;
                    break;
                /* CAMERA_MODE_LIVE_PIP: game camera 0 in a window 0.22 of the frame buffer wide and high at
                 * x, y = 0.75, depth range 0..0.2. */
                case CAMERA_MODE_LIVE_PIP:
                    y = 0.75f;
                    height = 0.22f;
                    width = 0.22f;
                    far_z = 0.2f;
                    x = 0.75f;
                    break;
                default:
                    OSReport("loop: %d, mode: %d\n", view, s_camera_mgr->mode);
                    OSPanic("camera.c", 0x28E, "camera mode is wrong. by teramoto");
                    break;
            }
            near_z = 0.0f;
            break;
        /* View 2: CAMERA_MODE_3P_* and CAMERA_MODE_4P. */
        case 2:
            switch (s_camera_mgr->mode) {
                case CAMERA_MODE_3P_TOP:
                case CAMERA_MODE_3P_TOP_P2:
                    y = 0.5f;
                    x = 0.5f;
                    height = 0.5f;
                    width = 0.5f;
                    break;
                case CAMERA_MODE_3P_BOTTOM:
                    x = 0.0f;
                    y = 0.5f;
                    width = 1.0f;
                    height = 0.5f;
                    break;
                case CAMERA_MODE_3P_LIVE:
                case CAMERA_MODE_3P_QUARTERS:
                case CAMERA_MODE_4P:
                    y = 0.5f;
                    x = 0.0f;
                    height = 0.5f;
                    width = 0.5f;
                    break;
                default:
                    OSReport("loop: %d, mode: %d\n", view, s_camera_mgr->mode);
                    OSPanic("camera.c", 0x2B1, "camera mode is wrong. by teramoto ");
                    break;
            }
            near_z = 0.0f;
            far_z = 1.0f;
            break;
        /* View 3: CAMERA_MODE_3P_LIVE (the live camera) and CAMERA_MODE_4P. */
        case 3:
            switch (s_camera_mgr->mode) {
                case CAMERA_MODE_3P_LIVE:
                case CAMERA_MODE_4P:
                    y = 0.5f;
                    x = 0.5f;
                    height = 0.5f;
                    width = 0.5f;
                    break;
                default:
                    OSReport("loop: %d, mode: %d\n", view, s_camera_mgr->mode);
                    OSPanic("camera.c", 0x2C6, "caemra mode is wrong. by teramoto");
                    break;
            }
            near_z = 0.0f;
            far_z = 1.0f;
            break;
    }

    /* CAMERA_MODE_1P and CAMERA_MODE_LIVE: the whole frame buffer, depth range 0..1; else the rectangle above, scaled
     * to the frame buffer. view_size keeps the view's width and height as fractions of the frame buffer. */
    if (s_camera_mgr->mode == CAMERA_MODE_1P || s_camera_mgr->mode == CAMERA_MODE_LIVE) {
        s_camera_mgr->view_size[view].width = 1.0f;
        s_camera_mgr->view_size[view].height = 1.0f;
        GXSetViewport(0.0f, 0.0f, fb_width, fb_height, 0.0f, 1.0f);
        gxutil_set_scissor(0, 0, (u32)fb_width, (u32)fb_height);
    } else {
        x *= fb_width;
        y *= fb_height;
        s_camera_mgr->view_size[view].width = width;
        width *= fb_width;
        s_camera_mgr->view_size[view].height = height;
        height *= fb_height;
        GXSetViewport(x, y, width, height, near_z, far_z);
        gxutil_set_scissor((u32)x, (u32)y, (u32)width, (u32)height);
    }

    /* The view's camera: the live camera for view 0 of CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP and view 3 of
     * CAMERA_MODE_3P_LIVE, game camera 0 for view 1 of CAMERA_MODE_LIVE_PIP, else game camera `view`. */
    if ((view == 0 && (s_camera_mgr->mode == CAMERA_MODE_LIVE || s_camera_mgr->mode == CAMERA_MODE_LIVE_PIP)) ||
        (view == 3 && s_camera_mgr->mode == CAMERA_MODE_3P_LIVE)) {
        fovy = s_live_camera->fovy;
        prev_view_mtx = s_live_camera->prev_view_mtx;
        aspect = s_live_camera->aspect;
        view_mtx = s_live_camera->view_mtx;
        eye = &s_live_camera->eye;
        frustum = &s_live_camera->frustum;
    } else if (view == 1 && s_camera_mgr->mode == CAMERA_MODE_LIVE_PIP) {
        cam = s_game_cameras;
        fovy = cam->fovy;
        prev_view_mtx = cam->prev_view_mtx;
        aspect = cam->aspect;
        view_mtx = cam->view_mtx;
        eye = &cam->eye;
        frustum = &cam->frustum;
    } else {
        cam = &s_game_cameras[view];
        fovy = cam->fovy;
        prev_view_mtx = cam->prev_view_mtx;
        aspect = cam->aspect;
        view_mtx = cam->view_mtx;
        eye = &cam->eye;
        frustum = &cam->frustum;
    }

    /* A non-finite eye, view matrix, field of view or aspect is reported (OSReport); the camera's eye becomes 0 and its
     * view matrix the identity, and this view goes on with field of view 55 and prog_get_aspect(). */
    if (vec_is_not_finite(eye) || mtx_is_not_finite(view_mtx) || !isfinite(fovy) || !isfinite(aspect)) {
        OSReport("camera.c: NaN check error!\n");
        OSReport("  mode: %2d\n", s_camera_mgr->mode);
        OSReport("  loop: %2d\n", view);
        OSReport("pos->x: %8.3f\n", eye->x);
        OSReport("pos->y: %8.3f\n", eye->y);
        OSReport("pos->z: %8.3f\n", eye->z);
        OSReport("  pers: %8.3f\n", fovy);
        OSReport("   asp: %8.3f\n", aspect);
        eye->x = 0.0f;
        eye->y = 0.0f;
        eye->z = 0.0f;
        mathutil_mtx_from_identity(view_mtx);
        fovy = 55.0f;
        aspect = prog_get_aspect();
    }

    /* prev_view_mtx goes to the start of g_lc_work and view_mtx to matrix B; the camera's frustum becomes the current
     * one (view_frustum_load). */
    mathutil_mtx_copy(prev_view_mtx, camera_lc_view_mtx());
    mathutil_mtx_copy(view_mtx, mathutil_scratch()->mtxb);
    view_frustum_load(frustum);
    /* port: the culling of drawn-only objects sees the widened picture (font.h; the game's frustum stays as it is) */
    view_frustum_port_set_display(prog_port_wide_factor());

    /* Near plane from the field of view (degrees): 10 below 5, 5 below 15, 1 below 30, else 0.1; far plane 90000. */
    z_near = 0.1f;
    if (fovy < 5.0f) {
        z_near = z_near * 100.0;
    } else if (fovy < 15.0f) {
        z_near = z_near * 50.0;
    } else if (fovy < 30.0f) {
        z_near = z_near * 10.0;
    }
    /* Wide screen (prog_is_wide_screen): s_camera_wide_fov_mode 1 multiplies the field of view by cos 30 degrees, 2 by
     * 0.75, after the near plane was chosen. */
    if (prog_is_wide_screen()) {
        switch (s_camera_wide_fov_mode) {
            case 1:
                fovy *= 0.8660254f; /* cos 30 degrees */
                break;
            case 2:
                fovy *= 0.75f;
                break;
        }
    }
    prog_set_perspective(fovy, aspect, z_near, 90000.0f);
    camera_sound_update();
    /* port: the frame interpolation's tag of the view (docs/FRAMERATE.md; nothing changes in the game) */
    GXPortInterpView(view, view_mtx);
}

/* Puts the viewport (depth 0..1) and the scissor back to the whole frame buffer, except in CAMERA_MODE_FIX,
 * CAMERA_MODE_1P, CAMERA_MODE_LIVE and with CAMERA_MGR_FLAG_STATE; `view` is not used. */
/* @orig main_rel 0x0000627C */
void camera_reset_viewport(u8 view) {
    f32 fb_width;
    f32 fb_height;

    (void)view;
    GXPortInterpViewEnd(); /* port: the end of the view's draws for the frame interpolation (docs/FRAMERATE.md) */
    if (s_camera_mgr->mode == CAMERA_MODE_FIX || (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) ||
        s_camera_mgr->mode == CAMERA_MODE_1P || s_camera_mgr->mode == CAMERA_MODE_LIVE) {
        return;
    }
    fb_width = (f32)video_get_fb_width();
    fb_height = (f32)video_get_xfb_height();
    GXSetViewport(0.0f, 0.0f, fb_width, fb_height, 0.0f, 1.0f);
    gxutil_set_scissor(0, 0, (u32)fb_width, (u32)fb_height);
}

/* Event "CameraExec": the inputs of the live camera (replays). */
/* @orig main_rel 0x00006394 */
static void camera_exec(void* arg) {
    (void)arg;
    live_camera_switch_target(s_live_camera);
    live_camera_cycle_view(s_live_camera);
    live_camera_bgm_update();
}

/* Event "CameraDisp": the HUD of the live camera. */
/* @orig main_rel 0x000063D4 */
static void camera_disp(void* arg) {
    (void)arg;
    live_camera_draw_hud(s_live_camera);
}

/* Frees the live camera, the game cameras and the manager of camera_create and clears their pointers. Callers:
 * car_colchg_epilog, customize_epilog, game_exit, sel_epilog, winning_cleanup. */
/* @orig main_rel 0x00006400 */
void camera_destroy(void) {
    alloc_free(g_main_heap, s_live_camera, "camera.c", 0x396);
    alloc_free(g_main_heap, s_game_cameras, "camera.c", 0x397);
    alloc_free(g_main_heap, s_camera_mgr, "camera.c", 0x398);
    s_live_camera = NULL;
    s_game_cameras = NULL;
    s_camera_mgr = NULL;
}

/* CameraManager.mode (CAMERA_MODE_*), -1 without a manager. */
/* @orig main_rel 0x0000649C */
s8 camera_get_mode(void) {
    if (s_camera_mgr == NULL) {
        return -1;
    }
    return s_camera_mgr->mode;
}

/* camera_get_view_kind of the view camera_get_current_view returns. Callers: emblem_draw_view, bg_compo_draw,
 * game_event_arrow_draw. */
/* @orig main_rel 0x000064C0 */
s32 camera_get_current_view_kind(void) { return camera_get_view_kind(camera_get_current_view()); }

/* The kind of camera of view `view`: 0 with CAMERA_MGR_FLAG_STATE; 2 for the live camera (CAMERA_MODE_LIVE, view 0
 * of _LIVE_PIP, view 3 of _3P_LIVE) and 1 for the other views of those two modes; else by game camera `view`'s
 * Camera.kind: 1 CHASE, 3 VIEWS and KEYS, 4 RESET, 5 HOLD, 6 FALL, -1 COURSE. -1 without a manager.
 * Callers: bg_compo_update, camera_get_current_view_kind. */
/* @orig main_rel 0x00006514 */
s32 camera_get_view_kind(s32 view) {
    if (s_camera_mgr == NULL) {
        return -1;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 0;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
            return 2;
        case CAMERA_MODE_LIVE_PIP:
            return (view == 0) + 1;
        case CAMERA_MODE_3P_LIVE:
            return (view == 3) + 1;
    }
    switch (s_game_cameras[view].kind) {
        case 0:
            return 1;
        case 1:
        case 2:
            return 3;
        case 3:
            return 4;
        case 4:
            return 5;
        case 5:
            return 6;
    }
    return -1;
}

/* The CAMERA_MGR_FLAG_STATE bit of the manager's flags (0 without a manager). Callers: bg_por_ships_draw,
 * hud_draw_screen, game_draw, game_event_arrow_draw, winning_run_tasks. */
/* @orig main_rel 0x0000660C */
u32 camera_get_state_mode(void) {
    if (s_camera_mgr != NULL) {
        return s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE;
    }
    return 0;
}

/* The menu camera's update: camera_state_update_line when its CAMERA_STATE_FLAG_MTX is set, else
 * camera_state_update_pad. Callers: customize_run_tasks, game_draw, winning_run_tasks. */
/* @orig main_rel 0x00006634 */
void camera_state_update(void) {
    CameraState* state = camera_get_state();

    if (state->flags & CAMERA_STATE_FLAG_MTX) {
        camera_state_update_line();
    } else {
        camera_state_update_pad();
    }
}

/* Loads the view of `state` into matrix A and copies it to matrix B: the matrix of camera_state_get_view_mtx when
 * CAMERA_STATE_FLAG_MTX is set, else the look-at from its eye to its point looked at with its roll. Callers:
 * emb_paste_disp, emb_paste_step_apply, emb_paste_init, emb_paste_exit, interview_run_tasks, camera_set_view,
 * rob_debug_camera_fit. */
/* @orig main_rel 0x0000666C */
void camera_state_load_view(CameraState* state) {
    if (state->flags & CAMERA_STATE_FLAG_MTX) {
        mathutil_mtxA_from_mtx(camera_state_get_view_mtx());
    } else {
        mathutil_mtxA_from_lookat_roll(&state->eye, &state->at, state->roll);
    }
    mathutil_mtxA_to_mtxB();
}

/* Non-zero if the sphere at `pos` (NULL: the translation of matrix A) with `radius` is in the view frustum of one
 * of the view_num views: the live camera's for view 0 of CAMERA_MODE_LIVE / _LIVE_PIP and view 3 of _3P_LIVE,
 * game camera 0's for view 1 of _LIVE_PIP, else game camera n's for view n. Keeps matrix A and the loaded frustum;
 * 0 without a manager. */
/* @orig main_rel 0x000066B8 */
s32 camera_test_sphere(const Vec* pos, f32 radius) {
    Vec center;
    s32 visible;
    u32 i;
    MtxPtr view_mtx;
    ViewFrustum* frustum;
    MathutilScratch* scratch;

    visible = 0;
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (pos == NULL) {
        scratch = mathutil_scratch();
        center.x = scratch->mtxa[0][3];
        center.y = scratch->mtxa[1][3];
        center.z = scratch->mtxa[2][3];
        pos = &center;
    }
    /* Keep matrix A and the frustum; test with each view's frustum and view matrix. */
    view_frustum_save();
    mathutil_mtxA_push();
    for (i = 0; i < s_camera_mgr->view_num; i++) {
        if ((i == 0 && (s_camera_mgr->mode == CAMERA_MODE_LIVE || s_camera_mgr->mode == CAMERA_MODE_LIVE_PIP)) ||
            (i == 3 && s_camera_mgr->mode == CAMERA_MODE_3P_LIVE)) {
            view_mtx = s_live_camera->view_mtx;
            frustum = &s_live_camera->frustum;
        } else if (i == 1 && s_camera_mgr->mode == CAMERA_MODE_LIVE_PIP) {
            view_mtx = s_game_cameras[0].view_mtx;
            frustum = &s_game_cameras[0].frustum;
        } else {
            view_mtx = s_game_cameras[i].view_mtx;
            frustum = &s_game_cameras[i].frustum;
        }
        view_frustum_load(frustum);
        mathutil_mtxA_from_mtx(view_mtx);
        if (view_frustum_test_sphere(pos, radius) != 0) {
            visible = 1;
            break;
        }
    }
    mathutil_mtxA_pop();
    view_frustum_restore();
    return visible;
}

/* The eye of the live camera in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP (every view), else of game camera
 * `view` (in CAMERA_MODE_3P_LIVE too); `out` is not written without a manager. */
/* @orig main_rel 0x0000681C */
void camera_get_eye(u8 view, Vec* out) {
    if (s_camera_mgr == NULL) {
        return;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            *out = s_live_camera->eye;
            return;
    }
    *out = s_game_cameras[view].eye;
}

/* The eye of the previous frame (prev_eye) of the live camera in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP (every
 * view), else of game camera `view` (in CAMERA_MODE_3P_LIVE too); `out` is not written without a manager. */
/* @orig main_rel 0x00006898 */
void camera_get_prev_eye(u8 view, Vec* out) {
    if (s_camera_mgr == NULL) {
        return;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            *out = s_live_camera->prev_eye;
            return;
    }
    *out = s_game_cameras[view].prev_eye;
}

/* The point looked at by the live camera in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP (every view), else by game
 * camera `view` (in CAMERA_MODE_3P_LIVE too); `out` is not written without a manager. */
/* @orig main_rel 0x00006914 */
void camera_get_at(u8 view, Vec* out) {
    if (s_camera_mgr == NULL) {
        return;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            *out = s_live_camera->at;
            return;
    }
    *out = s_game_cameras[view].at;
}

/* The up vector of the live camera in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP (every view), else of game camera
 * `view` (in CAMERA_MODE_3P_LIVE too); `out` is not written without a manager. Callers: bg_rain_camera_body,
 * bg_lig_flash_point_spawn, bg_san_dust_spawn. */
/* @orig main_rel 0x00006990 */
void camera_get_up(u8 view, Vec* out) {
    if (s_camera_mgr == NULL) {
        return;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            *out = s_live_camera->up;
            return;
    }
    *out = s_game_cameras[view].up;
}

/* Copies target_mtx of the live camera in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP (every view; the matrix the
 * chase, onboard and side shots take from the followed machine and the rival shots from the rival, which course and
 * table shots leave as it is), else of game camera `view` (in CAMERA_MODE_3P_LIVE too), into `dst`; nothing without
 * a manager. Caller: burner_flame_draw_node. */
/* @orig main_rel 0x00006A0C */
void camera_get_target_mtx(u8 view, Mtx dst) {
    if (s_camera_mgr == NULL) {
        return;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            mathutil_mtx_copy(s_live_camera->target_mtx, dst);
            return;
    }
    mathutil_mtx_copy(s_game_cameras[view].target_mtx, dst);
}

/* The machine the current view follows (camera_get_target of camera_get_current_view; -1: none); a target of
 * 0xFF is returned as -1 too. */
/* @orig main_rel 0x00006A80 */
s16 camera_get_current_target(void) {
    s16 target = camera_get_target(camera_get_current_view());

    if (target == 0xFF) {
        target = -1;
    }
    return target;
}

/* The live camera's machine while the current view is view 3 of CAMERA_MODE_3P_LIVE (the live camera's quarter),
 * else -1. Caller: emblem_draw_view. */
/* @orig main_rel 0x00006AE4 */
s16 camera_get_live_view_target(void) {
    /* port: the original reads the mode before camera_get_current_view tests the manager for NULL */
    if (s_camera_mgr != NULL && s_camera_mgr->mode == CAMERA_MODE_3P_LIVE && camera_get_current_view() == 3) {
        return s_live_camera->target;
    }
    return -1;
}

/* The machine view `view` follows: the live camera's in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP, else game
 * camera `view`'s (in CAMERA_MODE_3P_LIVE too); -1 without a manager, with CAMERA_MGR_FLAG_STATE and in
 * CAMERA_MODE_FIX. Callers: camera_get_current_target, car_marker_update, car_marker_draw, stage_update. */
/* @orig main_rel 0x00006B48 */
s16 camera_get_target(s32 view) {
    if (s_camera_mgr == NULL) {
        return -1;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return -1;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            return s_live_camera->target;
        case CAMERA_MODE_FIX:
            return -1;
    }
    return s_game_cameras[view].target;
}

/* In CAMERA_MODE_1P: D-pad right / left of controller 1 makes game camera 0 follow the next / previous machine
 * (wrapping around), and Car.camera_index moves to it (0; the old machine gets -1). Caller: game_race_update
 * (when g_game_settings.players is 0). */
/* @orig main_rel 0x00006BC0 */
void camera_switch_target_dpad(void) {
    u16 pressed;
    s16 prev_target;
    s16 target;

    if (s_camera_mgr == NULL || s_camera_mgr->mode != CAMERA_MODE_1P) {
        return;
    }
    pressed = g_pad_buttons[0].pressed;
    prev_target = s_game_cameras[0].target;
    target = prev_target;
    if (pressed & PAD_BUTTON_RIGHT) {
        target = prev_target + 1;
        if (target == (s8)car_get_num()) {
            target = 0;
        }
    } else if (pressed & PAD_BUTTON_LEFT) {
        target = prev_target - 1;
        if (target < 0) {
            target = (s8)car_get_num() - 1;
        }
    }
    if (target != prev_target) {
        s_game_cameras[0].target = target;
        car_get(prev_target)->camera_index = -1;
        car_get(target)->camera_index = 0;
    }
}

/* Makes game camera 0 follow machine `car` (nothing without a manager). Callers: live_camera_switch_target,
 * live_camera_choose_next. */
/* @orig main_rel 0x00006CB4 */
void camera_set_target(s16 car) {
    if (s_camera_mgr == NULL) {
        return;
    }
    s_game_cameras[0].target = car;
}

/* camera_get_view_flags of the view camera_get_current_view returns. Callers: bg_setup_view, bg_por_ships_draw,
 * effect_draw, effect_spark_draw. */
/* @orig main_rel 0x00006CD8 */
u32 camera_get_current_flags(void) { return camera_get_view_flags(camera_get_current_view()); }

/* The flags of the camera of view `view`: the menu camera's with CAMERA_MGR_FLAG_STATE, the live camera's in
 * CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP, else game camera `view`'s byte of flags; OSPanic without a manager.
 * Caller: camera_get_current_flags. */
/* @orig main_rel 0x00006D2C */
u32 camera_get_view_flags(s32 view) {
    if (s_camera_mgr == NULL) {
        OSPanic("camera.c", 0x546, "CMN is NULL in camera.c");
        return 0;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return camera_get_state()->flags;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            return s_live_camera->flags;
    }
    return s_game_cameras[view].flags;
}

/* Marks a cut of the camera of view `view` (CAMERA_FLAG_CUT) after copying matrix B to camera_lc_view_mtx: in the
 * menu camera's flags with CAMERA_MGR_FLAG_STATE, then in the live camera's in CAMERA_MODE_LIVE and
 * CAMERA_MODE_LIVE_PIP, else in game camera `view`'s byte of flags (where it is lost). OSPanic without a manager.
 * Callers: live_camera_switch_target, live_camera_cycle_view, live_camera_restart_type, live_camera_update. */
/* @orig main_rel 0x00006DD0 */
void camera_set_cut(u8 view) {
    CameraState* state;
    Camera* cam;

    mathutil_mtx_copy(mathutil_scratch()->mtxb, camera_lc_view_mtx());
    GXPortInterpCut(view); /* port: no frame interpolation across the cut (docs/FRAMERATE.md) */
    if (s_camera_mgr == NULL) {
        OSPanic("camera.c", 0x564, "CMN is NULL in camera.c");
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        state = camera_get_state();
        state->flags |= CAMERA_FLAG_CUT;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            s_live_camera->flags |= CAMERA_FLAG_CUT;
            break;
        default:
            cam = &s_game_cameras[view];
            /* the flags of a game camera are a byte: the bit falls off and nothing changes (as in the original) */
            cam->flags |= (u8)CAMERA_FLAG_CUT;
            break;
    }
}

/* Non-zero if view `view` shows a game camera of CAMERA_KIND_CHASE; 0 without a manager, with
 * CAMERA_MGR_FLAG_STATE and in CAMERA_MODE_LIVE / _LIVE_PIP; else game camera `view`'s kind decides (in
 * CAMERA_MODE_3P_LIVE too). */
/* @orig main_rel 0x00006EC0 */
s32 camera_is_chase_view(u8 view) {
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 0;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            return 0;
    }
    return s_game_cameras[view].kind == 0;
}

/* Non-zero in CAMERA_MODE_FIX; 0 without a manager and with CAMERA_MGR_FLAG_STATE. Caller: bg_setup_view. */
/* @orig main_rel 0x00006F3C */
s32 camera_is_fix_mode(void) {
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 0;
    }
    return s_camera_mgr->mode == CAMERA_MODE_FIX;
}

/* Non-zero in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP while the live camera's type is LIVE_CAMERA_TYPE_COURSE
 * (0 in every other case). Callers: bg_objects_draw, bg_setup_view, bg_por_ships_draw, stage_update. */
/* @orig main_rel 0x00006F84 */
s32 camera_is_live_course_shot(void) {
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 0;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            if (s_live_camera->type == LIVE_CAMERA_TYPE_COURSE) {
                return 1;
            }
            return 0;
    }
    return 0;
}

/* Non-zero in CAMERA_MODE_LIVE and CAMERA_MODE_LIVE_PIP while the live camera's type is LIVE_CAMERA_TYPE_TABLE
 * (0 in every other case). Callers: bg_setup_view, bg_lig_camera_sheltered. */
/* @orig main_rel 0x00007000 */
s32 camera_is_live_table_shot(void) {
    if (s_camera_mgr == NULL) {
        return 0;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        return 0;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
        case CAMERA_MODE_LIVE_PIP:
            if (s_live_camera->type == LIVE_CAMERA_TYPE_TABLE) {
                return 1;
            }
            return 0;
    }
    return 0;
}

/* Non-zero if one of the view_num views follows machine `car`: the live camera's machine for view 0 of
 * CAMERA_MODE_LIVE / _LIVE_PIP and for view 3 of CAMERA_MODE_3P_LIVE, game camera 0's for view 1 of
 * CAMERA_MODE_LIVE_PIP, else game camera n's for view n; 0 without a manager. Caller: effect_spin_atk_draw_node. */
/* @orig main_rel 0x0000707C */
s32 camera_is_car_watched(u8 car) {
    Camera* cam;
    u32 i;
    s16 target;

    if (s_camera_mgr == NULL) {
        return 0;
    }
    cam = s_game_cameras;
    for (i = 0; i < s_camera_mgr->view_num; i++, cam++) {
        if ((i == 0 && (s_camera_mgr->mode == CAMERA_MODE_LIVE || s_camera_mgr->mode == CAMERA_MODE_LIVE_PIP)) ||
            (i == 3 && s_camera_mgr->mode == CAMERA_MODE_3P_LIVE)) {
            target = s_live_camera->target;
        } else if (i == 1 && s_camera_mgr->mode == CAMERA_MODE_LIVE_PIP) {
            target = s_game_cameras[0].target;
        } else {
            target = cam->target;
        }
        if (target == car) {
            return 1;
        }
    }
    return 0;
}

/* Sets game camera `view`'s Camera.kind (CAMERA_KIND_*). Callers: game_camera_update_kind, story_script_action,
 * winning_run_update. */
/* @orig main_rel 0x0000713C */
void camera_set_kind(u8 view, s16 kind) { s_game_cameras[view].kind = kind; }

/* Sets game camera `view`'s zoom row. While that camera is CAMERA_KIND_CHASE (views 0..3): going to row 0 sends
 * SE command 0xA5000000 with 8 for player `view` (once: s_camera_cockpit_se is set), and leaving row 0 sends it
 * again with g_sound_players[view].sound_kind. Caller: game_camera_update_zoom. */
/* @orig main_rel 0x0000715C */
void camera_set_zoom(u8 view, s16 zoom) {
    Camera* cam = &s_game_cameras[view];

    if (cam->kind == 0 && view < CAMERA_GAME_NUM) {
        if (zoom == 0) {
            if (s_camera_cockpit_se == 0) {
                sound_se_send(view, 0xA5000000, 8);
                s_camera_cockpit_se = 1;
            }
        } else if (cam->zoom == 0 && s_camera_cockpit_se != 0) {
            sound_se_send(view, 0xA5000000, g_sound_players[view].sound_kind);
            s_camera_cockpit_se = 0;
        }
    }
    s_game_cameras[view].zoom = zoom;
}

/* Game camera `view`'s Camera.kind. Caller: game_camera_update_kind. */
/* @orig main_rel 0x0000723C */
s16 camera_get_kind(u8 view) { return s_game_cameras[view].kind; }

/* Game camera `view`'s zoom row. No range test, as in the original: effects such as effect_car_collide pass
 * (u8)Car.camera_index, 255 for a machine whose camera_index is -1, a read past the CAMERA_GAME_NUM cameras. */
/* @orig main_rel 0x0000725C */
s16 camera_get_zoom(u8 view) { return s_game_cameras[view].zoom; }

/* Passes a camera's eye to camera_sound_update_cars: the live camera's in CAMERA_MODE_LIVE, game camera
 * current_view's in every other mode but CAMERA_MODE_FIX (CAMERA_MODE_LIVE_PIP and _3P_LIVE too). Nothing without
 * a manager or machines, with SOUND_SE_FADE_OUT, outside game_is_own_scene_or_replay, during a fade, with the race
 * sounds off or not active, and in race state 0x25. Caller: camera_set_view. */
/* @orig main_rel 0x0000727C */
void camera_sound_update(void) {
    u8 car_num;
    u8 view;

    car_num = car_get_num();
    /* port: the original reads current_view before it tests s_camera_mgr for NULL */
    if (s_camera_mgr == NULL) {
        return;
    }
    view = s_camera_mgr->current_view;
    if (car_num == 0 || (g_sound_bgm_flags & SOUND_SE_FADE_OUT) || game_is_own_scene_or_replay() == 0 ||
        fade_is_active() != 0 || g_sound_race_se_on == 0 || g_sound_race_active == 0 || game_get_race_state() == 0x25) {
        return;
    }
    switch (s_camera_mgr->mode) {
        case CAMERA_MODE_LIVE:
            camera_sound_update_cars(&s_live_camera->eye, car_num, SOUND_PLAYER_NUM);
            break;
        case CAMERA_MODE_1P:
        case CAMERA_MODE_2P_TOP_BOTTOM:
        case CAMERA_MODE_2P_LEFT_RIGHT:
        case CAMERA_MODE_3P_TOP:
        case CAMERA_MODE_3P_TOP_P2:
        case CAMERA_MODE_3P_BOTTOM:
        case CAMERA_MODE_3P_LIVE:
        case CAMERA_MODE_3P_QUARTERS:
        case CAMERA_MODE_4P:
        case CAMERA_MODE_LIVE_PIP:
            camera_sound_update_cars(&s_game_cameras[view].eye, car_num, SOUND_PLAYER_NUM);
            break;
    }
}

/* The players' machines get the sound slot of their view (the machine the view follows: engine, Doppler
 * pitch, slots 4 and 5, course sounds); the nearest other machines get the extra slots after them (only
 * with one view, with two views of three or four players), with a volume scaled down per slot. */
/* @orig main_rel 0x0000739C */
void camera_sound_update_cars(const Vec* eye, u8 car_num, u8 player_max) {
    GameSettings settings;
    Vec pos;
    f32 dx;
    f32 dy;
    f32 dz;
    s8 pan;
    s8 depth;
    u8 level;
    s8 coarse;
    s8 fine;
    s16 game_mode;
    s32 target;
    u8 player_car[SOUND_PLAYER_NUM];
    u8 view_num;
    u8 cur_view;
    s8 count;
    s8 extra_num;
    s8 slot;
    s8 i;
    u8 k;
    u8 slot4_player;
    u8 slot5_player;
    SoundPlayer* sp;
    u32 flags;
    u8 volume;
    f32 speed;
    f32 clamped;
    u8 engine;
    u8 diff;
    CarCourse* course;
    f32 tube_width;
    u8 tube_level;
    u8 tube_value;
    u8* order;
    s8 other_done;
    s8 other_index;
    SoundPlayer* other;
    u32* other_flags;
    const f32* other_scale;
    s32 scaled;
    u8 is_player;

    game_mode = game_get_race_state();
    if (game_mode == 0x27) {
        return;
    }
    target = camera_get_current_target();
    player_car[0] = g_sound_players[0].car;
    player_car[1] = g_sound_players[1].car;
    player_car[2] = g_sound_players[2].car;
    player_car[3] = g_sound_players[3].car;
    view_num = camera_get_view_num();
    cur_view = s_camera_mgr->current_view;
    if (player_max > car_num) {
        player_max = car_num;
    }

    /* the machines sorted by their distance from the camera */
    for (i = 0; i < car_num; i++) {
        s_camera_car_order[i] = i;
        car_get_pos(i, &pos);
        dx = pos.x - eye->x;
        dy = pos.y - eye->y;
        dz = pos.z - eye->z;
        s_camera_car_dist[i] = ppc_len2(dx, dy, dz);
    }
    msl_qsort(s_camera_car_order, car_num, 1, camera_sound_compare_dist);

    count = (player_max > SOUND_PLAYER_NUM) ? SOUND_PLAYER_NUM : (s8)player_max;
    g_sound_player_count = count;
    switch (view_num) {
        case 1:
            if (count == 1) {
                extra_num = 0;
                slot = 0;
            } else if (count < 4) {
                extra_num = count - 1;
                slot = 1;
            } else {
                extra_num = 3;
                slot = 1;
            }
            break;
        case 2:
            if (count == 2) {
                extra_num = 0;
                slot = 0;
            } else if (count < 4) {
                if (cur_view == 1) {
                    extra_num = 1;
                    slot = 3;
                } else {
                    extra_num = 0;
                    slot = 0;
                }
            } else {
                extra_num = 1;
                slot = cur_view + 2;
            }
            break;
        case 3:
            extra_num = 0;
            slot = 0;
            break;
        default:
            extra_num = 0;
            slot = 0;
            break;
    }

    /* the machine of the view */
    sp = &g_sound_players[cur_view];
    for (i = 0; i < car_num; i++) {
        if (target != s_camera_car_order[i]) {
            continue;
        }
        flags = car_get_flags(target);
        volume = sound_car_position(target, &pan, &depth, &level);
        speed = car_get_throttle_level(target);
        if (game_mode == 0x28 && game_is_rolling_start() == 0) {
            if (view_num == 1) {
                speed *= 5.0f;
            } else if (view_num == 2) {
                speed *= 2.5f;
            } else if (view_num == 3) {
                speed *= 1.25f;
            }
        }
        speed *= 16.933332f;
        if (speed < 1.0f) {
            clamped = 1.0f;
        } else if (speed > 127.0f) {
            clamped = 127.0f;
        } else {
            clamped = speed;
        }
        engine = camera_quantize_u8(clamped);
        if (s_camera_car_order[i] != sp->car) {
            sp->car = s_camera_car_order[i];
            sp->flags |= SOUND_PLAYER_PITCH_NOW | SOUND_PLAYER_ENGINE_GLIDE;
        } else {
            sp->flags &= ~SOUND_PLAYER_PITCH_NOW;
        }
        sp->cam_dist_sq = s_camera_car_dist[s_camera_car_order[i]];
        sp->volume = level;
        sp->pan = pan;
        sp->depth = depth;
        sp->car_volume = volume;
        if (sp->flags & SOUND_PLAYER_ENGINE_GLIDE) {
            diff = sp->engine - engine;
            if (diff > 4) { /* abs() of the u8 difference in the original */
                if (diff > 0) {
                    sp->engine += 4;
                } else {
                    sp->engine -= 4;
                }
            }
        } else {
            sp->flags &= ~SOUND_PLAYER_ENGINE_GLIDE;
            sp->engine = engine;
        }
        sound_car_doppler(cur_view, engine, cur_view, &coarse, &fine);
        if (level != 0) {
            sasnd_send_control(1, 0x10, 0xB0270000, level);
            sasnd_send_control(1, 0x10, 0xB02A0000, pan);
        }
        sound_car_slot_update(target, flags, cur_view, volume);
        sound_car_state_se(target, cur_view);
        sound_car_flag_se(target);

        if (volume != 0) {
            slot4_player = 0;
            slot5_player = 0;
            if (flags & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE)) {
                sound_se_send(cur_view, 0xA5100000, 0);
                sound_se_send(cur_view, 0xA6000000, 0);
            } else {
                sound_se_send(cur_view, 0xA5100000, volume);
                sound_se_send(cur_view, 0xA5200000, pan);
                sound_se_send(cur_view, 0xA6000000, engine);
            }
            for (k = 0; k < view_num; k++) {
                if (g_sound_players[k].car != 0xFF && !(car_get_flags(g_sound_players[k].car) & CAR_FLAG_NO_INPUT) &&
                    (car_get_flags3(g_sound_players[k].car) & CAR_FLAG3_DIRT)) {
                    slot4_player = k;
                    break;
                }
            }
            for (k = 0; k < view_num; k++) {
                if (g_sound_players[k].car != 0xFF && !(car_get_flags(g_sound_players[k].car) & CAR_FLAG_NO_INPUT) &&
                    (car_get_flags3(g_sound_players[k].car) & CAR_FLAG3_DAMAGE)) {
                    slot5_player = k;
                    break;
                }
            }
            if (slot4_player == cur_view) {
                if ((car_get_flags3(target) & CAR_FLAG3_DIRT) && !(flags & CAR_FLAG_NO_INPUT)) {
                    sound_se_send(4, 0xA5100000, volume);
                    sound_se_send(4, 0xA6000000, engine);
                } else if (((g_main_loop_count + 1) & 7) == 0) {
                    sound_se_send(4, 0xA6000000, 0);
                }
            }
            if (slot5_player == cur_view) {
                if ((car_get_flags3(target) & CAR_FLAG3_DAMAGE) && !(flags & CAR_FLAG_NO_INPUT)) {
                    sound_se_send(5, 0xA5100000, volume);
                    sound_se_send(5, 0xA6000000, engine);
                } else if (((g_main_loop_count + 2) & 7) == 0) {
                    sound_se_send(5, 0xA6000000, 0);
                }
            }
            if ((car_get_flags3(target) & CAR_FLAG3_JUMP_PLATE) && car_get_speed(target) > CAMERA_SPEED_SE_MIN &&
                !(sp->flags & SOUND_PLAYER_SPEED_SE)) {
                sound_se_play(0xA90A0700);
                sp->flags |= SOUND_PLAYER_SPEED_SE;
            } else {
                sp->flags &= ~SOUND_PLAYER_SPEED_SE;
            }
            if (s_camera_mgr->mode == CAMERA_MODE_LIVE) {
                sound_se_send(cur_view, 0xA7000000, coarse);
                sound_se_send(cur_view, 0xA7100000, fine);
            } else {
                if (((g_main_loop_count + 3) & 7) == 0) {
                    sound_se_send(cur_view, 0xA7000000, 0);
                }
                if (((g_main_loop_count + 4) & 7) == 0) {
                    sound_se_send(cur_view, 0xA7100000, 0);
                }
            }
        }

        course = car_get(target)->course;
        if (course != NULL) {
            sound_car_course_se(target, cur_view, course);
            /* port: (CarCourse*)-1 is a marker value of the original */
            if (view_num < 2 && course != NULL && course != (CarCourse*)(uintptr_t)-1) {
                if ((course->seg_flags & (COLI_SEG_FLAG_STADIUM | COLI_SEG_FLAG_ROUND_CLOSED)) &&
                    !(course->seg_flags & COLI_SEG_FLAG_OUTSIDE)) {
                    /* inside a tube: the tube sound, pitched by its width */
                    tube_width = course->half_width;
                    game_get_settings(&settings);
                    tube_width *= 0.033333335f;
                    tube_level = camera_quantize_u8(tube_width);
                    tube_value = tube_level + 0x39;
                    if (settings.course == CAMERA_COURSE_TUBE_PITCH_ALT) {
                        tube_value = tube_level + 0x32;
                    }
                    sasnd_send_control(1, 0x10, 0xB02D0000, 0x3D);
                    sound_se_send(0, 0xA5400000, tube_value);
                } else {
                    if (((g_main_loop_count + 5) & 7) == 0) {
                        sasnd_send_control(1, 0x10, 0xB02D0000, 0);
                    }
                    if (((g_main_loop_count + 6) & 7) == 0) {
                        sound_se_send(0, 0xA5400000, 0);
                    }
                }
            }
            s_camera_lap[cur_view] = course->laps_done;
        }
        g_sound_player_flags[cur_view] = flags;
    }

    /* the nearest other machines in the extra slots */
    order = s_camera_car_order;
    other = &g_sound_players[slot];
    other_flags = &g_sound_player_flags[slot];
    other_scale = &s_camera_sound_volume_scale[slot];
    other_done = 0;
    other_index = 0;
    while (other_done < extra_num) {
        if (target != *order) {
            volume = sound_car_position(*order, &pan, &depth, &level);
            scaled = (s32)(*other_scale * (f32)volume);
            speed = car_get_throttle_level(*order);
            if (game_mode == 0x28 && game_is_rolling_start() == 0) {
                if (view_num == 1) {
                    speed *= 5.0f;
                } else if (view_num == 2) {
                    speed *= 2.5f;
                } else if (view_num == 3) {
                    speed *= 1.25f;
                }
            }
            speed *= 16.933332f;
            if (speed < 1.0f) {
                clamped = 1.0f;
            } else if (speed > 127.0f) {
                clamped = 127.0f;
            } else {
                clamped = speed;
            }
            engine = camera_quantize_u8(clamped);
            /* compared with the machine of the view's slot, not with `other` (as in the original) */
            if (*order != sp->car) {
                is_player = 0;
                if (player_car[0] == *order) {
                    is_player = 1;
                }
                if (player_car[1] == *order) {
                    is_player = 1;
                }
                if (player_car[2] == *order) {
                    is_player = 1;
                }
                if (player_car[3] == *order) {
                    is_player = 1;
                }
                *order = *order; /* (the original stores the entry back unchanged) */
                other->car = *order;
                if (is_player == 0) {
                    other->flags |= SOUND_PLAYER_PITCH_NOW | SOUND_PLAYER_ENGINE_GLIDE;
                    other->sound_kind = g_main_loop_count % 3 + 1;
                    sound_se_send(slot, 0xA5000000, other->sound_kind);
                } else {
                    other->flags &= ~SOUND_PLAYER_PITCH_NOW;
                }
            }
            other->cam_dist_sq = s_camera_car_dist[*order];
            other->volume = level;
            other->pan = pan;
            other->depth = depth;
            other->car_volume = (u8)scaled;
            if (other->flags & SOUND_PLAYER_ENGINE_GLIDE) {
                diff = other->engine - engine;
                if (diff > 4) { /* abs() of the u8 difference in the original */
                    if (diff > 0) {
                        other->engine += 4;
                    } else {
                        other->engine -= 4;
                    }
                } else {
                    other->flags &= ~SOUND_PLAYER_ENGINE_GLIDE;
                }
            } else {
                other->engine = engine;
            }
            sound_car_doppler(slot, engine, cur_view, &coarse, &fine);
            if (level != 0) {
                sasnd_send_control(1, 0x10, 0xB0270000, level);
                sasnd_send_control(1, 0x10, 0xB02A0000, pan);
            }
            sound_car_state_se(*order, slot);
            sound_car_flag_se(*order);
            flags = car_get_flags(*order);
            if ((u8)scaled != 0 && !(flags & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE))) {
                /* the slot commands of the other machines are spread over four frames */
                if (((g_main_loop_count + other_index) & 3) == 0) {
                    sound_se_send(slot, 0xA5100000, (u8)scaled);
                    sound_se_send(slot, 0xA5200000, pan);
                    sound_se_send(slot, 0xA7000000, coarse);
                    sound_se_send(slot, 0xA7100000, fine);
                    sound_se_send(slot, 0xA6000000, engine);
                }
                if ((car_get_flags3(*order) & CAR_FLAG3_JUMP_PLATE) &&
                    car_get_speed(*order) > CAMERA_SPEED_SE_MIN && !(other->flags & SOUND_PLAYER_SPEED_SE)) {
                    sound_se_play(0xA90A0700);
                    other->flags |= SOUND_PLAYER_SPEED_SE;
                } else {
                    other->flags &= ~SOUND_PLAYER_SPEED_SE;
                }
            } else if (other->car != 0xFF) {
                sound_se_send(slot, 0xA6000000, 0);
                sound_se_send(slot, 0xA5100000, 0);
                other->car = 0xFF;
            }
            *other_flags = flags;
            other_done++;
            other_scale++;
            other++;
            other_flags++;
            slot++;
        }
        order++;
        other_index++;
    }
}

/* port: the original's sound code writes and reads two bytes of s_camera_car_dist (sound.c sound_car_counter: the
 * landing counters of "no machine", 0x6F566 and 0x6F567 = bytes 2 and 3 of the 17th float). `orig` is the console's
 * address; the host keeps the floats in its own byte order. */
u8* camera_car_dist_orig_byte(u32 orig) {
    u32 offset = orig - 0x6F524;

    if (offset >= sizeof(s_camera_car_dist)) {
        return NULL;
    }
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return (u8*)s_camera_car_dist + offset;
#else
    return (u8*)s_camera_car_dist + (offset ^ 3);
#endif
}

/* qsort comparison of two entries of s_camera_car_order: the nearer machine first. */
/* @orig main_rel 0x00008250 */
static int camera_sound_compare_dist(const void* a, const void* b) {
    f32 dist_a = s_camera_car_dist[*(const u8*)a];
    f32 dist_b = s_camera_car_dist[*(const u8*)b];

    if (dist_a < dist_b) {
        return -1;
    }
    return dist_a != dist_b;
}

/* camera_set_type's set-up of CAMERA_TYPE_PLAYER: each machine with a camera (car_get_camera_index not -1) is
 * followed by that game camera (the others follow none, -1); the number of them picks the mode: 1 CAMERA_MODE_1P,
 * 2 and 3 by layout_2p / layout_3p, 4 CAMERA_MODE_4P; none: OSPanic "no car camera set.". Caller:
 * camera_set_type. */
/* @orig main_rel 0x00008298 */
void camera_setup_player_mode(s8 type) {
    s8 camera_num;
    s32 car_num;
    s32 i;
    s8 index;

    (void)type;
    camera_num = 0;
    car_num = (s8)car_get_num();
    s_game_cameras[0].target = -1;
    s_game_cameras[1].target = -1;
    s_game_cameras[2].target = -1;
    s_game_cameras[3].target = -1;
    for (i = 0; i < car_num; i++) {
        index = (s8)car_get_camera_index(i);
        if (index != -1) {
            s_game_cameras[index].target = i;
            camera_num++;
        }
    }
    /* The mode by the number of followed machines. */
    switch (camera_num) {
        case 0:
            OSPanic("camera.c", 0x7D2, "no car camera set.");
            break;
        case 1:
            s_camera_mgr->mode = CAMERA_MODE_1P;
            break;
        case 2:
            switch (s_camera_mgr->layout_2p) {
                case 0:
                    s_camera_mgr->mode = CAMERA_MODE_2P_TOP_BOTTOM;
                    break;
                case 1:
                    s_camera_mgr->mode = CAMERA_MODE_2P_LEFT_RIGHT;
                    break;
            }
            break;
        case 3:
            switch (s_camera_mgr->layout_3p) {
                case 0:
                    s_camera_mgr->mode = CAMERA_MODE_3P_TOP;
                    break;
                case 1:
                    s_camera_mgr->mode = CAMERA_MODE_3P_TOP_P2;
                    break;
                case 2:
                    s_camera_mgr->mode = CAMERA_MODE_3P_BOTTOM;
                    break;
                case 3:
                    s_camera_mgr->mode = CAMERA_MODE_3P_LIVE;
                    break;
                case 4:
                    s_camera_mgr->mode = CAMERA_MODE_3P_LIVE;
                    break;
            }
            break;
        case 4:
            s_camera_mgr->mode = CAMERA_MODE_4P;
            break;
    }
}

/* camera_set_type's set-up of CAMERA_TYPE_LIVE, _LIVE_PIP and _LIVE_TABLE: the live camera follows the first
 * machine with Car.camera_index 0 (-1 if none) and gets LIVE_CAMERA_FLAG_00100000 when LiveCamera.cut is set; the
 * mode becomes CAMERA_MODE_LIVE, or CAMERA_MODE_LIVE_PIP with game camera 0 on the same machine. Caller:
 * camera_set_type. */
/* @orig main_rel 0x0000847C */
void camera_setup_live_mode(s8 type) {
    s32 i;

    s_camera_car_num = (s8)car_get_num();
    s_live_camera->target = -1;
    for (i = 0; i < s_camera_car_num; i++) {
        if ((s8)car_get_camera_index(i) == 0) {
            s_live_camera->target = i;
            break;
        }
    }
    if (s_live_camera->cut != 0) {
        s_live_camera->flags |= LIVE_CAMERA_FLAG_00100000;
    }
    if (type == CAMERA_TYPE_LIVE) {
        s_camera_mgr->mode = CAMERA_MODE_LIVE;
    } else if (type == CAMERA_TYPE_LIVE_PIP) {
        s_camera_mgr->mode = CAMERA_MODE_LIVE_PIP;
        s_game_cameras[0].target = s_live_camera->target;
    } else if (type == CAMERA_TYPE_LIVE_TABLE) {
        s_camera_mgr->mode = CAMERA_MODE_LIVE;
    }
}

/* camera_set_type's set-up of CAMERA_TYPE_FIX: CAMERA_MODE_FIX, starts g_fix_camera (fix_camera_init with the
 * screen's aspect) and adds its event "FixCameraExec" to exec_list. Caller: camera_set_type. */
/* @orig main_rel 0x0000857C */
void camera_setup_fix_mode(s8 type) {
    s32 id;

    (void)type;
    s_camera_mgr->mode = CAMERA_MODE_FIX;
    s_fix_camera = &g_fix_camera;
    fix_camera_init(s_fix_camera, prog_get_aspect());
    event_set_list(s_camera_mgr->exec_list);
    id = event_add("FixCameraExec", fix_camera_exec, s_fix_camera, CAMERA_EVENT_LEVEL_CAMERA);
    s_camera_mgr->exec_events[s_camera_mgr->exec_event_num++] = id;
}

/* The machine game camera `view` follows (Camera.target; -1: none). Caller: game_event_arrow_draw. */
/* @orig main_rel 0x00008628 */
s16 camera_get_game_target(u8 view) { return s_game_cameras[view].target; }

/* Sets g_camera_selected_value, which no code of the game reads. Callers: live_camera_switch_target,
 * live_camera_choose_next. */
/* @orig main_rel 0x00008648 */
void camera_set_selected_value(u8 value) { g_camera_selected_value = value; }

/* Sets s_camera_wide_fov_mode: in wide screen camera_set_view multiplies the field of view by 0.8660254 (cos 30
 * degrees) with mode 1 and by 0.75 with mode 2. Callers: interview_setup, mode_on_change, game_setup_racers,
 * game_exit, winning_setup. */
/* @orig main_rel 0x00008654 */
void camera_set_wide_fov_mode(u8 mode) { s_camera_wide_fov_mode = mode; }

/* The size of the current view as a fraction of the screen (camera_get_view_size of camera_get_current_view).
 * Returns 1 every time: camera_get_view_size returns 1 or -1, both non-zero, so the -1 path is not reached;
 * without a manager the sizes are 0 (the note below). Callers: car_model_select_lod, car_port_disp_display_only. */
/* @orig main_rel 0x00008660 */
s32 camera_get_current_view_size(f32* width, f32* height) {
    /* port: initialised; the original copies them undefined when there is no manager */
    f32 view_width = 0.0f;
    f32 view_height = 0.0f;

    if (camera_get_view_size(camera_get_current_view(), &view_width, &view_height) != 0) {
        *width = view_width;
        *height = view_height;
        return 1;
    }
    *width = 0.0f;
    *height = 0.0f;
    return -1;
}

/* The size of view `view` as a fraction of the screen (CameraManager.view_size, which camera_set_view sets; 1 x 1
 * with CAMERA_MGR_FLAG_STATE): returns 1, or -1 without a manager (sizes not written). Caller:
 * camera_get_current_view_size. */
/* @orig main_rel 0x00008708 */
s32 camera_get_view_size(s32 view, f32* width, f32* height) {
    if (s_camera_mgr == NULL) {
        return -1;
    }
    if (s_camera_mgr->flags & CAMERA_MGR_FLAG_STATE) {
        *width = 1.0f;
        *height = 1.0f;
        return 1;
    }
    *width = s_camera_mgr->view_size[view].width;
    *height = s_camera_mgr->view_size[view].height;
    return 1;
}

/* Starts or adds to the live camera's shake: sets shake_active, adds `impulse` to shake_velocity and keeps the larger
 * of shake_frames and `frames` (-1, endless, when either is negative). Caller: live_camera_course_update. */
/* @orig main_rel 0x00008770 */
void live_camera_set_shake(s32 frames, const Vec* impulse) {
    if (s_live_camera == NULL) {
        OSPanic("camera.c", 0x89A, "live_camera is NULL at set shake.\n");
    }
    s_live_camera->shake_active = 1;
    s_live_camera->shake_velocity.x += impulse->x;
    s_live_camera->shake_velocity.y += impulse->y;
    s_live_camera->shake_velocity.z += impulse->z;
    if (frames < 0 || s_live_camera->shake_frames < 0) {
        s_live_camera->shake_frames = -1;
    } else if (s_live_camera->shake_frames < frames) {
        s_live_camera->shake_frames = frames;
    }
}

/* Ends the live camera's shake: clears shake_active, shake_frames, shake_offset, shake_velocity and the vector at
 * offset 0x0E4 of LiveCamera.
 * Callers: game_camera_apply_shake, live_camera_init, live_camera_apply_shake, live_camera_course_update. */
/* @orig main_rel 0x00008840 */
void live_camera_stop_shake(void) {
    if (s_live_camera == NULL) {
        OSPanic("camera.c", 0x8B6, "live_camera is NULL at stop shake.\n");
    }
    s_live_camera->shake_active = 0;
    s_live_camera->shake_frames = 0;
    s_live_camera->shake_offset.x = 0.0f;
    s_live_camera->shake_offset.y = 0.0f;
    s_live_camera->shake_offset.z = 0.0f;
    s_live_camera->shake_velocity.x = 0.0f;
    s_live_camera->shake_velocity.y = 0.0f;
    s_live_camera->shake_velocity.z = 0.0f;
    s_live_camera->unk_0E4.x = 0.0f;
    s_live_camera->unk_0E4.y = 0.0f;
    s_live_camera->unk_0E4.z = 0.0f;
    /* (the original clears unk_0E4 twice) */
    s_live_camera->unk_0E4.x = 0.0f;
    s_live_camera->unk_0E4.y = 0.0f;
    s_live_camera->unk_0E4.z = 0.0f;
}

/* Starts or adds to the shake of game camera `view` (nothing for view < 0) when it follows machine `car`: sets
 * shake_active, adds `impulse` to shake_velocity and, x and z swapped, to shake_at_velocity, and keeps the larger of
 * shake_frames and `frames` (-1, endless, when either is negative). A camera that follows another machine has its
 * shake stopped instead (game_camera_stop_shake). Caller: effect_car_explode. */
/* @orig main_rel 0x000088D8 */
void game_camera_set_shake(s16 view, s16 car, s32 frames, const Vec* impulse) {
    Camera* cam;

    if (view < 0) {
        return;
    }
    if (s_game_cameras + view == NULL) {
        OSPanic("camera.c", 0x8D1, "game_camera is NULL at set shake.\n");
    }
    cam = &s_game_cameras[view];
    if (car != cam->target) {
        game_camera_stop_shake(view);
        return;
    }
    cam->shake_active = 1;
    cam->shake_velocity.x += impulse->x;
    cam->shake_velocity.y += impulse->y;
    cam->shake_velocity.z += impulse->z;
    cam->shake_at_velocity.x += impulse->z;
    cam->shake_at_velocity.y += impulse->y;
    cam->shake_at_velocity.z += impulse->x;
    if (frames < 0 || cam->shake_frames < 0) {
        cam->shake_frames = -1;
    } else if (cam->shake_frames < frames) {
        cam->shake_frames = frames;
    }
}

/* Ends the shake of game camera `view` (nothing for view < 0): clears shake_active, shake_frames, shake_offset,
 * shake_velocity and shake_at_offset.
 * Callers: camera_restart, game_camera_set_shake, game_camera_init, live_camera_switch_target. */
/* @orig main_rel 0x00008A0C */
void game_camera_stop_shake(s16 view) {
    Camera* cam;

    if (view < 0) {
        return;
    }
    if (s_game_cameras + view == NULL) {
        OSPanic("camera.c", 0x8F8, "game_camera is NULL at set shake.\n");
    }
    cam = &s_game_cameras[view];
    cam->shake_active = 0;
    cam->shake_frames = 0;
    cam->shake_offset.x = 0.0f;
    cam->shake_offset.y = 0.0f;
    cam->shake_offset.z = 0.0f;
    cam->shake_velocity.x = 0.0f;
    cam->shake_velocity.y = 0.0f;
    cam->shake_velocity.z = 0.0f;
    cam->shake_at_offset.x = 0.0f;
    cam->shake_at_offset.y = 0.0f;
    cam->shake_at_offset.z = 0.0f;
    /* (the original clears shake_at_offset twice) */
    cam->shake_at_offset.x = 0.0f;
    cam->shake_at_offset.y = 0.0f;
    cam->shake_at_offset.z = 0.0f;
}

/* Starts game camera 0 again (game_camera_init with the screen's aspect). Caller: operation_watch_update. */
/* @orig main_rel 0x00008AC0 */
void camera_init_main(void) { game_camera_init(s_game_cameras, prog_get_aspect()); }

/* The live camera (s_live_camera; NULL without a manager). Caller: winning_run_update. */
/* @orig main_rel 0x00008AF0 */
LiveCamera* camera_get_live_camera(void) { return s_live_camera; }

/* The first of the CAMERA_GAME_NUM game cameras (s_game_cameras). Callers: parity_game_objects, phys_shadow_draw,
 * phys_shadow_pre_render. */
/* @orig main_rel 0x00008B00 */
Camera* camera_get_game_cameras(void) { return s_game_cameras; }

/* The three keys of game camera `cam`'s zoom row. Row 0 (the cockpit view), when the machine's model has a pilot:
 * heights 0.3 above seat.y, distance seat.z, pitches 0, 0 and 0x1AAA. Else the keys of s_camera_zoom_keys, their
 * heights lower by 0.3 in wide screen (by 1.1 for rows 2 and 3). Callers: game_camera_init, game_camera_exec. */
/* @orig main_rel 0x00008B10 */
void camera_get_zoom_keys(const Camera* cam, CameraZoomKey keys[CAMERA_ZOOM_KEY_NUM]) {
    SelMachineModel* model;
    Driver* pilot;
    f32 offset;

    model = car_model_get((s8)cam->target);
    if (cam->zoom == 0 && model != NULL && model->drivers[0] != NULL) {
        /* the cockpit view: from the pilot's seat */
        pilot = model->drivers[0];
        keys[0].height = 0.3f + pilot->seat.y;
        keys[0].distance = pilot->seat.z;
        keys[0].angle = 0;
        keys[1].height = 0.3f + pilot->seat.y;
        keys[1].distance = pilot->seat.z;
        keys[1].angle = 0;
        keys[2].height = 0.3f + pilot->seat.y;
        keys[2].distance = pilot->seat.z;
        keys[2].angle = 0x1AAA;
        return;
    }
    keys[0].height = s_camera_zoom_keys[cam->zoom][0].height;
    keys[0].distance = s_camera_zoom_keys[cam->zoom][0].distance;
    keys[0].angle = s_camera_zoom_keys[cam->zoom][0].angle;
    keys[1].height = s_camera_zoom_keys[cam->zoom][1].height;
    keys[1].distance = s_camera_zoom_keys[cam->zoom][1].distance;
    keys[1].angle = s_camera_zoom_keys[cam->zoom][1].angle;
    keys[2].height = s_camera_zoom_keys[cam->zoom][2].height;
    keys[2].distance = s_camera_zoom_keys[cam->zoom][2].distance;
    keys[2].angle = s_camera_zoom_keys[cam->zoom][2].angle;
    if (prog_is_wide_screen()) {
        /* wide screen: a lower camera */
        switch (cam->zoom) {
            case 1:
                offset = 0.3f;
                break;
            case 2:
                offset = 1.1f;
                break;
            case 3:
                offset = 1.1f;
                break;
            default:
                offset = 0.3f;
                break;
        }
        keys[0].height -= offset;
        keys[1].height -= offset;
        keys[2].height -= offset;
    }
}

/* Starts game camera `cam` behind its machine: the zoom row (in a single view the saved camera mode of the
 * progress data, except in replays), the eye and the point looked at from the first key of the row, the up
 * vector of the machine, field of view 55; then moves it toward the third key by how high the course ahead
 * is. */
/* @orig main_rel 0x00008D08 */
static void game_camera_init(Camera* cam, f32 aspect) {
    CameraZoomKey keys[CAMERA_ZOOM_KEY_NUM];
    Vec pos;
    Vec up;
    Vec eye_offset;
    Mtx mtx;
    Vec car_pos;

    cam->kind = CAMERA_KIND_CHASE;
    cam->zoom = 1;
    if (camera_get_view_num() == 1 && replay_is_playing() == 0) {
        cam->zoom = progress_get_camera_mode();
    }
    cam->prev_zoom = cam->zoom;
    camera_get_zoom_keys(cam, keys);
    car_get_pos(cam->target, &pos);
    car_get_orientation(cam->target, cam->target_mtx);
    mathutil_mtxA_sq_from_mtx(cam->target_mtx);
    camera_mtxA_set_translation(&pos);
    up.x = 0.0f;
    up.y = 1.0f;
    up.z = 0.0f;
    mathutil_mtxA_tf_vec(&up, &cam->up);
    eye_offset.x = 0.0f;
    eye_offset.y = keys[0].height;
    eye_offset.z = keys[0].distance;
    cam->eye_offset = eye_offset;
    cam->angle = keys[0].angle;
    cam->fovy = 55.0f;
    cam->aspect = aspect;
    cam->prev_speed = 0.0f;
    cam->timer = 0;
    cam->eye_drop = 0.0f;
    cam->at_drop = 0.0f;
    cam->fovy_frames = 0;
    mathutil_mtxA_sq_from_mtx(cam->target_mtx);
    camera_mtxA_set_translation(&pos);
    mathutil_mtxA_tf_point(&cam->eye_offset, &cam->eye);
    mathutil_mtxA_sq_from_mtx(cam->target_mtx);
    camera_mtxA_set_translation(&cam->eye);
    mathutil_mtxA_rotate_x(cam->angle);
    camera_mtxA_get_point_z(&cam->at, -10.0f);
    cam->start_eye = cam->eye;
    cam->blend = 0.0f;
    cam->blend_speed = 0.0f;
    cam->roll = 0;
    cam->blend_timer = -1;
    cam->at_offset.x = 0.0f;
    cam->at_offset.y = 0.0f;
    cam->at_offset.z = -1.0f;
    car_get_pos(cam->target, &car_pos);
    car_get_orientation(cam->target, mtx);
    mathutil_mtxA_sq_from_mtx(mtx);
    camera_mtxA_set_translation(&car_pos);
    cam->rise = game_camera_measure_rise(cam);
    cam->timer = 0;
    if (cam->zoom < 5) {
        cam->eye_offset.y = cam->eye_offset.y + cam->rise * (keys[2].height - cam->eye_offset.y);
        /* (the original subtracts eye_offset.y, not eye_offset.z, from the distance here) */
        cam->eye_offset.z = cam->eye_offset.z + cam->rise * (keys[2].distance - cam->eye_offset.y);
        cam->angle = (s16)(s32)(cam->angle + cam->rise * (keys[2].angle - cam->angle) * 0.5);
        mathutil_mtxA_sq_from_mtx(cam->target_mtx);
        camera_mtxA_set_translation(&pos);
        mathutil_mtxA_tf_point(&cam->eye_offset, &cam->eye);
        mathutil_mtxA_sq_from_mtx(cam->target_mtx);
        camera_mtxA_set_translation(&cam->eye);
        mathutil_mtxA_rotate_x(cam->angle);
        camera_mtxA_get_point_z(&cam->at, -10.0f);
    }
    game_camera_stop_shake(camera_get_current_view());
}

/* The event of a game camera ("GameCameraExec", `arg` the Camera): updates its kind and zoom row from its
 * machine, moves it by Camera.kind, puts back a camera that is not finite (with a debug message), keeps the
 * previous view matrix, builds the view matrix (looking at the point; the scripted moves roll with the
 * machine's up vector) and the view frustum. */
/* @orig main_rel 0x000090E0 */
static void game_camera_exec(void* arg) {
    Camera* cam = arg;
    CameraZoomKey keys[CAMERA_ZOOM_KEY_NUM];
    Mtx mtx;
    Mtx view;
    Vec pos;
    Vec up;
    Vec delta;
    Vec offset;
    Vec target_eye;
    Vec target_at;
    S16Vec rot;
    s32 wheel;
    s32 round;
    s32 bad;
    Car* car;
    CarCourse* course;
    u32 flags;
    f32 speed;
    s8 player;

    player = (s8)car_get_player(cam->target);
    if (player == -1) {
        wheel = 0;
    } else {
        switch (pad_get_kind(player)) {
            case PAD_KIND_WHEEL:
            case PAD_KIND_WHEEL_PEDALS:
            case PAD_KIND_FIXED:
                wheel = 1;
                break;
            default:
                wheel = 0;
                break;
        }
    }
    mathutil_mtxA_push();
    cam->prev_eye = cam->eye;
    car = car_get(cam->target);
    course = car_get_course(cam->target);
    car_get_pos(cam->target, &pos);
    car_get_orientation(cam->target, mtx);
    speed = car_get_speed(cam->target);
    flags = car_get_flags(cam->target);
    if (course != NULL) {
        if (course->seg_flags & COLI_SEG_FLAG_ROUND_CLOSED) {
            round = 1;
        } else {
            round = 0;
        }
    } else {
        round = 0;
    }
    game_camera_update_kind(cam);
    switch (cam->kind) {
        case CAMERA_KIND_CHASE: {
            f32 t;
            f32 height;
            f32 distance;
            f32 fovy;
            f32 rate;
            f32 slerp;
            f64 x;
            s16 angle;
            u32 drift;

            cam->frames = 0;
            game_camera_update_zoom(cam);
            camera_get_zoom_keys(cam, keys);
            /* the speed as a part of 1500 km/h: between the first and the second key of the row */
            t = speed >= 0.0f ? (speed <= 1500.0f ? speed : 1500.0f) : 0.0f;
            if (!isfinite(t)) {
                t = 0.0f;
            }
            t = t / 1500.0f;
            height = keys[0].height + t * (keys[1].height - keys[0].height);
            angle = (s16)(s32)(keys[0].angle + t * (keys[1].angle - keys[0].angle));
            distance = keys[0].distance + t * (keys[1].distance - keys[0].distance);
            fovy = 53.0f * (t * t);
            if (camera_get_mode() == CAMERA_MODE_2P_TOP_BOTTOM) {
                fovy = fovy / 3.0f;
            }
            fovy = 55.0f + fovy;
            if (cam->zoom == 3) {
                fovy = 55.0f;
                height = keys[0].height;
                distance = keys[0].distance;
                angle = keys[0].angle;
            }
            if (cam->zoom < 5) {
                /* toward the third key by how high the course ahead is */
                game_camera_measure_rise(cam);
                height = height + cam->rise * (keys[2].height - height);
                distance = distance + cam->rise * (keys[2].distance - distance);
                angle = (s16)(s32)(angle + cam->rise * (keys[2].angle - angle) * 0.5);
            }
            x = 0.05 - 0.00004f * speed;
            rate = (f32)(x >= 0.01f ? (x <= 0.05 ? x : 0.05) : 0.01f);
            if (flags & (CAR_FLAG_DASH_START | CAR_FLAG_ACTION_Y)) {
                f32 wide = cam->fovy * 1.35f;

                cam->wide_fovy = wide >= 80.0f ? (wide <= 108.0f ? wide : 108.0f) : 80.0f;
                if (camera_get_mode() == CAMERA_MODE_2P_TOP_BOTTOM) {
                    wide = cam->fovy * 1.2f;
                    cam->wide_fovy = wide >= cam->fovy ? (wide <= 90.0f ? wide : 90.0f) : cam->fovy;
                }
            } else if ((flags & CAR_FLAG_BOOSTING) && cam->zoom != 3) {
                if (cam->fovy_frames < 20) {
                    cam->fovy_frames++;
                }
                if (cam->fovy_frames > 10) {
                    if (cam->prev_speed < speed) {
                        cam->fovy = cam->fovy + 0.2f * (cam->wide_fovy - cam->fovy);
                    } else {
                        cam->fovy = cam->fovy + 0.01 * (fovy - cam->fovy);
                    }
                    cam->prev_speed = speed;
                } else {
                    if (cam->zoom == 2) {
                        cam->fovy = cam->fovy + 0.05f * (80.0f - cam->fovy);
                    } else {
                        cam->fovy = cam->fovy + 0.1f * (80.0f - cam->fovy);
                    }
                    if (camera_get_mode() == CAMERA_MODE_2P_TOP_BOTTOM) {
                        cam->fovy = cam->fovy + 0.1f * (fovy - cam->fovy);
                    }
                }
            } else {
                if (cam->fovy_frames > 0) {
                    cam->fovy_frames--;
                }
                if (cam->fovy_frames > 10) {
                    if (cam->prev_speed < speed) {
                        cam->fovy = cam->fovy + 0.2f * (cam->wide_fovy - cam->fovy);
                    } else {
                        cam->fovy = cam->fovy + 0.01 * (fovy - cam->fovy);
                    }
                    cam->prev_speed = speed;
                } else {
                    cam->fovy = cam->fovy + rate * (fovy - cam->fovy);
                }
            }
            cam->eye_offset.y = cam->eye_offset.y + 0.15 * (height - cam->eye_offset.y);
            cam->eye_offset.z = cam->eye_offset.z + 0.15 * (distance - cam->eye_offset.z);
            cam->angle = (s16)(s32)(cam->angle + 0.15 * (angle - cam->angle));

            /* the orientation the camera turns toward: the direction the machine moves in (or a clamped
             * version of it while drifting), else the machine's own orientation; plus the yaw of
             * Car.body_yaw */
            camera_get_position_delta((u8)cam->target, &delta);
            if (wheel == 0 && car_any_point_scraping(cam->target) == 1 && cam->zoom != 0 &&
                !(flags & CAR_FLAG_NO_SCRAPE_CAMERA)) {
                mtxa_from_pos_dir_up(&cam->eye, &cam->up, &delta);
                mathutil_mtxA_to_mtx(view);
            } else if ((flags & CAR_FLAG_AIRBORNE) && cam->zoom != 0 && 0.0f == car->ground_proximity) {
                mathutil_mtxA_sq_from_mtx(mtx);
                mathutil_mtxA_rigid_inv_tf_vec(&delta, &delta);
                mathutil_vec_to_euler(&delta, &rot);
                if (rot.x > -0x100) {
                    rot.x = -0x100;
                }
                if (rot.x < -0x500) {
                    rot.x = -0x500;
                }
                if (rot.y > 100) {
                    rot.y = 100;
                }
                if (rot.y < -100) {
                    rot.y = -100;
                }
                mathutil_mtxA_push();
                mathutil_euler_to_vec(&rot, &delta, 1.0f);
                mathutil_mtxA_pop();
                mathutil_mtxA_tf_vec(&delta, &delta);
                mtxa_from_pos_dir_up(&cam->eye, &cam->up, &delta);
                mathutil_mtxA_to_mtx(view);
            } else {
                mathutil_mtx_copy(mtx, view);
            }
            mathutil_mtxA_from_mtx(view);
            /* 182.04445: 0x10000 / 360 (degrees to a 16-bit angle) */
            mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (s16)(s32)(0.4f * car->body_yaw)));
            mathutil_mtxA_to_mtx(view);
            slerp = speed / 5000.0f;
            slerp = (f32)(slerp >= 0.05 ? (slerp <= 0.12 ? slerp : 0.12) : 0.05);
            slerp = slerp * car_get_camera_turn_follow(cam->target);
            if (cam->zoom == 2) {
                slerp = slerp * 1.2;
            }
            if (cam->zoom == 3) {
                slerp = slerp * 1.4;
            }
            if (cam->zoom == 0) {
                slerp = 0.2f;
            }
            if (round) {
                game_camera_course_facing(car);
                slerp = 0.2f;
            }
            if (car_get_camera_course_lock(cam->target) == 0) {
                mtx_slerp_rotation(cam->target_mtx, view, cam->target_mtx, slerp);
            }
            mathutil_mtxA_sq_from_mtx(cam->target_mtx);
            camera_mtxA_set_translation(&pos);
            mathutil_mtxA_tf_point(&cam->eye_offset, &cam->eye);
            camera_mtxA_set_translation(&cam->eye);
            mathutil_mtxA_rotate_x(cam->angle);
            camera_mtxA_get_point_z(&cam->at, -10.0f);

            /* the up vector: toward the course's or the machine's */
            if (car_get_camera_course_lock(cam->target) != 0) {
                car_get_course_up(cam->target, &up);
            } else {
                mathutil_mtxA_sq_from_mtx(mtx);
                camera_mtxA_set_translation(&pos);
                up.x = 0.0f;
                up.y = 1.0f;
                up.z = 0.0f;
                mathutil_mtxA_tf_vec(&up, &up);
            }
            drift = flags & CAR_FLAG_AIRBORNE;
            slerp = drift ? 0.3f : 0.1f;
            slerp = slerp * car_get_camera_up_follow(cam->target);
            if (cam->zoom == 2) {
                slerp = slerp * 1.2;
            }
            if (cam->zoom == 3) {
                slerp = slerp * 1.7;
            }
            if (cam->zoom == 0) {
                slerp = 0.2f;
            }
            mathutil_vec_lerp(slerp, &cam->up, &up, &cam->up);

            /* zoom rows 1, 2 and 4: after 2 frames of CAR_FLAG_AIRBORNE the eye and the point looked at
             * sink (rise in round tubes and on courses 0x21 and 0x57) */
            if (cam->zoom == 1 || cam->zoom == 2 || cam->zoom == 4) {
                s32 sink = 0;

                if (drift) {
                    if (cam->timer < 5) {
                        cam->timer++;
                    }
                } else {
                    cam->timer = 0;
                }
                if (cam->timer > 1) {
                    sink = 1;
                }
                if (sink) {
                    s32 up_side;

                    if (round) {
                        up_side = 1;
                    } else {
                        s16 course_id = stage_get_course();

                        up_side = 0;
                        if (course_id == 0x21 || course_id == 0x57) {
                            up_side = 1;
                        }
                    }
                    if (up_side) {
                        switch (cam->zoom) {
                            case 4: {
                                x = 0.2 - 0.04 * (3.0f - cam->eye_drop);
                                x = x >= 0.08 ? (x <= 0.2 ? x : 0.2) : 0.08;
                                cam->eye_drop = cam->eye_drop + (-0.5f - cam->eye_drop) * x;
                                x = 0.2 - 0.04 * (3.0f - cam->at_drop);
                                x = x >= 0.08 ? (x <= 0.2 ? x : 0.2) : 0.08;
                                cam->at_drop = cam->at_drop + (0.5f - cam->at_drop) * x;
                                break;
                            }
                            case 1: {
                                x = 0.2 - 0.04 * (3.0f - cam->eye_drop);
                                x = x >= 0.08 ? (x <= 0.1 ? x : 0.1) : 0.08;
                                cam->eye_drop = cam->eye_drop + (-1.5f - cam->eye_drop) * x;
                                x = 0.2 - 0.04 * (3.0f - cam->at_drop);
                                x = x >= 0.08 ? (x <= 0.1 ? x : 0.1) : 0.08;
                                cam->at_drop = cam->at_drop + (1.5f - cam->at_drop) * x;
                                break;
                            }
                            case 2:
                                cam->eye_drop = cam->eye_drop + 0.2f * (-2.3f - cam->eye_drop);
                                cam->at_drop = cam->at_drop + 0.2f * (2.3f - cam->at_drop);
                                break;
                            default:
                                cam->eye_drop = cam->eye_drop + 0.2f * (-2.3f - cam->eye_drop);
                                cam->at_drop = cam->at_drop + 0.2f * (2.3f - cam->at_drop);
                                break;
                        }
                    } else {
                        switch (cam->zoom) {
                            case 4: {
                                x = 0.2 - 0.04 * (3.0f - cam->eye_drop);
                                x = x >= 0.08 ? (x <= 0.2 ? x : 0.2) : 0.08;
                                cam->eye_drop = cam->eye_drop + (0.5f - cam->eye_drop) * x;
                                x = 0.2 - 0.04 * (3.0f - cam->at_drop);
                                x = x >= 0.08 ? (x <= 0.2 ? x : 0.2) : 0.08;
                                cam->at_drop = cam->at_drop + (0.5f - cam->at_drop) * x;
                                break;
                            }
                            case 1: {
                                x = 0.2 - 0.04 * (3.0f - cam->eye_drop);
                                x = x >= 0.08 ? (x <= 0.2 ? x : 0.2) : 0.08;
                                cam->eye_drop = cam->eye_drop + (1.5f - cam->eye_drop) * x;
                                x = 0.2 - 0.04 * (3.0f - cam->at_drop);
                                x = x >= 0.08 ? (x <= 0.2 ? x : 0.2) : 0.08;
                                cam->at_drop = cam->at_drop + (1.5f - cam->at_drop) * x;
                                break;
                            }
                            case 2:
                                cam->eye_drop = cam->eye_drop + 0.2f * (2.3f - cam->eye_drop);
                                cam->at_drop = cam->at_drop + 0.2f * (2.3f - cam->at_drop);
                                break;
                            default:
                                cam->eye_drop = cam->eye_drop + 0.2f * (2.3f - cam->eye_drop);
                                cam->at_drop = cam->at_drop + 0.2f * (2.3f - cam->at_drop);
                                break;
                        }
                    }
                } else {
                    cam->eye_drop = cam->eye_drop + 0.05f * -cam->eye_drop;
                    cam->at_drop = cam->at_drop + 0.05f * -cam->at_drop;
                }
                mathutil_mtxA_sq_from_mtx(cam->target_mtx);
                camera_mtxA_set_translation(&pos);
                offset = cam->eye_offset;
                offset.y = offset.y - cam->eye_drop;
                mathutil_mtxA_tf_point(&offset, &cam->eye);
                mathutil_mtxA_rigid_inv_tf_point(&cam->at, &offset);
                offset.y = offset.y - cam->at_drop * 0.7f;
                mathutil_mtxA_tf_point(&offset, &cam->at);
            }
            if (camera_get_view_num() == 1 && replay_is_playing() == 0) {
                progress_set_camera_mode(cam->prev_zoom);
            }
            game_camera_apply_shake(cam);
            break;
        }
        case CAMERA_KIND_VIEWS: {
            const CameraFixedView* fixed;

            game_camera_update_zoom(cam);
            fixed = &s_camera_views[cam->zoom];
            mathutil_mtxA_sq_from_mtx(mtx);
            camera_mtxA_set_translation(&pos);
            mathutil_mtxA_tf_point(&fixed->eye, &cam->eye);
            mathutil_mtxA_tf_point(&fixed->at, &cam->at);
            cam->fovy = cam->fovy + 0.3 * (55.0 - cam->fovy);
            break;
        }
        case CAMERA_KIND_KEYS:
            if (cam->frames == 0) {
                game_camera_keys_start(cam);
            }
            game_camera_keys_update(cam);
            cam->frames++;
            break;
        case CAMERA_KIND_RESET: {
            Car* reset_car;
            Vec eye;

            if (150.0 == car_get_respawn_timer(cam->target)) {
                cam->start_eye = cam->eye;
                cam->blend = 0.0f;
                cam->blend_speed = 0.0f;
            }
            reset_car = car_get(cam->target);
            camera_get_zoom_keys(cam, keys);
            offset.x = 0.0f;
            offset.y = keys[0].height;
            offset.z = keys[0].distance;
            /* the eye behind the machine where it will be put back */
            mathutil_mtxA_from_mtx(reset_car->respawn_to_mtx);
            mathutil_mtxA_tf_point(&offset, &target_eye);
            up.x = 0.0f;
            up.y = 1.0f;
            up.z = 0.0f;
            mathutil_mtxA_tf_vec(&up, &up);
            mathutil_mtxA_sq_from_mtx(mtx);
            camera_mtxA_set_translation(&pos);
            mathutil_mtxA_tf_point(&offset, &eye);
            camera_mtxA_set_translation(&eye);
            mathutil_mtxA_rotate_x(keys[0].angle);
            camera_mtxA_get_point_z(&target_at, -10.0f);
            /* accelerates until Car.respawn_timer is down to 85, then brakes */
            if ((f32)((u32)car_get_respawn_timer(cam->target) - 20u) < 65.0f) {
                cam->blend_speed -= 1.0f / 4225.0f;
            } else {
                cam->blend_speed += 1.0f / 4225.0f;
            }
            cam->blend += cam->blend_speed;
            cam->blend = cam->blend >= 0.0f ? (cam->blend <= 1.0f ? cam->blend : 1.0f) : 0.0f;
            mathutil_vec_lerp(cam->blend, &cam->start_eye, &target_eye, &cam->eye);
            mathutil_vec_lerp(0.2f, &cam->at, &target_at, &cam->at);
            mathutil_vec_lerp(0.2f, &cam->up, &up, &cam->up);
            mathutil_mtx_copy(reset_car->orientation, cam->target_mtx);
            cam->fovy = cam->fovy + 0.3 * (55.0 - cam->fovy);
            break;
        }
        case CAMERA_KIND_FALL:
            if (!(car->flags2 & CAR_FLAG2_FALLEN)) {
                mathutil_vec_lerp(0.2f, &cam->at, &pos, &cam->at);
            }
            game_camera_apply_shake(cam);
            break;
        case CAMERA_KIND_COURSE: {
            Car* course_car;
            Vec at_offset;

            if (cam->blend_timer < 0) {
                cam->start_eye = cam->eye;
                cam->blend = 0.0f;
                cam->blend_speed = 0.0f;
                cam->blend_timer = 120;
            }
            if (cam->blend_timer != 0) {
                cam->blend_timer--;
            }
            course_car = car_get(cam->target);
            mathutil_mtxA_sq_from_mtx(mtx);
            camera_mtxA_set_translation(&pos);
            up.x = 0.0f;
            up.y = 1.0f;
            up.z = 0.0f;
            mathutil_mtxA_tf_vec(&up, &up);
            cam->zoom = 5;
            camera_get_zoom_keys(cam, keys);
            offset.x = 0.0f;
            offset.y = keys[0].height;
            offset.z = keys[0].distance;
            /* the eye behind the machine along the course (on its centre line unless in a round tube) */
            mtxa_from_pos_dir_up(&pos, &up, &course->forward);
            if (!(course->seg_flags & COLI_SEG_FLAG_ROUND_CLOSED)) {
                mathutil_mtxA_translate_xyz(-course->lateral, 0.0f, 0.0f);
            }
            mathutil_mtxA_tf_point(&offset, &target_eye);
            mathutil_mtxA_sq_from_mtx(mtx);
            camera_mtxA_set_translation(&pos);
            at_offset.x = 0.0f;
            at_offset.y = 3.0f;
            at_offset.z = 0.0f;
            mathutil_mtxA_tf_point(&at_offset, &target_at);
            /* accelerates for the first 60 frames, then brakes */
            if ((f32)(u32)cam->blend_timer < 60.0f) {
                cam->blend_speed -= 1.0f / 3600.0f;
            } else {
                cam->blend_speed += 1.0f / 3600.0f;
            }
            cam->blend += cam->blend_speed;
            cam->blend = cam->blend >= 0.0f ? (cam->blend <= 1.0f ? cam->blend : 1.0f) : 0.0f;
            if (cam->blend_timer == 0) {
                cam->blend = 1.0f;
            }
            mathutil_vec_lerp(cam->blend, &cam->start_eye, &target_eye, &cam->eye);
            mathutil_vec_lerp(0.2f, &cam->at, &target_at, &cam->at);
            mathutil_vec_lerp(0.2f, &cam->up, &up, &cam->up);
            mathutil_mtx_copy(course_car->orientation, cam->target_mtx);
            cam->fovy = cam->fovy + 0.3 * (55.0 - cam->fovy);
            game_camera_apply_shake(cam);
            break;
        }
        case CAMERA_KIND_HOLD:
        default:
            break;
    }

    /* a camera that is not finite is put back behind its machine */
    bad = 0;
    print_locate(20, 5);
    if (mtx_is_not_finite(cam->view_mtx)) {
        print_puts("NaN cam_mtx\n");
        bad = 1;
    }
    if (mtx_is_not_finite(cam->prev_view_mtx)) {
        print_puts("NaN cam_old_mtx\n");
        bad = 1;
    }
    if (vec_is_not_finite(&cam->eye)) {
        print_puts("NaN cam_pos\n");
        bad = 1;
    }
    if (vec_is_not_finite(&cam->up)) {
        print_puts("NaN cam_up_vec\n");
        bad = 1;
    }
    if (vec_is_not_finite(&cam->at)) {
        print_puts("NaN cam_intr\n");
        bad = 1;
    }
    if (!isfinite(cam->fovy)) {
        print_puts("NaN cam_pers\n");
        bad = 1;
    }
    if (!isfinite(cam->aspect)) {
        print_puts("NaN cam_asp\n");
        bad = 1;
    }
    if (bad) {
        mathutil_mtx_from_identity(cam->view_mtx);
        mathutil_mtx_from_identity(cam->prev_view_mtx);
        mathutil_mtx_from_identity(cam->target_mtx);
        cam->eye.x = 0.0f;
        cam->eye.y = 2.94f;
        cam->eye.z = 7.19 + 5.0f * cam->target;
        cam->prev_eye.x = 0.0f;
        cam->prev_eye.y = 2.94f;
        cam->prev_eye.z = 7.19 + 5.0f * cam->target;
        cam->at.x = 0.0f;
        cam->at.y = 1.0f;
        cam->at.z = 5.0f * cam->target;
        cam->up.x = 0.0f;
        cam->up.y = 1.0f;
        cam->up.z = 0.0f;
        cam->fovy = 55.0f;
        cam->aspect = prog_get_aspect();
    }
    mathutil_mtx_copy(cam->view_mtx, cam->prev_view_mtx);
    if (cam->kind == CAMERA_KIND_KEYS) {
        /* rolled by the up vector of the machine, seen from the camera */
        Vec car_up;
        Vec local_up;
        f32 sin_x;
        f32 cos_x;
        f32 sin_y;
        f32 cos_y;
        s16 rot_x;
        s16 rot_y;

        car_get_up(cam->target, &car_up);
        mathutil_ray_to_euler_xy(&cam->eye, &cam->at, &rot_x, &rot_y);
        mathutil_sin_cos(rot_x, &sin_x, &cos_x);
        mathutil_sin_cos(rot_y, &sin_y, &cos_y);
        mathutil_mtxA_from_rotate_y_sin_cos(sin_y, cos_y);
        mathutil_mtxA_rotate_x_sin_cos(sin_x, cos_x);
        mathutil_mtxA_rigid_inv_tf_vec(&car_up, &local_up);
        mathutil_mtxA_from_lookat_roll(&cam->eye, &cam->at,
                                       (s16)(cam->roll + (s16)-mathutil_atan2(local_up.x, local_up.y)));
    } else {
        mathutil_mtxA_from_lookat_up(&cam->eye, &cam->up, &cam->at);
    }
    mathutil_mtxA_to_mtx(cam->view_mtx);
    mathutil_mtxA_to_euler(&rot);
    view_frustum_set(&cam->eye, &rot, cam->fovy, cam->aspect, 0.0f, 0.0f);
    view_frustum_get(&cam->frustum);
    mathutil_mtxA_pop();
}

/* How high the course is 20 ahead of the machine of `cam` (a sweep from 13 above it to 13 below it), as 0..1
 * of the 3 from 1.2 below the machine up (0.3 in a round tube). Camera.rise eases toward it (0.08 of the
 * way) and the measure is returned. */
/* @orig main_rel 0x0000A888 */
static f32 game_camera_measure_rise(Camera* cam) {
    CarCourse* course;
    s32 round;
    Vec pos;
    Mtx mtx;
    Vec point;
    Vec hit;
    Vec from;
    Vec normal;
    f32 hit_t;
    s32 node;
    f64 height;
    f32 rise;

    mathutil_mtxA_push();
    course = car_get_course(cam->target);
    if (course == NULL) {
        /* (the original returns without popping matrix A) */
        return 0.0f;
    }
    round = (course->seg_flags & COLI_SEG_FLAG_ROUND_CLOSED) ? 1 : 0;
    car_get_pos(cam->target, &pos);
    car_get_orientation(cam->target, mtx);
    mathutil_mtxA_sq_from_mtx(mtx);
    camera_mtxA_set_translation(&pos);
    point.x = 0.0f;
    point.y = -13.0f;
    point.z = -20.0f;
    mathutil_mtxA_tf_point(&point, &hit);
    point.y = 13.0f;
    mathutil_mtxA_tf_point(&point, &from);
    node = coli_track_find_nearest_node(&from, &hit_t);
    coli_course_hit(&hit, &from, &hit_t, &normal, 0x80001, &node, 1, NULL, NULL, NULL);
    mathutil_mtxA_sq_from_mtx(mtx);
    camera_mtxA_set_translation(&pos);
    mathutil_mtxA_rigid_inv_tf_point(&hit, &hit);
    height = 1.2 + hit.y;
    rise = (f32)(height >= 0.0 ? (height <= 3.0 ? height : 3.0) : 0.0);
    rise = rise / 3.0;
    if (round) {
        rise = 0.3f;
    }
    cam->rise = cam->rise + 0.08 * (rise - cam->rise);
    mathutil_mtxA_pop();
    return rise;
}

/* Sets the kind of the camera of `cam`'s machine from the machine: the scripted moves after the goal (outside
 * story mode), the fall camera off the course, the reset camera (Car.respawn_timer 150), the chase camera again
 * (Car.respawn_timer 20), else its kind stays (a player's camera). */
/* @orig main_rel 0x0000AA54 */
static void game_camera_update_kind(Camera* cam) {
    s8 player;
    u8 view;
    s16 kind;

    player = (s8)car_get_player(cam->target);
    view = car_get_camera_index(cam->target);
    kind = camera_get_kind(view);
    if (g_game_mode != MD_STORY && (car_get_flags(cam->target) & CAR_FLAG_FINISHED)) {
        camera_set_kind(view, CAMERA_KIND_KEYS);
        return;
    }
    if (!(car_get_flags(cam->target) & CAR_FLAG_RESTORE)) {
        if (car_get_flags(cam->target) & CAR_FLAG_OFF_COURSE) {
            camera_set_kind(view, CAMERA_KIND_FALL);
            return;
        }
        if (car_get_flags(cam->target) & CAR_FLAG_NO_INPUT) {
            return;
        }
    }
    if (150.0 == car_get_respawn_timer(cam->target)) {
        camera_set_kind(view, CAMERA_KIND_RESET);
        return;
    }
    if (car_get_respawn_timer(cam->target) == 20) {
        camera_set_kind(view, CAMERA_KIND_CHASE);
        return;
    }
    if (player >= 0) {
        camera_set_kind(view, kind);
    }
}

/* The zoom row of the camera of `cam`'s machine (in replays the row of game camera 0, view 0): row 5 while the
 * machine is put back (Car.respawn_timer above 1), the row of before (prev_zoom) at respawn_timer 1, row 5 while it
 * gets no input; else, with a player, outside MD_TITLE and not paused, the player changes it (in replays controller
 * 1 with up / down, else with the "-" / "+" controls of the button assignment): rows 0..3 (0..11 for the fixed views
 * of CAMERA_KIND_VIEWS). */
/* @orig main_rel 0x0000ABAC */
static void game_camera_update_zoom(Camera* cam) {
    Car* car;
    s8 player;
    u8 view;
    s16 zoom;

    /* In a replay controller 1 and game camera 0's row; else the machine's player and camera. */
    car = car_get(cam->target);
    if (replay_is_playing()) {
        player = 0;
        view = 0;
        zoom = camera_get_zoom(0);
    } else {
        player = (s8)car_get_player(cam->target);
        view = car_get_camera_index(cam->target);
        zoom = camera_get_zoom(view);
    }
    /* Being put back: row 5, and the row of before (prev_zoom) at respawn_timer 1; no input: row 5. */
    if (car->respawn_timer > 1) {
        camera_set_zoom(view, 5);
        return;
    }
    if (car->respawn_timer == 1) {
        camera_set_zoom(view, cam->prev_zoom);
        return;
    }
    if (car_get_flags(cam->target) & CAR_FLAG_NO_INPUT) {
        camera_set_zoom(view, 5);
        return;
    }
    cam->prev_zoom = zoom;
    /* No change for a machine without a player, in MD_TITLE and while paused. */
    if (player == -1 || g_game_mode == MD_TITLE || game_is_paused()) {
        return;
    }
    if (replay_is_playing()) {
        if ((g_pad_buttons[player].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[player].stick_repeat & PAD_STICK_DOWN)) {
            zoom++;
        }
        if ((g_pad_buttons[player].repeat & PAD_BUTTON_UP) || (g_pad_buttons[player].stick_repeat & PAD_STICK_UP)) {
            zoom--;
        }
    } else {
        if (g_pad_control_pressed[player] & PAD_CONTROL_DIR_MINUS) {
            zoom++;
        }
        if (g_pad_control_pressed[player] & PAD_CONTROL_DIR_PLUS) {
            zoom--;
        }
    }
    if (zoom <= 0) {
        zoom = 0;
    }
    if (cam->kind == CAMERA_KIND_VIEWS) {
        if ((u32)zoom >= CAMERA_VIEW_KEY_NUM) {
            zoom = CAMERA_VIEW_KEY_NUM - 1;
        }
    } else {
        if ((u32)zoom >= 4) {
            zoom = 3;
        }
    }
    camera_set_zoom(view, zoom);
}

/* How far machine `car` moved since the previous frame. */
/* @orig main_rel 0x0000AD94 */
static void camera_get_position_delta(u8 car, Vec* out) {
    Vec pos;
    Vec prev;

    car_get_pos(car, &pos);
    car_get_prev_pos(car, &prev);
    out->x = pos.x - prev.x;
    out->y = pos.y - prev.y;
    out->z = pos.z - prev.z;
}

/* Starts the scripted moves of CAMERA_KIND_KEYS with the first one. */
/* @orig main_rel 0x0000AE10 */
static void game_camera_keys_start(Camera* cam) {
    cam->zoom = 0;
    game_camera_keys_set(cam);
}

/* Every frame of CAMERA_KIND_KEYS: when a move is over, the next one (round), then the camera moves. */
/* @orig main_rel 0x0000AE38 */
static void game_camera_keys_update(Camera* cam) {
    if (cam->timer == 0) {
        cam->zoom++;
        if (cam->zoom >= s_camera_key_num) {
            cam->zoom = 0;
        }
        game_camera_keys_set(cam);
    }
    game_camera_keys_move(cam);
    if (cam->timer != 0) {
        cam->timer--;
    }
}

/* The scripted move Camera.zoom of the table of the current mode (the winning module has its own). */
static inline const CameraKey* camera_get_key(const Camera* cam) {
    if (g_game_mode == MD_WINNING) {
        s_camera_key_num = CAMERA_KEY_WINNING_NUM;
        return &s_camera_keys_winning[cam->zoom];
    }
    s_camera_key_num = CAMERA_KEY_NUM;
    return &s_camera_keys[cam->zoom];
}

/* Starts scripted move Camera.zoom: the camera at its start, its frames. */
/* @orig main_rel 0x0000AEB8 */
static void game_camera_keys_set(Camera* cam) {
    const CameraKey* key = camera_get_key(cam);
    CameraKeyPose from = key->from;

    cam->start_eye = from.eye;
    cam->blend = 0.0f;
    cam->blend_speed = 0.0f;
    cam->timer = key->frames;
    cam->eye_offset = from.eye;
    cam->at_offset = from.at;
    cam->roll = from.roll;
    cam->fovy = from.fovy;
    cam->roll = from.roll;
}

/* Moves the camera along its scripted move (CameraKey.mode) while the move has frames left; the camera
 * follows the machine (its orientation Car.view_orientation eased in by 0.1 a frame). */
/* @orig main_rel 0x0000AFC8 */
static void game_camera_keys_move(Camera* cam) {
    const CameraKey* key = camera_get_key(cam);
    CameraKeyPose from = key->from;
    CameraKeyPose to = key->to;
    Vec pos;
    Mtx mtx;
    f32 t;

    if (cam->timer <= 0) {
        return;
    }
    switch (key->mode) {
        case CAMERA_KEY_MODE_NORMAL:
            t = 1.0 - (f32)cam->timer / (f32)key->frames;
            mathutil_vec_lerp(t, &from.eye, &to.eye, &cam->eye_offset);
            mathutil_vec_lerp(t, &from.at, &to.at, &cam->at_offset);
            cam->fovy = from.fovy + t * (to.fovy - from.fovy);
            cam->roll = from.roll + (s16)(s32)(t * (to.roll - from.roll));
            break;
        case CAMERA_KEY_MODE_EASE_IN_OUT: {
            f32 accel = 1.0f / (f32)((u32)(key->frames * key->frames) >> 2);

            if ((f32)(u32)cam->timer < (f32)(u32)key->frames * 0.5f) {
                cam->blend_speed -= accel;
            } else {
                cam->blend_speed += accel;
            }
            cam->blend += cam->blend_speed;
            cam->blend = cam->blend >= 0.0f ? (cam->blend <= 1.0f ? cam->blend : 1.0f) : 0.0f;
            t = cam->blend;
            mathutil_vec_lerp(t, &from.eye, &to.eye, &cam->eye_offset);
            mathutil_vec_lerp(t, &from.at, &to.at, &cam->at_offset);
            cam->fovy = from.fovy + t * (to.fovy - from.fovy);
            cam->roll = from.roll + (s16)(s32)(t * (to.roll - from.roll));
            break;
        }
        case CAMERA_KEY_MODE_EASE_OUT:
            mathutil_vec_lerp(key->rate, &cam->eye_offset, &to.eye, &cam->eye_offset);
            mathutil_vec_lerp(key->rate, &cam->at_offset, &to.at, &cam->at_offset);
            cam->fovy = cam->fovy + key->rate * (to.fovy - cam->fovy);
            cam->roll = cam->roll + (s32)(key->rate * (to.roll - cam->roll));
            break;
        default:
            break;
    }
    car_get_pos(cam->target, &pos);
    car_get_view_orientation(cam->target, mtx);
    mtx_slerp_rotation(cam->target_mtx, mtx, cam->target_mtx, 0.1f);
    mathutil_mtxA_sq_from_mtx(cam->target_mtx);
    camera_mtxA_set_translation(&pos);
    mathutil_mtxA_tf_point(&cam->eye_offset, &cam->eye);
    mathutil_mtxA_tf_point(&cam->at_offset, &cam->at);
}

/* In a course segment with flag 0x00800000 or a round tube: how much the camera of matrix A looks along the
 * course of `car` (the cosine between its view direction and the course direction; 1 elsewhere). */
/* @orig main_rel 0x0000B42C */
static f32 game_camera_course_facing(Car* car) {
    CarCourse* course = car->course;
    StcoliScratch* lc;

    if (course == NULL) {
        return 1.0f;
    }
    if (!(course->seg_flags & (COLI_SEG_FLAG_ROUND_OPEN | COLI_SEG_FLAG_ROUND_CLOSED))) {
        return 1.0f;
    }
    /* the view direction (-z of matrix A) in the scratch vector of the locked-cache work area */
    lc = (StcoliScratch*)g_lc_work;
    lc->tmp.x = -mathutil_scratch()->mtxa[0][2];
    lc->tmp.y = -mathutil_scratch()->mtxa[1][2];
    lc->tmp.z = -mathutil_scratch()->mtxa[2][2];
    return mathutil_vec_dot_normalized(&lc->tmp, &course->forward);
}

/* The shake of game camera `cam` (a damped spring of the eye and one of the point looked at, set off by
 * game_camera_set_shake) added to the camera; without a shake the eye and the point looked at are only
 * recorded as the base of the next one. */
/* @orig main_rel 0x0000B4D4 */
static void game_camera_apply_shake(Camera* cam) {
    if (cam->shake_active == 0) {
        cam->shake_base = cam->eye;
        cam->shake_at_base = cam->at;
        return;
    }
    if (!(g_debug_flags & CAMERA_DEBUG_FREEZE)) {
        cam->shake_velocity.x -= 0.75 * cam->shake_offset.x;
        cam->shake_velocity.y -= 0.75 * cam->shake_offset.y;
        cam->shake_velocity.z -= 0.75 * cam->shake_offset.z;
        cam->shake_velocity.x *= 0.8;
        cam->shake_velocity.y *= 0.8;
        cam->shake_velocity.z *= 0.8;
        cam->shake_offset.x += cam->shake_velocity.x;
        cam->shake_offset.y += cam->shake_velocity.y;
        cam->shake_offset.z += cam->shake_velocity.z;
        cam->shake_at_velocity.x -= 0.72 * cam->shake_at_offset.x;
        cam->shake_at_velocity.y -= 0.72 * cam->shake_at_offset.y;
        cam->shake_at_velocity.z -= 0.72 * cam->shake_at_offset.z;
        cam->shake_at_velocity.x *= 0.75;
        cam->shake_at_velocity.y *= 0.75;
        cam->shake_at_velocity.z *= 0.75;
        cam->shake_at_offset.x += cam->shake_at_velocity.x;
        cam->shake_at_offset.y += cam->shake_at_velocity.y;
        cam->shake_at_offset.z += cam->shake_at_velocity.z;
    }
    cam->eye.x = cam->shake_base.x + cam->shake_offset.x;
    cam->eye.y = cam->shake_base.y + cam->shake_offset.y;
    cam->eye.z = cam->shake_base.z + cam->shake_offset.z;
    if (cam->kind == CAMERA_KIND_CHASE) {
        cam->at.x = cam->shake_at_base.x + cam->shake_at_offset.x;
        cam->at.y = cam->shake_at_base.y + cam->shake_at_offset.y;
        cam->at.z = cam->shake_at_base.z + cam->shake_at_offset.z;
    }
    if (!(g_debug_flags & CAMERA_DEBUG_FREEZE) && cam->shake_frames > 0) {
        cam->shake_frames--;
        if (cam->shake_frames == 0) {
            /* (the original stops the live camera's shake here, not this camera's) */
            live_camera_stop_shake();
        }
    }
}

/* Sets the menu camera (eye, point looked at, roll, field of view) and resets its debug tools: the marker at
 * the point looked at (alpha 1, scale 0.1, shown), the controls of controller 1 (on), the camera editor
 * (closed) and the key it plays (200 frames, rate 0.01). */
/* @orig main_rel 0x0000B724 */
void camera_state_set(const Vec* eye, const Vec* at, s16 roll, f32 fovy) {
    CameraState* state = &s_camera_state;
    f32 dx;
    f32 dy;
    f32 dz;

    state->eye = *eye;
    state->at = *at;
    dx = state->eye.x - state->at.x;
    dy = state->eye.y - state->at.y;
    dz = state->eye.z - state->at.z;
    state->fovy = fovy;
    state->roll = roll;
    s_camera_state_distance = mathutil_sqrt(ppc_len2(dx, dy, dz));
    s_camera_marker_alpha = 1.0f;
    s_camera_marker_scale = 0.1f;
    s_camera_marker_visible = 1;
    s_camera_state_pad = 1;
    s_camera_editor_open = 0;
    s_camera_editor_playing = 0;
    s_camera_editor.timer = 0;
    s_camera_editor.mode = CAMERA_KEY_MODE_NORMAL;
    s_camera_editor.frames = 200;
    s_camera_editor.rate = 0.01f;
}

/* Sets eye, point looked at and roll of the menu camera. */
/* @orig main_rel 0x0000B81C */
void camera_state_set_eye_at(const Vec* eye, const Vec* at, s16 roll) {
    s_camera_state.eye = *eye;
    s_camera_state.at = *at;
    s_camera_state.roll = roll;
}

/* Alpha and scale of the debug marker drawn at the point the menu camera looks at. */
/* @orig main_rel 0x0000B85C */
void camera_state_set_marker(f32 alpha, f32 scale) {
    s_camera_marker_alpha = alpha;
    s_camera_marker_scale = scale;
}

/* The update of the menu camera: its debug controls. X of any controller shows / hides the marker; with
 * the camera editor open, the editor runs instead. Else, while s_camera_state_pad is on, controller 1 (unless L is
 * held) moves the eye with the control stick and the point looked at with the C stick, in the camera's frame (the
 * analog R trigger switches the vertical stick axis from forward to up; the analog L trigger moves faster). Then a
 * point looked at closer than 0.3 is put 0.3 from the eye on the same line (not finite within about 1e-19 of the
 * eye). With controller 1's analog R trigger and s_camera_state_pad on, its D-pad rolls (left / right) and zooms
 * (down / up), B resets roll and field of view. */
/* @orig main_rel 0x0000B870 */
void camera_state_update_pad(void) {
    Vec* eye;
    Vec* at;
    Vec eye_move;
    Vec at_move;
    Vec local;
    f32 move;
    f32 move_max;
    f32 len2;
    s16 rot_x;
    s16 rot_y;

    if (g_pad_buttons_all.pressed & PAD_BUTTON_X) {
        s_camera_marker_visible ^= 1;
    }
    if (s_camera_editor_open != 0) {
        camera_editor_update();
        return;
    }
    eye = &s_camera_state.eye;
    at = &s_camera_state.at;
    mathutil_ray_to_euler_xy(eye, at, &rot_x, &rot_y);
    /* Step sizes: move from s_camera_state_distance and the analog L trigger; move_max is move capped at 50. */
    move = 0.04000000000000001 * s_camera_state_distance;
    move = move * (1.0 + 4.0 * g_pad_analog[0].trigger_l / 140.0);
    move_max = move <= 50.0 ? move : 50.0;
    eye_move.x = 0.0f;
    eye_move.y = 0.0f;
    eye_move.z = 0.0f;
    at_move.x = 0.0f;
    at_move.y = 0.0f;
    at_move.z = 0.0f;
    /* The moves from the sticks of controller 1, only while s_camera_state_pad is on (camera_state_set,
     * camera_state_debug_on) and L is not held. */
    if (s_camera_state_pad != 0 && !(g_pad_buttons[0].held & PAD_TRIGGER_L)) {
        eye_move.x = move * g_pad_analog[0].stick_x / 60.0;
        if (g_pad_buttons[0].stick & PAD_TRIGGER_R_ANALOG) {
            eye_move.y = move_max * g_pad_analog[0].stick_y / 60.0;
        } else {
            eye_move.z = -move_max * g_pad_analog[0].stick_y / 60.0;
        }
        at_move.x = move * g_pad_analog[0].substick_x / 60.0;
        if (g_pad_buttons[0].stick & PAD_TRIGGER_R_ANALOG) {
            at_move.y = move_max * g_pad_analog[0].substick_y / 60.0;
        } else {
            at_move.z = -move_max * g_pad_analog[0].substick_y / 60.0;
        }
    }
    /* Matrix A: translation to the eye, rotations about y and x (the ray to the point looked at) and z (the roll). The
     * eye moves by eye_move in this frame, the point looked at by at_move. */
    mathutil_mtxA_from_translate(eye);
    mathutil_mtxA_rotate_y(rot_y);
    mathutil_mtxA_rotate_x(rot_x);
    mathutil_mtxA_rotate_z(s_camera_state.roll);
    mathutil_mtxA_tf_point(&eye_move, eye);
    mathutil_mtxA_rigid_inv_tf_point(at, &local);
    local.x = local.x + at_move.x;
    local.y = local.y + at_move.y;
    local.z = local.z + at_move.z;
    mathutil_mtxA_tf_point(&local, at);
    local.x = at->x - eye->x;
    local.y = at->y - eye->y;
    local.z = at->z - eye->z;
    len2 = ppc_len2(local.x, local.y, local.z);
    if (len2 < 0.09) {
        f32 scale = 0.3 * mathutil_rsqrt(len2);

        at->x = eye->x + local.x * scale;
        at->y = eye->y + local.y * scale;
        at->z = eye->z + local.z * scale;
    }
    /* s_camera_state_distance: the new distance between the eye and the point looked at. */
    s_camera_state_distance = mathutil_sqrt(ppc_len2(eye->x - at->x, eye->y - at->y, eye->z - at->z));
    if ((g_pad_buttons[0].stick & PAD_TRIGGER_R_ANALOG) && s_camera_state_pad != 0) {
        s32 roll;
        s32 zoom;

        if (g_pad_buttons[0].held & PAD_BUTTON_LEFT) {
            roll = 0x800;
        } else {
            roll = (g_pad_buttons[0].held & PAD_BUTTON_RIGHT) ? -0x800 : 0;
        }
        s_camera_state.roll += roll;
        if (g_pad_buttons[0].held & PAD_BUTTON_DOWN) {
            zoom = 1;
        } else {
            zoom = (g_pad_buttons[0].held & PAD_BUTTON_UP) ? -1 : 0;
        }
        s_camera_state.fovy = s_camera_state.fovy + zoom;
        s_camera_state.fovy =
            s_camera_state.fovy >= 0.1 ? (s_camera_state.fovy <= 90000.0 ? s_camera_state.fovy : 90000.0) : 0.1;
        if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
            s_camera_state.roll = 0;
            s_camera_state.fovy = 55.0f;
        }
    }
}

/* The menu camera with CAMERA_STATE_FLAG_MTX: follows the recorded driving line (get_line_get_frame), 60
 * behind its point, s_camera_line_x to the side and 15 above it (the cross-section's radius in tubes and
 * stadium sections seen from the inside), pitched by s_camera_line_pitch (the C stick of controller 1
 * moves both); eye and point looked at ease in by 0.1, the orientation by 0.1 a frame. Its view matrix is
 * s_camera_state_view_mtx. */
/* @orig main_rel 0x0000BD54 */
static void camera_state_update_line(void) {
    CameraState* state = &s_camera_state;
    MathutilScratch* scratch;
    Vec pos;
    Vec up;
    Vec dir;
    Vec target;
    f32 radius;
    u32 seg_flags;
    s16 rot_x;
    s16 rot_y;

    s_camera_line_pitch += g_pad_analog[0].substick_y * 2;
    s_camera_line_x = s_camera_line_x + 0.02 * g_pad_analog[0].substick_x;
    seg_flags = get_line_get_frame(&pos, &up, &dir, &radius);
    mtxa_from_pos_dir_up(&pos, &up, &dir);
    if ((seg_flags & (COLI_SEG_FLAG_STADIUM | COLI_SEG_FLAG_ROUND_CLOSED)) && !(seg_flags & COLI_SEG_FLAG_OUTSIDE)) {
        mathutil_mtxA_translate_xyz(s_camera_line_x, radius, 60.0f);
    } else {
        mathutil_mtxA_translate_xyz(s_camera_line_x, 15.0f, 60.0f);
    }
    mathutil_mtxA_rotate_x(s_camera_line_pitch);
    scratch = mathutil_scratch();
    target.x = scratch->mtxa[0][3];
    target.y = scratch->mtxa[1][3];
    target.z = scratch->mtxa[2][3];
    state->eye.x = state->eye.x + 0.1 * (target.x - state->eye.x);
    state->eye.y = state->eye.y + 0.1 * (target.y - state->eye.y);
    state->eye.z = state->eye.z + 0.1 * (target.z - state->eye.z);
    state->at.x = state->at.x + 0.1 * (pos.x - state->at.x);
    state->at.y = state->at.y + 0.1 * (pos.y - state->at.y);
    state->at.z = state->at.z + 0.1 * (pos.z - state->at.z);
    camera_mtxA_set_translation(&state->eye);
    mathutil_mtxA_lerp_rot(0.9f, s_camera_line_mtx);
    mathutil_mtxA_to_mtx(s_camera_line_mtx);
    mathutil_mtxA_to_euler_yxz(&rot_y, &rot_x, &state->roll);
    mathutil_mtxA_rigid_invert();
    mathutil_mtxA_to_mtx(s_camera_state_view_mtx);
}

/* Debug drawing of the menu camera (not called by the game): the camera editor's text and the marker
 * (common model 4) at the point looked at. */
/* @orig main_rel 0x0000BFA0 */
void camera_state_draw_debug(void) {
    if (s_camera_editor_open != 0) {
        camera_editor_draw();
    }
    if (s_camera_marker_visible != 0) {
        mathutil_mtxA_from_mtxB_translate(&s_camera_state.at);
        mathutil_mtxA_scale_s(s_camera_marker_scale);
        objput_set_model_scale(s_camera_marker_scale);
        gxutil_load_mtxa();
        objput_set_alpha(s_camera_marker_alpha);
        if (g_av_flags & AV_FLAG_EXT_MEM_IN_ARENA) {
            objput_draw_model_sorted(g_common_gma->models[4].model);
        }
    }
}

/* Starts the EASE_IN_OUT preview of the camera editor: 0..1 over `frames` frames, accelerating for the
 * first half and braking for the second. */
/* @orig main_rel 0x0000C038 */
static void camera_editor_ease_start(s32 frames, f32 from, f32 to) {
    s_camera_editor_ease.value = from;
    s_camera_editor_ease.to = to;
    s_camera_editor_ease.speed = 0.0f;
    s_camera_editor_ease.accel = (to - from) / (f32)((u32)(frames * frames) >> 2);
    s_camera_editor_ease.frames = (f32)(u32)frames;
    s_camera_editor_ease.frames_left = (f32)(u32)frames;
}

/* The camera editor's "set camera A / B": keeps the menu camera in slot `slot`. */
/* @orig main_rel 0x0000C0A4 */
static void camera_editor_set_slot(u8 slot) { s_camera_editor_slots[slot] = s_camera_state; }

/* The camera editor's "move to camera A / B": stops the preview, the menu camera to slot `slot`. */
/* @orig main_rel 0x0000C10C */
static void camera_editor_load_slot(u8 slot) {
    s_camera_editor_playing = 0;
    s_camera_state = s_camera_editor_slots[slot];
}

/* Prints the edited key (cameras A and B, frames and rate) as an entry of a CameraKey table of mode `mode`. */
/* @orig main_rel 0x0000C178 */
static void camera_editor_print_key(const char* mode) {
    const CameraState* a = &s_camera_editor_slots[0];
    const CameraState* b = &s_camera_editor_slots[1];

    OSReport("\t{ %3d, %1.3f, {  0,{  %8.3f, %8.3f, %8.3f }, {  %8.3f, %8.3f, %8.3f },  %5.1f, %5d, 0,},\n",
             s_camera_editor.frames, s_camera_editor.rate, a->eye.x, a->eye.y, a->eye.z, a->at.x, a->at.y, a->at.z,
             a->fovy, a->roll);
    OSReport("\t              {  0,{  %8.3f, %8.3f, %8.3f }, {  %8.3f, %8.3f, %8.3f },  %5.1f, %5d, 0,}, %s},\n",
             b->eye.x, b->eye.y, b->eye.z, b->at.x, b->at.y, b->at.z, b->fovy, b->roll, mode);
}

/* Prints the point camera A looks at. */
/* @orig main_rel 0x0000C228 */
static void camera_editor_print_at(void) {
    OSReport("\t{  %8.3f, %8.3f, %8.3f },\n", s_camera_editor_slots[0].at.x, s_camera_editor_slots[0].at.y,
             s_camera_editor_slots[0].at.z);
}

/* Prints the eyes of cameras A and B as an entry of a static camera table of mode `mode` (the field of view
 * as PERS_DEGREE when it is 55). */
/* @orig main_rel 0x0000C268 */
static void camera_editor_print_static_move(const char* mode) {
    const CameraState* a = &s_camera_editor_slots[0];
    const CameraState* b = &s_camera_editor_slots[1];

    if (55.0 == a->fovy) {
        OSReport("\t{ 00,{  %8.3f, %8.3f, %8.3f }, {  %8.3f, %8.3f, %8.3f }, %5d,  PERS_DEGREE, %s},\n", a->eye.x,
                 a->eye.y, a->eye.z, b->eye.x, b->eye.y, b->eye.z, a->roll, mode);
    } else {
        OSReport("\t{ 00,{  %8.3f, %8.3f, %8.3f }, {  %8.3f, %8.3f, %8.3f }, %5d,  %11.3f, %s},\n", a->eye.x, a->eye.y,
                 a->eye.z, b->eye.x, b->eye.y, b->eye.z, a->roll, a->fovy, mode);
    }
}

/* Prints camera A as an entry of a static camera table of mode `mode`. */
/* @orig main_rel 0x0000C304 */
static void camera_editor_print_static_fix(const char* mode) {
    const CameraState* a = &s_camera_editor_slots[0];

    OSReport("\t{ 00,{  %8.3f, %8.3f, %8.3f }, {  %8.3f, %8.3f, %8.3f }, %5d,  %11.3f, %s},\n", a->eye.x, a->eye.y,
             a->eye.z, a->at.x, a->at.y, a->at.z, a->roll, a->fovy, mode);
}

/* Starts a preview of the camera editor: the menu camera to camera A, frame 0. */
/* @orig main_rel 0x0000C35C */
static void camera_editor_preview_start(void) {
    s_camera_state = s_camera_editor_slots[0];
    s_camera_editor.timer = 0;
}

/* A frame of the camera editor's preview: the menu camera from camera A to camera B by the preview's mode
 * (like a CameraKey); NORMAL and EASE_IN_OUT stop after the key's frames. */
/* @orig main_rel 0x0000C3B8 */
static void camera_editor_preview_update(void) {
    CameraState a = s_camera_editor_slots[0];
    CameraState b = s_camera_editor_slots[1];
    f32 t;

    switch (s_camera_editor.mode) {
        case CAMERA_KEY_MODE_NORMAL:
            t = (f32)s_camera_editor.timer / (f32)s_camera_editor.frames;
            mathutil_vec_lerp(t, &a.eye, &b.eye, &s_camera_state.eye);
            mathutil_vec_lerp(t, &a.at, &b.at, &s_camera_state.at);
            s_camera_state.fovy = a.fovy + t * (b.fovy - a.fovy);
            s_camera_state.roll = a.roll + (s16)(s32)(t * (b.roll - a.roll));
            if (s_camera_editor.timer >= s_camera_editor.frames) {
                s_camera_editor_playing = 0;
            }
            break;
        case CAMERA_KEY_MODE_EASE_IN_OUT:
            s_camera_editor_ease.frames_left -= 1.0f;
            if (s_camera_editor_ease.frames_left < s_camera_editor_ease.frames * 0.5f) {
                s_camera_editor_ease.speed -= s_camera_editor_ease.accel;
            } else {
                s_camera_editor_ease.speed += s_camera_editor_ease.accel;
            }
            t = s_camera_editor_ease.value + s_camera_editor_ease.speed;
            s_camera_editor_ease.value = t;
            mathutil_vec_lerp(t, &a.eye, &b.eye, &s_camera_state.eye);
            mathutil_vec_lerp(t, &a.at, &b.at, &s_camera_state.at);
            s_camera_state.fovy = a.fovy + t * (b.fovy - a.fovy);
            s_camera_state.roll = a.roll + (s16)(s32)(t * (b.roll - a.roll));
            if (s_camera_editor.timer >= s_camera_editor.frames) {
                s_camera_editor_playing = 0;
            }
            break;
        case CAMERA_KEY_MODE_EASE_OUT:
            mathutil_vec_lerp(s_camera_editor.rate, &s_camera_state.eye, &b.eye, &s_camera_state.eye);
            mathutil_vec_lerp(s_camera_editor.rate, &s_camera_state.at, &b.at, &s_camera_state.at);
            s_camera_state.fovy = s_camera_state.fovy + s_camera_editor.rate * (b.fovy - s_camera_state.fovy);
            s_camera_state.roll = s_camera_state.roll + (s32)(s_camera_editor.rate * (b.roll - s_camera_state.roll));
            break;
        default:
            break;
    }
    s_camera_editor.timer++;
}

/* The camera editor ("CAM editor", debug; opened by setting s_camera_editor_open): up / down move the
 * cursor over the rows of camera_editor_draw, A / B (repeating; by 10 x the analog R trigger) change or run the row:
 * text position, close, set camera A / B, rate, frames, play the key A -> B (NORMAL, EASE_IN_OUT,
 * EASE_OUT), move to camera A / B, close, print the key as a table entry (OSReport), print the point camera A looks
 * at, print a STATIC_MOVE_PERS and a STATIC_FIX entry (rows 1..18; the other rows do nothing). X + Y closes it. */
/* @orig main_rel 0x0000C770 */
static void camera_editor_update(void) {
    s32 dir = 0;
    s32 step = 1;

    /* A / B: +1 / -1, scaled by 10 times the analog R trigger of controller 1 (truncated) while it is not 0. */
    if (g_pad_buttons_all.repeat & PAD_BUTTON_A) {
        dir = 1;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_B) {
        dir = -1;
    }
    if (g_pad_analog_f[0].trigger_r != 0.0f) {
        step = (s32)(10.0f * g_pad_analog_f[0].trigger_r);
    }
    /* Rows 1, 5 and 6 change a value with wrapping (0..15, 0..0.5, 0..1000); rows 2..4 and 7..18 act on A or B. */
    if (s_camera_editor_cursor == 1) {
        s32 pos = s_camera_editor_pos + dir * step;

        s_camera_editor_pos = pos > 15 ? 0 : (pos < 0 ? 15 : pos);
    }
    if (s_camera_editor_cursor == 2 && dir != 0) {
        s_camera_editor_open = 0;
    }
    if (s_camera_editor_cursor == 3 && dir != 0) {
        camera_editor_set_slot(0);
    }
    if (s_camera_editor_cursor == 4 && dir != 0) {
        camera_editor_set_slot(1);
    }
    if (s_camera_editor_cursor == 5) {
        f64 rate = s_camera_editor.rate + 0.0001 * dir * step;

        s_camera_editor.rate = rate > 0.5 ? 0.0 : (rate >= 0.0 ? rate : 0.5);
    }
    if (s_camera_editor_cursor == 6) {
        s32 frames = s_camera_editor.frames + dir * step;

        s_camera_editor.frames = frames > 1000 ? 0 : (frames < 0 ? 1000 : frames);
    }
    if (s_camera_editor_cursor == 7 && dir != 0) {
        s_camera_editor_playing = 1;
        s_camera_editor_slots[2] = s_camera_state;
        s_camera_editor.mode = CAMERA_KEY_MODE_NORMAL;
        camera_editor_preview_start();
    }
    if (s_camera_editor_cursor == 8 && dir != 0) {
        s_camera_editor_playing = 1;
        s_camera_editor_slots[2] = s_camera_state;
        s_camera_editor.mode = CAMERA_KEY_MODE_EASE_IN_OUT;
        camera_editor_ease_start(s_camera_editor.frames, 0.0f, 1.0f);
        camera_editor_preview_start();
    }
    if (s_camera_editor_cursor == 9 && dir != 0) {
        s_camera_editor_playing = 1;
        s_camera_editor_slots[2] = s_camera_state;
        s_camera_editor.mode = CAMERA_KEY_MODE_EASE_OUT;
        camera_editor_preview_start();
    }
    if (s_camera_editor_cursor == 10 && dir != 0) {
        camera_editor_load_slot(0);
    }
    if (s_camera_editor_cursor == 11 && dir != 0) {
        camera_editor_load_slot(1);
    }
    if (s_camera_editor_cursor == 12 && dir != 0) {
        s_camera_editor_open = 0;
    }
    if (s_camera_editor_cursor == 13 && dir != 0) {
        camera_editor_print_key("NORMAL");
    }
    if (s_camera_editor_cursor == 14 && dir != 0) {
        camera_editor_print_key("EASE_OUT");
    }
    if (s_camera_editor_cursor == 15 && dir != 0) {
        camera_editor_print_key("EASE_IN_OUT");
    }
    if (s_camera_editor_cursor == 16 && dir != 0) {
        camera_editor_print_at();
    }
    if (s_camera_editor_cursor == 17 && dir != 0) {
        camera_editor_print_static_move("STATIC_MOVE_PERS");
    }
    if (s_camera_editor_cursor == 18 && dir != 0) {
        camera_editor_print_static_fix("STATIC_FIX");
    }
    /* Up / down move the cursor over rows 0..CAMERA_EDITOR_ROW_LAST with wrapping. */
    if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
        s32 cursor = s_camera_editor_cursor - 1;

        s_camera_editor_cursor = cursor > CAMERA_EDITOR_ROW_LAST ? 0 : (cursor < 0 ? CAMERA_EDITOR_ROW_LAST : cursor);
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
        s32 cursor = s_camera_editor_cursor + 1;

        s_camera_editor_cursor = cursor > CAMERA_EDITOR_ROW_LAST ? 0 : (cursor < 0 ? CAMERA_EDITOR_ROW_LAST : cursor);
    }
    /* The preview plays; X held and Y pressed stop it and close the editor. */
    if (s_camera_editor_playing != 0) {
        camera_editor_preview_update();
    }
    if ((g_pad_buttons_all.held & PAD_BUTTON_X) && (g_pad_buttons_all.pressed & PAD_BUTTON_Y)) {
        s_camera_editor_playing = 0;
        s_camera_editor_open = 0;
    }
}

/* The text of the camera editor (unless the analog L trigger of any controller is held): its rows (the
 * cursor's row green), at s_camera_editor_pos of a 4 x 4 grid; the rows 20.. show the preview timer, the
 * menu camera's field of view and roll, and cameras A and B. Strings in Shift-JIS: "CAM editor", "move",
 * "close", "set camera A / B", "speed", "frames", "move to camera A / B". */
/* @orig main_rel 0x0000CC5C */
static void camera_editor_draw(void) {
    GXColor colors[3] = {{0x00, 0xFF, 0x00, 0xFF}, {0x80, 0x80, 0x80, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}};
    u16 x = (u16)((s_camera_editor_pos % 4) * 150);
    u16 y = (u16)((s_camera_editor_pos / 4) * 60);
    const CameraState* a = &s_camera_editor_slots[0];
    const CameraState* b = &s_camera_editor_slots[1];

    if (g_pad_buttons_all.stick & PAD_TRIGGER_L_ANALOG) {
        return;
    }
    font_print_reset();
    font_print_set_z(2.0f);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_shadow();
    font_print_set_pos(x, y);
    /* (for each row with a value the original checks that the address of the value is not that of a dummy
     * variable, main_rel bss 0x1144, and else prints the text without it - never the case) */
#define CAMERA_EDITOR_ROW_COLOR(row) font_print_set_color(s_camera_editor_cursor == (row) ? colors[0] : colors[2])
    CAMERA_EDITOR_ROW_COLOR(0);
    font_print("CAM\x83G\x83\x66\x83\x42\x83^\n");
    CAMERA_EDITOR_ROW_COLOR(1);
    font_printf("\x82\xA2\x82\xC7\x82\xA4 ", s_camera_editor_pos);
    CAMERA_EDITOR_ROW_COLOR(2);
    font_print("\x82\xC6\x82\xB6\x82\xE9\n");
    CAMERA_EDITOR_ROW_COLOR(3);
    font_print("\x83Z\x83\x62\x83g \x83J\x83\x81\x83\x89\x41\n");
    CAMERA_EDITOR_ROW_COLOR(4);
    font_print("\x83Z\x83\x62\x83g \x83J\x83\x81\x83\x89\x42\n");
    CAMERA_EDITOR_ROW_COLOR(5);
    font_printf("\x91\xAC\x93x %1.3f\n", s_camera_editor.rate);
    CAMERA_EDITOR_ROW_COLOR(6);
    font_printf("\x83R\x83} %3d\n", s_camera_editor.frames);
    CAMERA_EDITOR_ROW_COLOR(7);
    font_print("NORMAL      : PLAY\n");
    CAMERA_EDITOR_ROW_COLOR(8);
    font_print("EASE_IN_OUT : PLAY\n");
    CAMERA_EDITOR_ROW_COLOR(9);
    font_print("EASE_OUT    : PLAY\n");
    CAMERA_EDITOR_ROW_COLOR(10);
    font_print("\x83J\x83\x81\x83\x89\x41\x82\xC9\x88\xDA\x93\xAE\n");
    CAMERA_EDITOR_ROW_COLOR(11);
    font_print("\x83J\x83\x81\x83\x89\x42\x82\xC9\x88\xDA\x93\xAE\n");
    CAMERA_EDITOR_ROW_COLOR(12);
    font_print("\x82\xC6\x82\xB6\x82\xE9\n\n");
    CAMERA_EDITOR_ROW_COLOR(13);
    font_print(" NORMAL");
    CAMERA_EDITOR_ROW_COLOR(14);
    font_print(" OUT");
    CAMERA_EDITOR_ROW_COLOR(15);
    font_print(" IN_OUT\n");
    CAMERA_EDITOR_ROW_COLOR(16);
    font_print(" CAM_B");
    CAMERA_EDITOR_ROW_COLOR(17);
    font_print(" STATIC");
    CAMERA_EDITOR_ROW_COLOR(18);
    font_print(" STATIC_FIX\n");
    CAMERA_EDITOR_ROW_COLOR(19);
    font_print("\n");
    CAMERA_EDITOR_ROW_COLOR(20);
    font_printf("TIMER:%d\n", s_camera_editor.timer);
    CAMERA_EDITOR_ROW_COLOR(21);
    font_printf(" pers:%5.3f", s_camera_state.fovy);
    CAMERA_EDITOR_ROW_COLOR(22);
    font_printf(" zang:%04hx\n", s_camera_state.roll);
    CAMERA_EDITOR_ROW_COLOR(23);
    font_printf("\x83J\x83\x81\x83\x89\x41 x:%5.3f", a->eye.x);
    CAMERA_EDITOR_ROW_COLOR(24);
    font_printf(" y:%5.3f", a->eye.y);
    CAMERA_EDITOR_ROW_COLOR(25);
    font_printf(" z:%5.3f\n", a->eye.z);
    CAMERA_EDITOR_ROW_COLOR(26);
    font_printf("\x81@\x81@\x81@  x:%5.3f", a->at.x);
    CAMERA_EDITOR_ROW_COLOR(27);
    font_printf(" y:%5.3f", a->at.y);
    CAMERA_EDITOR_ROW_COLOR(28);
    font_printf(" z:%5.3f\n", a->at.z);
    CAMERA_EDITOR_ROW_COLOR(29);
    font_printf("  pers:%5.3f\n", a->fovy);
    CAMERA_EDITOR_ROW_COLOR(30);
    font_printf("  zang:%04hx\n", a->roll);
    CAMERA_EDITOR_ROW_COLOR(31);
    font_printf("\x83J\x83\x81\x83\x89\x42 x:%5.3f", b->eye.x);
    CAMERA_EDITOR_ROW_COLOR(32);
    font_printf(" y:%5.3f", b->eye.y);
    CAMERA_EDITOR_ROW_COLOR(33);
    font_printf(" z:%5.3f\n", b->eye.z);
    CAMERA_EDITOR_ROW_COLOR(34);
    font_printf("\x81@\x81@\x81@  x:%5.3f", b->at.x);
    CAMERA_EDITOR_ROW_COLOR(35);
    font_printf(" y:%5.3f", b->at.y);
    CAMERA_EDITOR_ROW_COLOR(36);
    font_printf(" z:%5.3f\n", b->at.z);
    CAMERA_EDITOR_ROW_COLOR(37);
    font_printf("  pers:%5.3f\n", b->fovy);
    CAMERA_EDITOR_ROW_COLOR(38);
    font_printf("  zang:%04hx\n", b->roll);
#undef CAMERA_EDITOR_ROW_COLOR
}

/* The menu camera (CameraState of the menu modules and the cloth / rob debug views). */
/* @orig main_rel 0x0000D960 */
CameraState* camera_get_state(void) { return &s_camera_state; }

/* The address of the menu camera's eye.x. Nothing calls it. */
/* @orig main_rel 0x0000D96C */
f32* camera_state_get_eye_x(void) { return &s_camera_state.eye.x; }

/* The address of the menu camera's eye.y. Nothing calls it. */
/* @orig main_rel 0x0000D97C */
f32* camera_state_get_eye_y(void) { return &s_camera_state.eye.y; }

/* The address of the menu camera's eye.z. Nothing calls it. */
/* @orig main_rel 0x0000D98C */
f32* camera_state_get_eye_z(void) { return &s_camera_state.eye.z; }

/* The address of at.x of the menu camera (the point it looks at). Nothing calls it. */
/* @orig main_rel 0x0000D99C */
f32* camera_state_get_at_x(void) { return &s_camera_state.at.x; }

/* The address of at.y of the menu camera (the point it looks at). Nothing calls it. */
/* @orig main_rel 0x0000D9AC */
f32* camera_state_get_at_y(void) { return &s_camera_state.at.y; }

/* The address of at.z of the menu camera (the point it looks at). Nothing calls it. */
/* @orig main_rel 0x0000D9BC */
f32* camera_state_get_at_z(void) { return &s_camera_state.at.z; }

/* The address of s_camera_state_distance (the menu camera's eye to the point it looks at). Nothing calls it. */
/* @orig main_rel 0x0000D9CC */
f32* camera_state_get_distance(void) { return &s_camera_state_distance; }

/* The view matrix of the line camera (s_camera_state_view_mtx; CAMERA_STATE_FLAG_MTX). Caller:
 * camera_state_load_view. */
/* @orig main_rel 0x0000D9D8 */
MtxPtr camera_state_get_view_mtx(void) { return s_camera_state_view_mtx; }

/* Non-zero while the camera editor is open (s_camera_editor_open). Caller: interview_camera_debug_draw. */
/* @orig main_rel 0x0000D9E4 */
u8 camera_editor_is_open(void) { return s_camera_editor_open; }

/* Lets controller 1 move the menu camera (s_camera_state_pad) and shows its marker (s_camera_marker_visible).
 * Callers: interview_camera_debug_update, winning_run_start, winning_scene_exit. */
/* @orig main_rel 0x0000D9F4 */
void camera_state_debug_on(void) {
    s_camera_state_pad = 1;
    s_camera_marker_visible = 1;
}

/* Stops controller 1 moving the menu camera (s_camera_state_pad) and hides its marker (s_camera_marker_visible).
 * Callers: interview_scene_init, winning_board_shot_start. */
/* @orig main_rel 0x0000DA0C */
void camera_state_debug_off(void) {
    s_camera_state_pad = 0;
    s_camera_marker_visible = 0;
}

/* Non-zero while controller 1 moves the menu camera (s_camera_state_pad). Caller: winning_run_update. */
/* @orig main_rel 0x0000DA24 */
u8 camera_state_is_pad_on(void) { return s_camera_state_pad; }
