/* _prolog.c - main.rel main.c (funcdb unit "_prolog", plus the module entry _prolog = main_prolog,
 * the start-up and main loop): start-up buffers, the car data (game/cardata.lz) and language files,
 * the mode / submode state machine, the controller input (reading, steering wheels, stick gate
 * calibration, button assignment, key repeat), a few timers, the event lists and the heap /
 * allocation wrappers. */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include <float.h>
#include "dolphin/si.h"
#include "dolphin/card.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/load.h"
#include "main/replay.h"
#include "main/sel_static_disp.h"
#include "main/som.h"
#include "dol/avfile.h"
#include "dol/main.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/objput.h"
#include "main/reset.h"
#include "main/alloc.h"
#include "main/font.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/sound.h"
#include "dol/screen.h"
#include "dol/screen2d.h"
#include "dol/mathutil_ext.h"
#include "main/driver.h"
#include "main/accessory.h"
#include "main/spline.h"
#include "dol/lcmem.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "main/bg_cas.h"
#include "main/ranking.h"
#include "main/screen_effect.h"
#include "main/background.h"
#include "main/face.h"
#include "main/camera.h"
#include "main/game_c.h"
#include "main/ghost.h"
#include "main/bg_win.h"
#include "main/enemy_ctrl.h"
/* clang-format on */

/* ------------------------------------------------------------------------------------------------
 * Data
 * --------------------------------------------------------------------------------------------- */

/* A block reserved at the bottom of the arena at start-up (main_reserve_buffers). */
typedef struct BufferReservation {
    /* 0x00 */ void** ptr; /* receives the block's address */
    /* 0x04 */ u32 size;
} BufferReservation; /* size = 0x8 (console) */

/* One mode: its functions are called by mode_update. */
typedef void (*ModeFunc)(void);
typedef struct ModeEntry {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ ModeFunc init;   /* on entering the mode */
    /* 0x24 */ ModeFunc update; /* every frame, before the submode */
    /* 0x28 */ ModeFunc draw;   /* every frame, after the submode */
    /* 0x2C */ ModeFunc exit;   /* on leaving the mode */
} ModeEntry;                    /* size = 0x30 (console) */

/* One submode. */
typedef struct SubmodeEntry {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ ModeFunc init;
    /* 0x24 */ ModeFunc update;
    /* 0x28 */ ModeFunc exit;
} SubmodeEntry; /* size = 0x2C (console) */

/* Size of game/cardata.lz once decompressed, and its layout. */
#define CARDATA_SIZE 0x6000
#define CARDATA_RECORD_SIZE 0xB4
#define CARDATA_MACHINE_NAMES 0x1CE0 /* the machine names, in reverse record order */
#define CARDATA_PARTS 0x1F04         /* CARDATA_PART_CATEGORY_NUM x CARDATA_PART_NUM records */
#define CARDATA_PART_NAME 0x53C0     /* the name all part records get */
/* Bytes below the car data main_load_car_data lends the loader as work buffer. */
#define CARDATA_WORK_SIZE 0x2000

/* Pedal travel 0..255 -> 0..100 (lbl_1_rodata_9C). */
#define PAD_PEDAL_SCALE (100.0f / 255.0f)
/* Trigger travel 16..200 -> 0..100. */
#define PAD_TRIGGER_MIN 16
#define PAD_TRIGGER_RANGE 184
#define PAD_TRIGGER_SCALE (100.0f / 184.0f)

/* g_main_unk_0 (g_main_unk_0) */
u32 g_main_unk_0 = 0x800000;

/* s_buffer_reservations */
static BufferReservation s_buffer_reservations[2] = {
    {&g_load_buffer, 0x1E000},
    {&g_main_work_buffer, 0x18000},
};

/* gap_04_00000216_data with the strings lbl_1_data_18..lbl_1_data_210 */
const char* const g_link_state_names[45] = {
    "NON",
    "MASTER RECV",
    "MASTER SEND",
    "SLAVE SEND",
    "SLAVE RECV",
    "INIT",
    "TEST",
    "TESTEND",
    "SETUP",
    "SETUP_DONE",
    "SETUP_COUNTER",
    "SETUP_CNT_DONE",
    "UNLINK",
    "COIN",
    "ENTRY_WAIT",
    "CHALLENGER",
    "CHALLENGER_OK",
    "ENTRY",
    "ENTRY_OK",
    "SINGLECHECK",
    "SINGLECHECK_OK",
    "COURSE",
    "COURSE_OK",
    "COURSE_DATA",
    "COURSE_DATA_OK",
    "MACHINE",
    "MACHINE_OK",
    "CONFIG",
    "CONFIG_OK",
    "COUNTERADJUST",
    "LINKWAIT",
    "LINKWAITOK",
    "LINKSEL",
    "LINKDELIVERYSTART",
    "LINKDELIVERY",
    "LINKDELIVERYOK",
    "LINKSELOK",
    "COURSEVIEW",
    "COURSEVIEW_OK",
    "LINKREQ",
    "LINKSTANDBY",
    "LINKOK",
    "LINK",
    "PAUSE",
    "ERROR",
};

/* g_pilot_codes with the strings lbl_1_data_2CC..lbl_1_data_36C */
const char* const g_pilot_codes[MAIN_PILOT_NUM] = {
    "DBN", "MTG", "JSM", "DSW", "BAB", "SGR", "PCO", "CFL", "OCT", "EAD", "JMC", "BLY", "KAL", "ZDA",
    "JLV", "BRX", "SKL", "AGS", "BST", "LEO", "SAR", "MAR", "GaS", "SNE", "MCH", "BFL", "JTK", "DRQ",
    "RBS", "DCL", "BSD", "DGE", "DBY", "DSG", "SPD", "DGR", "PRI", "LIL", "PJ",  "QQQ", "PEX",
};

/* g_story_chapter_mask + 0x38 (inside the dtk object g_story_chapter_mask): the language file, its first two
 * letters replaced by the language code ("en", "ja") before it is loaded. */
static char s_lang_file_name[] = "ja.gmo";

/* gap_04_00002A88_data with the strings lbl_1_data_2A40..lbl_1_data_2A84 */
const char* const g_race_event_names[8] = {
    "OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT", "SIDEBYSIDE", "START", "GOAL", "LAP",
};

/* The gate of a stick before calibration (an octagon). */
#define PAD_GATE_DEFAULT {{75, 0}, {53, 53}, {0, 75}, {-53, 53}, {-75, 0}, {-53, -53}, {0, -75}, {53, -53}}

s8 g_pad_gate[2][PAD_MAX_CONTROLLERS][PAD_GATE_POINTS][2] = {
    {PAD_GATE_DEFAULT, PAD_GATE_DEFAULT, PAD_GATE_DEFAULT, PAD_GATE_DEFAULT},
    {PAD_GATE_DEFAULT, PAD_GATE_DEFAULT, PAD_GATE_DEFAULT, PAD_GATE_DEFAULT},
};
u8 g_pad_deadzone[2][PAD_MAX_CONTROLLERS][2] = {
    {{8, 8}, {8, 8}, {8, 8}, {8, 8}},
    {{8, 8}, {8, 8}, {8, 8}, {8, 8}},
};
u8 g_pad_wheel_range[PAD_MAX_CONTROLLERS][2] = {{120, 120}, {120, 120}, {120, 120}, {120, 120}};
u8 g_pad_wheel_deadzone[PAD_MAX_CONTROLLERS][2] = {{6, 6}, {6, 6}, {6, 6}, {6, 6}};
u8 g_pad_ax_controls[PAD_MAX_CONTROLLERS] = {1, 1, 1, 1};
/* s_pad_read_done (s_pad_read_done): set by every pad_read, cleared by pad_poll_buttons. */
static u8 s_pad_read_done = TRUE;
/* s_pad_wheel_handle (s_pad_wheel_handle): handle of the steering wheel in each port (main.dol
 * 0x8006B294), -1: none. */
static s32 s_pad_wheel_handle[PAD_MAX_CONTROLLERS] = {-1, -1, -1, -1};
/* s_pad_kind (s_pad_kind): PAD_KIND_* of each port. */
static u8 s_pad_kind[PAD_MAX_CONTROLLERS] = {PAD_KIND_CONTROLLER, PAD_KIND_CONTROLLER, PAD_KIND_CONTROLLER,
                                             PAD_KIND_CONTROLLER};

/* s_pad_gate_ideal (s_pad_gate_ideal): where the points of a calibrated gate end up. */
static const s8 s_pad_gate_ideal[PAD_GATE_POINTS][2] = {
    {108, 0}, {108, 108}, {0, 108}, {-108, 108}, {-108, 0}, {-108, -108}, {0, -108}, {108, -108},
};

/* lbl_1_rodata_80 (inside the dtk object s_pad_gate_ideal): the assignment of PAD_KIND_FIXED. */
static const PadConfig s_pad_config_fixed = {
    PAD_AXIS_STICK_X,
    0x0004 /* B / A */,
    PAD_AXIS_STICK_Y,
    PAD_AXIS_NONE,
    PAD_TRIGGER_R_ANALOG << PAD_SPEC_DIR_SHIFT,
    PAD_TRIGGER_L_ANALOG << PAD_SPEC_DIR_SHIFT,
    PAD_SPEC_NONE,
    PAD_SPEC_NONE,
    PAD_BUTTON_Y,
};

/* s_pad_axis_pairs (s_pad_axis_pairs): the button pairs of PAD_AXIS_PAIRS ("-" button, "+" button),
 * as bit numbers counted from the most significant bit of a word (31: PAD_BUTTON_LEFT). */
static const u8 s_pad_axis_pairs[4][2] = {
    {31, 30}, /* LEFT, RIGHT */
    {29, 28}, /* DOWN, UP */
    {22, 23}, /* B, A */
    {20, 21}, /* Y, X */
};

/* lbl_1_rodata_CC (inside the dtk object s_pad_axis_pairs): the inputs of PadConfig.dir: source (1:
 * PadButtons.held, 0: PadButtons.stick), "-" bit, "+" bit (bit numbers as above). */
static const u8 s_pad_dir_triples[10][3] = {
    {1, 31, 30}, /* LEFT, RIGHT */
    {1, 29, 28}, /* DOWN, UP */
    {1, 22, 23}, /* B, A */
    {1, 20, 21}, /* Y, X */
    {0, 31, 30}, /* stick left, right */
    {0, 29, 28}, /* stick down, up */
    {0, 27, 26}, /* C stick left, right */
    {0, 25, 24}, /* C stick down, up */
    {0, 23, 22}, /* trigger L, trigger R */
    {0, 20, 21}, /* analog B, analog A */
};

/* g_pad_config_default (g_pad_config_default): the default assignment of every port (pad_reset_config;
 * the option module takes its address too). */
const PadConfigSet g_pad_config_default = {
    {PAD_AXIS_STICK_X, PAD_AXIS_TRIGGERS, PAD_AXIS_STICK_Y, 0x0002 /* DOWN / UP */, PAD_BUTTON_A, PAD_BUTTON_B,
     PAD_BUTTON_X, PAD_TRIGGER_Z, PAD_BUTTON_Y},
    {PAD_AXIS_STICK_X, PAD_AXIS_TRIGGERS, 0x0002 /* DOWN / UP */, 0x0001 /* LEFT / RIGHT */, PAD_BUTTON_A, PAD_BUTTON_B,
     PAD_SPEC_NONE, PAD_SPEC_NONE, PAD_BUTTON_Y},
    {PAD_AXIS_STICK_X, PAD_AXIS_TRIGGERS, 0x0002 /* DOWN / UP */, 0x0008 /* Y / X */,
     PAD_ANALOG_A << PAD_SPEC_DIR_SHIFT, PAD_ANALOG_B << PAD_SPEC_DIR_SHIFT, PAD_SPEC_NONE, PAD_SPEC_NONE,
     PAD_BUTTON_A},
};

/* g_main_frame_vsyncs (g_main_frame_vsyncs) */
u32 g_main_frame_vsyncs;
/* g_main_measured_usec (g_main_measured_usec) */
u32 g_main_measured_usec;
/* g_main_fifo_free (lbl_1_bss_8, in the dtk object g_main_measured_usec): bytes of the CPU FIFO the
 * last frame left free (MAIN_GX_FIFO_SIZE minus what main.dol 0x8006FFBC reports used); only written. */
u32 g_main_fifo_free;
/* g_main_work_buffer (g_main_work_buffer) */
void* g_main_work_buffer;
/* s_main_card_disk_id (lbl_1_bss_10, lbl_1_bss_30, in the dtk object g_main_work_buffer): the game
 * code and maker code main_prolog gives each memory card slot (the disc's ID with maker code "8P"). */
static DVDDiskID s_main_card_disk_id[2];
/* s_main_retrace_count (lbl_1_bss_50, in the dtk object g_main_work_buffer): the retrace count of the
 * end of the last frame (main_rel 0xA8DC4). */
static u32 s_main_retrace_count;
/* g_main_frame_interval (g_main_frame_interval) */
s32 g_main_frame_interval;
/* g_main_state (g_main_state) */
MainState g_main_state;
/* s_main_gp_metric (lbl_1_bss_78, lbl_1_bss_7C, in the dtk object g_main_state): the two GP
 * performance counters, read every frame (GXReadGPMetric) and not used. The 4 bytes after them
 * (lbl_1_bss_80) are not referenced. */
static u32 s_main_gp_metric[2];
/* g_submode_timer (g_submode_timer, first word of the dtk object; the byte after it is g_submode_cursor,
 * main/rel_data.c) */
s32 g_submode_timer;
/* g_load_buffer (g_load_buffer) */
void* g_load_buffer;

/* g_game_mode..g_game_mode_draw_early */
s16 g_game_mode;
s16 g_game_submode;
s16 g_game_prev_mode;
s16 g_game_prev_submode;
s16 g_game_next_mode;
s16 g_game_next_submode;
s32 g_game_mode_draw_early;

/* s_pad_reset_mask (s_pad_reset_mask): ports (PAD_CHAN0_BIT >> chan) to PADReset. */
static u32 s_pad_reset_mask;
/* s_pad_recalibrate_mask (lbl_1_bss_97C, in the dtk object s_pad_reset_mask): ports to
 * PADRecalibrate (the ones PADReset accepted). */
