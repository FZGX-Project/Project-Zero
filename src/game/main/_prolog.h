/* _prolog.h - main.rel main.c (funcdb unit "_prolog"; the module entry _prolog itself is the main
 * loop): start-up buffers, the car data and language files, the mode / submode state machine, the
 * controller input (reading, steering wheels, stick calibration, button assignment, key repeat) and
 * a few timers; then the event lists (per-frame functions in priority levels) and the heap /
 * allocation wrappers (probably the start of alloc.c, see the alloc section). */
/* Subsystem document: docs/game/program.md */
#ifndef FZGX_MAIN__PROLOG_H
#define FZGX_MAIN__PROLOG_H

#define UNIT_main_rel__prolog

#include "game.h"
#include "cri/cri_mwsfd.h"

/* ------------------------------------------------------------------------------------------------
 * Controllers
 * --------------------------------------------------------------------------------------------- */

/* Button state of one controller, updated once per frame from its PADStatus by pad_update. */
typedef struct PadButtons {
    /* 0x00 */ u16 held;           /* PAD_BUTTON_* held now */
    /* 0x02 */ u16 stick;          /* PAD_STICK_* directions now (pad_get_dirs) */
    /* 0x04 */ u16 prev_held;      /* held of the previous frame */
    /* 0x06 */ u16 prev_stick;     /* stick of the previous frame */
    /* 0x08 */ u16 pressed;        /* held & ~prev_held */
    /* 0x0A */ u16 stick_pressed;  /* stick & ~prev_stick */
    /* 0x0C */ u16 released;       /* prev_held & ~held */
    /* 0x0E */ u16 stick_released; /* prev_stick & ~stick */
    /* A union of one member each: accesses through a union may alias any type, so the compiler keeps the loads and
       stores of these fields in the order of the console's code; a plain field would let it reorder them. */
    /* 0x10 */ union {
        u16 repeat; /* pressed with key repeat: set on the press, then after 20 frames every 4 */
    };
    /* 0x12 */ union {
        u16 stick_repeat; /* stick_pressed with key repeat (faster the further the stick is out) */
    };
} PadButtons; /* size = 0x14 */

/* Bits of PadButtons.stick (pad_get_dirs): the control stick, the C stick, and the analog L/R
 * triggers and A/B buttons past a threshold (with hysteresis). */
#define PAD_STICK_LEFT 0x0001
#define PAD_STICK_RIGHT 0x0002
#define PAD_STICK_DOWN 0x0004
#define PAD_STICK_UP 0x0008
#define PAD_SUBSTICK_LEFT 0x0010
#define PAD_SUBSTICK_RIGHT 0x0020
#define PAD_SUBSTICK_DOWN 0x0040
#define PAD_SUBSTICK_UP 0x0080
#define PAD_TRIGGER_L_ANALOG 0x0100
#define PAD_TRIGGER_R_ANALOG 0x0200
#define PAD_ANALOG_A 0x0400
#define PAD_ANALOG_B 0x0800

/* The analog values of one controller. */
typedef struct PadAnalogValues {
    /* 0x00 */ s8 stick_x;
    /* 0x01 */ s8 stick_y;
    /* 0x02 */ s8 substick_x;
    /* 0x03 */ s8 substick_y;
    /* 0x04 */ u8 trigger_l;
    /* 0x05 */ u8 trigger_r;
    /* 0x06 */ u8 analog_a;
    /* 0x07 */ u8 analog_b;
} PadAnalogValues; /* size = 0x8 */

/* Analog values of one controller, copied from its (clamped) PADStatus once per frame by
 * pad_update. */
typedef struct PadAnalog {
    union {
        struct {
            /* 0x00 */ s8 stick_x;
            /* 0x01 */ s8 stick_y;
            /* 0x02 */ s8 substick_x;
            /* 0x03 */ s8 substick_y;
            /* 0x04 */ u8 trigger_l;
            /* 0x05 */ u8 trigger_r;
            /* 0x06 */ u8 analog_a;
            /* 0x07 */ u8 analog_b;
        };
        /* 0x00 */ PadAnalogValues now; /* the same values as one record */
    };
    /* 0x08 */ PadAnalogValues prev; /* the values of the previous frame */
} PadAnalog;                          /* size = 0x10 */

/* The same values scaled to floats: sticks -1..1 (after the gate calibration), triggers 0..1,
 * analog A/B the raw value / 100. */
typedef struct PadAnalogF {
    /* 0x00 */ f32 stick_x;
    /* 0x04 */ f32 stick_y;
    /* 0x08 */ f32 substick_x;
    /* 0x0C */ f32 substick_y;
    /* 0x10 */ f32 trigger_l;
    /* 0x14 */ f32 trigger_r;
    /* 0x18 */ f32 analog_a;
    /* 0x1C */ f32 analog_b;
} PadAnalogF; /* size = 0x20 */

/* The machine controls of one player, made from the controller by the button assignment
 * (PadConfig) once per frame (pad_update). */
typedef struct PadControl {
    /* 0x00 */ u8 flags;  /* PAD_CONTROL_* */
    /* 0x01 */ s8 steer;  /* -100..100 (PadConfig.steer) */
    /* 0x02 */ s8 pitch;  /* -100..100 (PadConfig.pitch) */
    /* 0x03 */ s8 strafe; /* -100..100 (PadConfig.strafe) */
    /* 0x04 */ u8 accel;  /* 0..100 (PadConfig.accel) */
    /* 0x05 */ u8 brake;  /* 0..100 (PadConfig.brake) */
} PadControl; /* size = 0x6 */

/* PadControl.flags */
#define PAD_CONTROL_DIR_PLUS 0x01    /* PadConfig.dir: the "+" input of its pairs */
#define PAD_CONTROL_DIR_MINUS 0x02   /* PadConfig.dir: the "-" input */
#define PAD_CONTROL_ACCEL_FULL 0x04  /* accel above 97% */
#define PAD_CONTROL_BRAKE_FULL 0x08  /* brake above 97% */
#define PAD_CONTROL_STRAFE_BOTH 0x10 /* both directions of the strafe input at once */
#define PAD_CONTROL_ACTION_Z 0x20    /* PadConfig.action_z (Z by default) */
#define PAD_CONTROL_ACTION_Y 0x40    /* PadConfig.action_y (Y by default) */
#define PAD_CONTROL_ACTION_X 0x80    /* PadConfig.action_x (X by default) */

