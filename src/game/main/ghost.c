/* ghost.c - the ghosts of main.rel. The player's race is recorded frame by frame (GhostFrame: position,
 * rotation, lap) into a large buffer; after the race it can be packed into a ghost of at most 1000 key frames
 * (frames around jumps, spins and crashes are kept, the rest thinned out) and saved to a memory card. The
 * ghosts of the cards are listed on the sel module's course menu, where up to four of them and the course's
 * staff ghost can be chosen; in the race the chosen ghosts (or the story mode's ghost) are replayed and drawn
 * as transparent machines with burners, name plates (car_marker.c) and the time gap to the leading ghost.
 * Two events run the work through a state table (GHOST_STATE_*): "GhostCalc" and "GhostDisp". */
/* Subsystem document: docs/game/race.md */
/* clang-format off */
#include "game.h"
#include "main/ghost.h"
#include "dolphin/arq.h"
#include "dol/avdisp_mat.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/msl_math.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/ranking.h"
#include "main/replay.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
/* clang-format on */

/* Languages of the per-language text tables (g_language; 5 is Japanese). */
#define GHOST_LANG_NUM 6
#define GHOST_LANG_JAPANESE 5

/* Story ghost files ("story_ghost/<name>", index s_story_ghost). */
#define GHOST_STORY_FILE_NUM 3

/* Machine ids from 41 below 58 are custom (garage) machines (CustomMachine). */
#define GHOST_MACHINE_CUSTOM_FIRST 41
#define GHOST_MACHINE_CUSTOM_END 58

/* Staff ghost tables: per cup (1..5, the AX cup has six courses) and course of the cup. */
#define GHOST_STAFF_CUP_NUM 5
#define GHOST_STAFF_COURSE_NUM 6

/* The list window of the course menu shows this many rows (35 pixels apart). */
#define GHOST_LIST_ROWS 7
/* Frames the list window takes to open. */
#define GHOST_LIST_OPEN_FRAMES 20

/* Characters of the race font for the sign of a time gap (the font draws '+' and '-' there). */
#define GHOST_CHAR_PLUS ':'
#define GHOST_CHAR_MINUS ';'

/* sound_se_play messages of the ghost list. */
#define GHOST_SE_SELECT 0xA9011100u   /* a ghost is chosen (X on a ghost not chosen yet) */
#define GHOST_SE_DESELECT 0xA9011000u /* a choice is taken back */
#define GHOST_SE_CURSOR 0xA9011300u   /* the cursor moved */

/* Same evaluation order as the original's clamp macro (each operand is evaluated again). */
#define GHOST_CLAMP(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
#define GHOST_ABS(x) ((x) < 0 ? -(x) : (x))

/* Race time of a ghost record or of the race times in milliseconds. */
#define GHOST_TIME_MS(min, sec, msec) ((min) * 60000 + ((sec) * 1000 + (msec)))

typedef void (*GhostStateFunc)(void);

static void ghost_calc(void* arg);
static void ghost_disp(void* arg);
static void ghost_calc_idle(void);
static void ghost_rec_start(void);
static void ghost_rec_frame(void);
static void ghost_play(void);
static void ghost_goal(void);
static void ghost_calc_save_menu(void);
static void ghost_calc_save_check(void);
static void ghost_calc_browser_open(void);
static void ghost_calc_browser(void);
static void ghost_disp_idle(void);
static void ghost_disp_rec_start(void);
static void ghost_draw_race(void);
static void ghost_draw(void);
static void ghost_disp_goal(void);
static void ghost_save_check(void);
static void ghost_browser_open(void);
static void ghost_browser(void);
static void ghost_save_make_record(void);
static void ghost_calc_save_start(void);
static void ghost_save_start(void);
static void ghost_calc_save_wait(void);
static void ghost_save_wait(void);
static void ghost_calc_save_exit(void);
static void ghost_save_exit(void);
static void ghost_calc_save_error(void);
static void ghost_save_error(void);
static void ghost_calc_save_error_end(void);
static void ghost_save_error_end(void);
static void ghost_calc_reset(void);
static void ghost_reset(void);
static void ghost_calc_load_cards(void);
static void ghost_load_cards(void);
static void ghost_calc_load(void);
static void ghost_replay_prepare(void);
static void ghost_load_file_data(void);
static s32 ghost_get_frame_pos(s32 index, Vec* pos);
static s32 ghost_get_frame_mtx(s32 index, Mtx mtx);
static s32 ghost_get_frame_gap(s32 index, s32* gap);
static void ghost_pose_car(Car* car, s32 index, const Vec* pos, const Vec* prev_pos, Mtx mtx);
static void ghost_port_interp_tag(u32 index, const Vec* pos, Mtx mtx);
static s32 ghost_rec_is_spin_key(void);
static f32 ghost_unpack_f32(const u32* packed);
static u32 ghost_pack_f32(const f32* value);
static void ghost_pack_bits(u32* out, const u32* x, const u32* y, const u32* z);
static void ghost_unpack_bits(const u32* in, u32* x, u32* y, u32* z);
static void ghost_list_reset(s32 unused);
static void ghost_rot_to_quats(u32 count, Quaternion* out, const u8* rot_x, const s16* rot_y, const u8* rot_z);
static void ghost_aram_write(u32 aram_addr, void* buf, u32 size);
static void ghost_aram_read_cards(void);
static void ghost_sel_clear(void);
static void ghost_sel_set(s32 index);
static void ghost_sel_unset(s32 index);
static void ghost_sel_toggle(s32 index);
static u32 ghost_sel_test(s32 index);

/* ---- .data -------------------------------------------------------------------------------------------- */

/* 0x3E3A0 (its strings are 0x3E358-0x3E39F): ghost.c's copy of the race event names (camera.c, live_camera.c,
 * bg_common.c, _prolog.c have the same table); nothing uses it. */
const char* const g_ghost_event_names[8] = {
    "OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT", "SIDEBYSIDE", "START", "GOAL", "LAP",
};

/* The story mode's ghosts (lbl_1_data_3E3C0..3E3D8 and the table after them). */
static const char* const s_story_ghost_files[GHOST_STORY_FILE_NUM] = {"ghost00.bin", "ghost01.bin", "ghost02.bin"};

/* The calc function of each state (run by the "GhostCalc" event). */
static const GhostStateFunc s_ghost_calc_funcs[GHOST_STATE_NUM] = {
    ghost_calc_idle,
    ghost_rec_start,
    ghost_rec_frame,
    ghost_play,
    ghost_goal,
    ghost_calc_save_menu,
    ghost_calc_save_start,
    ghost_calc_save_wait,
    ghost_calc_save_exit,
    ghost_calc_save_error,
    ghost_calc_save_error_end,
    ghost_calc_save_check,
    ghost_calc_browser_open,
    ghost_calc_browser,
    ghost_calc_load_cards,
    ghost_calc_reset,
    ghost_calc_load,
};

/* s_ghost_disp_funcs: the disp function of each state (run by the "GhostDisp" event). */
static const GhostStateFunc s_ghost_disp_funcs[GHOST_STATE_NUM] = {
    ghost_disp_idle,      ghost_disp_rec_start,   ghost_draw_race,      ghost_draw,
    ghost_disp_goal,      ghost_save_make_record, ghost_save_start,     ghost_save_wait,
    ghost_save_exit,      ghost_save_error,       ghost_save_error_end, ghost_save_check,
    ghost_browser_open,   ghost_browser,          ghost_load_cards,     ghost_reset,
    ghost_replay_prepare,
};

/* "Original Machine" (custom machines in the ghost list; s_original_machine_jp: the Japanese text, then the
 * table). */
static const char s_original_machine_jp[] = "\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93";
static const char* const s_original_machine_text[GHOST_LANG_NUM] = {
    "Original Machine", "", "", "", "", s_original_machine_jp,
};

/* "Staff Ghost" (s_staff_ghost_jp). */
static const char s_staff_ghost_jp[] =
    "\x83X\x83^\x83"
    "b\x83t\x83S\x81[\x83X\x83g";
static const char* const s_staff_ghost_text[GHOST_LANG_NUM] = {
    "Staff Ghost", "", "", "", "", s_staff_ghost_jp,
};

/* The title of the ghost list window (lbl_1_data_3E4F4, 3E504 and the table after them). */
static const char* const s_select_ghost_text[GHOST_LANG_NUM] = {
    "SELECT GHOST", "", "", "", "", "GHOST SELECT",
};

/* s_ghost_state: the current GHOST_STATE_* (-1: none). */
static s32 s_ghost_state = -1;
/* s_ghost_next_state: the state taken at the next "GhostCalc" (-1: none). */
static s32 s_ghost_next_state = -1;
/* The machine of the recorded race (Car.machine of machine 0 at the goal; -1: none). */
static s16 s_ghost_machine_id = -1;
/* s_ghost_saved_state: the state to return to after the save menu (ghost_set_state). */
static s32 s_ghost_saved_state = -1;

/* s_staff_ghost_machines: the staff ghost's machine per cup and course
 * (main_rel 0xF22E4). */
static const u32 s_staff_ghost_machines[GHOST_STAFF_CUP_NUM][GHOST_STAFF_COURSE_NUM] = {
    {12, 29, 14, 23, 4, 0},  {22, 29, 12, 23, 22, 0}, {29, 27, 4, 15, 4, 0},
    {29, 17, 21, 12, 20, 0}, {39, 5, 31, 4, 40, 31},
};

/* s_staff_ghost_times: the staff ghost's time per cup and course, packed as
 * min << 20 | sec << 12 | msec (0: none). */
static const u32 s_staff_ghost_times[GHOST_STAFF_CUP_NUM][GHOST_STAFF_COURSE_NUM] = {
    {0x0003B3C4, 0x000382B3, 0x001382E7, 0x0013B38B, 0x0020F129, 0x00000000},
    {0x0010714B, 0x002192B1, 0x001230A9, 0x0021A322, 0x0011A225, 0x00000000},
    {0x0022838D, 0x00218381, 0x0023B075, 0x00232128, 0x00232328, 0x00000000},
    {0x0023A28A, 0x00209351, 0x00206394, 0x0023B04C, 0x0020310C, 0x00000000},
    {0x001062B2, 0x001260B2, 0x00206345, 0x00312110, 0x003322E4, 0x0002E37D},
};

/* (.data 0x3E820-0x3E88B, in ghost.c's string pool: "CHAMPION GHOST BATTLE", "RIVAL GHOST BATTLE", "GHOST BY EACH
 * MACHINE BATTLE", "STAFF GHOST BATTLE", "%02d", "%03d" - left over from code that is not in the game; nothing
 * uses them.) */

/* ---- .bss (in the original's order) ----------------------------------------------------------------- */

/* s_rec_frame: frame counter of the recording; s_rec_prev_frame the previous value. */
static u32 s_rec_frame;
static u32 s_rec_prev_frame;
/* s_ghost_active: the ghosts run in this race (ghost_race_init). */
static s32 s_ghost_active;
/* the recording reached the goal (its last frame is in) */
static s32 s_rec_done;
/* s_rec_overflow: the recording is too long to become a ghost. */
static s32 s_rec_overflow;
/* the next recorded frame is kept (set while the machine crashes or flies) */
static s32 s_rec_force;
/* s_save_no_card (cleared by ghost_save_check) */
static s32 s_save_no_card; /* the save failed for want of a card (ghost_save_error shows that message) */
/* s_save_data: the ghost file being saved (record and stream; ghost_save_start .. ghost_save_wait) */
static MemcardGhostData* s_save_data;
/* the newest ghost (the last slot) is the player's ghost of this session (ghost_race_finish) */
static s32 s_player_ghost_added;
/* s_ghost_list_loaded: ghost_list_load has filled the card list (until
 * ghost_list_take_selection). */
static s32 s_ghost_list_loaded;
/* s_ghost_list: the records of the ghosts on the memory cards, sorted by time. */
static MemcardGhostRecord s_ghost_list[GHOST_LIST_NUM];
/* s_ghost_list_data: their recorded streams (GHOST_STREAM_SIZE bytes each, NULL: none). */
static u8* s_ghost_list_data[GHOST_LIST_NUM];
/* The replay data of each ghost (one entry per key frame; ghost_race_finish, ghost_load_file_data, ghost_load_cards).
 */
static f32* s_ghost_time[GHOST_NUM]; /* frame number of each key frame */
static f32* s_ghost_x[GHOST_NUM];
static f32* s_ghost_y[GHOST_NUM];
static f32* s_ghost_z[GHOST_NUM];
static u8* s_ghost_rot_x[GHOST_NUM];
static s16* s_ghost_rot_y[GHOST_NUM];
static u8* s_ghost_rot_z[GHOST_NUM];
static u8* s_ghost_lap[GHOST_NUM];
static u16* s_ghost_lap_pos[GHOST_NUM];
/* The ghost files (record and stream) of each ghost. */
static MemcardGhostData* s_ghost_data[GHOST_NUM];
/* s_story_ghost: index of the story ghost (s_story_ghost_files), -1: none. */
static s32 s_story_ghost;
/* course of the chosen staff ghost (its file "./staff_ghost/ghost<course>.dat"), 0xFF: none */
static u8 s_staff_ghost_course;
/* g_info_screen_count */
s32 g_info_screen_count;
/* milliseconds since the first ghost crossed the goal (counted up by ghost_draw_race), 0: not yet */
static s32 s_ghost_goal_ms;
static s32 s_ghost_unk_16D8; /* cleared by ghost_race_init and never read: no use tells what it is */
/* s_ghost_saved_heap: the heap to return to in the story mode. */
static s32 s_ghost_saved_heap;
static u8 s_ghost_race_arg; /* the last argument of ghost_race_init: the course (the saved record's course) */
/* the recording buffer and its key frame flags (ghost_race_init) */
static GhostFrame* s_rec_frames;
static u8* s_rec_keep;
/* Spline tangents of the positions and the rotations of each ghost (ghost_replay_prepare makes them). */
static f32* s_ghost_x_tan[GHOST_NUM];
static f32* s_ghost_y_tan[GHOST_NUM];
static f32* s_ghost_z_tan[GHOST_NUM];
static Quaternion* s_ghost_rot[GHOST_NUM];
/* the events and their lists */
static s32 s_ghost_calc_event;
static s32 s_ghost_disp_event;
static EventList* s_ghost_calc_list;
static EventList* s_ghost_disp_list;
/* the race against the ghosts (ghost_goal): 1 all beaten, 3 at least one was faster, 0 none */
static u8 s_ghost_result;
/* s_staff_ghost_result: the same against the staff ghost */
static u8 s_staff_ghost_result;
/* s_ghost_count: ghosts of the race */
static u8 s_ghost_count;
static void* s_ghost_file_buf; /* the story / staff ghost file read from the disc (ghost_load_file_data parses it) */
static u32 s_ghost_file_size;  /* port: bytes of s_ghost_file_buf (ghost_load_file_data reads no further) */
/* card ghosts among them (ghost_list_take_selection) */
static u8 s_ghost_card_count;
/* where each ghost is (ghost_get_pos) */
static Vec s_ghost_pos[GHOST_NUM];
/* s_ghost_models: the machine model of each ghost (NULL: none) */
static SelMachineModel* s_ghost_models[GHOST_NUM];
/* the part models of the ghosts with custom machines */
static SelMachineDisp* s_ghost_custom_disps[GHOST_NUM];
/* the time gap shown in the race (milliseconds, ghost - player) */
static s32 s_ghost_time_gap;
static s32 s_ghost_unk_17C0; /* set to 1 by ghost_race_init and when ghost_race_finish loads the models, 0 at the
                                end of ghost_replay_prepare; never read: no use tells what it is */
static s32 s_ghost_unk_17C4; /* cleared by ghost_race_init and ghost_race_exit and never read: no use tells what
                                it is */
/* s_ghost_visible: the ghosts are replayed with burners and name plates */
static s32 s_ghost_visible;
/* s_rec_invalid: the race does not count (no result, no new ghost) */
static s32 s_rec_invalid;
/* the machine of each ghost (-1: none), custom machine and its parts (body, cockpit, booster) */
static s16 s_ghost_machine[GHOST_NUM];
static s32 s_ghost_custom[GHOST_NUM];
static u8 s_ghost_parts[GHOST_NUM][3];
/* the replayed frame of each ghost */
static u16 s_ghost_frame[GHOST_NUM];
/* the race time of each ghost in milliseconds */
static u32 s_ghost_time_ms[GHOST_NUM];
/* frames in the recording buffer */
static u32 s_rec_count;
/* key frames of each ghost */
static u32 s_ghost_frame_num[GHOST_NUM];
/* parameters for loading a ghost machine's model */
static CarModelParams s_ghost_model_params[GHOST_NUM]; /* ghost_race_finish uses [0]; ghost_replay_prepare one per
                                                         ghost of a normal machine */
/* g_ghost_mtx */
Mtx g_ghost_mtx[GHOST_MTX_NUM];
/* the racers the ghosts' burners belong to (burner_create_car; ghost_pose_car poses them) */
static Car s_ghost_cars[GHOST_NUM];
/* s_ghost_sel_flags: the ghosts chosen on the course menu (bit 0 the staff ghost, bit n + 1
 * entry n of the card list; ghost_sel_set and the other ghost_sel_* functions) */
static u32 s_ghost_sel_flags[GHOST_SEL_FLAG_WORDS];
static s32 s_list_course; /* course the list cursor belongs to (-1: none) */
static s32 s_list_state;  /* 1 while the card list is loaded (ghost_list_load) */
/* s_list_cursor: the row of the ghost list */
static u8 s_list_cursor;
static s32 s_list_wait; /* frames until the list window is open */
static s32 s_ghost_unk_3888; /* cleared by ghost_list_load and never read: no use tells what it is */
static u8 s_ghost_unk_388C;  /* the same */
static s32 s_list_scroll; /* first row shown */
/* the goal frame was recorded */
static s32 s_ghost_goal_done;
/* the recording: the player's course position, its lap position and laps */
static CarCourse* s_rec_course;
static f32 s_rec_lap_pos_prev;
static f32 s_rec_lap_pos;
static s8 s_rec_lap;
static s8 s_rec_lap_prev;
static s8 s_rec_lap_max;
static u32 s_lap_gap_timer;   /* frames the time gap at a new lap is still shown */
static GhostFrame* s_rec_ptr; /* the next recorded frame */
static u8* s_rec_keep_ptr;    /* its key frame flag */
static s32 s_rec_key_count;   /* key frames recorded */
/* s_rec_spin_frames: frames of the spin attack so far */
static s32 s_rec_spin_frames;
static f32 s_rec_fill;         /* the part of a ghost's stream still free (1: empty) */
static s32 s_rec_long_air_frames; /* frames CAR_FLAG_AIRBORNE_LONG has been set */
/* the replayed ghosts: matrix, position and time gap of the frame, matrix and position of the next */
static Mtx s_ghost_mtx_cur[GHOST_NUM];
static Vec s_ghost_pos_cur[GHOST_NUM];
static s32 s_ghost_gap[GHOST_NUM];
static Mtx s_ghost_mtx_next[GHOST_NUM];
static Vec s_ghost_pos_next[GHOST_NUM];
static s32 s_lap_gap; /* the time gap shown at a new lap */
/* s_ghost_browser: the card browser of the save menu */
static MemcardBrowser s_ghost_browser;
/* s_aram_done: set by ghost_aram_dma_done when an ARAM transfer has finished (the dtk object is 0x5C bytes:
 * this word and s_ghost_plate_text) */
static volatile s32 s_aram_done;
/* the name plate text of each ghost (ghost_get_plate_text: "STAFF", "G1", ...) */
static char s_ghost_plate_text[GHOST_NUM][17];
/* s_story_ghost_frames: frames the story ghost has been shown */
static s32 s_story_ghost_frames;

/* Clears the machine of every ghost. */
static inline void ghost_clear_machines(void) {
    s32 i;

    for (i = 0; i < GHOST_NUM; i++) {
        s_ghost_machine[i] = -1;
        s_ghost_custom[i] = 0;
        s_ghost_parts[i][0] = 0;
        s_ghost_parts[i][1] = 0;
        s_ghost_parts[i][2] = 0;
    }
}

/* ---- functions ---------------------------------------------------------------------------------------- */

