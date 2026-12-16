/* bg_win.h - bg_win.c of main.rel: background 20 (models bg/bg_win_gx, entry 20 of background.c's
 * function table), the stage of the winning ceremony and of the interview module: the podium places
 * ("WINNER01".."WINNER04"), the award ceremony objects and spot lights ("HYOUSYOU", "HYOUSYOUSPOT"),
 * the Mute City scenery ("MUT_GROUND", "MUT_STARS", "MUT_CITY_LIGHTS") and the F-Zero TV models of the
 * interview ("FTV_*"). The winning and interview modules show and hide the object groups with the
 * functions below.
 * bg_win.c starts at main_rel 0x15B428 (bg_win_load); funcdb puts the functions before
 * bg_win_object_func (0x15B428-0x15B70B) in the unit "ranking", tools/decomp/unit_overrides.csv moves
 * them here (they are the background's function table entries and work on its work block). */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_WIN_H
#define FZGX_MAIN_BG_WIN_H

#include "game.h"

typedef struct ColiObject ColiObject;
typedef struct GmaModel GmaModel;

/* Object lists of the work block (bg_win_object_func panics "win gr over" when city_count and
 * "win bg over" when ceremony_count reaches its size; entries beyond the size are not stored). */
#define BG_WIN_SPOT_MAX 5      /* BgWinWork.spots */
#define BG_WIN_CEREMONY_MAX 20 /* BgWinWork.ceremony */
#define BG_WIN_CITY_MAX 20     /* BgWinWork.city */
#define BG_WIN_WINNER_NUM 4    /* BgWinWork.winner_obj */

/* BgWinWork.models: slots of the model patterns ("FTV_LOGO" is pattern 0 ... "FTV_RING_T" pattern 4;
 * the interview module draws the five in slot order). */
#define BG_WIN_MODEL_EARTH 0  /* "FTV_EARTH" (prefix) */
#define BG_WIN_MODEL_RING_T 1 /* "FTV_RING_T" */
#define BG_WIN_MODEL_LOGO 2   /* "FTV_LOGO" (prefix) */
#define BG_WIN_MODEL_RING 3   /* "FTV_RING" */
#define BG_WIN_MODEL_RING_F 4 /* "FTV_RING_F" */
#define BG_WIN_MODEL_NUM 5

/* Positions of scene objects, taken from the objects when they are registered (bg_win_init clears the
 * block with one copy). */
typedef struct BgWinPoints {
    /* 0x00 */ Vec car_disp;  /* object "CARDISP" */
    /* 0x0C */ Vec gal_disp;  /* object "GALDISP" */
    /* 0x18 */ Vec winner[3]; /* objects "WINNER01".."WINNER03": places 1..3 (read by the winning module) */
} BgWinPoints;                /* size = 0x3C */

/* The work block of background 20 (BackgroundWork.work, 0x128 bytes on the console).
 * port: background.c must allocate sizeof(BgWinWork) (the console size is too small for native pointers). */
typedef struct BgWinWork {
    /* 0x000 */ s32 unk_00; /* -1 after bg_win_init */
    /* 0x004 */ BgWinPoints points;
    /* 0x040 */ u8 unused_40[0xC]; /* not used by main.rel (a fourth podium position is never stored) */
    /* 0x04C */ ColiObject* winner_obj[BG_WIN_WINNER_NUM]; /* "WINNER01".."WINNER04" (their mtx is
                                                            * cleared when registered) */
    /* 0x05C */ u8 spot_count;                             /* spots */
    /* 0x05D */ u8 ceremony_count;                         /* ceremony */
    /* 0x05E */ u8 city_count;                             /* city */
    /* 0x05F */ u8 pad_5F;
    /* 0x060 */ ColiObject* spots[BG_WIN_SPOT_MAX];        /* "HYOUSYOUSPOT" objects */
    /* 0x074 */ ColiObject* ceremony[BG_WIN_CEREMONY_MAX]; /* "WINNER01".."WINNER04", "HYOUSYOUSPOT" and
                                                            * "HYOUSYOU" objects */
    /* 0x0C4 */ ColiObject* city[BG_WIN_CITY_MAX];         /* "MUT_GROUND", "MUT_STARS", "MUT_CITY_LIGHTS" */
    /* 0x114 */ GmaModel* models[BG_WIN_MODEL_NUM];        /* BG_WIN_MODEL_* */
} BgWinWork;                                               /* size = 0x128 (console) */

void bg_win_load(void);
void bg_win_init(void);
void bg_win_pre_update(void);
void bg_win_update(void);
void bg_win_free(void);
void bg_win_draw(void);
void bg_win_unused_hook(void);
void bg_win_hide_all_objects(void);
void bg_win_show_city(void);
void bg_win_show_ceremony(void);
void bg_win_hide_ceremony(void);
void bg_win_hide_spots(void);
s32 bg_win_model_func(s32 index, void* item);
s32 bg_win_object_func(s32 index, void* item);