static u32 s_pad_recalibrate_mask;
u32 g_pad_type[PAD_MAX_CONTROLLERS];
/* s_pad_extra_buttons (s_pad_extra_buttons): buttons seen by pad_poll_buttons, added to the next
 * pad_read. */
static u16 s_pad_extra_buttons[PAD_MAX_CONTROLLERS];
/* s_pad_status (lbl_1_bss_998, in the dtk object s_pad_extra_buttons): the PADStatus of each port after
 * PADClampCircle. */
static PADStatus s_pad_status[PAD_MAX_CONTROLLERS];
PADStatus g_pad_status_raw[PAD_MAX_CONTROLLERS];
PadButtons g_pad_buttons[PAD_MAX_CONTROLLERS];
PadAnalog g_pad_analog[PAD_MAX_CONTROLLERS];
PadControl g_pad_control[PAD_MAX_CONTROLLERS];
PadConfigSet g_pad_config[PAD_MAX_CONTROLLERS];
PadAnalogF g_pad_analog_f[PAD_MAX_CONTROLLERS];
PadControlF g_pad_control_f[PAD_MAX_CONTROLLERS];
u8 g_pad_control_pressed[PAD_MAX_CONTROLLERS];
/* lbl_1_bss_CC4 (in the dtk object g_pad_control_pressed): frames until the next key repeat of each button
 * (PadButtons.repeat). */
static u8 s_pad_repeat_wait[PAD_MAX_CONTROLLERS][13];
/* lbl_1_bss_CF8, lbl_1_bss_D28 (in the dtk object g_pad_control_pressed): frames until the next key repeat
 * of each stick direction (PadButtons.stick_repeat), and how far the stick was out then. */
static u8 s_pad_dir_repeat_wait[PAD_MAX_CONTROLLERS][12];
static u8 s_pad_dir_repeat_level[PAD_MAX_CONTROLLERS][12];
PadButtons g_pad_buttons_all;
/* s_pad_poll_wait (lbl_1_bss_D6C, in the dtk object g_pad_buttons_all): calls of pad_poll_buttons
 * since the last pad_read. */
static u8 s_pad_poll_wait;

/* s_debug_enabled (s_debug_enabled): enables the debug flags below; nothing sets it. */
static u8 s_debug_enabled;
/* s_perf_timer_start (s_perf_timer_start): OSGetTick of perf_timer_start. */
static OSTick s_perf_timer_start[PERF_TIMER_NUM];
/* g_debug_frame_flag (g_debug_frame_flag), s_debug_mode_draw_flag (s_debug_mode_draw_flag): debug flags (only
 * written). */
u8 g_debug_frame_flag;
static u8 s_debug_mode_draw_flag;
/* s_debug_event_flag (s_debug_event_flag): debug flag (only written, debug_set_event_flag). */
static u8 s_debug_event_flag;

/* Events. s_event_level_name also holds strings of a debug listing of the lists that is not in the
 * program any more: "Event: Warning : no set event.\n", "\nEvent: regist function list\n",
 * "Event: Func<%s>\n", " -------- Level %02d --------\n", " Event Used: %d/%d\n", "%10.10s:%5d\n". */

/* Timer of perf_timer_start that event_run measures each event with. */
#define PERF_TIMER_EVENT 5

/* s_event_level_name (s_event_level_name + 0x18): name of the level heads. */
static const char* s_event_level_name = " -- Level Separator --";
/* s_event_run_list (s_event_run_list): the list whose event is being run (event_run, event_kill_all) or
 * killed (event_kill); NULL between runs. */
static EventList* s_event_run_list;
/* s_event_list (s_event_list): the current list (event_set_list). */
static EventList* s_event_list;
/* s_event_group (s_event_group; the next 4 bytes are unused): group bits of the events added from
 * now on. */
static u32 s_event_group;

/* Heaps. lbl_1_bss_DB8..DBF (the start of the block the code addresses these through) are not used. */

/* s_heap_saved (s_heap_saved): the heap alloc_use_*_heap replaced, -1: none. */
static s32 s_heap_saved = -1;
/* s_heap_game (s_heap_game): the heap of the scene, made anew by alloc_reset_game_heap from the
 * rest of the arena; -1 before. */
static s32 s_heap_game;
/* s_heap_resident (s_heap_resident): the first heap of the arena (ALLOC_RESIDENT_HEAP_SIZE bytes),
 * made at start-up and kept. */
static s32 s_heap_resident;
/* s_heap_arena (lbl_1_bss_DC8, inside the dtk object s_heap_resident): the arena after the heap
 * descriptors (heap_init_alloc); the resident heap starts here. */
static void* s_heap_arena;
/* g_free_delay_list (g_free_delay_list) */
FreeDelayEntry g_free_delay_list[FREE_DELAY_NUM + 1];

CarParam g_car_machine_params[CARDATA_MACHINE_NUM];
CarParam g_car_part_params[CARDATA_PART_CATEGORY_NUM][CARDATA_PART_NUM];

static void errordisp_init(void);
static void errordisp_update(void);
static void errordisp_exit(void);
static void errordisp_draw(void);
static void mode_on_change(void);
static void pad_read(PADStatus* pads);
static void pad_get_dirs(const PADStatus* status, u16 prev, u16* dirs);
static u8 pad_get_analog_input(const PadButtons* buttons, const PadAnalogValues* analog, u32 spec);
static s8 pad_get_axis_input(const PadButtons* buttons, const PadAnalogValues* analog, u16 spec, s8 prev);
static void pad_update_controls(PadAnalogValues* out);
static void pad_update_repeat(void);
static void event_level_separator(void* arg);
static void event_free(EventList* list, Event* ev);
static void event_free_current(void);

/* s_mode_table */
static const ModeEntry s_mode_table[MD_NUM] = {
    [MD_ADV] = {"MD_ADV", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_SEL] = {"MD_SEL", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_GAME] = {"MD_GAME", game_init, game_update, game_draw, game_exit},
    [MD_OPTION] = {"MD_OPTION", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_TEST] = {"MD_TEST", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_CUSTOMIZE] = {"MD_CUSTOMIZE", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_CARCOLCHG] = {"MD_CARCOLCHG", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_ACSETUP] = {"MD_ACSETUP", acsetup_init, acsetup_update, acsetup_draw, acsetup_exit},
    [MD_MOVIE] = {"MD_MOVIE", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_STORY] = {"MD_STORY", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_TITLE] = {"MD_TITLE", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_TESTMODE] = {"MD_TESTMODE", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_REPLAY] = {"MD_REPLAY", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_PILOTPOINT] = {"MD_PILOTPOINT", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_WINNING] = {"MD_WINNING", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_PROFILE] = {"MD_PROFILE", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_INTERVIEW] = {"MD_INTERVIEW", module_mode_init, module_mode_update, module_mode_run_tasks, module_mode_exit},
    [MD_ERRORDISP] = {"MD_ERRORDISP", errordisp_init, errordisp_update, errordisp_draw, errordisp_exit},
};

