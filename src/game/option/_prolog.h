/* _prolog.h - option.c, the options module (fze.option.rel, "OPTION" of the main menu): the module glue
 * (entry points, driver hooks, scene table) and the option scenes.
 *
 * The module runs one submode ("scene") at a time (SMD_OPTION_MENU .. SMD_OPTION_CARD_GDATA, main/_prolog.h;
 * s_scenes in _prolog.c, indexed by g_game_submode - SMD_OPTION_MENU):
 *   SMD_OPTION_MENU         the top menu (Controller, Memory Card, Screen Mode); B leaves the module;
 *   SMD_OPTION_SAVE_WAIT    saves the changed settings (g_save_data) on the memory card;
 *   SMD_OPTION_CTRL_MENU    the controller menu (Calibration, Customize, Controller Rumble);
 *   SMD_OPTION_CARD_MENU    the memory card menu (all save data, the game data);
 *   SMD_OPTION_WIDE         the screen mode (normal / wide screen);
 *   SMD_OPTION_CALIB        the control stick gate / steering wheel calibration;
 *   SMD_OPTION_RUMBLE       rumble on/off per controller port;
 *   SMD_OPTION_PCUST        the button assignment ("Customize");
 *   SMD_OPTION_CARD_MANAGE  the file browser of all save data (ghosts, emblems, replays: copy, erase);
 *   SMD_OPTION_CARD_GDATA   load / save the game data (a new file first asks for a user name).
 * Every scene has a display event (option_*_disp) in the module's display event list; the scenes change
 * submode through a fade-out (OptionWork.next_submode). Settings that were changed are copied into
 * g_save_data and saved by SMD_OPTION_SAVE_WAIT.
 *
 * Source file: the string "option.c" (the file name of its allocations). funcdb splits the file into the
 * units "_prolog" (this file), "option" (option_prolog and four small functions) and "?" (0x0); the
 * file is one translation unit in the original (all functions address one .data/.bss base). The memory
 * card manager at its end (option_ghost_*, 0xAB30..0xADF3) addresses its own .data (0x2F00) and .bss
 * (0x5628) bases and has its own string pool: it may have been a small source file of its own.
 * Declares OptionScene, OptionWork, OptionMenuItem, OptionPcustWork and the module's functions; used by _prolog.c and
 * the module table (dol/modules.c); how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_OPTION__PROLOG_H
#define FZGX_OPTION__PROLOG_H

#define UNIT_option__prolog

#include "game.h"
#include "main/_prolog.h"

struct EventList;

/* Languages of the text tables (g_language): 0 English .. 5 Japanese. */
#define OPTION_LANG_NUM 6
#define OPTION_LANG_JAPANESE 5

/* One submode of the module: its name (not used by the code) and functions. */
typedef struct OptionScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ void (*init)(void);
    /* 0x24 */ void (*update)(void);
    /* 0x28 */ void (*exit)(void);
} OptionScene; /* size = 0x2C */

/* An entry of a menu of the module: the submode it opens and its text per language. */
typedef struct OptionMenuItem {
    /* 0x00 */ s16 submode;
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ const char* text[OPTION_LANG_NUM];
} OptionMenuItem; /* size = 0x1C (console) */

/* OptionWork.calib_kind */
#define OPTION_CALIB_STICK 0 /* control stick gate and dead zone */
#define OPTION_CALIB_WHEEL 1 /* steering wheel travel and dead zone */

/* OptionWork.calib_state */
#define OPTION_CALIB_SELECT 0       /* waiting for A on the controller to calibrate (B: leave) */
#define OPTION_CALIB_LEAVE 1        /* "Save changes?" (only if something was changed) */
#define OPTION_CALIB_ADJUST 2       /* the calibration screen */
#define OPTION_CALIB_CONFIRM 3      /* "Is this OK?" */
#define OPTION_CALIB_DISCONNECTED 4 /* the controller was pulled out */
#define OPTION_CALIB_DEFAULT 5      /* "Return to the default settings?" */

/* OptionWork.rumble_state */
#define OPTION_RUMBLE_SELECT 0 /* choosing a controller port (B: leave) */
#define OPTION_RUMBLE_CHANGE 1 /* left / right switch the port's rumble */
#define OPTION_RUMBLE_SAVE 2   /* "Save changes?" */

/* The scene work of the module (option.c .bss 0x10). Parts of it belong to single scenes (calibration,
 * rumble). */