/* Clears the ghost list and the replay data (game start). */
/* @orig main_rel 0x000E9680 */
void ghost_init(void) {
    s32 i;

    mem_set_fast(s_ghost_list, 0, sizeof(s_ghost_list));
    mem_set_fast(s_ghost_list_data, 0, sizeof(s_ghost_list_data));
    for (i = 0; i < GHOST_NUM; i++) {
        s_ghost_time[i] = NULL;
        s_ghost_x[i] = NULL;
        s_ghost_y[i] = NULL;
        s_ghost_z[i] = NULL;
        s_ghost_rot_x[i] = NULL;
        s_ghost_rot_y[i] = NULL;
        s_ghost_rot_z[i] = NULL;
        s_ghost_lap[i] = NULL;
        s_ghost_lap_pos[i] = NULL;
        s_ghost_data[i] = NULL;
    }
    s_story_ghost = -1;
    s_staff_ghost_course = 0xFF;
    g_info_screen_count = 0;
}

/* Sets the ghosts up for a race (game.c): the recording buffer, the events, the story ghost or the staff
 * ghost from the disc and the ghosts chosen on the course menu. Ghosts run in story races with a story ghost
 * and in races of mode 2 or 10 only. */
/* @orig main_rel 0x000E9770 */
void ghost_race_init(EventList* calc_list, EventList* disp_list, u8 race_mode, u8 arg) {
    char path[0x100];
    LoadFile file;
    LoadFile staff_file;
    u32 size;

    s_ghost_goal_ms = 0;
    s_ghost_unk_16D8 = 0;
    if ((g_game_mode != MD_STORY || s_story_ghost == -1) && race_mode != 2 && race_mode != 10) {
        s_ghost_active = 0;
        return;
    }
    if (g_game_mode == MD_STORY) {
        s_ghost_saved_heap = heap_set_current(game_get_sub_heap());
    }
    s_ghost_race_arg = arg;
    s_ghost_active = 1;
    s_rec_frames = alloc_calloc(g_main_heap, GHOST_REC_BUF_SIZE, "ghost.c", 553);
    s_rec_keep = alloc_calloc(g_main_heap, GHOST_REC_KEEP_SIZE, "ghost.c", 554);
    s_ghost_x_tan[0] = NULL;
    s_ghost_y_tan[0] = NULL;
    s_ghost_z_tan[0] = NULL;
    s_ghost_rot[0] = NULL;
    s_ghost_x_tan[1] = NULL;
    s_ghost_y_tan[1] = NULL;
    s_ghost_z_tan[1] = NULL;
    s_ghost_rot[1] = NULL;
    s_ghost_x_tan[2] = NULL;
    s_ghost_y_tan[2] = NULL;
    s_ghost_z_tan[2] = NULL;
    s_ghost_rot[2] = NULL;
    s_ghost_x_tan[3] = NULL;
    s_ghost_y_tan[3] = NULL;
    s_ghost_z_tan[3] = NULL;
    s_ghost_rot[3] = NULL;
    s_ghost_x_tan[4] = NULL;
    s_ghost_y_tan[4] = NULL;
    s_ghost_z_tan[4] = NULL;
    s_ghost_rot[4] = NULL;
    s_ghost_calc_event = 0;
    s_ghost_disp_event = 0;
    s_ghost_calc_list = calc_list;
    s_ghost_disp_list = disp_list;
    event_set_list(calc_list);
    s_ghost_calc_event = event_add("GhostCalc", ghost_calc, NULL, 29);
    event_set_list(disp_list);
    s_ghost_disp_event = event_add("GhostDisp", ghost_disp, NULL, 26);
    s_rec_overflow = 0;
    s_ghost_next_state = -1;
    s_ghost_result = 0;
    s_staff_ghost_result = 0;

    if (s_story_ghost >= 0) {
        s_ghost_data[0] = alloc_calloc(g_main_heap, sizeof(MemcardGhostData), "ghost.c", 606);
        sprintf(path, "story_ghost/%s", s_story_ghost_files[s_story_ghost]);
        OSReport("StoryGhost : %s  %d\n", path, DVDConvertPathToEntrynum(path));
        if (load_open(path, &file)) {
            s_ghost_count++;
            size = (load_get_length(&file) + 0x1F) & ~0x1Fu;
            s_ghost_file_buf = alloc_calloc(g_main_heap, size, "ghost.c", 612);
            s_ghost_file_size = size; /* port */
            DCFlushRange(s_ghost_file_buf, size + 0x20);
            load_read(&file, s_ghost_file_buf, (s32)size, 0);
            load_close(&file);
            ghost_load_file_data();
        }
    }
    if (s_staff_ghost_course != 0xFF) {
        /* The staff ghost takes the last slot (ghost_list_take_selection counted it). */
        s_ghost_data[s_ghost_count - 1] = alloc_calloc(g_main_heap, sizeof(MemcardGhostData), "ghost.c", 634);
        sprintf(path, "./staff_ghost/ghost%d.dat", s_staff_ghost_course);
        if (load_open(path, &staff_file)) {
            size = (load_get_length(&staff_file) + 0x1F) & ~0x1Fu;
            s_ghost_file_buf = alloc_calloc(g_main_heap, size, "ghost.c", 638);
            s_ghost_file_size = size; /* port */
            DCFlushRange(s_ghost_file_buf, size + 0x20);
            load_read(&staff_file, s_ghost_file_buf, (s32)size, 0);
            load_close(&staff_file);
            ghost_load_file_data();
        } else {
            s_ghost_count--;
            ghost_sel_set(0);
        }
    }
    ghost_aram_read_cards();
    if (s_ghost_card_count != 0) {
        s_ghost_state = GHOST_STATE_LOAD_CARDS;
    } else if (s_staff_ghost_course != 0xFF || s_story_ghost >= 0) {
        s_ghost_state = GHOST_STATE_LOAD;
    }
    mem_set_fast(s_ghost_pos, 0, sizeof(s_ghost_pos));
    mem_set_fast(s_ghost_models, 0, sizeof(s_ghost_models));
    mem_set_fast(s_ghost_custom_disps, 0, sizeof(s_ghost_custom_disps));
    s_ghost_time_gap = 0;
    s_player_ghost_added = 0;
    s_ghost_unk_17C0 = 1;
    s_ghost_unk_17C4 = 0;
    s_ghost_visible = 1;
    if (g_game_mode == MD_STORY) {
        heap_set_current(s_ghost_saved_heap);
    }
    s_rec_invalid = 1;
    s_rec_done = 0;
    s_ghost_machine_id = -1;
    (void)s_ghost_unk_16D8; /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_ghost_unk_17C0;
    (void)s_ghost_unk_17C4;
}

/* "GhostCalc": takes the requested state and runs its calc function (not while the screen fades). */
/* @orig main_rel 0x000E9BA8 */
static void ghost_calc(void* arg) {
    (void)arg;
    if (s_ghost_active == 0) {
        return;
    }
    if (fade_is_active()) {
        return;
    }
    if (g_game_mode == MD_STORY) {
        s_ghost_saved_heap = heap_set_current(game_get_sub_heap());
    }
    if (s_ghost_next_state >= 0) {
        s_ghost_state = s_ghost_next_state;
        s_ghost_next_state = -1;
    }
    if (s_ghost_state >= 0) {
        s_ghost_calc_funcs[s_ghost_state]();
    }
    if (g_game_mode == MD_STORY) {
        heap_set_current(s_ghost_saved_heap);
    }
}

/* "GhostDisp": runs the disp function of the state. */
/* @orig main_rel 0x000E9C68 */
static void ghost_disp(void* arg) {
    (void)arg;
    if (s_ghost_active == 0) {
        return;
    }
    if (g_game_mode == MD_STORY) {
        s_ghost_saved_heap = heap_set_current(game_get_sub_heap());
    }
    if (s_ghost_state >= 0) {
        s_ghost_disp_funcs[s_ghost_state]();
    }
    if (g_game_mode == MD_STORY) {
        heap_set_current(s_ghost_saved_heap);
    }
}

/* Frees everything of the race (game.c, the race ends): buffers, models, replay data, the events. */
/* @orig main_rel 0x000E9CFC */
void ghost_race_exit(void) {
    char dbg[0x100];
    s32 heap;
    u32 i;

    /* Nothing to free when no ghosts ran in this race. */
    if (s_ghost_active == 0) {
        return;
    }
    /* In story mode, switch to the sub heap and remember the old one. */
    if (g_game_mode == MD_STORY) {
        s_ghost_saved_heap = heap_set_current(game_get_sub_heap());
    }
    s_ghost_active = 0;
    /* Free the recording buffer and its key frame flags. */
    if (s_rec_frames != NULL) {
        alloc_free(g_main_heap, s_rec_frames, "ghost.c", 851);
        s_rec_frames = NULL;
    }
    if (s_rec_keep != NULL) {
        alloc_free(g_main_heap, s_rec_keep, "ghost.c", 856);
        s_rec_keep = NULL;
    }
    ghost_clear_machines();
    /* Free the models and the replay data of each ghost. */
    for (i = 0; i < GHOST_NUM; i++) {
        /* Unload and free the custom part models. */
        if (s_ghost_custom_disps[i] != NULL) {
            sel_machine_disp_unload(s_ghost_custom_disps[i]);
            alloc_free(g_main_heap, s_ghost_custom_disps[i], "ghost.c", 873);
            sprintf(dbg, "pcarobj[%d]\n", (s32)i);
            s_ghost_custom_disps[i] = NULL;
        }
        /* Free the machine model and its archive. */
        if (s_ghost_models[i] != NULL) {
            if (s_ghost_models[i]->archive != -1) {
                ArchiveFreeARC(s_ghost_models[i]->archive);
                s_ghost_models[i]->archive = -1;
            }
            car_model_unload(s_ghost_models[i]);
            alloc_free(g_main_heap, s_ghost_models[i], "ghost.c", 888);
            sprintf(dbg, "carobj[%d]\n", (s32)i);
            s_ghost_models[i] = NULL;
        }
        if (s_ghost_x_tan[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_x_tan[i], "ghost.c", 897);
            s_ghost_x_tan[i] = NULL;
        }
        if (s_ghost_y_tan[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_y_tan[i], "ghost.c", 898);
            s_ghost_y_tan[i] = NULL;
        }
        if (s_ghost_z_tan[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_z_tan[i], "ghost.c", 899);
            s_ghost_z_tan[i] = NULL;
        }
        if (s_ghost_rot[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot[i], "ghost.c", 900);
            s_ghost_rot[i] = NULL;
        }
        /* The replay data: key frame times, positions, rotations, laps and lap positions. */
        if (s_ghost_time[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_time[i], "ghost.c", 901);
            s_ghost_time[i] = NULL;
        }
        if (s_ghost_x[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_x[i], "ghost.c", 902);
            s_ghost_x[i] = NULL;
        }
        if (s_ghost_y[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_y[i], "ghost.c", 903);
            s_ghost_y[i] = NULL;
        }
        if (s_ghost_z[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_z[i], "ghost.c", 904);
            s_ghost_z[i] = NULL;
        }
        if (s_ghost_rot_x[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_x[i], "ghost.c", 905);
            s_ghost_rot_x[i] = NULL;
        }
        if (s_ghost_rot_y[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_y[i], "ghost.c", 906);
            s_ghost_rot_y[i] = NULL;
        }
        if (s_ghost_rot_z[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_z[i], "ghost.c", 907);
            s_ghost_rot_z[i] = NULL;
        }
        if (s_ghost_lap[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_lap[i], "ghost.c", 908);
            s_ghost_lap[i] = NULL;
        }
        if (s_ghost_lap_pos[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_lap_pos[i], "ghost.c", 909);
            s_ghost_lap_pos[i] = NULL;
        }
        /* Free the ghost file (record and stream). */
        sprintf(dbg, "save_???[%d]\n", (s32)i);
        if (s_ghost_data[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_data[i], "ghost.c", 917);
            s_ghost_data[i] = NULL;
        }
    }
    /* The common machine texture lives on the sub heap. */
    if (g_car_common_tpl != NULL) {
        heap = heap_set_current(game_get_sub_heap());
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
        heap_set_current(heap);
    }
    /* No ghost state (-1), no ghosts, no story ghost and no staff ghost. */
    s_ghost_next_state = -1;
    s_ghost_state = -1;
    s_story_ghost = -1;
    s_ghost_count = 0;
    s_ghost_card_count = 0;
    s_ghost_unk_17C4 = 0;
    s_rec_overflow = 0;
    s_staff_ghost_course = 0xFF;
    /* Story mode: back to the heap saved above. */
    if (g_game_mode == MD_STORY) {
        heap_set_current(s_ghost_saved_heap);
    }
    /* Kill the ghost calc and display events. */
    event_set_list(s_ghost_calc_list);
    if (s_ghost_calc_event != 0) {
        event_kill(s_ghost_calc_event);
    }
    event_set_list(s_ghost_disp_list);
    if (s_ghost_disp_event != 0) {
        event_kill(s_ghost_disp_event);
    }
    s_ghost_calc_list = NULL;
    s_ghost_disp_list = NULL;
    s_ghost_calc_event = 0;
    s_ghost_disp_event = 0;
    /* Clear the card ghost list. */
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        mem_set_fast(&s_ghost_list[i], 0, sizeof(s_ghost_list[i]));
    }
    /* Reset the recording: it does not count, has not reached the goal, and no player machine is known. */
    s_rec_invalid = 1;
    s_rec_done = 0;
    s_ghost_machine_id = -1;
}

/* Counts the key frames of the recording and finds the packing step: every step-th frame and the key frames
 * are kept so that the ghost fits its stream. Returns the step, above GHOST_PACK_STEP_MAX if none fits. */
static inline u32 ghost_rec_pack_step(void) {
    u32 kept;
    u32 total;
    u32 step;
    u32 i;
    const u8* keep;

    kept = 0;
    keep = s_rec_keep;
    for (i = 0; i < s_rec_count; i++) {
        if (*keep != 0) {
            kept++;
        }
        keep++;
    }
    total = s_rec_count + 1;
    for (step = 1; step <= GHOST_PACK_STEP_MAX; step++) {
        if ((kept + total / step + 1) * sizeof(GhostFrame) < GHOST_STREAM_SIZE) {
            break;
        }
        total++;
    }
    return step;
}

/* Packs the recording with `step` (ghost_rec_pack_step): the kept frames move to the front, each carrying
 * the frames that were dropped before it. */
static inline void ghost_rec_pack(u32 step) {
    GhostFrame* dst;
    u32 i;
    u32 frames;
    u32 num;

    if (step == 1) {
        return;
    }
    dst = s_rec_frames;
    frames = 0;
    num = 0;
    for (i = 0; i < s_rec_count; i++) {
        if (i % step == 0 || s_rec_keep[i] != 0) {
            num++;
            *dst = s_rec_frames[i];
            dst->frames = (u8)frames;
            frames = 0;
            dst++;
        }
        /* (read after the copy: a frame copied onto itself has its count replaced already) */
        frames += s_rec_frames[i].frames;
    }
    for (i = 0; i < s_rec_count; i++) {
        s_rec_keep[i] = 0;
    }
    s_rec_count = num;
}

/* After the race (game.c): a new best race becomes the player's ghost (replacing the one of this session),
 * then the models of the ghosts are loaded for the next race. no_save: only reload. */