/* s_submode_table */
static const SubmodeEntry s_submode_table[SMD_NUM] = {
    [SMD_ADV_TOP] = {"SMD_ADV_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_PROG] = {"SMD_ADV_PROG", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_ADV_LOGO] = {"SMD_ADV_LOGO", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_ADV_DEMO] = {"SMD_ADV_DEMO", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_ADV_MEMCARD] = {"SMD_ADV_MEMCARD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_ADV_DMY2] = {"SMD_ADV_DMY2", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_DMY3] = {"SMD_ADV_DMY3", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_DMY4] = {"SMD_ADV_DMY4", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_DMY5] = {"SMD_ADV_DMY5", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_DMY6] = {"SMD_ADV_DMY6", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_DMY7] = {"SMD_ADV_DMY7", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_DMY8] = {"SMD_ADV_DMY8", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ADV_BOTTOM] = {"SMD_ADV_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_SEL_TOP] = {"SMD_SEL_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_SEL_MODE] = {"SMD_SEL_MODE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_COURSE] = {"SMD_SEL_COURSE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MACHINE] = {"SMD_SEL_MACHINE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_COM] = {"SMD_SEL_COM", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CONFIG] = {"SMD_SEL_CONFIG", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MAGCARD] = {"SMD_SEL_MAGCARD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CUST_LOAD] = {"SMD_SEL_CUST_LOAD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CHALLENGER_STANDBY] = {"SMD_SEL_CHALLENGER_STANDBY", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CHALLENGER_WAIT] = {"SMD_SEL_CHALLENGER_WAIT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MAGCARD_BUY] = {"SMD_SEL_MAGCARD_BUY", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MAG_NAME_INPUT] = {"SMD_SEL_MAG_NAME_INPUT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MAGCARD_DATA] = {"SMD_SEL_MAGCARD_DATA", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CAUTION] = {"SMD_SEL_CAUTION", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MEMCARD_CHECK] = {"SMD_SEL_MEMCARD_CHECK", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_GAMEDATA_LOAD] = {"SMD_SEL_GAMEDATA_LOAD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CUSTDATA_LOAD] = {"SMD_SEL_CUSTDATA_LOAD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_MAGCARD_SUCCEED] = {"SMD_SEL_MAGCARD_SUCCEED", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_CARD_ALL] = {"SMD_SEL_CARD_ALL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_SINGLECHECK] = {"SMD_SEL_SINGLECHECK", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_RECORD] = {"SMD_SEL_RECORD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_START_YOUR_ENGINE] = {"SMD_SEL_START_YOUR_ENGINE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_SEL_BOTTOM] = {"SMD_SEL_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_GAME_TOP] = {"SMD_GAME_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_GAME_COURSE_INTRO] = {"SMD_GAME_COURSE_INTRO", game_course_intro_init, game_course_intro_update, game_course_intro_exit},
    [SMD_GAME_CUSTOMIZE] = {"SMD_GAME_CUSTOMIZE", game_customize_init, game_customize_update, game_customize_exit},
    [SMD_GAME_COURSE_VIEW] = {"SMD_GAME_COURSE_VIEW", game_course_view_init, game_course_view_update, game_course_view_exit},
    [SMD_GAME_RACE_START] = {"SMD_GAME_RACE_START", game_race_start_init, game_race_start_update, game_race_start_exit},
    [SMD_GAME_RACE] = {"SMD_GAME_RACE", game_race_init, game_race_update, game_race_exit},
    [SMD_GAME_RACE_RESULT] = {"SMD_GAME_RACE_RESULT", game_race_result_init, game_race_result_update, game_race_result_exit},
    [SMD_GAME_FAIL_RESULT] = {"SMD_GAME_FAIL_RESULT", game_fail_result_init, game_fail_result_update, game_fail_result_exit},
    [SMD_GAME_PILOTPOINT] = {"SMD_GAME_PILOTPOINT", game_pilotpoint_init, game_pilotpoint_update, game_pilotpoint_exit},
    [SMD_GAME_OVER] = {"SMD_GAME_OVER", game_over_init, game_over_update, game_over_exit},
    [SMD_GAME_TICKET] = {"SMD_GAME_TICKET", game_ticket_init, game_ticket_update, game_ticket_exit},
    [SMD_GAME_DMY2] = {"SMD_GAME_DMY2", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_GAME_DMY3] = {"SMD_GAME_DMY3", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_GAME_DMY4] = {"SMD_GAME_DMY4", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_GAME_BOTTOM] = {"SMD_GAME_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_TOP] = {"SMD_TEST_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_MENU] = {"SMD_TEST_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_INPUT] = {"SMD_TEST_INPUT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_DIP] = {"SMD_TEST_DIP", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_MOTION] = {"SMD_TEST_MOTION", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_BITMAP] = {"SMD_TEST_BITMAP", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_ARAMFONT] = {"SMD_TEST_ARAMFONT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_STGCHK] = {"SMD_TEST_STGCHK", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_CARCHK] = {"SMD_TEST_CARCHK", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_MODEL] = {"SMD_TEST_MODEL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_SOUND] = {"SMD_TEST_SOUND", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_PHYS] = {"SMD_TEST_PHYS", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_CLOTH] = {"SMD_TEST_CLOTH", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_PARTS] = {"SMD_TEST_PARTS", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_NAME_ENTRY] = {"SMD_TEST_NAME_ENTRY", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_RUN] = {"SMD_TEST_RUN", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TEST_DMY2] = {"SMD_TEST_DMY2", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_DMY3] = {"SMD_TEST_DMY3", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_DMY4] = {"SMD_TEST_DMY4", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_DMY5] = {"SMD_TEST_DMY5", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_DMY6] = {"SMD_TEST_DMY6", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_DMY7] = {"SMD_TEST_DMY7", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TEST_BOTTOM] = {"SMD_TEST_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_TOP] = {"SMD_OPTION_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_MENU] = {"SMD_OPTION_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_SAVE_WAIT] = {"SMD_OPTION_SAVE_WAIT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_CTRL_MENU] = {"SMD_OPTION_CTRL_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_CARD_MENU] = {"SMD_OPTION_CARD_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_WIDE] = {"SMD_OPTION_WIDE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_CALIB] = {"SMD_OPTION_CALIB", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_RUMBLE] = {"SMD_OPTION_RUMBLE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_PCUST] = {"SMD_OPTION_PCUST", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_CARD_MANAGE] = {"SMD_OPTION_CARD_MANAGE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_CARD_GDATA] = {"SMD_OPTION_CARD_GDATA", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_OPTION_DMY1] = {"SMD_OPTION_DMY1", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_DMY2] = {"SMD_OPTION_DMY2", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_DMY3] = {"SMD_OPTION_DMY3", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_DMY4] = {"SMD_OPTION_DMY4", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_DMY5] = {"SMD_OPTION_DMY5", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_OPTION_BOTTOM] = {"SMD_OPTION_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_CUST_TOP] = {"SMD_CUST_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_CUST_MENU] = {"SMD_CUST_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_MEMCARD_SAVE] = {"SMD_CUST_MEMCARD_SAVE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_MEMCARD_LOAD] = {"SMD_CUST_MEMCARD_LOAD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_GARAGE] = {"SMD_CUST_GARAGE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_FZCAR_SEL] = {"SMD_CUST_FZCAR_SEL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_GARAGE_MENU] = {"SMD_CUST_GARAGE_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_EMB_TOPMENU] = {"SMD_CUST_EMB_TOPMENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_EMB_MENU] = {"SMD_CUST_EMB_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_EMB_MAKER] = {"SMD_CUST_EMB_MAKER", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_EMB_PRO] = {"SMD_CUST_EMB_PRO", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_EMB_MEM] = {"SMD_CUST_EMB_MEM", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_SHOP_MENU] = {"SMD_CUST_SHOP_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_PASTE] = {"SMD_CUST_PASTE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_MACHINE_NAME] = {"SMD_CUST_MACHINE_NAME", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_PILOT_SEL] = {"SMD_CUST_PILOT_SEL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_PARTS_CUST] = {"SMD_CUST_PARTS_CUST", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_COLCH_MENU] = {"SMD_CUST_COLCH_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_CAR_SHOP_MENU] = {"SMD_CUST_CAR_SHOP_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_SHOP_TOP] = {"SMD_CUST_SHOP_TOP", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_ITEM_SHOP] = {"SMD_CUST_ITEM_SHOP", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CUST_BOTTOM] = {"SMD_CUST_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_CARCOLCHG_TOP] = {"SMD_CARCOLCHG_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_CARCOLCHG_MENU] = {"SMD_CARCOLCHG_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_SELCAR] = {"SMD_CARCOLCHG_SELCAR", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_LOAD] = {"SMD_CARCOLCHG_LOAD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_SAVE] = {"SMD_CARCOLCHG_SAVE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_SELMATE] = {"SMD_CARCOLCHG_SELMATE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_CHGCOL] = {"SMD_CARCOLCHG_CHGCOL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_EZSEL] = {"SMD_CARCOLCHG_EZSEL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_CARCOLCHG_BOTTOM] = {"SMD_CARCOLCHG_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ACSETUP_TOP] = {"SMD_ACSETUP_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_ACSETUP_MOTOR] = {"SMD_ACSETUP_MOTOR", acsetup_motor_init, acsetup_motor_update, acsetup_motor_exit},
    [SMD_ACSETUP_COM] = {"SMD_ACSETUP_COM", acsetup_com_init, acsetup_com_update, acsetup_com_exit},
    [SMD_ACSETUP_MAGCARD] = {"SMD_ACSETUP_MAGCARD", acsetup_magcard_init, acsetup_magcard_update, acsetup_magcard_exit},
    [SMD_ACSETUP_DIMMCLEAR] = {"SMD_ACSETUP_DIMMCLEAR", acsetup_dimmclear_init, acsetup_dimmclear_update, acsetup_dimmclear_exit},
    [SMD_ACSETUP_CALIBRATION] = {"SMD_ACSETUP_CALIBRATION", acsetup_calibration_init, acsetup_calibration_update, acsetup_calibration_exit},
    [SMD_ACSETUP_BOTTOM] = {"SMD_ACSETUP_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_MOVIE_TOP] = {"SMD_MOVIE_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_MOVIE_TEST] = {"SMD_MOVIE_TEST", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_MOVIE_MPEG] = {"SMD_MOVIE_MPEG", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_MOVIE_BOTTOM] = {"SMD_MOVIE_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_STORY_TOP] = {"SMD_STORY_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_STORY_START] = {"SMD_STORY_START", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_SEL_SCN] = {"SMD_STORY_SEL_SCN", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_OPENING] = {"SMD_STORY_OPENING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_MISSION] = {"SMD_STORY_MISSION", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_CAR_SETTING] = {"SMD_STORY_CAR_SETTING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_RACE_START] = {"SMD_STORY_RACE_START", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_RACE] = {"SMD_STORY_RACE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_RACE_RESULT] = {"SMD_STORY_RACE_RESULT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_RACE_FALLOUT] = {"SMD_STORY_RACE_FALLOUT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_RACE_BROKEN] = {"SMD_STORY_RACE_BROKEN", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_NEXT] = {"SMD_STORY_NEXT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_FAIL] = {"SMD_STORY_FAIL", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_MOVIE] = {"SMD_STORY_MOVIE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_ENDING] = {"SMD_STORY_ENDING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_AFT_ENDING] = {"SMD_STORY_AFT_ENDING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_GAMEOVER] = {"SMD_STORY_GAMEOVER", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_STORY_DMY1] = {"SMD_STORY_DMY1", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_STORY_BOTTOM] = {"SMD_STORY_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TITLE_TOP] = {"SMD_TITLE_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_TITLE_PROG] = {"SMD_TITLE_PROG", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_MEMCARD] = {"SMD_TITLE_MEMCARD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_MAIN] = {"SMD_TITLE_MAIN", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_DEMO] = {"SMD_TITLE_DEMO", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_MENU] = {"SMD_TITLE_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_LOGO] = {"SMD_TITLE_LOGO", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_WARNING] = {"SMD_TITLE_WARNING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_OPERATION] = {"SMD_TITLE_OPERATION", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_RATING] = {"SMD_TITLE_RATING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_CARD] = {"SMD_TITLE_CARD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_RANKING] = {"SMD_TITLE_RANKING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_MOVIE] = {"SMD_TITLE_MOVIE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_TITLE_BOTTOM] = {"SMD_TITLE_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_REPLAY_TOP] = {"SMD_REPLAY_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_REPLAY_MENU] = {"SMD_REPLAY_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_REPLAY_WATCH] = {"SMD_REPLAY_WATCH", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_REPLAY_WAIT] = {"SMD_REPLAY_WAIT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_REPLAY_BOTTOM] = {"SMD_REPLAY_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_PP_TOP] = {"SMD_PP_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_PP_PREPARE] = {"SMD_PP_PREPARE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_RESULT_POINT] = {"SMD_PP_RESULT_POINT", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_GARAGE] = {"SMD_PP_GARAGE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_PASSWORD] = {"SMD_PP_PASSWORD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_MACHINE_GET] = {"SMD_PP_MACHINE_GET", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_MEMCARD] = {"SMD_PP_MEMCARD", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_GAMEOVER] = {"SMD_PP_GAMEOVER", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_DEST] = {"SMD_PP_DEST", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PP_DMY4] = {"SMD_PP_DMY4", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_PP_BOTTOM] = {"SMD_PP_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_WIN_TOP] = {"SMD_WIN_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_WIN_MENU] = {"SMD_WIN_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_WIN_WINNING] = {"SMD_WIN_WINNING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_WIN_INTERVIEW] = {"SMD_WIN_INTERVIEW", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_WIN_RUNNING] = {"SMD_WIN_RUNNING", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_WIN_PODIUM] = {"SMD_WIN_PODIUM", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_WIN_DEST] = {"SMD_WIN_DEST", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_WIN_BOTTOM] = {"SMD_WIN_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_PROFILE_TOP] = {"SMD_PROFILE_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_PROFILE_MENU] = {"SMD_PROFILE_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_DRIVER_PROFILE] = {"SMD_DRIVER_PROFILE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_MACHINE_PROFILE] = {"SMD_MACHINE_PROFILE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_MOVIE_PROFILE] = {"SMD_MOVIE_PROFILE", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_PROFILE_BOTTOM] = {"SMD_PROFILE_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_INT_TOP] = {"SMD_INT_TOP", submode_error_init, submode_error_update, submode_error_exit},
    [SMD_INT_MENU] = {"SMD_INT_MENU", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_INT_INTERVIEW] = {"SMD_INT_INTERVIEW", module_submode_init, module_submode_update, module_submode_exit},
    [SMD_INT_BOTTOM] = {"SMD_INT_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
};

/* ------------------------------------------------------------------------------------------------
 * Main loop helpers and start-up
 * --------------------------------------------------------------------------------------------- */

/* Size of the CPU FIFO of the AV system (g_main_fifo_free). */
#define MAIN_GX_FIFO_SIZE 0xC0000u

/* The entry of main.rel (its module prolog): sets up the game's systems, then runs the main loop
 * forever. One pass of the loop is one frame: the frame start, the controllers, the reset and disc
 * checks, the loader, the mode / submode update, the sound, the screen effects and 2D drawing, the
 * GX draw sync tokens of the three draw phases (reported when the GPU hangs), the end of the frame
 * (retrace wait and frame buffer flip) and the frame counters. */
/* @orig main_rel 0x00000000 */
void main_prolog(void) {
    u16 token_ordered; /* draw sync token after the ordered (sorted 2D) draws */
    u16 token_2d;      /* ... after the 2D layer */
    u16 token_last;    /* ... at the end of the frame */
    OSTick start;
    u32 retrace_count;

    prog_set_perspective(55.0f, prog_get_aspect(), 0.1f, 90000.0f);
    mathutil_set_screen_size(640.0f, 480.0f);
    main_reserve_buffers();
    retrace_init();
    dvderr_set_wait_func(reset_check);
    dvderr_set_skip_func(memcard_is_writing);
    dvderr_set_begin_func(main_dvderr_begin);
    dvderr_set_end_func(main_dvderr_end);
    memcard_init();
    g_rand_seed = 1;
    g_frame_counter = 0;
    g_frame_counter_b = 0;
    g_rand_seed = OSGetTick() ^ 0xCAE87FB5u;
    sound_aram_init();
    pad_init();
    font_aram_init();
    font_init();
    bitmap_init();
    sprite_obj_clear_all();
    screfc_init();
    debug_window_init();
    print_set_color(0xFF);
    prog_check_at_boot();
    g_submode_frame_count = 0;
    g_main_data_unk_66C4 = 0;
    g_frame_counter_c = 0;
    g_frame_counter_b = 0;
    g_frame_counter = 0;
    g_main_loop_count = 0;
    mode_init();
    g_game_next_mode = MD_TITLE;
    main_init_race_setup(&g_race_setup);
    main_init_sel_tables();
    sprite_work_init(g_main_work_buffer, 0x18000);
    sprite_order_init(g_font_order_nodes, FONT_ORDER_NODE_NUM, 0.0f, 0.0f, 400.0f);
    objput_init();
    avdisp_set_ambient(0.4f, 0.4f, 0.4f);
    load_init();
    bg_peek_list_init();
    game_load_common_models();
    g_main_loop_count++;
    g_frame_counter++;
    g_frame_counter_b++;
    g_frame_counter_c++;
    g_submode_frame_count++;
    main_load_car_data();

    /* The memory card files are created with the maker code "8P" instead of the disc's. */
    if (g_memcard_boot_check != 0) {
        CARDInit();
    }
    if (g_memcard_boot_check != 0) {
        /* The console library keeps the pointers: these copies live in this function's frame,
         * which never ends (the port's CARDSetDiskID copies the ID). */
        DVDDiskID disk_id_0;
        DVDDiskID disk_id_1;

        mem_copy_fast(&s_main_card_disk_id[0], CARDGetDiskID(0), sizeof(DVDDiskID));
        s_main_card_disk_id[0].company[0] = '8';
        s_main_card_disk_id[0].company[1] = 'P';
        disk_id_0 = s_main_card_disk_id[0];
        CARDSetDiskID(0, &disk_id_0);
        mem_copy_fast(&s_main_card_disk_id[1], CARDGetDiskID(1), sizeof(DVDDiskID));
        s_main_card_disk_id[1].company[0] = '8';
        s_main_card_disk_id[1].company[1] = 'P';
        disk_id_1 = s_main_card_disk_id[1];
        CARDSetDiskID(1, &disk_id_1);
    }

    av_swap_buffers();
    s_main_retrace_count = retrace_get_count();
    g_main_skip_frame = FALSE;
    g_title_boot = TRUE;
    g_title_save_ready = FALSE;
    g_title_prog_done = FALSE;
    g_main_frame_interval = 1;
    av_set_frame_interval(1);
    switch (g_language) {
        case 0:
            main_load_lang_data("en");
            break;
        case 5:
        default:
            main_load_lang_data("ja");
            break;
    }
    mem_set_fast(&g_main_state, 0, sizeof(MainState));
    alloc_init_heaps();
    sound_init();
    game_reset_results();
    ghost_init();
    accessory_init();

    for (;;) {
        /* port: the ultrawide widening of this frame (docs/WIDESCREEN.md; nothing while the option is off) */
        prog_port_wide_frame();
        GXClearGPMetric();
        av_end_frame();
        debug_window_frame_begin();
        print_begin_frame();
        sprite_queue_clear();
        sprite_order_reset();
        dvderr_check();
        pad_update();
        if (g_memcard_boot_check != 0) {
            memcard_update();
        }
        reset_check();
        debug_frame_update();
        load_update();
        g_main_skip_frame = FALSE;
        /* port: the port's ultrawide option switches the game's own Wide Screen option on where the game may switch
         * it (docs/WIDESCREEN.md; nothing happens without the option's request) */
        prog_port_screen_mode_request();
        mode_update();
        sprite_order_draw();
        token_ordered = av_draw_sync();
        sound_update();
        if (!g_main_skip_frame) {
            screfc_capture(FALSE);
            screfc_draw();
            screfc_capture(TRUE);
        }
        if (!g_main_skip_frame && g_memcard_boot_check != 0) {
            memcard_draw();
        }
        /* port: tex_anim_get_work returns the address of bg_cas.c's work (lbl_1_bss_84450); its first word
         * is tested. */
        if (*(const s32*)tex_anim_get_work() != 0) {
            tex_anim_prolog_first_empty();
            tex_anim_prolog_second_empty();
        }
        if (!g_main_skip_frame) {
            stage_draw_map_screens();
        }
        sprite_obj_update_all();
        if (!g_main_skip_frame) {
            sprite_obj_draw_all();
        }
        sprite_queue_draw();
        screen2d_set_projection();
        screen2d_draw();
        token_2d = av_draw_sync();
        print_draw(0);
        sprite_queue_draw();
        debug_window_draw();
        debug_window_draw_late();
        if (g_prog_debug_overscan != 0) {
            prog_draw_overscan_lines();
        }
        if (hud_pixel_peek_is_enabled() != 0) {
            av_wait_draw_done();
            hud_pixel_peek_read();
            hud_pixel_peek_draw();
        }
        screen_reset_clear_color(g_game_next_mode != -1 || g_game_next_submode != -1);
        token_last = av_draw_sync();
        if (av_wait_draw_done() != 0) {
            /* The GPU did not finish the frame in time: report the draw tokens sent this frame and reset. */
            OSReport("Ord ID: %d\n2D ID: %d\nLast ID: %d\n", token_ordered, token_2d, token_last);
            reset_now();
        }
        alloc_free_delayed_update();
        bg_peek_read_all();
        start = OSGetTick();
        av_swap_buffers();
        GXReadGPMetric(&s_main_gp_metric[0], &s_main_gp_metric[1]);
        g_main_measured_usec = OSTicksToMicroseconds(OSGetTick() - start);
        g_main_fifo_free = MAIN_GX_FIFO_SIZE - (u32)av_get_fifo_used();
        retrace_count = retrace_get_count();
        g_main_frame_vsyncs = retrace_count - s_main_retrace_count;
        s_main_retrace_count = retrace_count;
        if (g_main_skip_frame) {
            continue;
        }
        g_main_loop_count++;
        if (game_is_race_over_dup() == 0) {
            g_frame_counter++;
            g_frame_counter_b++;
            g_frame_counter_c++;
        }
        g_submode_frame_count++;
    }
}

/* Hands the frame interval to main.dol (its frame wait waits that many retraces) and returns where
 * it is kept so that the caller can change it. */
/* @orig main_rel 0x00000634 */
s32* main_apply_frame_interval(void) {
    av_set_frame_interval(g_main_frame_interval);
    return &g_main_frame_interval;
}

/* Reserves the start-up buffers (s_buffer_reservations) at the bottom of the arena, each aligned to
 * 32 bytes. */
/* @orig main_rel 0x00000668 */
void main_reserve_buffers(void) {
    u8* lo;
    u8* next;

    lo = OSGetArenaLo();
    OSGetArenaHi();
    *s_buffer_reservations[0].ptr = lo;
    next = (u8*)(((uintptr_t)lo + s_buffer_reservations[0].size + 31) & ~(uintptr_t)31);
    *s_buffer_reservations[1].ptr = next;
    OSSetArenaLo((void*)(((uintptr_t)next + s_buffer_reservations[1].size + 31) & ~(uintptr_t)31));
}

/* Resets the race set-up record (g_race_setup) to its start-up values. */
/* @orig main_rel 0x000006D4 */
void main_init_race_setup(RaceSetup* setup) {
    mem_set_fast(setup, 0, sizeof(RaceSetup));
    setup->scene_work = NULL;
    mem_set_fast(setup->players, 0, sizeof(setup->players));
    setup->players[0].machine = -1;
    setup->slider[0] = 0;
    setup->players[1].machine = -1;
    setup->slider[1] = 0;
    setup->players[2].machine = -1;
    setup->slider[2] = 0;
    setup->players[3].machine = -1;
    setup->slider[3] = 0;
    setup->mode = RACE_SETUP_MODE_NONE;
    setup->last_mode = RACE_SETUP_MODE_NONE;
    setup->player_count = 1;
    setup->racer_count = 30;
    setup->race_class = RACE_SETUP_CLASS_NOVICE;
    setup->chosen_class = -1;
    setup->settings_row = SEL_RACE_SETTING_OK;
    setup->practice_cpu_count = 0;
    setup->vs_monitor_shows_map = 0;
    setup->vs_with_cpu = 0;
    setup->vs_handicap_on = 1;
    setup->vs_split_is_vertical = 1;
    setup->practice_restore_on = 1;
    setup->vs_restore_on = 1;
    setup->vs_laps = 3;
    setup->practice_laps = 0;
}

/* Fills sel_static_disp.c's sorted table and frees its slots. */
/* @orig main_rel 0x00000798 */
void main_init_sel_tables(void) {
    s16 i;

    sel_init_part_combo_keys(g_sel_sorted_table, SEL_SORTED_TABLE_NUM);
    mem_set_fast(g_sel_slots, 0, sizeof(g_sel_slots));
    for (i = 0; i < SEL_SLOT_NUM; i++) {
        g_sel_slots[i].key = -1;
    }
}

/* Loads the language file "<lang>.gmo" of the game directory to the top of the arena (rounded up
 * to 32 bytes) and hands it to bg_win.c (NULL if it does not exist). */
/* @orig main_rel 0x00000814 */
void main_load_lang_data(const char* lang) {
    LoadFile file;
    void* data;
    u32 size;

    s_lang_file_name[0] = lang[0];
    s_lang_file_name[1] = lang[1];
    avfile_change_dir("game");
    if (!load_open(s_lang_file_name, &file)) {
        data = NULL;
    } else {
        size = (load_get_length(&file) + 31) & ~31u;
        data = (u8*)OSGetArenaHi() - size;
        load_read(&file, data, (s32)size, 0);
        load_close(&file);
        OSSetArenaHi(data);
    }
    lang_set_catalog(data);
    avfile_change_dir("..");
}

/* Makes the language chosen in the options current and reloads the textures. */
/* @orig main_rel 0x000008D4 */
void main_apply_language(void) {
    g_language = g_language_request;
    bitmap_reload_all();
}

/* Microseconds the main loop's last pass spent swapping the buffers (av_swap_buffers, GXReadGPMetric).
 * Caller: bg_met_meteors_update. */
/* @orig main_rel 0x00000904 */
u32 main_get_measured_usec(void) { return g_main_measured_usec; }

/* Retraces counted from one pass of the main loop to the next, read at its end. Caller: bg_met_meteors_update. */
/* @orig main_rel 0x00000914 */
u32 main_get_frame_vsyncs(void) { return g_main_frame_vsyncs; }

/* MD_ERRORDISP: leaves the game mode's state and goes to SMD_GAME_TOP. */
/* @orig main_rel 0x00000924 */
static void errordisp_init(void) {
    g_game_next_submode = SMD_GAME_TOP;
    game_exit();
}

/* MD_ERRORDISP's update (s_mode_table): nothing; errordisp_init does the work. */
/* @orig main_rel 0x00000950 */
static void errordisp_update(void) {}

/* MD_ERRORDISP's exit (s_mode_table): nothing. */
/* @orig main_rel 0x00000954 */
static void errordisp_exit(void) {}

/* MD_ERRORDISP's draw (s_mode_table): nothing. */
/* @orig main_rel 0x00000958 */
static void errordisp_draw(void) {}

/* Converts one little-endian car data record into its native form (the name is set by the caller).
 * port: the original byte-swaps the words of the record in place (all but the bytes at 0x48) and
 * then stores the name pointer into its first word; natively the record has a different layout. */
static void car_param_convert(CarParam* dst, const u8* src) {
    union {
        u32 u;
        f32 f;
    } word;
    s32 i;

    for (i = 0; i < (s32)(sizeof(dst->stats) / sizeof(dst->stats[0])); i++) {
        word.u = (u32)src[4 + i * 4] | ((u32)src[5 + i * 4] << 8) | ((u32)src[6 + i * 4] << 16) |
                 ((u32)src[7 + i * 4] << 24);
        dst->stats[i] = word.f;
    }
    memcpy(dst->byte_params, src + 0x48, sizeof(dst->byte_params));
    for (i = 0; i < (s32)(sizeof(dst->view_and_points) / sizeof(dst->view_and_points[0])); i++) {
        word.u = (u32)src[0x4C + i * 4] | ((u32)src[0x4D + i * 4] << 8) | ((u32)src[0x4E + i * 4] << 16) |
                 ((u32)src[0x4F + i * 4] << 24);
        dst->view_and_points[i] = word.f;
    }
}

/* Loads game/cardata.lz (the machine and custom part parameters) below the top of the arena and
 * prepares its records. The file name is assembled at run time and wiped afterwards, the constants
 * come from bg_win.c's calc_mul_sub_add (a * b - c + d), and the console maps the data read-only at
 * 0x23800000: protection against modified machine data. */
/* @orig main_rel 0x0000095C */
void main_load_car_data(void) {
    char name[12];
    u8* buf;
    u32 size;
    const char* machine_name;
    const char* part_name;
    u8* category;
    s32 index;
    u32 i;
    u32 j;
    u32 k;

    name[0] = 'g';
    mem_set_fast(&name[1], 'a', 10);
    name[2] += 12;
    name[3] += 4;
    name[4] = '\0';
    avfile_change_dir(name); /* "game" */
    name[0] -= 4;
    name[2] += 5;
    name[3] -= 1;
    name[4] += 'a';
    name[5] += 19;
    name[7] -= 51;
    name[8] += 11;
    name[9] += 25;
    name[10] = '\0'; /* "cardata.lz" */
    size = (u32)calc_mul_sub_add(0x3C, 0x190, 0, 0x240);
    buf = (u8*)(((uintptr_t)OSGetArenaHi() - size) & ~(uintptr_t)0xFFF);
    if (som_read_file(name, buf, buf - CARDATA_WORK_SIZE) != 0) {
        OSSetArenaHi(buf);
        mem_set_fast(name, 0, sizeof(name));
        /* port: here the console maps the data read-only at 0x23800000 (mmu_map_range(
         * calc_mul_sub_add(0xE0, 0x280000, -0x6AC76E, 0x153892), buf, calc_mul_sub_add(0x3C, 0x190, 0, 0x240), 0,
         * 0, MMU_PP_READ_ONLY)); the rest of the program reads the records there. Natively the
         * records are converted into g_car_machine_params / g_car_part_params instead. */
        PORT_NOTE("car data: native records instead of a page-table mapping");
        /* console: calc_mul_sub_add(0x1CA, 0x140000, 0x645892, 0x1C5892) + 0x1CE0, the mapped address */
        machine_name = (const char*)buf + CARDATA_MACHINE_NAMES;
        for (i = 0; i < (u32)calc_mul_sub_add(10, 8, 0x36, 0xF); i++) {
            index = calc_mul_sub_add(3, 8, 4, 0x14) - (s32)i; /* the records from the last one down */
            car_param_convert(&g_car_machine_params[index], buf + index * CARDATA_RECORD_SIZE);
            g_car_machine_params[index].name = machine_name;
            machine_name += strlen(machine_name) + 1;
        }
        /* console: calc_mul_sub_add(0x1CA, 0x140000, 0x645892, 0x1C5892) + 0x53C0 */
        part_name = (const char*)buf + CARDATA_PART_NAME;
        for (k = 0; k < CARDATA_PART_CATEGORY_NUM; k++) {
            category = buf + CARDATA_PARTS + k * calc_mul_sub_add(6, 2, k + 7, k + 20) * CARDATA_RECORD_SIZE;
            for (j = 0; j < (u32)calc_mul_sub_add(2, 6, 7, 0x14); j++) {
                index = calc_mul_sub_add(10, 3, 8, 2) - (s32)j;
                car_param_convert(&g_car_part_params[k][index], category + index * CARDATA_RECORD_SIZE);
                g_car_part_params[k][index].name = part_name;
            }
        }
        DCFlushRange(buf, (u32)calc_mul_sub_add(0x3C, 0x190, 0, 0x240));
        /* port: mmu_set_read_only(buf, calc_mul_sub_add(0x3C, 0x190, 0, 0x240), TRUE) left out with the
         * mapping (see above). */
    }
    avfile_change_dir("..");
}

/* Called by main.dol while a disc error screen is shown (dvderr_set_begin_func). */
/* @orig main_rel 0x00000E34 */
void main_dvderr_begin(void) {
    s32 chan;

    sound_dvd_error_pause();
    rumble_stop_all();
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        wheel_ffb_reset(chan);
    }
}

/* Called by main.dol when the disc error screen ends (dvderr_set_end_func). */
/* @orig main_rel 0x00000E78 */
void main_dvderr_end(void) {
    sound_dvd_error_resume();
    pad_clear_extra_buttons();
}

/* ------------------------------------------------------------------------------------------------
 * Modes and submodes
 * --------------------------------------------------------------------------------------------- */

/* port: diagnostics (the session log of src/app; not in the original). */
const char* mode_get_name(s32 mode) {
    if (mode == -1) {
        return "-";
    }
    return (mode >= 0 && mode < MD_NUM) ? s_mode_table[mode].name : NULL;
}

/* The name of a submode for the diagnostics: "-" for -1, NULL outside 0 .. SMD_NUM - 1.
 * Callers: dev_wait_event, submode_name. */
const char* submode_get_name(s32 submode) {
    if (submode == -1) {
        return "-";
    }
    return (submode >= 0 && submode < SMD_NUM) ? s_submode_table[submode].name : NULL;
}

/* port: the comparison harness's (_prolog.h). */
const PADStatus* pad_get_main_read_buffer(void) {
    return s_pad_status;
}

/* No mode yet; the first one is MD_ADV (main.rel _prolog then asks for MD_TITLE). */
/* @orig main_rel 0x00000E9C */
void mode_init(void) {
    g_game_mode = -1;
    g_game_submode = -1;
    g_game_prev_mode = -1;
    g_game_prev_submode = -1;
    g_game_next_mode = MD_ADV;
    g_game_next_submode = -1;
    g_game_mode_draw_early = 0;
}

/* Runs the modes and submodes for one frame: carries out requested changes (exit of the old one,
 * init of the new one) and calls the update and draw functions. */
/* @orig main_rel 0x00000ECC */
void mode_update(void) {
    if (g_game_next_mode != -1) {
        if (g_game_submode != -1) {
            s_submode_table[g_game_submode].exit();
            g_game_prev_submode = g_game_submode;
        }
        if (g_game_mode != -1) {
            s_mode_table[g_game_mode].exit();
            g_game_prev_mode = g_game_mode;
        }
        g_game_submode = -1;
        g_game_mode = g_game_next_mode;
        g_game_next_mode = -1;
        g_game_mode_draw_early = 0;
        mode_on_change();
        s_mode_table[g_game_mode].init();
    } else if (g_game_next_submode != -1) {
        if (g_game_submode != -1) {
            s_submode_table[g_game_submode].exit();
            g_game_prev_submode = g_game_submode;
        }
        g_game_submode = g_game_next_submode;
        g_game_next_submode = -1;
        g_submode_frame_count = 0;
        sel_clear_stamps();
        s_submode_table[g_game_submode].init();
    }

    if (g_game_mode != -1) {
        s_mode_table[g_game_mode].update();
    }
    if (g_game_next_mode != -1) {
        /* the mode update asked for another mode: leave this one at once */
        if (g_game_submode != -1) {
            s_submode_table[g_game_submode].exit();
            g_game_prev_submode = g_game_submode;
        }
        if (g_game_mode != -1) {
            s_mode_table[g_game_mode].exit();
            g_game_prev_mode = g_game_mode;
        }
        debug_set_mode_draw_flag();
        debug_set_event_flag();
        g_game_mode = -1;
        g_game_submode = -1;
        return;
    }
    if (g_game_next_submode != -1) {
        if (g_game_submode != -1) {
            s_submode_table[g_game_submode].exit();
            g_game_prev_submode = g_game_submode;
        }
        g_game_submode = g_game_next_submode;
        g_game_next_submode = -1;
        g_submode_frame_count = 0;
        sel_clear_stamps();
        s_submode_table[g_game_submode].init();
    }

    if (g_game_submode != -1) {
        s_submode_table[g_game_submode].update();
    }
    if (g_game_mode_draw_early != 0) {
        debug_set_mode_draw_flag();
        s_mode_table[g_game_mode].draw();
    }
    if (g_game_submode != -1 && (g_game_next_submode != -1 || g_game_next_mode != -1)) {
        /* the submode update asked for a change: leave the submode (and the mode) now */
        s_submode_table[g_game_submode].exit();
        g_game_prev_submode = g_game_submode;
        g_game_submode = -1;
        if (g_game_next_mode != -1 && g_game_mode != -1) {
            s_mode_table[g_game_mode].exit();
            g_game_prev_mode = g_game_mode;
            g_game_mode = -1;
        }
        if (g_game_mode_draw_early == 0) {
            debug_set_mode_draw_flag();
            debug_set_event_flag();
        }
        return;
    }
    if (g_game_mode_draw_early == 0) {
        debug_set_mode_draw_flag();
        s_mode_table[g_game_mode].draw();
    }
}

/* Non-zero: mode_update calls the mode's draw right after the submode's update, also when that update asks for a
 * change (before the change is made); zero: at the end, and not at all on a frame whose submode update asks for a
 * change. mode_update sets 0 when a new mode starts. */
/* @orig main_rel 0x00001280 */
void mode_set_draw_early(s32 on) { g_game_mode_draw_early = on; }

/* Common work when a new mode starts. */
/* @orig main_rel 0x0000128C */
static void mode_on_change(void) {
    camera_set_wide_fov_mode(0);
    debug_window_mode_change();
}

/* Init of the submodes without a function of their own. */
/* @orig main_rel 0x000012B4 */
void submode_error_init(void) {
    OSReport("sub  mode: error %d:%s.\n", g_game_submode, s_submode_table[g_game_submode].name);
}

/* Update of the submodes without a function of their own: nothing. */
/* @orig main_rel 0x000012FC */
void submode_error_update(void) {}

/* Exit of the submodes without a function of their own: nothing. */
/* @orig main_rel 0x00001300 */
void submode_error_exit(void) {}

/* ------------------------------------------------------------------------------------------------
 * Controllers
 * --------------------------------------------------------------------------------------------- */

/* Reads the four ports into pads: PADRead, then steering wheels (main.dol 0x8006B294 / 0x8006B470)
 * converted to PADStatus, transfer errors replaced by the previous read's status (a cleared one when that
 * read had an error too), the buttons pad_poll_buttons saw added, and resets / recalibrations of ports that
 * were unplugged. */
/* @orig main_rel 0x00001304 */
static void pad_read(PADStatus* pads) {
    PADStatus prev[PAD_MAX_CONTROLLERS];
    PadInputRecord records[PAD_MAX_CONTROLLERS];
    s32 chan;
    u32 bits;
    s32 bit;
    BOOL recalibrated;
    u32 mask;

    mem_copy_fast(prev, pads, sizeof(prev));
    PADRead(pads);
    /* each port's device type (SIProbe) and kind; a steering wheel that is not open yet is opened */
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        g_pad_type[chan] = SIProbe(chan);
        switch (g_pad_type[chan]) {
            case SI_GC_CONTROLLER:
            case SI_GC_WAVEBIRD:
            case SI_GC_RECEIVER:
                if (s_pad_kind[chan] != PAD_KIND_CONTROLLER) {
                    s_pad_kind[chan] = PAD_KIND_CONTROLLER;
                }
                break;
            case SI_GC_STEERING:
                if (s_pad_wheel_handle[chan] == -1) {
                    steer_open(chan, &s_pad_wheel_handle[chan]);
                    wheel_ffb_open(s_pad_wheel_handle[chan], chan);
                    s_pad_kind[chan] = PAD_KIND_NONE;
                }
                break;
            case SI_ERROR_BUSY:
            case SI_ERROR_NO_RESPONSE:
            default:
                if (s_pad_kind[chan] != PAD_KIND_NONE) {
                    if (s_pad_wheel_handle[chan] != -1) {
                        wheel_ffb_close(chan);
                        s_pad_wheel_handle[chan] = -1;
                    }
                    s_pad_kind[chan] = PAD_KIND_NONE;
                }
                break;
        }
    }

    /* with a wheel open, the wheel readings (steer_read) replace the status of each port that has one; pedals give
     * analog A / B */
    if (s_pad_wheel_handle[0] != -1 || s_pad_wheel_handle[1] != -1 || s_pad_wheel_handle[2] != -1 ||
        s_pad_wheel_handle[3] != -1) {
        steer_read(records);
        for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
            if (records[chan].err == PAD_ERR_NO_CONTROLLER) {
                continue;
            }
            if (records[chan].flags & PAD_INPUT_FLAG_PEDALS) {
                s_pad_kind[chan] = PAD_KIND_WHEEL_PEDALS;
            } else {
                s_pad_kind[chan] = PAD_KIND_WHEEL;
            }
            pads[chan].button = records[chan].button;
            pads[chan].stickX = records[chan].steering;
            pads[chan].stickY = 0;
            pads[chan].substickX = 0;
            pads[chan].substickY = 0;
            pads[chan].triggerLeft = records[chan].left;
            pads[chan].triggerRight = records[chan].right;
            if (records[chan].flags & PAD_INPUT_FLAG_PEDALS) {
                pads[chan].analogA = (u8)(s32)(PAD_PEDAL_SCALE * (f32)records[chan].gas);
                pads[chan].analogB = (u8)(s32)(PAD_PEDAL_SCALE * (f32)records[chan].brake);
            } else {
                pads[chan].analogA = 0;
                pads[chan].analogB = 0;
            }
            pads[chan].err = PAD_ERR_NONE;
        }
    }

    /* a transfer error: the last read's status again, or a cleared one when that read had an error too */
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        if (pads[chan].err == PAD_ERR_TRANSFER) {
            if (prev[chan].err != PAD_ERR_NONE) {
                mem_set_fast(&pads[chan], 0, sizeof(PADStatus));
            } else {
                mem_copy_fast(&pads[chan], &prev[chan], sizeof(PADStatus));
            }
        }
    }
    s_pad_read_done = TRUE;

    /* the buttons pad_poll_buttons saw are added; ports without a controller are queued for PADReset */
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        pads[chan].button |= s_pad_extra_buttons[chan];
        s_pad_extra_buttons[chan] = 0;
    }
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        if (pads[chan].err == PAD_ERR_NO_CONTROLLER) {
            s_pad_reset_mask |= PAD_CHAN0_BIT >> chan;
        }
    }

    /* the ports PADReset accepted are recalibrated if they answer now; when PADRecalibrate fails, they and the
     * waiting resets are queued for PADReset again */
    if (s_pad_recalibrate_mask != 0) {
        /* only ports that answer can be recalibrated */
        for (bits = s_pad_recalibrate_mask; bits != 0; bits &= ~(PAD_CHAN0_BIT >> bit)) {
            bit = ppc_cntlzw(bits);
            if (pads[bit].err != PAD_ERR_NONE) {
                s_pad_recalibrate_mask &= ~(PAD_CHAN0_BIT >> bit);
            }
        }
        if (s_pad_recalibrate_mask != 0) {
            recalibrated = PADRecalibrate(s_pad_recalibrate_mask);
            mask = s_pad_reset_mask | s_pad_recalibrate_mask;
            s_pad_recalibrate_mask = 0;
            s_pad_reset_mask = recalibrated ? 0 : mask;
        }
    }
    /* PADReset of the queued ports; when it succeeds they are recalibrated by the next read (if they answer) */
    if (s_pad_reset_mask != 0) {
        if (PADReset(s_pad_reset_mask)) {
            s_pad_recalibrate_mask = s_pad_reset_mask;
        }
        s_pad_reset_mask = 0;
    }
    reset_watch_input(pads);
}