typedef struct OptionWork {
    /* 0x00 */ s16 next_submode; /* submode to switch to once the fade-out has ended (0: none) */
    /* 0x02 */ u8 calib_kind;    /* OPTION_CALIB_STICK / OPTION_CALIB_WHEEL */
    /* 0x03 */ u8 pad_03;
    /* 0x04 */ u8 deadzone[2]; /* the control stick dead zone being set (x, y; percent, 0..50) */
    /* 0x06 */ u8 pad_06[2];
    /* 0x08 */ u8 wheel_range[2]; /* the steering wheel travel being set (right, left) */
    /* 0x0A */ u8 pad_0A[2];
    /* 0x0C */ u8 wheel_deadzone[2]; /* the steering wheel dead zone being set (both the same, 0..20) */
    /* 0x0E */ u8 se_timer;          /* frames until the "gate grew" sound may play again */
    /* 0x0F */ u8 pad_0F;
    /* 0x10 */ s8 gate[PAD_GATE_POINTS][2];            /* the control stick gate being calibrated */
    /* 0x20 */ s8 stick_max[PAD_GATE_POINTS][2];       /* the farthest raw stick position seen per direction */
    /* 0x30 */ s8 stick_max_gated[PAD_GATE_POINTS][2]; /* stick_max after the gate correction */
    /* 0x40 */ f32 screen_w; /* screen2d size saved while the calibration diagrams are drawn */
    /* 0x44 */ f32 screen_h;
    /* 0x48 */ s8 stick_x; /* raw control stick of the controller being calibrated (this frame) */
    /* 0x49 */ s8 stick_y;
    /* 0x4A */ u8 calib_state;   /* OPTION_CALIB_* */
    /* 0x4B */ u8 calib_changed; /* a calibration was confirmed since the scene started */
    /* 0x4C */ u8 calib_choice;  /* cursor of the yes / no questions (0: yes) */
    /* 0x4D */ u8 calib_chan;    /* the controller port being calibrated */
    /* 0x4E */ u8 pad_4E[2];
    /* 0x50 */ s8 gate_backup[PAD_MAX_CONTROLLERS][PAD_GATE_POINTS][2]; /* g_pad_gate[0] when the scene started */
    /* 0x90 */ u8 deadzone_backup[PAD_MAX_CONTROLLERS][2];              /* g_pad_deadzone[0] */
    /* 0x98 */ u8 wheel_range_backup[PAD_MAX_CONTROLLERS][2];           /* g_pad_wheel_range */
    /* 0xA0 */ u8 wheel_deadzone_backup[PAD_MAX_CONTROLLERS][2];        /* g_pad_wheel_deadzone */
    /* 0xA8 */ s16 save_next_submode; /* the submode SMD_OPTION_SAVE_WAIT goes on to */
    /* 0xAA */ u8 rumble_mask;        /* the rumble port mask being set (bit n: port n) */
    /* 0xAB */ u8 rumble_state;       /* OPTION_RUMBLE_* */
    /* 0xAC */ u8 rumble_choice;      /* cursor of "Save changes?" (0: yes) */
    /* 0xAD */ u8 rumble_cursor;      /* the controller port */
    /* 0xAE */ u8 rumble_mask_prev;   /* rumble_get_port_mask() when the scene started */
    /* 0xAF */ u8 pad_AF;
    /* 0xB0 */ u16 rumble_event; /* id of the "RumbleMain" event (rumble_event) */
    /* 0xB2 */ u8 pad_B2[2];
} OptionWork; /* size = 0xB4 */

/* Number of controls of the button assignment (PadConfig: steer, strafe, pitch, dir, accel, brake,
 * action_x, action_z, action_y); the customize menu has two more rows (AX controls, default settings). */
#define OPTION_PCUST_CONTROL_NUM 9
#define OPTION_PCUST_ROW_AX 9
#define OPTION_PCUST_ROW_DEFAULT 10
/* Controls below this index are axes (u16 axis specs), the others buttons (u32 input specs). */
#define OPTION_PCUST_FIRST_BUTTON 4

/* The assignments of a PadConfigSet as an index (the order of its members; the input tables of the
 * customize menu have one row each). */
#define OPTION_PCUST_SET_PAD 0          /* controller (and every other kind) */
#define OPTION_PCUST_SET_WHEEL 1        /* steering wheel */
#define OPTION_PCUST_SET_WHEEL_PEDALS 2 /* steering wheel with pedals */

/* OptionPcustWork.state */
#define OPTION_PCUST_SELECT 0       /* waiting for A on the controller to customize (B: leave) */
#define OPTION_PCUST_LEAVE 1        /* "Save changes?" (only if something was changed) */
#define OPTION_PCUST_MENU 2         /* choosing a row */
#define OPTION_PCUST_CHANGE 3       /* left / right change the input of the chosen control */
#define OPTION_PCUST_AX 4           /* left / right switch the AX controls */
#define OPTION_PCUST_DEFAULT 5      /* "Return to the default settings?" */
#define OPTION_PCUST_CONFIRM 6      /* "Is this OK?" */
#define OPTION_PCUST_DISCONNECTED 7 /* the controller was pulled out */
#define OPTION_PCUST_NO_STATE 0xFF  /* OptionPcustWork.next_state: none */