/* PadControl as floats (value / 100). */
typedef struct PadControlF {
    /* 0x00 */ f32 steer;
    /* 0x04 */ f32 pitch;
    /* 0x08 */ f32 strafe;
    /* 0x0C */ f32 accel;
    /* 0x10 */ f32 brake;
} PadControlF; /* size = 0x14 */

/* Input spec of a button-like control (PadConfig.accel, brake, action_*): PAD_BUTTON_* buttons in
 * bits 0..11 and PAD_STICK_* directions shifted by PAD_SPEC_DIR_SHIFT; the analog value is the
 * strongest of them (a button counts 100). */
#define PAD_SPEC_NONE 0x80000000u   /* not assigned */
#define PAD_SPEC_BUTTONS 0x00000F7Fu
#define PAD_SPEC_DIRS 0x00FFF000u
#define PAD_SPEC_DIR_SHIFT 12
/* Input spec of an axis (PadConfig.steer, pitch, strafe): bits 0..3 select pairs of buttons
 * (-25 / +25 per frame), bits 4..9 analog sources (the one with the largest magnitude wins). */
#define PAD_AXIS_NONE 0x8000          /* not assigned */
#define PAD_AXIS_PAIRS 0x000F         /* LEFT/RIGHT, DOWN/UP, B/A, Y/X */
#define PAD_AXIS_ANALOG 0x03F0
#define PAD_AXIS_STICK_X 0x0010
#define PAD_AXIS_STICK_Y 0x0020
#define PAD_AXIS_SUBSTICK_X 0x0040
#define PAD_AXIS_SUBSTICK_Y 0x0080
#define PAD_AXIS_TRIGGERS 0x0100      /* trigger_r - trigger_l */
#define PAD_AXIS_ANALOG_AB 0x0200     /* analog_a - analog_b */

/* Button assignment for one kind of controller. */
typedef struct PadConfig {
    /* 0x00 */ u16 steer;    /* axis spec -> PadControl.steer */
    /* 0x02 */ u16 strafe;   /* axis spec -> PadControl.strafe, PAD_CONTROL_STRAFE_BOTH */
    /* 0x04 */ u16 pitch;    /* axis spec -> PadControl.pitch */
    /* 0x06 */ u16 dir;      /* direction spec (pairs of buttons or stick directions) ->
                                PAD_CONTROL_DIR_PLUS / MINUS */
    /* 0x08 */ u32 accel;    /* input spec -> PadControl.accel */
    /* 0x0C */ u32 brake;    /* input spec -> PadControl.brake */
    /* 0x10 */ u32 action_x; /* input spec -> PAD_CONTROL_ACTION_X */
    /* 0x14 */ u32 action_z; /* input spec -> PAD_CONTROL_ACTION_Z */
    /* 0x18 */ u32 action_y; /* input spec -> PAD_CONTROL_ACTION_Y */
} PadConfig; /* size = 0x1C */

/* The button assignments of one controller port (saved on the memory card). */
typedef struct PadConfigSet {
    /* 0x00 */ PadConfig pad;          /* controller */
    /* 0x1C */ PadConfig wheel;        /* steering wheel */
    /* 0x38 */ PadConfig wheel_pedals; /* steering wheel with pedals */
} PadConfigSet;                        /* size = 0x54 */

/* Kind of controller in a port (pad_get_kind). */
#define PAD_KIND_NONE 0
#define PAD_KIND_CONTROLLER 1   /* GameCube controller (also WaveBird) */
#define PAD_KIND_WHEEL 2        /* steering wheel */
#define PAD_KIND_WHEEL_PEDALS 3 /* steering wheel with pedals */
#define PAD_KIND_FIXED 4        /* (never set) a fixed button assignment */

/* Points of a stick gate (an octagon). */
#define PAD_GATE_POINTS 8

/* g_pad_type (g_pad_type): SIProbe result of each port (SI_GC_*, SI_ERROR_*). */
extern u32 g_pad_type[PAD_MAX_CONTROLLERS];
/* g_pad_status_raw (g_pad_status_raw): this frame's PADStatus of each port, before PADClampCircle
 * (steering wheels already converted). */
extern PADStatus g_pad_status_raw[PAD_MAX_CONTROLLERS];
/* port: the comparison harness (src/app/parity_game.c): the buffer of the main loop's PADRead (s_pad_status), to tell
 * that read from the retrace callback's. */
const PADStatus* pad_get_main_read_buffer(void);
/* g_pad_buttons (g_pad_buttons): one per controller port. */
extern PadButtons g_pad_buttons[PAD_MAX_CONTROLLERS];
/* g_pad_analog (g_pad_analog): one per controller port. */
extern PadAnalog g_pad_analog[PAD_MAX_CONTROLLERS];
/* g_pad_control (g_pad_control): the machine controls of each port. */
extern PadControl g_pad_control[PAD_MAX_CONTROLLERS];
/* g_pad_config (g_pad_config): button assignment of each port (pad_reset_config sets the
 * defaults; saved on the memory card). */
extern PadConfigSet g_pad_config[PAD_MAX_CONTROLLERS];
/* g_pad_config_default (g_pad_config_default): the default assignment of every port (pad_reset_config,
 * the option module). */
extern const PadConfigSet g_pad_config_default;
/* g_pad_analog_f (g_pad_analog_f): the calibrated analog values of each port as floats. */
extern PadAnalogF g_pad_analog_f[PAD_MAX_CONTROLLERS];
/* g_pad_control_f (g_pad_control_f): g_pad_control as floats. */
extern PadControlF g_pad_control_f[PAD_MAX_CONTROLLERS];
/* g_pad_control_pressed (g_pad_control_pressed): PadControl.flags set this frame and not in the last. */
extern u8 g_pad_control_pressed[PAD_MAX_CONTROLLERS];
/* g_pad_buttons_all (g_pad_buttons_all): all controllers merged. */
extern PadButtons g_pad_buttons_all;
/* Entries of g_car_strafe_ramp (the dtk object g_car_strafe_ramp is 8 bytes). */
#define CAR_STRAFE_RAMP_NUM 8
/* g_car_strafe_ramp (g_car_strafe_ramp, between this unit's pad and debug .bss; used by game.c and car.c only):
 * per racer, game.c copies g_pad_ax_controls of the racer into it (main_rel 0x331EC); car.c reads it per
 * player: non-zero makes control modes 2 and 3 (Car.control_mode) read the strafe input through
 * car_input_strafe_ramp (ramped input, double tap side attack). */