/* Maps a stick position (*x, *y) through the calibrated gate: finds the sector between two gate
 * points that contains it, takes its coordinates in that sector onto the ideal gate and scales each
 * axis to -100..100 past the dead zone (percent). */
/* @orig main_rel 0x000017C8 */
void pad_apply_gate(s8* x, s8* y, const s8 (*gate)[2], const u8* deadzone) {
    s32 i;
    s32 next;
    f32 ax;
    f32 ay;
    f32 bx;
    f32 by;
    f32 det;
    f32 inv;
    f32 u;
    f32 w;
    s32 v;
    s32 mag;

    for (i = 0; i < PAD_GATE_POINTS; i++) {
        next = (i == PAD_GATE_POINTS - 1) ? 0 : i + 1;
        ax = gate[i][0];
        ay = gate[i][1];
        bx = gate[next][0];
        by = gate[next][1];
        det = ax * by - bx * ay;
        if (fabs(det) < FLT_EPSILON) {
            continue;
        }
        inv = 1.0f / det;
        u = inv * (by * *x - bx * *y);
        w = inv * (-ay * *x + ax * *y);
        if (u < 0.0f || w < 0.0f) {
            continue;
        }

        v = (s32)(u * s_pad_gate_ideal[i][0] + w * s_pad_gate_ideal[next][0]);
        mag = ((abs(v) - deadzone[0]) * 100) / (100 - deadzone[0]);
        mag = (mag < 0) ? 0 : (mag > 100) ? 100 : mag;
        *x = (s8)(((v < 0) ? -1 : 1) * mag);

        v = (s32)(u * s_pad_gate_ideal[i][1] + w * s_pad_gate_ideal[next][1]);
        mag = ((abs(v) - deadzone[1]) * 100) / (100 - deadzone[1]);
        mag = (mag < 0) ? 0 : (mag > 100) ? 100 : mag;
        *y = (s8)(((v < 0) ? -1 : 1) * mag);
        return;
    }
}