/* The work of the button assignment scene (option.c .bss 0xC4). */
typedef struct OptionPcustWork {
    /* 0x000 */ PadConfigSet config; /* the assignment being edited */
    /* 0x054 */ u8 chan;             /* its controller port */
    /* 0x055 */ u8 anim_cursor;      /* the row the cursor animation was started for */
    /* 0x056 */ u8 cursor;           /* the row: a control, OPTION_PCUST_ROW_AX, OPTION_PCUST_ROW_DEFAULT */
    /* 0x057 */ u8 state;            /* OPTION_PCUST_* */
    /* 0x058 */ u8 choice;           /* cursor of the yes / no questions and of the AX switch (0: yes / ON) */
    /* 0x059 */ u8 ax_controls;      /* g_pad_ax_controls of the port being edited (1: AX controls on) */
    /* 0x05A */ u8 changed;          /* an assignment was confirmed since the scene started */
    /* 0x05B */ u8 pad_05B;
    /* 0x05C */ PadConfigSet config_backup[PAD_MAX_CONTROLLERS]; /* g_pad_config when the scene started */
    /* 0x1AC */ u8 ax_controls_backup[PAD_MAX_CONTROLLERS];      /* g_pad_ax_controls */
    /* 0x1B0 */ u8 next_state; /* state taken over at the start of the next update (OPTION_PCUST_NO_STATE) */
    /* 0x1B1 */ u8 pad_1B1[3];
    /* 0x1B4 */ s32 kind; /* pad_get_kind of the port when a control was chosen */
    /* 0x1B8 */ s32 bit;  /* the input bit the chosen control had (restored by B) */
} OptionPcustWork;        /* size = 0x1BC */

/* Module entry points (called through the module table, see dol/modules.c). */
void option_prolog(void);
void option_epilog(void);

/* Hooks the module installs in main.rel's driver. */
void option_frame(void);
void option_run_tasks(void);
void option_scene_start(void);

/* Display events (event functions of the module's display list). */
void option_common_disp(void* arg);
void option_menu_disp(void* arg);
void option_calib_disp(void* arg);
void option_rumble_disp(void* arg);
void option_pcust_disp(void* arg);
void option_ctrl_menu_disp(void* arg);
void option_card_menu_disp(void* arg);

/* Scene functions (s_scenes). */
void option_menu_init(void);
void option_menu_update(void);
void option_menu_exit(void);
void option_calib_init(void);
void option_calib_update(void);
void option_calib_exit(void);
void option_rumble_init(void);
void option_rumble_update(void);
void option_rumble_exit(void);
void option_pcust_init(void);
void option_pcust_update(void);
void option_pcust_exit(void);
void option_ctrl_menu_init(void);
void option_ctrl_menu_update(void);
void option_ctrl_menu_exit(void);
void option_card_menu_init(void);
void option_card_menu_update(void);
void option_card_menu_exit(void);

/* Helpers of the scenes. */
u32 option_cursor_move(u32 cursor, s32 min, u32 max, s32 chan, BOOL horizontal);
void option_draw_choice(u8 cursor, const char* question);
void option_calib_track_stick(s32 chan);
void option_calib_draw_panel(u16 depth, BOOL left, GXColor line_color, GXColor fill_color, const char* title);
void option_calib_draw_stick(void);
void option_calib_draw_wheel_label(const char* label, BOOL top, u16 depth, GXColor line_color, GXColor fill_color,
                                   s32 value);
void option_calib_draw_wheel_bar(u16 depth, GXColor line_color, GXColor fill_color, f32 left, f32 right);
void option_calib_draw_wheel(void);
void option_rumble_draw_list(u8 cursor, const char* text);
s32 option_pcust_get_bit(s32 kind, s32 control);
void option_pcust_set_bit(s32 kind, s32 control, s32 bit);
void option_pcust_draw(void);

/* The screen mode (SMD_OPTION_WIDE). */
void option_wide_disp(void* arg);
void option_wide_init(void);
void option_wide_update(void);
void option_wide_exit(void);

/* The memory card manager of all save data (SMD_OPTION_CARD_MANAGE; the file browser of main.rel's
 * memcard.c over ghosts, emblems and replays). */
void option_card_manage_init(void);
void option_card_manage_update(void);
void option_card_manage_exit(void);
void option_ghost_init(void);
void option_ghost_exit(void);
s32 option_ghost_update(void);
void option_ghost_disp(void* arg);
void option_ghost_browse(void);
void option_ghost_browse_draw(void);
void option_ghost_action(void);
void option_ghost_action_draw(void);
void option_ghost_action_end(void);
void option_ghost_action_end_draw(void);

/* The game data (SMD_OPTION_CARD_GDATA: load / save the game file). */
void option_card_gdata_disp(void* arg);
void option_card_gdata_init(void);
void option_card_gdata_update(void);
void option_card_gdata_exit(void);

/* The save of changed settings (SMD_OPTION_SAVE_WAIT). */
void option_save_wait_disp(void* arg);
void option_save_wait_init(void);
void option_save_wait_update(void);
void option_save_wait_exit(void);

/* The full-width (Shift-JIS) letters of a name entered in a latin language become ASCII. */
void option_name_to_ascii(char* name);
const char* option_sjis_to_ascii(const char* sjis);

#endif