extern u8 g_car_strafe_ramp[CAR_STRAFE_RAMP_NUM];

/* g_pad_gate (g_pad_gate): calibrated gate (the octagon the stick moves in) of the control
 * stick [0] and the C stick [1] of each port; saved on the memory card, set by the option module. */
extern s8 g_pad_gate[2][PAD_MAX_CONTROLLERS][PAD_GATE_POINTS][2];
/* g_pad_deadzone (g_pad_deadzone): dead zone (x, y) of the control stick [0] and the C stick [1]
 * of each port, in percent. */
extern u8 g_pad_deadzone[2][PAD_MAX_CONTROLLERS][2];
/* g_pad_wheel_range (g_pad_wheel_range): steering wheel travel to the right [0] and left [1]. */
extern u8 g_pad_wheel_range[PAD_MAX_CONTROLLERS][2];
/* g_pad_wheel_deadzone (g_pad_wheel_deadzone): steering wheel dead zone right [0] and left [1]. */
extern u8 g_pad_wheel_deadzone[PAD_MAX_CONTROLLERS][2];
/* g_pad_ax_controls (g_pad_ax_controls): the "AX Controls" switch of each port's button assignment, 1 (on)
 * at boot, saved on the memory card. The option module sets it (not offered for a GameCube controller);
 * game.c copies a racer's byte into g_car_strafe_ramp (and into a recorded replay). Not used by this unit. */
extern u8 g_pad_ax_controls[PAD_MAX_CONTROLLERS];

void pad_apply_gate(s8* x, s8* y, const s8 (*gate)[2], const u8* deadzone);
s8 pad_wheel_axis(s8 x, const u8* range, const u8* deadzone);
void pad_init(void);
void pad_update(void);
void pad_poll_buttons(void);
void pad_reset_config(void);
u8 pad_get_kind(s32 chan);
void pad_clear_extra_buttons(void);

/* ------------------------------------------------------------------------------------------------
 * Car data (game/cardata.lz)
 * --------------------------------------------------------------------------------------------- */

/* Machines of cardata.lz (one record each). */
#define CARDATA_MACHINE_NUM 41
/* Custom machine part categories (body, cockpit, booster) and parts per category. */
#define CARDATA_PART_CATEGORY_NUM 3
#define CARDATA_PART_NUM 25

/* One machine (or custom part) parameter record of cardata.lz. In the file the records are 0xB4
 * bytes of little-endian words; main_load_car_data converts them into this native form. */
typedef struct CarParam {
    /* 0x00 */ const char* name; /* machine name (parts: one shared name) */
    /* 0x04 */ f32 stats[17];    /* the driving parameters (slots CAR_PARAM_WEIGHT ... below) */
    /* 0x48 */ u8 byte_params[4];       /* the byte parameters (not byte-swapped by the original; slots
                                           CAR_PARAM_BYTE_GRIP_HOLD_LEN and CAR_PARAM_BYTE_FLAGS below; nothing reads
                                           bytes 2 and 3) */
    /* 0x4C */ f32 view_and_points[26]; /* two camera factors, then the contact points and the wall corners (slots
                                           CAR_PARAM_CAMERA_TURN_FOLLOW ... below) */
} CarParam; /* size = 0xB4 (console) */

/* Slots of CarParam.stats. coli_car_set_param copies each into the Car field of the same name
 * (CAR_PARAM_WEIGHT into Car.mass, CAR_PARAM_BOOST_STRENGTH times 0.57); the machine selection shows
 * CAR_PARAM_WEIGHT in kg and draws the performance shape from some of them (sel_disp_machine_shape). */
#define CAR_PARAM_WEIGHT 0
#define CAR_PARAM_ACCELERATION 1
#define CAR_PARAM_TOP_SPEED 2
#define CAR_PARAM_GRIP_LIMIT 3
#define CAR_PARAM_SLIDE_GRIP_LIMIT 4
#define CAR_PARAM_SIDE_GRIP_STRENGTH 5
#define CAR_PARAM_DRIFT_FACTOR 6
#define CAR_PARAM_TURN_TORQUE 7
#define CAR_PARAM_STRAFE_TURN_TORQUE 8
#define CAR_PARAM_STRAFE_THRUST_ANGLE 9
#define CAR_PARAM_STEER_THRUST_ANGLE 10
#define CAR_PARAM_SLIDE_SPIN_DAMPING 11
#define CAR_PARAM_BOOST_STRENGTH 12
#define CAR_PARAM_BOOST_DURATION 13
#define CAR_PARAM_SIDE_DRAG 14
#define CAR_PARAM_THROTTLE_DECAY 15
#define CAR_PARAM_DAMAGE_FACTOR 16

/* Slots of CarParam.byte_params (coli_car_set_param reads them; a machine of parts gets the sum of its parts'
 * CAR_PARAM_BYTE_GRIP_HOLD_LEN and the bitwise or of their CAR_PARAM_BYTE_FLAGS, sel_get_parts_param). */
/* copied into Car.grip_hold_len (the frames of the grip hold) */
#define CAR_PARAM_BYTE_GRIP_HOLD_LEN 0
/* bits: CAR_PARAM_BYTE_FLAG_NO_SCRAPE_CAMERA; CAR_PARAM_BYTE_FLAG_02 sets or clears CAR_FLAG_80000000, a machine
 * flag nothing reads */
#define CAR_PARAM_BYTE_FLAGS 1
/* the bit of CAR_PARAM_BYTE_FLAGS that sets or clears the machine's CAR_FLAG_NO_SCRAPE_CAMERA */
#define CAR_PARAM_BYTE_FLAG_NO_SCRAPE_CAMERA 0x01
/* the bit of CAR_PARAM_BYTE_FLAGS that sets or clears the machine's CAR_FLAG_80000000 (coli_car_set_param), which
 * nothing reads */