/* Steering wheel position x -> -100..100 with the wheel's travel (range: right, left) and dead zone
 * (right, left). */
/* @orig main_rel 0x00001ACC */
s8 pad_wheel_axis(s8 x, const u8* range, const u8* deadzone) {
    s32 v;
    s32 span;
    BOOL negative;
    s8 result;

    if (x == 0) {
        return 0;
    }
    if (x < 0) {
        v = (x < -range[1]) ? -range[1] : (x > 0) ? 0 : x;
        if (v >= -deadzone[1]) {
            return 0;
        }
        v = abs(v) - deadzone[1];
        negative = TRUE;
        span = range[1] - deadzone[1];
    } else {
        v = (x < 0) ? 0 : (x > range[0]) ? range[0] : x;
        if (v <= deadzone[0]) {
            return 0;
        }
        v -= deadzone[0];
        negative = FALSE;
        span = range[0] - deadzone[0];
    }
    result = (s8)(s32)((100.0f * (f32)v) / (f32)(u32)span);
    if (negative) {
        result = (s8)-result;
    }
    return result;
}

/* PadButtons.stick of a controller: stick directions past +-20 (+-15 if already set the last
 * frame), triggers past 80 (40), analog A/B past 90 (70). */
/* @orig main_rel 0x00001C00 */
static void pad_get_dirs(const PADStatus* status, u16 prev, u16* dirs) {
    *dirs = 0;
    if (status->stickX < ((prev & PAD_STICK_LEFT) ? -15 : -20)) {
        *dirs |= PAD_STICK_LEFT;
    }
    if (status->stickX > ((prev & PAD_STICK_RIGHT) ? 15 : 20)) {
        *dirs |= PAD_STICK_RIGHT;
    }
    if (status->stickY < ((prev & PAD_STICK_DOWN) ? -15 : -20)) {
        *dirs |= PAD_STICK_DOWN;
    }
    if (status->stickY > ((prev & PAD_STICK_UP) ? 15 : 20)) {
        *dirs |= PAD_STICK_UP;
    }
    if (status->substickX < ((prev & PAD_SUBSTICK_LEFT) ? -15 : -20)) {
        *dirs |= PAD_SUBSTICK_LEFT;
    }
    if (status->substickX > ((prev & PAD_SUBSTICK_RIGHT) ? 15 : 20)) {
        *dirs |= PAD_SUBSTICK_RIGHT;
    }
    if (status->substickY < ((prev & PAD_SUBSTICK_DOWN) ? -15 : -20)) {
        *dirs |= PAD_SUBSTICK_DOWN;
    }
    if (status->substickY > ((prev & PAD_SUBSTICK_UP) ? 15 : 20)) {
        *dirs |= PAD_SUBSTICK_UP;
    }
    if (status->triggerLeft > ((prev & PAD_TRIGGER_L_ANALOG) ? 40 : 80)) {
        *dirs |= PAD_TRIGGER_L_ANALOG;
    }
    if (status->triggerRight > ((prev & PAD_TRIGGER_R_ANALOG) ? 40 : 80)) {
        *dirs |= PAD_TRIGGER_R_ANALOG;
    }
    if (status->analogA > ((prev & PAD_ANALOG_A) ? 70 : 90)) {
        *dirs |= PAD_ANALOG_A;
    }
    if (status->analogB > ((prev & PAD_ANALOG_B) ? 70 : 90)) {
        *dirs |= PAD_ANALOG_B;
    }
}

