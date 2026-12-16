/* operation.c - the title module (fze.title.rel, source file "operation.c", the file name of its allocations):
 * the attract-mode information screens of the F-ZERO AX arcade machine that title.c runs as its "operation",
 * "card" and "ranking" scenes (no scene of the GameCube version leads to them):
 *  - the controls explanation: demo races replayed from operation/op_rep_<name>.bin (with the machine
 *    state from operation/op_fzc_<name>.bin), captions per technique and a model of the cabinet's
 *    steering wheel, paddles, pedals and boost button that follows the recorded inputs;
 *  - the presentation of the F-ZERO license card (pages of text with flying card models);
 *  - the course ranking display.
 * Each runs a background race through game.c (game_sub_start set-up callbacks). Entry points
 * (title/operation.h): operation_init / _update / _exit, operation_card_init / _update / _exit with the drawing
 * event operation_card_disp, operation_ranking_init / _update / _exit, and the race set-ups and hooks. The
 * screens' structures (OperationCaptionStep, OperationSegment, OperationCard, OperationRanking) are below; the
 * op_fzc machine records are converted by main/fzc_file.c, and docs/INPUT_AND_SAVES.md lists the op_rep files. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "title/operation.h"
#include "title/title.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/enemy_ctrl.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/prog.h"
#include "main/replay.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "dol/screen2d.h"
#include "dol/gxutil.h"
#include "main/driver.h"
#include "main/spline.h"
#include "main/ranking.h"
#include "main/burner.h"
#include "main/camera.h"
#include "main/stcoli.h"
#include "main/fzc_file.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sounds of the captions and pages (sound_se_play messages). */
#define OPERATION_SE_ACCEL 0xA9120E00u
#define OPERATION_SE_AIR_BRAKE 0xA9120D00u
#define OPERATION_SE_STEERING 0xA9120A00u
#define OPERATION_SE_NORMAL_TURN 0xA9120600u
#define OPERATION_SE_SLIDE_TURN 0xA9120800u
#define OPERATION_SE_DRIFT_TURN 0xA9120900u
#define OPERATION_SE_BOOSTER 0xA9120100u
#define OPERATION_SE_BOOSTER_ENERGY 0xA9120C00u
#define OPERATION_SE_ENERGY_METER 0xA9120200u
#define OPERATION_SE_PIT 0xA9120300u
#define OPERATION_SE_CARD_VARIATIONS 0xA9100100u
#define OPERATION_SE_CARD_PASSWORD 0xA9121600u
#define OPERATION_SE_CARD_AX_EXCHANGE 0xA9121000u
#define OPERATION_SE_RANKING 0xA9121C00u

/* Music of the scenes (sound_bgm_play on the music stream, a few frames after the start). */
#define OPERATION_BGM 0x34

/* g_game_extra_gma entries with the models of this file (controls, cards). */
#define OPERATION_GMA_JAPANESE 4
#define OPERATION_GMA_OTHERS 5

/* Models of that archive (the archive's own model names in the comments). */
#define OPERATION_MODEL_PEDAL_RIGHT 0   /* ACCEL */
#define OPERATION_MODEL_BUTTON_ICON 1   /* ARROW */
#define OPERATION_MODEL_BOOST_BASE 2    /* BOOST */
#define OPERATION_MODEL_BOOST_BUTTON 3  /* BOOST_S */
#define OPERATION_MODEL_PEDAL_BASE 4    /* BOX */
#define OPERATION_MODEL_PEDAL_LEFT 5    /* BRAKE */
#define OPERATION_MODEL_WHEEL 6         /* HANDLE */
#define OPERATION_MODEL_CABINET 7       /* KYOUTAI: the F-ZERO AX arcade cabinet (card 3 of s_cards) */
#define OPERATION_MODEL_LICENSE_CARD 8  /* MAGCARD: the F-ZERO license card (card 0) */
#define OPERATION_MODEL_MARKER 9        /* MARU */
#define OPERATION_MODEL_MEMORY_CARD 10  /* MEM_CARD: a GameCube memory card (card 1) */
#define OPERATION_MODEL_PADDLE_LEFT 11  /* PADDLE_L */
#define OPERATION_MODEL_PADDLE_RIGHT 12 /* PADDLE_R */

/* The replay buffer (it also receives the op_fzc files while they are split up). */
#define OPERATION_REPLAY_BUF_SIZE 0x8C000

/* Segments of the controls explanation (s_segments) and its captions (s_caption_steps, s_captions). */
#define OPERATION_SEGMENT_NUM 9
#define OPERATION_CAPTION_NUM 13

/* Scene frame from which the screen fades out (s_watch_frame, s_card_frame jump there at their end),
 * frames of the fade, and the frame at which the scene ends. */
#define OPERATION_END_FRAME 0xEA24 /* 59940 */
#define OPERATION_END_FADE_FRAMES 60
#define OPERATION_EXIT_FRAME 0xEA60 /* 60000 */

/* Frames of the card presentation at which the heading changes and the presentation ends. */
#define OPERATION_CARD_HEADING_RANKING 0x96F /* 2415 */
#define OPERATION_CARD_HEADING_MEMCARD 0xBE5 /* 3045 */
#define OPERATION_CARD_END 0xFB4             /* 4020 */

/* Courses of the races behind the card presentation and the ranking display. */
#define OPERATION_COURSE_FIRST 0x1F
#define OPERATION_COURSE_LAST 0x24

/* FontSprite.flags anchors (font.h SPRITE_ALIGN). */
/* centred on x, top edge at y */
#define OPERATION_SPRITE_TOP_CENTER SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_START)

/* Mathutil angle of 22.5 degrees (half the vertical field of view of the 3D overlays). */
#define OPERATION_HALF_FOVY 0x1000

/* ---------------------------------------------------------------------------------------------- */
/* Types                                                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* One caption of the controls explanation (s_caption_steps). */
typedef struct OperationCaptionStep {
    /* 0x0 */ s32 frame;       /* frame of the explanation at which it starts */
    /* 0x4 */ s32 duration;    /* frames it is shown; -1: the explanation ends */
    /* 0x8 */ s32 slow;        /* the race runs in slow motion meanwhile (game_set_race_ended) */
    /* 0xC */ s32 slow_frames; /* frames of slow motion */
} OperationCaptionStep;        /* size = 0x10 */

/* One demo race of the controls explanation (s_segments). */
typedef struct OperationSegment {
    /* 0x0 */ const char* name; /* the files are operation/op_rep_<name>.bin, operation/op_fzc_<name>.bin */
    /* 0x4 */ s32 frame;        /* frame of the explanation at which it starts */
} OperationSegment;             /* size = 0x8 */

/* An animation curve (anim_curve_eval). */
typedef struct OperationCurve {
    /* 0x0 */ s32 count;
    /* 0x4 */ const AnimCurveKey* keys;
} OperationCurve; /* size = 0x8 */

/* Curves of a card's flight onto the screen, evaluated from 0 to 1. */
enum {
    OPERATION_FLIGHT_X,
    OPERATION_FLIGHT_Y,
    OPERATION_FLIGHT_Z,
    OPERATION_FLIGHT_SCALE,
    OPERATION_FLIGHT_UNUSED, /* not read by the code */
    OPERATION_FLIGHT_NUM
};

/* One of the models of the card presentation (s_cards; drawn by operation_card_disp): card 0 the license card,
 * 1 the memory card, 2 a machine of parts, 3 the arcade cabinet. */
typedef struct OperationCard {
    /* 0x00 */ s16 rot; /* rotation about the y axis (mathutil angle) */
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ f32 scale; /* 0: not shown */
    /* 0x08 */ u8 unused_08[4]; /* not used by the game */
    /* 0x0C */ f32 x; /* position in pixels from the centre of the screen (y up) */
    /* 0x10 */ f32 y;
    /* 0x14 */ f32 z; /* set from the flight curves, not used by the drawing */
    /* 0x18 */ u8 unused_18[0x24]; /* not used by the game */
} OperationCard; /* size = 0x3C */

/* The ranking display (s_ranking; main_rel 0x14BCBC and 0x144F40 get a pointer to it). */
typedef struct OperationRanking {
    /* 0x0 */ u8 course;
    /* 0x1 */ u8 pad_1[3];
    /* 0x4 */ s32 delay;   /* frames before the race and the display start */
    /* 0x8 */ s32 timer;   /* frames left of the display (the help text fades in and out with it) */
    /* 0xC */ s32 skipped; /* a button skipped the help text */
} OperationRanking;        /* size = 0x10 */

/* ---------------------------------------------------------------------------------------------- */
/* Forward declarations                                                                           */
/* ---------------------------------------------------------------------------------------------- */

static void operation_caption_accel(void);
static void operation_caption_air_brake(void);
static void operation_caption_steering(void);
static void operation_caption_dash_plate(void);
static void operation_caption_normal_turn(void);
static void operation_caption_slide_turn(void);
static void operation_caption_drift_turn(void);
static void operation_caption_booster(void);
static void operation_caption_booster_energy(void);
static void operation_caption_energy_meter(void);
static void operation_caption_pit(void);
static void operation_caption_jump(void);
static void operation_caption_none(void);
static void operation_watch_init(void);
static void operation_watch_exit(void);
static void operation_watch_update(void);
static void operation_menu_init(void);
static void operation_menu_update(void);
static void operation_card_page_variations(void);
static void operation_card_page_original_machine(void);
static void operation_card_page_pilot_points(void);
static void operation_card_page_parts(void);
static void operation_card_page_save_data(void);
static void operation_card_page_password(void);
static void operation_card_page_internet_ranking(void);
static void operation_card_page_ax_exchange(void);
static void operation_card_page_ax_machines(void);
static void operation_card_page_fade_to_ranking(void);
static void operation_card_page_fade_to_memcard(void);
static void operation_card_scene_update(void);
static void operation_draw_rect(const GXColor* color, f32 y0, f32 y1, f32 x0, f32 x1);
static void operation_draw_url(s32 x, s32 y, f32 alpha);
static void operation_draw_button_icon(s32 x, s32 y);

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* port: lbl_8_data_7E50 .. lbl_8_data_8048 with the table at 0x804E hold the state names of an arcade
 * link mode ("NON", "MASTER RECV", ... "ERROR", as in title.c), and lbl_8_data_8104 .. 0x8148 with the
 * table at 0x814C race event names ("OVERTAKE", "JUMP", "ENEMYHIT", "WALLHIT", "SIDEBYSIDE", "START",
 * "GOAL", "LAP"); nothing references them.
 * port: lbl_8_data_817C is a scene table in the format of title.c's s_scenes: {"menu",
 * operation_menu_init, operation_menu_update, operation_menu_exit}, {"watch", operation_watch_init,
 * operation_watch_update, operation_watch_exit}. Nothing references it (operation_update calls the
 * functions directly), so it is not kept. */

/* Captions of the controls explanation, one string per language (TITLE_LANG_*; the European
 * languages have none). */