#define CAR_PARAM_BYTE_FLAG_02 0x02

/* Slots of CarParam.view_and_points: the two camera factors (copied into Car.camera_turn_follow and
 * Car.camera_up_follow), then two blocks of four points (x, y, z each, in the machine's frame; coli_car_init):
 * point n's x is at the block's slot + 3 * n. */
#define CAR_PARAM_CAMERA_TURN_FOLLOW 0
#define CAR_PARAM_CAMERA_UP_FOLLOW 1
#define CAR_PARAM_CONTACT_POINTS 2 /* the four contact points (their local_pos) */
#define CAR_PARAM_WALL_CORNERS 14  /* the four wall collision corners (their local_pos) */

/* g_car_machine_params / g_car_part_params: the records of cardata.lz.
 * port: the console maps cardata.lz read-only at 0x23800000 with the page table (machines at
 * 0x23800000, parts at 0x23801F04); code that reads those addresses uses these arrays. */
extern CarParam g_car_machine_params[CARDATA_MACHINE_NUM];
extern CarParam g_car_part_params[CARDATA_PART_CATEGORY_NUM][CARDATA_PART_NUM];

void main_load_car_data(void);

/* ------------------------------------------------------------------------------------------------
 * Modes and submodes
 * --------------------------------------------------------------------------------------------- */

/* Modes (index of s_mode_table; names as in the table). */
enum {
    MD_ADV, /* 0 */
    MD_SEL, /* 1 */
    MD_GAME, /* 2 */
    MD_OPTION, /* 3 */
    MD_TEST, /* 4 */
    MD_CUSTOMIZE, /* 5 */
    MD_CARCOLCHG, /* 6 */
    MD_ACSETUP, /* 7 */
    MD_MOVIE, /* 8 */
    MD_STORY, /* 9 */
    MD_TITLE, /* 10 */
    MD_TESTMODE, /* 11 */
    MD_REPLAY, /* 12 */
    MD_PILOTPOINT, /* 13 */
    MD_WINNING, /* 14 */
    MD_PROFILE, /* 15 */
    MD_INTERVIEW, /* 16 */
    MD_ERRORDISP, /* 17 */
    MD_NUM
};