/* Value 0..100 of an input spec (PAD_SPEC_*): 100 for a held button, else the strongest of the
 * selected analog directions. */
/* @orig main_rel 0x00001DF0 */
static u8 pad_get_analog_input(const PadButtons* buttons, const PadAnalogValues* analog, u32 spec) {
    u32 dirs;
    u8 value;

    if (spec & PAD_SPEC_NONE) {
        return 0;
    }
    if (buttons->held & spec & PAD_SPEC_BUTTONS) {
        return 100;
    }
    dirs = spec & PAD_SPEC_DIRS;
    if (dirs == 0) {
        return 0;
    }
    value = 0;
    if ((dirs & (PAD_STICK_LEFT << PAD_SPEC_DIR_SHIFT)) && analog->stick_x < 0 && value < -analog->stick_x) {
        value = (u8)-analog->stick_x;
    }
    if ((dirs & (PAD_STICK_RIGHT << PAD_SPEC_DIR_SHIFT)) && analog->stick_x > 0 && value < analog->stick_x) {
        value = (u8)analog->stick_x;
    }
    if ((dirs & (PAD_STICK_DOWN << PAD_SPEC_DIR_SHIFT)) && analog->stick_y < 0 && value < -analog->stick_y) {
        value = (u8)-analog->stick_y;
    }
    if ((dirs & (PAD_STICK_UP << PAD_SPEC_DIR_SHIFT)) && analog->stick_y > 0 && value < analog->stick_y) {
        value = (u8)analog->stick_y;
    }
    if ((dirs & (PAD_SUBSTICK_LEFT << PAD_SPEC_DIR_SHIFT)) && analog->substick_x < 0 && value < -analog->substick_x) {
        value = (u8)-analog->substick_x;
    }
    if ((dirs & (PAD_SUBSTICK_RIGHT << PAD_SPEC_DIR_SHIFT)) && analog->substick_x > 0 && value < analog->substick_x) {
        value = (u8)analog->substick_x;
    }
    if ((dirs & (PAD_SUBSTICK_DOWN << PAD_SPEC_DIR_SHIFT)) && analog->substick_y < 0 && value < -analog->substick_y) {
        value = (u8)-analog->substick_y;
    }
    if ((dirs & (PAD_SUBSTICK_UP << PAD_SPEC_DIR_SHIFT)) && analog->substick_y > 0 && value < analog->substick_y) {
        value = (u8)analog->substick_y;
    }
    if ((dirs & (PAD_TRIGGER_L_ANALOG << PAD_SPEC_DIR_SHIFT)) && value < analog->trigger_l) {
        value = analog->trigger_l;
    }
    if ((dirs & (PAD_TRIGGER_R_ANALOG << PAD_SPEC_DIR_SHIFT)) && value < analog->trigger_r) {
        value = analog->trigger_r;
    }
    if ((dirs & (PAD_ANALOG_A << PAD_SPEC_DIR_SHIFT)) && value < analog->analog_a) {
        value = analog->analog_a;
    }
    if ((dirs & (PAD_ANALOG_B << PAD_SPEC_DIR_SHIFT)) && value < analog->analog_b) {
        value = analog->analog_b;
    }
    return value;
}

/* Value -100..100 of an axis spec (PAD_AXIS_*): button pairs move the previous value by 25 per
 * frame; an analog source replaces it when the value is below the source's magnitude. */
/* @orig main_rel 0x00001FE8 */
static s8 pad_get_axis_input(const PadButtons* buttons, const PadAnalogValues* analog, u16 spec, s8 prev) {
    s8 value;
    u32 bits;
    s32 bit;
    u16 held;
    const u8* pair;
    s32 sum;
    u32 sources;
    s32 diff;

    value = 0;
    if (spec & PAD_AXIS_NONE) {
        return 0;
    }
    /* each pair's first held button -25, second +25; only a sum other than 0 is added to prev, limited to
     * -100 .. 100 (a sum of 0 gives 0) */
    bits = spec & PAD_AXIS_PAIRS;
    if (bits != 0) {
        held = buttons->held;
        for (bit = ppc_cntlzw(bits); bits != 0; bit = ppc_cntlzw(bits)) {
            pair = s_pad_axis_pairs[31 - bit];
            if (held & (0x80000000u >> pair[0])) {
                value -= 25;
            }
            if (held & (0x80000000u >> pair[1])) {
                value += 25;
            }
            bits &= ~(0x80000000u >> bit);
        }
    }
    if (value != 0) {
        sum = prev + value;
        value = (s8)((sum < -100) ? -100 : (sum > 100) ? 100 : sum);
    }
    /* each analog source of the spec, in this order, replaces the value when its magnitude is above the value */
    sources = spec & PAD_AXIS_ANALOG;
    if (sources == 0) {
        return value;
    }
    if ((sources & PAD_AXIS_STICK_X) && value < abs(analog->stick_x)) {
        value = analog->stick_x;
    }
    if ((sources & PAD_AXIS_STICK_Y) && value < abs(analog->stick_y)) {
        value = analog->stick_y;
    }
    if ((sources & PAD_AXIS_SUBSTICK_X) && value < abs(analog->substick_x)) {
        value = analog->substick_x;
    }
    if ((sources & PAD_AXIS_SUBSTICK_Y) && value < abs(analog->substick_y)) {
        value = analog->substick_y;
    }
    if (sources & PAD_AXIS_TRIGGERS) {
        diff = analog->trigger_r - analog->trigger_l;
        if (value < abs(diff)) {
            value = (s8)diff;
        }
    }
    if (sources & PAD_AXIS_ANALOG_AB) {
        diff = analog->analog_a - analog->analog_b;
        if (value < abs(diff)) {
            value = (s8)diff;
        }
    }
    return value;
}

/* Whether an input spec (PAD_SPEC_*) is on: a held button or a stick direction (PadButtons.stick).
 * (inlined by the original) */
static inline BOOL pad_is_input_on(const PadButtons* buttons, u32 spec) {
    u32 dirs;

    if (spec & PAD_SPEC_NONE) {
        return FALSE;
    }
    if (buttons->held & spec & PAD_SPEC_BUTTONS) {
        return TRUE;
    }
    dirs = spec & PAD_SPEC_DIRS;
    if (dirs == 0) {
        return FALSE;
    }
    return (buttons->stick & (dirs >> PAD_SPEC_DIR_SHIFT)) ? TRUE : FALSE;
}

/* Direction (-1, 0, 1) of a PadConfig.dir spec: one s_pad_dir_triples entry per bit.
 * (inlined by the original) */
static inline s32 pad_get_dir_input(const PadButtons* buttons, u16 spec) {
    s32 dir;
    u32 bits;
    s32 bit;
    const u8* triple;
    u16 source;

    dir = 0;
    if (spec & PAD_AXIS_NONE) {
        return 0;
    }
    /* port note: the specs only use bits 0..9 (bits 10..14 would read past the table, as on the
     * console) */
    bits = spec;
    for (bit = ppc_cntlzw(bits); bits != 0; bit = ppc_cntlzw(bits)) {
        triple = s_pad_dir_triples[31 - bit];
        source = (triple[0] != 0) ? buttons->held : buttons->stick;
        if (source & (0x80000000u >> triple[1])) {
            dir--;
        }
        if (source & (0x80000000u >> triple[2])) {
            dir++;
        }
        bits &= ~(0x80000000u >> bit);
    }
    if (dir < 0) {
        return -1;
    } else if (dir > 0) {
        return 1;
    } else {
        return 0;
    }
}

/* Whether both directions of an axis spec are given at once (both buttons of a pair, or both
 * triggers / both analog buttons pressed); analog sticks never count. (inlined by the original) */
static inline BOOL pad_is_axis_both(const PadButtons* buttons, const PadAnalogValues* analog, u16 spec) {
    u32 bits;
    s32 bit;
    u16 held;
    const u8* pair;
    u32 sources;

    if (spec & PAD_AXIS_NONE) {
        return FALSE;
    }
    bits = spec & PAD_AXIS_PAIRS;
    if (bits != 0) {
        held = buttons->held;
        for (bit = ppc_cntlzw(bits); bits != 0; bit = ppc_cntlzw(bits)) {
            pair = s_pad_axis_pairs[31 - bit];
            if ((held & (0x80000000u >> pair[0])) && (held & (0x80000000u >> pair[1]))) {
                return TRUE;
            }
            bits &= ~(0x80000000u >> bit);
        }
    }
    sources = spec & PAD_AXIS_ANALOG;
    if (sources == 0) {
        return FALSE;
    }
    if ((sources & PAD_AXIS_STICK_X) || (sources & PAD_AXIS_STICK_Y) || (sources & PAD_AXIS_SUBSTICK_X) ||
        (sources & PAD_AXIS_SUBSTICK_Y)) {
        return FALSE;
    }
    if ((sources & PAD_AXIS_TRIGGERS) && analog->trigger_r > 0.1 && analog->trigger_l > 0.1) {
        return TRUE;
    }
    if ((sources & PAD_AXIS_ANALOG_AB) && analog->analog_a > 0.1 && analog->analog_b > 0.1) {
        return TRUE;
    }
    return FALSE;
}

/* Makes this frame's machine controls (g_pad_control) of every port from the raw status: the
 * analog values (out, one per port) are calibrated (steering wheel travel, stick gates, trigger
 * range) and the button assignment of the port's kind of controller is applied. */
/* @orig main_rel 0x000021E4 */
static void pad_update_controls(PadAnalogValues* out) {
    u32 chan;
    const PADStatus* raw;
    PadControl* control;
    const PadButtons* buttons;
    const PadConfig* config;
    s32 trigger;
    s32 dir;

    /* nothing changes once the race is over (game_is_race_over) */
    if (game_is_race_over() != 0) {
        return;
    }
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++, out++) {
        raw = &g_pad_status_raw[chan];
        control = &g_pad_control[chan];
        buttons = &g_pad_buttons[chan];
        /* no controller: the port's controls and analog values are cleared */
        if (raw->err == PAD_ERR_NO_CONTROLLER) {
            mem_set_fast(control, 0, sizeof(PadControl));
            mem_set_fast(out, 0, sizeof(PadAnalogValues));
            continue;
        }

        /* triggers: raw 16 .. 200 scaled to 0 .. 100 */
        trigger = raw->triggerLeft - PAD_TRIGGER_MIN;
        trigger = (trigger < 0) ? 0 : (trigger > PAD_TRIGGER_RANGE) ? PAD_TRIGGER_RANGE : trigger;
        out->trigger_l = (u8)(s32)(PAD_TRIGGER_SCALE * (f32)trigger);
        trigger = raw->triggerRight - PAD_TRIGGER_MIN;
        trigger = (trigger < 0) ? 0 : (trigger > PAD_TRIGGER_RANGE) ? PAD_TRIGGER_RANGE : trigger;
        out->trigger_r = (u8)(s32)(PAD_TRIGGER_SCALE * (f32)trigger);

        /* wheels: the steering only (pad_wheel_axis); other kinds: both sticks through their gates (pad_apply_gate) */
        if (s_pad_kind[chan] == PAD_KIND_WHEEL || s_pad_kind[chan] == PAD_KIND_WHEEL_PEDALS) {
            out->stick_x = pad_wheel_axis(raw->stickX, g_pad_wheel_range[chan], g_pad_wheel_deadzone[chan]);
            out->stick_y = 0;
            out->substick_x = 0;
            out->substick_y = 0;
        } else {
            out->stick_x = raw->stickX;
            out->stick_y = raw->stickY;
            out->substick_x = raw->substickX;
            out->substick_y = raw->substickY;
            pad_apply_gate(&out->stick_x, &out->stick_y, g_pad_gate[0][chan], g_pad_deadzone[0][chan]);
            pad_apply_gate(&out->substick_x, &out->substick_y, g_pad_gate[1][chan], g_pad_deadzone[1][chan]);
        }
        out->analog_a = raw->analogA;
        out->analog_b = raw->analogB;

        /* the button assignment of the port's kind: wheel, wheel with pedals, fixed, else the controller's */
        switch (pad_get_kind(chan)) {
            case PAD_KIND_WHEEL:
                config = &g_pad_config[chan].wheel;
                break;
            case PAD_KIND_WHEEL_PEDALS:
                config = &g_pad_config[chan].wheel_pedals;
                break;
            case PAD_KIND_FIXED:
                config = &s_pad_config_fixed;
                break;
            default:
                config = &g_pad_config[chan].pad;
                break;
        }

        /* the controls from the assignment: accelerator, brake, the three axes, the action buttons, the direction */
        control->accel = pad_get_analog_input(buttons, out, config->accel);
        control->brake = pad_get_analog_input(buttons, out, config->brake);
        control->steer = pad_get_axis_input(buttons, out, config->steer, control->steer);
        control->strafe = pad_get_axis_input(buttons, out, config->strafe, control->strafe);
        control->pitch = pad_get_axis_input(buttons, out, config->pitch, control->pitch);
        control->flags = 0;
        if (pad_is_input_on(buttons, config->action_x)) {
            control->flags |= PAD_CONTROL_ACTION_X;
        }
        if (pad_is_input_on(buttons, config->action_z)) {
            control->flags |= PAD_CONTROL_ACTION_Z;
        }
        if (pad_is_input_on(buttons, config->action_y)) {
            control->flags |= PAD_CONTROL_ACTION_Y;
        }
        dir = pad_get_dir_input(buttons, config->dir);
        if (dir > 0) {
            control->flags |= PAD_CONTROL_DIR_PLUS;
        }
        if (dir < 0) {
            control->flags |= PAD_CONTROL_DIR_MINUS;
        }
        if (pad_is_axis_both(buttons, out, config->strafe)) {
            control->flags |= PAD_CONTROL_STRAFE_BOTH;
        }
    }
}

/* Key repeat (PadButtons.repeat / stick_repeat): a button repeats 20 frames after the press, then
 * every 4 frames; a stick direction repeats faster the further the stick is out. */