static const char* const s_txt_accel[TITLE_LANG_NUM] = {
    "ACCELERATOR\n",
    "",
    "",
    "",
    "",
    ("\x83"
     "A\x83N\x83Z\x83\x8B\n"),
};
static const char* const s_txt_accel_body[TITLE_LANG_NUM] = {
    "speed up.\n",
    "",
    "",
    "",
    "",
    ("\x89\xC1\x91\xAC\x82\xB5\x82\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_air_brake[TITLE_LANG_NUM] = {
    "AIR BRAKE\n",
    "",
    "",
    "",
    "",
    ("\x83G\x83"
     "A\x83u\x83\x8C\x81[\x83L\n"),
};
static const char* const s_txt_air_brake_body[TITLE_LANG_NUM] = {
    "slow down.\n",
    "",
    "",
    "",
    "",
    ("\x8C\xB8\x91\xAC\x82\xB5\x82\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_steering[TITLE_LANG_NUM] = {
    "STEERING\n",
    "",
    "",
    "",
    "",
    ("\x83X\x83"
     "e\x83"
     "A\x83\x8A\x83\x93\x83O\n"),
};
static const char* const s_txt_steering_body1[TITLE_LANG_NUM] = {
    "Control your machine with\n",
    "",
    "",
    "",
    "",
    ("\x83X\x83"
     "e\x83"
     "A\x83\x8A\x83\x93\x83O\x82\xC6\x83"
     "A\x83N\x83Z\x83\x8B\x82\xC5\x83}\x83V\x83\x93\x82\xF0\n"),
};
static const char* const s_txt_steering_body2[TITLE_LANG_NUM] = {
    "the steering wheel and the accelerator.\n",
    "",
    "",
    "",
    "",
    ("\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B\n"),
};
static const char* const s_txt_dash_plate[TITLE_LANG_NUM] = {
    "DASH PLATE\n",
    "",
    "",
    "",
    "",
    ("\x83_\x83"
     "b\x83V\x83\x85\x83v\x83\x8C\x81[\x83g\n"),
};
static const char* const s_txt_dash_plate_body1[TITLE_LANG_NUM] = {
    "Speed will temporarily increase\n",
    "",
    "",
    "",
    "",
    ("\x92\xCA\x89\xDF\x82\xB7\x82\xE9\x82\xC6\x83X\x83s\x81[\x83h\x82\xAA\x88\xEA\x8E\x9E\x93I\x82\xC9\x83"
     "A\x83"
     "b\x83v\x82\xB5\x82\xDC\x82\xB7\n"),
};
static const char* const s_txt_dash_plate_body2[TITLE_LANG_NUM] = {
    "when passing over a dash plate.\n", "", "", "", "", "",
};
static const char* const s_txt_normal_turn[TITLE_LANG_NUM] = {
    "NORMAL TURN\n", "", "", "", "", "\x83m\x81[\x83}\x83\x8B\x83^\x81[\x83\x93\n",
};
static const char* const s_txt_normal_turn_body[TITLE_LANG_NUM] = {
    "Cornering with the steering.\n",
    "",
    "",
    "",
    "",
    ("\x83X\x83"
     "e\x83"
     "A\x83\x8A\x83\x93\x83O\x82\xBE\x82\xAF\x82\xCC\x83R\x81[\x83i\x83\x8A\x83\x93\x83O\x82\xC5\x82"
     "\xB7\x81"
     "B\n"),
};
static const char* const s_txt_slide_turn[TITLE_LANG_NUM] = {
    "SLIDE TURN\n",
    "",
    "",
    "",
    "",
    ("\x83X\x83\x89\x83"
     "C\x83h\x83^\x81[\x83\x93\n"),
};
static const char* const s_txt_slide_turn_body[TITLE_LANG_NUM] = {
    "Pull the paddle while cornering.\n",
    "",
    "",
    "",
    "",
    ("\x83R\x81[\x83i\x83\x8A\x83\x93\x83O\x92\x86\x82\xC9\x83p\x83h\x83\x8B\x83\x8C\x83o\x81["
     "\x82\xF0\x88\xF8\x82\xAB\x82"
     "\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_drift_turn[TITLE_LANG_NUM] = {
    "DRIFT TURN\n", "", "", "", "", "\x83h\x83\x8A\x83t\x83g\x83^\x81[\x83\x93\n",
};
static const char* const s_txt_drift_turn_body1[TITLE_LANG_NUM] = {
    "Brake before you enter the curve with the accelerator\n",
    "",
    "",
    "",
    "",
    ("\x83R\x81[\x83i\x81[\x82\xCC\x8E\xE8\x91O\x82\xC5\x83"
     "A\x83N\x83Z\x83\x8B\x82\xF0\x93\xA5\x82\xF1\x82\xBE\x82\xDC"
     "\x82\xDC\n"),
};
static const char* const s_txt_drift_turn_body2[TITLE_LANG_NUM] = {
    "stepped on, then turn the steering wheel.\n",
    "",
    "",
    "",
    "",
    ("\x83u\x83\x8C\x81[\x83L\x82\xF0\x8Cy\x82\xAD\x93\xA5\x82\xDD\x82\xC8\x82\xAA\x82\xE7\x83X\x83"
     "e\x83"
     "A\x83\x8A\x83"
     "\x93\x83O\x82\xF0\x90\xD8\x82\xE8\x82\xDC\x82\xB7\n"),
};
static const char* const s_txt_booster[TITLE_LANG_NUM] = {
    "BOOSTER\n", "", "", "", "", "\x83u\x81[\x83X\x83g\n",
};
static const char* const s_txt_booster_body1[TITLE_LANG_NUM] = {
    "The speed of the machine will instantly\n",
    "",
    "",
    "",
    "",
    ("2\x8E\xFC\x96\xDA\x82\xA9\x82\xE7\x8Eg\x97p\x89\xC2\x94\\\x82\xC5\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_booster_body2[TITLE_LANG_NUM] = {
    "increase by pressing the boost button once.\n",
    "",
    "",
    "",
    "",
    ("\x8Fu\x8A\xD4\x93I\x82\xC9\x83X\x83s\x81[\x83h\x82\xAA\x83"
     "A\x83"
     "b\x83v\x82\xB5\x82\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_booster_energy1[TITLE_LANG_NUM] = {
    "Use the booster as many times as you want;\n",
    "",
    "",
    "",
    "",
    ("\x83u\x81[\x83X\x83^\x81["
     "\x82\xC9\x89\xF1\x90\x94\x90\xA7\x8C\xC0\x82\xCD\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x82"
     "\xAA\x81"
     "A\n"),
};
static const char* const s_txt_booster_energy2[TITLE_LANG_NUM] = {
    "however, usage depletes the energy.\n",
    "",
    "",
    "",
    "",
    ("\x8Eg\x97p\x82\xB7\x82\xE9\x82\xC6\x83G\x83l\x83\x8B\x83M\x81["
     "\x82\xF0\x8F\xC1\x94\xEF\x82\xB5\x82\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_energy_meter[TITLE_LANG_NUM] = {
    "ENERGY METER\n", "", "", "", "", "\x83G\x83i\x83W\x81[\x83\x81\x81[\x83^\x81[\n",
};
static const char* const s_txt_energy_meter_body1[TITLE_LANG_NUM] = {
    "No energy, no boost.\n",
    "",
    "",
    "",
    "",
    ("\x83G\x83l\x83\x8B\x83M\x81[\x82\xAA"
     "0\x82\xC9\x82\xC8\x82\xE9\x82\xC6\x83u\x81[\x83X\x83^\x81[\x82\xCD\n"),
};
static const char* const s_txt_energy_meter_body2[TITLE_LANG_NUM] = {
    "",
    "",
    "",
    "",
    "",
    ("\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81"
     "B\n"),
};
static const char* const s_txt_pit[TITLE_LANG_NUM] = {
    "PIT\n",
    "",
    "",
    "",
    "",
    ("\x83s\x83"
     "b\x83g\n"),
};
static const char* const s_txt_pit_body1[TITLE_LANG_NUM] = {
    "Energy can be replenished\n",
    "",
    "",
    "",
    "",
    ("\x83s\x83"
     "b\x83g\x83G\x83\x8A\x83"
     "A\x82\xF0\x91\x96\x8Ds\x82\xB7\x82\xE9\x82\xC6\n"),
};
static const char* const s_txt_pit_body2[TITLE_LANG_NUM] = {
    "by traveling through the pit area.\n",
    "",
    "",
    "",
    "",
    ("\x83G\x83l\x83\x8B\x83M\x81[\x82\xAA\x89\xF1\x95\x9C\x82\xB5\x82\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_jump[TITLE_LANG_NUM] = {
    "JUMP\n", "", "", "", "", "\x83W\x83\x83\x83\x93\x83v\n",
};
static const char* const s_txt_jump_body1[TITLE_LANG_NUM] = {
    "Pull or press the steering wheel to\n",
    "",
    "",
    "",
    "",
    ("\x83X\x83"
     "e\x83"
     "A\x83\x8A\x83\x93\x83O\x82\xCC\x8F\xE3\x89\xBA\x82\xC5\x94\xF2\x8B\x97\x97\xA3\x82\xE2\n"),
};
static const char* const s_txt_jump_body2[TITLE_LANG_NUM] = {
    "adjust your leap and landing point.\n",
    "",
    "",
    "",
    "",
    ("\x92\x85\x92n\x92n\x93_\x82\xF0\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B"),
};

/* s_file_name: source file name passed to the heap functions, and the folders of the part models. */
static const char s_file_name[] = "operation.c";
static const char s_vehicle_parts_dir[] = "vehicle_parts/";
static const char s_parent_dir[] = "..";

/* s_file_name + 0x20: the captions of the controls explanation, indexed by s_caption. */
static void (*const s_captions[OPERATION_CAPTION_NUM])(void) = {
    operation_caption_accel,        operation_caption_air_brake,   operation_caption_steering,
    operation_caption_dash_plate,   operation_caption_normal_turn, operation_caption_slide_turn,
    operation_caption_drift_turn,   operation_caption_booster,     operation_caption_booster_energy,
    operation_caption_energy_meter, operation_caption_pit,         operation_caption_jump,
    operation_caption_none,
};

/* s_file_name + 0x54: when the captions start, how long they stay and the slow motion with them;
 * the last entry ends the explanation. */
static const OperationCaptionStep s_caption_steps[OPERATION_CAPTION_NUM] = {
    {100, 120, 0, 0},    {240, 120, 0, 0},    {470, 180, 0, 0},    {730, 300, 1, 180}, {1060, 300, 1, 150},
    {1420, 300, 1, 150}, {1780, 300, 1, 150}, {2200, 300, 1, 180}, {2500, 150, 0, 0},  {2730, 240, 1, 150},
    {2930, 240, 1, 120}, {3220, 240, 1, 150}, {3480, -1, 0, 0},
};

/* s_segments: the demo races of the controls explanation. */
static const OperationSegment s_segments[OPERATION_SEGMENT_NUM] = {
    {"run_stop", 1},      {"left_right", 390}, {"dash_plate", 720},        {"normal_turn", 1050}, {"slide_turn", 1410},
    {"drift_turn", 1770}, {"boost", 2130},     {"boost_energy_pit", 2700}, {"jump", 3180},
};

/* port: lbl_8_data_8CAC holds
 * "\x91\x80\x8D\xEC\x90\xE0\x96\xBE\x82\xF0\x82\xCD\x82\xB6\x82\xDF\x82\xDC\x82\xB7(\x89\xBC)"
 * ("starting the controls explanation (provisional)"), a debug message nothing references. */

/* Names of the files of a demo race. */
static const char s_rep_path_format[] = "operation/op_rep_%s.bin";
static const char s_fzc_path_format[] = "operation/op_fzc_%s.bin";

/* lbl_8_data_8CF8 .. 0x902C: the flight of card 1 on the page about the AX exchange. */
static const AnimCurveKey s_flight_ax_x[] = {
    {2, 0.0f, -177.00002f, 0.0f, 0.0f},
    {2, 0.2f, -184.29779f, -111.64445f, -111.64445f},
    {2, 0.266667f, -194.14139f, -180.8272f, -180.8272f},
    {2, 0.333333f, -207.04805f, -179.88008f, -179.88008f},
    {2, 0.383333f, -213.26259f, -30.940248f, -30.940248f},
    {2, 0.416667f, -210.7446f, 244.74016f, 244.74016f},
    {2, 0.433333f, -204.91837f, 532.42267f, 532.42267f},
    {2, 0.45f, -192.99718f, 1015.92413f, 1015.92413f},
    {2, 0.466667f, -171.05423f, 1586.4982f, 1586.4982f},
    {2, 0.5f, -106.00941f, 1985.25f, 1985.25f},
    {2, 0.516667f, -73.93891f, 1801.9858f, 1801.9858f},
    {2, 0.55f, -21.404093f, 1388.5887f, 1388.5887f},
    {2, 0.583333f, 19.791256f, 1107.8204f, 1107.8204f},
    {2, 0.616667f, 53.020123f, 898.4202f, 898.4202f},
    {2, 0.683333f, 101.78193f, 583.99713f, 583.99713f},
    {2, 0.766667f, 137.99571f, 303.45953f, 303.45953f},
    {2, 1.0f, 160.00002f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_ax_y[] = {
    {2, 0.0f, 138.0f, 0.0f, 0.0f},
    {2, 0.183333f, 125.271f, -216.68176f, -216.68176f},
    {2, 0.35f, 42.899998f, -856.38934f, -856.38934f},
    {2, 0.4f, -6.801069f, -1132.3663f, -1132.3663f},
    {2, 0.416667f, -26.424244f, -1213.1177f, -1213.1177f},
    {2, 0.433333f, -47.238323f, -1248.5437f, -1248.5437f},
    {2, 0.45f, -68.042366f, -1121.5836f, -1121.5836f},
    {2, 0.466667f, -84.62444f, -691.1536f, -691.1536f},
    {2, 0.483333f, -91.08082f, -87.94076f, -87.94076f},
    {2, 0.516667f, -77.706764f, 675.6911f, 675.6911f},
    {2, 0.533333f, -65.032745f, 794.5109f, 794.5109f},
    {2, 0.566667f, -37.285107f, 824.327f, 824.327f},
    {2, 0.6f, -10.870999f, 748.455f, 748.455f},
    {2, 0.666667f, 32.131477f, 538.3303f, 538.3303f},
    {2, 0.75f, 66.58791f, 298.7617f, 298.7617f},
    {2, 1.0f, 90.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_ax_z[] = {
    {2, 0.0f, 0.0f, 0.0f, 0.0f},
    {2, 1.0f, 0.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_ax_scale[] = {
    {2, 0.0f, 0.0f, 0.0f, 0.0f},
    {2, 0.580228f, 0.795051f, 1.0f, 1.0f},
    {2, 1.0f, 1.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_ax_unused[] = {
    {2, 0.0f, 0.5f, 0.0f, 0.0f},
    {2, 0.5f, 0.5f, 0.0f, 0.0f},
    {2, 1.0f, 0.5f, 0.0f, 0.0f},
};
static const OperationCurve s_flight_ax[OPERATION_FLIGHT_NUM] = {
    {17, s_flight_ax_x}, {16, s_flight_ax_y}, {2, s_flight_ax_z}, {3, s_flight_ax_scale}, {3, s_flight_ax_unused},
};

/* lbl_8_data_9054 .. 0x9270: the flight of card 2 on the page about the original machine. */
static const AnimCurveKey s_flight_machine_x[] = {
    {2, 0.0f, -161.49538f, 0.0f, 0.0f},
    {2, 0.2f, -155.60663f, 82.429054f, 82.429054f},
    {2, 0.266667f, -147.56592f, 173.49886f, 173.49886f},
    {2, 0.316667f, -135.70575f, 318.16455f, 318.16455f},
    {2, 0.383333f, -105.47284f, 594.67554f, 594.67554f},
    {2, 0.483333f, -26.658165f, 961.6803f, 961.6803f},
    {2, 0.516667f, 6.137211f, 943.4238f, 943.4238f},
    {2, 0.583333f, 60.092823f, 688.85876f, 688.85876f},
    {2, 0.716667f, 126.328926f, 330.98026f, 330.98026f},
    {2, 1.0f, 160.1824f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_machine_y[] = {
    {2, 0.0f, 90.093445f, 0.0f, 0.0f},
    {2, 0.216667f, 73.16291f, -205.13216f, -205.13216f},
    {2, 0.283333f, 56.18966f, -297.7627f, -297.7627f},
    {2, 0.4f, 23.881685f, -168.21928f, -168.21928f},
    {2, 0.483333f, 22.539864f, 153.79956f, 153.79956f},
    {2, 0.55f, 38.971466f, 281.70392f, 281.70392f},
    {2, 0.6f, 52.64627f, 257.01224f, 257.01224f},
    {2, 0.7f, 73.69887f, 162.1952f, 162.1952f},
    {2, 1.0f, 91.408676f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_machine_z[] = {
    {2, 0.0f, 0.0f, 0.0f, 0.0f},
    {2, 1.0f, 0.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_machine_scale[] = {
    {2, 0.0f, 0.0f, 0.0f, 0.0f},
    {2, 0.649339f, 0.858503f, 1.0f, 1.0f},
    {2, 1.0f, 1.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_machine_unused[] = {
    {2, 0.0f, 0.5f, 0.0f, 0.0f},
    {2, 0.5f, 0.5f, 0.0f, 0.0f},
    {2, 1.0f, 0.5f, 0.0f, 0.0f},
};
static const OperationCurve s_flight_machine[OPERATION_FLIGHT_NUM] = {
    {10, s_flight_machine_x},    {9, s_flight_machine_y},      {2, s_flight_machine_z},
    {3, s_flight_machine_scale}, {3, s_flight_machine_unused},
};

/* lbl_8_data_9298 .. 0x95B8: the flight of card 0 on the first page. */
static const AnimCurveKey s_flight_card_x[] = {
    {2, 0.0f, -71.0f, 0.0f, 0.0f},
    {2, 0.216667f, -88.80731f, -272.35635f, -272.35635f},
    {2, 0.283333f, -113.4f, -470.6827f, -470.6827f},
    {2, 0.316667f, -130.77267f, -567.2658f, -567.2658f},
    {2, 0.35f, -150.88936f, -620.15173f, -620.15173f},
    {2, 0.383333f, -170.8685f, -510.8762f, -510.8762f},
    {2, 0.416667f, -181.87267f, -47.468266f, -47.468266f},
    {2, 0.45f, -169.95003f, 908.45355f, 908.45355f},
    {2, 0.466667f, -149.58589f, 1516.7302f, 1516.7302f},
    {2, 0.5f, -85.02881f, 1999.0741f, 1999.0741f},
    {2, 0.516667f, -52.756557f, 1788.7354f, 1788.7354f},
    {2, 0.566667f, 18.222612f, 1146.8055f, 1146.8055f},
    {2, 0.633333f, 79.23173f, 728.847f, 728.847f},
    {2, 0.766667f, 141.97197f, 262.5364f, 262.5364f},
    {2, 1.0f, 160.00002f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_card_y[] = {
    {2, 0.0f, 90.0f, 0.0f, 0.0f},
    {2, 0.216667f, 76.83815f, -203.32216f, -203.32216f},
    {2, 0.316667f, 43.453022f, -502.0282f, -502.0282f},
    {2, 0.383333f, -2.396483f, -935.5528f, -935.5528f},
    {2, 0.416667f, -38.627026f, -1217.5443f, -1217.5443f},
    {2, 0.433333f, -59.84807f, -1281.3187f, -1281.3187f},
    {2, 0.45f, -81.33765f, -1186.1992f, -1186.1992f},
    {2, 0.466667f, -99.38804f, -805.1299f, -805.1299f},
    {2, 0.483333f, -108.17531f, -185.60052f, -185.60052f},
    {2, 0.5f, -105.57472f, 402.07812f, 402.07812f},
    {2, 0.516667f, -94.772705f, 758.0333f, 758.0333f},
    {2, 0.533333f, -80.30692f, 908.2088f, 908.2088f},
    {2, 0.55f, -64.499054f, 949.7517f, 949.7517f},
    {2, 0.583333f, -33.362717f, 891.8599f, 891.8599f},
    {2, 0.65f, 18.374249f, 652.30133f, 652.30133f},
    {2, 0.716667f, 53.875824f, 419.70862f, 419.70862f},
    {2, 1.0f, 90.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_card_z[] = {
    {2, 0.0f, 0.0f, 0.0f, 0.0f},
    {2, 1.0f, 0.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_card_scale[] = {
    {2, 0.0f, 0.0f, 0.0f, 0.0f},
    {2, 0.5f, 0.717514f, 1.33686f, 1.33686f},
    {2, 1.0f, 1.0f, 0.0f, 0.0f},
};
static const AnimCurveKey s_flight_card_unused[] = {
    {2, 0.0f, 0.5f, 0.0f, 0.0f},
    {2, 0.5f, 0.5f, 0.0f, 0.0f},
    {2, 1.0f, 0.5f, 0.0f, 0.0f},
};
static const OperationCurve s_flight_card[OPERATION_FLIGHT_NUM] = {
    {15, s_flight_card_x},    {17, s_flight_card_y},     {2, s_flight_card_z},
    {3, s_flight_card_scale}, {3, s_flight_card_unused},
};

/* lbl_8_data_95E0: the pages of the card presentation, indexed by s_caption. */
static void (*const s_card_pages[])(void) = {
    operation_card_page_variations,  operation_card_page_original_machine, operation_card_page_pilot_points,
    operation_card_page_parts,       operation_card_page_save_data,        operation_card_page_fade_to_ranking,
    operation_card_page_password,    operation_card_page_internet_ranking, operation_card_page_fade_to_memcard,
    operation_card_page_ax_exchange, operation_card_page_ax_machines,
};

/* lbl_8_data_960C: frames from the start of a page to the start of the next. */
static const s32 s_card_page_lengths[] = {480, 480, 480, 480, 480, 30, 300, 300, 30, 480, 480};
/* lbl_8_data_9638: frames a page is shown. */
static const s32 s_card_page_times[] = {480, 480, 480, 480, 480, 30, 300, 300, 30, 480, 480};
/* lbl_8_data_9664: number of pages. */
static s32 s_card_page_num = 11;

/* Texts of the card presentation, one string per language (TITLE_LANG_*). "/bcRRGGBB/" switches the
 * colour of the text. */
static const char* const s_txt_card_variations[TITLE_LANG_NUM] = {
    "A total of 40 + alpha card variations.",
    "",
    "",
    "",
    "",
    ("\x83J\x81[\x83h\x82\xCD\x91S\x95\x94\x82\xC5"
     "41\x8E\xED\x97\xDE+\x83\xBF\x81"
     "B\n"),
};
static const char* const s_txt_card_original_machine[TITLE_LANG_NUM] = {
    "You will get an original machine\nas you create the F-ZERO LICENSE CARD.",
    "",
    "",
    "",
    "",
    ("/bcff8040/F-ZERO \x83\x89\x83"
     "C\x83Z\x83\x93\x83X\x83J\x81[\x83h/bcffffff/\x82\xF0\x8D\xEC\x90\xAC\x82\xB7\x82\xE9"
     "\x82\xC6\n/bcffff00/\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93/bcffffff/"
     "\x82\xAA\x82\xE0\x82\xE7\x82\xA6\x82"
     "\xDC\x82\xB7\x81"
     "B\n"),
};
static const char* const s_txt_card_pilot_points[TITLE_LANG_NUM] = {
    "You will earn the Pilot Points by playing\nwith your F-ZERO LICENSE CARD.",
    "",
    "",
    "",
    "",
    ("\x83J\x81[\x83h\x82\xF0\x8Eg\x82\xC1\x82\xC4\x83v\x83\x8C\x83"
     "C\x82\xB7\x82\xE9\x82\xC6\n/bcff8040/\x83p\x83"
     "C"
     "\x83\x8D\x83"
     "b\x83g\x83|\x83"
     "C\x83\x93\x83g/bcffffff/\x82\xAA\x93\xFC\x82\xE8\x82\xDC\x82\xB7\x81"
     "B"),
};
static const char* const s_txt_card_parts[TITLE_LANG_NUM] = {
    "Collect and exchange the Pilot Points\nfor parts items to build\nyour own custom machine.",
    "",
    "",
    "",
    "",
    ("\x82\xB1\x82\xCC\x83|\x83"
     "C\x83\x93\x83g\x82\xF0\x8FW\x82\xDF\x82\xE9\x82\xC6/bcff8040/\x83p\x81[\x83"
     "c\x82\xCC"
     "\x8C\xF0\x8A\xB7/bcffffff/\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B\n\x8E\xA9\x95\xAA\x82\xBE\x82\xAF\x82\xCC"
     "\x83}\x83V\x83\x93\x82\xC9\x83J\x83X\x83^\x83}\x83"
     "C\x83Y\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};
static const char* const s_txt_card_save_data[TITLE_LANG_NUM] = {
    "You can save other information like\npilot rank earnings and racing data.",
    "",
    "",
    "",
    "",
    ("\x82\xB1\x82\xCC\x91\xBC\x82\xC9\x82\xE0\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g\x83\x89\x83\x93\x83N\x82\xCC\x8Al\x93\xBE"
     "\x82\xE2\n\x83v\x83\x8C\x83"
     "C\x83"
     "f\x81[\x83^\x82\xF0\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82"
     "\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B"),
};
static const char* const s_txt_card_password[TITLE_LANG_NUM] = {
    "You will get your password\nby playing the Time Attack Mode\nwith your F-ZERO LICENSE CARD.",
    "",
    "",
    "",
    "",
    ("F-ZERO\x83\x89\x83"
     "C\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xF0\x8Eg\x97p\x82\xB5\x82\xC4\n/bcff8040/\x83^\x83"
     "C\x83"
     "\x80\x83"
     "A\x83^\x83"
     "b\x83N\x83\x82\x81[\x83h/bcffffff/\x82\xF0\x83v\x83\x8C\x83"
     "C\x82\xB7\x82\xE9\x82\xC6\n/bcffff00/"
     "\x83p\x83X\x83\x8F\x81[\x83h/bcffffff/\x82\xAA\x95\\\x8E\xA6\x82\xB3\x82\xEA\x82\xDC\x82\xB7\x81"
     "B"),
};
static const char* const s_txt_card_internet_ranking[TITLE_LANG_NUM] = {
    "Enter your password at the\nF-ZERO official website to join\nthe Internet Ranking!",
    "",
    "",
    "",
    "",
    ("F-ZERO\x8C\xF6\x8E\xAE\x83y\x81[\x83W\x82\xC5\x83p\x83X\x83\x8F\x81["
     "\x83h\x82\xF0\x93\xFC\x97\xCD\x82\xB7\x82\xEA\x82"
     "\xCE\x81"
     "A\n/bcff8040/\x83"
     "C\x83\x93\x83^\x81[\x83l\x83"
     "b\x83g\x83\x89\x83\x93\x83L\x83\x93\x83O/bcffffff/\x82"
     "\xC9\x8EQ\x89\xC1\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
     "B"),
};
static const char* const s_txt_card_ax_exchange[TITLE_LANG_NUM] = {
    "You can exchange your F-ZERO GX data\nwith F-ZERO AX by using\nthe NINTENDO GAMECUBE Memory Card.",
    "",
    "",
    "",
    "",
    ("/bcff8040/\x83j\x83\x93\x83"
     "e\x83\x93\x83h\x81[\x83Q\x81[\x83\x80\x83L\x83\x85\x81[\x83u\x97p\x83\\\x83t\x83g\nF-ZERO"
     " GX/bcffffff/\x82\xCC\x83"
     "f\x81[\x83^\x82\xCC\x93\xFC\x82\xC1\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82"
     "\xF0\n\x8Eg\x97p\x82\xB7\x82\xE9\x82\xC6\x81"
     "A/bcffff00/F-ZERO AX/bcffffff/\x82\xC6\n\x98"
     "A\x93\xAE\x82\xC5\x82\xAB"
     "\x82\xDC\x82\xB7\x81"
     "B"),
};
static const char* const s_txt_card_ax_machines[TITLE_LANG_NUM] = {
    ("You can load your F-ZERO GX machine data\nfrom your Memory Card and you can\nalso download the F-ZERO AX "
     "machine data\nto your Memory Card."),
    "",
    "",
    "",
    "",
    ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x91}\x93\xFC\x82\xB7\x82\xE9\x82\xC6\x81"
     "A/bcff8040/\x83j\x83"
     "\x93\x83"
     "e\x83\x93\x83h\x81[\n\x83Q\x81[\x83\x80\x83L\x83\x85\x81[\x83u\x97p\x83\\\x83t\x83gF-ZERO GX/bcffffff/"
     "\x82\xCC\n\x83}\x83V\x83\x93\x83"
     "f\x81[\x83^\x82\xCC\x83\x8D\x81[\x83h\x82\xE2/bcffff00/F-ZERO AX/bcffffff/\x82\xCC\n"
     "\x83X\x83y\x83V\x83\x83\x83\x8B\x83"
     "f\x81[\x83^\x82\xF0\x83_\x83"
     "E\x83\x93\x83\x8D\x81[\x83h\x82\xC5\x82\xAB\x82"
     "\xDC\x82\xB7\x81"
     "B"),
};
static const char* const s_txt_card_warning[TITLE_LANG_NUM] = {
    ("Please make sure there is no foreign object in the\nslot, before you insert the Memory Card. Memory\nCards "
     "without F-ZERO GX game data can not be\nused. Do not touch the Memory Card during the game\nplay. It can "
     "damage the file. It is recommended to\nsave only the F-ZERO GX data in the Memory Card."),
    "",
    "",
    "",
    "",
    ("/bc808080/"
     "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x8D\x9E\x82\xDE\x91O\x82\xC9\x83X\x83"
     "\x8D\x83"
     "b\x83g\x82\xC9\x88\xD9\x8F\xED\x82\xAA\x82\xC8\x82\xA2\x82\xB1\x82\xC6\x82\xF0\n\x8Am\x94"
     "F\x82\xB5\x82"
     "\xC4\x89\xBA\x82\xB3\x82\xA2\x81"
     "B/bc5050a0/F-ZERO GX/bc808080/\x88\xC8\x8AO\x82\xCC\x83"
     "f\x81[\x83^\x82\xF0\n"
     "\x93\xFC\x82\xEA\x82\xC8\x82\xA2\x82\xC5\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6\x82\xF0\x90\x84\x8F\xA7\x82"
     "\xB5"
     "\x82\xDC\x82\xB7\x81"
     "B\n\x83v\x83\x8C\x83"
     "C\x92\x86\x82\xCC\x83J\x81[\x83h\x82\xCC\x94\xB2\x82\xAB\x8D\xB7\x82"
     "\xB5\x82\xCD\x81"
     "A\x90\xE2\x91\xCE\x82\xC9\x82\xA8\x82\xE2\x82\xDF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* lbl_8_data_A034 ..: the pilot points of the third page, the headings of the presentation and the
 * pieces of the address of the F-ZERO site (operation_draw_url). */
static const char s_txt_1000pts[] = "1000PTS";
static const char s_txt_2000pts[] = "2000PTS";
static const char s_txt_4000pts[] = "4000PTS";
static const char s_txt_8000pts[] = "8000PTS";
static const char s_txt_heading_license_card[] = "F-ZERO LICENSE CARD";
static const char s_txt_heading_internet_ranking[] = "INTERNET RANKING";
static const char s_txt_heading_memory_card[] = "NINTENDO GAMECUBE MEMORY CARD";
static const char s_txt_url_scheme[] = "http";
static const char s_txt_url_colon[] = ":";
static const char s_txt_url_slashes[] = "//";
static const char s_txt_url_host[] = "f-zero.jp";
static const char s_txt_url_slash[] = "/";

/* s_ranking_course: course of the last ranking display (advances from OPERATION_COURSE_FIRST to
 * OPERATION_COURSE_LAST and starts again). */
static u8 s_ranking_course = OPERATION_COURSE_LAST;

/* lbl_8_data_A0C4, lbl_8_data_A184: the help text of the ranking display (the other languages have
 * placeholders, see operation_ranking_update). */
static const char s_txt_ranking_help_en[] =
    "By inputting data with the Paddle lever, view\nchange button and/or start button during the\nranking "
    "display, you can sort by best laps,\nmaximum speed and machine type ranking. ";
static const char s_txt_ranking_help_jp[] =
    "\x83u\x81[\x83X\x83g\x83{\x83^\x83\x93\x82\xE2\x83r\x83\x85\x81[\x83`\x83"
    "F\x83\x93\x83W\x83{\x83^\x83\x93\x82\xC8"
    "\x82\xC7\x82\xF0\x89\x9F\x82\xB7\x82\xC6\n\x83\x89\x83\x93\x83L\x83\x93\x83O\x82\xCC\x95\\\x8E\xA6\x82\xF0\x90\xD8"
    "\x82\xE8\x91\xD6\x82\xA6\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
    "B";

/* ---------------------------------------------------------------------------------------------- */
/* Variables (.bss 0x2A8 .. 0x550; the code addresses most of them from 0x2A8)                    */
/* ---------------------------------------------------------------------------------------------- */

/* 0x2A8: the music of the scene was started. */
static s32 s_bgm_started;
/* 0x2AC: read position (in bits) in the replay buffer. */
static u32 s_bit_pos;
/* 0x2B0: the replay buffer (OPERATION_REPLAY_BUF_SIZE bytes, allocated by operation_update). */
static u8* s_replay_buf;
/* 0x2B4 g_operation_unk_2B4: cleared by the race set-up callbacks, not read by the module (a global so
 * that the write is kept, as title.c does). */
s32 g_operation_unk_2B4;
/* 0x2B8, 0x2BC: the two part machines of card 2 (operation_card_race_setup). */
static SelMachineDisp* s_card_parts[2];
/* 0x2C0: frames until the scene starts its race (counts down from 4; at 1 the race is set up). */
static s32 s_start_timer;
/* 0x2C4: non-zero holds the fade-out at the end of the card presentation at full black; cleared by
 * operation_card_init and never set by the module. */
static s32 s_card_end_black;
/* 0x2C8: frame of the card presentation. */
static s32 s_card_frame;
/* 0x2CC: the card models of the card presentation. */
static OperationCard s_cards[4];
/* 0x3BC, 0x3C0: the pointer markers next to card 0 and card 3 blink (operation_card_disp). */
static s32 s_card_marker[2];
/* 0x3C4, 0x3C8: card 2 flashes between its two part machines for s_card_flash_timer frames. */
static s32 s_card_flash;
static s32 s_card_flash_timer;
/* 0x3CC, 0x3D0: frames left of the current caption / card page and its length. */
static s32 s_caption_time;
static s32 s_caption_duration;
/* 0x3D4: frame of the controls explanation. */
static s32 s_watch_frame;
/* 0x3D8: the race runs in slow motion. */
static s32 s_slow_motion;
/* 0x3DC: current caption (s_captions) or card page (s_card_pages), -1: none. */
static s32 s_caption;
/* 0x3E0: frames the boost button of the controls model stays lit. */
static s32 s_boost_flash;
/* 0x3E4: the replay of each demo race (op_rep files) and, at 0x504, its size. */
static u8* s_rep_data[OPERATION_SEGMENT_NUM];
/* 0x408 .. 0x474: the state of the player's machine at the start of each demo race (op_fzc files).
 * The files are memory images of the console's Car, CarCourse, CarTrackQuery and CarCurveCache records (big-endian,
 * with the recording's pointers); operation_menu_init copies them byte for byte into these records. port: the
 * records are converted field by field (main/fzc_file.h, also for the pointers). The GameCube disc has no
 * operation/ files (the scene is left from the arcade version; no scene of the title module leads to it). */
static Car* s_fzc_car[OPERATION_SEGMENT_NUM];
static CarCourse* s_fzc_course[OPERATION_SEGMENT_NUM];
static CarCurveCache* s_fzc_curve_cache[OPERATION_SEGMENT_NUM];
static CarTrackQuery* s_fzc_track_queries[OPERATION_SEGMENT_NUM][4];
static u32 s_rep_size[OPERATION_SEGMENT_NUM];
/* 0x528: frames left of the slow motion. */
static s32 s_slow_timer;
/* 0x52C .. 0x540: not used. */
/* 0x540: the ranking display. */
static OperationRanking s_ranking;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers (inlined in the original)                                                              */
/* ---------------------------------------------------------------------------------------------- */

/* The game's random number generator (as in title.c). */
static inline s32 operation_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* The bits of an f32 read from the replay stream. */
static inline f32 operation_bits_to_f32(u32 bits) {
    f32 value;

    memcpy(&value, &bits, sizeof(value));
    return value;
}

/* The models of this file (g_game_extra_gma), NULL when the archive of the language is not loaded. */
static inline GmaModelEntry* operation_models(void) {
    if (g_language == TITLE_LANG_JAPANESE && g_game_extra_gma[OPERATION_GMA_JAPANESE] == NULL) {
        return NULL;
    }
    if (g_language != TITLE_LANG_JAPANESE && g_game_extra_gma[OPERATION_GMA_OTHERS] == NULL) {
        return NULL;
    }
    if (g_language == TITLE_LANG_JAPANESE) {
        return g_game_extra_gma[OPERATION_GMA_JAPANESE]->models;
    }
    return g_game_extra_gma[OPERATION_GMA_OTHERS]->models;
}

/* Units of the 3D overlays (45 degree perspective) per screen pixel at depth `depth`. */
static inline f32 operation_pixel_scale(f32 depth) { return depth / (240.0f / mathutil_tan(OPERATION_HALF_FOVY)); }

/* Horizontal position of a caption (or card page text): it slides in from the left during the first 15
 * frames of s_caption_time (which counts down from s_caption_duration) and out to the right during the
 * last 15. *slide is 0 while it is in place and 1 when it is off the screen. */
static inline s32 operation_caption_x(f32* slide) {
    f32 k;
    s32 x;

    if (s_caption_time < 15.0) {
        k = (f32)(1.0 - (f32)s_caption_time / 15.0);
        x = (s32)(320.0f + 640.0f * k);
    } else if (s_caption_time > s_caption_duration - 15.0) {
        k = (f32)(1.0 - (f32)(s_caption_duration - s_caption_time) / 15.0);
        x = (s32)(320.0f - 640.0f * k);
    } else {
        k = 0.0f;
        x = 320;
    }
    *slide = k;
    return x;
}

/* Text scale of the captions of the controls explanation. */
static inline f32 operation_caption_scale(void) { return g_language == TITLE_LANG_JAPANESE ? 1.0f : 0.8333333f; }

/* Text settings of a caption centred at (x, y). */
static inline void operation_caption_begin(s32 x, f32 y, f32 spacing, f32 scale, f32 alpha) {
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(spacing);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_set_pos((f32)x, y);
    font_print_set_z(0.09f);
    font_print_set_scale(scale, scale);
    font_print_set_alpha(alpha);
}

/* The heading line of a caption, with a shadow (vertex function main_rel 0x5233C). */
static inline void operation_caption_title(const char* text) {
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    font_printf(text);
    font_print_set_vertex_func(NULL);
}

/* The panel behind the text of a caption (measured since font_frame_begin). */
static inline void operation_caption_box(f32 alpha) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0x00};

    color.a = (u8)(s32)(255.0f * alpha);
    font_frame_draw_panel(color, 20.0f);
}

/* The window behind the text of the last card pages. */
static inline void operation_card_window(s32 x, f32 alpha) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};

    color.a = (u8)(s32)(255.0f * alpha);
    font_draw_panel(&color, (f32)x, 345.0f, 541.0f, 100.0f, 0.11f);
}

/* The memory card warning of the last card pages. */
static inline void operation_card_warning(void) {
    font_print_reset();
    if (g_language == TITLE_LANG_JAPANESE) {
        font_print_set_scale(0.48f, 0.48f);
    } else {
        font_print_set_scale(0.44f, 0.44f);
    }
    font_print_set_align(FONT_ALIGN_RIGHT | FONT_ALIGN_BOTTOM);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_pos(591.0f, 289.0f);
    font_printf(s_txt_card_warning[g_language]);
}

/* How far a card has flown at frame s_caption_time of a page whose flight ends `end` frames before
 * the page does: 0 .. 1, twice as fast as the time. */
static inline f32 operation_card_flight_time(s32 end) {
    f32 t = 2.0f * (1.0f - (f32)s_caption_time / (f32)(s_caption_duration - end));

    if (t > 1.0f) {
        t = 1.0f;
    }
    return t;
}

/* Evaluates curve `index` of a card flight at time t. */
static inline f32 operation_curve(const OperationCurve* flight, s32 index, f32 t) {
    return anim_curve_eval(flight[index].count, flight[index].keys, t);
}

/* Position of a card on its flight at time t; returns the x position at the start of the flight. */
static inline f32 operation_card_fly(OperationCard* card, const OperationCurve* flight, f32 t) {
    f32 x0 = operation_curve(flight, OPERATION_FLIGHT_X, 0.0f);

    operation_curve(flight, OPERATION_FLIGHT_Y, 0.0f);
    operation_curve(flight, OPERATION_FLIGHT_Z, 0.0f);
    card->x = operation_curve(flight, OPERATION_FLIGHT_X, t);
    card->y = operation_curve(flight, OPERATION_FLIGHT_Y, t);
    card->z = operation_curve(flight, OPERATION_FLIGHT_Z, t);
    return x0;
}

/* Card 3 at the left of the page, faded in and out with the page (`fade_in`: also during the first
 * 60 frames). */
static inline void operation_card_side(s32 fade_in) {
    OperationCard* card = &s_cards[3];
    f32 f;

    card->x = -160.0f;
    card->y = 90.0f;
    if (s_caption_time > s_caption_duration - 60) {
        f = (f32)(s_caption_duration - s_caption_time) / 60.0f;
        card->scale = f * f;
    } else if (fade_in && s_caption_time < 60) {
        f = (f32)s_caption_time / 60.0f;
        card->scale = f * f;
    } else {
        card->scale = 1.0f;
    }
}

/* A pointer marker blinks between 90 and 180 frames before the end of the page. */
static inline s32 operation_card_marker_blink(void) {
    if (s_caption_time < s_caption_duration - 90 && s_caption_time > s_caption_duration - 180 &&
        s_caption_time % 30 > 10) {
        return 1;
    }
    return 0;
}

/* Card 0 faces the viewer and card 2 turns. */
static inline void operation_card_turn(void) {
    s_cards[0].rot = 0;
    s_cards[2].rot = (s16)(g_frame_counter << 9);
}

/* ---------------------------------------------------------------------------------------------- */
/* Replays                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* Reads the header of the replay in the replay buffer: course, random seed, racers (with the custom
 * machines it holds); with start_race the race of the controls explanation is set up from it. */
/* @orig title 0x00005C54 */
static void operation_replay_read_header(s32 start_race) {
    /* port: the original's arrays have 4 entries (PAD_MAX_CONTROLLERS) and the 'A' fill below indexes
     * them with the racer number instead of the recorded racer's; they are sized for every possible
     * racer (5-bit count) so that replays with more do not overrun the stack natively. */
    u8 colors[32];
    u8 machine_ids[32];
    GameRacerMachine machines[32];
    CarRacerEntry* entry;
    u32 course;
    u32 count;
    u32 i;
    u8 recorded;
    u8 k;
    s32 n;

    s_bit_pos = 0;
    replay_bits_read(s_replay_buf, &s_bit_pos, 8);
    course = replay_bits_read(s_replay_buf, &s_bit_pos, 6);
    replay_set_tick(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
    g_rand_seed = replay_bits_read(s_replay_buf, &s_bit_pos, 32);
    count = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
    g_race_setup.race_class = (u16)replay_bits_read(s_replay_buf, &s_bit_pos, 3);
    replay_bits_read(s_replay_buf, &s_bit_pos, 2);

    entry = g_car_racer_entries;
    recorded = 0;
    for (i = 0; i < count; i++, entry++) {
        entry->recorded = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 1);
        entry->machine = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 6);
        if (entry->recorded != 0) {
            entry->color = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 2);
            entry->slider = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
            k = recorded;
            machine_ids[k] = entry->machine;
            colors[k] = entry->color;
            if ((u8)replay_bits_read(s_replay_buf, &s_bit_pos, 1) != 0) {
                /* the replay holds the racer's custom machine: its bytes in the console's layout (port:
                 * converted into the native structure by replay_bits_read_custom_machine) */
                replay_bits_read_custom_machine(s_replay_buf, &s_bit_pos, &game_get_custom_machines()[i]);
                mem_copy_fast(&machines[k], &game_get_custom_machines()[i].racer, sizeof(GameRacerMachine));
            } else {
                machines[k].machine = entry->machine;
                machines[k].color_bit = (u8)(1 << entry->color);
                machines[k].slider = entry->slider;
                machines[k].emblem_counts[1] = 0;
                machines[k].emblem_counts[0] = 0;
                machines[k].emblem_counts[2] = 0;
                machines[k].unk_0 = 0;
                mem_set_fast(machines[i].text, 'A', sizeof(machines[i].text));
            }
            recorded++;
        } else {
            entry->color = 0;
            entry->slider = 0;
        }
    }
    for (n = 0; n < recorded; n++) {
        g_replay_pad_work.control_mode[n] = (u8)(replay_bits_read(s_replay_buf, &s_bit_pos, 2) + 1);
    }
    if (start_race) {
        game_set_race_kind(GAME_RACE_KIND_PLAIN);
        game_setup_race(NULL, 3, 1, (u8)course, 10, (u8)count, 0);
        game_set_players(recorded, machine_ids, colors, NULL);
        game_set_players_from_records(recorded, machines);
        game_sub_start(operation_watch_race_setup, 1);
        game_sub_set_exit_func(operation_watch_race_exit);
    }
}

/* g_game_replay_start_func of the controls explanation: reads the racer records and the events of
 * the replay into the replay buffer of replay.c. */
/* @orig title 0x00005FD4 */
void operation_replay_read_racers(void) {
    GameSettings settings;
    ReplayEvent* event;
    s32 i;
    s32 j;

    game_get_settings(&settings);
    g_replay_pad_work.data->racer_count = (u16)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
    g_replay_pad_work.player_num = settings.players;
    for (i = 0; i < g_replay_pad_work.data->racer_count; i++) {
        g_replay_pad_work.data->racers[i].start_frame = replay_bits_read(s_replay_buf, &s_bit_pos, 14);
        g_replay_pad_work.data->racers[i].end_frame = replay_bits_read(s_replay_buf, &s_bit_pos, 14);
        g_replay_pad_work.data->racers[i].kind = replay_bits_read(s_replay_buf, &s_bit_pos, 4);
        g_replay_pad_work.data->racers[i].car = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].other_car = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].start_rank = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].rank = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].pos_car = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        for (j = 0; j < g_replay_pad_work.player_num; j++) {
            g_replay_pad_work.data->racers[i].player_start_pos[j].x =
                operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_start_pos[j].y =
                operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_start_pos[j].z =
                operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_end_pos[j].x =
                operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_end_pos[j].y =
                operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_end_pos[j].z =
                operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        }
        g_replay_pad_work.data->racers[i].pos_car_start.x =
            operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_start.y =
            operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_start.z =
            operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_end.x =
            operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_end.y =
            operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_end.z =
            operation_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
    }
    g_replay_pad_work.data->event_count = (u16)replay_bits_read(s_replay_buf, &s_bit_pos, 13);
    for (i = 0; i <= g_replay_pad_work.data->event_count; i++) {
        event = &g_replay_pad_work.data->events[i];
        event->key = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->strafe = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->accel = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
        event->brake = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
        event->hold_frames = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->steer = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->pitch = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
    }
    replay_set_event_end(g_replay_pad_work.data->event_count);
    g_replay_pad_work.data->event_count = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Races behind the screens                                                                       */
/* ---------------------------------------------------------------------------------------------- */

/* Race hooks of the controls explanation and the card presentation. */
/* @orig title 0x00006558 */
s32 operation_race_frame(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* race_end_hook of the races of the controls explanation and the card presentation: always 0, so the
 * race does not end through the end-of-race checks. */
/* @orig title 0x00006560 */
s32 operation_race_check_end(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* START during the race ends it. */
/* @orig title 0x00006568 */
s32 operation_race_on_pause(GameSettings* settings) {
    (void)settings;
    return GAME_HOOK_END;
}

/* race_start_hook of the races of the controls explanation and the card presentation: hides the whole
 * HUD when the race starts. */
/* @orig title 0x00006570 */
s32 operation_race_on_start(GameSettings* settings) {
    (void)settings;
    hud_hide_all();
    return 0;
}

/* Set-up of the demo races of the controls explanation (game_sub_start). */
/* @orig title 0x00006594 */
void operation_watch_race_setup(GameSettings* settings) {
    s32 heap;

    settings->frame_hook = operation_race_frame;
    settings->pause_hook = operation_race_on_pause;
    settings->race_end_hook = operation_race_check_end;
    settings->race_start_hook = operation_race_on_start;
    camera_set_type(CAMERA_TYPE_PLAYER, 0);
    settings->flags |= GAME_SETTINGS_FLAG_NO_COUNTDOWN | GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
    settings->flags |= GAME_SETTINGS_FLAG_REPLAY;
    g_operation_unk_2B4 = 0;
    heap = heap_set_current(game_get_sub_heap());
    bitmap_load_ctgr(BITMAP_CTGR_RAC);
    heap_set_current(heap);
}

/* Set-up of the race behind the card presentation: also loads the two part machines of card 2. */
/* @orig title 0x0000663C */
void operation_card_race_setup(GameSettings* settings) {
    SelPartsSpec spec_1 = {{7, 0x1B, 0x3B}, {0, 0}, 2};
    SelPartsSpec spec_0 = {{7, 0x1F, 0x32}, {0, 0}, 2};
    s32 heap;

    settings->frame_hook = operation_race_frame;
    settings->pause_hook = operation_race_on_pause;
    settings->race_end_hook = operation_race_check_end;
    settings->race_start_hook = operation_race_on_start;
    settings->flags |= GAME_SETTINGS_FLAG_NO_COUNTDOWN | GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
    settings->flags |= GAME_SETTINGS_FLAG_CAR_UPDATE | GAME_SETTINGS_FLAG_ROLLING_START;
    settings->flags |= GAME_SETTINGS_FLAG_RESTORE;
    settings->flags |= GAME_SETTINGS_FLAG_TITLE_CARD;
    g_operation_unk_2B4 = 0;
    camera_set_type(CAMERA_TYPE_LIVE, 0);
    heap = heap_set_current(game_get_sub_heap());
    s_card_parts[0] = alloc_calloc(g_main_heap, sizeof(SelMachineDisp), s_file_name, 985);
    s_card_parts[1] = alloc_calloc(g_main_heap, sizeof(SelMachineDisp), s_file_name, 986);
    avfile_change_dir(s_vehicle_parts_dir);
    sel_machine_disp_load(&spec_0, s_card_parts[0]);
    sel_machine_disp_load(&spec_1, s_card_parts[1]);
    avfile_change_dir(s_parent_dir);
    heap_set_current(heap);
}

/* Exit callbacks of the races (game_sub_set_exit_func; game_exit calls them with g_game_settings, which
 * they do not use). */
/* @orig title 0x000067B0 */
void operation_watch_race_exit(GameSettings* settings) {
    s32 heap = heap_set_current(game_get_sub_heap());

    (void)settings;
    bitmap_unload_ctgr(BITMAP_CTGR_RAC);
    heap_set_current(heap);
    operation_watch_exit();
}

/* Exit callback of the race behind the card presentation: unloads the icon bitmaps, frees the two part
 * machines of card 2 and runs operation_watch_exit. */
/* @orig title 0x000067F8 */
void operation_card_race_exit(GameSettings* settings) {
    s32 heap = heap_set_current(game_get_sub_heap());

    (void)settings;
    bitmap_unload_ctgr(BITMAP_CTGR_RAC);
    /* Free the two part machines of card 2 (loaded by operation_card_race_setup). */
    if (s_card_parts[0] != NULL) {
        sel_machine_disp_unload(s_card_parts[0]);
        alloc_free(g_main_heap, s_card_parts[0], s_file_name, 1035);
        s_card_parts[0] = NULL;
    }
    if (s_card_parts[1] != NULL) {
        sel_machine_disp_unload(s_card_parts[1]);
        alloc_free(g_main_heap, s_card_parts[1], s_file_name, 1040);
        s_card_parts[1] = NULL;
    }
    /* Back to the previous heap; operation_watch_exit cancels the loads and frees the demo race files. */
    heap_set_current(heap);
    operation_watch_exit();
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenes                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* The controls explanation (title_operation_init / update / exit). */
/* @orig title 0x000068D8 */
void operation_init(void) {
    s_start_timer = 4;
    s_bgm_started = 0;
}

/* Every frame of the controls explanation (title_operation_update). The fourth call after operation_init
 * sets it up: replay buffer, extra GMA of the language, the demo races (the first one starts). From the
 * fifth call on it runs operation_watch_update. */
/* @orig title 0x000068F4 */
void operation_update(void) {
    /* Set-up call (s_start_timer counts down from 4). */
    if (s_start_timer == 1) {
        /* Free an old replay buffer before allocating the new one. */
        if (s_replay_buf != NULL) {
            alloc_free(g_main_heap, s_replay_buf, s_file_name, 1152);
        }
        s_replay_buf = alloc_calloc(g_main_heap, OPERATION_REPLAY_BUF_SIZE, s_file_name, 1154);
        if (g_language == TITLE_LANG_JAPANESE) {
            game_load_extra_gma(OPERATION_GMA_JAPANESE);
        } else {
            game_load_extra_gma(OPERATION_GMA_OTHERS);
        }
        /* Load the demo races, start the first one and reset the explanation state. */
        operation_menu_init();
        operation_menu_update();
        operation_watch_init();
        s_start_timer--;
    } else if (s_start_timer-- <= 0) {
        /* From the fifth call on: run the explanation. */
        operation_watch_update();
    }
}

/* End of the controls explanation (title_operation_exit; skipped when START leaves the title): frees the
 * extra GMA of the language and the replay buffer. */
/* @orig title 0x000069D8 */
void operation_exit(void) {
    if (g_language == TITLE_LANG_JAPANESE) {
        game_free_extra_gma(OPERATION_GMA_JAPANESE);
    } else {
        game_free_extra_gma(OPERATION_GMA_OTHERS);
    }
    /* Free the replay buffer allocated by operation_update, if any. */
    if (s_replay_buf != NULL) {
        alloc_free(g_main_heap, s_replay_buf, s_file_name, 1199);
        s_replay_buf = NULL;
    }
}

/* The card presentation (title_card_init / update / exit). */
/* @orig title 0x00006A50 */
void operation_card_init(void) {
    s_card_end_black = 0;
    s_start_timer = 4;
    s_bgm_started = 0;
}

/* Every frame of the card presentation (title_card_update). The fourth call after operation_card_init starts
 * the race behind the cards on one of six courses picked with operation_rand, loads the extra GMA of the
 * language and clears the cards. From the fifth call on it runs operation_card_scene_update. */
/* @orig title 0x00006A70 */
void operation_card_update(void) {
    s32 course;

    /* Set-up call (s_start_timer counts down from 4). */
    if (s_start_timer == 1) {
        /* Pick one of six courses (0x1F .. 0x24) with operation_rand. */
        switch ((operation_rand() >> 8) % 6) {
            case 0:
                course = 0x1F;
                break;
            case 1:
                course = 0x20;
                break;
            case 2:
                course = 0x21;
                break;
            case 3:
                course = 0x22;
                break;
            case 4:
                course = 0x23;
                break;
            default:
                course = 0x24;
                break;
        }
        /* Start the race behind the card presentation. */
        game_set_race_kind(GAME_RACE_KIND_PLAIN);
        game_setup_race(NULL, 3, 1, (u8)course, 10, 15, 0);
        game_set_players(0, NULL, NULL, NULL);
        game_sub_start(operation_card_race_setup, 1);
        game_sub_set_exit_func(operation_card_race_exit);
        game_set_demo_player_models(0);
        s_card_frame = 0;
        if (g_language == TITLE_LANG_JAPANESE) {
            game_load_extra_gma(OPERATION_GMA_JAPANESE);
        } else {
            game_load_extra_gma(OPERATION_GMA_OTHERS);
        }
        s_start_timer--;
        /* Clear the four cards and the marker and flash state. */
        mem_set_fast(&s_cards[0], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[1], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[2], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[3], 0, sizeof(OperationCard));
        s_card_marker[0] = 0;
        s_card_marker[1] = 0;
        s_card_flash = 0;
        s_card_flash_timer = 0;
    } else if (s_start_timer-- <= 0) {
        /* From the fifth call on: run the card presentation. */
        operation_card_scene_update();
    }
}

/* End of the card presentation (title_card_exit; skipped when START leaves the title): frees the extra GMA
 * of the language. */
/* @orig title 0x00006C50 */
void operation_card_exit(void) {
    if (g_language == TITLE_LANG_JAPANESE) {
        game_free_extra_gma(OPERATION_GMA_JAPANESE);
    } else {
        game_free_extra_gma(OPERATION_GMA_OTHERS);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Captions of the controls explanation (s_captions)                                              */
/* ---------------------------------------------------------------------------------------------- */

/* Caption of the controls explanation about accelerating (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00006C90 */
static void operation_caption_accel(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the 30th frame of the caption. */
    if (s_caption_time == s_caption_duration - 30) {
        sound_se_play(OPERATION_SE_ACCEL);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_accel[g_language]);
    font_printf(s_txt_accel_body[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about the air brakes (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00006F1C */
static void operation_caption_air_brake(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_AIR_BRAKE);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_air_brake[g_language]);
    font_printf(s_txt_air_brake_body[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about steering (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x000071A8 */
static void operation_caption_steering(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_STEERING);
    }
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    /* Button icon during the first 179 frames of the caption. */
    if (s_caption_time < s_caption_duration && s_caption_time > s_caption_duration - 180) {
        operation_draw_button_icon(439, 177);
    }
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_steering[g_language]);
    font_printf(s_txt_steering_body1[g_language]);
    font_printf(s_txt_steering_body2[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about dash plates (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00007484 */
static void operation_caption_dash_plate(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    /* Button icon from the 61st to the 179th frame of the caption. */
    if (s_caption_time < s_caption_duration - 60 && s_caption_time > s_caption_duration - 180) {
        operation_draw_button_icon(302, 173);
    }
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_dash_plate[g_language]);
    font_printf(s_txt_dash_plate_body1[g_language]);
    font_printf(s_txt_dash_plate_body2[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about normal turns (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00007734 */
static void operation_caption_normal_turn(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_NORMAL_TURN);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_normal_turn[g_language]);
    font_printf(s_txt_normal_turn_body[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about slide turns (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x000079C0 */
static void operation_caption_slide_turn(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_SLIDE_TURN);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_slide_turn[g_language]);
    font_printf(s_txt_slide_turn_body[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about drift turns (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00007C4C */
static void operation_caption_drift_turn(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_DRIFT_TURN);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    /* the long lines use a narrower spacing */
    operation_caption_begin(x, 150.0f, 0.3f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_drift_turn[g_language]);
    font_printf(s_txt_drift_turn_body1[g_language]);
    font_printf(s_txt_drift_turn_body2[g_language]);
    operation_caption_box(alpha);
}

/* Caption of the controls explanation about the booster (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00007EFC */
static void operation_caption_booster(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_BOOSTER);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_booster[g_language]);
    font_printf(s_txt_booster_body1[g_language]);
    font_printf(s_txt_booster_body2[g_language]);
    operation_caption_box(alpha);
}

/* The second caption about the booster: no heading. */
/* @orig title 0x000081AC */
static void operation_caption_booster_energy(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_BOOSTER_ENERGY);
    }
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    font_printf(s_txt_booster_energy1[g_language]);
    font_printf(s_txt_booster_energy2[g_language]);
    operation_caption_box(alpha);
    if (s_caption_time < 240 && s_caption_time > 0) {
        operation_draw_button_icon(505, 394);
    }
}

/* Caption of the controls explanation about the energy meter (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x00008440 */
static void operation_caption_energy_meter(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_ENERGY_METER);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_energy_meter[g_language]);
    font_printf(s_txt_energy_meter_body1[g_language]);
    font_printf(s_txt_energy_meter_body2[g_language]);
    operation_caption_box(alpha);
    operation_draw_button_icon(505, 394);
}

/* Caption of the controls explanation about the pit area (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x000086FC */
static void operation_caption_pit(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Sound on the first frame of the caption. */
    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_PIT);
    }
    /* Slide in from the left during the first 15 frames and out to the right during the last 15, fading with it. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_pit[g_language]);
    font_printf(s_txt_pit_body1[g_language]);
    font_printf(s_txt_pit_body2[g_language]);
    operation_caption_box(alpha);
    operation_draw_button_icon(505, 394);
}

/* Caption of the controls explanation about jumps (s_captions). operation_watch_update calls it once
 * per frame while the caption runs; s_caption_time counts down from s_caption_duration. */
/* @orig title 0x000089B8 */
static void operation_caption_jump(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    /* Slide in and out with the caption; alpha is 1 in place and 0 off the screen. */
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 150.0f, 0.5f, operation_caption_scale(), alpha);
    font_frame_begin();
    operation_caption_title(s_txt_jump[g_language]);
    font_printf(s_txt_jump_body1[g_language]);
    font_printf(s_txt_jump_body2[g_language]);
    operation_caption_box(alpha);
    operation_draw_button_icon(439, 177);
}

/* The last entry (the explanation ends with it). */
/* @orig title 0x00008C44 */
static void operation_caption_none(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* The controls explanation ("watch")                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* Resets the controls explanation (frame, caption, slow motion, boost flash) and makes
 * operation_replay_read_racers the replay start function. operation_update calls it on its set-up call. */
/* @orig title 0x00008C48 */
static void operation_watch_init(void) {
    s_watch_frame = 0;
    g_game_replay_start_func = operation_replay_read_racers;
    s_caption_time = 0;
    s_slow_motion = 0;
    s_caption = -1;
    s_boost_flash = 0;
}

/* Cancels the loads and frees the demo race files. */
/* @orig title 0x00008C80 */
static void operation_watch_exit(void) {
    s32 i;
    s32 j;

    load_cancel_all();
    load_free_temporary();
    for (i = 0; i < OPERATION_SEGMENT_NUM; i++) {
        if (s_rep_data[i] != NULL) {
            alloc_free(g_main_heap, s_rep_data[i], s_file_name, 1975);
            s_rep_data[i] = NULL;
        }
        if (s_fzc_car[i] != NULL) {
            alloc_free(g_main_heap, s_fzc_car[i], s_file_name, 1979);
            s_fzc_car[i] = NULL;
        }
        if (s_fzc_course[i] != NULL) {
            alloc_free(g_main_heap, s_fzc_course[i], s_file_name, 1983);
            s_fzc_course[i] = NULL;
        }
        if (s_fzc_curve_cache[i] != NULL) {
            alloc_free(g_main_heap, s_fzc_curve_cache[i], s_file_name, 1987);
            s_fzc_curve_cache[i] = NULL;
        }
        for (j = 0; j < 4; j++) {
            if (s_fzc_track_queries[i][j] != NULL) {
                alloc_free(g_main_heap, s_fzc_track_queries[i][j], s_file_name, 1992);
                s_fzc_track_queries[i][j] = NULL;
            }
        }
    }
}

/* Every frame of the controls explanation: starts the demo races and the captions at their frames,
 * then draws the model of the controls (steering wheel, paddles, pedals, boost button) moved by the
 * recorded inputs of player 1. */
/* @orig title 0x00008E00 */
static void operation_watch_update(void) {
    GameSettings settings;
    LightDesc light;
    Quaternion quat;
    Vec from;
    Vec to;
    Mtx base;
    Mtx rot;
    GmaModelEntry* models;
    GmaModel* pedal_right;
    GmaModel* boost_base;
    GmaModel* boost_button;
    GmaModel* pedal_base;
    GmaModel* pedal_left;
    GmaModel* wheel;
    GmaModel* paddle_right;
    GmaModel* paddle_left;
    const OperationCaptionStep* step;
    Car* car;
    CarCpu* cpu;
    CarTrackQuery* track_queries[4];
    CarCurveCache* curve_cache;
    CarCourse* course;
    f32 scale;
    f32 base_x;
    f32 wheel_x;
    f32 unit;
    f32 steer;
    f32 pitch;
    f32 strafe;
    f32 accel;
    f32 brake;
    s32 i;

    game_get_settings(&settings);
    if (s_caption_time <= 0) {
        game_set_race_ended(0);
    }
    for (i = 0; i < OPERATION_SEGMENT_NUM; i++) {
        if (s_watch_frame == s_segments[i].frame) {
            mem_copy_fast(s_replay_buf, s_rep_data[i], s_rep_size[i]);
            operation_replay_read_header(0);
            /* restore the player's machine as it was when the replay was recorded, keeping its
             * pointers */
            car = car_get(0);
            cpu = car->cpu;
            track_queries[0] = car->track_queries[0];
            track_queries[1] = car->track_queries[1];
            track_queries[2] = car->track_queries[2];
            track_queries[3] = car->track_queries[3];
            curve_cache = car->curve_cache;
            course = car->course;
            mem_copy_fast(car, s_fzc_car[i], sizeof(Car));
            car->cpu = cpu;
            car->track_queries[0] = track_queries[0];
            car->track_queries[1] = track_queries[1];
            car->track_queries[2] = track_queries[2];
            car->track_queries[3] = track_queries[3];
            car->curve_cache = curve_cache;
            car->course = course;
            /* port: the console copies the bytes of these records, whose pointers into themselves are the
             * recording's addresses of the same records; natively they point into the machine's records
             * (main/fzc_file.h) */
            fzc_file_copy_track_query(car->track_queries[0], s_fzc_track_queries[i][0]);
            fzc_file_copy_track_query(car->track_queries[1], s_fzc_track_queries[i][1]);
            fzc_file_copy_track_query(car->track_queries[2], s_fzc_track_queries[i][2]);
            fzc_file_copy_track_query(car->track_queries[3], s_fzc_track_queries[i][3]);
            mem_copy_fast(car->curve_cache, s_fzc_curve_cache[i], sizeof(CarCurveCache));
            fzc_file_copy_course(car->course, s_fzc_course[i]);
            coli_car_reset_tracking(car);
            burner_reset_car(car);
            g_game_replay_start_func();
            replay_set_mode(1);
            replay_play_init();
            replay_start();
            camera_init_main();
            pad_update();
        }
    }

    if (game_sub_update() != 0) {
        g_game_next_submode = SMD_TITLE_RANKING;
        return;
    }
    g_enemy_ctrl_work.flags |= 0x40000000;
    hud_draw_car_energy(0);
    if (s_watch_frame > 3 && s_bgm_started == 0) {
        sound_bgm_play(g_sound_streams->adxt[0], OPERATION_BGM);
        s_bgm_started = 1;
    }

    for (i = 0; i < OPERATION_CAPTION_NUM; i++) {
        step = &s_caption_steps[i];
        if (s_watch_frame == step->frame && step->duration == -1) {
            s_watch_frame = OPERATION_END_FRAME;
        } else if (s_watch_frame == step->frame) {
            s_caption_time = step->duration;
            s_caption_duration = step->duration;
            s_slow_motion = step->slow;
            s_slow_timer = step->slow_frames;
            s_caption = i;
            if (step->slow != 0) {
                game_set_race_ended(1);
            }
        }
    }
    if (s_slow_motion != 0 && s_slow_timer <= 0) {
        game_set_race_ended(0);
        s_slow_motion = 0;
        s_slow_timer = 0;
    }
    s_slow_timer--;
    if (s_caption_time > 0) {
        s_caption_time--;
        if (s_caption >= 0 && s_caption < OPERATION_CAPTION_NUM) {
            s_captions[s_caption]();
        }
    }
    if (s_watch_frame > OPERATION_END_FRAME) {
        screen2d_set_fade_alpha((f32)(s_watch_frame - OPERATION_END_FRAME) / (f32)OPERATION_END_FADE_FRAMES);
    }
    if (s_watch_frame > OPERATION_EXIT_FRAME) {
        screen2d_set_fade_alpha(1.0f);
        game_end_now();
    }

    light = g_light_menu_desc;
    s_watch_frame++;
    steer = g_pad_control_f[0].steer;
    pitch = g_pad_control_f[0].pitch;
    strafe = g_pad_control_f[0].strafe;
    accel = g_pad_control_f[0].accel;
    brake = g_pad_control_f[0].brake;
    models = operation_models();
    if (models == NULL) {
        return;
    }
    pedal_right = models[OPERATION_MODEL_PEDAL_RIGHT].model;
    boost_base = models[OPERATION_MODEL_BOOST_BASE].model;
    boost_button = models[OPERATION_MODEL_BOOST_BUTTON].model;
    pedal_base = models[OPERATION_MODEL_PEDAL_BASE].model;
    pedal_left = models[OPERATION_MODEL_PEDAL_LEFT].model;
    wheel = models[OPERATION_MODEL_WHEEL].model;
    paddle_right = models[OPERATION_MODEL_PADDLE_RIGHT].model;
    paddle_left = models[OPERATION_MODEL_PADDLE_LEFT].model;

    /* the menu light turned by 45 degrees */
    light.dir.x = g_light_menu_desc.dir.x * 0.7f - g_light_menu_desc.dir.y * 0.7f;
    light.dir.y = g_light_menu_desc.dir.x * 0.7f + g_light_menu_desc.dir.y * 0.7f;
    light.dir.z = g_light_menu_desc.dir.z;
    light_load_single(&light);
    scale = operation_pixel_scale(0.01f);
    prog_push_perspective();
    prog_set_perspective(45.0f, prog_get_aspect(), 0.001f, 100.0f);

    /* the pedals, at the bottom right of the screen (the rotation towards them is computed but not
     * used) */
    wheel_x = -200.0f * scale;
    from.x = 0.0f;
    from.y = 0.0f;
    from.z = 1.0f;
    to.x = wheel_x;
    to.y = 120.0f * scale;
    to.z = 0.01f;
    mathutil_vec_normalize_len(&to);
    mathutil_quat_from_dirs(&quat, &from, &to);
    mathutil_mtxA_from_quat(&quat);
    mathutil_mtxA_to_mtx(rot);
    mathutil_mtxA_from_identity();
    base_x = 200.0f * scale;
    mathutil_mtxA_translate_xyz(base_x, -120.0f * scale, -0.01f);
    unit = 10.0f * scale;
    mathutil_mtxA_scale_s(unit);
    mathutil_mtxA_to_mtx(base);
    mathutil_mtxA_from_mtx(base);
    gxutil_load_mtxa();
    if (pedal_base != NULL) {
        objput_draw_model(pedal_base);
    }
    /* a pedal turns red as it is pressed */
    objput_set_color_mul(1.0f, (f32)(1.0 - fabs(accel)), (f32)(1.0 - fabs(accel)), 1.0f);
    mathutil_mtxA_from_mtx(base);
    mathutil_mtxA_rotate_x((s16)(s32)(-10240.0f * accel));
    mathutil_mtxA_translate_xyz(1.8f, 0.0f, 0.0f);
    gxutil_load_mtxa();
    if (pedal_right != NULL) {
        objput_draw_model(pedal_right);
    }
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    objput_set_color_mul(1.0f, (f32)(1.0 - fabs(brake)), (f32)(1.0 - fabs(brake)), 1.0f);
    mathutil_mtxA_from_mtx(base);
    mathutil_mtxA_rotate_x((s16)(s32)(-10240.0f * brake));
    mathutil_mtxA_translate_xyz(-1.8f, 0.0f, 0.0f);
    gxutil_load_mtxa();
    if (pedal_left != NULL) {
        objput_draw_model(pedal_left);
    }
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);

    /* the steering wheel, at the top right (again the rotation is not used) */
    from.x = 0.0f;
    from.y = 0.0f;
    from.z = 1.0f;
    to.x = wheel_x;
    to.y = -20.0f * scale;
    to.z = 0.01f;
    mathutil_vec_normalize_len(&to);
    mathutil_quat_from_dirs(&quat, &from, &to);
    mathutil_mtxA_from_quat(&quat);
    mathutil_mtxA_to_mtx(rot);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(base_x, 20.0f * scale, -0.01f);
    mathutil_mtxA_rotate_z((s16)(s32)(-4096.0f * steer));
    mathutil_mtxA_rotate_x((s16)(s32)(-2048.0f * pitch));
    mathutil_mtxA_scale_s(unit);
    mathutil_mtxA_to_mtx(base);
    gxutil_load_mtxa();
    if (wheel != NULL) {
        objput_draw_model(wheel);
    }
    /* the paddle that is pulled turns red and swings */
    if (strafe > 0.0f) {
        objput_set_color_mul(1.0f, (f32)(1.0 - fabs(strafe)), (f32)(1.0 - fabs(strafe)), 1.0f);
    }
    mathutil_mtxA_from_mtx(base);
    mathutil_mtxA_translate_xyz(1.1f, 0.0f, -0.51f);
    if (strafe > 0.0f) {
        mathutil_mtxA_rotate_y((s16)(s32)(4096.0f * strafe));
    }
    if (paddle_right != NULL) {
        objput_draw_model(paddle_right);
    }
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    if (strafe < 0.0f) {
        objput_set_color_mul(1.0f, (f32)(1.0 - fabs(strafe)), (f32)(1.0 - fabs(strafe)), 1.0f);
    }
    mathutil_mtxA_from_mtx(base);
    mathutil_mtxA_translate_xyz(-1.1f, 0.0f, -0.51f);
    if (strafe < 0.0f) {
        mathutil_mtxA_rotate_y((s16)(s32)(4096.0f * strafe));
    }
    if (paddle_left != NULL) {
        objput_draw_model(paddle_left);
    }
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);

    /* the boost button lights up for 5 frames when the boost is used */
    if (g_pad_control_pressed[0] & PAD_CONTROL_ACTION_Y) {
        s_boost_flash = 5;
    }
    if (s_boost_flash > 0) {
        objput_set_color_add_rgba(0.8f, 0.8f, 0.8f, 0.8f);
        s_boost_flash--;
    }
    mathutil_mtxA_from_mtx(base);
    gxutil_load_mtxa();
    if (boost_base != NULL) {
        objput_draw_model(boost_base);
    }
    mathutil_mtxA_from_mtx(base);
    gxutil_load_mtxa();
    if (s_boost_flash > 0) {
        objput_set_color_add_rgba(0.8f, 0.8f, 0.8f, 0.8f);
    }
    objput_draw_model(boost_button);
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    prog_pop_perspective();
}

/* Loads the demo races: the replays and the machine states of all segments. */
/* @orig title 0x0000988C */
static void operation_menu_init(void) {
    LoadFile file;
    char path[0x100];
    u8* src;
    s32 i;
    s32 j;

    print_clear();
    fade_stop();
    screen2d_set_fade_alpha(0.0f);
    g_submode_timer = 1200;
    for (i = 0; i < OPERATION_SEGMENT_NUM; i++) {
        sprintf(path, s_rep_path_format, s_segments[i].name);
        if (load_open(path, &file)) {
            s_rep_size[i] = load_get_length(&file);
            s_rep_data[i] = alloc_calloc(g_main_heap, s_rep_size[i], s_file_name, 2454);
            DCFlushRange(s_rep_data[i], s_rep_size[i] + 0x20);
            load_read(&file, s_rep_data[i], (s32)((s_rep_size[i] + 0x1F) & ~0x1Fu), 0);
            load_close(&file);
        }
        sprintf(path, s_fzc_path_format, s_segments[i].name);
        if (load_open(path, &file)) {
            s_fzc_car[i] = alloc_calloc(g_main_heap, sizeof(Car), s_file_name, 2472);
            s_fzc_course[i] = alloc_calloc(g_main_heap, sizeof(CarCourse), s_file_name, 2473);
            s_fzc_curve_cache[i] = alloc_calloc(g_main_heap, sizeof(CarCurveCache), s_file_name, 2474);
            for (j = 0; j < 4; j++) {
                s_fzc_track_queries[i][j] = alloc_calloc(g_main_heap, sizeof(CarTrackQuery), s_file_name, 2476);
            }
            /* the file goes through the replay buffer: 0x5A0 bytes of the Car record, the CarCourse
             * record, the four CarTrackQuery records and the CarCurveCache record (console layouts, see
             * main/fzc_file.h). port: converted field by field instead of the console's byte copies. */
            load_read(&file, s_replay_buf, (s32)((load_get_length(&file) + 0x1F) & ~0x1Fu), 0);
            load_close(&file);
            src = s_replay_buf;
            fzc_file_read_car(s_fzc_car[i], src);
            fzc_file_read_course(s_fzc_course[i], src + FZC_FILE_COURSE_OFFSET);
            src += FZC_FILE_TRACK_QUERY_OFFSET;
            for (j = 0; j < 4; j++) {
                fzc_file_read_track_query(s_fzc_track_queries[i][j], src);
                src += FZC_FILE_TRACK_QUERY_SIZE;
            }
            fzc_file_read_curve_cache(s_fzc_curve_cache[i], src);
        }
    }
}

/* Starts the race of the first demo race. */
/* @orig title 0x00009B04 */
static void operation_menu_update(void) {
    mem_copy_fast(s_replay_buf, s_rep_data[0], s_rep_size[0]);
    operation_replay_read_header(1);
}

/* Does nothing, and nothing calls it; the original's unused scene table lists it as the exit of its
 * "menu" part. */
/* @orig title 0x00009B40 */
void operation_menu_exit(void) {}

/* ---------------------------------------------------------------------------------------------- */
/* Pages of the card presentation (s_card_pages)                                                  */
/* ---------------------------------------------------------------------------------------------- */

/* "A total of 40 + alpha card variations": card 0 flies in, card 3 stands at the left with a blinking
 * marker. */
/* @orig title 0x00009B44 */
static void operation_card_page_variations(void) {
    OperationCard* card;
    f32 slide;
    f32 alpha;
    f32 t;
    f32 x0;
    s32 x;

    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_CARD_VARIATIONS);
    }
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_variations[g_language]);
    operation_caption_box(alpha);
    if (s_caption_time < s_caption_duration - 180) {
        card = &s_cards[0];
        t = operation_card_flight_time(180);
        x0 = operation_card_fly(card, s_flight_card, t);
        card->scale = operation_curve(s_flight_card, OPERATION_FLIGHT_SCALE, t);
        card->x = (f32)(x0 + 0.85 * (card->x - x0));
    }
    operation_card_side(1);
    s_card_marker[0] = 0;
    if (operation_card_marker_blink()) {
        s_card_marker[0] = 1;
    }
}

/* "You will get an original machine ...": card 0 slides away to the left, card 2 (the machine of
 * parts) flies in. */
/* @orig title 0x00009FB4 */
static void operation_card_page_original_machine(void) {
    OperationCard* card;
    f32 slide;
    f32 alpha;
    f32 t;
    f32 x0;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_original_machine[g_language]);
    operation_caption_box(alpha);
    card = &s_cards[0];
    if (s_caption_time > s_caption_duration - 30) {
        card->y = 90.0f;
        card->x = 112.0f - 272.0f * (f32)(s_caption_duration - s_caption_time) / 30.0f;
    } else {
        card->x = -160.0f;
        card->y = 90.0f;
    }
    operation_card_turn();
    if (s_caption_time < s_caption_duration - 90) {
        card = &s_cards[2];
        t = operation_card_flight_time(90);
        x0 = operation_card_fly(card, s_flight_machine, t);
        card->y = card->y - 70.0f;
        card->scale = operation_curve(s_flight_machine, OPERATION_FLIGHT_SCALE, t);
        card->x = (f32)(x0 + 0.85 * (card->x - x0));
    }
}

/* "You will earn the Pilot Points ...": the points fly up in red one after the other. */
/* @orig title 0x0000A3A4 */
static void operation_card_page_pilot_points(void) {
    GXColor red = {0xFF, 0x40, 0x40, 0xFF};
    f32 slide;
    f32 alpha;
    f32 t;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_pilot_points[g_language]);
    operation_caption_box(alpha);

    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(operation_text_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_space_scale(0.5f);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_set_pos((f32)x, 345.0f);
    font_print_set_z(0.09f);
    font_print_set_scale(1.0f, 1.1111112f);
    font_print_set_color(red);
    if (s_caption_time <= s_caption_duration && s_caption_time > s_caption_duration * 2 / 3) {
        t = (f32)(s_caption_time - s_caption_duration * 2 / 3) / (f32)(s_caption_duration / 3);
        font_print_set_alpha(mathutil_sqrt(t));
        font_print_set_pos(160.0f, 150.0f - 60.0f * (1.0f - t) * (1.0f - t));
        font_printf(s_txt_1000pts);
    }
    if (s_caption_time <= s_caption_duration * 5 / 6 && s_caption_time > s_caption_duration * 3 / 6) {
        t = (f32)(s_caption_time - s_caption_duration * 3 / 6) / (f32)(s_caption_duration / 3);
        font_print_set_alpha(mathutil_sqrt(t));
        font_print_set_pos(160.0f, 150.0f - 60.0f * (1.0f - t) * (1.0f - t));
        font_printf(s_txt_2000pts);
    }
    if (s_caption_time <= s_caption_duration * 2 / 3 && s_caption_time > s_caption_duration / 3) {
        t = (f32)(s_caption_time - s_caption_duration / 3) / (f32)(s_caption_duration / 3);
        font_print_set_alpha(mathutil_sqrt(t));
        font_print_set_pos(160.0f, 150.0f - 60.0f * (1.0f - t) * (1.0f - t));
        font_printf(s_txt_4000pts);
    }
    if (s_caption_time <= s_caption_duration * 3 / 6 && s_caption_time > s_caption_duration / 6) {
        t = (f32)(s_caption_time - s_caption_duration / 6) / (f32)(s_caption_duration / 3);
        font_print_set_alpha(mathutil_sqrt(t));
        font_print_set_pos(160.0f, 150.0f - 60.0f * (1.0f - t) * (1.0f - t));
        font_printf(s_txt_8000pts);
    }
    operation_card_turn();
}

/* "Collect and exchange the Pilot Points for parts ...": card 2 flashes between its two machines. */
/* @orig title 0x0000A954 */
static void operation_card_page_parts(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_parts[g_language]);
    operation_caption_box(alpha);
    if (s_caption_time == s_caption_duration / 2 + 60) {
        s_card_flash_timer = 120;
        s_card_flash = 1;
    }
    operation_card_turn();
}

/* "You can save other information ..." */
/* @orig title 0x0000ABBC */
static void operation_card_page_save_data(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_save_data[g_language]);
    operation_caption_box(alpha);
    operation_card_turn();
}

/* "You will get your password ...": only card 0 in the middle; the address of the F-ZERO site zooms
 * in from the four corners. */
/* @orig title 0x0000ADF4 */
static void operation_card_page_password(void) {
    f32 slide;
    f32 alpha;
    f32 t;
    f32 inv;
    s32 near_pos;
    s32 far_pos;
    s32 x;

    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_CARD_PASSWORD);
    }
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_password[g_language]);
    operation_caption_box(alpha);
    s_cards[3].scale = 0.0f;
    s_cards[2].scale = 0.0f;
    s_cards[1].scale = 0.0f;
    s_cards[0].scale = 1.0f;
    s_cards[0].x = 0.0f;
    s_cards[0].y = 90.0f;
    if (s_caption_time > s_caption_duration - 30) {
        t = (f32)(s_caption_duration - s_caption_time) / 30.0f;
        inv = 1.0f - t;
        t = t * t;
        near_pos = (s32)(100.0f * inv);
        t = t * t;
        operation_draw_url(near_pos, near_pos, t);
        far_pos = (s32)(-100.0f * inv);
        operation_draw_url(near_pos, far_pos, t);
        operation_draw_url(far_pos, near_pos, t);
        operation_draw_url(far_pos, far_pos, t);
    } else {
        operation_draw_url(0, 0, 1.0f);
    }
}

/* "Enter your password at the F-ZERO official website ..." */
/* @orig title 0x0000B138 */
static void operation_card_page_internet_ranking(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    font_frame_begin();
    operation_caption_title(s_txt_card_internet_ranking[g_language]);
    operation_caption_box(alpha);
    s_cards[0].scale = 1.0f;
    s_cards[0].x = 0.0f;
    s_cards[0].y = 90.0f;
    operation_draw_url(0, 0, 1.0f);
}

/* "You can exchange your F-ZERO GX data with F-ZERO AX ...": card 1 flies in, card 3 at the left with
 * its blinking marker; the memory card warning below. */
/* @orig title 0x0000B380 */
static void operation_card_page_ax_exchange(void) {
    OperationCard* card;
    f32 slide;
    f32 alpha;
    f32 t;
    f32 x0;
    s32 x;

    if (s_caption_time == s_caption_duration - 1) {
        sound_se_play(OPERATION_SE_CARD_AX_EXCHANGE);
    }
    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    operation_caption_title(s_txt_card_ax_exchange[g_language]);
    operation_card_window(x, alpha);
    if (s_caption_time < s_caption_duration - 180) {
        card = &s_cards[1];
        t = operation_card_flight_time(180);
        x0 = operation_card_fly(card, s_flight_ax, t);
        card->scale = operation_curve(s_flight_ax, OPERATION_FLIGHT_SCALE, t);
        card->y = card->y + 20.0f * t;
        card->x = (f32)(x0 + 0.85 * (card->x - x0));
    }
    operation_card_side(0);
    s_card_marker[1] = 0;
    if (operation_card_marker_blink()) {
        s_card_marker[1] = 1;
    }
    operation_card_warning();
}

/* "You can load your F-ZERO GX machine data ...", with the memory card warning. */
/* @orig title 0x0000B840 */
static void operation_card_page_ax_machines(void) {
    f32 slide;
    f32 alpha;
    s32 x;

    x = operation_caption_x(&slide);
    alpha = (1.0f - slide) * (1.0f - slide);
    operation_caption_begin(x, 345.0f, 0.5f, 0.8333333f, alpha);
    operation_caption_title(s_txt_card_ax_machines[g_language]);
    operation_card_window(x, alpha);
    operation_card_warning();
}

/* A fade through black between two parts of the presentation (the cards are removed halfway). */
/* @orig title 0x0000BAEC */
static void operation_card_page_fade_to_ranking(void) {
    if (s_caption_time == s_caption_duration / 2) {
        mem_set_fast(&s_cards[0], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[1], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[2], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[3], 0, sizeof(OperationCard));
        camera_set_type(CAMERA_TYPE_LIVE, 0);
    }
    s_cards[2].rot = (s16)(g_frame_counter << 9);
    screen2d_set_fade_alpha(1.0f - (f32)fabs((f32)(s_caption_duration / 2 - s_caption_time)) / (f32)(s_caption_duration / 2));
}

/* Card page between the internet ranking and the memory card pages (30 frames): a fade like
 * operation_card_page_fade_to_ranking; halfway it removes the cards and switches to the live camera. */
/* @orig title 0x0000BC04 */
static void operation_card_page_fade_to_memcard(void) {
    /* Halfway through the fade: clear the cards and switch to the live camera. */
    if (s_caption_time == s_caption_duration / 2) {
        mem_set_fast(&s_cards[0], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[1], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[2], 0, sizeof(OperationCard));
        mem_set_fast(&s_cards[3], 0, sizeof(OperationCard));
        camera_set_type(CAMERA_TYPE_LIVE, 0);
    }
    /* The screen is fully covered halfway and clear at both ends. */
    screen2d_set_fade_alpha(1.0f - (f32)fabs((f32)(s_caption_time - s_caption_duration / 2)) / (f32)(s_caption_duration / 2));
}

/* Every frame of the card presentation: the heading bar, the music, the pages at their frames and
 * the fade-out at the end. */
/* @orig title 0x0000BD08 */
static void operation_card_scene_update(void) {
    GameSettings settings;
    FontSprite bar;
    s32 start;
    s32 i;

    /* Half-transparent black heading bar at the top of the screen. */
    game_get_settings(&settings);
    bar = g_font_sprite_default;
    bar.id = BITMAP_ID(0, 0x12);
    bar.color.r = 0;
    bar.color.g = 0;
    bar.color.b = 0;
    bar.color.a = 0;
    bar.alpha = 0.5f;
    bar.flags = OPERATION_SPRITE_TOP_CENTER;
    bar.x = 320.0f;
    bar.y = 0.0f;
    bar.scale_y = 6.5f;
    bar.scale_x = 81.25f;
    sprite_put(&bar);

    /* Centred, slanted heading text. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(operation_text_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_space_scale(0.5f);
    font_print_set_align(FONT_ALIGN_CENTER);
    font_print_set_pos(320.0f, 26.0f);
    font_print_set_z(0.09f);
    font_print_set_scale(1.1111112f, 1.1111112f);
    /* Heading of the current part: license card, internet ranking, memory card. */
    if (s_card_frame < OPERATION_CARD_HEADING_RANKING) {
        font_printf_fit_width(s_txt_heading_license_card, 620.0f);
    } else if (s_card_frame < OPERATION_CARD_HEADING_MEMCARD) {
        font_printf_fit_width(s_txt_heading_internet_ranking, 620.0f);
    } else if (s_card_frame < OPERATION_CARD_END) {
        font_printf_fit_width(s_txt_heading_memory_card, 620.0f);
    }

    /* Run the race behind the cards; once it has ended, go to the ranking display. */
    if (game_sub_update() != 0) {
        g_game_next_submode = SMD_TITLE_RANKING;
        return;
    }
    /* Start the music once, after frame 3. */
    if (s_card_frame > 3 && s_bgm_started == 0) {
        sound_bgm_play(g_sound_streams->adxt[0], OPERATION_BGM);
        s_bgm_started = 1;
    }
    /* Start a page on its first frame (s_card_page_lengths: frames from one page start to the next). */
    start = 0;
    for (i = 0; i < s_card_page_num; i++) {
        if (start == s_card_frame) {
            s_caption = i;
            s_caption_duration = s_card_page_times[i];
            s_caption_time = s_card_page_times[i];
        }
        start += s_card_page_lengths[i];
    }
    /* No page running: clear the page state. */
    if (s_caption_time <= 0) {
        s_caption_time = 0;
        s_caption_duration = 0;
        s_caption = -1;
    }
    /* Spin cards 0 to 2 with the frame counter. */
    s_cards[1].rot = s_cards[0].rot = s_cards[2].rot = (s16)(g_frame_counter << 9);
    /* Run the current page for its remaining frames. */
    if (s_caption_time > 0) {
        s_caption_time--;
        if (s_caption >= 0 && s_caption < s_card_page_num) {
            s_card_pages[s_caption]();
        }
    }
    /* After the last page, jump to the fade-out. */
    if (s_card_frame == OPERATION_CARD_END) {
        s_card_frame = OPERATION_END_FRAME;
    }
    /* Fade the screen out at the end. */
    if (s_card_frame >= OPERATION_END_FRAME) {
        if (s_card_end_black != 0) {
            screen2d_set_fade_alpha(1.0f);
        } else {
            screen2d_set_fade_alpha((f32)(s_card_frame - OPERATION_END_FRAME) / (f32)OPERATION_END_FADE_FRAMES);
        }
    }
    /* After the fade-out, end the race behind the cards. */
    if (s_card_frame > OPERATION_EXIT_FRAME) {
        screen2d_set_fade_alpha(1.0f);
        game_end_now();
    }
    s_card_frame++;
}

/* Draws one card model at its position. */
static inline void operation_card_draw(const OperationCard* card, f32 scale, f32 model_scale, GmaModel* model) {
    objput_set_z_mode(1, 7, 1);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(card->x * scale, (card->y - 30.0f) * scale, -0.01f);
    mathutil_mtxA_rotate_y(card->rot);
    mathutil_mtxA_scale_s(model_scale * card->scale);
    gxutil_load_mtxa();
    objput_draw_model(model);
    objput_set_z_mode(1, 3, 1);
}

/* Draws the machine of parts of a card: the first part, then the other two with the matrix the first
 * one leaves (main_rel 0x14DE80 returns their attachment data in *part_a and *part_b). */
static inline void operation_card_draw_parts(const OperationCard* card, f32 scale, SelMachineDisp* parts, Vec** part_a,
                                             Vec** part_b) {
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(card->x * scale, (card->y - 30.0f) * scale, -0.01f);
    mathutil_mtxA_rotate_x(0x1000);
    mathutil_mtxA_rotate_y(card->rot);
    mathutil_mtxA_scale_s(0.001f * card->scale);
    gxutil_load_mtxa();
    sel_machine_disp_draw_body(parts, part_a, part_b, 1, 1.0f);
    mathutil_mtxA_push();
    sel_machine_disp_draw_cockpit(parts, *part_a, 1, 1.0f);
    mathutil_mtxA_peek();
    sel_machine_disp_draw_booster(parts, *part_b, 1, 1.0f);
    mathutil_mtx_stack_drop();
}

/* Draws a pointer marker (a yellow tinted model) at (x, y) pixels from the centre. */
static inline void operation_card_draw_marker(f32 x, f32 y, f32 scale, GmaModel* model) {
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(x * scale, y * scale, -0.009f);
    mathutil_mtxA_scale_s(1.5e-5f);
    gxutil_load_mtxa();
    objput_set_color_mul(1.0f, 1.0f, 0.0f, 1.0f);
    objput_draw_model(model);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
}

/* The "OperationCardDisp" event of the card presentation: darkens the screen and draws the four
 * cards and the pointer markers. */
/* @orig title 0x0000C038 */
void operation_card_disp(void* arg) {
    LightDesc light;
    f32 projection[7];
    Mtx44 ortho;
    GXColor shade = {0x00, 0x00, 0x00, 0x80};
    Vec* part_a = NULL;
    Vec* part_b = NULL;
    GmaModelEntry* models;
    GmaModel* model_cabinet;
    GmaModel* model_license_card;
    GmaModel* model_memory_card;
    GmaModel* model_marker;
    SelMachineDisp* parts;
    f32 scale;

    (void)arg;
    light = g_light_menu_desc;
    light.dir.x = g_light_menu_desc.dir.x * 0.7f - g_light_menu_desc.dir.y * 0.7f;
    light.dir.y = g_light_menu_desc.dir.x * 0.7f + g_light_menu_desc.dir.y * 0.7f;
    light.dir.z = g_light_menu_desc.dir.z;
    light_load_single(&light);
    models = operation_models();
    if (models == NULL) {
        return;
    }
    model_license_card = models[OPERATION_MODEL_LICENSE_CARD].model;
    model_memory_card = models[OPERATION_MODEL_MEMORY_CARD].model;
    model_cabinet = models[OPERATION_MODEL_CABINET].model;
    model_marker = models[OPERATION_MODEL_MARKER].model;

    /* half transparent black over the whole screen */
    GXGetProjectionv(projection);
    C_MTXOrtho(ortho, 0.0f, 448.0f, 0.0f, 640.0f, 0.0f, 100.0f);
    gxutil_set_projection(ortho, GX_ORTHOGRAPHIC);
    mathutil_mtxA_from_identity();
    gxutil_load_mtxa();
    operation_draw_rect(&shade, -1.0f, 481.0f, -1.0f, 641.0f);
    gxutil_set_projectionv(projection);

    prog_push_perspective();
    prog_set_perspective(45.0f, prog_get_aspect(), 0.001f, 100.0f);
    scale = operation_pixel_scale(0.01f);
    if (model_cabinet != NULL) {
        operation_card_draw(&s_cards[3], scale, 1.5e-5f, model_cabinet);
    }
    if (model_license_card != NULL) {
        operation_card_draw(&s_cards[0], scale, 6e-5f, model_license_card);
    }
    if (model_memory_card != NULL) {
        operation_card_draw(&s_cards[1], scale, 5e-5f, model_memory_card);
    }

    /* card 2: a machine of parts, flashing between the two while s_card_flash runs */
    if (s_card_flash != 0 && s_card_flash_timer <= 0) {
        parts = s_card_parts[1];
    } else if (s_card_flash != 0) {
        if (s_card_flash_timer > 90.0) {
            parts = s_card_flash_timer % 10 > 9 ? s_card_parts[1] : s_card_parts[0];
        } else if (s_card_flash_timer > 60.0) {
            parts = s_card_flash_timer % 10 > 6 ? s_card_parts[1] : s_card_parts[0];
        } else if (s_card_flash_timer > 30.0) {
            parts = s_card_flash_timer % 10 > 4 ? s_card_parts[1] : s_card_parts[0];
        } else {
            parts = s_card_flash_timer % 10 > 1 ? s_card_parts[1] : s_card_parts[0];
        }
        s_card_flash_timer--;
    } else {
        parts = s_card_parts[0];
    }
    if (parts != NULL) {
        /* drawn twice, with objput_set_z_mode(1, 7, 1) and with objput_set_z_mode(1, 3, 1) */
        objput_set_z_mode(1, 7, 1);
        operation_card_draw_parts(&s_cards[2], scale, parts, &part_a, &part_b);
        objput_set_z_mode(1, 3, 1);
        operation_card_draw_parts(&s_cards[2], scale, parts, &part_a, &part_b);
    }

    if (model_marker != NULL) {
        scale = operation_pixel_scale(0.009f);
        objput_set_z_mode(1, 7, 1);
        if (s_card_marker[1] != 0) {
            operation_card_draw_marker(-177.0f, 108.0f, scale, model_marker);
        }
        if (s_card_marker[0] != 0) {
            operation_card_draw_marker(-71.0f, 60.0f, scale, model_marker);
        }
        objput_set_z_mode(1, 3, 1);
    }
    prog_pop_perspective();
}

/* A quad of one colour on the 2D projection (from y0 to y1 and x0 to x1). */
/* @orig title 0x0000C7B0 */
static void operation_draw_rect(const GXColor* color, f32 y0, f32 y1, f32 x0, f32 x1) {
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    gxutil_set_num_chans(1);
    gxutil_set_num_tex_gens(0);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_direct(0);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_tev_swap_mode(0, 0, 0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_cull_mode(2);
    gxutil_set_vtx_desc_direct(0x200);
    GXSetTevColor(GX_TEVREG0, *color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(x0, y0, -1.0f);
    GXPosition3f32(x1, y0, -1.0f);
    GXPosition3f32(x1, y1, -1.0f);
    GXPosition3f32(x0, y1, -1.0f);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* The address of the F-ZERO site ("http://f-zero.jp/") in orange, offset by (x, y) pixels. */
/* @orig title 0x0000C9A8 */
static void operation_draw_url(s32 x, s32 y, f32 alpha) {
    GXColor color = {0xFF, 0xC8, 0x00, 0x00};

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_space_scale(0.5f);
    font_print_set_align(FONT_ALIGN_MIDDLE);
    font_print_set_z(0.09f);
    font_print_set_alpha(alpha);
    font_print_set_style(4);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(3.0f);
    color.a = (u8)(s32)(255.0f * alpha);
    font_print_set_color(color);
    font_print_set_scale(2.0f, 2.0f);
    font_print_set_pos((f32)(x + 100), (f32)(y + 240));
    font_printf(s_txt_url_scheme);
    font_print_set_scale(2.0f, 2.0f);
    font_print_set_pos((f32)(x + 189), (f32)(y + 240));
    font_printf(s_txt_url_colon);
    font_print_set_scale(1.0f, 2.0f);
    font_print_set_pos((f32)(x + 221), (f32)(y + 240));
    font_printf(s_txt_url_slashes);
    font_print_set_scale(2.0f, 2.0f);
    font_print_set_pos((f32)(x + 269), (f32)(y + 240));
    font_printf(s_txt_url_host);
    font_print_set_scale(1.0f, 2.0f);
    font_print_set_pos((f32)(x + 520), (f32)(y + 240));
    font_printf(s_txt_url_slash);
}

/* Text vertex function: moves the two top corners of a character by sprite->vertex_param (italics). */
/* @orig title 0x0000CC2C */
void operation_text_slant(FontSprite* sprite, FontVertex* vertices) {
    f32 shift = sprite->vertex_param;

    vertices[0].x = vertices[0].x + shift;
    vertices[1].x = vertices[1].x + shift;
}

/* A pulsing button icon at (x, y) on the screen, pointing at the button the caption is about. */
/* @orig title 0x0000CC4C */
static void operation_draw_button_icon(s32 x, s32 y) {
    GmaModelEntry* models;
    GmaModel* model;
    f32 scale;
    f32 phase;
    f32 dx;
    f32 dy;
    f32 bounce;
    f32 wave;

    models = operation_models();
    if (models == NULL) {
        return;
    }
    model = models[OPERATION_MODEL_BUTTON_ICON].model;
    objput_set_z_mode(1, 7, 1);
    scale = operation_pixel_scale(0.03f);
    prog_push_perspective();
    prog_set_perspective(45.0f, prog_get_aspect(), 0.001f, 100.0f);
    phase = (f32)(g_main_loop_count % 40) / 40.0f;
    mathutil_mtxA_from_identity();
    dx = (f32)(x - 320) * scale;
    dy = (f32)(y - 240) * scale;
    mathutil_mtxA_translate_xyz(dx, dy, -0.03f);
    bounce = (40.0f * phase - 20.0f) * scale;
    mathutil_mtxA_translate_xyz(bounce, bounce, 0.0f);
    mathutil_mtxA_rotate_z(-0x2000);
    mathutil_mtxA_scale_s(5.5e-5f);
    gxutil_load_mtxa();
    wave = 32768.0f * phase;
    objput_set_alpha(mathutil_sin((s16)(s32)wave));
    objput_set_color_mul(0.0f, 0.0f, 0.0f, 1.0f);
    objput_draw_model(model);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(dx, dy, -0.03f);
    mathutil_mtxA_translate_xyz(bounce, bounce, 0.0f);
    mathutil_mtxA_rotate_z(-0x2000);
    mathutil_mtxA_scale_s(5e-5f);
    gxutil_load_mtxa();
    objput_set_alpha(mathutil_sin((s16)(s32)wave));
    objput_set_color_mul(1.0f, 1.0f, 0.0f, 1.0f);
    objput_draw_model(model);
    objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f);
    prog_pop_perspective();
    objput_set_alpha(1.0f);
    objput_set_z_mode(1, 3, 1);
}

/* ---------------------------------------------------------------------------------------------- */
/* The ranking display                                                                            */
/* ---------------------------------------------------------------------------------------------- */

/* Race hooks of the race behind the ranking display. */
/* @orig title 0x0000CF58 */
s32 operation_ranking_race_frame(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* race_end_hook of the race behind the ranking display: always 0, so the race does not end through the
 * end-of-race checks. */
/* @orig title 0x0000CF60 */
s32 operation_ranking_race_check_end(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* pause_hook of the race behind the ranking display: returns GAME_HOOK_END, so pausing ends the race. */
/* @orig title 0x0000CF68 */
s32 operation_ranking_race_on_pause(GameSettings* settings) {
    (void)settings;
    return GAME_HOOK_END;
}

/* race_start_hook of the race behind the ranking display: hides the whole HUD when the race starts. */
/* @orig title 0x0000CF70 */
s32 operation_ranking_race_on_start(GameSettings* settings) {
    (void)settings;
    hud_hide_all();
    return 0;
}

/* Set-up of the race behind the ranking display (game_sub_start): installs its race hooks, sets the race
 * flags and uses the live camera. */
/* @orig title 0x0000CF94 */
void operation_ranking_race_setup(GameSettings* settings) {
    settings->frame_hook = operation_ranking_race_frame;
    settings->pause_hook = operation_ranking_race_on_pause;
    settings->race_end_hook = operation_ranking_race_check_end;
    settings->race_start_hook = operation_ranking_race_on_start;
    settings->flags |= GAME_SETTINGS_FLAG_NO_COUNTDOWN | GAME_SETTINGS_FLAG_NO_COURSE_VIEW;
    settings->flags |= GAME_SETTINGS_FLAG_CAR_UPDATE | GAME_SETTINGS_FLAG_ROLLING_START;
    settings->flags |= GAME_SETTINGS_FLAG_RESTORE;
    settings->flags |= GAME_SETTINGS_FLAG_TITLE_CARD;
    camera_set_type(CAMERA_TYPE_LIVE, 0);
}

/* Exit callback of the race behind the ranking display (game_sub_set_exit_func): does nothing. */
/* @orig title 0x0000D020 */
void operation_ranking_race_exit(GameSettings* settings) { (void)settings; }

/* The ranking display (title_ranking_init / update / exit). */
/* @orig title 0x0000D024 */
void operation_ranking_init(void) { s_ranking.delay = 4; }

/* Every frame of the ranking display (title_ranking_update). The fourth call after operation_ranking_init
 * starts the race of the next course behind it and loads that course's ranking; then the help text
 * passes, the ranking is shown, and when s_ranking.timer runs out the screen is covered and the race ends. */
/* @orig title 0x0000D034 */
void operation_ranking_update(void) {
    /* Help text per language (g_language); the European languages only have placeholders. */
    const char* texts[TITLE_LANG_NUM] = {s_txt_ranking_help_en, "GER", "FRA", "SPA", "ITA", s_txt_ranking_help_jp};
    GXColor color = {0xFF, 0xFF, 0xFF, 0x00};
    f64 slide;
    f64 fade;
    f32 x;
    f32 alpha;
    s32 course;

    /* Set-up call (s_ranking.delay counts down from 4): race and ranking of the next course. */
    if (s_ranking.delay == 1) {
        /* the next course of the cycle */
        course = s_ranking_course + 1;
        if (course > OPERATION_COURSE_LAST) {
            course = OPERATION_COURSE_FIRST;
        } else if (course < OPERATION_COURSE_FIRST) {
            course = OPERATION_COURSE_LAST;
        }
        s_ranking.course = (u8)course;
        s_ranking_course = (u8)course;
        game_set_race_kind(GAME_RACE_KIND_PLAIN);
        game_setup_race(NULL, 3, 1, s_ranking_course, 10, 10, 0);
        game_set_players(0, NULL, NULL, NULL);
        game_sub_start(operation_ranking_race_setup, 1);
        game_sub_set_exit_func(operation_ranking_race_exit);
        game_set_demo_player_models(0);
        sel_ranking_set_rows(g_sel_result_screen);
        sel_ranking_records_init();
        ranking_init();
        ranking_load(s_ranking.course);
        s_ranking.timer = 1020;
        s_ranking.skipped = 0;
        bitmap_load_ctgr(BITMAP_CTGR_RANK);
        bitmap_load_ctgr(BITMAP_CTGR_RES);
        bitmap_load_ctgr(BITMAP_CTGR_RESAC);
    }
    /* Nothing more until the fifth call. */
    if (s_ranking.delay-- > 0) {
        return;
    }

    /* the help text slides in from the left, stays and slides out to the right, fading */
    /* Sound as the help text starts to appear (s_ranking.timer counts down from 1020). */
    if (s_ranking.skipped == 0 && s_ranking.timer == 989.0) {
        sound_se_play(OPERATION_SE_RANKING);
    }
    if (s_ranking.skipped == 0) {
        if (s_ranking.timer < 795.0) {
            slide = (f32)(s_ranking.timer - 795.0) / 15.0;
        } else if (s_ranking.timer > 975.0) {
            slide = (f32)(s_ranking.timer - 975.0) / 15.0;
        } else {
            slide = 0.0;
        }
        x = (f32)(320.0 + 640.0 * slide);
        if (s_ranking.timer < 780.0 || s_ranking.timer > 990.0) {
            fade = 0.0;
        } else if (s_ranking.timer > 795.0 && s_ranking.timer < 975.0) {
            fade = 1.0;
        } else if (s_ranking.timer >= 780.0 && s_ranking.timer <= 795.0) {
            fade = (f32)(s_ranking.timer - 780.0) / 15.0;
        } else {
            fade = (f32)(990.0 - s_ranking.timer) / 15.0;
        }
        alpha = (f32)fade;
        alpha = alpha * alpha;
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_set_pos(x, 240.0f);
        font_print_set_z(0.0f);
        if (g_language == TITLE_LANG_JAPANESE) {
            font_print_set_scale(1.0f, 1.0f);
        } else {
            font_print_set_scale(0.8333333f, 0.8333333f);
        }
        font_print_set_alpha(alpha);
        font_frame_begin();
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(5.0f);
        font_print(texts[g_language]);
        color.a = (u8)(s32)(255.0f * alpha);
        font_frame_draw_panel(color, 20.0f);
    }
    sel_ranking_records_update(&s_ranking, 0);
    /* a button of the second controller's pad or A, B, Y of the first skips the help text */
    /* Skipping also keeps the ranking on the screen 1800 frames longer. */
    if ((g_pad_buttons[1].pressed & PAD_BUTTON_UP) || (g_pad_buttons[1].pressed & PAD_BUTTON_DOWN) ||
        (g_pad_buttons[1].pressed & PAD_BUTTON_LEFT) || (g_pad_buttons[1].pressed & PAD_BUTTON_RIGHT) ||
        (g_pad_buttons[0].pressed & PAD_BUTTON_Y) || (g_pad_buttons[0].pressed & PAD_BUTTON_B) ||
        (g_pad_buttons[0].pressed & PAD_BUTTON_A)) {
        if (s_ranking.skipped == 0) {
            s_ranking.skipped = 1;
            s_ranking.timer = (s32)(s_ranking.timer + 1800.0);
        }
    }
    sel_ranking_disp(10, &s_ranking);
    /* Run the race; once it has ended, go to the start-up logos. */
    if (game_sub_update() != 0) {
        g_game_next_submode = SMD_TITLE_LOGO;
        return;
    }
    /* When s_ranking.timer runs out: cover the screen and end the race. */
    if (s_ranking.timer-- < 0) {
        screen2d_set_fade_alpha(1.0f);
        game_end_now();
    }
}

/* End of the ranking display (title_ranking_exit; skipped when START leaves the title): unloads its bitmaps
 * and closes the ranking and the ranking records. */
/* @orig title 0x0000D5F4 */
void operation_ranking_exit(void) {
    bitmap_unload_ctgr(BITMAP_CTGR_RANK);
    bitmap_unload_ctgr(BITMAP_CTGR_RESAC);
    bitmap_unload_ctgr(BITMAP_CTGR_RES);
    ranking_exit();
    sel_ranking_records_exit();
}