/* Submodes (index of s_submode_table; names as in the table). */
enum {
    SMD_ADV_TOP, /* 0 */
    SMD_ADV_PROG, /* 1 */
    SMD_ADV_LOGO, /* 2 */
    SMD_ADV_DEMO, /* 3 */
    SMD_ADV_MEMCARD, /* 4 */
    SMD_ADV_DMY2, /* 5 */
    SMD_ADV_DMY3, /* 6 */
    SMD_ADV_DMY4, /* 7 */
    SMD_ADV_DMY5, /* 8 */
    SMD_ADV_DMY6, /* 9 */
    SMD_ADV_DMY7, /* 10 */
    SMD_ADV_DMY8, /* 11 */
    SMD_ADV_BOTTOM, /* 12 */
    SMD_SEL_TOP, /* 13 */
    SMD_SEL_MODE, /* 14 */
    SMD_SEL_COURSE, /* 15 */
    SMD_SEL_MACHINE, /* 16 */
    SMD_SEL_COM, /* 17 */
    SMD_SEL_CONFIG, /* 18 */
    SMD_SEL_MAGCARD, /* 19 */
    SMD_SEL_CUST_LOAD, /* 20 */
    SMD_SEL_CHALLENGER_STANDBY, /* 21 */
    SMD_SEL_CHALLENGER_WAIT, /* 22 */
    SMD_SEL_MAGCARD_BUY, /* 23 */
    SMD_SEL_MAG_NAME_INPUT, /* 24 */
    SMD_SEL_MAGCARD_DATA, /* 25 */
    SMD_SEL_CAUTION, /* 26 */
    SMD_SEL_MEMCARD_CHECK, /* 27 */
    SMD_SEL_GAMEDATA_LOAD, /* 28 */
    SMD_SEL_CUSTDATA_LOAD, /* 29 */
    SMD_SEL_MAGCARD_SUCCEED, /* 30 */
    SMD_SEL_CARD_ALL, /* 31 */
    SMD_SEL_SINGLECHECK, /* 32 */
    SMD_SEL_RECORD, /* 33 */
    SMD_SEL_START_YOUR_ENGINE, /* 34 */
    SMD_SEL_BOTTOM, /* 35 */
    SMD_GAME_TOP, /* 36 */
    SMD_GAME_COURSE_INTRO, /* 37 */
    SMD_GAME_CUSTOMIZE, /* 38 */
    SMD_GAME_COURSE_VIEW, /* 39 */
    SMD_GAME_RACE_START, /* 40 */
    SMD_GAME_RACE, /* 41 */
    SMD_GAME_RACE_RESULT, /* 42 */
    SMD_GAME_FAIL_RESULT, /* 43 */
    SMD_GAME_PILOTPOINT, /* 44 */
    SMD_GAME_OVER, /* 45 */
    SMD_GAME_TICKET, /* 46 */
    SMD_GAME_DMY2, /* 47 */
    SMD_GAME_DMY3, /* 48 */
    SMD_GAME_DMY4, /* 49 */
    SMD_GAME_BOTTOM, /* 50 */
    SMD_TEST_TOP, /* 51 */
    SMD_TEST_MENU, /* 52 */
    SMD_TEST_INPUT, /* 53 */
    SMD_TEST_DIP, /* 54 */
    SMD_TEST_MOTION, /* 55 */
    SMD_TEST_BITMAP, /* 56 */
    SMD_TEST_ARAMFONT, /* 57 */
    SMD_TEST_STGCHK, /* 58 */
    SMD_TEST_CARCHK, /* 59 */
    SMD_TEST_MODEL, /* 60 */
    SMD_TEST_SOUND, /* 61 */
    SMD_TEST_PHYS, /* 62 */
    SMD_TEST_CLOTH, /* 63 */
    SMD_TEST_PARTS, /* 64 */
    SMD_TEST_NAME_ENTRY, /* 65 */
    SMD_TEST_RUN, /* 66 */
    SMD_TEST_DMY2, /* 67 */
    SMD_TEST_DMY3, /* 68 */
    SMD_TEST_DMY4, /* 69 */
    SMD_TEST_DMY5, /* 70 */
    SMD_TEST_DMY6, /* 71 */
    SMD_TEST_DMY7, /* 72 */
    SMD_TEST_BOTTOM, /* 73 */
    SMD_OPTION_TOP, /* 74 */
    SMD_OPTION_MENU, /* 75 */
    SMD_OPTION_SAVE_WAIT, /* 76 */
    SMD_OPTION_CTRL_MENU, /* 77 */
    SMD_OPTION_CARD_MENU, /* 78 */
    SMD_OPTION_WIDE, /* 79 */
    SMD_OPTION_CALIB, /* 80 */
    SMD_OPTION_RUMBLE, /* 81 */
    SMD_OPTION_PCUST, /* 82 */
    SMD_OPTION_CARD_MANAGE, /* 83 */
    SMD_OPTION_CARD_GDATA, /* 84 */
    SMD_OPTION_DMY1, /* 85 */
    SMD_OPTION_DMY2, /* 86 */
    SMD_OPTION_DMY3, /* 87 */
    SMD_OPTION_DMY4, /* 88 */
    SMD_OPTION_DMY5, /* 89 */
    SMD_OPTION_BOTTOM, /* 90 */
    SMD_CUST_TOP, /* 91 */
    SMD_CUST_MENU, /* 92 */
    SMD_CUST_MEMCARD_SAVE, /* 93 */
    SMD_CUST_MEMCARD_LOAD, /* 94 */
    SMD_CUST_GARAGE, /* 95 */
    SMD_CUST_FZCAR_SEL, /* 96 */
    SMD_CUST_GARAGE_MENU, /* 97 */
    SMD_CUST_EMB_TOPMENU, /* 98 */
    SMD_CUST_EMB_MENU, /* 99 */
    SMD_CUST_EMB_MAKER, /* 100 */
    SMD_CUST_EMB_PRO, /* 101 */
    SMD_CUST_EMB_MEM, /* 102 */
    SMD_CUST_SHOP_MENU, /* 103 */
    SMD_CUST_PASTE, /* 104 */
    SMD_CUST_MACHINE_NAME, /* 105 */
    SMD_CUST_PILOT_SEL, /* 106 */
    SMD_CUST_PARTS_CUST, /* 107 */
    SMD_CUST_COLCH_MENU, /* 108 */
    SMD_CUST_CAR_SHOP_MENU, /* 109 */
    SMD_CUST_SHOP_TOP, /* 110 */
    SMD_CUST_ITEM_SHOP, /* 111 */
    SMD_CUST_BOTTOM, /* 112 */
    SMD_CARCOLCHG_TOP, /* 113 */
    SMD_CARCOLCHG_MENU, /* 114 */
    SMD_CARCOLCHG_SELCAR, /* 115 */
    SMD_CARCOLCHG_LOAD, /* 116 */
    SMD_CARCOLCHG_SAVE, /* 117 */
    SMD_CARCOLCHG_SELMATE, /* 118 */
    SMD_CARCOLCHG_CHGCOL, /* 119 */
    SMD_CARCOLCHG_EZSEL, /* 120 */
    SMD_CARCOLCHG_BOTTOM, /* 121 */
    SMD_ACSETUP_TOP, /* 122 */
    SMD_ACSETUP_MOTOR, /* 123 */
    SMD_ACSETUP_COM, /* 124 */
    SMD_ACSETUP_MAGCARD, /* 125 */
    SMD_ACSETUP_DIMMCLEAR, /* 126 */
    SMD_ACSETUP_CALIBRATION, /* 127 */
    SMD_ACSETUP_BOTTOM, /* 128 */
    SMD_MOVIE_TOP, /* 129 */
    SMD_MOVIE_TEST, /* 130 */
    SMD_MOVIE_MPEG, /* 131 */
    SMD_MOVIE_BOTTOM, /* 132 */
    SMD_STORY_TOP, /* 133 */
    SMD_STORY_START, /* 134 */
    SMD_STORY_SEL_SCN, /* 135 */
    SMD_STORY_OPENING, /* 136 */
    SMD_STORY_MISSION, /* 137 */
    SMD_STORY_CAR_SETTING, /* 138 */
    SMD_STORY_RACE_START, /* 139 */
    SMD_STORY_RACE, /* 140 */
    SMD_STORY_RACE_RESULT, /* 141 */
    SMD_STORY_RACE_FALLOUT, /* 142 */
    SMD_STORY_RACE_BROKEN, /* 143 */
    SMD_STORY_NEXT, /* 144 */
    SMD_STORY_FAIL, /* 145 */
    SMD_STORY_MOVIE, /* 146 */
    SMD_STORY_ENDING, /* 147 */
    SMD_STORY_AFT_ENDING, /* 148 */
    SMD_STORY_GAMEOVER, /* 149 */
    SMD_STORY_DMY1, /* 150 */
    SMD_STORY_BOTTOM, /* 151 */
    SMD_TITLE_TOP, /* 152 */
    SMD_TITLE_PROG, /* 153 */
    SMD_TITLE_MEMCARD, /* 154 */
    SMD_TITLE_MAIN, /* 155 */
    SMD_TITLE_DEMO, /* 156 */
    SMD_TITLE_MENU, /* 157 */
    SMD_TITLE_LOGO, /* 158 */
    SMD_TITLE_WARNING, /* 159 */
    SMD_TITLE_OPERATION, /* 160 */
    SMD_TITLE_RATING, /* 161 */
    SMD_TITLE_CARD, /* 162 */
    SMD_TITLE_RANKING, /* 163 */
    SMD_TITLE_MOVIE, /* 164 */
    SMD_TITLE_BOTTOM, /* 165 */
    SMD_REPLAY_TOP, /* 166 */
    SMD_REPLAY_MENU, /* 167 */
    SMD_REPLAY_WATCH, /* 168 */
    SMD_REPLAY_WAIT, /* 169 */
    SMD_REPLAY_BOTTOM, /* 170 */
    SMD_PP_TOP, /* 171 */
    SMD_PP_PREPARE, /* 172 */
    SMD_PP_RESULT_POINT, /* 173 */
    SMD_PP_GARAGE, /* 174 */
    SMD_PP_PASSWORD, /* 175 */
    SMD_PP_MACHINE_GET, /* 176 */
    SMD_PP_MEMCARD, /* 177 */
    SMD_PP_GAMEOVER, /* 178 */
    SMD_PP_DEST, /* 179 */
    SMD_PP_DMY4, /* 180 */
    SMD_PP_BOTTOM, /* 181 */
    SMD_WIN_TOP, /* 182 */
    SMD_WIN_MENU, /* 183 */
    SMD_WIN_WINNING, /* 184 */
    SMD_WIN_INTERVIEW, /* 185 */
    SMD_WIN_RUNNING, /* 186 */
    SMD_WIN_PODIUM, /* 187 */
    SMD_WIN_DEST, /* 188 */
    SMD_WIN_BOTTOM, /* 189 */
    SMD_PROFILE_TOP, /* 190 */
    SMD_PROFILE_MENU, /* 191 */
    SMD_DRIVER_PROFILE, /* 192 */
    SMD_MACHINE_PROFILE, /* 193 */
    SMD_MOVIE_PROFILE, /* 194 */
    SMD_PROFILE_BOTTOM, /* 195 */
    SMD_INT_TOP, /* 196 */
    SMD_INT_MENU, /* 197 */
    SMD_INT_INTERVIEW, /* 198 */
    SMD_INT_BOTTOM, /* 199 */
    SMD_NUM
};