/* @orig main_rel 0x000EA314 */
void ghost_race_finish(s32 no_save) {
    char dbg[0x100];
    char name[0x20];
    char path[0x40];
    SelPartsSpec spec;
    f32 speed;
    u8 count;
    GamePlayerTimes* times;
    u32 ms;
    s32 save;
    u32 step;
    u32 g;
    u32 i;
    u32 last;
    f32 t;
    GhostFrame* frame;
    u32 px;
    u32 py;
    u32 pz;
    s16 machine;
    CustomMachine* custom;
    SelMachineModel* model;

    /* Nothing to do when ghosts are not active in this race. */
    if (s_ghost_active == 0) {
        return;
    }
    /* In story mode, switch to the sub-heap and remember the old one. */
    if (g_game_mode == MD_STORY) {
        s_ghost_saved_heap = heap_set_current(game_get_sub_heap());
    }
    /* Reset the goal timer, the overflow flag, and the replayed frame and position of each ghost. */
    s_ghost_goal_ms = 0;
    s_rec_overflow = 0;
    mem_set_fast(s_ghost_frame, 0, sizeof(s_ghost_frame));
    mem_set_fast(s_ghost_pos, 0, sizeof(s_ghost_pos));
    /* A finished race that counts (not in story mode, no_save 0) may become the player's ghost. */
    if (no_save == 0 && s_rec_done != 0 && s_rec_invalid == 0 && g_game_mode != MD_STORY) {
        /* Read the player's total time in milliseconds. */
        times = game_get_player_times(0, &speed, &count);
        ms = times->total.min * 60000 + times->total.msec + times->total.sec * 1000;
        save = 0;
        /* Add it when no player ghost exists yet and a slot is free; replace the player's ghost (the last slot)
         * only when this race is faster. */
        if (s_ghost_count >= GHOST_NUM && s_player_ghost_added == 0) {
            save = 0;
        } else if (s_player_ghost_added == 0) {
            save = 1;
        } else if (ms < s_ghost_time_ms[s_ghost_count - 1] && s_player_ghost_added != 0) {
            save = 1;
        }
        /* Pack the recording and build the new ghost data. */
        if (save != 0) {
            step = ghost_rec_pack_step();
            /* No packing step fits the recording into a ghost stream: no new ghost. */
            if (step > GHOST_PACK_STEP_MAX) {
                goto load_models;
            }
            ghost_rec_pack(step);
            /* Reuse the slot if the player ghost was already added this session. */
            if (s_player_ghost_added != 0) {
                s_ghost_count--;
            }
            g = s_ghost_count;
            /* Free any old replay data of slot g. */
            if (s_ghost_time[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_time[g], "ghost.c", 1089);
                s_ghost_time[g] = NULL;
            }
            if (s_ghost_x[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_x[g], "ghost.c", 1090);
                s_ghost_x[g] = NULL;
            }
            if (s_ghost_y[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_y[g], "ghost.c", 1091);
                s_ghost_y[g] = NULL;
            }
            if (s_ghost_z[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_z[g], "ghost.c", 1092);
                s_ghost_z[g] = NULL;
            }
            if (s_ghost_rot_x[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_rot_x[g], "ghost.c", 1093);
                s_ghost_rot_x[g] = NULL;
            }
            if (s_ghost_rot_y[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_rot_y[g], "ghost.c", 1094);
                s_ghost_rot_y[g] = NULL;
            }
            if (s_ghost_rot_z[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_rot_z[g], "ghost.c", 1095);
                s_ghost_rot_z[g] = NULL;
            }
            if (s_ghost_lap[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_lap[g], "ghost.c", 1096);
                s_ghost_lap[g] = NULL;
            }
            if (s_ghost_lap_pos[g] != NULL) {
                alloc_free(g_main_heap, s_ghost_lap_pos[g], "ghost.c", 1097);
                s_ghost_lap_pos[g] = NULL;
            }
            /* New replay arrays, one entry per frame left in the packed recording. */
            sprintf(dbg, "save_???[%d]\n", (s32)g);
            s_ghost_frame_num[g] = s_rec_count;
            s_ghost_x[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 1105);
            s_ghost_y[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 1106);
            s_ghost_z[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 1107);
            s_ghost_time[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 1108);
            s_ghost_rot_x[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 1109);
            s_ghost_rot_y[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(s16), "ghost.c", 1110);
            s_ghost_rot_z[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 1111);
            s_ghost_lap[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 1112);
            s_ghost_lap_pos[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(u16), "ghost.c", 1113);
            sprintf(dbg, "save_???[%d]\n", (s32)g);

            /* the replay data of the new ghost */
            t = 0.0f;
            frame = s_rec_frames;
            /* fill the replay arrays from the packed recording */
            for (i = 0; i < s_ghost_frame_num[g] - 1; i++) {
                s_ghost_time[g][i] = t;
                ghost_unpack_bits(frame->pos, &px, &py, &pz);
                s_ghost_x[g][i] = ghost_unpack_f32(&px);
                s_ghost_y[g][i] = ghost_unpack_f32(&py);
                s_ghost_z[g][i] = ghost_unpack_f32(&pz);
                s_ghost_rot_x[g][i] = frame->rot_x;
                s_ghost_rot_y[g][i] = frame->rot_y;
                s_ghost_rot_z[g][i] = frame->rot_z;
                s_ghost_lap[g][i] = frame->lap;
                s_ghost_lap_pos[g][i] = frame->lap_pos;
                frame++;
                t += (f32)frame->frames;
            }
            last = s_ghost_frame_num[g] - 1;
            s_ghost_time[g][last] = t;
            frame = &s_rec_frames[last];
            /* last key frame of the new ghost */
            ghost_unpack_bits(frame->pos, &px, &py, &pz);
            s_ghost_x[g][last] = ghost_unpack_f32(&px);
            s_ghost_y[g][last] = ghost_unpack_f32(&py);
            s_ghost_z[g][last] = ghost_unpack_f32(&pz);
            s_ghost_rot_x[g][last] = frame->rot_x;
            s_ghost_rot_y[g][last] = frame->rot_y;
            s_ghost_rot_z[g][last] = frame->rot_z;
            s_ghost_lap[g][last] = frame->lap;
            s_ghost_lap_pos[g][last] = frame->lap_pos;

            /* record the machine and race time of the new ghost */
            machine = s_ghost_machine_id;
            s_ghost_machine[g] = machine;
            s_ghost_time_ms[g] = times->total.min * 60000 + times->total.msec + times->total.sec * 1000;
            /* A custom machine keeps its three part ids (body, cockpit, booster). */
            if (machine >= GHOST_MACHINE_CUSTOM_FIRST && machine < GHOST_MACHINE_CUSTOM_END) {
                s_ghost_custom[g] = 1;
                custom = game_get_custom_machines();
                s_ghost_parts[g][0] = custom->parts[0].part_id;
                s_ghost_parts[g][1] = custom->parts[1].part_id;
                s_ghost_parts[g][2] = custom->parts[2].part_id;
            } else {
                s_ghost_custom[g] = 0;
            }
            /* make sure the ghost file data exists */
            if (s_ghost_data[g] == NULL) {
                s_ghost_data[g] = alloc_calloc(g_main_heap, sizeof(MemcardGhostData), "ghost.c", 1189);
            }
            /* The ghost file gets the race time; the new ghost is the player's ghost of this session. */
            s_ghost_data[g]->record.time_min = times->total.min;
            s_ghost_data[g]->record.time_sec = times->total.sec;
            s_ghost_data[g]->record.time_msec = times->total.msec;
            s_player_ghost_added = 1;
            s_ghost_count++;
            ghost_replay_prepare();
        }
    }

load_models:
    /* load the models for each ghost */
    for (i = 0; i < s_ghost_count; i++) {
        /* custom ghosts load part models */
        if (s_ghost_custom[i] != 0) {
            if (s_ghost_custom_disps[i] != NULL) {
                continue;
            }
            s_ghost_custom_disps[i] = alloc_calloc(g_main_heap, sizeof(SelMachineDisp), "ghost.c", 1245);
            DCInvalidateRange(s_ghost_custom_disps[i], sizeof(SelMachineDisp));
            sprintf(dbg, "pcarobj[%d]\n", (s32)i);
            /* pick the variant mask by ghost count */
            if (s_ghost_count <= 1) {
                spec.variant_mask = 1;
            } else if (s_ghost_count <= 3) {
                spec.variant_mask = 2;
            } else {
                spec.variant_mask = 4;
            }
            spec.parts[0] = s_ghost_parts[i][0];
            spec.parts[1] = s_ghost_parts[i][1];
            spec.parts[2] = s_ghost_parts[i][2];
            avfile_change_dir("vehicle_parts/");
            sel_machine_disp_load(&spec, s_ghost_custom_disps[i]);
            avfile_change_dir("..");
            /* allocate the model and pick its slot */
            s_ghost_models[i] = alloc_calloc(g_main_heap, sizeof(SelMachineModel), "ghost.c", 1268);
            if (s_ghost_count <= 1) {
                s_ghost_models[i]->model_slot = 0;
            } else if (s_ghost_count <= 3) {
                s_ghost_models[i]->model_slot = 1;
            } else {
                s_ghost_models[i]->model_slot = 2;
            }
            /* finish the custom machine model: link the part models and mark it as parts-based */
            s_ghost_models[i]->custom = s_ghost_custom_disps[i];
            s_ghost_models[i]->flags = SEL_MACHINE_MODEL_FLAG_PARTS;
            s_ghost_models[i]->archive = -1;
        } else {
            /* non-custom machine: skip if already loaded */
            if (s_ghost_models[i] != NULL) {
                continue;
            }
            s_ghost_models[i] = alloc_calloc(g_main_heap, sizeof(SelMachineModel), "ghost.c", 1284);
            DCInvalidateRange(s_ghost_models[i], sizeof(SelMachineModel));
            sprintf(dbg, "carobj[%d]\n", (s32)i);
            /* pick the model slot and params by ghost count */
            car_model_params_init((s8)s_ghost_machine[i], &s_ghost_model_params[0]);
            if (s_ghost_count <= 1) {
                s_ghost_models[i]->model_slot = 0;
                car_model_params_init_player(s_ghost_machine[i], &s_ghost_model_params[0]);
                s_ghost_model_params[0].gma_mask = 1;
            } else if (s_ghost_count <= 3) {
                s_ghost_models[i]->model_slot = 1;
                car_model_params_init_cpu(s_ghost_machine[i], &s_ghost_model_params[0]);
                s_ghost_model_params[0].gma_mask = 2;
            } else {
                s_ghost_models[i]->model_slot = 2;
                car_model_params_init_player(s_ghost_machine[i], &s_ghost_model_params[0]);
                s_ghost_model_params[0].gma_mask = 4;
            }
            s_ghost_model_params[0].player = (s16)i;
            /* port: the original flushes 0x460 bytes (0x20 past the model) */
            DCFlushRange(s_ghost_models[i], sizeof(SelMachineModel));
            car_get_file_name(s_ghost_model_params[0].machine, name, 0);
            /* Model slot 1 loads the _e archive, the other slots the _p archive. */
            if (s_ghost_models[i]->model_slot == 1) {
                sprintf(path, "vehicle/%s_e.arc.lz", name);
            } else {
                sprintf(path, "vehicle/%s_p.arc.lz", name);
            }
            /* load the machine model from the archive */
            model = s_ghost_models[i];
            model->archive = ArchiveAllocARC(path, 1);
            archive_set_enabled(1);
            ArchiveSetCurrent(s_ghost_models[i]->archive);
            archive_change_dir("vehicle/");
            car_model_load_ex(&s_ghost_model_params[0], s_ghost_models[i], 1);
            archive_change_dir("..");
            archive_set_enabled(0);
            /* Free the archive again; a normal machine model has no part models and no flags. */
            if (s_ghost_models[i]->archive != -1) {
                ArchiveFreeARC(s_ghost_models[i]->archive);
                s_ghost_models[i]->archive = -1;
            }
            s_ghost_unk_17C0 = 1;
            s_ghost_models[i]->custom = NULL;
            s_ghost_models[i]->flags = 0;
        }
        s_ghost_models[i]->emblem_set = NULL;
    }
    /* clear the ghost matrices */
    for (i = 0; i < GHOST_NUM; i++) {
        mem_set_fast(g_ghost_mtx[i], 0, sizeof(g_ghost_mtx[i]));
    }
    /* destroy the ghost burners */
    for (i = 0; i < s_ghost_count; i++) {
        burner_destroy_car(&s_ghost_cars[i]);
    }
    /* reset the ghost state and restore the story heap */
    s_ghost_next_state = GHOST_STATE_IDLE;
    s_ghost_state = GHOST_STATE_IDLE;
    if (g_game_mode == MD_STORY) {
        heap_set_current(s_ghost_saved_heap);
    }
}

/* game.c: the race does not count (1) or counts again (0). */
/* @orig main_rel 0x000EB074 */
void ghost_set_rec_invalid(s32 invalid) { s_rec_invalid = invalid; }

/* Requests a state (taken at the next "GhostCalc"); GHOST_STATE_SAVE_CHECK remembers the current one to
 * return to after the save menu. */
/* @orig main_rel 0x000EB080 */
void ghost_set_state(s32 state) {
    if (s_ghost_active == 0) {
        return;
    }
    if (state == GHOST_STATE_SAVE_CHECK) {
        s_ghost_saved_state = s_ghost_state;
    }
    s_ghost_next_state = state;
}

/* Ghosts of the race (0 without ghosts). */
/* @orig main_rel 0x000EB0B0 */
s32 ghost_get_count(void) { return s_ghost_active != 0 ? s_ghost_count : 0; }

/* Where ghost `index` is, NULL while it is not shown (no model, before its first frames or after its last
 * frame). With the player's ghost of this session and a staff ghost the last two slots are swapped. */
/* @orig main_rel 0x000EB0D8 */
Vec* ghost_get_pos(u32 index) {
    u32 count;

    if (s_ghost_active == 0) {
        return NULL;
    }
    if (s_ghost_models[index] == NULL && s_ghost_custom_disps[index] == NULL) {
        return NULL;
    }
    if (s_ghost_frame[index] <= 1 || s_ghost_time[index][s_ghost_frame_num[index] - 1] <= (f32)s_ghost_frame[index]) {
        return NULL;
    }
    if (s_player_ghost_added != 0 && s_staff_ghost_course != 0xFF) {
        count = s_ghost_count;
        if (index == count - 2) {
            return &s_ghost_pos[count - 1];
        }
        if (index == count - 1) {
            return &s_ghost_pos[count - 2];
        }
        return &s_ghost_pos[index];
    }
    return &s_ghost_pos[index];
}

/* Non-zero while the chosen ghosts are loaded (GHOST_STATE_LOAD_CARDS .. GHOST_STATE_LOAD). */
/* @orig main_rel 0x000EB200 */
s32 ghost_is_loading(void) {
    if (s_ghost_active == 0) {
        return 0;
    }
    if (s_ghost_state == GHOST_STATE_LOAD_CARDS || s_ghost_state == GHOST_STATE_LOAD ||
        s_ghost_state == GHOST_STATE_RESET) {
        return 1;
    }
    return 0;
}

/* Non-zero while the save menu runs (GHOST_STATE_SAVE_FIRST .. GHOST_STATE_SAVE_LAST). */
/* @orig main_rel 0x000EB248 */
s32 ghost_is_saving(void) {
    s32 state;

    if (s_ghost_active == 0) {
        return 0;
    }
    state = s_ghost_state;
    if ((u32)(state - 9) <= 4 || (u32)(state - 5) <= 2 || state == 8) {
        return 1;
    }
    return 0;
}

/* sel module (course menu start): no ghost chosen. */
/* @orig main_rel 0x000EB29C */
void ghost_list_clear(void) {
    s_staff_ghost_course = 0xFF;
    s_ghost_count = 0;
    s_ghost_card_count = 0;
    ghost_clear_machines();
}

/* sel module: starts loading the ghosts of the memory cards into the list (ghost_list_update finishes). */
/* @orig main_rel 0x000EB330 */
void ghost_list_load(void) {
    MemcardRequest req;
    s32 i;

    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (s_ghost_list_data[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_list_data[i], "ghost.c", 1574);
        }
    }
    s_list_course = -1;
    s_ghost_list_loaded = 1;
    mem_set_fast(s_ghost_list, 0, sizeof(s_ghost_list));
    mem_set_fast(s_ghost_list_data, 0, sizeof(s_ghost_list_data));
    if (memcard_has_card(0) == 0 && memcard_has_card(1) == 0) {
        s_list_state = 0;
        return;
    }
    memcard_lists_free();
    memcard_lists_init();
    mem_set_fast(&req, 0, sizeof(req));
    mem_set_fast(&g_memcard_lists[0][0], 0, sizeof(g_memcard_lists[0][0]));
    req.type = MEMCARD_FILE_GHOST;
    req.data = g_memcard_lists;
    req.list_types = 4;
    if (memcard_has_card(0) != 0 && memcard_has_card(1) != 0) {
        memcard_request(MEMMODE_LIST_AND_LOAD, 2, &req);
    } else {
        memcard_request(MEMMODE_LIST_AND_LOAD, 4, &req);
    }
    s_list_state = 1;
    s_list_cursor = 0;
    ghost_sel_clear();
    s_list_wait = GHOST_LIST_OPEN_FRAMES;
    s_ghost_unk_3888 = 0;
    s_ghost_unk_388C = 0;
    s_list_scroll = 0;
    (void)s_ghost_unk_3888; /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_ghost_unk_388C;
}

/* sel module, every frame: takes the ghosts the card operation of ghost_list_load loaded (record and stream
 * of each), then sorts the list by time. Returns 1 while the card is busy or when the list was taken, 0
 * when nothing is loading. */
/* @orig main_rel 0x000EB4BC */
s32 ghost_list_update(void) {
    MemcardListItem* item;
    MemcardGhostData* data;
    MemcardGhostRecord tmp;
    u8* stream;
    u8* tmp_data;
    s32 num;
    s32 i;
    s32 j;

    if (memcard_get_busy()) {
        return 1;
    }
    if (s_list_state == 0) {
        return 0;
    }
    if (memcard_is_done() == 0) {
        OSReport("result_code: %d\n", memcard_get_last_result());
        s_list_state = 0;
        return 1;
    }
    item = &g_memcard_lists[0][0];
    for (i = 0; i < GHOST_LIST_NUM; i++, item++) {
        if (item->length != 0 && (data = item->data) != NULL) {
            mem_copy_fast(&s_ghost_list[i], &data->record, sizeof(s_ghost_list[i]));
            if (s_ghost_list_data[i] != NULL) {
                alloc_free(g_main_heap, s_ghost_list_data[i], "ghost.c", 1660);
            }
            stream = alloc_calloc(g_main_heap, GHOST_STREAM_SIZE, "ghost.c", 1662);
            mem_copy_fast(stream, data->stream, GHOST_STREAM_SIZE);
            alloc_free(g_main_heap, item->data, "ghost.c", 1666);
            item->data = NULL;
            s_ghost_list_data[i] = alloc_calloc(g_main_heap, GHOST_STREAM_SIZE, "ghost.c", 1669);
            mem_copy_fast(s_ghost_list_data[i], stream, GHOST_STREAM_SIZE);
            alloc_free(g_main_heap, stream, "ghost.c", 1673);
        } else {
            mem_set_fast(&s_ghost_list[i], 0, sizeof(s_ghost_list[i]));
            s_ghost_list_data[i] = NULL;
        }
    }

    num = 0;
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (s_ghost_list_data[i] != NULL) {
            num++;
        }
    }
    /* fastest first */
    for (i = 0; i < num - 1; i++) {
        for (j = i; j < num; j++) {
            if ((s32)GHOST_TIME_MS(s_ghost_list[i].time_min, s_ghost_list[i].time_sec, s_ghost_list[i].time_msec) >
                (s32)GHOST_TIME_MS(s_ghost_list[j].time_min, s_ghost_list[j].time_sec, s_ghost_list[j].time_msec)) {
                tmp = s_ghost_list[i];
                tmp_data = s_ghost_list_data[i];
                s_ghost_list[i] = s_ghost_list[j];
                s_ghost_list_data[i] = s_ghost_list_data[j];
                s_ghost_list[j] = tmp;
                s_ghost_list_data[j] = tmp_data;
            }
        }
    }
    s_list_state = 0;
    return 1;
}

/* sel module: ghosts of the current course in the list (and the staff ghost if the course has one). */
/* @orig main_rel 0x000EB85C */
s32 ghost_list_count(void) {
    s32 num;
    s32 i;

    if (memcard_get_busy()) {
        return 0;
    }
    if (s_ghost_list_loaded == 0) {
        return 0;
    }
    num = ghost_staff_is_bought(g_race_setup.course) != 0;
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (g_race_setup.course == s_ghost_list[i].course) {
            num++;
        }
    }
    return num;
}

/* The list entry (index + 1, the selection flag of it) shown in row `row` of the course's ghosts, or
 * GHOST_LIST_NUM when there is none (with a staff ghost row 0 is the staff ghost). */
static inline u32 ghost_list_find_row(u32 row, u8 has_staff) {
    u32 n;
    u32 i;
    u32 index;

    n = 0;
    index = 0;
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (g_race_setup.course == s_ghost_list[i].course) {
            if (has_staff) {
                if (n == row - 1) {
                    index++;
                    break;
                }
            } else if (n == row) {
                index++;
                break;
            }
            n++;
        }
        index++;
    }
    return index;
}

/* sel module (course menu draw): the ghost list window. Left / right (another course) and B reset the
 * cursor, X chooses or takes back the ghost under the cursor (at most GHOST_SEL_CARD_MAX card ghosts stay
 * chosen), up / down move it. */