/* ------------------------------------------------------------------------------------------------
 * The rest of the funcdb unit "bg_win" (main_rel 0x15B970-0x15F62C) has no file name string of its
 * own; by its data it is three more parts (probably separate source files): the message catalog of
 * the language files, the button code detector, and the per-screen race messages (lap times, the
 * lap / final lap notices, the goal and time attack result displays).
 * --------------------------------------------------------------------------------------------- */

/* The message catalog: the language file "<lang>.gmo" (main_load_lang_data) is a GNU gettext MO file
 * (little endian). lang_set_catalog keeps it (NULL: none) and converts its header and string tables to
 * the CPU's byte order in place; lang_gettext returns the translation of a text (the text itself when
 * there is no catalog or no translation). */
void lang_set_catalog(void* data);
const char* lang_gettext(const char* text);

/* ------------------------------------------------------------------------------------------------
 * Button codes (customize.c's shop top, sel.c's record scene): a code is a list of words
 * CODE_INPUT_WORD(kind, keys, pads) ended by CODE_INPUT_END. The pads mask of the first word selects
 * the controllers that must press the keys together (bit n: controller n + 1; every controller of the
 * mask must press the same keys within 10 frames of each other). Kind CODE_INPUT_KIND_PRESS words are
 * the presses of the code in order; CODE_INPUT_KIND_HOLD words name keys held during all of them.
 * code_input_update returns the index of the code just entered (it is then returned for 120 frames)
 * or CODE_INPUT_NONE. */
#define CODE_INPUT_WORD(kind, keys, pads) (((u32)(kind) << 24) | ((u32)(keys) << 4) | (u32)(pads))
#define CODE_INPUT_KIND_PRESS 1
#define CODE_INPUT_KIND_HOLD 2
#define CODE_INPUT_END 0xFFFFFFFFu
#define CODE_INPUT_NONE 0xFFFF

/* The keys of a code word (code_input_read_pads maps the controller bits to these). */
#define CODE_KEY_Z 0x001       /* PAD_TRIGGER_Z */
#define CODE_KEY_X 0x002       /* PAD_BUTTON_X */
#define CODE_KEY_Y 0x004       /* PAD_BUTTON_Y */
#define CODE_KEY_LEFT 0x008    /* PAD_BUTTON_LEFT (control pad) */
#define CODE_KEY_RIGHT 0x010   /* PAD_BUTTON_RIGHT (control pad) */
#define CODE_KEY_A 0x020       /* PAD_BUTTON_A */
#define CODE_KEY_L 0x040       /* PAD_TRIGGER_L */
#define CODE_KEY_R 0x080       /* PAD_TRIGGER_R */
#define CODE_KEY_C_UP 0x100    /* PAD_SUBSTICK_UP */
#define CODE_KEY_C_DOWN 0x200  /* PAD_SUBSTICK_DOWN */
#define CODE_KEY_C_LEFT 0x400  /* PAD_SUBSTICK_LEFT */
#define CODE_KEY_C_RIGHT 0x800 /* PAD_SUBSTICK_RIGHT */
#define CODE_KEY_INVALID                                                             \
    0x8000 /* the controllers of a mask press different keys (or one of them has not \
              joined within 10 frames) */

/* The table of codes handed to code_input_init (customize.c's s_shop_codes is one; sel.c's SelCodeSet has this
 * layout). */
typedef struct CodeInputTable {
    /* 0x0 */ u32 count;
    /* 0x4 */ const u32* const* codes; /* count codes */
} CodeInputTable;                      /* size = 0x8 (console) */

/* The keys of one controller (code_input_read_pads) or of a combination of controllers
 * (code_input_combine). */
typedef struct CodeInputKeys {
    /* 0x0 */ u8 press_gap;     /* controller: idle_time when the last press came */
    /* 0x1 */ u8 hold_time;     /* controller: frames held since the last press (up to 120);
                                   combination: frames unchanged (wraps) */
    /* 0x2 */ u8 idle_time;     /* controller: frames since the last press (up to 120);
                                   combination: frames unchanged (wraps) */
    /* 0x3 */ u8 mismatch_time; /* combination: frames some of the controllers press nothing (up to 120) */
    /* 0x4 */ u16 keys;         /* CODE_KEY_* held now */
    /* 0x6 */ u16 prev_keys;    /* keys before the last change */
} CodeInputKeys;                /* size = 0x8 */

#define CODE_INPUT_PAD_NUM 4
#define CODE_INPUT_COMBO_NUM 16   /* indexed by the pads mask (1..15 used) */
#define CODE_INPUT_HISTORY_LEN 32 /* key changes kept per combination (ring buffer) */