/* The mode state machine (mode_update, once per frame): a change of g_game_next_mode or
 * g_game_next_submode is carried out at the start of the next update, or right after the update of
 * the mode / submode that requested it. */

/* g_game_mode (g_game_mode): the current mode (MD_*, index of the mode table s_mode_table,
 * 0x30 bytes per mode), -1: none. */
extern s16 g_game_mode;
/* g_game_submode (g_game_submode): the current submode (SMD_*, index of the submode table
 * s_submode_table, 0x2C bytes per submode), -1: none. */
extern s16 g_game_submode;
/* g_game_prev_mode (g_game_prev_mode), g_game_prev_submode (g_game_prev_submode): the ones left last. */
extern s16 g_game_prev_mode;
extern s16 g_game_prev_submode;
/* g_game_next_mode (g_game_next_mode), g_game_next_submode (g_game_next_submode): requested change, -1:
 * none. */
extern s16 g_game_next_mode;
extern s16 g_game_next_submode;
/* g_game_mode_draw_early (g_game_mode_draw_early): mode_set_draw_early; non-zero: the mode's draw function
 * runs right after the submode update, also on frames that change the submode. */
extern s32 g_game_mode_draw_early;

void mode_init(void);
void mode_update(void);
void mode_set_draw_early(s32 on);
/* port: diagnostics (the session log, src/app): the name of a mode / submode as in the game's tables ("MD_GAME",
 * "SMD_GAME_RACE"); "-" for -1, NULL for other values outside the tables. */
const char* mode_get_name(s32 mode);
const char* submode_get_name(s32 submode);
/* The submode functions of the submodes without functions of their own (also used by the submode
 * tables of the menu modules): init reports the submode, update and exit do nothing. */
void submode_error_init(void);
void submode_error_update(void);
void submode_error_exit(void);

/* ------------------------------------------------------------------------------------------------
 * Main loop and start-up
 * --------------------------------------------------------------------------------------------- */

/* Three-letter codes of the pilots (g_pilot_codes). */
#define MAIN_PILOT_NUM 41

/* g_main_frame_vsyncs (g_main_frame_vsyncs): retraces the last frame of the main loop took. */
extern u32 g_main_frame_vsyncs;
/* g_main_measured_usec (g_main_measured_usec): microseconds the main loop measures each frame around
 * the end of the frame (main.dol 0x8006FEFC, the retrace wait and frame buffer flip, and
 * GXReadGPMetric). */
extern u32 g_main_measured_usec;
/* g_main_fifo_free (lbl_1_bss_8, in the dtk object g_main_measured_usec): bytes of the 768 KB CPU FIFO the
 * last frame left free (written every frame by main_prolog; no code reads it). */
extern u32 g_main_fifo_free;
/* g_main_work_buffer (g_main_work_buffer, first word of a 0x48-byte dtk object): 0x18000 bytes reserved
 * at start-up by main_reserve_buffers (given to font.c, main_rel 0x54868). */
extern void* g_main_work_buffer;
/* g_main_frame_interval (g_main_frame_interval): retraces per frame (1 at start-up), handed to main.dol by
 * main_apply_frame_interval. */
extern s32 g_main_frame_interval;
/* g_submode_timer (g_submode_timer, first word of an 8-byte dtk object): a frame countdown the
 * submodes of the menu modules use (the title screen: frames until the logos start again). */
extern s32 g_submode_timer;
/* g_submode_cursor (the byte after g_submode_timer in its dtk object): the cursor of a menu module's menu: the
 * debug menus of the car_colchg, movie and customize modules and the option module's top menu keep the cursor
 * entry in it; the sel module sets it to 13 (SMD_SEL_TOP) when it starts, together with g_submode_timer. */
extern u8 g_submode_cursor;

/* MainState.movie_skip_buttons: buttons that end a movie of the movie mode (fze.movie.rel); the
 * one that did is left in MainState.movie_skip_button. */
#define MAIN_MOVIE_SKIP_A 0x01     /* PAD_BUTTON_A */
#define MAIN_MOVIE_SKIP_B 0x02     /* PAD_BUTTON_B */
#define MAIN_MOVIE_SKIP_START 0x04 /* PAD_BUTTON_START */

/* g_main_state: state the menu modules hand each other - mostly the parameters of the
 * next movie of the movie mode (MD_MOVIE copies them when it starts) and its result. Cleared by
 * main_prolog (0x20 bytes); the dtk object g_main_state (0x2C bytes) also covers the two GP metric
 * counters main_prolog reads every frame (s_main_gp_metric, main.c) and 4 unused bytes. */