/* @orig main_rel 0x000EB8F4 */
void ghost_list_draw(void) {
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};
    PadButtons* pad;
    u8 has_staff;
    u32 num;
    u32 height;
    u32 index;
    u32 picked;
    u32 i;
    u32 row;
    u32 drawn;
    u32 y;
    s16 cup;
    s16 cup_course;
    u32 time;
    f32 t;
    FontSprite spr;
    FontSprite bar;
    FontSprite rec;
    GXColor color;
    char name[0x20];
    MemcardGhostRecord* entry;

    if (memcard_get_busy()) {
        return;
    }
    if (s_ghost_list_loaded == 0) {
        return;
    }
    if (memcard_has_card(0) == 0 && memcard_has_card(1) == 0) {
        ghost_list_take_selection();
        return;
    }
    if (g_race_setup.course != s_list_course) {
        s_list_course = g_race_setup.course;
        s_list_cursor = 0;
        ghost_sel_clear();
        s_list_scroll = 0;
    }
    pad = &g_pad_buttons[0];
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT) || (pad->repeat & PAD_BUTTON_RIGHT) ||
        (pad->stick_repeat & PAD_STICK_RIGHT) || (pad->pressed & PAD_BUTTON_B)) {
        s_list_cursor = 0;
        ghost_sel_clear();
        s_list_scroll = 0;
    }
    if (ghost_staff_is_bought(g_race_setup.course) != 0) {
        has_staff = 1;
        num = 1;
    } else {
        has_staff = 0;
        num = 0;
    }
    if (s_ghost_list_loaded != 0) {
        for (i = 0; i < GHOST_LIST_NUM; i++) {
            if (g_race_setup.course == s_ghost_list[i].course) {
                num++;
            }
        }
    }
    if (num == 0) {
        return;
    }

    /* the window opens */
    if (s_list_wait-- > 0) {
        t = (f32)(GHOST_LIST_OPEN_FRAMES - s_list_wait) / 20.0f;
        if (num < GHOST_LIST_ROWS) {
            height = num * 244 / GHOST_LIST_ROWS;
            font_draw_panel(&white, 525.0f, (f32)(210 - (244 - height) / 2), 201.0f * t, t * (f32)(height + 10),
                            0.0208f);
        } else {
            font_draw_panel(&white, 525.0f, 210.0f, 201.0f * t, 254.0f * t, 0.0208f);
        }
        return;
    }

    font_draw_text_window(&white, s_select_ghost_text[g_language], 519.0f, 70.0f, 0.021f, 12.0f, 0.5f);
    if (num < GHOST_LIST_ROWS) {
        height = num * 244 / GHOST_LIST_ROWS;
        font_draw_panel(&white, 520.0f, (f32)(210 - (244 - height) / 2), 211.0f, (f32)(height + 10), 0.0208f);
        memcard_draw_scroll_bar(613, 88, 0.0207f, 16.0f, (f32)height, 0.0f, 1.0f);
    } else {
        font_draw_panel(&white, 520.0f, 210.0f, 211.0f, 254.0f, 0.0208f);
        memcard_draw_scroll_bar(613, 88, 0.0207f, 16.0f, 244.0f, (f32)s_list_scroll / (f32)num, 7.0f / (f32)num);
    }

    /* X: choose / take back */
    if (g_pad_buttons[0].pressed & PAD_BUTTON_X) {
        if (s_list_cursor == 0 && has_staff) {
            index = 0;
        } else {
            index = ghost_list_find_row(s_list_cursor, has_staff);
        }
        if (ghost_sel_test((s32)index) == 0) {
            sound_se_play(GHOST_SE_SELECT);
        } else {
            sound_se_play(GHOST_SE_DESELECT);
        }
        if (ghost_sel_test((s32)index) == 0) {
            /* about to choose one more: keep only the first GHOST_SEL_CARD_MAX chosen */
            picked = 0;
            for (i = 0; i < GHOST_LIST_NUM; i++) {
                if (picked >= GHOST_SEL_CARD_MAX) {
                    ghost_sel_unset((s32)i);
                }
                if (ghost_sel_test((s32)i) != 0) {
                    picked++;
                }
            }
        }
        ghost_sel_toggle((s32)index);
    }
    if ((pad->repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_STICK_UP)) {
        sound_se_play(GHOST_SE_CURSOR);
        s_list_cursor = (u8)((s_list_cursor + (num - 1)) % num);
    } else if ((pad->repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_STICK_DOWN)) {
        sound_se_play(GHOST_SE_CURSOR);
        s_list_cursor = (u8)((s_list_cursor + (num + 1)) % num);
    }
    if (s_list_cursor < s_list_scroll) {
        s_list_scroll = s_list_cursor;
    }
    if (s_list_cursor - s_list_scroll > GHOST_LIST_ROWS - 1) {
        s_list_scroll = s_list_cursor - (GHOST_LIST_ROWS - 1);
    }
    if (s_list_scroll < 0) {
        s_list_scroll = 0;
    }
    if ((u32)s_list_scroll > num - GHOST_LIST_ROWS) {
        s_list_scroll = (s32)(num - GHOST_LIST_ROWS);
    }

    /* the arrows above and below the list */
    if (num > GHOST_LIST_ROWS) {
        if (s_list_scroll > 0) {
            spr = g_font_sprite_default;
            spr.id = 0x9A00;
            spr.x = 524.0f;
            spr.y = 84.0f;
            spr.flags = 10;
            spr.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            spr.rot_z = 0x4000;
            spr.scale_x = spr.scale_x * (0.4f + 0.2f * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
            spr.scale_y = spr.scale_y * (0.4f + 0.2f * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
            spr.alpha = 1.0 - 0.5 * fabs(mathutil_sin((s16)(g_frame_counter << 9)));
            sprite_put(&spr);
        }
        if ((u32)s_list_scroll < num - GHOST_LIST_ROWS) {
            spr = g_font_sprite_default;
            spr.id = 0x9A00;
            spr.x = 524.0f;
            spr.y = 336.0f;
            spr.flags = 10;
            spr.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            spr.rot_z = -0x4000;
            spr.scale_x = spr.scale_x * (0.4f + 0.2f * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
            spr.scale_y = spr.scale_y * (0.4f + 0.2f * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
            spr.alpha = 1.0 - 0.5 * fabs(mathutil_sin((s16)(g_frame_counter << 9)));
            sprite_put(&spr);
        }
    }

    /* the cursor bar */
    bar = g_font_sprite_default;
    bar.id = 0x12;
    bar.scale_x = 23.7f;
    bar.scale_y = 4.26f;
    bar.x = 419.0f;
    bar.y = (f32)((s32)(s_list_cursor - s_list_scroll) * 35 + 88);
    bar.alpha = 0.7f;
    color = (GXColor){0xFF, 0xFF, 0x00, 0xFF};
    bar.z = 0.0209f;
    color.b = (u8)(s32)(127.0 + 128.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
    bar.color = color;
    sprite_put(&bar);

    font_print_reset();
    font_print_clear_shadow();
    font_print_set_scale(0.56f, 0.56f);
    font_print_set_gap(-2.0f, 0.0f);
    font_print_set_z(0.0201f);
    if (g_language != GHOST_LANG_JAPANESE) {
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_gap(0.0f, 0.0f);
    }
    if (num != 0) {
        drawn = 0;
        y = 0;
        for (row = (u32)s_list_scroll; row < GHOST_LIST_NUM; row++) {
            if (drawn > GHOST_LIST_ROWS - 1) {
                continue;
            }
            if (row == 0 && has_staff) {
                /* the staff ghost */
                sel_cup_find_course(g_race_setup.course, &cup, &cup_course);
                if (g_language != GHOST_LANG_JAPANESE) {
                    font_print_set_gap(0.0f, 0.0f);
                }
                if (ghost_sel_test(0) != 0) {
                    font_print_set_color((GXColor){0xFF, 0xFF, 0x00, 0x00});
                } else {
                    font_print_set_color((GXColor){0xC0, 0xC0, 0xC0, 0x00});
                }
                font_print_set_pos(425.0f, (f32)(y + 92));
                font_printf(s_staff_ghost_text[g_language]);
                font_print_set_pos(496.0f, (f32)(y + 105));
                font_print_set_gap(-2.0f, 0.0f);
                time = s_staff_ghost_times[cup - 1][cup_course];
                font_printf("%02d:%02d:%03d", (time >> 20) & 0xFF, (time >> 12) & 0xFF, time & 0xFFF);
                if (ghost_staff_is_beaten(g_race_setup.course) != 0) {
                    /* the staff ghost was beaten: a blinking mark */
                    rec = g_font_sprite_default;
                    rec.id = 0xA107;
                    rec.x = 527.0f;
                    rec.y = (f32)(y + 99);
                    rec.u0 = 0.5f;
                    rec.u1 = 0.75f;
                    rec.flags = 10;
                    rec.scale_x =
                        0.9f * (0.25 * GHOST_CLAMP(fabs(mathutil_sin((s16)(g_frame_counter << 9))), 0.1, 1.0));
                    rec.scale_y = 0.9f;
                    color = (GXColor){0x00, 0x00, 0x00, 0xFF};
                    color.r = (u8)(s32)(64.0 + 191.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
                    color.g = (u8)(s32)(64.0 + 191.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
                    rec.z = 0.02f;
                    color.b = (u8)(s32)(64.0 + 191.0 * fabs(mathutil_sin((s16)(g_frame_counter << 9))));
                    rec.color = color;
                    sprite_put(&rec);
                }
                drawn++;
                y += 35;
                continue;
            }
            if (g_language != GHOST_LANG_JAPANESE) {
                font_print_set_gap(0.0f, 0.0f);
            }
            index = ghost_list_find_row(row, has_staff);
            if (index >= GHOST_LIST_NUM) {
                continue;
            }
            if (ghost_sel_test((s32)index) != 0) {
                font_print_set_color((GXColor){0xFF, 0xFF, 0x00, 0x00});
            } else {
                font_print_set_color((GXColor){0xC0, 0xC0, 0xC0, 0x00});
            }
            entry = &s_ghost_list[index - 1];
            if (entry->is_valid == 0) {
                continue;
            }
            font_print_set_pos(425.0f, (f32)(y + 92));
            if (entry->machine >= GHOST_MACHINE_CUSTOM_FIRST && entry->machine < GHOST_MACHINE_CUSTOM_END) {
                font_printf("%s", s_original_machine_text[g_language]);
            } else {
                font_printf("%s", car_get_display_name(entry->machine, (s16)g_language, name));
            }
            font_print_set_gap(-2.0f, 0.0f);
            font_print_set_pos(496.0f, (f32)(y + 105));
            font_printf("%02d:%02d:%03d", entry->time_min, entry->time_sec, entry->time_msec);
            drawn++;
            y += 35;
        }
    }
    font_print_reset();
    font_print_clear_shadow();
}

/* sel module: non-zero while the card list is loaded (until ghost_list_take_selection). */
/* @orig main_rel 0x000EC900 */
s32 ghost_list_is_loaded(void) { return s_ghost_list_loaded; }

/* sel module (course menu end): the chosen ghosts become the ghosts of the race: the card ghosts go to
 * ARAM (ghost_aram_read_cards brings them back at the race start), the staff ghost takes the last slot; the list is
 * freed. */
/* @orig main_rel 0x000EC910 */
void ghost_list_take_selection(void) {
    char dbg[0x100];
    MemcardGhostData* data;
    MemcardGhostRecord* entry;
    u8 n;
    s32 i;

    if (s_ghost_list_loaded == 0) {
        return;
    }
    s_ghost_count = 0;
    s_ghost_list_loaded = 0;
    s_staff_ghost_course = 0xFF;
    if (ghost_staff_is_bought(g_race_setup.course) != 0 && ghost_sel_test(0) != 0) {
        s_staff_ghost_course = (u8)g_race_setup.course;
        sprintf(dbg, "./staff_ghost/ghost%d.dat", s_staff_ghost_course);
    }
    for (i = 0; i < GHOST_NUM; i++) {
        if (s_ghost_time[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_time[i], "ghost.c", 2138);
            s_ghost_time[i] = NULL;
        }
        if (s_ghost_x[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_x[i], "ghost.c", 2139);
            s_ghost_x[i] = NULL;
        }
        if (s_ghost_y[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_y[i], "ghost.c", 2140);
            s_ghost_y[i] = NULL;
        }
        if (s_ghost_z[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_z[i], "ghost.c", 2141);
            s_ghost_z[i] = NULL;
        }
        if (s_ghost_rot_x[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_x[i], "ghost.c", 2142);
            s_ghost_rot_x[i] = NULL;
        }
        if (s_ghost_rot_y[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_y[i], "ghost.c", 2143);
            s_ghost_rot_y[i] = NULL;
        }
        if (s_ghost_rot_z[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_z[i], "ghost.c", 2144);
            s_ghost_rot_z[i] = NULL;
        }
        if (s_ghost_lap[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_lap[i], "ghost.c", 2145);
            s_ghost_lap[i] = NULL;
        }
        if (s_ghost_lap_pos[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_lap_pos[i], "ghost.c", 2146);
            s_ghost_lap_pos[i] = NULL;
        }
        sprintf(dbg, "save_???[%d]\n", i);
    }
    s_ghost_count = 0;
    ghost_clear_machines();
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (ghost_sel_test(i + 1) == 0) {
            continue;
        }
        n = s_ghost_count;
        entry = &s_ghost_list[i];
        s_ghost_parts[n][0] = entry->body;
        s_ghost_parts[n][1] = entry->cockpit;
        s_ghost_machine[n] = entry->machine;
        s_ghost_custom[n] = entry->custom;
        s_ghost_parts[n][2] = entry->booster;
        data = alloc_calloc(g_main_heap, GHOST_ARAM_SLOT_SIZE, "ghost.c", 2175);
        mem_set_fast(data, 0, sizeof(MemcardGhostData));
        data->record = *entry;
        /* port: the original copies record.frame_num frames unchecked (main_rel 0xECCF0-0xECCFC), and the race start
         * reads that count back from this ARAM slot (ghost_aram_read_cards, ghost_load_cards, ghost_replay_prepare): a
         * card file whose record says more than the stream holds (GHOST_STREAM_FRAMES; P-1000: a ghost of a GameCube or
         * Dolphin read in the wrong byte order, 600 -> 22530) would read and write past this block and
         * s_ghost_list_data[i]; fewer than GHOST_MIN_FRAMES would make the spline tables of ghost_replay_prepare
         * (spline_make_table: d[2], x[2] and its loop to n - 2) and ghost_load_cards (a loop to frame_num - 1) read and
         * write past their blocks. Bounded here, so every later reader gets the bounded count. Every ghost the game
         * records is unchanged: at least 3 frames (the start, a race frame, the finish), at most 999
         * (ghost_rec_pack_step). */
        if (data->record.frame_num > GHOST_STREAM_FRAMES) {
            data->record.frame_num = GHOST_STREAM_FRAMES;
        } else if (data->record.frame_num < GHOST_MIN_FRAMES) {
            data->record.frame_num = GHOST_MIN_FRAMES;
        }
        mem_copy_fast(data->stream, s_ghost_list_data[i], data->record.frame_num * sizeof(GhostFrame));
        ghost_aram_write(GHOST_ARAM_BASE + s_ghost_count * GHOST_ARAM_SLOT_SIZE, data, GHOST_ARAM_SLOT_SIZE);
        alloc_free(g_main_heap, data, "ghost.c", 2197);
        s_ghost_count++;
    }
    s_ghost_card_count = s_ghost_count;
    if (ghost_staff_is_bought(g_race_setup.course) != 0 && ghost_sel_test(0) != 0) {
        s_ghost_count++;
    }
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (s_ghost_list_data[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_list_data[i], "ghost.c", 2224);
            sprintf(dbg, "ghost_data[%d]\n", i);
            s_ghost_list_data[i] = NULL;
        }
    }
    ghost_sel_clear();
}

/* GHOST_STATE_IDLE: nothing to do. */
/* @orig main_rel 0x000ECDFC */
static void ghost_calc_idle(void) {}

/* Disp function of GHOST_STATE_IDLE: nothing to draw. */
/* @orig main_rel 0x000ECE00 */
static void ghost_disp_idle(void) {}

/* GHOST_STATE_REC_START (race start): resets the result and the lap tracking and starts the recording (a
 * replay of a race only replays the ghosts), then gives every ghost its burners. */
/* @orig main_rel 0x000ECE04 */
static void ghost_rec_start(void) {
    u32 i;

    s_ghost_goal_done = 0;
    s_ghost_result = 0;
    s_staff_ghost_result = 0;
    s_rec_course = car_get_course(0);
    s_rec_lap = 0;
    s_rec_lap_pos_prev = 0.0f;
    s_rec_lap_pos = 0.0f;
    s_rec_lap_prev = 0;
    s_rec_lap_max = 0;
    s_lap_gap_timer = 0;
    if (replay_is_playing() == 0) {
        s_rec_count = 0;
        s_rec_ptr = s_rec_frames;
        s_rec_keep_ptr = s_rec_keep;
        s_rec_done = 0;
        s_rec_frame = 0;
        s_rec_force = 0;
        ghost_rec_frame();
        s_rec_key_count = 0;
        s_ghost_next_state = GHOST_STATE_RECORD;
        s_rec_spin_frames = 0;
    } else {
        s_ghost_next_state = GHOST_STATE_PLAY;
    }
    for (i = 0; i < s_ghost_count; i++) {
        if (s_ghost_custom[i] == 0) {
            burner_set_fade(0.3f);
            burner_create_car(&s_ghost_cars[i], &s_ghost_models[i]->fmi);
            burner_set_fade(0.0f);
        } else {
            burner_set_fade(0.3f);
            /* the booster part's burners */
            burner_create_car(&s_ghost_cars[i], &s_ghost_custom_disps[i]->records[2].fmi);
            burner_set_fade(0.0f);
        }
    }
}

/* GHOST_STATE_REC_START disp: the story ghost. */
/* @orig main_rel 0x000ECF68 */
static void ghost_disp_rec_start(void) { ghost_story_draw(); }

/* One replay step of ghost `i`: matrix, position and time gap of its frame, the next frame (while the race
 * runs), then matrix and position of the new frame. */
static inline void ghost_play_step(u32 i) {
    ghost_get_frame_mtx((s32)i, s_ghost_mtx_cur[i]);
    ghost_get_frame_pos((s32)i, &s_ghost_pos_cur[i]);
    ghost_get_frame_gap((s32)i, &s_ghost_gap[i]);
    if (game_is_race_over_dup() == 0) {
        if ((f32)s_ghost_frame[i] < s_ghost_time[i][s_ghost_frame_num[i] - 1]) {
            s_ghost_frame[i]++;
        }
    }
    ghost_get_frame_mtx((s32)i, s_ghost_mtx_next[i]);
    ghost_get_frame_pos((s32)i, &s_ghost_pos_next[i]);
}

/* GHOST_STATE_RECORD: records the frame of machine 0 (and decides whether it is a key frame: crashes, spins,
 * fast hits, the frames before a jump), then replays the ghosts and measures the time gap at each new
 * lap. */
/* @orig main_rel 0x000ECF88 */
static void ghost_rec_frame(void) {
    Mtx mtx;
    s16 rot_z;
    s16 rot_y;
    s16 rot_x;
    u32 px;
    u32 py;
    u32 pz;
    Car* car;
    CarCourse* course;
    f32 lap_pos;
    u32 size;
    u32 frame;
    s32 k;
    u32 i;
    s32 gap;

    size = (s_rec_count / 40 + s_rec_key_count) * sizeof(GhostFrame) + sizeof(MemcardGhostRecord);
    if (s_rec_count >= GHOST_REC_FRAMES_MAX || size > GHOST_STREAM_SIZE) {
        s_rec_overflow = 1;
        return;
    }
    s_rec_fill = 1.0f - (f32)size / 16000.0f;
    (void)s_rec_fill; /* port: never read by the game; silences -Wunused-but-set-global */
    car = car_get(0);
    s_rec_long_air_frames = (car->flags & CAR_FLAG_AIRBORNE_LONG) ? s_rec_long_air_frames + 1 : 0;
    if (car->flags & CAR_FLAG_SPIN_ATTACK) {
        s_rec_spin_frames++;
    } else if (s_rec_spin_frames != 0) {
        s_rec_spin_frames = 0;
    }
    if (ghost_rec_is_spin_key()) {
        *s_rec_keep_ptr = 1;
    } else if ((car->flags & CAR_FLAG_AIRBORNE_LONG) && s_rec_long_air_frames < 3) {
        for (k = (s32)s_rec_frame - 14; (u32)k < s_rec_frame - 10; k++) {
            if (k > 0) {
                s_rec_keep[k] = 1;
            }
        }
        s_rec_force = 1;
        *s_rec_keep_ptr = 1;
    } else if (((car->flags & CAR_FLAG_WALL_HIT) || (car->flags & CAR_FLAG_LANDED)) &&
               216.0 * (mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass) >
                   500.0) {
        s_rec_force = 1;
        *s_rec_keep_ptr = 1;
    } else if (car->respawn_timer == 60) {
        s_rec_force = 1;
        *s_rec_keep_ptr = 1;
    } else if (s_rec_force != 0) {
        s_rec_force = 0;
        *s_rec_keep_ptr = 1;
    } else {
        *s_rec_keep_ptr = 0;
    }
    if (*s_rec_keep_ptr != 0) {
        s_rec_key_count++;
    }

    car_get_transform(0, mtx);
    mathutil_mtxA_from_mtx(mtx);
    mathutil_mtxA_to_euler_zyx(&rot_z, &rot_y, &rot_x);
    s_rec_ptr->rot_x = (u8)(rot_x >> 8);
    s_rec_ptr->rot_y = rot_y;
    s_rec_ptr->rot_z = (u8)(rot_z >> 8);
    s_rec_ptr->frames = (u8)(s_rec_frame - s_rec_prev_frame);
    px = ghost_pack_f32(&mtx[0][3]);
    py = ghost_pack_f32(&mtx[1][3]);
    pz = ghost_pack_f32(&mtx[2][3]);
    ghost_pack_bits(s_rec_ptr->pos, &px, &py, &pz);
    course = s_rec_course;
    lap_pos = course->lap_distance / course->lap_length;
    s_rec_lap_pos = lap_pos;
    if (0.8 < lap_pos && s_rec_lap_pos_prev < 0.2) {
        s_rec_lap--;
    } else if (0.8 < s_rec_lap_pos_prev && lap_pos < 0.2) {
        s_rec_lap++;
    }
    s_rec_lap_pos_prev = lap_pos;
    s_rec_ptr->lap = (u8)s_rec_lap;
    s_rec_ptr->lap_pos = (u16)(s32)(65535.0f * s_rec_lap_pos);
    frame = s_rec_frame;
    s_rec_ptr++;
    s_rec_keep_ptr++;
    s_rec_count++;
    s_rec_prev_frame = frame;
    s_rec_frame = frame + 1;

    if (s_ghost_state != GHOST_STATE_RECORD) {
        return;
    }
    for (i = 0; i < s_ghost_count; i++) {
        ghost_play_step(i);
        if (s_ghost_visible != 0) {
            ghost_pose_car(&s_ghost_cars[i], (s32)i, &s_ghost_pos_next[i], &s_ghost_pos_cur[i], s_ghost_mtx_next[i]);
        } else {
            mem_set_fast(&s_ghost_cars[i], 0, sizeof(s_ghost_cars[i]));
        }
    }
    if (car->flags & CAR_FLAG_NEW_LAP) {
        if (s_rec_lap_prev != s_rec_lap && s_rec_lap > s_rec_lap_max && s_rec_lap_max < 3) {
            s_rec_lap_max++;
            s_lap_gap_timer = 120;
            gap = -0x0FFFFFFF; /* 0xF0000001 */
            s_lap_gap = gap;
            for (i = 0; i < s_ghost_count; i++) {
                if (gap < s_ghost_gap[i]) {
                    gap = s_ghost_gap[i];
                }
            }
            s_lap_gap = gap;
            if (s_ghost_goal_ms != 0) {
                s_lap_gap = gap + s_ghost_goal_ms;
            }
        }
    }
    s_rec_lap_prev = s_rec_lap;
}

/* Opacity of a ghost seen from `eye` (fades in from 15 to 32.5 squared units away, at most 0.5). */
#define GHOST_EYE_ALPHA(d2) GHOST_CLAMP(2.0f * (GHOST_CLAMP((d2) - 15.0f, 0.0f, 50.0f) / 35.0f), 0.0f, 0.5f)

/* Squared distance of `pos` from the eye of the current view. */
static inline f32 ghost_eye_dist2(const Vec* pos) {
    Vec eye;
    f32 dx;
    f32 dy;
    f32 dz;

    camera_get_eye(camera_get_current_view(), &eye);
    dx = eye.x - pos->x;
    dy = eye.y - pos->y;
    dz = eye.z - pos->z;
    return ppc_len2(dx, dy, dz);
}

/* Loads matrix A for the depth pass of a ghost: its frame `mtx` at `pos`, pushed 0.05 away from the eye
 * and scaled up to match. */
static inline void ghost_load_depth_mtx(const Vec* pos, Mtx mtx) {
    Vec eye;
    Vec dir;
    f32 dist;

    camera_get_eye(camera_get_current_view(), &eye);
    dir.x = pos->x - eye.x;
    dir.y = pos->y - eye.y;
    dir.z = pos->z - eye.z;
    dist = mathutil_sqrt(ppc_len2(dir.x, dir.y, dir.z));
    mathutil_vec_normalize_len(&dir);
    dir.x = pos->x + dir.x * 0.05f;
    dir.y = pos->y + dir.y * 0.05f;
    dir.z = pos->z + dir.z * 0.05f;
    objput_set_z_mode(1, GX_LEQUAL, 1);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&dir);
    mathutil_mtxA_mult_right(mtx);
    mathutil_mtxA_scale_s((0.05f + dist) / dist);
    gxutil_load_mtxa();
}

/* The colour of ghost `i`: the player's own ghost bluish, the others yellowish. */
static inline void ghost_set_color(u32 i) {
    if (s_player_ghost_added != 0 && i == (u32)(s_ghost_count - 1)) {
        objput_set_color_mul(0.7f, 0.7f, 1.0f, 1.0f);
    } else {
        objput_set_color_mul(1.0f, 1.0f, 0.7f, 1.0f);
    }
}

/* Prints a time gap (milliseconds) as +m'ss"mmm in the race font. */
static inline void ghost_print_gap(s32 gap) {
    char sign;

    if (gap > 0) {
        sign = GHOST_CHAR_PLUS;
    } else if (gap == 0) {
        sign = ' ';
    } else {
        sign = GHOST_CHAR_MINUS;
    }
    font_printf("%c%02d<%02d=%03d", sign, GHOST_ABS(gap) / 60000, GHOST_ABS(gap) % 60000 / 1000, GHOST_ABS(gap) % 1000);
}

/* GHOST_STATE_RECORD disp: draws the ghosts (a depth pass, then the transparent machine), fills g_ghost_mtx
 * for the name plates (overlapping ghosts take turns), the story ghost, the time gap to the leading ghost
 * and the gap shown at a new lap. */
/* @orig main_rel 0x000ED540 */
static void ghost_draw_race(void) {
    Mtx mtx;
    Mtx start_mtx;
    Vec pos;
    Vec start_pos;
    SelMachineModel* model;
    s32 slot;
    s32 max_gap;
    s32 i;
    f32 last;
    f32 d2;
    f32 alpha;
    f32 sx;
    f32 sy;
    f32 y;
    f32 a;

    if (s_ghost_active == 0) {
        return;
    }
    if (fade_is_active()) {
        for (i = 0; i < s_ghost_count; i++) {
            burner_destroy_car(&s_ghost_cars[i]);
        }
        return;
    }
    if (s_ghost_count <= 1) {
        slot = 0;
    } else if (s_ghost_count <= 3) {
        slot = 1;
    } else {
        slot = 2;
    }
    max_gap = -0x7FFFFFFF; /* 0x80000001 */
    for (i = 0; i < s_ghost_count; i++) {
        mem_set_fast(g_ghost_mtx[i], 0, sizeof(g_ghost_mtx[i]));
        mathutil_mtx_copy(s_ghost_mtx_cur[i], mtx);
        pos = s_ghost_pos_cur[i];
        if (max_gap < s_ghost_gap[i]) {
            max_gap = s_ghost_gap[i];
        }
        if (s_story_ghost >= 0) {
            if (i == 0 && s_ghost_frame[0] <= 1) {
                /* before the start: the story ghost waits at the start */
                start_pos.x = 0.0f;
                start_pos.y = 0.34f;
                start_pos.z = 0.0f;
                mathutil_mtxA_from_identity();
                mathutil_mtxA_to_mtx(start_mtx);
                ghost_pose_car(&s_ghost_cars[1], 0, &start_pos, &start_pos, start_mtx);
                ghost_story_draw();
                burner_set_fade(0.3f);
                burner_create_car(&s_ghost_cars[1], &s_ghost_models[0]->fmi);
                burner_set_fade(0.0f);
            } else {
                burner_destroy_car(&s_ghost_cars[1]);
            }
        }
        if (s_ghost_frame[i] <= 1) {
            continue;
        }
        last = s_ghost_time[i][s_ghost_frame_num[i] - 1];
        if (last <= (f32)s_ghost_frame[i]) {
            continue;
        }
        if (last <= (f32)(s32)(s_ghost_frame[i] + 1) && s_ghost_goal_ms == 0) {
            s_ghost_goal_ms = 1;
        }
        objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        d2 = ghost_eye_dist2(&pos);
        if (GHOST_EYE_ALPHA(d2) < 0.05f) {
            continue;
        }

        ghost_port_interp_tag((u32)i, &pos, mtx); /* port: frame interpolation (docs/FRAMERATE.md) */
        /* depth pass */
        ghost_load_depth_mtx(&pos, mtx);
        objput_set_alpha(0.01f);
        ghost_set_color((u32)i);
        if (s_ghost_custom_disps[i] != NULL) {
            sel_machine_disp_draw_direct(s_ghost_custom_disps[i], s_ghost_models[i]->model_slot, 0.01f);
        } else if (s_ghost_models[i] != NULL) {
            objput_draw_model(s_ghost_models[i]->gmas[slot].part_models[0]);
            mathutil_mtxA_push();
            car_model_pose_parts_rest(s_ghost_models[i], s_ghost_models[i]);
            car_model_draw_parts_alpha(s_ghost_models[i], s_ghost_models[i], (s8)s_ghost_models[i]->model_slot, 0.01f);
            mathutil_mtx_stack_drop();
        }
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);

        /* the machine */
        d2 = ghost_eye_dist2(&pos);
        alpha = GHOST_EYE_ALPHA(d2);
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_translate(&pos);
        mathutil_mtxA_mult_right(mtx);
        mathutil_mtxA_to_mtx(g_ghost_mtx[i]);
        gxutil_load_mtxa();
        if (i > 0) {
            if (fabs(s_ghost_pos[i].x - s_ghost_pos[0].x) < 0.001f &&
                fabs(s_ghost_pos[i].y - s_ghost_pos[0].y) < 0.001f &&
                fabs(s_ghost_pos[i].z - s_ghost_pos[0].z) < 0.001f) {
                /* on top of the first ghost: the name plates take turns every second */
                if ((u32)g_frame_counter / 60 % 5 == (u32)i) {
                    mem_set_fast(g_ghost_mtx[0], 0, sizeof(g_ghost_mtx[0]));
                } else {
                    mem_set_fast(g_ghost_mtx[i], 0, sizeof(g_ghost_mtx[i]));
                }
            }
        }
        if (s_ghost_frame[i] < 60) {
            alpha *= (f32)s_ghost_frame[i] / 60.0f;
        }
        objput_set_alpha(alpha);
        avdisp_set_blend_factors(GX_BL_SRCALPHA, GX_BL_ONE);
        ghost_set_color((u32)i);
        if (s_ghost_models[i] != NULL) {
            mathutil_mtxA_to_mtx(mtx);
            model = s_ghost_models[i];
            if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
                if (model->custom == NULL) {
                    GXPortInterpObjectEnd(); /* port: (ghost_port_interp_tag) */
                    return;
                }
                sel_machine_disp_draw_direct(model->custom, (s16)slot, alpha);
            } else {
                if (model->machine >= GHOST_MACHINE_CUSTOM_FIRST) {
                    GAME_PANIC_AT("ghost.c", 2845, "type is invalid\n");
                }
                objput_draw_model(s_ghost_models[i]->gmas[slot].part_models[0]);
                mathutil_mtxA_push();
                car_model_pose_parts_rest(s_ghost_models[i], s_ghost_models[i]);
                car_model_draw_parts_opaque(s_ghost_models[i], s_ghost_models[i], (s8)s_ghost_models[i]->model_slot,
                                            alpha);
                mathutil_mtx_stack_drop();
            }
        }
        avdisp_reset_blend_factors();
        GXPortInterpObjectEnd(); /* port: (ghost_port_interp_tag) */
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);
    }

    /* the time gap to the leading ghost */
    if (s_ghost_visible != 0 && (g_game_mode == MD_GAME || g_game_mode == MD_STORY)) {
        if (s_ghost_goal_ms != 0) {
            s_ghost_time_gap = s_ghost_goal_ms + max_gap;
            if (game_is_race_over_dup() == 0) {
                s_ghost_goal_ms += 16;
            }
        } else {
            s_ghost_time_gap = max_gap;
        }
        if (s_ghost_count != 0) {
            font_print_reset();
            font_print_set_shadow();
            font_print_set_align(2);
            font_print_set_font(10);
            font_print_add_flags(FONT_PRINT_FLAG_KERN);
            if (s_ghost_goal_ms != 0) {
                if (s_ghost_time_gap > 0) {
                    font_print_set_color((GXColor){0xBF, 0x40, 0x40, 0x00});
                } else if (s_ghost_time_gap == 0) {
                    font_print_set_color((GXColor){0xBF, 0xBF, 0xBF, 0x00});
                } else {
                    font_print_set_color((GXColor){0x40, 0x40, 0xBF, 0x00});
                }
            } else if (s_ghost_time_gap > 0) {
                font_print_set_color((GXColor){0xFF, 0x80, 0x80, 0x00});
            } else if (s_ghost_time_gap == 0) {
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            } else {
                font_print_set_color((GXColor){0x80, 0x80, 0xFF, 0x00});
            }
            sy = camera_get_view_num() == 1 ? 1.0f : 0.8f;
            sx = camera_get_view_num() == 1 ? 1.0f : 0.8f;
            font_print_set_scale(0.5f * sx, 0.5f * sy);
            y = sprite_viewport_y(270.0f);
            font_print_set_pos(sprite_viewport_x(617.0f), y);
            ghost_print_gap(s_ghost_time_gap);
        }
    }

    /* the gap at a new lap (blinking) */
    if (s_ghost_count == 0 || s_lap_gap_timer == 0) {
        return;
    }
    if (s_lap_gap_timer % 20 > 7) {
        font_print_reset();
        font_print_set_shadow();
        font_print_set_align(9);
        if (s_lap_gap_timer > 165) {
            a = (f32)(180 - s_lap_gap_timer) / 15.0f;
        } else if (s_lap_gap_timer < 15) {
            a = (f32)s_lap_gap_timer / 15.0f;
        } else {
            a = 1.0f;
        }
        font_print_set_font(10);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        if (s_lap_gap > 0) {
            font_print_set_color((GXColor){0xFF, 0x80, 0x80, 0x00});
        } else if (s_lap_gap == 0) {
            font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        } else {
            font_print_set_color((GXColor){0x80, 0x80, 0xFF, 0x00});
        }
        sy = camera_get_view_num() == 1 ? 1.0f : 0.8f;
        sx = camera_get_view_num() == 1 ? 1.0f : 0.8f;
        font_print_set_scale(a * sx, sy);
        font_print_set_alpha(0.5f * a);
        y = sprite_viewport_y(240.0f);
        font_print_set_pos(sprite_viewport_x(320.0f), y);
        ghost_print_gap(s_lap_gap);
    }
    if (game_is_race_over_dup() == 0) {
        s_lap_gap_timer--;
    }
}