/* @orig main_rel 0x00002F04 */
static void pad_update_repeat(void) {
    u32 chan;
    s32 bit;
    u32 mask;
    BOOL first;
    PadButtons* buttons;
    const PadAnalogValues* analog;
    u8* wait;
    u8* level;
    u8 prev_level;
    u8 magnitude;

    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        buttons = &g_pad_buttons[chan];
        analog = &g_pad_analog[chan].now;
        if (g_pad_status_raw[chan].err == PAD_ERR_NO_CONTROLLER) {
            mem_set_fast(buttons, 0, sizeof(PadButtons));
            continue;
        }

        for (bit = 0; bit < 13; bit++) {
            if (bit == 7) {
                continue; /* no button */
            }
            wait = &s_pad_repeat_wait[chan][bit];
            if (buttons->pressed & (1u << bit)) {
                first = TRUE;
                *wait = 0;
            } else {
                first = FALSE;
                if (*wait != 0) {
                    (*wait)--;
                }
            }
            if (*wait != 0 || !(buttons->held & (1u << bit))) {
                buttons->repeat &= ~(0x80000000u >> (31 - bit));
            } else {
                *wait = first ? 20 : 4;
                buttons->repeat |= 0x80000000u >> (31 - bit);
            }
        }

        for (bit = 0; bit < 12; bit++) {
            wait = &s_pad_dir_repeat_wait[chan][bit];
            level = &s_pad_dir_repeat_level[chan][bit];
            if (buttons->stick_pressed & (1u << bit)) {
                first = TRUE;
                *wait = 0;
            } else {
                first = FALSE;
                if (*wait != 0) {
                    (*wait)--;
                }
            }
            mask = 0x80000000u >> (31 - bit);
            buttons->stick_repeat &= ~mask;
            if (*wait != 0 || !(buttons->stick & (1u << bit))) {
                continue;
            }
            prev_level = *level;
            switch (bit) {
                case 0: /* PAD_STICK_LEFT */
                case 1: /* PAD_STICK_RIGHT */
                    magnitude = (u8)abs(analog->stick_x);
                    break;
                case 2:
                case 3:
                    magnitude = (u8)abs(analog->stick_y);
                    break;
                case 4:
                case 5:
                    magnitude = (u8)abs(analog->substick_x);
                    break;
                case 6:
                case 7:
                    magnitude = (u8)abs(analog->substick_y);
                    break;
                default: /* triggers, analog A/B */
                    magnitude = 72;
                    break;
            }
            *level = magnitude;
            if (first) {
                *wait = 20;
                buttons->stick_repeat |= mask;
            } else if (magnitude >= 30 && magnitude >= prev_level) {
                if (s_pad_kind[chan] == PAD_KIND_CONTROLLER) {
                    *wait = (u8)((340 - magnitude * 4) / 13);
                } else {
                    *wait = (u8)((1350 - magnitude * 17) / 42);
                }
                buttons->stick_repeat |= mask;
            }
        }
    }
}

/* Clears the controller state (not the button assignments or calibration). */
/* @orig main_rel 0x00003238 */
void pad_init(void) {
    mem_set_fast(g_pad_status_raw, 0, sizeof(g_pad_status_raw));
    mem_set_fast(s_pad_status, 0, sizeof(s_pad_status));
    mem_set_fast(g_pad_buttons, 0, sizeof(g_pad_buttons));
    mem_set_fast(g_pad_analog, 0, sizeof(g_pad_analog));
    mem_set_fast(g_pad_control, 0, sizeof(g_pad_control));
    mem_set_fast(g_pad_control_pressed, 0, sizeof(g_pad_control_pressed));
    mem_set_fast(s_pad_repeat_wait, 0, sizeof(s_pad_repeat_wait));
    mem_set_fast(s_pad_dir_repeat_wait, 0, sizeof(s_pad_dir_repeat_wait));
    mem_set_fast(s_pad_dir_repeat_level, 0, sizeof(s_pad_dir_repeat_level));
    mem_set_fast(s_pad_extra_buttons, 0, sizeof(s_pad_extra_buttons));
    wheel_ffb_init();
}

/* Once per frame: reads the controllers and updates every derived state (buttons, directions,
 * analog values, machine controls, key repeat). */
/* @orig main_rel 0x00003308 */
void pad_update(void) {
    u8 prev_flags[PAD_MAX_CONTROLLERS];
    /* port: the original leaves analog[] uninitialised; while game_is_race_over() != 0 pad_update_controls
     * returns without writing it and the loop below still converts its leftover stack bytes into
     * g_pad_analog_f (undefined behaviour in C). It is zeroed so those frames give 0.0f. */
    PadAnalogValues analog[PAD_MAX_CONTROLLERS] = {0};
    u32 chan;
    const PADStatus* status;
    PadButtons* buttons;
    PadAnalog* state;
    PadControl* control;
    PadControlF* control_f;
    PadAnalogF* analog_f;

    pad_read(s_pad_status);
    mem_copy_fast(g_pad_status_raw, s_pad_status, sizeof(g_pad_status_raw));
    PADClampCircle(s_pad_status);
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        status = &s_pad_status[chan];
        buttons = &g_pad_buttons[chan];
        state = &g_pad_analog[chan];
        buttons->prev_held = buttons->held;
        buttons->prev_stick = buttons->stick;
        buttons->held = status->button;
        buttons->pressed = buttons->held & ~buttons->prev_held;
        buttons->released = buttons->prev_held & ~buttons->held;
        pad_get_dirs(status, buttons->prev_stick, &buttons->stick);
        state->prev = state->now;
        state->stick_x = status->stickX;
        state->stick_y = status->stickY;
        state->substick_x = status->substickX;
        state->substick_y = status->substickY;
        state->trigger_l = status->triggerLeft;
        state->trigger_r = status->triggerRight;
        state->analog_a = status->analogA;
        state->analog_b = status->analogB;
        buttons->stick_pressed = buttons->stick & ~buttons->prev_stick;
        buttons->stick_released = buttons->prev_stick & ~buttons->stick;
    }

    if (game_has_replay() != 0 && game_is_race_over() == 0) {
        for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
            g_replay_pad_work.control_flags[chan] = g_pad_control[chan].flags;
        }
    }
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        prev_flags[chan] = g_pad_control[chan].flags;
    }
    pad_update_controls(analog);
    if (game_has_replay() != 0) {
        replay_pad_update(g_pad_control, g_pad_control_pressed, g_replay_pad_work.control_flags);
    }

    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        control = &g_pad_control[chan];
        control_f = &g_pad_control_f[chan];
        analog_f = &g_pad_analog_f[chan];
        control_f->steer = (f32)control->steer / 100.0f;
        control_f->pitch = (f32)control->pitch / 100.0f;
        control_f->strafe = (f32)control->strafe / 100.0f;
        control_f->accel = (f32)control->accel / 100.0f;
        control_f->brake = (f32)control->brake / 100.0f;
        if (g_pad_status_raw[chan].err == PAD_ERR_NO_CONTROLLER) {
            mem_set_fast(analog_f, 0, sizeof(PadAnalogF));
        } else {
            analog_f->stick_x = (f32)analog[chan].stick_x / 100.0f;
            analog_f->stick_y = (f32)analog[chan].stick_y / 100.0f;
            analog_f->substick_x = (f32)analog[chan].substick_x / 100.0f;
            analog_f->substick_y = (f32)analog[chan].substick_y / 100.0f;
            analog_f->trigger_l = (f32)analog[chan].trigger_l / 100.0f;
            analog_f->trigger_r = (f32)analog[chan].trigger_r / 100.0f;
            analog_f->analog_a = (f32)analog[chan].analog_a / 100.0f;
            analog_f->analog_b = (f32)analog[chan].analog_b / 100.0f;
        }
    }

    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        control = &g_pad_control[chan];
        if (g_pad_control_f[chan].accel > 0.97) {
            control->flags |= PAD_CONTROL_ACCEL_FULL;
        } else {
            control->flags &= ~PAD_CONTROL_ACCEL_FULL;
        }
        if (g_pad_control_f[chan].brake > 0.97) {
            control->flags |= PAD_CONTROL_BRAKE_FULL;
        } else {
            control->flags &= ~PAD_CONTROL_BRAKE_FULL;
        }
        g_pad_control_pressed[chan] = control->flags & ~prev_flags[chan];
    }

    pad_update_repeat();
    mem_set_fast(&g_pad_buttons_all, 0, sizeof(PadButtons));
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        if (g_pad_status_raw[chan].err == PAD_ERR_NO_CONTROLLER) {
            continue;
        }
        buttons = &g_pad_buttons[chan];
        g_pad_buttons_all.held |= buttons->held;
        g_pad_buttons_all.stick |= buttons->stick;
        g_pad_buttons_all.prev_held |= buttons->prev_held;
        g_pad_buttons_all.prev_stick |= buttons->prev_stick;
        g_pad_buttons_all.pressed |= buttons->pressed;
        g_pad_buttons_all.stick_pressed |= buttons->stick_pressed;
        g_pad_buttons_all.released |= buttons->released;
        g_pad_buttons_all.stick_released |= buttons->stick_released;
        g_pad_buttons_all.repeat |= buttons->repeat;
        g_pad_buttons_all.stick_repeat |= buttons->stick_repeat;
    }
}

/* Polls the buttons between frames (driver.c, while the main loop does not read the controllers,
 * e.g. during loading): after 4 calls without a pad_read it reads the ports and keeps the buttons
 * for the next pad_read; also checks the reset combination. */
/* @orig main_rel 0x00003920 */
void pad_poll_buttons(void) {
    PadInputRecord records[PAD_MAX_CONTROLLERS];
    PADStatus status[PAD_MAX_CONTROLLERS];
    u8 read_done;
    u32 chan;

    read_done = s_pad_read_done;
    if (reset_is_requested() != 0) {
        return;
    }
    s_pad_read_done = FALSE;
    if (read_done) {
        s_pad_poll_wait = 0;
        return;
    }
    if (s_pad_poll_wait < 4) {
        s_pad_poll_wait++;
        return;
    }

    PADRead(status);
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        g_pad_type[chan] = SIProbe(chan);
    }
    if (s_pad_wheel_handle[0] != -1 || s_pad_wheel_handle[1] != -1 || s_pad_wheel_handle[2] != -1 ||
        s_pad_wheel_handle[3] != -1) {
        steer_read(records);
        for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
            if (records[chan].err != PAD_ERR_NO_CONTROLLER) {
                status[chan].err = PAD_ERR_NONE;
                status[chan].button = records[chan].button;
            }
        }
    }
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        if (status[chan].err == PAD_ERR_TRANSFER) {
            status[chan].button = 0;
        }
    }
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        s_pad_extra_buttons[chan] |= status[chan].button;
    }
    reset_watch_input(status);
}

/* Sets the default button assignment on every port. */
/* @orig main_rel 0x00003B34 */
void pad_reset_config(void) {
    u32 chan;

    mem_set_fast(g_pad_config, 0, sizeof(g_pad_config));
    for (chan = 0; chan < PAD_MAX_CONTROLLERS; chan++) {
        mem_copy_fast(&g_pad_config[chan], &g_pad_config_default, sizeof(PadConfigSet));
    }
}

/* PAD_KIND_* of a port. */
/* @orig main_rel 0x00003BB0 */
u8 pad_get_kind(s32 chan) { return s_pad_kind[chan]; }

/* Forgets the buttons pad_poll_buttons collected for the next pad_read, on all four ports.
 * Caller: main_dvderr_end (the end of the disc error screen). */
/* @orig main_rel 0x00003BC0 */
void pad_clear_extra_buttons(void) {
    s_pad_extra_buttons[0] = 0;
    s_pad_extra_buttons[1] = 0;
    s_pad_extra_buttons[2] = 0;
    s_pad_extra_buttons[3] = 0;
}

/* ------------------------------------------------------------------------------------------------
 * Timers and debug flags
 * --------------------------------------------------------------------------------------------- */

/* Starts timer id: perf_timer_get_usec(id) then gives the microseconds since this call. */
/* @orig main_rel 0x00003BDC */
void perf_timer_start(s32 id) { s_perf_timer_start[id] = OSGetTick(); }

/* Microseconds since perf_timer_start(id). */
/* @orig main_rel 0x00003C18 */
u32 perf_timer_get_usec(s32 id) { return OSTicksToMicroseconds(OSGetTick() - s_perf_timer_start[id]); }

/* Clears g_debug_frame_flag while s_debug_enabled is set; nothing sets s_debug_enabled, so this does
 * nothing in the game. */
/* @orig main_rel 0x00003C78 */
void debug_clear_frame_flag(void) {
    if (s_debug_enabled) {
        g_debug_frame_flag = 0;
    }
}

/* Sets s_debug_mode_draw_flag while s_debug_enabled is set (nothing sets it): no effect in the game.
 * Callers: game_sub_update, mode_update. */
/* @orig main_rel 0x00003C98 */
void debug_set_mode_draw_flag(void) {
    if (s_debug_enabled && !s_debug_mode_draw_flag) {
        s_debug_mode_draw_flag = 1;
    }
}

/* Sets s_debug_event_flag while s_debug_enabled is set (nothing sets it): no effect in the game. */
/* @orig main_rel 0x00003CC4 */
void debug_set_event_flag(void) {
    if (s_debug_enabled && !s_debug_event_flag) {
        s_debug_event_flag = 1;
    }
}

/* ------------------------------------------------------------------------------------------------
 * Events
 * --------------------------------------------------------------------------------------------- */

/* Makes list (EVENT_LIST_SIZE(count) bytes) an empty list of count events and the current list:
 * the level heads (all running event_level_separator) and the free events chained in order. */