typedef struct MainState {
    /* 0x00 */ u8 movie_language;     /* g_language of the movie's texts (the caption files
                                         "<movie>e.txt", "g", "f", "i"); 0xFF: no captions */
    /* 0x01 */ u8 movie_ruby;         /* non-zero: the captions show furigana (font_set_ruby_display; the
                                         title module sets 1) */
    /* 0x02 */ u8 movie_background;   /* non-zero: the movie is shown on the "Now Playing a Movie." screen
                                         (sel_static_disp frame and background; the movie mode loads
                                         sprite categories 0x9A, 0x9B and 0x93 and extra model set 1) */
    /* 0x03 */ u8 movie_mode;         /* 2: the movie mode sets g_submode_timer to 1 */
    /* 0x04 */ s16 movie_width;       /* size of the movie picture */
    /* 0x06 */ s16 movie_height;
    /* 0x08 */ s16 movie_x;           /* offset of the picture */
    /* 0x0A */ s16 movie_y;
    /* 0x0C */ f32 movie_scale_x;
    /* 0x10 */ f32 movie_scale_y;
    /* 0x14 */ u8 movie_skip_buttons; /* MAIN_MOVIE_SKIP_* */
    /* 0x15 */ s8 attract_cycle; /* step of the title module's attract mode (0..3): 0 and 2 the demo
                                    race, 1 and 3 the story movie */
    /* 0x16 */ u8 movie_overlay;      /* non-zero: the movie mode loads sprite category 1 and shows its
                                         images 0x100 (bottom left) and 0x101 / 0x103 (bottom right) */
    /* 0x17 */ s8 movie_pad;          /* controller whose buttons end the movie (outside 0..3:
                                         controller 1) */
    /* 0x18 */ s16 movie_volume;      /* volume of the movie: -1 full volume, faded with the picture;
                                         otherwise MwsfdPlyIf.SetOutVol(movie_volume - 999) */
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ s32 movie_skip_button; /* non-zero: the title module goes straight back to the menu after
                                         the movie mode (the movie mode stores the MAIN_MOVIE_SKIP_* button
                                         that ended the movie, 0 when it played to the end) */
} MainState; /* size = 0x20 */

/* g_main_state (g_main_state). */
extern MainState g_main_state;

/* g_movie_script (g_movie_script, 0x7C0 bytes): the script of the movie mode, one command per line
 * (a movie file such as "movie/story00"; "end" ends the script), written by the menu modules before
 * they switch to MD_MOVIE. It lies in main.c's .bss between g_main_state and g_load_buffer (unitdb's
 * guess "burner" for its unit is a heuristic error) and is not read by main.rel's code. */
#define MAIN_MOVIE_SCRIPT_LINES 31
#define MAIN_MOVIE_SCRIPT_LINE_SIZE 0x40
extern char g_movie_script[MAIN_MOVIE_SCRIPT_LINES][MAIN_MOVIE_SCRIPT_LINE_SIZE];

/* The entry points of the CRI Sofdec library (fze.movie_module.rel, see cri/cri_mwsfd.h), in main.c's .bss:
 * the module's prolog stores them here and fze.movie.rel calls the library through them (the prolog fills
 * main_rel .bss 0xA8-0x197 with more entry points that no code reads).
 * port: the native player's entry points (cri/cri_mwsfd.h), stored by the prolog of the fze.movie_module.rel entry
 * of dol/modules.c. */
extern MwsfdCnvFrmY84C44Func g_mwply_fx_cnv_frm_y84c44;  /* .bss 0xE4 */
extern MwsfdGetTotalFrmFunc g_mwply_get_total_frm;        /* .bss 0x170 */
extern MwsfdRelCurFrmFunc g_mwply_rel_cur_frm;            /* .bss 0x180 */
extern MwsfdGetCurFrmFunc g_mwply_get_cur_frm;            /* .bss 0x184 */
extern MwsfdCreateSofdecFunc g_mwply_create_sofdec;       /* .bss 0x188 */
extern MwsfdCalcWorkCprmSfdFunc g_mwply_calc_work_cprm_sfd; /* .bss 0x18C */
extern MwsfdFinishSfdFxFunc g_mwply_finish_sfd_fx;        /* .bss 0x190 */
extern MwsfdInitSfdFxFunc g_mwply_init_sfd_fx;            /* .bss 0x194 */

/* g_load_buffer (g_load_buffer): the buffer (0x1E000 bytes) load.c streams files through on their
 * way into ARAM; reserved at start-up by main_reserve_buffers. */
extern void* g_load_buffer;
/* g_main_unk_0 (g_main_unk_0): 0x800000; not read by any code. */
extern u32 g_main_unk_0;
/* g_pilot_codes (g_pilot_codes): three-letter codes of the pilots ("DBN", "MTG", ...). */
extern const char* const g_pilot_codes[MAIN_PILOT_NUM];
/* g_link_state_names (gap_04_00000216_data), g_race_event_names (gap_04_00002A88_data): name
 * tables in main.c's data that no code reads. */
extern const char* const g_link_state_names[45];
extern const char* const g_race_event_names[8];

s32* main_apply_frame_interval(void);
void main_reserve_buffers(void);
void main_init_sel_tables(void);
void main_load_lang_data(const char* lang);
void main_apply_language(void);
u32 main_get_measured_usec(void);
u32 main_get_frame_vsyncs(void);
void main_dvderr_begin(void);
void main_dvderr_end(void);
/* The entry of main.rel (its module prolog, called by main.dol game_main): starts the game's
 * systems and runs the main loop; never returns. */
void main_prolog(void);

/* main_init_race_setup takes the race set-up record (RaceSetup, main/archive.h). */
struct RaceSetup;
void main_init_race_setup(struct RaceSetup* setup);

/* ------------------------------------------------------------------------------------------------
 * Timers and debug flags
 * --------------------------------------------------------------------------------------------- */

/* Number of perf_timer_start slots. */
#define PERF_TIMER_NUM 10

/* g_debug_frame_flag (g_debug_frame_flag): debug flag cleared by debug_clear_frame_flag (no code reads
 * it). */