/* GHOST_STATE_PLAY: replays the ghosts (no recording). */
/* @orig main_rel 0x000EE3F4 */
static void ghost_play(void) {
    u32 i;

    for (i = 0; i < s_ghost_count; i++) {
        ghost_play_step(i);
        ghost_pose_car(&s_ghost_cars[i], (s32)i, &s_ghost_pos_next[i], &s_ghost_pos_cur[i], s_ghost_mtx_next[i]);
    }
}

/* Draws the replayed ghosts (GHOST_STATE_PLAY and the save menu states): a depth pass, then the transparent
 * machine. */
/* @orig main_rel 0x000EE530 */
static void ghost_draw(void) {
    Mtx mtx;
    Mtx draw_mtx;
    Vec pos;
    SelMachineModel* model;
    s32 slot;
    s32 max_gap;
    s8 model_slot;
    u32 i;
    f32 d2;
    f32 alpha;

    if (s_ghost_active == 0) {
        return;
    }
    if (s_ghost_count <= 1) {
        slot = 0;
    } else if (s_ghost_count <= 3) {
        slot = 1;
    } else {
        slot = 2;
    }
    max_gap = -0x7FFF;
    for (i = 0; i < s_ghost_count; i++) {
        mathutil_mtx_copy(s_ghost_mtx_cur[i], mtx);
        pos = s_ghost_pos_cur[i];
        if (max_gap < s_ghost_gap[i]) {
            max_gap = s_ghost_gap[i]; /* (not used) */
        }
        if (s_ghost_frame[i] <= 1) {
            continue;
        }
        if (s_ghost_time[i][s_ghost_frame_num[i] - 1] <= (f32)s_ghost_frame[i]) {
            continue;
        }
        objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);

        ghost_port_interp_tag((u32)i, &pos, mtx); /* port: frame interpolation (docs/FRAMERATE.md) */
        /* depth pass */
        ghost_load_depth_mtx(&pos, mtx);
        objput_set_alpha(0.01f);
        ghost_set_color(i);
        if (s_ghost_custom_disps[i] != NULL) {
            sel_machine_disp_draw_direct(s_ghost_custom_disps[i], s_ghost_models[i]->model_slot, 0.01f);
        } else if (s_ghost_models[i] != NULL) {
            objput_draw_model(s_ghost_models[i]->gmas[slot].part_models[0]);
            mathutil_mtxA_push();
            car_model_pose_parts_rest(s_ghost_models[i], s_ghost_models[i]);
            car_model_draw_parts_alpha(s_ghost_models[i], s_ghost_models[i], (s8)s_ghost_models[i]->model_slot, 0.01f);
            mathutil_mtx_stack_drop();
        }
        objput_set_color_mul(0.0f, 0.0f, 0.0f, 0.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);

        /* the machine */
        d2 = ghost_eye_dist2(&pos);
        alpha = GHOST_EYE_ALPHA(d2);
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_translate(&pos);
        mathutil_mtxA_mult_right(mtx);
        gxutil_load_mtxa();
        avdisp_set_blend_factors(GX_BL_SRCALPHA, GX_BL_ONE);
        ghost_set_color(i);
        if (s_ghost_models[i] != NULL) {
            model_slot = (s8)s_ghost_models[i]->model_slot;
            mathutil_mtxA_to_mtx(draw_mtx);
            model = s_ghost_models[i];
            if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
                if (model->custom == NULL) {
                    GXPortInterpObjectEnd(); /* port: (ghost_port_interp_tag) */
                    return;
                }
                sel_machine_disp_draw_direct(model->custom, model_slot, alpha);
            } else {
                if (model->machine >= GHOST_MACHINE_CUSTOM_FIRST) {
                    GAME_PANIC_AT("ghost.c", 3173, "type is invalid\n");
                }
                objput_draw_model(s_ghost_models[i]->gmas[model_slot].part_models[0]);
                mathutil_mtxA_push();
                car_model_pose_parts_rest(s_ghost_models[i], s_ghost_models[i]);
                car_model_draw_parts_opaque(s_ghost_models[i], s_ghost_models[i], (s8)s_ghost_models[i]->model_slot,
                                            alpha);
                mathutil_mtx_stack_drop();
            }
        }
        avdisp_reset_blend_factors();
        GXPortInterpObjectEnd(); /* port: (ghost_port_interp_tag) */
        objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
        objput_set_z_mode(1, GX_LEQUAL, 1);
    }
}

/* GHOST_STATE_GOAL: the race against the ghosts is decided (s_ghost_result, s_staff_ghost_result), the last
 * frame is recorded at the goal, the ghost models are freed. */
/* @orig main_rel 0x000EEB44 */
static void ghost_goal(void) {
    char dbg[0x100];
    Mtx mtx;
    s16 rot_z;
    s16 rot_y;
    s16 rot_x;
    u32 px;
    u32 py;
    u32 pz;
    f32 speed;
    u8 count;
    GamePlayerTimes* times;
    MemcardGhostData* data;
    Car* car;
    u32 ms;
    u32 frame;
    s32 k;
    u32 i;

    /* Nothing to do without ghosts or a recording; once the goal frame is in, go idle. */
    if (s_ghost_active == 0) {
        return;
    }
    if (s_rec_ptr == NULL) {
        return;
    }
    if (s_ghost_goal_done != 0) {
        s_ghost_next_state = GHOST_STATE_IDLE;
        return;
    }
    for (i = 0; i < GHOST_NUM; i++) {
        mem_set_fast(g_ghost_mtx[i], 0, sizeof(g_ghost_mtx[i]));
    }
    /* Story mode: 1 if the player beat the story ghost (s_ghost_data[0]), else 3; 0 if the race does not count. */
    if (g_game_mode == MD_STORY) {
        if (s_story_ghost >= 0 && s_rec_invalid == 0) {
            times = game_get_player_times(0, &speed, &count);
            data = s_ghost_data[0];
            ms = GHOST_TIME_MS(times->total.min, times->total.sec, times->total.msec);
            if (ms < (u32)GHOST_TIME_MS(data->record.time_min, data->record.time_sec, data->record.time_msec)) {
                s_ghost_result = 1;
            } else {
                s_ghost_result = 3;
            }
        } else if (s_rec_invalid != 0) {
            s_ghost_result = 0;
        } else if (s_ghost_count == 0) {
            s_ghost_result = 0;
        }
    } else if (s_ghost_count != 0 && s_rec_invalid == 0) {
        /* Other modes: 1 only if the player was faster than every ghost. */
        times = game_get_player_times(0, &speed, &count);
        ms = GHOST_TIME_MS(times->total.min, times->total.sec, times->total.msec);
        s_ghost_result = 1;
        for (i = 0; i < s_ghost_count; i++) {
            data = s_ghost_data[i];
            if (ms >= (u32)GHOST_TIME_MS(data->record.time_min, data->record.time_sec, data->record.time_msec)) {
                s_ghost_result = 3;
            }
        }
    } else if (s_rec_invalid != 0) {
        s_ghost_result = 0;
    } else if (s_ghost_count == 0) {
        s_ghost_result = 0;
    }
    /* The staff ghost: 1 if the player was faster, else 3; 0 without a staff ghost. */
    if (s_staff_ghost_course != 0xFF) {
        times = game_get_player_times(0, &speed, &count);
        ms = GHOST_TIME_MS(times->total.min, times->total.sec, times->total.msec);
        if (s_player_ghost_added != 0) {
            /* The staff ghost is the last ghost loaded; the player's ghost of this session comes after it. */
            data = s_ghost_data[s_ghost_count - 2];
        } else {
            data = s_ghost_data[s_ghost_count - 1];
        }
        if ((u32)GHOST_TIME_MS(data->record.time_min, data->record.time_sec, data->record.time_msec) > ms) {
            s_staff_ghost_result = 1;
        } else {
            s_staff_ghost_result = 3;
        }
    } else {
        s_staff_ghost_result = 0;
    }

    /* the frame at the goal (and the three before it) are key frames */
    /* The goal frame is in; take the pose of machine 0. */
    s_ghost_goal_done = 1;
    car_get_transform(0, mtx);
    for (k = (s32)s_rec_frame - 3; (u32)k < s_rec_frame; k++) {
        if (k > 0 && k < GHOST_REC_FRAMES_MAX) {
            s_rec_keep[k] = 1;
        }
    }
    /* Store the goal pose as Euler angles and packed position. */
    mathutil_mtxA_from_mtx(mtx);
    mathutil_mtxA_to_euler_zyx(&rot_z, &rot_y, &rot_x);
    s_rec_ptr->rot_x = (u8)(rot_x >> 8);
    s_rec_ptr->rot_y = rot_y;
    s_rec_ptr->rot_z = (u8)(rot_z >> 8);
    s_rec_ptr->frames = (u8)(s_rec_frame - s_rec_prev_frame);
    px = ghost_pack_f32(&mtx[0][3]);
    py = ghost_pack_f32(&mtx[1][3]);
    pz = ghost_pack_f32(&mtx[2][3]);
    ghost_pack_bits(s_rec_ptr->pos, &px, &py, &pz);
    s_rec_ptr->lap = game_get_laps();
    s_rec_ptr->lap_pos = 0;
    *s_rec_keep_ptr = 1;
    /* Advance the recording; it reached the goal, and the player's machine is kept for the new ghost. */
    frame = s_rec_frame;
    s_rec_ptr++;
    s_rec_keep_ptr++;
    s_rec_count++;
    s_rec_prev_frame = frame;
    s_rec_frame = frame + 1;
    s_rec_done = 1;
    s_ghost_machine_id = 0;
    car = car_get(0);
    if (car != NULL) {
        s_ghost_machine_id = car->machine;
    }

    /* Free the ghost machine models and custom part displays. */
    for (i = 0; i < GHOST_NUM; i++) {
        if (s_ghost_models[i] != NULL) {
            if (s_ghost_models[i]->archive != -1) {
                ArchiveFreeARC(s_ghost_models[i]->archive);
                s_ghost_models[i]->archive = -1;
            }
            car_model_unload(s_ghost_models[i]);
            alloc_free(g_main_heap, s_ghost_models[i], "ghost.c", 3465);
            sprintf(dbg, "carobj[%d]\n", (s32)i);
            s_ghost_models[i] = NULL;
        }
        if (s_ghost_custom_disps[i] != NULL) {
            sel_machine_disp_unload(s_ghost_custom_disps[i]);
            alloc_free(g_main_heap, s_ghost_custom_disps[i], "ghost.c", 3475);
            sprintf(dbg, "pcarobj[%d]\n", (s32)i);
            s_ghost_custom_disps[i] = NULL;
        }
    }
    /* Destroy the burners of the ghost racers. */
    for (i = 0; i < s_ghost_count; i++) {
        burner_destroy_car(&s_ghost_cars[i]);
    }
    s_ghost_next_state = GHOST_STATE_IDLE;
}