/* @orig main_rel 0x00003CF0 */
void event_init(EventList* list, u32 count) {
    Event* entries;
    Event* ev;
    Event* prev;
    u32 i;
    s32 level;

    if (count == 0) {
        OSReport("Event: init : event number is zero.\n");
    }
    s_event_list = list;
    list->current = NULL;
    entries = list->entry_mem;
    if (count == 0) {
        list->free = NULL;
    } else {
        list->free = &entries[EVENT_LEVEL_NUM];
    }
    list->entries = entries;
    list->count = count;
    list->disabled_levels = 0;
    list->group_filter = 0;
    prev = NULL;
    for (i = EVENT_LEVEL_NUM; i < count + EVENT_LEVEL_NUM; i++) {
        ev = &entries[i];
        ev->func = NULL;
        ev->kill = NULL;
        ev->arg = NULL;
        ev->id = (s32)i;
        ev->prev = prev;
        ev->next = ev + 1;
        ev->group = 0;
        ev->name = "**not initialized**";
        prev = ev;
    }
    /* (count 0: the last level head, whose next is cleared below anyway) */
    entries[EVENT_LEVEL_NUM + count - 1].next = NULL;
    for (level = 0; level < EVENT_LEVEL_NUM; level++) {
        ev = &entries[level];
        list->levels[level] = ev;
        ev->func = event_level_separator;
        ev->kill = NULL;
        ev->next = NULL;
        ev->prev = NULL;
        ev->id = level;
        ev->group = 0;
        ev->name = s_event_level_name;
    }
}

/* Adds func(arg) at the front of a level of the current list, with the current group bits; returns
 * the event id (for event_kill, event_set_kill_func), -1 when the list is full. */
/* @orig main_rel 0x00003F8C */
s32 event_add(const char* name, EventFunc func, void* arg, s32 level) {
    EventList* list = s_event_list;
    Event* ev = list->free;

    if (ev == NULL) {
        return -1;
    }
    list->free = ev->next;
    ev->next = list->levels[level]->next;
    ev->prev = list->levels[level];
    ev->arg = arg;
    ev->func = func;
    ev->kill = NULL;
    ev->usec = 0;
    ev->name = name;
    ev->group = s_event_group;
    if (ev->next != NULL) {
        ev->next->prev = ev;
    }
    list->levels[level]->next = ev;
    return ev->id;
}

/* Sets the kill function of event id of the current list (event_kill and event_kill_all call it).
 * Callers: fade_start, game_init. */
/* @orig main_rel 0x00004010 */
void event_set_kill_func(s32 id, EventKillFunc kill) { s_event_list->entries[id].kill = kill; }

/* Replaces the function of the running event; returns the old one (NULL, and nothing changed, if the
 * event has already ended). */
/* @orig main_rel 0x00004030 */
EventFunc event_change_func(EventFunc func) {
    Event* ev = s_event_run_list->current;
    EventFunc old = ev->func;

    if (old == NULL) {
        return NULL;
    }
    ev->func = func;
    return old;
}

/* Ends the running event: it is not called any more and the next event_run frees it (without calling
 * its kill function). */
/* @orig main_rel 0x00004060 */
void event_end_self(void) { s_event_run_list->current->func = NULL; }

/* Runs the events of the current list, level by level, each event's time measured; ended events
 * are freed. An event that kills the running one (or switches it) ends its level. */
/* @orig main_rel 0x0000407C */
void event_run(void) {
    EventList* list = s_event_list;
    u32 disabled = list->disabled_levels;
    u8 filter = (u8)list->group_filter;
    s32 level;
    Event* ev;
    EventFunc func;

    for (level = 0; level < EVENT_LEVEL_NUM; level++) {
        if (disabled & (1u << level)) {
            continue;
        }
        ev = list->levels[level]->next;
        while (ev != NULL) {
            func = ev->func;
            list->current = ev;
            s_event_list = list;
            s_event_run_list = list;
            if ((filter == 0 || (u8)(filter & ev->group) != 0) && func != NULL) {
                perf_timer_start(PERF_TIMER_EVENT);
                func(ev->arg);
                ev->usec += perf_timer_get_usec(PERF_TIMER_EVENT);
            }
            s_event_list = list;
            s_event_run_list = list;
            if (list->current == ev) {
                ev = ev->next;
                if (func == NULL) {
                    event_free_current();
                }
            } else {
                ev = NULL;
            }
        }
    }
    list->current = NULL;
    s_event_list = list;
    s_event_run_list = NULL;
}

/* Kills every event of the current list (also the ended ones): calls its kill function and frees
 * it. */
/* @orig main_rel 0x000041A8 */
void event_kill_all(void) {
    EventList* list = s_event_list;
    s32 level;
    Event* ev;
    EventKillFunc kill;

    if (list == NULL) {
        return;
    }
    for (level = 0; level < EVENT_LEVEL_NUM; level++) {
        ev = list->levels[level]->next;
        while (ev != NULL) {
            kill = ev->kill;
            list->current = ev;
            s_event_list = list;
            s_event_run_list = list;
            if (kill != NULL) {
                kill(ev->arg, EVENT_KILL_REASON_KILL);
            }
            s_event_list = list;
            s_event_run_list = list;
            ev = ev->next;
            event_free_current();
        }
    }
    list->current = NULL;
    s_event_list = list;
    s_event_run_list = NULL;
}

/* Kills the event id of the current list: calls its kill function and frees it. Level heads and
 * ended events are left alone. */
/* @orig main_rel 0x0000426C */
void event_kill(s32 id) {
    EventList* list = s_event_list;
    EventList* saved;
    Event* ev;

    if ((u32)id < EVENT_LEVEL_NUM) {
        return;
    }
    ev = &list->entries[id];
    if (ev->func == NULL) {
        return;
    }
    if (ev->kill != NULL) {
        saved = s_event_run_list;
        s_event_run_list = list;
        ev->kill(ev->arg, EVENT_KILL_REASON_KILL);
        s_event_list = list;
        s_event_run_list = saved;
    }
    event_free(list, ev);
}

/* Sets the levels of the current list that event_run skips: level n while mask has (1u << n). */
/* @orig main_rel 0x00004310 */
void event_set_disabled_levels(u32 mask) { s_event_list->disabled_levels = mask; }

/* Sets the group filter of the current list: with low 8 bits non-zero event_run calls only the events whose
 * group shares one of them; 0: every event. Caller: game_draw. */
/* @orig main_rel 0x00004324 */
void event_set_group_filter(u32 filter) { s_event_list->group_filter = filter; }

/* The group filter of the current list (event_set_group_filter). Caller: game_draw. */
/* @orig main_rel 0x00004338 */
u32 event_get_group_filter(void) { return s_event_list->group_filter; }

/* The current event list. Callers: camera_set_type, game_gap_leave_race. */
/* @orig main_rel 0x0000434C */
EventList* event_get_list(void) { return s_event_list; }

/* Makes list current; returns the one before. */
/* @orig main_rel 0x0000435C */
EventList* event_set_list(EventList* list) {
    EventList* old = s_event_list;

    s_event_list = list;
    return old;
}

/* The function of the level heads. */
/* @orig main_rel 0x00004370 */
static void event_level_separator(void* arg) { (void)arg; }

/* Unlinks ev from its level and puts it on the free list. */
/* @orig main_rel 0x00004374 */
static void event_free(EventList* list, Event* ev) {
    Event* next = ev->next;
    Event* prev = ev->prev;

    prev->next = next;
    if (next != NULL) {
        next->prev = prev;
    }
    ev->next = list->free;
    ev->func = NULL;
    list->free = ev;
}

/* Frees the running event (the original inlines event_free). */
/* @orig main_rel 0x000043A4 */
static void event_free_current(void) {
    EventList* list = s_event_run_list;
    Event* ev = list->current;

    if (ev == NULL) {
        return;
    }
    event_free(list, ev);
}

/* The group bits event_add gives the events added from now on (until event_clear_group). */
/* @orig main_rel 0x000043E8 */
void event_set_group(u32 group) { s_event_group = group; }

/* Events added from now on get group 0 (see event_set_group). */
/* @orig main_rel 0x000043F4 */
void event_clear_group(void) { s_event_group = 0; }

/* ------------------------------------------------------------------------------------------------
 * Heaps and allocation
 * --------------------------------------------------------------------------------------------- */

/* Makes the scene heap current until alloc_restore_heap. */
/* @orig main_rel 0x00004404 */
void alloc_use_game_heap(void) { s_heap_saved = heap_set_current(s_heap_game); }

/* Makes the resident heap current until alloc_restore_heap. */
/* @orig main_rel 0x00004438 */
void alloc_use_resident_heap(void) { s_heap_saved = heap_set_current(s_heap_resident); }

/* Makes the heap current again that the last alloc_use_game_heap / alloc_use_resident_heap replaced;
 * the saved heap becomes -1 (none). Callers: bg_san_free, bg_san_init, sound_quit. */
/* @orig main_rel 0x0000446C */
void alloc_restore_heap(void) {
    heap_set_current(s_heap_saved);
    s_heap_saved = -1;
}

/* The resident heap (made by alloc_init_heaps at start-up). */
/* @orig main_rel 0x000044A4 */
s32 alloc_get_resident_heap(void) { return s_heap_resident; }

/* Start-up: room for ALLOC_HEAP_MAX heaps in the arena and the resident heap at its start (the scene
 * heap comes with alloc_reset_game_heap). */
/* @orig main_rel 0x000044B4 */
void alloc_init_heaps(void) {
    void* hi = OSGetArenaHi();
    void* lo = OSGetArenaLo();

    s_heap_arena = heap_init_alloc(lo, hi, ALLOC_HEAP_MAX);
    s_heap_resident = heap_create(s_heap_arena, (u8*)s_heap_arena + ALLOC_RESIDENT_HEAP_SIZE);
    s_heap_game = -1;
}

/* Throws away everything allocated for the last scene: unloads every bitmap category but 0 (the common
 * sprites), destroys every heap made after the resident one and makes a new, current scene heap from the
 * rest of the arena; then resets the pool of main.dol 0x80077848 / 0x8007785C for the count main_rel
 * 0x566DC returns. Returns the scene heap. */
/* @orig main_rel 0x0000451C */
s32 alloc_reset_game_heap(void) {
    void* hi = OSGetArenaHi();
    s32 heap;

    (void)OSGetArenaLo(); /* (result not used) */
    bitmap_unload_ctgr_and_reset(BITMAP_CTGR_ALL);
    for (heap = s_heap_resident + 1; heap < ALLOC_HEAP_MAX; heap++) {
        if (heap_get_size(heap) != -1) {
            heap_destroy(heap);
        }
    }
    s_heap_game = heap_create((u8*)s_heap_arena + ALLOC_RESIDENT_HEAP_SIZE, hi);
    heap_set_current(s_heap_game);
    avdisp_clear_mtx_pool();
    avdisp_init_mtx_pool(objput_get_mtx_pool_size(), 0);
    return s_heap_game;
}

/* Allocates size bytes from heap; file / line name the caller. Returns NULL (after checking the heap)
 * if there is no room, NULL with a warning for size 0. */
/* @orig main_rel 0x000045D0 */
void* alloc_malloc(s32 heap, u32 size, const char* file, s32 line) {
    void* ptr;

    if (size == 0) {
        OSReport("Alloc: warning : allocate size is 0.\n");
        return NULL;
    }
    ptr = heap_alloc_debug(heap, size, file, line);
    if (ptr == NULL) {
        heap_check(heap);
        return NULL;
    }
    return ptr;
}

/* alloc_malloc (inlined in the original), then the block is cleared. */
/* @orig main_rel 0x00004630 */
void* alloc_calloc(s32 heap, u32 size, const char* file, s32 line) {
    void* ptr = alloc_malloc(heap, size, file, line);

    /* (also when the allocation failed: a crash on the console too) */
    lcmem_fill(ptr, 0, size);
    return ptr;
}

/* Frees ptr from heap; file / line give the source position of the call. A NULL ptr stops the game
 * (OSPanic). */
/* @orig main_rel 0x000046B4 */
void alloc_free(s32 heap, void* ptr, const char* file, s32 line) {
    if (ptr == NULL) {
        OSPanic(file, line, "Cannot free memory.");
    }
    heap_free_debug(heap, ptr, file, line);
}

/* Frees ptr after the given number of frames (alloc.c, main_rel 0x4928, counts them down), e.g.
 * memory the GPU may still read. */
/* @orig main_rel 0x00004730 */
void alloc_free_delayed(s32 heap, void* ptr, u32 frames, const char* file, s32 line) {
    FreeDelayEntry* entry;
    s32 left;

    if (ptr == NULL) {
        OSPanic(file, line, "Cannot free memory.");
    }
    if (frames == 0) {
        alloc_free(heap, ptr, file, line); /* (inlined in the original) */
        /* the original goes on and also queues the freed block with 0 frames: the countdown wraps and
         * the entry stays in use (practically) for ever */
    }
    entry = g_free_delay_list;
    for (left = FREE_DELAY_NUM; left != 0; left--) {
        if (entry->ptr == NULL) {
            break;
        }
        entry++;
    }
    if (left == 0) {
        OSPanic(file, line, "Not enought [free delay elem].");
    }
    entry->heap = heap;
    entry->frames = frames;
    entry->ptr = ptr;
}

/* Allocates size bytes, aligned to align, from the top of the free extended memory (development
 * hardware only, see AV_FLAG_EXT_MEM); NULL if there is no room.
 * port: address arithmetic as in the original (the alignment is of the address itself); without
 * extended memory both bounds are NULL and the result is meaningless, as on the console. */
/* @orig main_rel 0x000048B0 */
void* alloc_ext_mem_top(u32 size, u32 align) {
    uintptr_t addr = ((uintptr_t)g_av_ext_mem_hi - size) / align * align;

    if (addr < (uintptr_t)g_av_ext_mem_lo) {
        return NULL;
    }
    g_av_ext_mem_hi = (u8*)addr;
    return g_av_ext_mem_hi;
}

/* Allocates size bytes, aligned to align, from the bottom of the free extended memory; NULL if there
 * is no room. */
/* @orig main_rel 0x000048E8 */
void* alloc_ext_mem_bottom(u32 size, u32 align) {
    uintptr_t addr = (((uintptr_t)g_av_ext_mem_lo - 1) / align + 1) * align;
    uintptr_t end = addr + size;

    if (end > (uintptr_t)g_av_ext_mem_hi) {
        return NULL;
    }
    g_av_ext_mem_lo = (u8*)end;
    return (u8*)addr;
}