extern u8 g_debug_frame_flag;

void perf_timer_start(s32 id);
u32 perf_timer_get_usec(s32 id);
void debug_clear_frame_flag(void);
void debug_set_mode_draw_flag(void);

/* debug_set_event_flag: sets another write-only debug flag (s_debug_event_flag); called by mode_update
 * and by the menu modules after event_run. */
void debug_set_event_flag(void);

/* ------------------------------------------------------------------------------------------------
 * Events ("Event: ..." messages): lists of functions called once per frame (event_run) in 32
 * priority levels. Every scene / menu module keeps one or more lists (allocated with
 * EVENT_LIST_SIZE) and makes one current with event_set_list before using the other functions.
 * --------------------------------------------------------------------------------------------- */

/* Priority levels of a list; level 0 runs first. */
#define EVENT_LEVEL_NUM 32

/* Reason event_kill / event_kill_all pass to an EventKillFunc (the only value used). */
#define EVENT_KILL_REASON_KILL 1

/* Called by event_run with the event's argument. */
typedef void (*EventFunc)(void* arg);
/* Called with the event's argument and EVENT_KILL_REASON_KILL when the event is killed (event_kill,
 * event_kill_all). */
typedef void (*EventKillFunc)(void* arg, s32 reason);

/* One event (or, for the first EVENT_LEVEL_NUM entries of a list, the head of a level). */
typedef struct Event {
    /* 0x00 */ EventFunc func; /* NULL: free, or ended (event_end_self, freed next run) */
    /* 0x04 */ void* arg;
    /* 0x08 */ struct Event* next; /* next event of the level, or of the free list */
    /* 0x0C */ struct Event* prev;
    /* 0x10 */ s32 id;             /* index in EventList.entries (events start at EVENT_LEVEL_NUM) */
    /* 0x14 */ u32 group;          /* the group bits current when it was added (event_set_group) */
    /* 0x18 */ EventKillFunc kill; /* event_set_kill_func, may be NULL */
    /* 0x1C */ u32 usec;           /* microseconds spent in func, summed */
    /* 0x20 */ const char* name;
} Event; /* size = 0x24 (console) */

/* An event list; the entries follow the header in the same allocation. */
typedef struct EventList {
    /* 0x00 */ Event* free;                    /* free events */
    /* 0x04 */ Event* entries;                 /* entry_mem */
    /* 0x08 */ Event* current;                 /* the event being run / killed */
    /* 0x0C */ u32 count;                      /* events (without the level heads) */
    /* 0x10 */ u32 disabled_levels;            /* bit n set: level n is not run */
    /* 0x14 */ u32 group_filter;               /* low 8 bits non-zero: only events with one of
                                                  these group bits run */
    /* 0x18 */ Event* levels[EVENT_LEVEL_NUM]; /* level heads (entries 0..EVENT_LEVEL_NUM-1) */
    /* 0x98 */ Event entry_mem[];              /* EVENT_LEVEL_NUM heads, then count events */
} EventList;

/* Bytes to allocate for a list of count events (the game allocates one spare entry more than it
 * uses: console 0x173C for 0x80 events).
 * port: callers that hard-code the console size must use this. */
#define EVENT_LIST_SIZE(count) (sizeof(EventList) + sizeof(Event) * (EVENT_LEVEL_NUM + 1 + (count)))

void event_init(EventList* list, u32 count);
s32 event_add(const char* name, EventFunc func, void* arg, s32 level);
void event_set_kill_func(s32 id, EventKillFunc kill);
EventFunc event_change_func(EventFunc func);
void event_end_self(void);
void event_run(void);
void event_kill_all(void);
void event_kill(s32 id);
void event_set_disabled_levels(u32 mask);
void event_set_group_filter(u32 filter);
u32 event_get_group_filter(void);
EventList* event_get_list(void);
EventList* event_set_list(EventList* list);
void event_set_group(u32 group);
void event_clear_group(void);

/* ------------------------------------------------------------------------------------------------
 * Heaps and allocation: the heaps live in the arena; heap ids are those of dol/osalloc.h.
 * These functions very likely belong to alloc.c, not main.c: they share the string "Cannot free
 * memory." and g_free_delay_list with alloc.c's main_rel 0x4928, and alloc.c's file name string
 * follows their strings; funcdb counts them as unit _prolog, so they live here for now.
 * --------------------------------------------------------------------------------------------- */

/* Heaps heap_init_alloc makes room for. */
#define ALLOC_HEAP_MAX 8
/* Bytes of the resident heap (the first heap of the arena; it survives alloc_reset_game_heap). */
#define ALLOC_RESIDENT_HEAP_SIZE 0xDF4E0
/* Blocks alloc_free_delayed can hold back at the same time. */
#define FREE_DELAY_NUM 32

/* A block alloc_free_delayed holds back; alloc.c (main_rel 0x4928) counts frames down once per frame
 * and frees the block when they reach 0. */
typedef struct FreeDelayEntry {
    /* 0x00 */ s32 heap;
    /* 0x04 */ u32 frames; /* frames left */
    /* 0x08 */ void* ptr;  /* NULL: entry free */
} FreeDelayEntry;          /* size = 0xC (console) */

/* g_free_delay_list (g_free_delay_list): the blocks held back by alloc_free_delayed; the extra last entry
 * only receives a request when all FREE_DELAY_NUM are in use (after the OSPanic). */
extern FreeDelayEntry g_free_delay_list[FREE_DELAY_NUM + 1];

void alloc_use_game_heap(void);
void alloc_use_resident_heap(void);
void alloc_restore_heap(void);
s32 alloc_get_resident_heap(void);
void alloc_init_heaps(void);
s32 alloc_reset_game_heap(void);
void* alloc_malloc(s32 heap, u32 size, const char* file, s32 line);
void* alloc_calloc(s32 heap, u32 size, const char* file, s32 line);
void alloc_free(s32 heap, void* ptr, const char* file, s32 line);
void alloc_free_delayed(s32 heap, void* ptr, u32 frames, const char* file, s32 line);
void* alloc_ext_mem_top(u32 size, u32 align);
void* alloc_ext_mem_bottom(u32 size, u32 align);

#endif