/* GHOST_STATE_GOAL disp: nothing. */
/* @orig main_rel 0x000EF0A0 */
static void ghost_disp_goal(void) {}

/* GHOST_STATE_SAVE_CHECK calc: nothing. */
/* @orig main_rel 0x000EF0A4 */
static void ghost_calc_save_check(void) {}

/* GHOST_STATE_SAVE_CHECK: replays and draws the ghosts, packs the recording; a recording too long for a
 * ghost goes to state 9, else the card browser is prepared (GHOST_STATE_BROWSER_OPEN). */
/* @orig main_rel 0x000EF0A8 */
static void ghost_save_check(void) {
    u32 step;
    u32 i;

    for (i = 0; i < s_ghost_count; i++) {
        ghost_play_step(i);
        ghost_pose_car(&s_ghost_cars[i], (s32)i, &s_ghost_pos_next[i], &s_ghost_pos_cur[i], s_ghost_mtx_next[i]);
    }
    ghost_draw();
    step = ghost_rec_pack_step();
    if (step > GHOST_PACK_STEP_MAX) {
        s_rec_overflow = 1;
    } else {
        ghost_rec_pack(step);
    }
    s_save_no_card = 0;
    if (s_rec_overflow != 0) {
        s_ghost_state = 9;
        return;
    }
    mem_set_fast(&s_ghost_browser, 0, sizeof(s_ghost_browser));
    ghost_list_reset(0);
    ghost_list_reset(1);
    s_ghost_browser.chan = 0;
    s_ghost_state = GHOST_STATE_BROWSER_OPEN;
    if (g_game_mode != MD_GAME) {
        bitmap_heap_create(2);
        bitmap_pool_open(2, 0);
    }
}

/* GHOST_STATE_BROWSER_OPEN calc: nothing. */
/* @orig main_rel 0x000EF484 */
static void ghost_calc_browser_open(void) {}

/* GHOST_STATE_BROWSER_OPEN: opens the card browser for saving the ghost once the card is free. */
/* @orig main_rel 0x000EF488 */
static void ghost_browser_open(void) {
    ghost_draw();
    if (memcard_get_busy() == 0) {
        memcard_lists_init();
        memcard_browser_init(&s_ghost_browser);
        s_ghost_browser.types = 1 << MEMCARD_FILE_GHOST;
        s_ghost_browser.actions = MEMCARD_ACTION_SAVE | MEMCARD_ACTION_ERASE;
        s_list_cursor = 0;
        s_ghost_state = GHOST_STATE_BROWSER;
    }
}

/* GHOST_STATE_BROWSER calc: nothing. */
/* @orig main_rel 0x000EF4F4 */
static void ghost_calc_browser(void) {}

/* GHOST_STATE_BROWSER: runs the card browser; an entry chosen goes to the save (state 5), leaving it returns
 * to the state before the save menu. */
/* @orig main_rel 0x000EF4F8 */
static void ghost_browser(void) {
    s32 i;
    s8 result;

    ghost_draw();
    result = (s8)memcard_browser_update(&s_ghost_browser);
    if (result == 2) {
        memcard_browser_draw(&s_ghost_browser);
    } else if (result == 0) {
        s_ghost_state = GHOST_STATE_SAVE_FIRST;
    } else {
        memcard_browser_exit();
        memcard_lists_free();
        for (i = 0; i < GHOST_LIST_NUM; i++) {
            if (s_ghost_list_data[i] != NULL) {
                alloc_free(g_main_heap, s_ghost_list_data[i], "ghost.c", 3770);
                s_ghost_list_data[i] = NULL;
            }
        }
        s_ghost_state = s_ghost_saved_state;
        bitmap_pool_close(2);
        bitmap_heap_destroy(2);
    }
}

/* GHOST_STATE_SAVE_FIRST calc: nothing. */
/* @orig main_rel 0x000EF5DC */
static void ghost_calc_save_menu(void) {}

/* GHOST_STATE_SAVE_FIRST: the new ghost becomes entry 0 of the card list: a copy of the packed recording and
 * its record (machine, course, key frames, race time, the parts of a custom machine), then the save starts.
 * port: card ghost files are the port's own format like the rest of the save data (host byte order). */
/* @orig main_rel 0x000EF5E0 */
static void ghost_save_make_record(void) {
    f32 speed;
    u8 count;
    GamePlayerTimes* times;
    MemcardGhostRecord* rec;
    CustomMachine* custom;
    u8* stream;
    s16 machine;

    if (s_ghost_active == 0 || s_rec_done == 0) {
        return;
    }
    ghost_draw();
    if (s_ghost_list_data[0] != NULL) {
        alloc_free(g_main_heap, s_ghost_list_data[0], "ghost.c", 3805);
    }
    stream = alloc_calloc(g_main_heap, GHOST_STREAM_SIZE, "ghost.c", 3808);
    mem_copy_fast(stream, s_rec_frames, GHOST_STREAM_SIZE);
    times = game_get_player_times(0, &speed, &count);
    machine = s_ghost_machine_id;
    rec = &s_ghost_list[0];
    rec->machine = (u8)machine;
    rec->course = s_ghost_race_arg;
    rec->frame_num = (u16)s_rec_count;
    rec->time_frames = times->total.frames;
    rec->time_frac = times->total.frac;
    rec->time_min = times->total.min;
    rec->time_sec = times->total.sec;
    rec->time_msec = times->total.msec;
    rec->name[0] = 'F';
    rec->name[1] = 'Z';
    rec->name[2] = '\0';
    rec->is_valid = 1;
    if (machine >= GHOST_MACHINE_CUSTOM_FIRST && machine < GHOST_MACHINE_CUSTOM_END) {
        custom = game_get_custom_machines();
        rec->custom = 1;
        rec->body = custom->parts[0].part_id;
        rec->cockpit = custom->parts[1].part_id;
        rec->booster = custom->parts[2].part_id;
    } else {
        rec->custom = 0;
    }
    s_ghost_list_data[0] = stream;
    s_ghost_state = GHOST_STATE_SAVE_START;
    /* (the byte keeps only the low 8 bits of the shifted value: always 0) */
    rec->slider = (u8)(g_race_setup.slider[0] << 8);
}

/* Calc function of GHOST_STATE_SAVE_START: empty (its disp function ghost_save_start does the work). */
/* @orig main_rel 0x000EF764 */
static void ghost_calc_save_start(void) {}

/* GHOST_STATE_SAVE_START: builds the ghost file (record and stream of list entry 0), hands it to the card
 * browser's save action and frees the streams of the card list. */
/* @orig main_rel 0x000EF768 */
static void ghost_save_start(void) {
    u32 i;

    ghost_draw();
    s_save_data = alloc_calloc(g_main_heap, sizeof(MemcardGhostData), "ghost.c", 3860);
    mem_copy_fast(&s_save_data->record, &s_ghost_list[0], sizeof(MemcardGhostRecord));
    mem_copy_fast(s_save_data->stream, s_ghost_list_data[0], GHOST_STREAM_SIZE);
    s_ghost_browser.data = s_save_data;
    s_ghost_browser.data_size = sizeof(MemcardGhostData);
    s_ghost_browser.type = MEMCARD_FILE_GHOST;
    memcard_browser_action_start(&s_ghost_browser);
    for (i = 0; i < GHOST_LIST_NUM; i++) {
        if (s_ghost_list_data[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_list_data[i], "ghost.c", 3880);
            s_ghost_list_data[i] = NULL;
        }
    }
    s_ghost_state = GHOST_STATE_SAVE_WAIT;
}

/* Calc function of GHOST_STATE_SAVE_WAIT: empty (its disp function ghost_save_wait does the work). */
/* @orig main_rel 0x000EF85C */
static void ghost_calc_save_wait(void) {}

/* GHOST_STATE_SAVE_WAIT: waits for the card, frees the file; after an erase the browser goes on
 * (GHOST_STATE_BROWSER), else the save menu ends (GHOST_STATE_SAVE_EXIT). */
/* @orig main_rel 0x000EF860 */
static void ghost_save_wait(void) {
    ghost_draw();
    if (memcard_get_busy() != 0) {
        return;
    }
    if (memcard_is_done() == 0) {
        OSReport("result_code: %d\n", memcard_get_last_result());
    }
    if (s_save_data != NULL) {
        alloc_free(g_main_heap, s_save_data, "ghost.c", 3908);
        s_save_data = NULL;
    }
    if ((u8)s_ghost_browser.action == MEMCARD_ACTION_ERASE) {
        memcard_browser_action_end(&s_ghost_browser);
        s_ghost_state = GHOST_STATE_BROWSER;
    } else {
        s_ghost_state = GHOST_STATE_SAVE_EXIT;
    }
}

/* Calc function of GHOST_STATE_SAVE_EXIT: empty (its disp function ghost_save_exit does the work). */
/* @orig main_rel 0x000EF920 */
static void ghost_calc_save_exit(void) {}

/* GHOST_STATE_SAVE_EXIT: closes the card browser and returns to the state before the save menu. */
/* @orig main_rel 0x000EF924 */
static void ghost_save_exit(void) {
    ghost_draw();
    s_ghost_state = s_ghost_saved_state;
    memcard_browser_exit();
    memcard_lists_free();
    bitmap_pool_close(2);
    bitmap_heap_destroy(2);
}

/* Calc function of GHOST_STATE_SAVE_ERROR: empty (its disp function ghost_save_error does the work). */
/* @orig main_rel 0x000EF978 */
static void ghost_calc_save_error(void) {}

/* GHOST_STATE_SAVE_ERROR: the ghost cannot be saved (no memory card, or the recording is too long for a
 * ghost); the message stays until A is pressed. */
/* @orig main_rel 0x000EF97C */
static void ghost_save_error(void) {
    ghost_draw();
    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        s_ghost_state = GHOST_STATE_SAVE_ERROR_END;
    }
    font_print_reset();
    font_print_set_shadow();
    font_print_set_pos(320.0f, 240.0f);
    font_print_set_align(9);
    if (s_save_no_card != 0) {
        /* "There is no memory card in either slot. Press the A button." */
        font_printf(
            "\x82\xC7\x82\xBF\x82\xE7\x82\xCC\x83X\x83\x8D\x83"
            "b\x83g\x82\xC9\x82\xE0\n\x83\x81\x83\x82\x83"
            "\x8A\x81[\x83J\x81[\x83h\x82\xAA\x82\xCD\x82\xA2\x82\xC1\x82\xC4\x82\xDC\x82\xB9\x82\xF1\nA\x83{"
            "\x83^\x83\x93\x82\xF0\x82\xA8\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2");
    } else {
        /* "The ghost data is too big to be saved. Press the A button." */
        font_printf(
            "\x83S\x81[\x83X\x83g\x83"
            "f\x81[\x83^\x82\xAA\x82\xA8\x82\xA8\x82\xAB\x82\xB7\x82\xAC\x82\xC4\n"
            "\x83Z\x81[\x83u\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\n\nA\x83{\x83^\x83\x93\x82\xF0\x82\xA8"
            "\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2");
    }
}

/* Calc function of GHOST_STATE_SAVE_ERROR_END: empty (its disp function ghost_save_error_end does
 * the work). */
/* @orig main_rel 0x000EFA18 */
static void ghost_calc_save_error_end(void) {}

/* GHOST_STATE_SAVE_ERROR_END: back to the state before the save menu. */
/* @orig main_rel 0x000EFA1C */
static void ghost_save_error_end(void) {
    ghost_draw();
    s_ghost_state = s_ghost_saved_state;
}

/* Calc function of GHOST_STATE_RESET: empty (its disp function ghost_reset does the work). */
/* @orig main_rel 0x000EFA4C */
static void ghost_calc_reset(void) {}

/* GHOST_STATE_RESET: no ghosts any more, the course menu's choice is cleared. */
/* @orig main_rel 0x000EFA50 */
static void ghost_reset(void) {
    s_ghost_count = 0;
    s_ghost_state = -1;
    ghost_sel_clear();
}

/* Calc function of GHOST_STATE_LOAD_CARDS: empty (its disp function ghost_load_cards does the work). */
/* @orig main_rel 0x000EFA88 */
static void ghost_calc_load_cards(void) {}

/* GHOST_STATE_LOAD_CARDS: the replay data of the card ghosts (the first s_ghost_card_count slots) from their
 * files (s_ghost_data, read from ARAM), then GHOST_STATE_LOAD.
 * port: card ghost files are the port's own format (host byte order), so the streams are native GhostFrames. */
/* @orig main_rel 0x000EFA8C */
static void ghost_load_cards(void) {
    char dbg[0x100];
    u32 px;
    u32 py;
    u32 pz;
    GhostFrame* stream;
    GhostFrame* frame;
    MemcardGhostRecord* rec;
    u32 last;
    u32 g;
    u32 i;
    f32 t;

    /* Free the old replay data of the card ghost slots. */
    for (g = 0; g < s_ghost_card_count; g++) {
        if (s_ghost_time[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_time[g], "ghost.c", 4004);
            s_ghost_time[g] = NULL;
        }
        if (s_ghost_x[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_x[g], "ghost.c", 4005);
            s_ghost_x[g] = NULL;
        }
        if (s_ghost_y[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_y[g], "ghost.c", 4006);
            s_ghost_y[g] = NULL;
        }
        if (s_ghost_z[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_z[g], "ghost.c", 4007);
            s_ghost_z[g] = NULL;
        }
        if (s_ghost_rot_x[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_x[g], "ghost.c", 4008);
            s_ghost_rot_x[g] = NULL;
        }
        if (s_ghost_rot_y[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_y[g], "ghost.c", 4009);
            s_ghost_rot_y[g] = NULL;
        }
        if (s_ghost_rot_z[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot_z[g], "ghost.c", 4010);
            s_ghost_rot_z[g] = NULL;
        }
        if (s_ghost_lap[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_lap[g], "ghost.c", 4011);
            s_ghost_lap[g] = NULL;
        }
        if (s_ghost_lap_pos[g] != NULL) {
            alloc_free(g_main_heap, s_ghost_lap_pos[g], "ghost.c", 4012);
            s_ghost_lap_pos[g] = NULL;
        }
        sprintf(dbg, "save_???[%d]\n", (s32)g);
    }
    /* New replay arrays, record.frame_num entries each. */
    for (g = 0; g < s_ghost_card_count; g++) {
        s_ghost_frame_num[g] = s_ghost_data[g]->record.frame_num;
        s_ghost_x[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4024);
        s_ghost_y[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4025);
        s_ghost_z[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4026);
        s_ghost_time[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4027);
        s_ghost_rot_x[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 4028);
        s_ghost_rot_y[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(s16), "ghost.c", 4029);
        s_ghost_rot_z[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 4030);
        s_ghost_lap[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 4031);
        s_ghost_lap_pos[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(u16), "ghost.c", 4032);
        sprintf(dbg, "save_???[%d]\n", (s32)g);
    }
    /* Unpack each card ghost's stream into its replay arrays. */
    for (g = 0; g < s_ghost_card_count; g++) {
        stream = (GhostFrame*)(void*)s_ghost_data[g]->stream;
        t = 0.0f;
        frame = stream;
        for (i = 0; i < s_ghost_frame_num[g] - 1; i++) {
            s_ghost_time[g][i] = t;
            ghost_unpack_bits(frame->pos, &px, &py, &pz);
            s_ghost_x[g][i] = ghost_unpack_f32(&px);
            s_ghost_y[g][i] = ghost_unpack_f32(&py);
            s_ghost_z[g][i] = ghost_unpack_f32(&pz);
            s_ghost_rot_x[g][i] = frame->rot_x;
            s_ghost_rot_y[g][i] = frame->rot_y;
            s_ghost_rot_z[g][i] = frame->rot_z;
            s_ghost_lap[g][i] = frame->lap;
            s_ghost_lap_pos[g][i] = frame->lap_pos;
            frame++;
            t += (f32)frame->frames;
        }
        /* The last key frame (its time is already summed up), then the ghost's race time in milliseconds. */
        last = s_ghost_frame_num[g] - 1;
        s_ghost_time[g][last] = t;
        frame = &stream[last];
        ghost_unpack_bits(frame->pos, &px, &py, &pz);
        s_ghost_x[g][last] = ghost_unpack_f32(&px);
        s_ghost_y[g][last] = ghost_unpack_f32(&py);
        s_ghost_z[g][last] = ghost_unpack_f32(&pz);
        s_ghost_rot_x[g][last] = frame->rot_x;
        s_ghost_rot_y[g][last] = frame->rot_y;
        s_ghost_rot_z[g][last] = frame->rot_z;
        s_ghost_lap[g][last] = frame->lap;
        s_ghost_lap_pos[g][last] = frame->lap_pos;
        rec = &s_ghost_data[g]->record;
        s_ghost_time_ms[g] = rec->time_min * 60000 + rec->time_msec + rec->time_sec * 1000;
    }
    s_ghost_state = GHOST_STATE_LOAD;
}

/* Calc function of GHOST_STATE_LOAD: empty (its disp function ghost_replay_prepare does the work). */
/* @orig main_rel 0x000F0164 */
static void ghost_calc_load(void) {}

/* GHOST_STATE_LOAD (and ghost_race_finish): requests the model files of every ghost's machine (the archive of a
 * normal machine, the part files of a custom one) and makes the spline tables of its replay data (position
 * tangents, rotations as quaternions); the ghosts start at frame 0 and the state ends. */