/* table: a CodeInputTable (callers pass their own structure of that layout); the pointer is kept. */
void code_input_init(const void* table);
u16 code_input_update(void);
BOOL code_input_match(const u32* code);
u16 code_input_find(void);
void code_input_combine(u16 pads, CodeInputKeys* out);
void code_input_read_pads(void);

/* a * b - c + d: main_load_car_data assembles its constants with it (obfuscation). */
s32 calc_mul_sub_add(s32 a, s32 b, s32 c, s32 d);

/* ------------------------------------------------------------------------------------------------
 * Race messages of each screen (game.c starts them when the machines pass the line; race_msg_draw
 * runs as the race's result draw event).
 * --------------------------------------------------------------------------------------------- */

typedef struct EventList EventList;
typedef struct FontSprite FontSprite;
typedef struct FontVertex FontVertex;

/* RaceMsg.flags */
#define RACE_MSG_FLAG_EX_TIME_A 0x01 /* race_msg_start_ex_time_a ran */
#define RACE_MSG_FLAG_EX_TIME_B 0x02 /* race_msg_start_ex_time_b ran */
#define RACE_MSG_FLAG_HIDDEN 0x04    /* race_msg_hide: race_msg_draw_screen is not called */
#define RACE_MSG_FLAG_LAP_GAP 0x08   /* race_msg_start_lap_gap: gap shown */
#define RACE_MSG_FLAG_LEAD_GAP 0x10  /* race_msg_update: gap to the leader shown */

/* RaceMsg.lap_times entries */
#define RACE_MSG_LAP_NUM 8

/* The race messages of one player / screen (0x34 bytes on the console; enemy_ctrl.c reads them through
 * race_msg_get and race_msg_get_progress). The u8 timers count down by one per frame in the
 * "count_down_event" / "ex_time_cnt" events (0xFF: started, not counting yet). */
typedef struct RaceMsg {
    /* 0x00 */ u8 flags;        /* RACE_MSG_FLAG_* */
    /* 0x01 */ u8 ex_time_a;    /* timer of the first lap notice (sprite BITMAP_ID(0x94, 0x0B)) */
    /* 0x02 */ u8 ex_time_b;    /* timer of the final lap notice (race_msg_draw_final_lap) */
    /* 0x03 */ u8 lap_timer;    /* timer of the lap time display (90 frames) */
    /* 0x04 */ u32 lap_time;    /* the last lap time (PROGRESS_TIME format) */
    /* 0x08 */ u8 lap;          /* the laps completed */
    /* 0x09 */ u8 gap_timer;    /* timer of the gap display (60 frames) */
    /* 0x0A */ u8 notice_timer; /* timer of the notice of race_msg_start_notice (sprite BITMAP_ID(0x94, 0x31)) */
    /* 0x0B */ u8 goal_shown;   /* race_msg_draw_finish: the goal sprite is drawn */
    /* 0x0C */ u32 gap_time;    /* the time shown by the gap display */
    /* 0x10 */ u32 lap_times[RACE_MSG_LAP_NUM]; /* the time of each lap ((lap - 1) % 8) */
    /* 0x30 */ f32 progress;                    /* lap - the fraction of the lap time display left (0..1) */
} RaceMsg;                                      /* size = 0x34 */

#define RACE_MSG_NUM 4

/* .bss 0x8FE78 (right after the messages, inside dtk's object of them): race_msg_reset clears it; no
 * reader found in main.rel. */
extern f32 g_race_msg_unk_8FE78;

void race_msg_draw(void);
void race_msg_sprite_scissor(FontSprite* sprite, FontVertex* vertices);
void race_msg_sprite_scissor_shift(FontSprite* sprite, FontVertex* vertices);
void race_msg_draw_result(s32 frames, s32 player);
void race_msg_draw_goal(s32 frames);
void race_msg_draw_finish(s32 player, u8 screen_bit);
f32 race_msg_get_progress(s32 player);
void race_msg_count_down_event(void* timer);
void race_msg_ex_time_event(void* timer);
void race_msg_hide(s32 player);
void race_msg_reset(void);
void race_msg_start_lap_gap(s32 player, u32 time, EventList* list);
void race_msg_set_lap_leader(s32 player, u32 time);
void race_msg_set_lead_gap_list(EventList* list);
void race_msg_update(void);
void race_msg_start_ex_time_a(s32 player, EventList* list);
void race_msg_start_ex_time_b(s32 player, EventList* list);
void race_msg_set_lap_time(s32 player, u32 time, u8 lap, EventList* list);
/* Starts the notice of RaceMsg.notice_timer (0xFF: waits until race_msg_draw_screen shows it). */
void race_msg_start_notice(s32 player, EventList* list);
void race_msg_draw_final_lap(RaceMsg* msg, s32 player);
void race_msg_draw_gap(RaceMsg* msg);
void race_msg_draw_screen(s32 player);
RaceMsg* race_msg_get(s32 player);

#endif