/* @orig main_rel 0x000F0168 */
static void ghost_replay_prepare(void) {
    SelPartsSpec spec;
    char name[0x20];
    char path[0x30];
    CarModelParams* params;
    u32 i;

    params = s_ghost_model_params;
    for (i = 0; i < s_ghost_count; i++) {
        if (s_ghost_custom[i] == 0) {
            car_model_params_init((s8)s_ghost_machine[i], params);
            params->player = (s16)i;
            if (s_ghost_count <= 1) {
                params->gma_mask = 1;
            } else if (s_ghost_count <= 3) {
                params->gma_mask = 2;
            } else {
                params->gma_mask = 4;
            }
            car_get_file_name(params->machine, name, 0);
            if (params->gma_mask == 2) {
                sprintf(path, "vehicle/%s_e.arc.lz", name);
            } else {
                sprintf(path, "vehicle/%s_p.arc.lz", name);
            }
            load_request_file(path, 1);
            params++;
        } else {
            if (s_ghost_count <= 1) {
                spec.variant_mask = 1;
            } else if (s_ghost_count <= 3) {
                spec.variant_mask = 2;
            } else {
                spec.variant_mask = 4;
            }
            spec.parts[0] = s_ghost_parts[i][0];
            spec.parts[1] = s_ghost_parts[i][1];
            spec.parts[2] = s_ghost_parts[i][2];
            avfile_change_dir("vehicle_parts/");
            /* (the original also passes the address of an unused local SelMachineDisp; the callee takes one
             * argument) */
            sel_machine_disp_request_files(&spec);
            avfile_change_dir("..");
        }
        /* (the old tables are freed without clearing the pointers: they are replaced right away) */
        if (s_ghost_x_tan[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_x_tan[i], "ghost.c", 4153);
        }
        s_ghost_x_tan[i] = alloc_calloc(g_main_heap, s_ghost_frame_num[i] * sizeof(f32), "ghost.c", 4154);
        spline_make_table(s_ghost_frame_num[i], s_ghost_time[i], s_ghost_x[i], s_ghost_x_tan[i]);
        if (s_ghost_y_tan[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_y_tan[i], "ghost.c", 4157);
        }
        s_ghost_y_tan[i] = alloc_calloc(g_main_heap, s_ghost_frame_num[i] * sizeof(f32), "ghost.c", 4158);
        spline_make_table(s_ghost_frame_num[i], s_ghost_time[i], s_ghost_y[i], s_ghost_y_tan[i]);
        if (s_ghost_z_tan[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_z_tan[i], "ghost.c", 4161);
        }
        s_ghost_z_tan[i] = alloc_calloc(g_main_heap, s_ghost_frame_num[i] * sizeof(f32), "ghost.c", 4162);
        spline_make_table(s_ghost_frame_num[i], s_ghost_time[i], s_ghost_z[i], s_ghost_z_tan[i]);
        if (s_ghost_rot[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_rot[i], "ghost.c", 4167);
        }
        s_ghost_rot[i] = alloc_calloc(g_main_heap, s_ghost_frame_num[i] * sizeof(Quaternion), "ghost.c", 4168);
        ghost_rot_to_quats(s_ghost_frame_num[i], s_ghost_rot[i], s_ghost_rot_x[i], s_ghost_rot_y[i], s_ghost_rot_z[i]);
        s_ghost_frame[i] = 0;
    }
    s_ghost_unk_17C0 = 0;
    s_ghost_state = -1;
}

/* port: the ghost files on the disc (story and staff ghosts) are big-endian: a record of GHOST_FILE_RECORD_SIZE
 * bytes, then the stream of GhostFrames (GHOST_FILE_FRAME_SIZE bytes each). The original copies the bytes; the
 * port parses them into the native structures. */
#define GHOST_FILE_RECORD_SIZE 0x28
#define GHOST_FILE_FRAME_SIZE 0x10

/* port: a MemcardGhostRecord from the big-endian bytes of a ghost file. */
static inline void ghost_record_from_file(MemcardGhostRecord* rec, const u8* src) {
    rec->machine = src[0x00];
    rec->course = src[0x01];
    rec->slider = src[0x02];
    rec->is_valid = src[0x03];
    rec->custom = src[0x04];
    rec->body = src[0x05];
    rec->cockpit = src[0x06];
    rec->booster = src[0x07];
    memcpy(rec->name, src + 0x08, sizeof(rec->name));
    rec->frame_num = read_be_u16(src + 0x18);
    memcpy(rec->pad_1A, src + 0x1A, sizeof(rec->pad_1A));
    rec->time_frames = read_be_u32(src + 0x1C);
    rec->time_frac = read_be_f32(src + 0x20);
    rec->time_min = src[0x24];
    rec->time_sec = src[0x25];
    rec->time_msec = read_be_u16(src + 0x26);
}

/* port: a GhostFrame from the big-endian bytes of a ghost file. */
static inline void ghost_frame_from_file(GhostFrame* frame, const u8* src) {
    frame->frames = src[0x0];
    frame->lap = src[0x1];
    frame->rot_x = src[0x2];
    frame->rot_z = src[0x3];
    frame->rot_y = read_be_s16(src + 0x4);
    frame->lap_pos = read_be_u16(src + 0x6);
    frame->pos[0] = read_be_u32(src + 0x8);
    frame->pos[1] = read_be_u32(src + 0xC);
}

/* The story or staff ghost file read from the disc (s_ghost_file_buf, ghost_race_init) becomes the replay data
 * of its slot: the story ghost is ghost 0, the staff ghost the last one. Frees the file. */
/* @orig main_rel 0x000F0508 */
static void ghost_load_file_data(void) {
    char dbg[0x100];
    u32 px;
    u32 py;
    u32 pz;
    const u8* file;
    GhostFrame* stream;
    GhostFrame* frame;
    MemcardGhostRecord* rec;
    u32 frames;
    u32 last;
    u32 g;
    u32 i;
    f32 t;

    g = g_game_mode == MD_STORY ? 0 : (u32)(s_ghost_count - 1);
    file = s_ghost_file_buf;
    /* port: parsed instead of mem_copy_fast(s_ghost_data[g], s_ghost_file_buf, sizeof(MemcardGhostRecord)) */
    ghost_record_from_file(&s_ghost_data[g]->record, file);
    stream = alloc_calloc(g_main_heap, GHOST_STREAM_SIZE, "ghost.c", 4206);
    /* port: parsed instead of mem_copy_fast(stream, file + 0x28, GHOST_STREAM_SIZE); only the frames the file
     * holds are read (staff_ghost/ghost33.dat is shorter, the console read the heap after it) */
    frames = 0;
    if (s_ghost_file_size > GHOST_FILE_RECORD_SIZE) {
        frames = (s_ghost_file_size - GHOST_FILE_RECORD_SIZE) / GHOST_FILE_FRAME_SIZE;
    }
    if (frames > GHOST_STREAM_SIZE / GHOST_FILE_FRAME_SIZE) {
        frames = GHOST_STREAM_SIZE / GHOST_FILE_FRAME_SIZE;
    }
    for (i = 0; i < frames; i++) {
        ghost_frame_from_file(&stream[i], file + GHOST_FILE_RECORD_SIZE + i * GHOST_FILE_FRAME_SIZE);
    }
    s_ghost_machine[g] = s_ghost_data[g]->record.machine;
    if (s_ghost_time[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_time[g], "ghost.c", 4216);
        s_ghost_time[g] = NULL;
    }
    if (s_ghost_x[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_x[g], "ghost.c", 4217);
        s_ghost_x[g] = NULL;
    }
    if (s_ghost_y[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_y[g], "ghost.c", 4218);
        s_ghost_y[g] = NULL;
    }
    if (s_ghost_z[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_z[g], "ghost.c", 4219);
        s_ghost_z[g] = NULL;
    }
    if (s_ghost_rot_x[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_rot_x[g], "ghost.c", 4220);
        s_ghost_rot_x[g] = NULL;
    }
    if (s_ghost_rot_y[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_rot_y[g], "ghost.c", 4221);
        s_ghost_rot_y[g] = NULL;
    }
    if (s_ghost_rot_z[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_rot_z[g], "ghost.c", 4222);
        s_ghost_rot_z[g] = NULL;
    }
    if (s_ghost_lap[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_lap[g], "ghost.c", 4223);
        s_ghost_lap[g] = NULL;
    }
    if (s_ghost_lap_pos[g] != NULL) {
        alloc_free(g_main_heap, s_ghost_lap_pos[g], "ghost.c", 4224);
        s_ghost_lap_pos[g] = NULL;
    }
    sprintf(dbg, "save_???[%d]\n", (s32)g);
    s_ghost_frame_num[g] = s_ghost_data[g]->record.frame_num;
    s_ghost_x[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4234);
    s_ghost_y[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4235);
    s_ghost_z[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4236);
    s_ghost_time[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(f32), "ghost.c", 4237);
    s_ghost_rot_x[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 4238);
    s_ghost_rot_y[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(s16), "ghost.c", 4239);
    s_ghost_rot_z[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 4240);
    s_ghost_lap[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g], "ghost.c", 4241);
    s_ghost_lap_pos[g] = alloc_calloc(g_main_heap, s_ghost_frame_num[g] * sizeof(u16), "ghost.c", 4242);
    sprintf(dbg, "save_???[%d]\n", (s32)g);
    t = 0.0f;
    frame = stream;
    for (i = 0; i < s_ghost_frame_num[g] - 1; i++) {
        s_ghost_time[g][i] = t;
        ghost_unpack_bits(frame->pos, &px, &py, &pz);
        s_ghost_x[g][i] = ghost_unpack_f32(&px);
        s_ghost_y[g][i] = ghost_unpack_f32(&py);
        s_ghost_z[g][i] = ghost_unpack_f32(&pz);
        s_ghost_rot_x[g][i] = frame->rot_x;
        s_ghost_rot_y[g][i] = frame->rot_y;
        s_ghost_rot_z[g][i] = frame->rot_z;
        s_ghost_lap[g][i] = frame->lap;
        s_ghost_lap_pos[g][i] = frame->lap_pos;
        frame++;
        t += (f32)frame->frames;
    }
    last = s_ghost_frame_num[g] - 1;
    s_ghost_time[g][last] = t;
    frame = &stream[last];
    ghost_unpack_bits(frame->pos, &px, &py, &pz);
    s_ghost_x[g][last] = ghost_unpack_f32(&px);
    s_ghost_y[g][last] = ghost_unpack_f32(&py);
    s_ghost_z[g][last] = ghost_unpack_f32(&pz);
    s_ghost_rot_x[g][last] = frame->rot_x;
    s_ghost_rot_y[g][last] = frame->rot_y;
    s_ghost_rot_z[g][last] = frame->rot_z;
    s_ghost_lap[g][last] = frame->lap;
    s_ghost_lap_pos[g][last] = frame->lap_pos;
    rec = &s_ghost_data[g]->record;
    s_ghost_time_ms[g] = rec->time_min * 60000 + rec->time_msec + rec->time_sec * 1000;
    alloc_free(g_main_heap, stream, "ghost.c", 4311);
    /* (the pointer is not cleared) */
    alloc_free(g_main_heap, s_ghost_file_buf, "ghost.c", 4312);
}

/* The position of ghost `index` at its replayed frame (splines through its key frames); also stored as
 * s_ghost_pos. After its last key frame it is far above the course (y 10000) and 0 is returned. */
/* @orig main_rel 0x000F0B5C */
static s32 ghost_get_frame_pos(s32 index, Vec* pos) {
    Vec far = {0.0f, 10000.0f, 0.0f};

    pos->x = spline_eval(s_ghost_frame_num[index], s_ghost_time[index], s_ghost_x[index], s_ghost_x_tan[index],
                         (f32)s_ghost_frame[index]);
    pos->y = spline_eval(s_ghost_frame_num[index], s_ghost_time[index], s_ghost_y[index], s_ghost_y_tan[index],
                         (f32)s_ghost_frame[index]);
    pos->z = spline_eval(s_ghost_frame_num[index], s_ghost_time[index], s_ghost_z[index], s_ghost_z_tan[index],
                         (f32)s_ghost_frame[index]);
    if ((f32)s_ghost_frame[index] >= s_ghost_time[index][s_ghost_frame_num[index] - 1]) {
        *pos = far;
        return 0;
    }
    s_ghost_pos[index] = *pos;
    return 1;
}

/* The rotation matrix of ghost `index` at its replayed frame (the quaternions interpolated); zero and 0 returned
 * after its last key frame. */
/* @orig main_rel 0x000F0D10 */
static s32 ghost_get_frame_mtx(s32 index, Mtx mtx) {
    Quaternion rot;

    spline_quat_squad(&rot, s_ghost_frame_num[index], s_ghost_time[index], s_ghost_rot[index],
                      (f32)s_ghost_frame[index]);
    if ((f32)s_ghost_frame[index] >= s_ghost_time[index][s_ghost_frame_num[index] - 1]) {
        mem_set_fast(mtx, 0, sizeof(Mtx));
        return 0;
    }
    mathutil_mtxA_from_quat(&rot);
    mathutil_mtxA_to_mtx(mtx);
    return 1;
}

/* port: the console's float -> u32 conversion (MSL __cvt_fp2unsigned) saturates: negative values (and NaN)
 * become 0, values from 2^32 on 0xFFFFFFFF; a plain C cast is undefined there. */
static inline u32 ghost_f32_to_u32(f32 x) {
    if (!(x >= 0.0f)) {
        return 0;
    }
    if (x >= 4294967296.0f) {
        return 0xFFFFFFFF;
    }
    return (u32)x;
}

/* The time gap (milliseconds) between the player and ghost `index` at the ghost's replayed frame. Progress along
 * the course is laps * 65535 + the position in the lap. Ghost ahead: how long ago the ghost was where the player
 * is now (positive); player ahead: how long ago the player was where the ghost is now (negative, searched back
 * through the recording). Without the player's course position the gap is 0 and 0 is returned. */
/* @orig main_rel 0x000F0E00 */
static s32 ghost_get_frame_gap(s32 index, s32* gap) {
    const f32* times;
    const u8* laps;
    const u16* lap_pos;
    GhostFrame* frame;
    u32 ghost_prog;
    u32 player_prog;
    u32 elapsed;
    u32 span;
    u32 prog0;
    u32 prog1;
    u32 count;
    u32 k;
    u32 j;
    f32 ratio;
    f32 sum;
    f32 prog;
    f32 t0;

    if (s_rec_course == NULL) {
        *gap = 0;
        return 0;
    }
    times = s_ghost_time[index];
    if ((f32)s_ghost_frame[index] >= times[s_ghost_frame_num[index] - 1]) {
        /* the ghost is through: at the goal */
        ghost_prog = game_get_laps() * 65535;
    } else {
        for (k = 0; (f32)s_ghost_frame[index] > times[k]; k++) {
        }
        if (k == 0) {
            /* port: at frame 0 (key frame 0 has time 0) the console uses index -1 here and below, the words in
             * front of the replay arrays (heap memory); with a 64-bit index that is far out of the arrays.
             * Natively the segment after key frame 0 is used: elapsed 0 gives the progress of key frame 0. */
            k = 1;
        }
        j = k - 1;
        t0 = times[j];
        prog0 = s_ghost_lap_pos[index][j];
        prog1 = s_ghost_lap_pos[index][j + 1];
        elapsed = ghost_f32_to_u32((f32)s_ghost_frame[index] - t0);
        prog0 += (s8)s_ghost_lap[index][k - 1] * 65535;
        prog1 += (s8)s_ghost_lap[index][k] * 65535;
        span = ghost_f32_to_u32(times[j + 1] - t0);
        ratio = (f32)elapsed / (f32)span;
        ghost_prog = ghost_f32_to_u32((f32)prog0 * (1.0f - ratio) + (f32)prog1 * ratio);
    }
    player_prog = ghost_f32_to_u32(65535.0f * (s_rec_lap_pos + (f32)s_rec_lap));

    if (player_prog > ghost_prog) {
        /* the player is ahead: back through the recording to where the player was at the ghost's progress */
        count = s_rec_count;
        sum = 0.0f;
        frame = &s_rec_frames[count];
        do {
            count--;
            frame--;
            prog = (f32)frame->lap_pos + (f32)((s8)frame->lap * 65535);
            sum += (f32)frame->frames;
            /* port: the console goes on in front of the recording buffer (heap memory) if even its first frame is
             * ahead of the ghost; natively the search stops at the first frame */
        } while (count != 0 && (f32)ghost_prog < prog);
        frame = &s_rec_frames[count];
        prog0 = frame[0].lap_pos + (s8)frame[0].lap * 65535;
        prog1 = frame[1].lap_pos + (s8)frame[1].lap * 65535;
        *gap = (s32)(1000.0f * -(sum - (f32)(ghost_prog - prog0) / (f32)(prog1 - prog0)) / 60.0f);
    } else {
        /* the ghost is ahead: its key frames up to the player's progress */
        laps = s_ghost_lap[index];
        lap_pos = s_ghost_lap_pos[index];
        k = 0;
        do {
            prog = (f32)(s32)(lap_pos[k] + (s8)laps[k] * 65535);
            k++;
        } while ((f32)player_prog > prog);
        if (k < 2) {
            /* port: the player is not past key frame 0: the console uses index -1 (heap memory in front of the
             * arrays); natively the segment from key frame 0 */
            k = 2;
        }
        j = k - 2;
        prog0 = lap_pos[j] + (s8)laps[j] * 65535;
        prog1 = lap_pos[j + 1] + (s8)laps[j + 1] * 65535;
        ratio = (f32)(player_prog - prog0) / (f32)(prog1 - prog0);
        *gap = (s32)(1000.0f * ((f32)s_ghost_frame[index] - (times[j] + ratio * (times[j + 1] - times[j]))) / 60.0f);
    }
    return 1;
}

/* The rotation of each key frame as a quaternion (z, then y, then x rotation; the x and z bytes are the high
 * bytes of the angles), each one flipped to the side of the previous one so that the interpolation takes the
 * short way. */
/* @orig main_rel 0x000F1300 */
static void ghost_rot_to_quats(u32 count, Quaternion* out, const u8* rot_x, const s16* rot_y, const u8* rot_z) {
    Quaternion* prev;
    Quaternion* next;
    u32 i;

    prev = out;
    next = out + 1;
    for (i = 0; i < count; i++) {
        mathutil_mtxA_from_identity();
        mathutil_mtxA_rotate_z((s16)((s8)rot_z[i] << 8));
        mathutil_mtxA_rotate_y(rot_y[i]);
        mathutil_mtxA_rotate_x((s16)((s8)rot_x[i] << 8));
        mathutil_mtxA_to_quat(&out[i]);
    }
    for (i = 0; i < count - 1; i++) {
        if (prev->x * next->x + prev->y * next->y + prev->z * next->z + prev->w * next->w < 0.0f) {
            next->x = -next->x;
            next->y = -next->y;
            next->z = -next->z;
            next->w = -next->w;
        }
        prev++;
        next++;
    }
}

/* Puts the racer of ghost `index` (whose burners are drawn) at `pos` with the orientation `mtx`; the burners
 * burn weaker while it moves less than sqrt(10) units per frame (from `prev_pos`). */
/* @orig main_rel 0x000F143C */
static void ghost_pose_car(Car* car, s32 index, const Vec* pos, const Vec* prev_pos, Mtx mtx) {
    f32 dx;
    f32 dy;
    f32 dz;
    f32 d2;
    f32 f;

    car->index = -2;
    if (s_ghost_models[index] != NULL) {
        car->machine = s_ghost_models[index]->machine;
    }
    car->pos = *pos;
    car->flags = CAR_FLAG_STARTED;
    mathutil_mtx_copy(mtx, car->orientation);
    car->camera_index = 0;
    dx = pos->x - prev_pos->x;
    dy = pos->y - prev_pos->y;
    dz = pos->z - prev_pos->z;
    d2 = fmaf(dz, dz, fmaf(dy, dy, dx * dx));
    if (d2 < 10.0f) {
        f = mathutil_sqrt(d2 / 10.0f);
        f = mathutil_sqrt(f);
        car->throttle_level = 5.0f * f;
        car->input_accel = 2.5f * f;
    } else {
        car->throttle_level = 5.0f;
        car->input_accel = 2.5f;
    }
    mathutil_mtxA_from_translate(pos);
    mathutil_mtxA_mult_right(mtx);
    mathutil_mtxA_to_mtx(car->body_mtx);
}

/* port: the frame interpolation's tag of ghost `index` (docs/FRAMERATE.md; not in the original, nothing changes in the
 * game): its world matrix T(pos) * mtx as the drawing builds it (mtxA = view * T(pos) * mtx), without the game's matrix
 * stack. Its jet flames are tagged by burner.c with its Car's matrix. Nothing while interpolation is off (fixed 60:
 * GXPortInterpActive). */
static void ghost_port_interp_tag(u32 index, const Vec* pos, Mtx mtx) {
    Mtx world;
    s32 r;

    if (!GXPortInterpActive()) {
        return;
    }
    for (r = 0; r < 3; r++) {
        world[r][0] = mtx[r][0];
        world[r][1] = mtx[r][1];
        world[r][2] = mtx[r][2];
    }
    world[0][3] = mtx[0][3] + pos->x;
    world[1][3] = mtx[1][3] + pos->y;
    world[2][3] = mtx[2][3] + pos->z;
    GXPortInterpObject(0x20000u + index, world);
}

/* port: the frame interpolation's tag of the story ghost at the start (ghost_story_draw; docs/FRAMERATE.md "Tags
 * (0.2.0)", nothing changes in the game): ghost 0's identity (it is ghost 0 of the race once it starts, and the
 * story plate of car_marker.c is ghost 0's), its world matrix T(pos + rise) * mtx as the drawing builds it. Nothing
 * while interpolation is off (fixed 60: GXPortInterpActive). */
static void ghost_port_interp_story_tag(const Vec* pos, f32 rise, Mtx mtx) {
    Mtx world;
    s32 r;

    if (!GXPortInterpActive()) {
        return;
    }
    for (r = 0; r < 3; r++) {
        world[r][0] = mtx[r][0];
        world[r][1] = mtx[r][1];
        world[r][2] = mtx[r][2];
    }
    world[0][3] = mtx[0][3] + pos->x;
    world[1][3] = mtx[1][3] + (pos->y + rise);
    world[2][3] = mtx[2][3] + pos->z;
    GXPortInterpObjectEx(0x20000u, NULL, world, NULL, 0);
}

/* During a spin attack only some frames of the recording are key frames: every 6th in the first second, every
 * 10th up to 1.5 seconds, then every 16th. */
/* @orig main_rel 0x000F1588 */
static s32 ghost_rec_is_spin_key(void) {
    u32 frames;

    frames = (u32)s_rec_spin_frames;
    if (frames == 0) {
        return 0;
    }
    if ((f32)frames < 60.0f) {
        return frames % 6 == 0;
    }
    if ((f32)frames < 90.0f) {
        return frames % 10 == 0;
    }
    return (frames & 0xF) == 0;
}

/* Unpacks a coordinate of a recorded frame (ghost_pack_f32: sign bit 20, exponent bits 15..19 biased by 15,
 * the 15 high mantissa bits below). */
/* @orig main_rel 0x000F1650 */
static f32 ghost_unpack_f32(const u32* packed) {
    u32 bits;
    u32 sign;
    u32 mant;
    s32 exp;
    s32 i;
    f32 value;
    f32 bit;

    bits = *packed;
    sign = (bits >> 20) & 1;
    exp = (s32)((bits >> 15) & 0x1F);
    if (exp & 0x10) {
        exp = -~(exp - 16);
    } else {
        exp = exp - 15;
    }
    mant = bits & 0x7FFF;
    value = 1.0f;
    bit = 0.5f;
    for (i = 0; i < 15; i++) {
        if (mant & (1u << (14 - i))) {
            value += bit;
        }
        bit *= 0.5f;
    }
    value = (f32)(value * msl_pow(2.0, (f64)exp));
    if (sign != 0) {
        value *= -1.0f;
    }
    return value;
}

/* Sign-extends the low 5 bits (the original shifts left and arithmetically right by 27). */
static inline s32 ghost_sext5(s32 x) { return ((x & 0x1F) ^ 0x10) - 0x10; }

/* Packs a coordinate into 21 bits (ghost_unpack_f32): sign, 5-bit exponent biased by 15 and the 15 high bits of the
 * mantissa. */
/* @orig main_rel 0x000F17B4 */
static u32 ghost_pack_f32(const f32* value) {
    u32 bits;
    u32 sign;
    u32 mant;
    s32 exp;
    s32 enc;

    mem_copy_fast(&bits, value, sizeof(bits));
    exp = (s32)((bits >> 23) & 0xFF) - 127;
    sign = bits >> 31;
    mant = bits & 0x7FFFFF;
    if (exp >= 0) {
        enc = ghost_sext5(exp) + 15;
    } else {
        enc = ghost_sext5((s32)fabsf((f32)exp));
        enc = ghost_sext5(~enc + 16);
    }
    return (sign << 20) + ((u32)enc << 15) + (mant >> 8);
}

/* Packs the three 21-bit coordinates into the two words of GhostFrame.pos: x in bits 10..30 of the first, y
 * across both (high 10 bits / low 11 bits), z in bits 0..20 of the second. */
/* @orig main_rel 0x000F1864 */
static void ghost_pack_bits(u32* out, const u32* x, const u32* y, const u32* z) {
    out[0] = 0;
    out[1] = 0;
    out[0] += *x << 10;
    out[0] += *y >> 11;
    out[1] += *y << 21;
    out[1] += *z;
}

/* Unpacks GhostFrame.pos into the three 21-bit coordinates (ghost_pack_bits). */
/* @orig main_rel 0x000F18C0 */
static void ghost_unpack_bits(const u32* in, u32* x, u32* y, u32* z) {
    *x = (in[0] >> 10) & 0x1FFFFF;
    *y = 0;
    *y += (in[0] & 0x3FF) << 11;
    *y += in[1] >> 21;
    *z = in[1] & 0x1FFFFF;
}

/* Clears the card list (records and streams) before the save menu's browser. The callers pass 0 and 1; the
 * argument is not read. */
/* @orig main_rel 0x000F190C */
static void ghost_list_reset(s32 unused) {
    (void)unused;
    mem_set_fast(s_ghost_list, 0, sizeof(s_ghost_list));
    mem_set_fast(s_ghost_list_data, 0, sizeof(s_ghost_list_data));
}

/* ARQ callback of the ghost transfers to / from ARAM (ghost_aram_write, ghost_aram_read_cards): the transfer is done.
 */
/* @orig main_rel 0x000F1950 */
void ghost_aram_dma_done(ARQRequest* request) {
    (void)request;
    s_aram_done = 1;
}

/* Copies `size` bytes from `buf` to ARAM address `aram_addr` (a chosen card ghost, ghost_list_take_selection) and
 * waits until the transfer is done. */
/* @orig main_rel 0x000F1960 */
static void ghost_aram_write(u32 aram_addr, void* buf, u32 size) {
    ARQRequest request;
    u32 chunk_size;

    chunk_size = ARQGetChunkSize();
    ARQSetChunkSize(size);
    s_aram_done = 0;
    while (ARGetDMAStatus() != 0) {
        /* (no safe point needed: ARGetDMAStatus is always 0 natively, dolphin/ar.h) */
    }
    DCFlushRange(buf, size);
    ARQPostRequest(&request, 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buf, aram_addr, size,
                   ghost_aram_dma_done);
    while (s_aram_done == 0) {
        /* port: safe point - the ARQ callback runs as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    ARQSetChunkSize(chunk_size);
}

/* Race start: brings the chosen card ghosts back from ARAM (ghost_aram_write put them there) into s_ghost_data. */
/* @orig main_rel 0x000F1A24 */
static void ghost_aram_read_cards(void) {
    ARQRequest request;
    MemcardGhostData* data;
    u32 chunk_size;
    u32 aram_addr;
    u32 i;

    aram_addr = GHOST_ARAM_BASE;
    for (i = 0; i < s_ghost_card_count; i++) {
        if (s_ghost_data[i] != NULL) {
            alloc_free(g_main_heap, s_ghost_data[i], "ghost.c", 4775);
        }
        s_ghost_data[i] = alloc_calloc(g_main_heap, GHOST_ARAM_SLOT_SIZE, "ghost.c", 4777);
        data = s_ghost_data[i];
        chunk_size = ARQGetChunkSize();
        ARQSetChunkSize(GHOST_ARAM_SLOT_SIZE);
        s_aram_done = 0;
        while (ARGetDMAStatus() != 0) {
            /* (no safe point needed: ARGetDMAStatus is always 0 natively, dolphin/ar.h) */
        }
        DCInvalidateRange(data, GHOST_ARAM_SLOT_SIZE);
        ARQPostRequest(&request, 1, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, aram_addr, (uintptr_t)data,
                       GHOST_ARAM_SLOT_SIZE, ghost_aram_dma_done);
        while (s_aram_done == 0) {
            /* port: safe point - the ARQ callback runs as a posted event */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
        ARQSetChunkSize(chunk_size);
        data = s_ghost_data[i];
        OSReport("car_type1: %d\n", data->record.machine);
        OSReport("name1: %s\n", (const char*)data->record.name); /* the ghost's name */
        OSReport("frame1: %d\n", data->record.frame_num);
        aram_addr += GHOST_ARAM_SLOT_SIZE;
    }
}

/* story.c: the story ghost of the next race (index of s_story_ghost_files, -1: none). */
/* @orig main_rel 0x000F1B78 */
void ghost_set_story_ghost(s32 index) { s_story_ghost = index; }

/* The race against the staff ghost (s_staff_ghost_result: 1 it was beaten). */
/* @orig main_rel 0x000F1B84 */
u8 ghost_get_staff_result(void) { return s_staff_ghost_result; }

/* The race against the ghosts: 1 the player was faster than all of them, 3 not, 0 no ghosts. In the story mode
 * the player's time against the story ghost's. */
/* @orig main_rel 0x000F1B94 */
u8 ghost_get_result(void) {
    GamePlayerTimes* times;
    MemcardGhostRecord* record;
    f32 speed;
    u8 count;
    u8 result;

    if (g_game_mode == MD_STORY) {
        if (s_story_ghost < 0) {
            return 0;
        }
        times = game_get_player_times(0, &speed, &count);
        record = &s_ghost_data[0]->record;
        result = 1;
        if ((u32)GHOST_TIME_MS(times->total.min, times->total.sec, times->total.msec) >=
            (u32)GHOST_TIME_MS(record->time_min, record->time_sec, record->time_msec)) {
            result = 3;
        }
        return result;
    }
    return s_ghost_result;
}

/* car_marker.c: the name plate text of ghost `index`: "STAFF" for the staff ghost (the last ghost, or the one
 * before it when the player's ghost of this session was added last), else "G<n>". */
/* @orig main_rel 0x000F1C54 */
char* ghost_get_plate_text(s32 index) {
    if (s_staff_ghost_course != 0xFF && ((index == s_ghost_count - 1 && s_player_ghost_added == 0) ||
                                         (index == s_ghost_count - 2 && s_player_ghost_added != 0))) {
        sprintf(s_ghost_plate_text[index], "STAFF");
    } else if (s_staff_ghost_course != 0xFF && index == s_ghost_count - 1 && s_player_ghost_added != 0) {
        sprintf(s_ghost_plate_text[index], "G%d", index);
    } else {
        sprintf(s_ghost_plate_text[index], "G%d", index + 1);
    }
    return s_ghost_plate_text[index];
}

/* car_marker.c: non-zero while the ghosts are shown with burners and name plates. */
/* @orig main_rel 0x000F1D60 */
s32 ghost_get_visible(void) { return s_ghost_visible; }

/* The word of s_ghost_sel_flags that holds bit `index` (0..127), and the bit (inlined in each ghost_sel_*). */
static inline u32* ghost_sel_word(s32 index, u32* bit) {
    if (index < 32) {
        *bit = 1u << index;
        return &s_ghost_sel_flags[0];
    }
    if (index < 64) {
        *bit = 1u << (index - 32);
        return &s_ghost_sel_flags[1];
    }
    if (index < 96) {
        *bit = 1u << (index - 64);
        return &s_ghost_sel_flags[2];
    }
    *bit = 1u << (index - 96);
    return &s_ghost_sel_flags[3];
}

/* No ghost is chosen. */
/* @orig main_rel 0x000F1D70 */
static void ghost_sel_clear(void) {
    s32 i;

    for (i = 0; i < GHOST_SEL_FLAG_WORDS; i++) {
        s_ghost_sel_flags[i] = 0;
    }
}

/* Chooses ghost `index` (0 the staff ghost, n + 1 entry n of the card list). */
/* @orig main_rel 0x000F1D8C */
static void ghost_sel_set(s32 index) {
    u32 bit;
    u32* word = ghost_sel_word(index, &bit);

    *word |= bit;
}

/* Takes the choice of ghost `index` back. */
/* @orig main_rel 0x000F1E30 */
static void ghost_sel_unset(s32 index) {
    u32 bit;
    u32* word = ghost_sel_word(index, &bit);

    *word &= ~bit;
}

/* Toggles the choice of ghost `index`. */
/* @orig main_rel 0x000F1ED0 */
static void ghost_sel_toggle(s32 index) {
    u32 bit;
    u32* word = ghost_sel_word(index, &bit);

    *word ^= bit;
}

/* Non-zero (the bit) if ghost `index` is chosen. */
/* @orig main_rel 0x000F1F74 */
static u32 ghost_sel_test(s32 index) {
    u32 bit;
    u32* word = ghost_sel_word(index, &bit);

    return *word & bit;
}

/* The byte of GameProgress.staff_ghost_flags of the staff ghost of `course` (inlined in each ghost_staff_*). */
static inline u8* ghost_staff_flags(s16 course) {
    s16 cup;
    s16 index;

    sel_cup_find_course(course, &cup, &index);
    return &g_game_progress.staff_ghost_flags[(cup - 1) * GHOST_STAFF_COURSE_NUM + index];
}

/* game.c: the staff ghost of `course` was unlocked (the shop sells it). */
/* @orig main_rel 0x000F2008 */
void ghost_staff_set_available(s16 course) { *ghost_staff_flags(course) |= GHOST_STAFF_FLAG_AVAILABLE; }

/* game.c, spline.c: nonzero when the staff ghost of `course` is unlocked (sold in the shop). */
/* @orig main_rel 0x000F2060 */
s32 ghost_staff_is_available(s16 course) { return *ghost_staff_flags(course) & GHOST_STAFF_FLAG_AVAILABLE; }

/* spline.c: the shop no longer shows the staff ghost of `course` as new. */
/* @orig main_rel 0x000F20B4 */
void ghost_staff_set_seen(s16 course) { *ghost_staff_flags(course) |= GHOST_STAFF_FLAG_SEEN; }

/* spline.c: nonzero when the staff ghost of `course` was seen in the shop (no longer shown as new). */
/* @orig main_rel 0x000F210C */
s32 ghost_staff_is_seen(s16 course) { return *ghost_staff_flags(course) & GHOST_STAFF_FLAG_SEEN; }

/* spline.c: the staff ghost of `course` was bought in the shop. */
/* @orig main_rel 0x000F2160 */
void ghost_staff_set_bought(s16 course) { *ghost_staff_flags(course) |= GHOST_STAFF_FLAG_BOUGHT; }

/* ghost.c, spline.c: nonzero when the staff ghost of `course` was bought (it can be chosen on the course menu). */
/* @orig main_rel 0x000F21B8 */
s32 ghost_staff_is_bought(s16 course) { return *ghost_staff_flags(course) & GHOST_STAFF_FLAG_BOUGHT; }

/* game.c: the staff ghost of `course` was beaten in the time attack. */
/* @orig main_rel 0x000F220C */
void ghost_staff_set_beaten(s16 course) {
    s16 cup;
    s16 index;
    s32 n;

    sel_cup_find_course(course, &cup, &index);
    n = (cup - 1) * GHOST_STAFF_COURSE_NUM + index;
    OSReport("cid: %d  rid: %d  array_num: %d\n", cup, index, n);
    g_game_progress.staff_ghost_flags[n] |= GHOST_STAFF_FLAG_BEATEN;
}

/* game.c, ghost.c: nonzero when the staff ghost's time on `course` was beaten. */
/* @orig main_rel 0x000F2280 */
s32 ghost_staff_is_beaten(s16 course) { return *ghost_staff_flags(course) & GHOST_STAFF_FLAG_BEATEN; }

/* game.c: the recording was too long to become a ghost (the "cannot record" message after the race). */
/* @orig main_rel 0x000F22D4 */
s32 ghost_is_rec_overflow(void) { return s_rec_overflow; }

/* customize toolkit.c: the machine of the staff ghost of `course`. */
/* @orig main_rel 0x000F22E4 */
s16 ghost_get_staff_machine(s16 course) {
    s16 cup;
    s16 index;

    sel_cup_find_course(course, &cup, &index);
    return (s16)s_staff_ghost_machines[cup - 1][index];
}

/* game.c: non-zero if `time` (packed min << 20 | sec << 12 | msec) is less than 10 seconds slower than the staff
 * ghost of `course` (the time attack then unlocks that staff ghost). */
/* @orig main_rel 0x000F2338 */
u8 ghost_is_near_staff_time(s16 course, u32 time) {
    s16 cup;
    s16 index;
    u32 staff;
    u32 min;
    u32 sec;
    u32 msec;

    sel_cup_find_course(course, &cup, &index);
    staff = s_staff_ghost_times[cup - 1][index];
    sec = ((staff >> 12) & 0xFF) + 10;
    min = (staff >> 20) & 0xFF;
    msec = staff & 0xFFF;
    if (sec > 60) {
        sec -= 60;
        min++;
    }
    if (((min << 20) | (sec << 12) | msec) > time) {
        return 1;
    }
    return 0;
}

/* game.c: the story ghost appears from the start again. */
/* @orig main_rel 0x000F23D8 */
void ghost_story_reset_frames(void) { s_story_ghost_frames = 0; }

/* Story mode: the story ghost at its first frame, fading in and rising from 3 to 5 seconds after the start
 * (its burners belong to s_ghost_cars[1]). */
/* @orig main_rel 0x000F23E8 */
void ghost_story_draw(void) {
    Quaternion rot;
    Mtx mtx;
    Vec pos;
    Car* car;
    f32 f;
    f32 rise;
    f32 fade;

    if (g_game_mode != MD_STORY || s_story_ghost == -1) {
        return;
    }
    spline_quat_squad(&rot, s_ghost_frame_num[0], s_ghost_time[0], s_ghost_rot[0], 0.0f);
    pos.x = spline_eval(s_ghost_frame_num[0], s_ghost_time[0], s_ghost_x[0], s_ghost_x_tan[0], 0.0f);
    pos.y = spline_eval(s_ghost_frame_num[0], s_ghost_time[0], s_ghost_y[0], s_ghost_y_tan[0], 0.0f);
    pos.z = spline_eval(s_ghost_frame_num[0], s_ghost_time[0], s_ghost_z[0], s_ghost_z_tan[0], 0.0f);
    if (s_story_ghost_frames > 180 && s_story_ghost_frames < 300) {
        f = (f32)(s_story_ghost_frames - 180) / 120.0f;
        fade = f * f;
        rise = f * 0.34f;
    } else if (s_story_ghost_frames >= 300) {
        rise = 0.34f;
        fade = 1.0f;
    } else {
        rise = 0.0f;
        fade = rise;
    }
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    avdisp_set_blend_factors(GX_BL_SRCALPHA, GX_BL_ONE);
    mathutil_mtxA_from_quat(&rot);
    mathutil_mtxA_to_mtx(mtx);
    car = &s_ghost_cars[1];
    car->pos.y = pos.y;
    car->pos.x = pos.x;
    car->pos.y = car->pos.y + rise;
    car->pos.z = pos.z;
    mathutil_mtxA_from_translate(&car->pos);
    mathutil_mtxA_to_mtx(car->body_mtx);
    car->throttle_level = 5.0f * fade;
    car->input_accel = 2.5f * fade;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&pos);
    mathutil_mtxA_translate_xyz(0.0f, rise, 0.0f);
    mathutil_mtxA_mult_right(mtx);
    ghost_port_interp_story_tag(&pos, rise, mtx); /* port: frame interpolation (docs/FRAMERATE.md) */
    gxutil_load_mtxa();
    objput_set_alpha(0.5f * fade);
    objput_draw_model(s_ghost_models[0]->gmas[0].part_models[0]);
    objput_set_alpha(1.0f);
    GXPortInterpObjectEnd(); /* port: (ghost_port_interp_story_tag) */
    avdisp_reset_blend_factors();
    if (s_story_ghost_frames == 0) {
        car->index = -2;
        if (s_ghost_models[0] != NULL) {
            car->machine = s_ghost_models[0]->machine;
        }
        car->flags = CAR_FLAG_STARTED;
        car->pos = pos;
        mathutil_mtxA_from_identity();
        mathutil_mtxA_to_mtx(car->orientation);
        car->camera_index = 0;
        car->throttle_level = 5.0f;
        car->input_accel = 2.5f;
        mathutil_mtxA_from_translate(&pos);
        mathutil_mtxA_to_mtx(car->body_mtx);
        burner_set_fade(0.3f);
        burner_create_car(car, &s_ghost_models[0]->fmi);
        burner_set_fade(0.0f);
    }
    s_story_ghost_frames++;
}

/* spline.c: the staff ghost's time (packed min << 20 | sec << 12 | msec) of course `course` of cup `cup`
 * (1..5), 0 for none. */
/* @orig main_rel 0x000F2740 */
u32 ghost_get_staff_time(u32 cup, u32 course) {
    if (cup >= GHOST_STAFF_CUP_NUM + 1) {
        return 0;
    }
    if (course >= GHOST_STAFF_COURSE_NUM) {
        return 0;
    }
    /* port: spline.c's progress_reset asks for cup 0; the console then reads the row in front of the
     * table, the last row of s_staff_ghost_machines (small numbers: the times come out as 0'00"0xx). */
    if (cup == 0) {
        return s_staff_ghost_machines[GHOST_STAFF_CUP_NUM - 1][course];
    }
    return s_staff_ghost_times[cup - 1][course];
}
