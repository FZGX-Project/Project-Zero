/* interview.c - the interview module (fze.interview.rel, source file "interview.c", the file name of its
 * allocations): after a Grand Prix the F-ZERO TV reporter interviews the champion in the studio of the
 * "winning" background (bg_win.c). The module starts with the debug menu (SMD_INT_MENU, from the title
 * screen) or straight with the interview (SMD_INT_INTERVIEW): the TV opening, the reporter's introduction,
 * the question menu, the champion's answers played from the pilot's dialogue file (captions, voice, camera
 * paths), the closing and the hand-over to the next mode (or the pilot's ending movie after a Master class
 * win). Entry point: interview_prolog (module table), which installs the driver hooks interview_frame,
 * interview_run_tasks and interview_scene_start; the submodes are in s_scenes. The structures (talks,
 * camera paths) are in interview.h, the camera path data in interview_camdata.inc. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "interview/interview.h"
#include "cri/cri_adxt.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/disc_texts.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bg_cas.h"
#include "main/bg_win.h"
#include "main/bitmap.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/car_test.h"
#include "main/rep_memcard.h"
#include "main/screen_effect.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* s_flags */
#define INTERVIEW_FLAG_INTERVIEW 0x00000001u         /* the interview runs (SMD_INT_INTERVIEW was entered for it) */
#define INTERVIEW_FLAG_00000004 0x00000004u          /* cleared when the debug menu starts the interview */
#define INTERVIEW_FLAG_00000008 0x00000008u          /* cleared when the debug menu starts the interview */
#define INTERVIEW_FLAG_AFTER_MOVIE 0x00200000u       /* back from the pilot's ending movie: autosave, then leave */
#define INTERVIEW_FLAG_PROP 0x00400000u              /* the champion's prop (pilots 8 and 35, s_prop) is shown */
#define INTERVIEW_FLAG_COMMENT_50 0x00800000u        /* the reporter's comment is "int_50" (its picture, "INT_ADD") */
#define INTERVIEW_FLAG_REPORTER_CAPTION 0x01000000u  /* state 2..3 (the reporter's introduction): his caption and its
                                                        window are drawn (interview_overlay_draw) */
#define INTERVIEW_FLAG_TV_OVERLAY 0x02000000u        /* state 1..8: the TV overlay is drawn */
#define INTERVIEW_FLAG_TV_LOGO 0x04000000u           /* state 0..8: the F-ZERO TV logo is shown */
#define INTERVIEW_FLAG_CAPTION_WINDOW 0x08000000u    /* state 6..8 (an answer): the caption window is drawn */
#define INTERVIEW_FLAG_LEAVING 0x10000000u           /* the closing fade runs; interview_leave follows */
#define INTERVIEW_FLAG_DEBUG_MENU 0x20000000u        /* the module was started from the title screen */
#define INTERVIEW_FLAG_40000000 0x40000000u          /* set by interview_menu_init */
#define INTERVIEW_FLAG_CAMERA_DEBUG 0x80000000u /* the camera debug menu runs (interview_camera_debug_update / interview_camera_debug_draw) */

/* Event lists of the module (event_init) and the screen fades (frames). */
#define INTERVIEW_TASK_NUM 0x80
#define INTERVIEW_FADE_FRAMES 30

/* FontSprite.flags anchors of the module's sprites. */
#define INTERVIEW_SPRITE_TOP_LEFT (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define INTERVIEW_SPRITE_CENTERED (2u | (2u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* SelCar.flags of the champion while its "_BOARD" part is drawn on its own (interview_board_update). */
#define INTERVIEW_CAR_FLAG_BOARD 0x08000000u

/* Model of the reporter (interview_rob_create). */
#define INTERVIEW_REPORTER_MODEL 0x2C

/* Sound effects (sound_se_play). */
#define INTERVIEW_SE_DECIDE 0xA91A0400u /* a question was chosen */
#define INTERVIEW_SE_CURSOR 0xA91A0500u
#define INTERVIEW_SE_OUTRO 0xA91A0600u  /* the closing picture is in (interview_outro_sprite_draw; not after a Master
                                           class win) */
#define INTERVIEW_SE_NOTICE 0xA91A0700u /* the Diamond cup / Master class notice */

/* Music (sound_bgm_play). */
#define INTERVIEW_BGM_INTERVIEW 0x12
#define INTERVIEW_BGM_CLOSING 0x13

/* Output volumes of the two streams (ADXT_SetOutVol, 0.1 dB): music and voice. */
#define INTERVIEW_VOLUME_OFF (-999)

/* Pilots (g_pilot_names) with their own question table (s_questions_*), with a prop (s_prop) or with their own
 * scene during an answer. */
#define INTERVIEW_PILOT_BABA 3
#define INTERVIEW_PILOT_PICO 5
#define INTERVIEW_PILOT_BLACK_SHADOW 29
#define INTERVIEW_PILOT_DIGIBOY 32
#define INTERVIEW_PILOT_OCTOMAN 7   /* draws "OCT_CHILD" models during answer 9 */
#define INTERVIEW_PILOT_EAD 8       /* prop model 8 (variant 3), a crowd of 144 during answer 16 */
#define INTERVIEW_PILOT_DAIGOROH 35 /* prop model 4 (variant 1) placed by "sp_winners_set" during answer 8 */
#define INTERVIEW_PILOT_CLASH 28    /* stands on its machine during answer 12 (interview_champion_on_machine_update) */

/* s_pilot_kinds: the height the reporter holds the microphone at ("INT_MIKE_LOW", "INT_MIKE", "INT_MIKE_HI");
 * FEAR_MIN..MAX: the reporter is scared of the champion (motions "*_KOW", "*_KOW_HI", "*_fear" texts). */
#define INTERVIEW_KIND_LOW 0
#define INTERVIEW_KIND_NORMAL 1
#define INTERVIEW_KIND_HIGH 2
#define INTERVIEW_KIND_FEAR_MIN 3 /* high */
#define INTERVIEW_KIND_FEAR_MAX 4

/* Master class (s_class): the pilot's ending movie follows the interview. */
#define INTERVIEW_CLASS_MASTER 3

/* The pilot whose movie number is 0 (interview_start_ending_movie). */
#define INTERVIEW_MOVIE_PILOT_FIRST 30

/* A talk of the module's own data (only its captions are played): cue 0 at frame 0, no other cues,
 * InterviewTalk.unused_0AC and unused_0B0 1.0 as in the dialogue files. */
#define INTERVIEW_INTRO_TALK(str)                                                         \
    {.cues = {{.frame = 0}, {.frame = -1}, {.frame = -1}, {.frame = -1}, {.frame = -1}}, \
     .unused_0AC = 1.0f,                                                                  \
     .unused_0B0 = 1.0f,                                                                  \
     .text = (str)}

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0-0x5EE90 and 0x63190: the camera paths of the answers (s_cam_path_default, s_cam_paths). */
#include "interview/interview_camdata.inc"

/* .data 0x5EED4: "質問を選んでください" (the Japanese title of the question menu, measured without its
 * readings). */
static const char s_select_question_jp[] =
    "\x8E\xBF\x96\xE2\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2";

/* .data 0x5EEEC: the title of the question menu per language. */
static const char* const s_select_question_texts[INTERVIEW_LANG_NUM] = {
    "Select a Question", "Select(GER)", "Select(FRA)", "Select(SPA)", "Select(ITA)", s_select_question_jp,
};

/* .data 0x5EF88: the ticker's words after the champion's name per language (interview_reporter_caption_draw) */
static const char* const s_headline_champion[INTERVIEW_LANG_NUM] = {
    "is the F-ZERO Grand Prix Champion!",
    "Champion(GER)",
    "Champion(FRA)",
    "Champion(SPA)",
    "Champion(ITA)",
    "\x82\xAA F-ZERO GRAND PRIX \x91\x8D\x8D\x87\x97" "D\x8F\x9F\x81" "B",
};

/* port: the ticker's headlines and the reporter's introductions below are not part of the program: the application
 * reads them from the player's fze.interview.rel at start (dol/disc_texts.h), and the tables point at them by their
 * console .data offsets (INTERVIEW_TEXT). Rows per language: English, German, French, Spanish, Italian, Japanese (the
 * console's German, French, Spanish and Italian rows are placeholders). */
/* .data 0x5F2D8: the ticker's first headline per language (s_topics[0]) */
static const char* const s_headlines_a[INTERVIEW_LANG_NUM][6] = {
    {INTERVIEW_TEXT(0x5EFA0), INTERVIEW_TEXT(0x5EFDC), INTERVIEW_TEXT(0x5F034), INTERVIEW_TEXT(0x5F080),
     INTERVIEW_TEXT(0x5F0D4), INTERVIEW_TEXT(0x5F134)},
    {INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180),
     INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180)},
    {INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184),
     INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184)},
    {INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188),
     INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188)},
    {INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C),
     INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C)},
    {INTERVIEW_TEXT(0x5F190), INTERVIEW_TEXT(0x5F1C0), INTERVIEW_TEXT(0x5F1FC), INTERVIEW_TEXT(0x5F22C),
     INTERVIEW_TEXT(0x5F25C), INTERVIEW_TEXT(0x5F2A4)},
};

/* .data 0x5F664: the second headline (s_topics[1]) */
static const char* const s_headlines_b[INTERVIEW_LANG_NUM][5] = {
    {INTERVIEW_TEXT(0x5F368), INTERVIEW_TEXT(0x5F3B4), INTERVIEW_TEXT(0x5F410), INTERVIEW_TEXT(0x5F468),
     INTERVIEW_TEXT(0x5F4AC)},
    {INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180),
     INTERVIEW_TEXT(0x5F180)},
    {INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184),
     INTERVIEW_TEXT(0x5F184)},
    {INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188),
     INTERVIEW_TEXT(0x5F188)},
    {INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C),
     INTERVIEW_TEXT(0x5F18C)},
    {INTERVIEW_TEXT(0x5F508), INTERVIEW_TEXT(0x5F54C), INTERVIEW_TEXT(0x5F588), INTERVIEW_TEXT(0x5F5D8),
     INTERVIEW_TEXT(0x5F61C)},
};

/* .data 0x5F99C: the third headline (s_topics[2]) */
static const char* const s_headlines_c[INTERVIEW_LANG_NUM][5] = {
    {INTERVIEW_TEXT(0x5F6DC), INTERVIEW_TEXT(0x5F734), INTERVIEW_TEXT(0x5F774), INTERVIEW_TEXT(0x5F7B8),
     INTERVIEW_TEXT(0x5F828)},
    {INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180), INTERVIEW_TEXT(0x5F180),
     INTERVIEW_TEXT(0x5F180)},
    {INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184), INTERVIEW_TEXT(0x5F184),
     INTERVIEW_TEXT(0x5F184)},
    {INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188), INTERVIEW_TEXT(0x5F188),
     INTERVIEW_TEXT(0x5F188)},
    {INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C), INTERVIEW_TEXT(0x5F18C),
     INTERVIEW_TEXT(0x5F18C)},
    {INTERVIEW_TEXT(0x5F870), INTERVIEW_TEXT(0x5F8B8), INTERVIEW_TEXT(0x5F8EC), INTERVIEW_TEXT(0x5F924),
     INTERVIEW_TEXT(0x5F968)},
};

/* .data 0x62778: the Japanese titles of the questions (used when the dialogue file has none). */
static const char* const s_question_titles_jp[16] = {
    "\x97"
    "D[\x82\xE4\x82\xA4\x81@]\x8F\x9F[\x82\xB5\x82\xE5\x82\xA4]\x82\xA8\x82\xDF\x82\xC5\x82\xC6\x82\xA4" /* 優[ゆう　]勝[しょう]おめでとう
                                                                                                          */
    ,
    "\x82\xC8\x82\xBA\x82"
    "e\x81|\x82y\x82"
    "d\x82q\x82n\x83\x8C\x81[\x83T\x81[\x82\xC9\x82\xC8\x82\xC1\x82\xBD\x82\xCC\x81H" /* なぜＦ－ＺＥＲＯレーサーになったの？
                                                                                       */
    ,
    "\x82\xA2\x82\xA2\x83}\x83V\x83\x93\x82\xF0\x8E\x9D[\x82\xE0]\x82\xC1\x82\xC4\x82\xE9\x82\xE6\x82\xCB" /* いいマシンを持[も]ってるよね
                                                                                                            */
    ,
    "\x8F\x9F[\x81@\x82\xB5\x82\xE5\x82\xA4]\x97\x98[\x81@\x82\xE8]\x82\xCC\x94\xE9[\x82\xD0]\x8C\x8D[\x82\xAF\x82\xC2]"
    "\x82\xCD\x81H" /* 勝[　しょう]利[　り]の秘[ひ]訣[けつ]は？ */,
    "\x83\x89\x83"
    "C\x83o\x83\x8B\x82\xBD\x82\xBF\x82\xD6\x83\x81\x83"
    "b\x83Z\x81[\x83W\x82\xF0" /* ライバルたちへメッセージを */,
    "\x83"
    "e\x83\x8C\x83r\x82\xCC\x91O[\x82\xDC\x82\xA6]\x82\xCC\x82\xDD\x82\xF1\x82\xC8\x82\xC9\x83\x81\x83"
    "b\x83Z\x81[\x83W\x82\xF0" /* テレビの前[まえ]のみんなにメッセージを */,
    "\x83G\x83L\x83X\x83p\x81[\x83g\x83N\x83\x89\x83X\x97"
    "D[\x82\xE4\x82\xA4\x81@]\x8F\x9F[\x82\xB5\x82\xE5\x82\xA4]\x82\xA8\x82\xDF\x82\xC5\x82\xC6\x82\xA4" /* エキスパートクラス優[ゆう　]勝[しょう]おめでとう
                                                                                                          */
    ,
    "\x82\xB1\x82\xCC\x8C\xE3[\x82\xA0\x82\xC6]\x82\xCC\x97\\[\x82\xE6]\x92\xE8[\x82\xC4\x82\xA2]\x82\xCD\x81H" /* この後[あと]の予[よ]定[てい]は？
                                                                                                                 */
    ,
    "\x8F\xDC[\x82\xB5\x82\xE5\x82\xA4]\x8B\xE0[\x81@\x82\xAB\x82\xF1]\x82\xF0\x89\xBD[\x82\xC8\x82\xC9]"
    "\x82\xC9\x82\xC2\x82\xA9\x82\xA4\x82\xCC\x81H" /* 賞[しょう]金[　きん]を何[なに]につかうの？ */,
    "\x83T\x83"
    "C\x83\x93\x82\xF0\x97\x8A[\x82\xBD\x82\xCC]\x82\xDE\x82\xE6" /* サインを頼[たの]むよ */,
    "11\x94\xD4\x96\xDA\x82\xCC\x8E\xBF\x96\xE2" /* 11番目の質問 */,
    "12\x94\xD4\x96\xDA\x82\xCC\x8E\xBF\x96\xE2" /* 12番目の質問 */,
    "13\x94\xD4\x96\xDA\x82\xCC\x8E\xBF\x96\xE2" /* 13番目の質問 */,
    "14\x94\xD4\x96\xDA\x82\xCC\x8E\xBF\x96\xE2" /* 14番目の質問 */,
    "15\x94\xD4\x96\xDA\x82\xCC\x8E\xBF\x96\xE2" /* 15番目の質問 */,
    "16\x94\xD4\x96\xDA\x82\xCC\x8E\xBF\x96\xE2" /* 16番目の質問 */,
};

/* .data 0x6282C: the first line of the unlock notices per g_language */
static const char* const s_congrats_texts[INTERVIEW_LANG_NUM] = {
    "CONGRATULATIONS!!",
    "CONGRATULATIONS!!(GER)",
    "CONGRATULATIONS!!(FRA)",
    "CONGRATULATIONS!!(SPA)",
    "CONGRATULATIONS!!(ITA)",
    "CONGRATULATIONS!!",
};

/* .data 0x6288C: the second line of the unlock notices per g_language */
static const char* const s_you_got_texts[INTERVIEW_LANG_NUM] = {
    "YOU GOT",
    "YOU GOT(GER)",
    "YOU GOT(FRA)",
    "YOU GOT(SPA)",
    "YOU GOT(ITA)",
    "YOU GOT",
};

/* .data 0x628E8: the cup names of the debug menu per language (index cup + 1). */
static const char* const s_cup_names[6][6] = {
    {"ALL CUP", "RUBY CUP", "SAPPHIRE CUP", "EMERALD CUP", "DIAMOND CUP", "AX CUP"},
    {"GER", "GER", "GER", "GER", "GER", NULL},
    {"FRA", "FRA", "FRA", "FRA", "FRA", NULL},
    {"SPA", "SPA", "SPA", "SPA", "SPA", NULL},
    {"ITA", "ITA", "ITA", "ITA", "ITA", NULL},
    {"ALL CUP", "RUBY CUP", "SAPPHIRE CUP", "EMERALD CUP", "DIAMOND CUP", "AX CUP"},
};

/* .data 0x629B8: the class names of the debug menu per language. */
static const char* const s_class_names[6][4] = {
    {"NOVICE CLASS", "STANDARD CLASS", "EXPERT CLASS", "MASTER CLASS"},
    {"GER", "GER", "GER", "GER"},
    {"FRA", "FRA", "FRA", "FRA"},
    {"SPA", "SPA", "SPA", "SPA"},
    {"ITA", "ITA", "ITA", "ITA"},
    {"NOVICE CLASS", "STANDARD CLASS", "EXPERT CLASS", "MASTER CLASS"},
};

/* .data 0x62A38: the screen clear colours of the camera debug menu (InterviewDebug.clear_color) */
static const char* const s_clear_color_names[4] = {
    "BLACK",
    "GRAY",
    "BLUE",
    "WHITE?",
};

/* .data 0x62D1C: the language names of the debug menu. */
static const char* const s_language_names[7] = {
    "ENGLISH", "GERMAN", "FRENCH", "SPANISH", "ITALIAN", "JAPANESE", "LANG_MAX",
};

/* .data 0x62A48: per champion, how far the reporter stands back (x, z) from the champion. */
static const Vec s_pilot_offsets[INTERVIEW_PILOT_NUM] = {
    /*  0 */ {0.1f, 0.0f, 0.1f},
    /*  1 */ {0.0f, 0.0f, 0.0f},
    /*  2 */ {0.0f, 0.0f, 0.0f},
    /*  3 */ {0.0f, 0.0f, 0.0f},
    /*  4 */ {0.1f, 0.0f, 0.0f},
    /*  5 */ {0.1f, 0.0f, 0.0f},
    /*  6 */ {0.0f, 0.0f, 0.0f},
    /*  7 */ {0.05f, 0.0f, 0.1f},
    /*  8 */ {0.22f, 0.0f, 0.24f},
    /*  9 */ {0.0f, 0.0f, 0.0f},
    /* 10 */ {0.05f, 0.0f, 0.2f},
    /* 11 */ {0.0f, 0.0f, 0.0f},
    /* 12 */ {0.05f, 0.0f, 0.0f},
    /* 13 */ {0.05f, 0.0f, 0.05f},
    /* 14 */ {0.1f, 0.0f, 0.0f},
    /* 15 */ {0.0f, 0.0f, 0.0f},
    /* 16 */ {0.03f, 0.0f, 0.0f},
    /* 17 */ {0.0f, 0.0f, 0.0f},
    /* 18 */ {0.0f, 0.0f, 0.0f},
    /* 19 */ {0.0f, 0.0f, 0.0f},
    /* 20 */ {0.0f, 0.0f, 0.0f},
    /* 21 */ {0.15f, 0.0f, 0.1f},
    /* 22 */ {0.0f, 0.0f, 0.0f},
    /* 23 */ {0.07f, 0.0f, 0.07f},
    /* 24 */ {0.05f, 0.0f, 0.05f},
    /* 25 */ {0.0f, 0.0f, 0.0f},
    /* 26 */ {0.15f, 0.0f, 0.15f},
    /* 27 */ {0.05f, 0.0f, 0.05f},
    /* 28 */ {0.08f, 0.0f, 0.05f},
    /* 29 */ {0.1f, 0.0f, 0.1f},
    /* 30 */ {0.1f, 0.0f, 0.1f},
    /* 31 */ {0.1f, 0.0f, 0.15f},
    /* 32 */ {0.05f, 0.0f, 0.05f},
    /* 33 */ {0.0f, 0.0f, 0.0f},
    /* 34 */ {0.12f, 0.0f, 0.15f},
    /* 35 */ {0.0f, 0.0f, 0.0f},
    /* 36 */ {0.0f, 0.0f, 0.0f},
    /* 37 */ {0.0f, 0.0f, 0.0f},
    /* 38 */ {0.0f, 0.0f, 0.0f},
    /* 39 */ {0.0f, 0.0f, 0.0f},
    /* 40 */ {0.0f, 0.0f, 0.0f},
};

/* .data 0x62C34: per champion, how the reporter treats it (INTERVIEW_KIND_FEAR_MIN..MAX: scared). */
static const s16 s_pilot_kinds[INTERVIEW_PILOT_NUM] = {
    1, 1, 1, 1, 1, 4, 1, 2, 1, 1, 1, 1, 3, 1, 2, 1, 1, 1, 2, 2, 1,
    1, 1, 1, 4, 1, 1, 1, 1, 3, 3, 2, 1, 0, 2, 0, 1, 1, 1, 1, 2,
};

/* .data 0x62C88: the output volume of each machine's answer voices (ADXT_SetOutVol, 0.1 dB; index: the
 * champion's machine, interview_champion_answer). */
static const s16 s_machine_voice_volumes[INTERVIEW_PILOT_NUM] = {
    -10, -35, -20, -20, -20, -40, -60, -20, -55, -30, -20, -45, -20, -20,
    -20, -40, -20, -20, -30, -20, -20, -20, -20, -20, -20, -20, -20, -20,
    -20, -20, -40, -20, -20, -20, -30, -20, -20, -50, -20, -30, -20,
};

/* .data 0x62D38: the questions offered per cup and class (question ids 1..16, -1: none); pilots 5, 3, 29
 * and 32 have their own tables. */
static const s16 s_questions[INTERVIEW_CUP_NUM][INTERVIEW_CLASS_NUM][INTERVIEW_QUESTION_MAX] = {
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 3, 10}, {4, 5, 6, 11}, {7, 8, 9, 12}, {13, 14, 15, 16}},
    {{1, 2, 3, 14}, {4, 5, 6, 15}, {7, 8, 9, 16}, {10, 11, 12, 13}},
};

/* .data 0x62DD8 */
static const s16 s_questions_pico[INTERVIEW_CUP_NUM][INTERVIEW_CLASS_NUM][INTERVIEW_QUESTION_MAX] = {
    {{1, 2, 4, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 4, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 4, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 4, 10}, {4, 5, 6, 11}, {7, 8, 9, 12}, {13, 14, 15, 16}},
    {{1, 2, 4, 14}, {4, 5, 6, 15}, {7, 8, 9, 16}, {10, 11, 12, 13}},
};

/* .data 0x62E78 */
static const s16 s_questions_baba[INTERVIEW_CUP_NUM][INTERVIEW_CLASS_NUM][INTERVIEW_QUESTION_MAX] = {
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {8, 9, 14, -1}, {12, 14, 15, 16}},
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {8, 9, 14, -1}, {12, 14, 15, 16}},
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {8, 9, 14, -1}, {12, 14, 15, 16}},
    {{1, 2, 3, 10}, {4, 5, 6, 11}, {8, 9, 12, 14}, {12, 14, 15, 16}},
    {{1, 2, 3, 14}, {4, 5, 6, 15}, {8, 9, 14, 16}, {10, 11, 12, -1}},
};

/* .data 0x62F18 */
static const s16 s_questions_black_shadow[INTERVIEW_CUP_NUM][INTERVIEW_CLASS_NUM][INTERVIEW_QUESTION_MAX] = {
    {{1, 2, 3, -1}, {4, 6, 13, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 3, -1}, {4, 6, 13, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 3, -1}, {4, 6, 13, -1}, {7, 8, 9, -1}, {13, 14, 15, 16}},
    {{1, 2, 3, 10}, {4, 6, 11, 13}, {7, 8, 9, 12}, {13, 14, 15, 16}},
    {{1, 2, 3, 14}, {4, 6, 13, 15}, {7, 8, 9, 16}, {10, 11, 12, 13}},
};

/* .data 0x62FB8 */
static const s16 s_questions_digiboy[INTERVIEW_CUP_NUM][INTERVIEW_CLASS_NUM][INTERVIEW_QUESTION_MAX] = {
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {12, 13, 15, 16}},
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {12, 13, 15, 16}},
    {{1, 2, 3, -1}, {4, 5, 6, -1}, {7, 8, 9, -1}, {12, 13, 15, 16}},
    {{1, 2, 3, 10}, {4, 5, 6, 11}, {7, 8, 9, 12}, {12, 13, 15, 16}},
    {{1, 2, 3, 12}, {4, 5, 6, 15}, {7, 8, 9, 16}, {10, 11, 12, 13}},
};

/* .data 0x63058: the frames (of s_frame for states 1..4, of s_outro_frame from 9 on) at which the
 * interview reaches a state (-1: by other means). */
static const s32 s_state_frames[17] = {0, 420, 620, 680, 1260, -1, -1, -1, -1, 50, 400, -1, 560, 630, 740, 870, 1230};

/* .data 0x63150: the champion's motion of a cue without a motion name, per talk. */
static const char* const s_talk_motions[INTERVIEW_TALK_NUM] = {
    "INT_01", "INT_02", "INT_03", "INT_04", "INT_05", "INT_06", "INT_07", "INT_08",
    "INT_09", "INT_10", "INT_11", "INT_12", "INT_13", "INT_14", "INT_15", "INT_16",
};

/* .data 0x63BD0: the camera path of the opening. */
static const InterviewCamKey s_cam_keys_intro[4] = {
    {420,
     0.01f,
     {0, {777.056f, 90.271f, -53.761f}, {937.238f, 310.38f, -3.704f}, 55.0f, 0, 0},
     {0, {624.401f, -77.293f, 260.61f}, {762.896f, 29.964f, 472.764f}, 55.0f, 2048, 0},
     3,
     0},
    {200,
     0.006f,
     {0, {-1.397f, 1.087f, -2.976f}, {-0.228f, 0.512f, 0.003f}, 30.0f, 0, 0},
     {0, {0.231f, 0.664f, -3.252f}, {-0.468f, 0.512f, -0.026f}, 30.0f, 0, 0},
     2,
     0},
    {200,
     0.004f,
     {0, {-0.576f, 0.716f, -1.343f}, {-0.513f, 0.723f, 1.099f}, 23.0f, 0, 0},
     {0, {-0.576f, 0.716f, -1.343f}, {-0.513f, 0.723f, 1.099f}, 23.0f, 0, 0},
     0,
     0},
    {-1,
     0.004f,
     {0, {-0.576f, 0.716f, -1.343f}, {-0.513f, 0.723f, 1.099f}, 23.0f, 0, 0},
     {0, {-0.576f, 0.716f, -1.343f}, {-0.513f, 0.723f, 1.099f}, 23.0f, 0, 0},
     0,
     0},
};

/* .data 0x63D20: the camera path of the closing. */
static const InterviewCamKey s_cam_keys_outro[3] = {
    {229,
     0.01f,
     {0, {-0.857f, 0.472f, -2.135f}, {-0.393f, 0.174f, -0.042f}, 55.0f, 0, 0},
     {0, {1.342f, 1.64f, -2.452f}, {-0.362f, 0.41f, 0.119f}, 42.0f, 0, 0},
     3,
     0},
    {450,
     0.01f,
     {0, {2.805f, 3.238f, -21.065f}, {-0.0f, 0.85f, 0.0f}, 30.0f, 0, 0},
     {0, {14.142f, 18.374f, -10.738f}, {-55.24f, 184.385f, 69.066f}, 51.0f, 2048, 0},
     3,
     0},
    {-1,
     0.01f,
     {0, {-1.7f, 4.784f, -2.827f}, {-3.028f, 7.018f, -1.925f}, 39.0f, 0, 0},
     {0, {-1.7f, 4.784f, -2.827f}, {-3.028f, 7.018f, -1.925f}, 39.0f, 0, 0},
     3,
     0},
};

/* .data 0x5FB90..0x61E54: the reporter's introductions per language (by class: Expert, Master, Novice and
 * Standard, the same when the reporter is scared of the champion, Expert and Master when scared). */
/* .data 0x5FB90 */
static InterviewTalk s_intro_expert[INTERVIEW_LANG_NUM] = {
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FA14)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FA9C)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAB8)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAD4)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAF0)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FB0C)),
};

/* .data 0x60454 */
static InterviewTalk s_intro_master[INTERVIEW_LANG_NUM] = {
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x602E0)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FA9C)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAB8)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAD4)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAF0)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x603A4)),
};

/* .data 0x60D18 */
static InterviewTalk s_intro_standard[INTERVIEW_LANG_NUM] = {
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x60BA4)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FA9C)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAB8)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAD4)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAF0)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x60C54)),
};

/* .data 0x615DC */
static InterviewTalk s_intro_standard_fear[INTERVIEW_LANG_NUM] = {
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x61468)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FA9C)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAB8)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAD4)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAF0)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x61518)),
};

/* .data 0x61E54 */
static InterviewTalk s_intro_fear[INTERVIEW_LANG_NUM] = {
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x61D2C)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FA9C)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAB8)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAD4)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x5FAF0)),
    INTERVIEW_INTRO_TALK(INTERVIEW_TEXT(0x61DC0)),
};

/* .data 0x630C0: the motion of each racer's pilot model in the studio (interview_rob_create; only the
 * champion, racer 0, is created). */
static const char* const s_rob_motions[4] = {"INT_WAIT", "WIN_2ND", "WIN_3RD", "WIN_4TH"};

/* .data 0x63E30: the submodes of the module (index: g_game_submode - SMD_INT_MENU). */
static const InterviewScene s_scenes[SMD_INT_INTERVIEW - SMD_INT_MENU + 1] = {
    {"menu", interview_menu_init, interview_menu_update, interview_menu_exit},
    {"interview", interview_scene_init, interview_scene_update, interview_scene_exit},
};

/* .data 0x63E50 */
static const char s_file_name[] = "interview.c";

/* .data 0x64378: a random seed the board of answer 10 steps every frame (its numbers are not used). */
static u32 s_board_seed = 0xC7382A7Eu;

/* ---------------------------------------------------------------------------------------------- */
/* .bss (zero-initialised)                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* .bss 0x0: stops the camera paths (interview_camera_update); only ever cleared (interview_menu_init). */
static u8 s_camera_paused;
/* .bss 0x1: the champion goes back to "INT_WAIT" once its cue motion has ended (interview_champion_play). */
static u8 s_champion_wait_pending;
/* .bss 0x2 / 0x3: the reporter goes on with "INT_MIKE*" / "INT_WAIT*" once its motion has ended. */
static u8 s_reporter_mike_pending;
static u8 s_reporter_wait_pending;
/* .bss 0x4: the camera follows the default path (the champion has no path of its own for the talk). */
static u8 s_cam_default_path;
/* .bss 0x8: the emblem view of a custom champion machine (interview_machine_load). */
static SelCustomView* s_emblem_view;
/* .bss 0xC: the light registry's buffer (light_init; "LightMain" task). */
static void* s_light_work;
/* .bss 0x10: g_car_race_info (the champion is entries[0]). */
static CarRaceInfo* s_race_info;
/* .bss 0x14 / 0x18: the two event lists of the module. */
static EventList* s_tasks;
static EventList* s_tasks2;
/* .bss 0x1C: frames since the interview started (up to 18000). */
static s32 s_frame;
/* .bss 0x20: frames since the closing started (-1 / counting from state 7 on, up to 18000). */
static s32 s_outro_frame;
/* .bss 0x24: frames until interview_leave once the closing fade started (INTERVIEW_FLAG_LEAVING). */
static s32 s_leave_timer;
/* .bss 0x28: A/START may end the interview (interview_scene_update). */
static u8 s_skip_enabled;
/* .bss 0x2C: scale of the champion's machine model (1; set by interview_champion_on_machine_update). */
static f32 s_machine_scale;
/* .bss 0x30: interview_finish waits for the unlock notice / the autosave. */
static u8 s_finish_pending;
/* .bss 0x34: the ids rob_lip_load_archive returned for the pilot models (-1: none). */
static s32 s_rob_ids[INTERVIEW_ROB_NUM];
/* .bss 0x54: the language of the texts (INTERVIEW_LANG_*). */
static s32 s_language;
/* .bss 0x58: INTERVIEW_FLAG_* */
static u32 s_flags;
/* .bss 0x5C: the step of the interview: 0..2 the TV opening, 3 the reporter's introduction, 4 the
 * question menu fading in, 5 the question menu, 6..8 an answer, 9.. the closing (12, 13, 16 are reached
 * at s_state_frames[] of s_outro_frame). */
static u16 s_state;
/* .bss 0x60: the talk player and its camera. */
static InterviewTalkPlayer s_talk_player;
/* .bss 0xD4 / 0xD6: output volumes of the music and of the voice stream. */
static s16 s_bgm_volume;
static s16 s_voice_volume;
/* .bss 0xD8: the pilot models of the scene (INTERVIEW_ROB_NUM, see interview.h). */
static SelCar* s_robs[INTERVIEW_ROB_NUM];
/* .bss 0xF8: the class of the Grand Prix that was won (0 Novice .. 3 Master). */
static u8 s_class;
/* .bss 0xF9 / 0xFA: the Diamond cup / Master class notices were pending (progress_has_*_notice);
 * .bss 0xFB: one of them was. */
static u8 s_diamond_cup_notice;
static u8 s_master_class_notice;
static u8 s_unlock_notice;
/* .bss 0xFC / 0xFE: the debug menu's row (0..4) and colour variant (0..3). */
static s16 s_menu_row;
static s16 s_menu_color;
/* .bss 0x100: the cup of the Grand Prix that was won (0 Ruby .. 4 AX). */
static u8 s_cup;
/* .bss 0x104: the number of questions offered; .bss 0x108: the question under the cursor. */
static s32 s_question_count;
static s16 s_question_cursor;
/* .bss 0x10C: opacity of the question menu (0..1). */
static f32 s_question_alpha;
/* .bss 0x110 / 0x114: opacity of the Diamond cup / Master class unlock notice (interview_overlay_draw). */
static f32 s_diamond_notice_alpha;
static f32 s_master_notice_alpha;
/* .bss 0x118: the colour of each question line. */
static GXColor s_question_colors[INTERVIEW_QUESTION_MAX];
/* .bss 0x128: the question menu takes input. */
static u8 s_question_active;
/* .bss 0x12C: the camera debug menu. */
static InterviewDebug s_debug;
/* .bss 0x14C / 0x150: the event lists interview_setup was given. */
static EventList* s_list_a;
static EventList* s_list_b;
/* .bss 0x154: the light direction before and (.bss 0x160) after the rotation by .bss 0x16C / 0x16E. */
static Vec s_light_dir_base;
static Vec s_light_dir;
static s16 s_light_rot_x;
static s16 s_light_rot_y;
/* .bss 0x170: the F-ZERO TV logo. */
static InterviewTvLogo s_tv_logo;
/* .bss 0x198: the champion's prop (pilots 8 and 35 with INTERVIEW_FLAG_PROP). */
static SelCar* s_prop;
/* .bss 0x19C: the points of the prop effect. */
static InterviewDrop s_drops[INTERVIEW_DROP_NUM];
/* .bss 0x304: only cleared (interview_machine_load), never read. */
static s16 s_unk_304;
/* .bss 0x308 / 0x30C: the champion's machine model and (custom machines of parts) its part models. */
static SelMachineModel* s_machine_model;
static SelMachineDisp* s_machine_disp;
/* .bss 0x310: the headlines of the reporter's ticker (s_headlines_a / _b / _c), new for every talk. */
static u8 s_topics[3];
/* .bss 0x314: the light of the pilot models ("mot_light_calc"). */
static GXLightObj s_light_obj;
/* .bss 0x354: the growing scale of the closing's emblem (interview_outro_sprite_draw). */
static f32 s_outro_scale;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* The colour variant of a colour bit (CarRaceInfoEntry.color_bit = 1 << variant). */
static inline s32 interview_color_index(u8 color_bit) { return (31 - ppc_cntlzw(color_bit)) & 3; }

/* Question `i` of the question table row of `pilot`, `cup` and `cls` (-1: no question). */
static inline s16 interview_question(s32 pilot, s16 cup, s16 cls, s32 i) {
    switch (pilot) {
        case INTERVIEW_PILOT_PICO:
            return s_questions_pico[cup][cls][i];
        case INTERVIEW_PILOT_BABA:
            return s_questions_baba[cup][cls][i];
        case INTERVIEW_PILOT_BLACK_SHADOW:
            return s_questions_black_shadow[cup][cls][i];
        case INTERVIEW_PILOT_DIGIBOY:
            return s_questions_digiboy[cup][cls][i];
        default:
            return s_questions[cup][cls][i];
    }
}

/* The number of a pilot's ending movie and caption pictures (INTERVIEW_MOVIE_PILOT_FIRST is 00, the
 * pilots before it count from 01). */
static inline s32 interview_movie_number(u8 machine) {
    if (machine == INTERVIEW_MOVIE_PILOT_FIRST) {
        return 0;
    }
    if (machine < INTERVIEW_MOVIE_PILOT_FIRST) {
        return machine + 1;
    }
    return machine;
}

/* The game's random numbers (g_rand_seed, stepped inline by the original). */
static inline s32 interview_rand(u32* seed) {
    *seed = *seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((*seed >> 16) & 0x7FFF);
}

/* `x` limited to lo..hi (the original's inlined clamps). */
static inline f32 interview_clamp(f32 x, f32 lo, f32 hi) { return x < lo ? lo : (x > hi ? hi : x); }

/* The camera of the menu modules (main_rel 0xD960). */
static inline CameraState* interview_camera(void) { return camera_get_state(); }

/* Event tasks of main.rel that take no argument.
 * port: the original registers these functions directly as event tasks; their prototypes take no
 * parameter (EventFunc takes one), so they are called through these wrappers. */
static void interview_stage_calc_task(void* arg) {
    (void)arg;
    stage_update();
}

/* "BackGroundCalc" event task (added by interview_effects_init, event list A): updates the background (bg_update). */
static void interview_background_calc_task(void* arg) {
    (void)arg;
    bg_update();
}

/* "FogMain" event task (added by interview_effects_init, event list B): sets the model fog from the fog of the
 * current camera view (screen_fog_set). */
static void interview_fog_main_task(void* arg) {
    (void)arg;
    screen_fog_set();
}

/* "FogOff" event task (added by interview_effects_init, event list B): turns the model fog off (screen_fog_off). */
static void interview_fog_off_task(void* arg) {
    (void)arg;
    screen_fog_off();
}

/* "StageDisp" event task (added by interview_effects_init, event list B): draws the mesh objects of the stage
 * (stage_draw_mesh_objects). */
static void interview_stage_disp_task(void* arg) {
    (void)arg;
    stage_draw_mesh_objects();
}

/* "BackGroundDisp" event task (added by interview_effects_init, event list B): draws the background (bg_draw). */
static void interview_background_disp_task(void* arg) {
    (void)arg;
    bg_draw();
}

/* ---------------------------------------------------------------------------------------------- */
/* Module                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the event lists, bitmaps and state; started from the title screen the champion is
 * pilot 6 in its first colour. The driver hooks and the look-at camera. The module's statics start fresh on every
 * load, natively too (dol/modules.h: modules_fresh_data). */
/* @orig interview 0x00000000 */
void interview_prolog(void) {
    Vec eye = {0.0f, 0.0f, 0.0f};
    Vec at = {0.0f, 0.0f, -10.0f};

    s_race_info = &g_car_race_info;
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(INTERVIEW_TASK_NUM), s_file_name, 576);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(INTERVIEW_TASK_NUM), s_file_name, 577);
    event_init(s_tasks, INTERVIEW_TASK_NUM);
    event_init(s_tasks2, INTERVIEW_TASK_NUM);
    bitmap_load_ctgr(BITMAP_CTGR_INT);
    bitmap_load_ctgr(BITMAP_CTGR_SELGF);
    s_frame = 0;
    s_outro_frame = -1;
    s_leave_timer = INTERVIEW_FADE_FRAMES;
    s_skip_enabled = 1;
    s_machine_scale = 1.0f;
    s_finish_pending = 0;
    mem_set_fast(s_rob_ids, 0xFF, sizeof(s_rob_ids));
    g_game_next_submode = SMD_INT_MENU;
    s_language = g_language;
    if (g_game_prev_mode == MD_TITLE) {
        memset(s_race_info, 0, sizeof(*s_race_info));
        s_race_info->entries[0].pilot = 6;
        s_race_info->entries[0].machine = 6;
        s_race_info->entries[0].color_bit = 1;
    }
    fade_start(1, INTERVIEW_FADE_FRAMES, s_tasks2);
    g_driver_module_frame = interview_frame;
    g_driver_module_tasks = interview_run_tasks;
    g_driver_scene_start = interview_scene_start;
    camera_state_set(&eye, &at, 0, 30.0f);
}

/* Module end. */
/* @orig interview 0x000001DC */
void interview_epilog(void) {
    screen2d_set_fade_alpha(0.0f);
    bitmap_unload_ctgr(BITMAP_CTGR_INT);
    bitmap_unload_ctgr(BITMAP_CTGR_SELGF);
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
}

/* Driver hook, every frame: once the closing fade has run for s_leave_timer frames, leaves. */
/* @orig interview 0x0000023C */
void interview_frame(void) {
    if (s_flags & INTERVIEW_FLAG_LEAVING) {
        if (s_leave_timer != 0) {
            s_leave_timer--;
        }
        if (s_leave_timer == 0) {
            s_leave_timer = INTERVIEW_FADE_FRAMES;
            s_flags &= ~INTERVIEW_FLAG_LEAVING;
            interview_leave();
        }
    }
}

/* Driver hook: runs the first task list, sets the camera of the frame up (view matrix, 2D projection
 * of the sprites, perspective) and runs the second list. */
/* @orig interview 0x000002B4 */
void interview_run_tasks(void) {
    CameraState* cam;
    S16Vec rot;
    f32 fovy;

    event_set_list(s_tasks);
    event_run();
    debug_set_event_flag();
    mathutil_mtx_copy(mathutil_scratch()->mtxb, *(Mtx*)g_lc_work);
    camera_state_update_pad();
    cam = interview_camera();
    camera_state_load_view(cam);
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_to_euler(&rot);
    fovy = cam->fovy;
    view_frustum_set(&cam->eye, &rot, fovy, prog_get_aspect(), 0.0f, 0.0f);
    prog_set_perspective(fovy, prog_get_aspect(), 0.1f, 90000.0f);
    event_set_list(s_tasks2);
    event_run();
}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig interview 0x00000394 */
void interview_scene_start(void) {
    const InterviewScene* scene = &s_scenes[g_game_submode - SMD_INT_MENU];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* After a Master class win: the movie mode plays the champion's ending movie with its captions. */
/* @orig interview 0x000003F0 */
void interview_start_ending_movie(void) {
    CarRaceInfo* info = s_race_info;

    strcpy(g_movie_script[0], "STRL");
    strcpy(g_movie_script[1], "WAIT_0200");
    sprintf(g_movie_script[2], "BMP%02d_0300", interview_movie_number(info->entries[0].machine));
    strcpy(g_movie_script[3], "BGMINM0120_0240");
    sprintf(g_movie_script[4], "movie/ending/%s", g_pilot_codes[interview_movie_number(info->entries[0].machine)]);
    strcpy(g_movie_script[5], "WAIT_0200");
    strcpy(g_movie_script[6], "CAP01_0900");
    strcpy(g_movie_script[7], "WAIT_0200");
    strcpy(g_movie_script[8], "CAP02_0900");
    strcpy(g_movie_script[9], "WAIT_0200");
    strcpy(g_movie_script[10], "CAP03_0900");
    strcpy(g_movie_script[11], "WAIT_0200");
    strcpy(g_movie_script[12], "CAP04_0900");
    strcpy(g_movie_script[13], "WAIT_0200");
    strcpy(g_movie_script[14], "CAP05_0900");
    strcpy(g_movie_script[15], "WAIT_0200");
    strcpy(g_movie_script[16], "CAP06_0900");
    strcpy(g_movie_script[17], "STRLWAIT");
    strcpy(g_movie_script[18], "BGMOU_0200_0500");
    strcpy(g_movie_script[19], "WAIT_0600");
    strcpy(g_movie_script[20], "end");
    g_main_state.movie_language = (u8)g_language;
    g_main_state.movie_ruby = 1;
    g_main_state.movie_background = 0;
    g_main_state.movie_mode = 0;
    g_main_state.movie_width = 640;
    g_main_state.movie_height = 336;
    g_main_state.movie_x = 0;
    g_main_state.movie_y = 0;
    g_main_state.movie_scale_x = 1.0f;
    g_main_state.movie_scale_y = 1.0f;
    g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_A | MAIN_MOVIE_SKIP_B | MAIN_MOVIE_SKIP_START;
    g_main_state.movie_overlay = 0;
    g_main_state.movie_pad = -1;
    g_main_state.movie_volume = -1;
    g_main_state.movie_skip_button = 0;
    g_main_state.movie_width = 320;
    g_main_state.movie_height = 240;
    g_main_state.movie_x = 136;
    g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_START;
    g_main_state.movie_background = 0;
    g_main_state.movie_mode = 1;
    g_game_next_mode = MD_MOVIE;
}

/* At the end of the closing fade: the debug menu after a movie goes to the title; during the opening
 * the interview skips to the question menu, during an answer or the closing to the end of the closing
 * (camera, volumes, fade in); else the scene ends: back to the debug menu, the ending movie after a
 * Master class win, or the next mode (once no unlock notice is shown). */
/* @orig interview 0x000006C8 */
void interview_leave(void) {
    InterviewCamPose pose;
    CameraState* cam;
    InterviewCamera* camera;
    SelCar* reporter;

    /* Back from the pilot's ending movie: go to the title screen. */
    if (s_flags & INTERVIEW_FLAG_AFTER_MOVIE) {
        g_game_next_mode = MD_TITLE;
        return;
    }
    /* During the opening (states 0..3), an answer or the closing (states 6..11): skip ahead (to the question menu,
     * or to state 12 of the closing), set the camera to that key's pose and fade back in. */
    if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && (s_state < 4 || (s_state > 5 && s_state < 12))) {
        if (s_state < 4) {
            pose = s_cam_keys_intro[2].from;
            camera = &s_talk_player.camera;
            camera->key = 2;
            s_state = 4;
            s_frame = s_state_frames[4];
            s_bgm_volume = -95;
            s_voice_volume = -20;
            rob_voice_end(s_robs[0]);
            rob_voice_end(s_robs[1]);
        } else {
            pose = s_cam_keys_outro[1].to;
            camera = &s_talk_player.camera;
            camera->roll = pose.roll;
            s_state = 12;
            s_outro_frame = s_state_frames[12];
            camera->key = 1;
            camera->frames = 0;
            camera->eye = pose.eye;
            camera->at = pose.at;
            camera->fovy = pose.fovy;
            camera->roll = pose.roll;
            s_bgm_volume = INTERVIEW_VOLUME_OFF;
            s_voice_volume = INTERVIEW_VOLUME_OFF;
            interview_talk_stop(&s_talk_player);
            rob_voice_end(s_robs[0]);
            rob_voice_end(s_robs[1]);
        }
        /* Copy the pose to the camera; after skipping the opening it is lined up on the reporter's x and z. */
        cam = interview_camera();
        cam->eye = pose.eye;
        cam->at = pose.at;
        cam->roll = pose.roll;
        cam->fovy = pose.fovy;
        if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_state < 5 && camera->key >= 2) {
            reporter = s_robs[1];
            cam->eye.x = reporter->pos.x;
            cam->eye.z = reporter->pos.z - 1.0f;
            cam->at.x = reporter->pos.x;
        }
        g_sound_bgm_flags &= ~0x2Cu;
        ADXT_SetOutVol(g_sound_streams->adxt[0], s_bgm_volume);
        ADXT_SetOutVol(g_sound_streams->adxt[1], s_voice_volume);
        fade_start(1, INTERVIEW_FADE_FRAMES, s_tasks2);
        return;
    }
    /* Otherwise the scene ends: back to the debug menu, the ending movie after a Master class win, or the next mode
     * once no unlock notice is shown. */
    if (s_flags & INTERVIEW_FLAG_DEBUG_MENU) {
        g_game_next_submode = SMD_INT_MENU;
    } else if (s_class == INTERVIEW_CLASS_MASTER) {
        interview_start_ending_movie();
    } else if (g_game_unlock_notice.active == 0) {
        g_game_next_mode = s_race_info->next_mode;
    }
}

/* Asks for the end of the interview (or of the opening, an answer, the closing): starts the closing
 * fade (INTERVIEW_FLAG_LEAVING, interview_frame then calls interview_leave), unless something still runs:
 * a fade, the Diamond cup / Master class notice part of the closing, the first second, the unlock notice
 * or the autosave (then it waits, s_finish_pending). */
/* @orig interview 0x000009F8 */
void interview_finish(void) {
    /* Back from the ending movie: wait while the autosave or a memory card operation runs, else start the closing
     * fade. */
    if (s_flags & INTERVIEW_FLAG_AFTER_MOVIE) {
        if (memcard_autosave_update() != 0) {
            s_leave_timer = INTERVIEW_FADE_FRAMES;
        } else if (memcard_get_busy()) {
            s_leave_timer = INTERVIEW_FADE_FRAMES;
        } else {
            s_flags |= INTERVIEW_FLAG_LEAVING;
            fade_start(0, INTERVIEW_FADE_FRAMES, s_tasks2);
        }
        return;
    }
    /* Nothing is done while the question menu is up (states 4..5). */
    if (s_state >= 4 && s_state <= 5) {
        return;
    }
    if (fade_is_active() != 0) {
        return;
    }
    if ((s_diamond_cup_notice != 0 || s_master_class_notice != 0) && s_unlock_notice != 0 && s_state >= 11) {
        return;
    }
    if (s_flags & INTERVIEW_FLAG_LEAVING) {
        return;
    }
    if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_frame < 60) {
        return;
    }
    /* Opening or introduction (states 0..3): stop the voice stream and start the closing fade. */
    if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_state < 4) {
        s_flags |= INTERVIEW_FLAG_LEAVING;
        ADXT_Stop(g_sound_streams->adxt[1]);
        fade_start(0, INTERVIEW_FADE_FRAMES, s_tasks2);
    } else if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_state < 12) {
        /* An answer or the closing up to state 11: start a sound fade, stop the voice stream and start the closing
         * fade. */
        s_flags |= INTERVIEW_FLAG_LEAVING;
        g_sound_bgm_flags |= 0xA4u;
        sound_fade_start(4, 1);
        ADXT_Stop(g_sound_streams->adxt[1]);
        fade_start(0, INTERVIEW_FADE_FRAMES, s_tasks2);
    } else if (s_class == INTERVIEW_CLASS_MASTER || (s_flags & INTERVIEW_FLAG_DEBUG_MENU)) {
        /* After a Master class win or from the debug menu: start a sound fade and the closing fade. */
        s_flags |= INTERVIEW_FLAG_LEAVING;
        g_sound_bgm_flags |= 0xACu;
        sound_fade_start(0xC, 29);
        fade_start(0, INTERVIEW_FADE_FRAMES, s_tasks2);
    } else {
        /* Otherwise: start the unlock notices once, then start the closing fade only when no notice is shown and no
         * autosave or memory card operation runs. */
        if (s_finish_pending == 0) {
            game_notice_start(s_tasks, s_tasks2);
        }
        s_finish_pending = 1;
        if (g_game_unlock_notice.active == 0) {
            if (memcard_autosave_update() != 0) {
                s_leave_timer = INTERVIEW_FADE_FRAMES;
            } else if (memcard_get_busy()) {
                s_leave_timer = INTERVIEW_FADE_FRAMES;
            } else {
                s_flags |= INTERVIEW_FLAG_LEAVING;
                g_sound_bgm_flags |= 0x2Cu;
                sound_fade_start(0xC, 29);
                fade_start(0, INTERVIEW_FADE_FRAMES, s_tasks2);
                s_finish_pending = 0;
            }
        }
    }
}

/* SMD_INT_MENU: started from the title screen it is the debug menu; back from the ending movie the
 * module only waits for the autosave; after a Grand Prix it goes straight to SMD_INT_INTERVIEW with
 * the cup and class that were won and the pending unlock notices. */
/* @orig interview 0x00000C9C */
void interview_menu_init(void) {
    GameSettings settings;

    s_flags = 0;
    s_flags |= INTERVIEW_FLAG_40000000;
    s_menu_row = 0;
    s_menu_color = 0;
    s_cup = 0;
    s_class = 0;
    s_camera_paused = 0;
    s_diamond_cup_notice = 0;
    s_master_class_notice = 0;
    s_unlock_notice = 0;
    if (g_game_prev_mode == MD_TITLE) {
        s_flags |= INTERVIEW_FLAG_DEBUG_MENU;
    } else if (g_game_prev_mode == MD_MOVIE) {
        s_flags |= INTERVIEW_FLAG_AFTER_MOVIE;
        game_notice_start(s_tasks, s_tasks2);
        fade_start(1, INTERVIEW_FADE_FRAMES, s_tasks2);
    } else {
        s_flags |= INTERVIEW_FLAG_INTERVIEW;
        g_game_next_submode = SMD_INT_INTERVIEW;
        game_get_settings(&settings);
        s_cup = settings.cup - 1; /* the cup (1 Ruby .. 5 AX) */
        s_class = game_get_class();
        if (progress_has_diamond_cup_notice()) {
            s_diamond_cup_notice = 1;
            s_unlock_notice = 1;
            progress_clear_diamond_cup_notice();
        }
        if (progress_has_master_class_notice()) {
            s_master_class_notice = 1;
            s_unlock_notice = 1;
            progress_clear_master_class_notice();
        }
    }
}

/* SMD_INT_MENU every frame. Back from the ending movie: A shortens the unlock notice, then the module
 * ends. The debug menu: up/down choose the row, left/right change the champion (pilot and machine), its
 * colour, the cup, the class and the language; A starts the interview (rows 2..4) or the camera debug
 * view (rows 0..1), START goes back to the title. */
/* @orig interview 0x00000DB4 */
void interview_menu_update(void) {
    PadButtons* pad;
    CarRaceInfo* info;
    const char* short_name;
    char name[0x24];
    s16 vert;
    s16 horz;
    s16 row;
    s32 pilot;

    /* Back from the ending movie: finish once the unlock notice is gone, or shorten it with A. */
    if (s_flags & INTERVIEW_FLAG_AFTER_MOVIE) {
        if (g_game_unlock_notice.active == 0) {
            interview_finish();
        } else if ((g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_A) && g_game_unlock_notice.timer >= 15 &&
                   g_game_unlock_notice.timer <= 120) {
            g_game_unlock_notice.timer = 120;
        }
        return;
    }
    /* The rest is the debug menu (started from the title screen); otherwise nothing to do here. */
    if (!(s_flags & INTERVIEW_FLAG_DEBUG_MENU)) {
        return;
    }

    /* Print the two control lines at the top. */
    print_locate(10, 10);
    print_puts("Push A    :Interview\n");
    print_puts("Push MENU :Title\n\n");
    info = s_race_info;
    pad = &g_pad_buttons[g_game_player_pads[0]];
    /* Up/down on player 1's pad move the selected row (five rows, wrapping). */
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        vert = -1;
    } else if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        vert = 1;
    } else {
        vert = 0;
    }
    s_menu_row = (s_menu_row + (vert + 5)) % 5;
    pad = &g_pad_buttons[g_game_player_pads[0]];
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        horz = -1;
    } else if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        horz = 1;
    } else {
        horz = 0;
    }
    if (horz != 0) {
        /* Left/right change the value of the selected row. */
        if (s_menu_row == 0) {
            /* Row 0: cycle the winner pilot and keep the machine matched to it. */
            info->entries[0].pilot =
                (u8)((info->entries[0].pilot + (horz + INTERVIEW_PILOT_NUM)) % INTERVIEW_PILOT_NUM);
            info->entries[0].machine = info->entries[0].pilot;
        } else {
            /* Rows 1..4: cycle colour, cup, class or language. */
            switch (s_menu_row) {
                case 1:
                    /* Row 1: cycle the winner's colour (0..3) and set the matching colour bit (1, 2, 4, 8) of race
                     * entry 0. */
                    s_menu_color = (s_menu_color + (horz + 4)) % 4;
                    switch (s_menu_color) {
                        case 0:
                            info->entries[0].color_bit = 1;
                            break;
                        case 1:
                            info->entries[0].color_bit = 2;
                            break;
                        case 2:
                            info->entries[0].color_bit = 4;
                            break;
                        default:
                            info->entries[0].color_bit = 8;
                            break;
                    }
                    break;
                case 2:
                    /* Row 2: cycle the won cup. */
                    s_cup = (u8)((s_cup + (horz + INTERVIEW_CUP_NUM)) % INTERVIEW_CUP_NUM);
                    break;
                case 3:
                    /* Row 3: cycle the class; it also sets the colour bit of race entry 1 (not the winner's entry
                     * 0). */
                    s_class = (u8)((s_class + (horz + INTERVIEW_CLASS_NUM)) % INTERVIEW_CLASS_NUM);
                    switch (s_class) {
                        case 0:
                            info->entries[1].color_bit = 1;
                            break;
                        case 1:
                            info->entries[1].color_bit = 2;
                            break;
                        case 2:
                            info->entries[1].color_bit = 4;
                            break;
                        default:
                            info->entries[1].color_bit = 8;
                            break;
                    }
                    break;
                case 4:
                    /* Row 4: cycle the language of the texts. */
                    s_language = (s_language + (horz + INTERVIEW_LANG_NUM)) % INTERVIEW_LANG_NUM;
                    break;
            }
        }
    }

    /* Print the winner's line: pilot number, short name and machine name. */
    info = s_race_info;
    print_set_color(s_menu_row == 0 ? 0x33 : 0xFF);
    pilot = info->entries[0].pilot;
    print_printf("WINNER TYPE:%2d", (s16)pilot);
    short_name = g_pilot_short_names[sel_machine_get_model((s16)pilot)];
    car_get_display_name(sel_find_machine_by_model((s16)pilot), 0, name);
    print_printf("  %s(%s) \n", short_name, name);
    /* Print the remaining menu rows, highlighting the selected one. */
    for (row = 1; row < 5; row++) {
        print_set_color(row == s_menu_row ? 0x33 : 0xFF);
        pilot = info->entries[0].pilot;
        switch (row) {
            case 1:
                print_printf("WINNER  COL:%2d \n", s_menu_color);
                break;
            case 2:
                print_printf("CUP:%s \n", s_cup_names[s_language][s_cup + 1]);
                break;
            case 3:
                print_printf("DFC:%s \n", s_class_names[s_language][s_class]);
                print_set_color(0xFF);
                print_printf("Q: %02d %02d %02d %02d\n", interview_question(pilot, s_cup, s_class, 0),
                             interview_question(pilot, s_cup, s_class, 1), interview_question(pilot, s_cup, s_class, 2),
                             interview_question(pilot, s_cup, s_class, 3));
                break;
            case 4:
                print_printf("LANG:%s \n", s_language_names[s_language]);
                break;
        }
    }
    /* The prop is shown (INTERVIEW_FLAG_PROP) for Daigoroh in the Expert class or EAD in the Master class. */
    print_set_color(0xFF);
    pilot = info->entries[0].pilot;
    if ((pilot == INTERVIEW_PILOT_DAIGOROH && s_class == 2) || (pilot == INTERVIEW_PILOT_EAD && s_class == 3)) {
        s_flags |= INTERVIEW_FLAG_PROP;
    } else {
        s_flags &= ~INTERVIEW_FLAG_PROP;
    }
    /* START returns to the title screen (not while a memory card operation runs). */
    if ((g_pad_buttons_all.pressed & PAD_BUTTON_START) && !memcard_get_busy()) {
        g_game_next_mode = MD_TITLE;
    }
    /* A starts the interview (rows 2..4) or the camera debug view (rows 0..1), unless a memory card operation runs. */
    if ((g_pad_buttons_all.pressed & PAD_BUTTON_A) && !memcard_get_busy()) {
        s_flags &= ~(INTERVIEW_FLAG_00000004 | INTERVIEW_FLAG_00000008);
        switch (s_menu_row) {
            case 2:
            case 3:
            case 4:
                s_flags |= INTERVIEW_FLAG_INTERVIEW;
                s_skip_enabled = 1;
                break;
            default:
                s_skip_enabled = 1;
                s_flags |= INTERVIEW_FLAG_CAMERA_DEBUG | INTERVIEW_FLAG_PROP;
                s_flags &= ~INTERVIEW_FLAG_INTERVIEW;
                break;
        }
        g_game_next_submode = SMD_INT_INTERVIEW;
    }
}

/* Exit function of SMD_INT_MENU (the "menu" scene of s_scenes); it does nothing. */
/* @orig interview 0x00001794 */
void interview_menu_exit(void) {}

/* SMD_INT_INTERVIEW every frame (with INTERVIEW_FLAG_INTERVIEW): the talk player, the question menu
 * (states 4..5), and the steps of the interview at the frames of s_state_frames: the opening (the music
 * fades), the reporter's introduction (its text by class and how scared the reporter is of the
 * champion), the closing (music, voice and sound effects), the end; the state flags and frame counters. */
/* @orig interview 0x00001798 */
void interview_update(void) {
    s32 frame;

    /* If the closing fade is running, the interview is leaving; do nothing. */
    if (s_flags & INTERVIEW_FLAG_LEAVING) {
        return;
    }
    /* Move the interview camera along its keys. */
    interview_camera_update(&s_talk_player);
    /* Question menu (states 4..5): update and draw it and stop the voice stream; otherwise it takes no input. */
    if (s_state >= 4 && s_state <= 5) {
        tv_caption_clear();
        interview_question_update();
        interview_question_draw();
        tv_caption_set_pos(60, 385);
        if (s_language == INTERVIEW_LANG_JAPANESE) {
            tv_caption_set_line_gap(0.5f);
        } else {
            tv_caption_set_line_gap(0.2f);
        }
        ADXT_Stop(g_sound_streams->adxt[1]);
    } else {
        s_question_active = 0;
    }

    /* Advance the state at the scheduled frames. */
    frame = s_frame;
    if (frame == s_state_frames[4]) {
        s_state = 4;
    }
    if (s_outro_frame == s_state_frames[12]) {
        s_state = 12;
    }
    if (frame == s_state_frames[1]) {
        s_state = 1;
    }
    if (frame == s_state_frames[2]) {
        s_state = 2;
    }
    /* In states 2..6 lower the music volume one step per frame, down to -95. */
    if (s_state >= 2 && s_state <= 6) {
        s_bgm_volume--;
        if (s_bgm_volume < -95) {
            s_bgm_volume = -95;
        }
        ADXT_SetOutVol(g_sound_streams->adxt[0], s_bgm_volume);
    }

    /* At the introduction frame, play the reporter's introduction. */
    if (s_frame == s_state_frames[3]) {
        /* the reporter's introduction */
        /* Novice or Standard class: the reporter's scared or normal introduction, by the champion's kind. */
        if (s_class < 2) {
            switch (s_pilot_kinds[s_robs[0]->model]) {
                case INTERVIEW_KIND_FEAR_MIN:
                case INTERVIEW_KIND_FEAR_MAX:
                    rob_voice_play(s_robs[1], "int_04_fear");
                    tv_caption_start(&s_intro_standard_fear[s_language]);
                    break;
                default:
                    rob_voice_play(s_robs[1], "int_04");
                    tv_caption_start(&s_intro_standard[s_language]);
                    break;
            }
        } else if (s_class == 2) {
            /* Expert class: scared or normal introduction. */
            switch (s_pilot_kinds[s_robs[0]->model]) {
                case INTERVIEW_KIND_FEAR_MIN:
                case INTERVIEW_KIND_FEAR_MAX:
                    rob_voice_play(s_robs[1], "int_05_fear");
                    tv_caption_start(&s_intro_fear[s_language]);
                    break;
                default:
                    rob_voice_play(s_robs[1], "int_02");
                    tv_caption_start(&s_intro_expert[s_language]);
                    break;
            }
        } else {
            /* Master class: scared or normal introduction. */
            switch (s_pilot_kinds[s_robs[0]->model]) {
                case INTERVIEW_KIND_FEAR_MIN:
                case INTERVIEW_KIND_FEAR_MAX:
                    rob_voice_play(s_robs[1], "int_05_fear");
                    tv_caption_start(&s_intro_fear[s_language]);
                    break;
                default:
                    rob_voice_play(s_robs[1], "int_03");
                    tv_caption_start(&s_intro_master[s_language]);
                    break;
            }
        }
        s_state = 3;
        /* Caption position, speed and line gap: one set for Japanese, one for the other languages. */
        if (s_language == INTERVIEW_LANG_JAPANESE) {
            tv_caption_set_pos(40, 360);
            tv_caption_set_speed(2);
            tv_caption_set_line_gap(0.5f);
        } else {
            tv_caption_set_pos(25, 350);
            tv_caption_set_speed(1);
            tv_caption_set_line_gap(0.2f);
        }
    }
    /* During the introduction (state 3) update the caption. */
    if (s_state >= 3 && s_state < 4) {
        font_print_reset();
        font_print_add_flags(0x80000000u);
        font_print_set_space_scale(0.5f);
        tv_caption_update();
    }

    /* Start the closing: reset the outro clock and move to state 8. */
    if (s_state == 7) {
        s_outro_frame = 0;
        s_state = 8;
        g_sound_bgm_flags |= 0x2Cu;
        sound_fade_start(0xC, 100);
    }
    /* Closing begins: clear captions, play closing music, start the camera and hide spots. */
    if (s_outro_frame == s_state_frames[9]) {
        s_state = 9;
        tv_caption_clear();
        sound_bgm_play(g_sound_streams->adxt[0], INTERVIEW_BGM_CLOSING);
        s_bgm_volume = -75;
        g_sound_bgm_flags &= ~0x4u;
        ADXT_SetOutVol(g_sound_streams->adxt[0], -75);
        interview_camera_start(&s_talk_player);
        bg_win_hide_spots();
    }
    /* Not after a Master class win: mute the voice stream and play the outro sound effect. */
    if (s_outro_frame == s_state_frames[12] + 40 && s_class != INTERVIEW_CLASS_MASTER) {
        s_voice_volume = INTERVIEW_VOLUME_OFF;
        g_sound_bgm_flags &= ~0x20u;
        ADXT_SetOutVol(g_sound_streams->adxt[1], INTERVIEW_VOLUME_OFF);
        sound_driver_command(3, 0xA0100000u, 0x7F);
        sound_se_play(INTERVIEW_SE_OUTRO);
    }
    /* Play the notice sound when the Diamond cup or the Master class notice is pending. */
    if (s_outro_frame == s_state_frames[14] + 40 && (s_diamond_cup_notice != 0 || s_master_class_notice != 0)) {
        sound_se_play(INTERVIEW_SE_NOTICE);
    }
    /* After a Master class win the end of the interview is asked for here; state 13 either way. */
    if (s_outro_frame == s_state_frames[13]) {
        if (s_class == INTERVIEW_CLASS_MASTER) {
            interview_finish();
        }
        s_state = 13;
    }
    /* Ask for the end of the interview at the last closing frame. */
    if (s_outro_frame == s_state_frames[16]) {
        interview_finish();
        s_state = 16;
    }

    /* Set the TV overlay, logo, caption window and reporter caption flags by state. */
    if (s_state >= 6 && s_state <= 8) {
        s_flags |= INTERVIEW_FLAG_CAPTION_WINDOW;
    } else {
        s_flags &= ~INTERVIEW_FLAG_CAPTION_WINDOW;
    }
    if (s_state >= 1 && s_state <= 8) {
        s_flags |= INTERVIEW_FLAG_TV_OVERLAY;
    } else {
        s_flags &= ~INTERVIEW_FLAG_TV_OVERLAY;
    }
    if (s_state <= 8) {
        s_flags |= INTERVIEW_FLAG_TV_LOGO;
    } else {
        s_flags &= ~INTERVIEW_FLAG_TV_LOGO;
    }
    if (s_state >= 2 && s_state <= 3) {
        s_flags |= INTERVIEW_FLAG_REPORTER_CAPTION;
    } else {
        s_flags &= ~INTERVIEW_FLAG_REPORTER_CAPTION;
    }
    /* Advance the interview and closing clocks. */
    if (s_frame < 18000) {
        s_frame++;
    }
    if (s_outro_frame < 18000 && s_state >= 7) {
        s_outro_frame++;
    }
}

/* The question menu: fades in (state 4) and takes input (state 5); up/down move the cursor, A asks the
 * question (the talk player plays its answer, state 6, the menu fades out). The line under the cursor is
 * green (red when the champion already answered it), the others fade to white (asked ones to grey). */
/* @orig interview 0x00001DA4 */
void interview_question_update(void) {
    PadButtons* pad;
    GXColor* color;
    s32 pilot;
    s32 question;
    s16 dir;
    s16 i;

    pilot = s_race_info->entries[0].pilot;
    /* Fade the menu in during state 4; input stays off until it is fully visible. */
    if (s_question_alpha < 1.0f && s_state == 4) {
        s_question_active = 0;
        s_question_alpha = (f32)(s_question_alpha + 0.02);
    }
    /* Once fully faded in, switch to the input state and enable it. */
    if (s_question_alpha >= 1.0f && s_state <= 5) {
        s_question_alpha = 1.0f;
        s_state = 5;
        s_question_active = 1;
    }
    /* Fade the menu out while the answer plays. */
    if (s_state == 6) {
        s_question_alpha = (f32)(s_question_alpha - 0.1);
        if (s_question_alpha < 0.0f) {
            s_question_alpha = 0.0f;
        }
        s_question_active = 0;
    }

    pad = &g_pad_buttons[g_game_player_pads[0]];
    /* Up/down move the cursor (with the cursor sound) while the menu takes input. */
    if (((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) && s_question_active != 0) {
        dir = -1;
        sound_se_play(INTERVIEW_SE_CURSOR);
    } else if (((g_pad_buttons[g_game_player_pads[0]].repeat & PAD_BUTTON_DOWN) ||
                (g_pad_buttons[g_game_player_pads[0]].stick_repeat & PAD_STICK_DOWN)) &&
               s_question_active != 0) {
        dir = 1;
        sound_se_play(INTERVIEW_SE_CURSOR);
    } else {
        dir = 0;
    }
    s_question_cursor = (s_question_cursor + (dir + s_question_count)) % s_question_count;

    /* Colour each line: under the cursor green, or red-orange when already answered; the others fade toward white,
     * or grey when already answered. */
    color = s_question_colors;
    for (i = 0; i < s_question_count; i++, color++) {
        question = interview_question(pilot, s_cup, s_class, i);
        if (i == s_question_cursor) {
            if (!progress_get_interview_flag(s_talk_player.pilot, (u8)(question - 1))) {
                *color = (GXColor){0x82, 0xFF, 0x00, 0x00};
            } else {
                *color = (GXColor){0xFF, 0x78, 0x00, 0x00};
            }
        } else if (!progress_get_interview_flag(s_talk_player.pilot, (u8)(question - 1))) {
            color->r = (u8)(color->r + 0.1 * (0xFF - color->r));
            color->g = (u8)(color->g + 0.1 * (0xFF - color->g));
            color->b = (u8)(color->b + 0.1 * (0xFF - color->b));
        } else {
            color->r = (u8)(color->r + 0.1 * (0x50 - color->r));
            color->g = (u8)(color->g + 0.1 * (0x50 - color->g));
            color->b = (u8)(color->b + 0.1 * (0x50 - color->b));
        }
    }

    /* A asks the highlighted question and starts the talk. */
    if ((g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_A) && !memcard_get_busy() &&
        s_question_active != 0) {
        question = interview_question(pilot, s_cup, s_class, s_question_cursor) - 1;
        s_talk_player.index = (s16)question;
        interview_talk_start(&s_talk_player);
        progress_set_interview_flag(s_talk_player.pilot, (u8)question);
        s_state = 6;
        sound_se_play(INTERVIEW_SE_DECIDE);
    }
}

/* Draws the question menu: the title, one line per question (the question's title from the dialogue
 * file, cut at '<'; the built-in Japanese title when the file has none) and the window behind them. */
/* @orig interview 0x00002414 */
void interview_question_draw(void) {
    FontSprite sprite;
    const char* text;
    InterviewTalk* talk;
    char* p;
    f64 t;
    f32 text_alpha;
    f32 scale;
    f32 width;
    f32 max_width;
    f32 line_width;
    s32 question;
    s32 i;

    if (s_question_alpha == 0.0f) {
        return;
    }
    t = 10.0 * (s_question_alpha - 0.9);
    if (t < 0.0) {
        t = 0.0;
    } else if (t > 1.0) {
        t = 1.0;
    }
    text_alpha = (f32)t;
    font_print_reset();
    font_print_set_shadow();
    font_print_set_z(0.0006f);
    font_print_set_align(1);
    font_print_add_flags(0x80000000u);
    scale = 2.0f * (s_question_alpha - 0.5f);
    if (scale < 0.0f) {
        scale = 0.0f;
    }
    font_print_set_alpha(text_alpha);
    font_print_set_scale(scale, scale);
    font_print_set_pos(320.0f, 205.0f);
    if (s_language == INTERVIEW_LANG_JAPANESE) {
        width = font_get_text_width(s_select_question_jp);
        /* "質[しつ]問[もん]を選[えら]んでください" (with the readings) */
        text =
            "\x8E\xBF[\x82\xB5\x82\xC2]\x96\xE2[\x82\xE0\x82\xF1]\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xF1\x82\xC5\x82"
            "\xAD\x82\xBE\x82\xB3\x82\xA2";
    } else {
        text = s_select_question_texts[s_language];
        width = font_get_text_width(text);
    }
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    font_print_ruby(text);
    font_print_set_vertex_func(NULL);

    max_width = width;
    for (i = 0; i < s_question_count; i++) {
        question = interview_question(s_race_info->entries[0].pilot, s_cup, s_class, (s16)i);
        talk = &s_talk_player.talks[question - 1];
        font_print_reset();
        font_print_set_shadow();
        font_print_set_z(0.0006f);
        font_print_set_align(1);
        font_print_add_flags(0x80000000u);
        font_print_set_alpha(text_alpha);
        font_print_set_space_scale(0.5f);
        font_print_set_color(s_question_colors[i]);
        font_print_set_pos(320.0f, 250.0f + scale * (f32)(i * 38));
        if (s_language == INTERVIEW_LANG_JAPANESE) {
            font_set_proportional(1);
            font_print_set_scale(scale, scale);
        } else {
            font_print_set_scale((f32)(0.8 * scale), (f32)(0.8 * scale));
            font_print_set_space_scale(0.5f);
        }
        if (talk->question[0] == '\0') {
            text = s_question_titles_jp[question - 1];
        } else {
            for (p = talk->question; *p != '<' && *p != '\0'; p++) {
            }
            *p = '\0';
            text = talk->question;
        }
        font_print(text);
        line_width = font_get_text_width(text);
        if (max_width < line_width) {
            max_width = line_width;
        }
        font_set_proportional(0);
    }

    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 180.0f;
    sprite.z = 10.0f;
    sprite.flags = 6;
    sprite.id = 2;
    sprite.alpha = s_question_alpha;
    if (max_width < 200.0f) {
        max_width = 200.0f;
    }
    max_width = max_width + 48.0f;
    max_width = max_width + 50.0f;
    sprite_put_frame_tiled(&sprite, 0x12, 0x2D, (s32)(max_width * scale), (s32)(scale * (75.0f + (f32)(i * 38))));
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_clear_shadow();
    font_print_reset();
}

/* SMD_INT_INTERVIEW start: the scene (interview_setup) and the fade in; for the interview the state,
 * the questions offered and the champion's dialogue file. */
/* @orig interview 0x00002938 */
void interview_scene_init(void) {
    CarRaceInfo* info;
    GXColor grey;
    s32 pilot;
    s16 i;

    interview_setup(s_tasks, s_tasks2);
    fade_start(1, INTERVIEW_FADE_FRAMES, s_tasks2);
    if (!(s_flags & INTERVIEW_FLAG_INTERVIEW)) {
        return;
    }
    s_state = 0;
    info = s_race_info;
    s_frame = 0;
    s_outro_frame = -1;
    s_question_count = 0;
    s_question_cursor = 0;
    s_question_alpha = 0.0f;
    s_diamond_notice_alpha = 0.0f;
    s_master_notice_alpha = 0.0f;
    grey = (GXColor){0x80, 0x80, 0x80, 0x00};
    pilot = info->entries[0].pilot;
    for (i = 0; i < INTERVIEW_QUESTION_MAX; i++) {
        s_question_colors[i] = grey;
        if (interview_question(pilot, s_cup, s_class, i) > 0) {
            s_question_count++;
        }
    }
    tv_caption_clear();
    if (s_talk_player.talks != NULL) {
        alloc_free(g_main_heap, s_talk_player.talks, s_file_name, 1337);
    }
    s_talk_player.pilot = info->entries[0].pilot;
    s_talk_player.talks = interview_talks_load(s_talk_player.pilot);
    s_talk_player.talk = s_talk_player.talks;
    if (s_language == INTERVIEW_LANG_ENGLISH) {
        tv_caption_clear_not_english();
    } else {
        tv_caption_set_not_english();
    }
    interview_camera_start(&s_talk_player);
    camera_state_debug_off();
}

/* SMD_INT_INTERVIEW every frame: A or START (START only without the interview) end it when allowed;
 * Z toggles the captions; A shortens the unlock notice. */
/* @orig interview 0x00002B9C */
void interview_scene_update(void) {
    if (s_flags & INTERVIEW_FLAG_INTERVIEW) {
        interview_update();
    }
    if (s_flags & INTERVIEW_FLAG_INTERVIEW) {
        if ((((g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_A) ||
              (g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_START)) &&
             !memcard_get_busy() && s_skip_enabled != 0 && s_question_active == 0) ||
            s_finish_pending != 0) {
            interview_finish();
        }
        if (g_pad_buttons[g_game_player_pads[0]].pressed & PAD_TRIGGER_Z) {
            progress_toggle_captions();
        }
    } else if (((g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_START) && !memcard_get_busy() &&
                s_skip_enabled != 0 && s_question_active == 0) ||
               s_finish_pending != 0) {
        interview_finish();
    }
    if (g_game_unlock_notice.active != 0 && (g_pad_buttons[g_game_player_pads[0]].pressed & PAD_BUTTON_A) &&
        g_game_unlock_notice.timer >= 15 && g_game_unlock_notice.timer <= 120) {
        g_game_unlock_notice.timer = 120;
    }
}

/* SMD_INT_INTERVIEW end. */
/* @orig interview 0x00002D24 */
void interview_scene_exit(void) { interview_cleanup(s_tasks, s_tasks2); }

/* Sets the scene up: sounds, the pilot models and the prop, the lights, the module's tasks, the TV
 * logo, the background effects, the champion's machine, the music and the talk player with the
 * champion's dialogue file; starts the autosave. */
/* @orig interview 0x00002D5C */
void interview_setup(struct EventList* list_a, struct EventList* list_b) {
    CarRaceInfo* info;

    /* Clear the camera debug menu state. */
    s_debug.unk_00 = 0;
    info = s_race_info;
    s_debug.unk_04 = 0;
    s_debug.row = 0;
    s_debug.clear_color = 0;
    s_debug.question = 0;
    s_debug.answer = 0;
    s_debug.wait_frames = 0;
    s_debug.wait = 0;
    /* Open the sound and load the effect models. */
    sound_open();
    game_load_efcmdl();
    /* Keep the event lists and create the pilot models and the prop. */
    s_list_a = list_a;
    s_list_b = list_b;
    interview_robs_create();
    interview_prop_create();
    /* Allocate the light work and add the module's tasks: the update on list A; the lights, the drawing and the TV
     * logo on list B. */
    s_light_work = alloc_malloc(g_main_heap, light_set_limits(0x20, 0x20, 0x40), s_file_name, 1880);
    event_set_list(list_a);
    event_add("InterviewCalc", interview_calc_task, NULL, 5);
    event_set_list(list_b);
    light_init(s_light_work);
    event_add("LightMain", light_reset, s_light_work, 3);
    event_add("mot_light_calc", interview_light_calc_task, NULL, 5);
    event_add("InterviewDisp", interview_disp_task, NULL, 11);
    event_add("mot_light_disp", interview_light_disp_task, NULL, 12);
    event_add("tv_logo_disp", interview_tv_logo_disp_task, NULL, 0x1C);
    interview_tv_logo_init();
    interview_effects_init();
    interview_machine_load();
    /* Light direction: (0, 0, 200) rotated by s_light_rot_y and s_light_rot_x. */
    s_light_dir = (Vec){0.0f, 0.0f, 200.0f};
    s_light_dir_base = s_light_dir;
    s_light_rot_x = -0x2000;
    s_light_rot_y = 0x2000;
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_y(s_light_rot_y);
    mathutil_mtxA_rotate_x(s_light_rot_x);
    mathutil_mtxA_tf_point(&s_light_dir_base, &s_light_dir);
    /* Ambient light; in wide screen the camera's field of view is narrowed (mode 1: x cos 30 degrees). */
    avdisp_set_ambient(0.6f, 0.6f, 0.6f);
    camera_set_wide_fov_mode(1);
    interview_camera_init();
    /* Volumes; create the two ADX streams when missing, attach AHX to the voice stream, start the interview music. */
    s_bgm_volume = -75;
    s_voice_volume = -20;
    if (g_sound_streams->adxt[0] == NULL) {
        g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE);
    }
    if (g_sound_streams->adxt[1] == NULL) {
        g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE);
    }
    ADXT_AttachAHX(g_sound_streams->adxt[1], g_sound_streams->ahx_work, sizeof(g_sound_streams->ahx_work));
    g_sound_bgm_flags &= ~0x2Cu;
    sound_bgm_play(g_sound_streams->adxt[0], INTERVIEW_BGM_INTERVIEW);
    ADXT_SetOutVol(g_sound_streams->adxt[0], s_bgm_volume);
    ADXT_SetOutVol(g_sound_streams->adxt[1], s_voice_volume);
    /* Reset the talk player and load the champion's dialogue. */
    memset(&s_talk_player, 0, sizeof(s_talk_player));
    interview_talk_stop(&s_talk_player);
    s_talk_player.pilot = info->entries[0].machine;
    s_talk_player.index = 0;
    s_talk_player.talks = interview_talks_load(s_talk_player.pilot);
    s_talk_player.talk = s_talk_player.talks;
    tv_caption_init();
    memcard_autosave_start();
}

/* "InterviewCalc": the camera debug menu, the models, the effects, the TV logo; the captions of the
 * talk that plays. */
/* @orig interview 0x00003090 */
void interview_calc_task(void* arg) {
    (void)arg;
    if (s_flags & INTERVIEW_FLAG_CAMERA_DEBUG) {
        interview_camera_debug_update();
    }
    interview_robs_place();
    interview_prop_update();
    interview_effects_update();
    interview_tv_logo_update();
    interview_machine_update();
    if (s_talk_player.flags & INTERVIEW_TALK_FLAG_PLAYING) {
        interview_talk_update();
        if (s_language == INTERVIEW_LANG_JAPANESE) {
            tv_caption_set_pos(80, 385);
            tv_caption_set_line_gap(0.5f);
            tv_caption_set_speed(2);
        } else {
            tv_caption_set_pos(25, 382);
            tv_caption_set_line_gap(0.1f);
            tv_caption_set_speed(1);
            font_print_reset();
            font_print_add_flags(0x80000000u);
            font_print_set_space_scale(0.5f);
        }
        tv_caption_update();
    }
}

/* "InterviewDisp": the camera debug menu (unless the R trigger is held), the screen's clear colour,
 * the champion's machine, the prop and the talk player. */
/* @orig interview 0x00003160 */
void interview_disp_task(void* arg) {
    (void)arg;
    interview_camera(); /* the result is not used (as in the original) */
    if (!(g_pad_buttons_all.stick & PAD_TRIGGER_R_ANALOG) && (s_flags & INTERVIEW_FLAG_CAMERA_DEBUG)) {
        interview_camera_debug_draw();
    }
    switch (s_debug.clear_color) {
        case 0: {
            GXColor color = {0x00, 0x00, 0x00, 0xFF};

            screen_set_clear_color(&color);
            break;
        }
        case 1: {
            GXColor color = {0x40, 0x40, 0x40, 0xFF};

            screen_set_clear_color(&color);
            break;
        }
        case 2: {
            GXColor color = {0x40, 0x40, 0x88, 0xFF};

            screen_set_clear_color(&color);
            break;
        }
        case 3: {
            GXColor color = {0xAA, 0xAA, 0xAA, 0xFF};

            screen_set_clear_color(&color);
            break;
        }
        default: {
            GXColor color = {0xFF, 0x00, 0x00, 0xFF};

            screen_set_clear_color(&color);
            break;
        }
    }
    interview_machine_draw();
    interview_prop_draw();
    if (s_talk_player.flags & INTERVIEW_TALK_FLAG_PLAYING) {
        interview_talk_draw();
    }
    interview_overlay_draw();
}

/* Ends the scene: streams, sounds, models, effects, lights, the task lists and the effect models. */
/* @orig interview 0x00003270 */
void interview_cleanup(struct EventList* list_a, struct EventList* list_b) {
    ADXT_Stop(g_sound_streams->adxt[0]);
    ADXT_Stop(g_sound_streams->adxt[1]);
    ADXT_DetachAHX(g_sound_streams->adxt[1]);
    sound_close();
    interview_robs_free();
    interview_prop_free();
    interview_effects_free();
    interview_machine_free();
    if (s_light_work != NULL) {
        alloc_free(g_main_heap, s_light_work, s_file_name, 2077);
        s_light_work = NULL;
    }
    event_set_list(list_a);
    event_kill_all();
    event_set_list(list_b);
    event_kill_all();
    game_free_efcmdl();
    interview_talks_free();
}

/* ---------------------------------------------------------------------------------------------- */
/* The F-ZERO TV logo                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* Puts the logo in the middle of the screen, large (it flies into the corner during the opening). */
/* @orig interview 0x0000334C */
void interview_tv_logo_init(void) {
    Vec pos;
    f32 k;

    k = 0.01f / (240.0f / mathutil_tan(0x71C));
    memset(&s_tv_logo, 0, sizeof(s_tv_logo));
    pos = (Vec){0.0f, 0.0f, -0.01f};
    pos.x = 650.0f * k;
    pos.y = -200.0f * k;
    s_tv_logo.pos = pos;
    s_tv_logo.scale = 0.00021f;
    s_tv_logo.rot_y[1] = -0x8000;
}

/* Every frame: hidden after state 8. During the opening of the interview the logo flies to the top
 * left corner while it shrinks (its middle part turns over once); else it stays in the corner. The
 * rings turn with the frame counter. */
/* @orig interview 0x00003410 */
void interview_tv_logo_update(void) {
    u32 frame;
    Vec pos;
    f32 k;
    s32 rot;

    if (!(s_flags & INTERVIEW_FLAG_TV_LOGO)) {
        memset(&s_tv_logo, 0, sizeof(s_tv_logo));
        return;
    }
    s_tv_logo.visible = 1;
    if (s_state == 0 && (s_flags & INTERVIEW_FLAG_INTERVIEW)) {
        mathutil_tan(0x71C); /* the result is not used (as in the original) */
        s_tv_logo.pos.z = -0.01f;
        s_tv_logo.pos.x = s_tv_logo.pos.x + 0.012 * -s_tv_logo.pos.x;
        s_tv_logo.pos.y = s_tv_logo.pos.y + 0.015 * -s_tv_logo.pos.y;
        s_tv_logo.scale = s_tv_logo.scale + 0.013 * (6.450000286102295e-05 - s_tv_logo.scale);
        if (s_tv_logo.rot_y[1] != 0) {
            s_tv_logo.rot_y[1] =
                (s16)(s32)(32768.0f * -mathutil_sin((s16)(s32)(65536.0f * (f32)(s_tv_logo.timer % 1620) / 1620.0f)) -
                           32768.0f);
        }
        frame = (u32)g_frame_counter;
        s_tv_logo.visible = 1;
        s_tv_logo.alpha = 1.0f;
        s_tv_logo.rot_y[0] = (s16)(frame << 5);
        s_tv_logo.rot3_y = (s16)(frame << 9);
        rot = (s32)(4096.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(frame % 900) / 900.0f)));
        frame = (u32)g_frame_counter;
        s_tv_logo.rot4_y = (s16) - (frame << 8);
        s_tv_logo.rot3_z = (s16)(rot - 0x1000);
        rot = (s32)(4096.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(frame % 600) / 600.0f)));
        s_tv_logo.timer++;
        s_tv_logo.rot4_z = (s16)rot;
    } else {
        k = 0.01f / (240.0f / mathutil_tan(0x71C));
        if (prog_is_wide_screen()) {
            pos = (Vec){0.0f, 0.0f, -0.01f};
            pos.x = 174.0f * k;
            pos.y = 90.0f * k;
        } else {
            pos = (Vec){0.0f, 0.0f, -0.01f};
            pos.x = 125.0f * k;
            pos.y = 90.0f * k;
        }
        frame = (u32)g_frame_counter;
        s_tv_logo.visible = 1;
        s_tv_logo.timer = 0;
        s_tv_logo.pos = pos;
        s_tv_logo.scale = 0.000012f;
        s_tv_logo.alpha = 1.0f;
        s_tv_logo.rot_y[0] = (s16)(frame << 4);
        s_tv_logo.rot_y[1] = (s16) - (frame << 8);
        s_tv_logo.rot3_y = (s16)(frame << 10);
        rot = (s32)(4096.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(frame % 900) / 900.0f)));
        frame = (u32)g_frame_counter;
        s_tv_logo.rot4_y = (s16) - (frame << 9);
        s_tv_logo.rot3_z = (s16)(rot - 0x1000);
        s_tv_logo.rot4_z = (s16)(s32)(4096.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(frame % 600) / 600.0f)));
    }
}

/* "tv_logo_disp": draws the five models of the logo (BgWinWork.models) in a perspective of its own. */
/* @orig interview 0x000038C4 */
void interview_tv_logo_disp_task(void* arg) {
    BgWinWork* work;
    GmaModel* model;
    s16 i;

    (void)arg;
    if (!s_tv_logo.visible) {
        return;
    }
    work = g_bg_work.work;
    objput_set_z_mode(1, 7, 1);
    prog_push_perspective();
    prog_set_perspective(10.0f, prog_get_aspect(), 0.001f, 100.0f);
    for (i = 0; i < BG_WIN_MODEL_NUM; i++) {
        model = work->models[i];
        if (model == NULL) {
            continue;
        }
        mathutil_mtxA_from_identity();
        mathutil_mtxA_translate(&s_tv_logo.pos);
        mathutil_mtxA_scale_s(s_tv_logo.scale);
        objput_set_model_scale(s_tv_logo.scale);
        switch (i) {
            case BG_WIN_MODEL_EARTH:
            case BG_WIN_MODEL_RING_T:
                mathutil_mtxA_rotate_y(s_tv_logo.rot_y[0]);
                break;
            case BG_WIN_MODEL_LOGO:
                mathutil_mtxA_rotate_y(s_tv_logo.rot_y[1]);
                break;
            case BG_WIN_MODEL_RING:
                mathutil_mtxA_rotate_y(s_tv_logo.rot3_y);
                mathutil_mtxA_rotate_z(s_tv_logo.rot3_z);
                break;
            case BG_WIN_MODEL_RING_F:
                mathutil_mtxA_rotate_y(s_tv_logo.rot4_y);
                mathutil_mtxA_rotate_z(s_tv_logo.rot4_z);
                break;
        }
        gxutil_load_mtxa();
        objput_set_alpha(s_tv_logo.alpha);
        objput_draw_model(model);
    }
    prog_pop_perspective();
    objput_set_z_mode(1, 3, 1);
}

/* ---------------------------------------------------------------------------------------------- */
/* Pilot models                                                                                   */
/* ---------------------------------------------------------------------------------------------- */

/* Creates pilot model `model` in s_robs[slot] in the colour of racer `racer` (only the champion, racer
 * 0, and the reporter, racer 1, are used): its motion, its "RobDispClip" task. */
/* @orig interview 0x00003A28 */
void interview_rob_create(s16 model, s16 slot, s16 racer) {
    SelCar* car;
    u32 color_mask;
    s32 color;

    switch (interview_color_index(s_race_info->entries[racer].color_bit)) {
        case 0:
            color_mask = 0x80000000u;
            break;
        case 1:
            color_mask = 0x40000000u;
            break;
        case 2:
            color_mask = 0x20000000u;
            break;
        case 3:
            color_mask = 0x10000000u;
            break;
        default:
            color_mask = 0x80000000u;
            break;
    }
    /* port: 0x4E0 bytes (the console size of SelCar) */
    s_robs[slot] = alloc_calloc(g_main_heap, sizeof(SelCar), s_file_name, 2343);
    car = s_robs[slot];
    rob_create(car, model, 0x80000000u, color_mask);
    if (racer == 0) {
        rob_anim_set_by_name(car, &car->anim, s_rob_motions[racer]);
    } else {
        switch (s_pilot_kinds[s_robs[0]->model]) {
            case INTERVIEW_KIND_FEAR_MIN:
            case INTERVIEW_KIND_FEAR_MAX:
                rob_anim_set_by_name(car, &car->anim, "INT_WAIT_KOW");
                break;
            default:
                rob_anim_set_by_name(car, &car->anim, "INT_WAIT");
                break;
        }
    }
    archive_set_enabled(1);
    s_rob_ids[slot] = rob_lip_load_archive(s_robs[slot], model);
    archive_set_enabled(0);
    switch (interview_color_index(s_race_info->entries[racer].color_bit)) {
        case 0:
            color = 0;
            break;
        case 1:
            color = 1;
            break;
        case 2:
            color = 2;
            break;
        case 3:
            color = 3;
            break;
        default:
            color = 0;
            break;
    }
    if (car->color != color) {
        rob_set_color(car, (u8)color);
        car->color = (u8)color;
    }
    event_set_list(s_list_b);
    event_add("RobDispClip", rob_draw_clipped, car, 10);
}

/* Creates the champion (with its extra models, sel_machine_get_variant) and the reporter, dressed in
 * the colour of the class that was won. */
/* @orig interview 0x00003C5C */
void interview_robs_create(void) {
    CarRaceInfo* info = s_race_info;
    u8 machine;
    s16 i;

    s_robs[0] = NULL;
    s_robs[1] = NULL;
    s_robs[2] = NULL;
    s_robs[3] = NULL;
    s_robs[4] = NULL;
    s_robs[5] = NULL;
    s_robs[6] = NULL;
    s_robs[7] = NULL;
    for (i = 0; i < 2; i++) {
        if (i == 0) {
            machine = info->entries[0].machine;
        } else {
            switch (s_class) {
                case 0:
                    info->entries[1].color_bit = 1;
                    break;
                case 1:
                    info->entries[1].color_bit = 2;
                    break;
                case 2:
                    info->entries[1].color_bit = 4;
                    break;
                default:
                    info->entries[1].color_bit = 8;
                    break;
            }
            interview_rob_create(INTERVIEW_REPORTER_MODEL, 1, 1);
            break;
        }
        switch ((s16)sel_machine_get_kind(machine)) {
            case 0:
                interview_rob_create(machine, i, i);
                break;
            case 1:
                interview_rob_create(machine, i, i);
                interview_rob_create((s16)sel_machine_get_variant(machine, 0), 2, i);
                break;
            case 2:
                interview_rob_create(machine, i, i);
                interview_rob_create((s16)sel_machine_get_variant(machine, 0), 2, i);
                interview_rob_create((s16)sel_machine_get_variant(machine, 1), 3, i);
                break;
        }
    }
}

/* Places a pilot model of the champion (`i` 0: at the origin) or of the reporter (in front of the
 * champion, by the champion's s_pilot_offsets). */
static inline void interview_rob_place(SelCar* car, s16 i) {
    const Vec* offset;

    rob_update(car);
    offset = &s_pilot_offsets[s_robs[0]->model];
    if (i == 0) {
        car->pos.x = car->pos.y = car->pos.z = 0.0f;
    } else {
        car->pos.x = -0.56 - offset->x;
        car->pos.y = 0.0f;
        car->pos.z = -0.5f - offset->z;
    }
}

/* Every frame ("InterviewCalc"): runs and places the pilot models and their extra models. */
/* @orig interview 0x00003E08 */
void interview_robs_place(void) {
    SelCar* car;
    s16 i;

    for (i = 0; i < 2; i++) {
        car = s_robs[i];
        switch ((s16)sel_machine_get_kind(sel_find_machine_by_model(car->model))) {
            case 0:
                interview_rob_place(car, i);
                break;
            case 1:
                interview_rob_place(car, i);
                interview_rob_place(s_robs[2], i);
                break;
            case 2:
                interview_rob_place(car, i);
                interview_rob_place(s_robs[2], i);
                interview_rob_place(s_robs[3], i);
                break;
        }
    }
}

/* Frees the pilot models. */
/* @orig interview 0x0000416C */
void interview_robs_free(void) {
    s32 i;

    for (i = 0; i < INTERVIEW_ROB_NUM; i++) {
        rob_lip_free_archive((s16)s_rob_ids[i]);
        s_rob_ids[i] = -1;
        if (s_robs[i] != NULL) {
            rob_free(s_robs[i]);
            alloc_free(g_main_heap, s_robs[i], s_file_name, 2536);
            s_robs[i] = NULL;
        }
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* The champion's prop                                                                            */
/* ---------------------------------------------------------------------------------------------- */

/* "sp_winners_set": puts prop model 4 next to the champion. */
/* @orig interview 0x00004214 */
void interview_prop_place_task(void* arg) {
    SelCar* car = arg;

    if (car->model != 4) {
        return;
    }
    car->pos = (Vec){0.9f, 0.0f, 0.0f};
    car->rot_y = 0x3000;
}

/* Pilots 35 and 8 (with INTERVIEW_FLAG_PROP) get a prop model; the points of the prop effect start at
 * random heights. */
/* @orig interview 0x0000424C */
void interview_prop_create(void) {
    SelCar* prop;
    Vec pos0 = {0.0f, 0.0f, 0.0f};
    Vec vel0 = {0.0f, 0.0f, 0.0f};
    Vec pos;
    u32 color_mask;
    u32 seed;
    s32 color;
    s32 rand_x;
    s32 rand_y;
    s16 i;

    if (s_robs[0]->model != INTERVIEW_PILOT_DAIGOROH && s_robs[0]->model != INTERVIEW_PILOT_EAD) {
        return;
    }
    if (!(s_flags & INTERVIEW_FLAG_PROP)) {
        return;
    }
    /* port: 0x4E0 bytes (the console size of SelCar) */
    prop = alloc_calloc(g_main_heap, sizeof(SelCar), s_file_name, 2592);
    s_prop = prop;
    switch (interview_color_index(s_race_info->entries[0].color_bit)) {
        case 0:
            color_mask = 0x80000000u;
            color = 0;
            break;
        case 1:
            color_mask = 0x40000000u;
            color = 1;
            break;
        case 2:
            color_mask = 0x20000000u;
            color = 2;
            break;
        case 3:
            color_mask = 0x10000000u;
            color = 3;
            break;
        default:
            color_mask = 0x80000000u;
            color = 0;
            break;
    }
    switch (s_robs[0]->model) {
        case INTERVIEW_PILOT_DAIGOROH:
            rob_create(prop, 4, 0x40000000u, color_mask);
            prop->gma_index = 1;
            rob_anim_set_by_name(prop, &prop->anim, "INT_WAIT");
            event_set_list(s_list_a);
            event_add("RobExec", rob_update, prop, 10);
            event_add("sp_winners_set", interview_prop_place_task, prop, 11);
            break;
        case INTERVIEW_PILOT_EAD:
            rob_create_from_disc(prop, 8, 0x10000000u, color_mask);
            prop->gma_index = 3;
            rob_anim_set_by_name(prop, &prop->anim, "WIN_WAIT");
            event_set_list(s_list_a);
            event_add("RobExec", rob_update, prop, 10);
            break;
    }
    if (prop->color != color) {
        rob_set_color(prop, (u8)color);
        prop->color = (u8)color;
    }
    seed = g_rand_seed;
    for (i = 0; i < INTERVIEW_DROP_NUM; i++) {
        rand_x = interview_rand(&seed);
        rand_y = interview_rand(&seed);
        pos = pos0;
        pos.x = 3.0f * ((f32)rand_x / 32767.0f - 0.5f);
        pos.y = 3.0f + (f32)rand_y / 32767.0f;
        s_drops[i].pos = pos;
        s_drops[i].vel = vel0;
    }
    g_rand_seed = seed;
}

/* Every frame from "InterviewCalc" (interview_calc_task): an empty check for Octoman (pilot 7) during answer 9; it
 * changes nothing. */
/* @orig interview 0x00004540 */
void interview_prop_update(void) {
    if (s_robs[0]->model == INTERVIEW_PILOT_OCTOMAN && s_talk_player.index == 8) {
        /* nothing (as in the original) */
    }
}

/* Draws the champion's special effect of one answer: pilot 7's 30 "OCT_CHILD" models (answer 9),
 * pilot 8's prop as a crowd of 144 and once more in front (answer 16), pilot 35's prop after frame 250
 * of answer 8. */
/* @orig interview 0x0000456C */
void interview_prop_draw(void) {
    SelCar* champion = s_robs[0];
    GmaModel* model;
    SelCar* prop;
    Vec pos;
    s32 i;
    s16 i2;
    s16 row;

    if (!((champion->model == INTERVIEW_PILOT_EAD && s_talk_player.index == 15) ||
          (champion->model == INTERVIEW_PILOT_OCTOMAN && s_talk_player.index == 8) ||
          (champion->model == INTERVIEW_PILOT_DAIGOROH && s_talk_player.index == 7))) {
        return;
    }
    if (champion->model == INTERVIEW_PILOT_OCTOMAN) {
        model = avload_find_model(champion->gmas[champion->gma_index], "OCT_CHILD");
        if (model == NULL) {
            return;
        }
        for (i = 0; i < 30; i++) {
            row = (s16)(i / 10);
            pos = (Vec){0.0f, 0.16f, 0.0f};
            pos.z = -0.15f + 0.3f * (f32)row;
            pos.x = 1.5f - 0.3f * (f32)(i - row * 10);
            mathutil_mtxA_from_mtxB_translate(&pos);
            gxutil_load_mtxa();
            sprite_order_bucket_index(sprite_order_bucket_pos(&model->center));
            objput_draw_model(model);
        }
        return;
    }
    if (!(s_flags & INTERVIEW_FLAG_PROP)) {
        return;
    }
    prop = s_prop;
    if (champion->model == INTERVIEW_PILOT_EAD) {
        prop->rot_y = -0x8000;
        for (i2 = 0; i2 < 144; i2++) {
            row = (s16)(i2 / 18);
            pos = (Vec){0.0f, -1.8f, 0.0f};
            pos.z = -21.0f - 0.8f * (f32)row;
            pos.x = 7.2000003f - 0.8f * (f32)(i2 - row * 18);
            prop->pos = pos;
            rob_draw_clipped(prop);
        }
        prop->pos = (Vec){0.0f, -0.32f, -24.0f};
        rob_draw_clipped(prop);
    } else if (s_talk_player.frame > 250) {
        rob_draw_clipped(prop);
    }
}

/* Frees the prop. */
/* @orig interview 0x00004858 */
void interview_prop_free(void) {
    if ((s_flags & INTERVIEW_FLAG_PROP) && s_prop != NULL) {
        rob_free(s_prop);
        alloc_free(g_main_heap, s_prop, s_file_name, 2793);
        s_prop = NULL;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Background and effects                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* The tasks of the stage, the background and the fog, and the screen effect of the module. */
/* @orig interview 0x000048D0 */
void interview_effects_init(void) {
    event_set_list(s_list_a);
    event_add("StageCalc", interview_stage_calc_task, NULL, 0x15);
    event_add("BackGroundCalc", interview_background_calc_task, NULL, 0x17);
    event_set_list(s_list_b);
    event_add("FogMain", interview_fog_main_task, NULL, 4);
    event_add("FogOff", interview_fog_off_task, NULL, 0x1D);
    event_add("StageDisp", interview_stage_disp_task, NULL, 7);
    event_add("BackGroundDisp", interview_background_disp_task, NULL, 10);
    stage_load(0x31);
}

/* Called every frame by "InterviewCalc" (interview_calc_task); it does nothing. */
/* @orig interview 0x000049B8 */
void interview_effects_update(void) {}

/* Frees the stage that interview_effects_init loaded (stage_free); called by interview_cleanup. */
/* @orig interview 0x000049BC */
void interview_effects_free(void) { stage_free(); }

/* ---------------------------------------------------------------------------------------------- */
/* The champion's machine                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Loads the champion's machine model in its colour (a custom machine: its base machine, or its part
 * models; with emblems their view). */
/* @orig interview 0x000049DC */
void interview_machine_load(void) {
    CarModelParams params;
    CustomMachine* custom;
    CarRaceInfo* info;
    char name[0x20];
    char path[0x20];
    s32 color;

    s_unk_304 = 0;
    (void)s_unk_304; /* port: never read by the game; silences -Wunused-but-set-global */
    info = s_race_info;
    mem_set_fast(&params, 0, sizeof(params));
    car_model_params_init((s8)info->entries[0].machine, &params);
    params.player = 0;
    params.machine = info->entries[0].machine;
    params.gma_mask = 1;
    params.color_mask = 1;
    if ((s16)info->entries[0].machine >= SEL_MACHINE_NUM && (custom = info->entries[0].custom) != NULL &&
        (custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
        mem_set_fast(&params.parts, 0, sizeof(params) - offsetof(CarModelParams, parts));
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            params.flags |= CAR_MODEL_PARAMS_FLAG_PARTS;
            params.parts.parts[0] = custom->parts[0].part_id;
            params.parts.parts[1] = custom->parts[1].part_id;
            params.parts.parts[2] = custom->parts[2].part_id;
        } else {
            params.machine = custom->base_machine;
        }
        params.parts.variant_mask = params.gma_mask;
    }
    mem_set_fast(&s_machine_model, 0, sizeof(s_machine_model));
    mem_set_fast(&s_machine_disp, 0, sizeof(s_machine_disp));
    if (params.flags & CAR_MODEL_PARAMS_FLAG_PARTS) {
        /* port: 0xA20 / 0x440 bytes (the console sizes of SelMachineDisp / SelMachineModel) */
        s_machine_disp = alloc_calloc(g_main_heap, sizeof(SelMachineDisp), s_file_name, 2936);
        avfile_change_dir("vehicle_parts/");
        sel_machine_disp_load(&params.parts, s_machine_disp);
        avfile_change_dir("..");
        s_machine_model = alloc_calloc(g_main_heap, sizeof(SelMachineModel), s_file_name, 2942);
        s_machine_model->model_slot = 0;
        s_machine_model->custom = s_machine_disp;
        s_machine_model->flags = SEL_MACHINE_MODEL_FLAG_PARTS;
        s_machine_model->archive = -1;
    } else {
        /* port: 0x440 bytes (the console size of SelMachineModel) */
        s_machine_model = alloc_calloc(g_main_heap, sizeof(SelMachineModel), s_file_name, 2951);
        s_machine_model->model_slot = 0;
        /* port: the console flushes 0x460 bytes (0x20 past the model); nothing to do natively */
        DCFlushRange(s_machine_model, sizeof(SelMachineModel));
        car_get_file_name(params.machine, name, 0);
        if (s_machine_model->model_slot == 1) {
            sprintf(path, "vehicle/%s_e.arc.lz", name);
        } else {
            sprintf(path, "vehicle/%s_p.arc.lz", name);
        }
        s_machine_model->archive = ArchiveAllocARC(path, 1);
        if (g_car_common_tpl == NULL) {
            archive_change_dir("vehicle/");
            g_car_common_tpl = archive_load_tpl("carcmntex.tpl");
            archive_change_dir("..");
        }
        archive_set_enabled(1);
        ArchiveSetCurrent(s_machine_model->archive);
        archive_change_dir("vehicle/");
        car_model_load_ex(&params, s_machine_model, 1);
        archive_change_dir("..");
        archive_set_enabled(0);
        if (s_machine_model->archive != -1) {
            ArchiveFreeARC(s_machine_model->archive);
            s_machine_model->archive = -1;
        }
        s_machine_model->custom = NULL;
        s_machine_model->flags = 0;
        switch (interview_color_index(info->entries[0].color_bit)) {
            case 0:
                color = 0;
                break;
            case 1:
                color = 1;
                break;
            case 2:
                color = 2;
                break;
            case 3:
                color = 3;
                break;
            default:
                color = 0;
                break;
        }
        car_model_change_color(s_machine_model, 0, (s16)color);
    }

    custom = info->entries[0].custom;
    if (custom == NULL || s_machine_model == NULL) {
        return;
    }
    if (custom->emblem_count != 0 && (custom->flags & CUSTOM_MACHINE_FLAG_VALID) &&
        !(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        /* port: 0x10440 bytes (the console size of SelCustomView) */
        s_emblem_view = alloc_malloc(g_main_heap, sizeof(SelCustomView), s_file_name, 3043);
        custom->id = custom->base_machine;
        s_emblem_view->is_ready = NULL;
        s_emblem_view->draw_depth = emblem_draw_depth_model;
        s_emblem_view->skip_draw = NULL;
        s_emblem_view->draw_part = emblem_draw_model;
        s_emblem_view->proj_num = 4;
        s_emblem_view->unk_00008 = 1.0f;
        s_emblem_view->model = s_machine_model;
        s_emblem_view->flags = 0x20000000u;
        s_machine_model->emblem_set = car_emblem_load(custom, 1);
        emblem_show();
        emblem_view_setup(custom, s_emblem_view);
    }
}

/* Called every frame by "InterviewCalc" (interview_calc_task); it does nothing. */
/* @orig interview 0x00004E50 */
void interview_machine_update(void) {}

/* "InterviewDisp": draws the champion's machine (turned and scaled by s_machine_scale) and its
 * emblems. */
/* @orig interview 0x00004E54 */
void interview_machine_draw(void) {
    f32 scale = s_machine_scale;
    Mtx mtx;
    SelMachineModel* model;
    s16 slot;

    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate_xyz(0.0f, -1.7f, -24.0f);
    if (s_machine_scale > 2.0f) {
        mathutil_mtxA_rotate_y(0x3000);
    } else {
        mathutil_mtxA_rotate_y(0x2000);
    }
    mathutil_mtxA_scale_s(scale);
    objput_set_model_scale(scale);
    gxutil_load_mtxa();
    mathutil_mtxA_to_mtx(mtx);
    objput_set_z_mode(1, 3, 1);
    objput_set_alpha(1.0f);
    model = s_machine_model;
    if (model != NULL) {
        slot = model->model_slot;
        if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
            if (model->custom == NULL) {
                return;
            }
            sel_machine_disp_draw_direct(model->custom, slot, 1.0f);
        } else {
            if (model->machine >= SEL_MACHINE_NUM) {
                GAME_PANIC_AT(s_file_name, 3104, "type is invalid\n");
            }
            objput_draw_model(s_machine_model->gmas[slot].part_models[0]);
            mathutil_mtxA_push();
            car_model_pose_parts_rest(s_machine_model, s_machine_model);
            car_model_draw_parts_alpha(s_machine_model, s_machine_model, (s8)s_machine_model->model_slot, 1.0f);
            mathutil_mtx_stack_drop();
        }
        mathutil_mtxA_from_mtx(mtx);
        emblem_draw_view(s_emblem_view);
    }
    objput_set_z_mode(1, 3, 1);
}

/* Frees the champion's machine, its part models, the common machine textures and the emblem view. */
/* @orig interview 0x00004FE0 */
void interview_machine_free(void) {
    if (s_machine_model != NULL) {
        if (s_machine_model->archive != -1) {
            ArchiveFreeARC(s_machine_model->archive);
            s_machine_model->archive = -1;
        }
        car_model_unload(s_machine_model);
        alloc_free(g_main_heap, s_machine_model, s_file_name, 3134);
        s_machine_model = NULL;
    }
    if (s_machine_disp != NULL) {
        sel_machine_disp_unload(s_machine_disp);
        alloc_free(g_main_heap, s_machine_disp, s_file_name, 3139);
        s_machine_disp = NULL;
    }
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
    if (s_emblem_view != NULL) {
        emblem_hide();
        alloc_free(g_main_heap, s_emblem_view, s_file_name, 3152);
        /* port: the original leaves the pointer set (it is cleared with the module's .bss on the next load);
         * cleared here too so that nothing can use the freed view later in this run */
        s_emblem_view = NULL;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* The camera debug menu                                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* Steps the motion of pilot model `car` by `step` (wrapping around the names of its motions). */
static inline void interview_debug_step_motion(SelCar* car, s32 step) {
    s32 count = (u16)car->anim.names->count;
    s32 motion = (car->anim.index + step + count) % count;

    if (car->anim.index != motion) {
        rob_anim_set(car, &car->anim, (u16)motion);
    }
}

/* "InterviewCalc" with INTERVIEW_FLAG_CAMERA_DEBUG (rows 0..1 of the debug menu): up/down choose the row,
 * left/right (not while Y is held) change it: the clear colour, the field of view, the question and answer
 * voices, the champion's and the reporter's motion, the wait, the volumes, the talk. A plays the chosen
 * voice, restarts the motions (the answer voice follows after the wait) or starts the talk; B stops it.
 * `car` keeps the last pilot model the function worked on, as in the original: the answer voice of the
 * wait goes to it. */
/* @orig interview 0x000050F0 */
void interview_camera_debug_update(void) {
    CameraState* cam;
    SelCar* car;
    SelCarAnim* anim;
    const char* name;
    char buf[0x80];
    s16 machine;
    s32 vert;
    s32 horz;

    /* Turn on the TV overlay, logo and caption window and the camera's debug state. */
    cam = interview_camera();
    s_flags |= INTERVIEW_FLAG_TV_OVERLAY | INTERVIEW_FLAG_TV_LOGO | INTERVIEW_FLAG_CAPTION_WINDOW;
    camera_state_debug_on();
    /* Up/down selects the debug row, wrapping around 0..11. */
    if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
        vert = -1;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
        vert = 1;
    } else {
        vert = 0;
    }
    s_debug.unk_04 = 0;
    s_debug.row = (s_debug.row + (vert + 12)) % 12;
    /* Use the champion's model for the pilot file name and machine lookup. */
    car = s_robs[0];
    name = g_pilot_file_names[sel_machine_get_model((s16)car->model)];
    machine = sel_find_machine_by_model(car->model);
    /* Left/right (not while Y is held) change the value of the selected row. */
    if (!(g_pad_buttons_all.held & PAD_BUTTON_Y)) {
        if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
            horz = -1;
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
            horz = 1;
        } else {
            horz = 0;
        }
    } else {
        horz = 0;
    }

    if (horz != 0 && s_debug.row != 0) {
        /* Row 2 the clear colour, 3 the field of view (30..55), 4 the question voice, 5 the answer voice, 6.. below. */
        switch (s_debug.row) {
            case 2:
                s_debug.clear_color = (s_debug.clear_color + (horz + 4)) % 4;
                break;
            case 3:
                cam->fovy = cam->fovy + (f32)horz;
                if (cam->fovy > 55.0f) {
                    cam->fovy = 55.0f;
                }
                if (cam->fovy < 30.0f) {
                    cam->fovy = 30.0f;
                }
                break;
            case 4:
                s_debug.question = (s_debug.question + (horz + INTERVIEW_TALK_NUM)) % INTERVIEW_TALK_NUM;
                break;
            case 5:
                s_debug.answer = (s_debug.answer + (horz + INTERVIEW_TALK_NUM)) % INTERVIEW_TALK_NUM;
                break;
            /* Row 6: step the champion's motion (machine kind 1 also pilot model 2, kind 2 also models 2 and 3). */
            case 6:
                switch ((s16)sel_machine_get_kind(machine)) {
                    case 0:
                        interview_debug_step_motion(car, horz);
                        break;
                    case 1:
                        interview_debug_step_motion(car, horz);
                        car = s_robs[2];
                        interview_debug_step_motion(car, horz);
                        break;
                    case 2:
                        interview_debug_step_motion(car, horz);
                        interview_debug_step_motion(s_robs[2], horz);
                        car = s_robs[3];
                        interview_debug_step_motion(car, horz);
                        break;
                }
                break;
            /* Row 7: change the wait before the answer voice follows the motion. */
            case 7:
                s_debug.wait_frames += horz;
                if (s_debug.wait_frames < 0) {
                    s_debug.wait = 0; /* (as in the original; wait_frames itself stays negative) */
                }
                break;
            /* Row 8: change the music volume (it wraps between off and 0). */
            case 8:
                s_bgm_volume = (s16)(s_bgm_volume + horz);
                if (s_bgm_volume < INTERVIEW_VOLUME_OFF) {
                    s_bgm_volume = 0;
                }
                if (s_bgm_volume > 0) {
                    s_bgm_volume = INTERVIEW_VOLUME_OFF;
                }
                ADXT_SetOutVol(g_sound_streams->adxt[0], s_bgm_volume);
                break;
            /* Row 9: change the voice volume (it wraps between off and 0). */
            case 9:
                s_voice_volume = (s16)(s_voice_volume + horz);
                if (s_voice_volume < INTERVIEW_VOLUME_OFF) {
                    s_voice_volume = 0;
                }
                if (s_voice_volume > 0) {
                    s_voice_volume = INTERVIEW_VOLUME_OFF;
                }
                ADXT_SetOutVol(g_sound_streams->adxt[1], s_voice_volume);
                break;
            /* Row 10: step the reporter's motion. */
            case 10:
                car = s_robs[1];
                interview_debug_step_motion(car, horz);
                break;
            /* Row 11: choose the talk. */
            case 11:
                s_talk_player.index = (s16)((s_talk_player.index + (horz + INTERVIEW_TALK_NUM)) % INTERVIEW_TALK_NUM);
                break;
        }
    }
    /* Count down the wait for the answer voice (down to -1). */
    if (s_debug.wait > -1) {
        s_debug.wait--;
    }

    /* A starts the chosen debug action: a voice, a motion restart, or the talk. */
    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        /* Any A press first stops the voice stream. */
        ADXT_Stop(g_sound_streams->adxt[1]);
        switch (s_debug.row) {
            /* Row 4: the reporter's question voice (int_com_N for the first 10, else int_<pilot>_N). */
            case 4:
                car = s_robs[1];
                if (s_debug.question < 10) {
                    sprintf(buf, "int_com_%d", s_debug.question + 1);
                } else {
                    sprintf(buf, "int_%s_%d", name, s_debug.question + 1);
                }
                rob_voice_play(car, buf);
                break;
            /* Row 5: the champion's answer voice (machine kind 1 also goma_N, kind 2 also san_N and gen_N on the
             * extra models). */
            case 5:
                sprintf(buf, "%s_%d", name, s_debug.answer + 1);
                switch ((s16)sel_machine_get_kind(machine)) {
                    case 0:
                        rob_voice_play(car, buf);
                        break;
                    case 1:
                        rob_voice_play(car, buf);
                        car = s_robs[2];
                        sprintf(buf, "goma_%d", s_debug.answer + 1);
                        rob_voice_play(car, buf);
                        break;
                    case 2:
                        rob_voice_play(car, buf);
                        sprintf(buf, "san_%d", s_debug.answer + 1);
                        rob_voice_play(s_robs[2], buf);
                        car = s_robs[3];
                        sprintf(buf, "gen_%d", s_debug.answer + 1);
                        rob_voice_play(car, buf);
                        break;
                }
                break;
            /* Row 7: restart the motions and start the wait for the answer voice. */
            case 7:
                s_debug.wait = s_debug.wait_frames;
                anim = &car->anim;
                switch ((s16)sel_machine_get_kind(machine)) {
                    case 0:
                        rob_anim_set(car, anim, anim->index);
                        break;
                    case 1:
                        rob_anim_set(car, anim, anim->index);
                        car = s_robs[2];
                        rob_anim_set(car, &car->anim, car->anim.index);
                        break;
                    case 2:
                        rob_anim_set(car, anim, anim->index);
                        rob_anim_set(s_robs[2], &s_robs[2]->anim, s_robs[2]->anim.index);
                        car = s_robs[3];
                        rob_anim_set(car, &car->anim, car->anim.index);
                        break;
                }
                break;
            /* Row 11: start the talk. */
            case 11:
                interview_talk_start(&s_talk_player);
                break;
        }
    }
    /* B stops the talk. */
    if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        interview_talk_stop(&s_talk_player);
    }
    /* When the wait reaches zero, play the answer voice. */
    if (s_debug.wait == 0) {
        sprintf(buf, "%s_%d", name, s_debug.answer + 1);
        rob_voice_play(car, buf);
    }
}

/* "InterviewDisp" with INTERVIEW_FLAG_CAMERA_DEBUG (unless R is held): the rows of the camera debug menu
 * (the row under the cursor in green). */
/* @orig interview 0x000058E0 */
void interview_camera_debug_draw(void) {
    GXColor colors[3] = {{0x00, 0xFF, 0x00, 0xFF}, {0x80, 0x80, 0x80, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}};
    char display_name[0x20];
    char voice[0x80];
    CameraState* cam;
    SelCar* car;
    const char* name;
    s32 i;

    cam = interview_camera();
    if (camera_editor_is_open() != 0) {
        return;
    }
    font_print_reset();
    font_print_set_z(2.0f);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos(10.0f, 100.0f);
    car = s_robs[0];
    for (i = 0; i < 12; i++) {
        if (i < 8) {
            name = g_pilot_file_names[sel_machine_get_model((s16)car->model)];
        } else {
            name = "interviewer";
        }
        if (i == s_debug.row) {
            font_print_set_color(colors[0]);
        } else {
            font_print_set_color(colors[2]);
        }
        if (i == 0) {
            car_get_display_name(sel_find_machine_by_model(car->model), 5, display_name);
            /* "%1d位 : %s(%s) \n" */
            font_printf("%1d\x88\xCA : %s(%s) \n", i + 1, name, display_name);
        } else if (i == 1) {
            font_printf("\x83"
                        "C\x83\x93\x83^\x83r\x83\x85\x83"
                        "A\x81[\n"); /* "インタビュアー\n" */
        } else {
            switch (i) {
                case 2:
                    /* "背景 ： %s \n" */
                    font_printf("\x94w\x8Ci \x81"
                                "F %s \n",
                                s_clear_color_names[s_debug.clear_color]);
                    break;
                case 3:
                    font_printf("\x83p\x81[\x83X: %5.2f\n", cam->fovy); /* "パース: %5.2f\n" */
                    break;
                case 4:
                    sprintf(voice, "q_%s[%d]", name, s_debug.question);
                    /* "質問[%2d] ： %s \n" */
                    font_printf("\x8E\xBF\x96\xE2[%2d] \x81"
                                "F %s \n",
                                s_debug.question + 1, voice);
                    break;
                case 5:
                    sprintf(voice, "a_%s[%d]", name, s_debug.answer);
                    /* "答え[%2d] ： %s \n" */
                    font_printf("\x93\x9A\x82\xA6[%2d] \x81"
                                "F %s \n",
                                s_debug.answer + 1, voice);
                    break;
                case 6:
                    /* "モーション[%2d] ： %s " */
                    font_printf("\x83\x82\x81[\x83V\x83\x87\x83\x93[%2d] \x81"
                                "F %s ",
                                car->anim.index, mot_name_list_get(car->anim.names, car->anim.index));
                    font_print_set_color(colors[1]);
                    font_printf("[%5.1f/%5.1f][%3d]\n", car->anim.motion->frame, car->anim.motion->frame_end,
                                s_debug.wait_frames);
                    break;
                case 7:
                    /* "モーション＆声 WAIT:[%3d/%3d]\n" */
                    font_printf("\x83\x82\x81[\x83V\x83\x87\x83\x93\x81\x95\x90\xBA WAIT:[%3d/%3d]\n", s_debug.wait,
                                s_debug.wait_frames);
                    break;
                case 8:
                    font_printf("BGM   Volume:[%4d]\n", s_bgm_volume);
                    break;
                case 9:
                    font_printf("Voice Volume:[%4d]\n", s_voice_volume);
                    break;
                case 10:
                    car = s_robs[1];
                    /* "INTモーション[%2d]： %s " */
                    font_printf("INT\x83\x82\x81[\x83V\x83\x87\x83\x93[%2d]\x81"
                                "F %s ",
                                car->anim.index, mot_name_list_get(car->anim.names, car->anim.index));
                    font_print_set_color(colors[1]);
                    font_printf("[%5.1f/%5.1f][%3d]\n", car->anim.motion->frame, car->anim.motion->frame_end,
                                s_debug.wait_frames);
                    break;
                case 11:
                    font_printf("INT MAN [%2d]:%3d\n", s_talk_player.index + 1, s_talk_player.frame);
                    break;
                default:
                    font_printf("DUMMY\n");
                    break;
            }
        }
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Talks                                                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* Cuts a motion / voice name of a talk at its '<' (the dialogue files keep "<n>" after the names). */
static inline char* interview_cut_name(char* name) {
    char* p;

    for (p = name; *p != '<' && *p != '\0'; p++) {
    }
    *p = '\0';
    return name;
}

/* "InterviewCalc" while a talk plays: at the talk's frames the reporter holds the microphone out, the
 * champion plays its cues, the reporter takes the microphone back, asks, the champion answers, the
 * reporter comments and ends; the motions that wait for the previous one to end; the special scenes.
 * Without the interview (the camera debug view) the camera path runs from here. */
/* @orig interview 0x00005C24 */
void interview_talk_update(void) {
    InterviewTalkPlayer* player = &s_talk_player;
    InterviewTalk* talk = player->talk;
    InterviewTalkCue* cue;
    const char* motion;
    s16 i;

    /* Without the interview (the camera debug view) the camera path is moved from here too. */
    if (!(s_flags & INTERVIEW_FLAG_INTERVIEW)) {
        interview_camera_update(player);
    }
    if (player->frame == talk->mike_frame) {
        interview_reporter_hold_mike(player);
    }
    /* Play the champion's cues when the talk reaches their frame. */
    for (i = 0; i < INTERVIEW_TALK_CUE_NUM; i++) {
        cue = &talk->cues[i];
        if (cue->frame < 0) {
            continue;
        }
        if (cue->motion[0] == '\0') {
            motion = s_talk_motions[player->index];
        } else {
            motion = interview_cut_name(cue->motion);
        }
        if (player->frame == cue->frame) {
            interview_champion_play(motion, 1, cue->blend);
        }
    }
    /* Fire the reporter's and champion's actions at their talk frames. */
    if (player->frame == talk->mike_back_frame) {
        interview_reporter_lower_mike(player);
    }
    if (player->frame == talk->ask_frame) {
        interview_reporter_ask(player);
    }
    if (player->frame == talk->answer_frame) {
        interview_champion_answer(player);
    }
    if (player->frame == talk->comment_frame) {
        interview_reporter_comment(player);
        event_set_list(s_tasks);
        game_capture_start(1);
    }
    if (player->frame == talk->end_frame) {
        interview_reporter_end_voice(player);
    }
    /* 290 frames after the "int_50" comment the reporter blends into "INT_ADD"; his wait motion follows it. */
    if ((s_flags & INTERVIEW_FLAG_COMMENT_50) && player->frame == talk->comment_frame + 290) {
        rob_anim_blend_by_name(s_robs[1], &s_robs[1]->anim, "INT_ADD", 30.0f);
        s_reporter_wait_pending = 1;
    }
    /* Once a motion ends, play the pending reporter or champion motion. */
    if (s_champion_wait_pending == 1) {
        interview_champion_play_after("INT_WAIT", talk->wait_blend);
    }
    if (s_reporter_mike_pending != 0) {
        switch (s_pilot_kinds[s_robs[0]->model]) {
            case INTERVIEW_KIND_HIGH:
                interview_reporter_play_after("INT_MIKE_HI");
                break;
            case INTERVIEW_KIND_NORMAL:
                interview_reporter_play_after("INT_MIKE");
                break;
            case INTERVIEW_KIND_LOW:
                interview_reporter_play_after("INT_MIKE_LOW");
                break;
            case INTERVIEW_KIND_FEAR_MIN:
                interview_reporter_play_after("INT_MIKE_KOW_HI");
                break;
            case INTERVIEW_KIND_FEAR_MAX:
                interview_reporter_play_after("INT_MIKE_KOW");
                break;
        }
    }
    if (s_reporter_wait_pending != 0) {
        switch (s_pilot_kinds[s_robs[0]->model]) {
            case INTERVIEW_KIND_FEAR_MIN:
            case INTERVIEW_KIND_FEAR_MAX:
                interview_reporter_play_after("INT_WAIT_KOW");
                break;
            default:
                interview_reporter_play_after("INT_WAIT");
                break;
        }
    }
    /* Run the special scenes, then advance the talk frame. */
    interview_pilot_special_update();
    if (player->frame < 18000) {
        player->frame++;
    }
}

/* "InterviewDisp" while a talk plays: the board of answer 10 and, from 330 frames after the reporter's
 * "int_50" comment (40 after its "INT_ADD" motion) to the closing voice, the comment's picture. */
/* @orig interview 0x00005FA8 */
void interview_talk_draw(void) {
    InterviewTalk* talk = s_talk_player.talk;

    interview_board_update();
    if (s_talk_player.frame >= talk->comment_frame + 330 && (s_flags & INTERVIEW_FLAG_COMMENT_50) &&
        s_talk_player.frame < talk->end_frame) {
        tv_caption_clear();
        interview_comment_sprite_draw(320);
    }
}

/* Frees the dialogue file.
 * port: the pointer is cleared as well (the original leaves it set until the module's .bss is cleared on the next
 * load). */
/* @orig interview 0x0000602C */
void interview_talks_free(void) {
    if (s_talk_player.talks != NULL) {
        alloc_free(g_main_heap, s_talk_player.talks, s_file_name, 3799);
        s_talk_player.talks = NULL;
    }
}

/* The special scenes of single champions. */
/* @orig interview 0x00006078 */
void interview_pilot_special_update(void) {
    switch (s_robs[0]->model) {
        case INTERVIEW_PILOT_CLASH:
            interview_champion_on_machine_update();
            break;
    }
}

/* Answer 10: from the reporter's comment to the closing voice the champion's board ("_BOARD") is drawn on
 * its own, in front of a dark panel (INTERVIEW_CAR_FLAG_BOARD on the champion's model). */
/* @orig interview 0x000060B4 */
void interview_board_update(void) {
    InterviewTalk* talk = s_talk_player.talk;

    if (s_talk_player.index == 9 && s_talk_player.frame >= talk->comment_frame &&
        s_talk_player.frame < talk->end_frame) {
        s_robs[0]->flags |= INTERVIEW_CAR_FLAG_BOARD;
        interview_board_draw();
    } else {
        s_robs[0]->flags &= ~INTERVIEW_CAR_FLAG_BOARD;
    }
}

/* Draws the dark panel at the left of the screen and, in a perspective of its own, the champion's "_BOARD"
 * part model (its texture matrices scroll; pilots 30 and 31 have none). */
/* @orig interview 0x0000613C */
void interview_board_draw(void) {
    FontSprite sprite;
    SelCar* champion;
    Gma* gma;
    GmaModel* model;
    GmaTexture* textures;
    GmaTexture* tex;
    const SelCarPart* part;
    Vec pos;
    f32 k;
    u32 mtx;
    u32 j;
    s16 i;

    /* Pilots 30 and 31 have no board part; skip the panel and the model. */
    switch (s_robs[0]->model) {
        case 30:
        case 31:
            return;
    }
    /* The dark panel (alpha 0.7) at the left; wide screen uses another x and width. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 0x12);
    if (prog_is_wide_screen()) {
        sprite.x = 106.0f;
        sprite.y = 175.0f;
        sprite.z = 100.0f;
        sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
        sprite.scale_x = sprite.scale_x * (f32)(124 / (s32)bitmap_get_width(sprite.id));
        sprite.alpha = 0.7f;
        sprite.scale_y = sprite.scale_y * (f32)(137 / (s32)bitmap_get_height(sprite.id));
    } else {
        sprite.x = 37.0f;
        sprite.y = 175.0f;
        sprite.z = 100.0f;
        sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
        sprite.scale_x = sprite.scale_x * (f32)(158 / (s32)bitmap_get_width(sprite.id));
        sprite.alpha = 0.7f;
        sprite.scale_y = sprite.scale_y * (f32)(137 / (s32)bitmap_get_height(sprite.id));
    }
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
    sprite_draw(&sprite);

    /* Find the champion's _BOARD part and set up its perspective. */
    champion = s_robs[0];
    gma = champion->gmas[champion->gma_index];
    for (i = 0; i < champion->part_counts[champion->gma_index]; i++) {
        part = &champion->parts[champion->gma_index][i];
        model = avload_find_model(gma, part->name);
        if (strcmp(part->name, "_BOARD") != 0) {
            continue;
        }
        k = 0.01f / (240.0f / mathutil_tan(0x71C));
        pos = (Vec){0.0f, 0.0f, -0.01f};
        pos.x = -100.0f * k;
        objput_set_z_mode(1, 7, 1);
        prog_push_perspective();
        prog_set_perspective(10.0f, prog_get_aspect(), 0.001f, 100.0f);
        mathutil_mtxA_from_identity();
        mathutil_mtxA_translate(&pos);
        mathutil_mtxA_scale_s(0.003f);
        mathutil_mtxA_rotate_z(0x4000);
        objput_set_model_scale(0.003f);
        avdisp_use_model_mtxs(model, NULL);
        gxutil_load_mtxa();
        (void)interview_rand(&s_board_seed); /* the number is not used (as in the original) */
        objput_enable_custom_tex_mtx(0);
        textures = gma_model_textures(model);
        /* Set the texture matrices of the board's textures, then draw the model. */
        for (j = 0, tex = textures; j < model->tex_count; j++, tex++) {
            if (j == 0) {
                textures->flags |= GMA_TEX_TEX_MTX;
                textures->tev_modes |= 1u << GMA_TEX_MTX_SHIFT;
            }
            if (!(tex->flags & GMA_TEX_TEX_MTX)) {
                continue;
            }
            if (j == 2) {
                tex->tev_modes |= 1u << GMA_TEX_MTX_SHIFT;
            }
            mtx = tex->tev_modes >> GMA_TEX_MTX_SHIFT;
            if (j == 1) {
                champion->tex_scroll[mtx & GMA_TEX_MTX_MASK] += interview_rand(&g_rand_seed) % 2 + 18;
            } else {
                champion->tex_scroll[mtx & GMA_TEX_MTX_MASK] += interview_rand(&g_rand_seed) % 2 + 30;
            }
            objput_set_tex_translate((s32)(mtx & GMA_TEX_MTX_MASK), 0.0f, 0.5f);
        }
        objput_enable_custom_tex_mtx(1);
        objput_enable_custom_tex_mtx(1);
        objput_draw_model(model);
        objput_enable_custom_tex_mtx(0);
        textures->flags &= ~GMA_TEX_TEX_MTX;
        textures->tev_modes &= ~(1u << GMA_TEX_MTX_SHIFT);
        prog_pop_perspective();
        objput_set_z_mode(1, 3, 1);
    }
}

/* Pilot 28, answer 12: from the answer on the champion stands on its machine (drawn at 2.3 times its
 * size); else everything is in its place. */
/* @orig interview 0x000065F4 */
void interview_champion_on_machine_update(void) {
    InterviewTalkPlayer* player = &s_talk_player;
    InterviewTalk* talk = player->talk;
    Vec pos;

    if (player->index == 11) {
        s_machine_scale = 2.3f;
        if (player->frame >= talk->answer_frame) {
            pos.x = -4.0f;
            pos.y = -1.8f;
            pos.z = -21.13f;
            s_robs[0]->pos = pos;
            s_robs[0]->rot_y = 0x3000;
        }
    } else {
        pos.x = 0.0f;
        pos.y = 0.0f;
        s_machine_scale = 1.0f;
        pos.z = 0.0f;
        s_robs[0]->pos = pos;
        s_robs[0]->rot_y = 0;
    }
}

/* The reporter holds the microphone out, at the champion's height (s_pilot_kinds); once that motion has
 * ended interview_talk_update keeps it there ("INT_MIKE*"). */
/* @orig interview 0x000066C0 */
void interview_reporter_hold_mike(InterviewTalkPlayer* player) {
    SelCar* reporter = s_robs[1];

    (void)player;
    switch (s_pilot_kinds[s_robs[0]->model]) {
        case INTERVIEW_KIND_HIGH:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_WAIT_MIKE_HI", 30.0f);
            break;
        case INTERVIEW_KIND_NORMAL:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_WAIT_MIKE", 30.0f);
            break;
        case INTERVIEW_KIND_LOW:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_WAIT_MIKE_LOW", 30.0f);
            break;
        case INTERVIEW_KIND_FEAR_MIN:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_WAIT_MIKE_KOW_HI", 30.0f);
            break;
        case INTERVIEW_KIND_FEAR_MAX:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_WAIT_MIKE_KOW", 30.0f);
            break;
    }
    s_reporter_mike_pending = 1;
}

/* Once the reporter's motion has ended: plays `motion`, nothing is pending any more. */
/* @orig interview 0x000067C4 */
void interview_reporter_play_after(const char* motion) {
    SelCar* reporter = s_robs[1];

    if (reporter->anim.motion->frame == reporter->anim.motion->frame_end) {
        rob_anim_blend_by_name(reporter, &reporter->anim, motion, 30.0f);
        if (s_reporter_mike_pending != 0) {
            s_reporter_mike_pending = 0;
        }
        if (s_reporter_wait_pending != 0) {
            s_reporter_wait_pending = 0;
        }
    }
}

/* The champion (with its extra models) plays `motion`, in place; `then_wait`: back to "INT_WAIT" once it
 * has ended. */
/* @orig interview 0x00006848 */
void interview_champion_play(const char* motion, u8 then_wait, f32 blend) {
    SelCar* champion = s_robs[0];
    s16 machine = sel_find_machine_by_model(champion->model);

    s_champion_wait_pending = then_wait;
    switch ((s16)sel_machine_get_kind(machine)) {
        case 0:
            rob_anim_blend_by_name(champion, &champion->anim, motion, blend);
            champion->pos.x = 0.0f;
            champion->pos.y = 0.0f;
            champion->pos.z = 0.0f;
            break;
        case 1:
            rob_anim_blend_by_name(champion, &champion->anim, motion, blend);
            rob_anim_blend_by_name(s_robs[2], &s_robs[2]->anim, motion, blend);
            champion->pos.x = 0.0f;
            champion->pos.y = 0.0f;
            champion->pos.z = 0.0f;
            s_robs[2]->pos.x = 0.0f;
            s_robs[2]->pos.y = 0.0f;
            s_robs[2]->pos.z = 0.0f;
            break;
        case 2:
            rob_anim_blend_by_name(champion, &champion->anim, motion, blend);
            rob_anim_blend_by_name(s_robs[2], &s_robs[2]->anim, motion, blend);
            rob_anim_blend_by_name(s_robs[3], &s_robs[3]->anim, motion, blend);
            champion->pos.x = 0.0f;
            champion->pos.y = 0.0f;
            champion->pos.z = 0.0f;
            s_robs[2]->pos.x = 0.0f;
            s_robs[2]->pos.y = 0.0f;
            s_robs[2]->pos.z = 0.0f;
            s_robs[3]->pos.x = 0.0f;
            s_robs[3]->pos.y = 0.0f;
            s_robs[3]->pos.z = 0.0f;
            break;
    }
}

/* Once the champion's motion has ended: plays `motion` (the champion itself with 30 blend frames when it
 * has extra models). */
/* @orig interview 0x000069EC */
void interview_champion_play_after(const char* motion, f32 blend) {
    SelCar* champion = s_robs[0];

    if (champion->anim.motion->frame != champion->anim.motion->frame_end) {
        return;
    }
    switch ((s16)sel_machine_get_kind(sel_find_machine_by_model(champion->model))) {
        case 0:
            rob_anim_blend_by_name(champion, &champion->anim, motion, blend);
            break;
        case 1:
            rob_anim_blend_by_name(champion, &champion->anim, motion, 30.0f);
            rob_anim_blend_by_name(s_robs[2], &s_robs[2]->anim, motion, blend);
            break;
        case 2:
            rob_anim_blend_by_name(champion, &champion->anim, motion, 30.0f);
            rob_anim_blend_by_name(s_robs[2], &s_robs[2]->anim, motion, blend);
            rob_anim_blend_by_name(s_robs[3], &s_robs[3]->anim, motion, blend);
            break;
    }
    s_champion_wait_pending = 0;
}

/* The reporter takes the microphone back; then back to the waiting motion. */
/* @orig interview 0x00006B2C */
void interview_reporter_lower_mike(InterviewTalkPlayer* player) {
    SelCar* reporter = s_robs[1];

    (void)player;
    switch (s_pilot_kinds[s_robs[0]->model]) {
        case INTERVIEW_KIND_HIGH:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_MIKE_HI_WAIT", 30.0f);
            break;
        case INTERVIEW_KIND_NORMAL:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_MIKE_WAIT", 30.0f);
            break;
        case INTERVIEW_KIND_LOW:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_MIKE_LOW_WAIT", 30.0f);
            break;
        case INTERVIEW_KIND_FEAR_MIN:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_MIKE_KOW_HI_WAIT", 30.0f);
            break;
        case INTERVIEW_KIND_FEAR_MAX:
            rob_anim_blend_by_name(reporter, &reporter->anim, "INT_MIKE_KOW_WAIT", 30.0f);
            break;
    }
    s_reporter_wait_pending = 1;
}

/* The reporter asks the question: questions 1..10 have common voices ("int_com_<n>", "int_com2_<n>" when
 * scared), the others one per champion ("int_<pilot>_<n>"). */
/* @orig interview 0x00006C30 */
void interview_reporter_ask(InterviewTalkPlayer* player) {
    char buf[0x80];
    const char* name = g_pilot_file_names[sel_machine_get_model((s16)s_robs[0]->model)];

    if (player->index < 10) {
        switch (s_pilot_kinds[s_robs[0]->model]) {
            case INTERVIEW_KIND_FEAR_MAX:
            case INTERVIEW_KIND_FEAR_MIN:
                sprintf(buf, "int_com2_%d", player->index + 1);
                break;
            default:
                sprintf(buf, "int_com_%d", player->index + 1);
                break;
        }
    } else {
        sprintf(buf, "int_%s_%d", name, player->index + 1);
    }
    rob_voice_play(s_robs[1], buf);
    s_voice_volume = -20;
    g_sound_bgm_flags &= ~0x2Cu;
    ADXT_SetOutVol(g_sound_streams->adxt[1], -20);
}

/* The champion answers ("<pilot>_<n>"; the extra models "san_<n>" / "gen_<n>" or "goma_<n>") at the
 * machine's voice volume. */
/* @orig interview 0x00006D60 */
void interview_champion_answer(InterviewTalkPlayer* player) {
    char buf[0x80];
    SelCar* car;
    s16 machine = sel_find_machine_by_model(s_robs[0]->model);
    const char* name = g_pilot_file_names[sel_machine_get_model((s16)s_robs[0]->model)];

    car = s_robs[0];
    sprintf(buf, "%s_%d", name, player->index + 1);
    switch ((s16)sel_machine_get_kind(machine)) {
        case 0:
            rob_voice_play(car, buf);
            break;
        case 1:
            rob_voice_play(car, buf);
            car = s_robs[2];
            sprintf(buf, "goma_%d", player->index + 1);
            rob_voice_play(car, buf);
            break;
        case 2:
            rob_voice_play(car, buf);
            car = s_robs[2];
            sprintf(buf, "san_%d", player->index + 1);
            rob_voice_play(car, buf);
            car = s_robs[3];
            sprintf(buf, "gen_%d", player->index + 1);
            rob_voice_play(car, buf);
            break;
    }
    s_voice_volume = s_machine_voice_volumes[machine];
    g_sound_bgm_flags &= ~0x2Cu;
    ADXT_SetOutVol(g_sound_streams->adxt[1], s_voice_volume);
}

/* The reporter's comment after the answer (the voice named by the talk; "int_50" brings its picture and
 * the "INT_ADD" motion, INTERVIEW_FLAG_COMMENT_50). */
/* @orig interview 0x00006F30 */
void interview_reporter_comment(InterviewTalkPlayer* player) {
    InterviewTalk* talk = player->talk;
    const char* voice;

    if (talk->comment[0] == '\0') {
        voice = "";
    } else {
        voice = interview_cut_name(talk->comment);
    }
    rob_voice_play(s_robs[1], voice);
    if (strcmp(voice, "int_50") == 0) {
        s_flags |= INTERVIEW_FLAG_COMMENT_50;
    } else {
        s_flags &= ~INTERVIEW_FLAG_COMMENT_50;
    }
    s_voice_volume = -20;
    g_sound_bgm_flags &= ~0x2Cu;
    ADXT_SetOutVol(g_sound_streams->adxt[1], -20);
}

/* The reporter's closing voice of the talk. */
/* @orig interview 0x00007020 */
void interview_reporter_end_voice(InterviewTalkPlayer* player) {
    InterviewTalk* talk = player->talk;
    const char* voice;

    if (talk->end_voice[0] == '\0') {
        voice = "";
    } else {
        voice = interview_cut_name(talk->end_voice);
    }
    rob_voice_play(s_robs[1], voice);
}

/* Starts talk `player->index`: its camera path and captions; nothing pending; new headlines for the
 * reporter's ticker. */
/* @orig interview 0x00007098 */
void interview_talk_start(InterviewTalkPlayer* player) {
    s32 topic_a;
    s32 topic_b;
    s32 topic_c;

    player->frame = 0;
    player->flags &= ~INTERVIEW_TALK_FLAG_00000001;
    player->flags = INTERVIEW_TALK_FLAG_PLAYING;
    player->talk = &player->talks[player->index];
    interview_camera_start(player);
    tv_caption_start(player->talk);
    s_champion_wait_pending = 0;
    s_reporter_mike_pending = 0;
    s_reporter_wait_pending = 0;
    topic_a = interview_rand(&g_rand_seed);
    topic_b = interview_rand(&g_rand_seed);
    topic_c = interview_rand(&g_rand_seed);
    s_topics[0] = (u8)(topic_a % 6);
    s_topics[1] = (u8)(topic_b % 5);
    s_topics[2] = (u8)(topic_c % 5);
}

/* Stops the talk. */
/* @orig interview 0x000071C0 */
void interview_talk_stop(InterviewTalkPlayer* player) {
    player->flags &= ~INTERVIEW_TALK_FLAG_PLAYING;
    player->flags &= INTERVIEW_TALK_FLAG_00000001;
}

/* "mot_light_calc": the scene's light (direction s_light_dir, white) for the pilot models. */
/* @orig interview 0x000071DC */
void interview_light_calc_task(void* arg) {
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};

    (void)arg;
    light_add_spec(&s_light_dir);
    GXInitLightPos(&s_light_obj, s_light_dir.x, s_light_dir.y, s_light_dir.z);
    GXInitLightDir(&s_light_obj, s_light_dir.x, s_light_dir.y, s_light_dir.z);
    GXInitLightSpot(&s_light_obj, 0.0f, GX_SP_OFF);
    GXInitLightColor(&s_light_obj, white);
    GXInitLightDistAttn(&s_light_obj, 0.0f, 0.0f, GX_DA_OFF);
    light_add_obj(&s_light_obj, 1);
    light_create_set(1);
}

/* "mot_light_disp" */
/* @orig interview 0x000072BC */
void interview_light_disp_task(void* arg) { (void)arg; }

/* port: one talk of a dialogue file (INTERVIEW_TALK_FILE_SIZE big-endian bytes; the text is an offset
 * into the file, `file`) as a native InterviewTalk. */
static void interview_talk_parse(InterviewTalk* talk, const u8* src, const char* file) {
    const u8* cue;
    s32 i;

    talk->number = read_be_s16(src + 0x00);
    talk->ask_frame = read_be_s16(src + 0x02);
    talk->mike_frame = read_be_s16(src + 0x04);
    talk->answer_frame = read_be_s16(src + 0x06);
    for (i = 0; i < INTERVIEW_TALK_CUE_NUM; i++) {
        cue = src + 0x08 + i * 0x18;
        talk->cues[i].frame = read_be_s16(cue + 0x00);
        memcpy(talk->cues[i].motion, cue + 0x02, sizeof(talk->cues[i].motion));
        talk->cues[i].blend = read_be_f32(cue + 0x14);
    }
    talk->wait_blend = read_be_f32(src + 0x80);
    talk->comment_frame = read_be_s16(src + 0x84);
    memcpy(talk->comment, src + 0x86, sizeof(talk->comment));
    talk->mike_back_frame = read_be_s16(src + 0x96);
    talk->end_frame = read_be_s16(src + 0x98);
    memcpy(talk->end_voice, src + 0x9A, sizeof(talk->end_voice));
    talk->unused_0AC = read_be_f32(src + 0xAC);
    talk->unused_0B0 = read_be_f32(src + 0xB0);
    memcpy(talk->question, src + 0xB4, sizeof(talk->question));
    talk->text = file + read_be_u32(src + 0x134);
}

/* Loads the dialogue file of pilot `pilot` in the language of the texts ("dlg/<pilot>_int[_e|_g|_f|_s|_i].bin";
 * "dlg/falcon_int.bin" when there is none): INTERVIEW_TALK_NUM talks whose texts follow them in the file.
 * port: the console relocates the text offsets inside the loaded file; natively the talks are parsed into
 * native InterviewTalks at the start of the block, the file's bytes (the texts) follow them. */
/* @orig interview 0x000072C0 */
InterviewTalk* interview_talks_load(s16 pilot) {
    LoadFile file;
    char path[0x84];
    InterviewTalk* talks;
    const char* name;
    u8* raw;
    u32 size;
    s32 i;

    avfile_change_dir("dlg");
    name = g_pilot_file_names[sel_machine_get_model(pilot)];
    path[0] = '\0'; /* port: the original leaves the path unset for a language out of range */
    switch (s_language) {
        case 5:
            sprintf(path, "%s_int.bin", name);
            break;
        case 0:
            sprintf(path, "%s_int_e.bin", name);
            break;
        case 1:
            sprintf(path, "%s_int_g.bin", name);
            break;
        case 2:
            sprintf(path, "%s_int_f.bin", name);
            break;
        case 3:
            sprintf(path, "%s_int_s.bin", name);
            break;
        case 4:
            sprintf(path, "%s_int_i.bin", name);
            break;
    }
    if (!load_open(path, &file)) {
        load_open("falcon_int.bin", &file);
    }
    size = (load_get_length(&file) + 0x1F) & ~0x1Fu;
    /* port: the console allocates `size` bytes */
    talks = alloc_calloc(g_main_heap, (u32)(sizeof(InterviewTalk) * INTERVIEW_TALK_NUM) + size, s_file_name, 4495);
    raw = (u8*)(talks + INTERVIEW_TALK_NUM);
    load_read(&file, raw, (s32)size, 0);
    load_close(&file);
    for (i = 0; i < INTERVIEW_TALK_NUM; i++) {
        interview_talk_parse(&talks[i], raw + i * INTERVIEW_TALK_FILE_SIZE, (const char*)raw);
    }
    avfile_change_dir("..");
    return talks;
}

/* ---------------------------------------------------------------------------------------------- */
/* The camera paths                                                                               */
/* ---------------------------------------------------------------------------------------------- */

/* The keys of the camera path `camera` follows: the opening and the closing of the interview have their
 * own paths; else the path of the champion (camera->pilot) for the talk (camera->path). */
static inline const InterviewCamKey* interview_camera_path(const InterviewCamera* camera) {
    if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_state < 5) {
        return s_cam_keys_intro;
    }
    if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_state >= 9) {
        return s_cam_keys_outro;
    }
    return s_cam_paths[camera->pilot][camera->path];
}

/* Key `key` of the camera's path; an empty path (first key with frames == -1) is replaced by the default
 * path (s_cam_default_path tells which one is used). */
static inline const InterviewCamKey* interview_camera_key(const InterviewCamera* camera, s32 key) {
    const InterviewCamKey* keys = interview_camera_path(camera);

    if (keys == NULL) {
        return NULL;
    }
    if (keys[0].frames == -1) {
        s_cam_default_path = 1;
        keys = s_cam_path_default;
    } else {
        s_cam_default_path = 0;
    }
    return &keys[key];
}

/* Starts the camera path of talk `player->index` for the champion's model. */
/* @orig interview 0x000074C0 */
void interview_camera_start(InterviewTalkPlayer* player) {
    InterviewCamera* camera = &player->camera;

    camera->key = 0;
    camera->path = player->index;
    camera->pilot = (s16)s_robs[0]->model;
    interview_camera_start_key(camera);
}

/* Every frame of a talk: the next key starts when the current one has run its frames (or at its own
 * frame); the camera moves (not while the question menu is up). When the path has ended an answer ends
 * (state 6 -> 7). */
/* @orig interview 0x0000750C */
void interview_camera_update(InterviewTalkPlayer* player) {
    InterviewCamera* camera;
    const InterviewCamKey* next;

    if (s_camera_paused != 0) {
        return;
    }
    camera = &player->camera;
    (void)interview_camera_key(camera, camera->key); /* only sets s_cam_default_path (as in the original) */
    next = interview_camera_key(camera, camera->key + 1);
    if (next->from.frame == 0) {
        if (camera->frames_left == 0) {
            camera->key++;
            interview_camera_start_key(camera);
        }
    } else if (next->from.frame == (u32)player->frame) {
        camera->key++;
        interview_camera_start_key(camera);
    }
    if (camera->frames_left >= 0) {
        if ((u16)(s_state - 4) <= 1) {
            return;
        }
        interview_camera_move(camera);
        camera->frames_left--;
    } else if (s_state == 6) {
        s_state = 7;
    }
}

/* Starts key camera->key: the camera jumps to its start; its length is the key's frames (until the next
 * key's frame when that has one). On the default path keys 1 and 3 last until the champion's first cue or
 * answer, and until the reporter takes the microphone back or comments. */
/* @orig interview 0x00007728 */
void interview_camera_start_key(InterviewCamera* camera) {
    InterviewTalk* talk = s_talk_player.talk;
    const InterviewCamKey* key = interview_camera_key(camera, camera->key);
    const InterviewCamKey* next = interview_camera_key(camera, camera->key + 1);
    InterviewCamPose pose;
    Vec eye;

    camera->start_eye = key->from.eye;
    camera->ease_t = 0.0f;
    camera->ease_speed = 0.0f;
    pose = key->from;
    eye = key->from.eye;
    /* (the original reads the next key before testing it for NULL; the path table has no NULL entries) */
    if (next->from.frame != 0 && key->frames >= 0 && next != NULL) {
        camera->frames_left = (s16)(next->from.frame - key->from.frame);
    } else {
        camera->frames_left = (s16)key->frames;
        if (s_cam_default_path != 0) {
            switch (camera->key) {
                case 1:
                    if (talk->cues[0].frame < 0) {
                        camera->frames_left = (s16)(talk->answer_frame - s_talk_player.frame);
                    } else {
                        camera->frames_left = (s16)(talk->cues[0].frame - s_talk_player.frame);
                    }
                    if (camera->frames_left < 0) {
                        camera->frames_left = (s16)key->frames;
                    }
                    break;
                case 3:
                    if (talk->cues[0].frame < 0) {
                        camera->frames_left = (s16)(talk->comment_frame - s_talk_player.frame);
                    } else {
                        camera->frames_left = (s16)(talk->mike_back_frame - s_talk_player.frame);
                    }
                    if (camera->frames_left < 0) {
                        camera->frames_left = (s16)key->frames;
                    }
                    break;
            }
        }
    }
    camera->frames = camera->frames_left;
    camera->eye = eye;
    camera->at = pose.at;
    camera->roll = pose.roll;
    camera->fovy = pose.fovy;
}

/* Moves the camera along the current key (INTERVIEW_CAM_*) and hands it to the camera of the menu
 * modules; during the reporter's introduction (keys 2.. of the opening) the camera stays in front of the
 * reporter. */
/* @orig interview 0x00007A74 */
void interview_camera_move(InterviewCamera* camera) {
    const InterviewCamKey* key = interview_camera_key(camera, camera->key);
    InterviewCamPose from = key->from;
    InterviewCamPose to = key->to;
    CameraState* cam;
    SelCar* reporter;
    f32 accel;
    f32 t;
    s32 frames;

    if (camera->frames_left <= 0) {
        return;
    }
    switch (key->interp) {
        case INTERVIEW_CAM_LINEAR:
            t = (f32)(1.0 - (f32)camera->frames_left / (f32)camera->frames);
            mathutil_vec_lerp(t, &from.eye, &to.eye, &camera->eye);
            mathutil_vec_lerp(t, &from.at, &to.at, &camera->at);
            camera->fovy = from.fovy + t * (to.fovy - from.fovy);
            camera->roll = (s16)(from.roll + (s16)(s32)(t * (f32)(to.roll - from.roll)));
            break;
        case INTERVIEW_CAM_EASE:
            frames = camera->frames;
            accel = 1.0f / (f32)((u32)(frames * frames) >> 2);
            if ((f32)(u32)(s32)camera->frames_left < (f32)(u32)frames * 0.5f) {
                camera->ease_speed = camera->ease_speed - accel;
            } else {
                camera->ease_speed = camera->ease_speed + accel;
            }
            camera->ease_t = camera->ease_t + camera->ease_speed;
            camera->ease_t = interview_clamp(camera->ease_t, 0.0f, 1.0f);
            t = camera->ease_t;
            mathutil_vec_lerp(t, &from.eye, &to.eye, &camera->eye);
            mathutil_vec_lerp(t, &from.at, &to.at, &camera->at);
            camera->fovy = from.fovy + t * (to.fovy - from.fovy);
            camera->roll = (s16)(from.roll + (s16)(s32)(t * (f32)(to.roll - from.roll)));
            break;
        case INTERVIEW_CAM_APPROACH:
            mathutil_vec_lerp(key->rate, &camera->eye, &to.eye, &camera->eye);
            mathutil_vec_lerp(key->rate, &camera->at, &to.at, &camera->at);
            camera->fovy = camera->fovy + key->rate * (to.fovy - camera->fovy);
            camera->roll = (s16)(camera->roll + (s32)(key->rate * (f32)(to.roll - camera->roll)));
            break;
    }
    mathutil_mtxA_from_translate_xyz(0.0f, 0.0f, 0.0f);
    mathutil_mtxA_tf_point(&camera->eye, &camera->view_eye);
    mathutil_mtxA_tf_point(&camera->at, &camera->view_at);
    cam = interview_camera();
    cam->eye = camera->view_eye;
    cam->at = camera->view_at;
    cam->roll = camera->roll;
    cam->fovy = camera->fovy;
    if ((s_flags & INTERVIEW_FLAG_INTERVIEW) && s_state < 5 && camera->key >= 2) {
        reporter = s_robs[1];
        cam->eye.x = reporter->pos.x;
        cam->eye.z = reporter->pos.z - 1.0f;
        cam->at.x = reporter->pos.x;
    }
}

/* The camera of the scene before the first talk: in front of the champion at its eye height. */
/* @orig interview 0x00007F94 */
void interview_camera_init(void) {
    CameraState* cam = interview_camera();
    Vec eye = {0.0f, 0.85f, 0.0f};
    Vec at = {0.0f, 0.85f, 0.0f};

    eye.z = -1.2f;
    cam->eye = eye;
    cam->at = at;
    cam->roll = 0;
    cam->fovy = 30.0f;
    camera_state_set_marker(0.5f, 0.02f);
}

/* ---------------------------------------------------------------------------------------------- */
/* 2D overlays                                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* "InterviewDisp": the caption window of an answer, the TV overlay, the reporter's caption during his
 * introduction; in the closing the end logo, the outro picture and the Diamond cup / Master class unlock
 * notices with their fades. */
/* @orig interview 0x0000802C */
void interview_overlay_draw(void) {
    f32 alpha;
    u8 notice_active;

    if (s_flags & INTERVIEW_FLAG_CAPTION_WINDOW) {
        interview_caption_window_draw(320.0f, 413.0f, 640.0f, 94.0f);
    }
    if (s_flags & INTERVIEW_FLAG_TV_OVERLAY) {
        interview_tv_overlay_draw();
    }
    if (s_flags & INTERVIEW_FLAG_REPORTER_CAPTION) {
        interview_reporter_caption_draw();
        interview_caption_window_draw(320.0f, 373.0f, 640.0f, 67.0f);
    }
    if (s_outro_frame >= s_state_frames[10]) {
        alpha = interview_clamp(1.0f - (f32)(s_state_frames[10] + 120 - s_outro_frame) / 120.0f, 0.0f, 1.0f);
        if (s_outro_frame >= s_state_frames[12] && s_class != INTERVIEW_CLASS_MASTER) {
            alpha = interview_clamp((f32)(s_state_frames[12] + 30 - s_outro_frame) / 30.0f, 0.0f, 1.0f);
        }
        interview_end_logo_draw(alpha);
    }
    if (s_outro_frame >= s_state_frames[12] && s_class != INTERVIEW_CLASS_MASTER) {
        alpha = interview_clamp(1.0f - (f32)(s_state_frames[12] + 30 - s_outro_frame) / 30.0f, 0.0f, 1.0f);
        if (s_outro_frame >= s_state_frames[14] && (s_diamond_cup_notice != 0 || s_master_class_notice != 0)) {
            alpha = interview_clamp((f32)(s_state_frames[14] + 30 - s_outro_frame) / 30.0f, 0.0f, 1.0f);
        }
        interview_outro_sprite_draw(alpha);
    } else {
        s_outro_scale = 0.0f;
    }
    if (s_outro_frame >= s_state_frames[14] && s_diamond_cup_notice != 0) {
        notice_active = g_game_unlock_notice.active;
        if (s_outro_frame >= s_state_frames[15]) {
            s_unlock_notice = 0;
        } else {
            s_diamond_notice_alpha =
                interview_clamp(1.0f - (f32)(s_state_frames[14] + 30 - s_outro_frame) / 30.0f, 0.0f, 1.0f);
        }
        if (notice_active != 0) {
            s_diamond_notice_alpha = interview_clamp(s_diamond_notice_alpha - 0.04f, 0.0f, 1.0f);
        }
        interview_diamond_cup_notice_draw(s_diamond_notice_alpha);
    }
    if (s_outro_frame >= s_state_frames[14] && s_master_class_notice != 0 && s_diamond_cup_notice == 0) {
        notice_active = g_game_unlock_notice.active;
        if (s_outro_frame >= s_state_frames[15]) {
            s_unlock_notice = 0;
        } else {
            s_master_notice_alpha =
                interview_clamp(1.0f - (f32)(s_state_frames[14] + 30 - s_outro_frame) / 30.0f, 0.0f, 1.0f);
        }
        if (notice_active != 0) {
            s_master_notice_alpha = interview_clamp(s_master_notice_alpha - 0.04f, 0.0f, 1.0f);
        }
        interview_master_class_notice_draw(s_master_notice_alpha);
    }
}

/* The closing's picture (BITMAP 4 of the module) and, from frame 20 after the end of the closing's
 * camera, its zooming emblem (BITMAP 6) twice: white at twice and orange at three times the growing
 * s_outro_scale, fading while they overshoot. */
/* @orig interview 0x0000849C */
void interview_outro_sprite_draw(f32 alpha) {
    FontSprite sprite;
    f32 scale;

    s_outro_scale = (f32)(s_outro_scale + 0.02 * (2.0f - s_outro_scale));
    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 20.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 4);
    sprite.flags = INTERVIEW_SPRITE_CENTERED;
    sprite.alpha = alpha;
    sprite_put(&sprite);

    sprite.z = 10.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 6);
    if (s_outro_frame > s_state_frames[12] + 20) {
        scale = 2.0f * s_outro_scale;
        sprite.scale_x = scale;
        sprite.scale_y = scale;
        if (scale > 2.0f) {
            sprite.scale_y = interview_clamp(2.0f - (scale - 2.0f), 0.0f, 2.0f);
        }
    } else {
        sprite.scale_x = 0.0f;
        sprite.scale_y = 0.0f;
    }
    sprite.alpha = sprite.scale_y * 0.5f;
    sprite_put(&sprite);

    sprite.z = 30.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 6);
    sprite.color = (GXColor){0xFF, 0xC8, 0x00, 0xFF};
    if (s_outro_frame > s_state_frames[12] + 20) {
        scale = 3.0f * s_outro_scale;
        sprite.scale_x = scale;
        sprite.scale_y = scale;
        if (scale > 3.0f) {
            sprite.scale_y = interview_clamp(3.0f - (scale - 3.0f), 0.0f, 3.0f);
        }
    } else {
        sprite.scale_x = 0.0f;
        sprite.scale_y = 0.0f;
    }
    sprite.alpha = sprite.scale_y / 3.0f;
    sprite_put(&sprite);
}

/* The window behind the captions (when the captions are on): centred at (x, y), width x height. */
/* @orig interview 0x000086C4 */
void interview_caption_window_draw(f32 x, f32 y, f32 width, f32 height) {
    FontSprite sprite;

    if (progress_get_captions() == 0) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 8);
    sprite.x = x;
    sprite.y = y;
    sprite.z = 3.0f;
    sprite.flags = INTERVIEW_SPRITE_CENTERED;
    sprite.alpha = 1.0f;
    sprite_put_frame_ex(&sprite, width, height, 0.0f, 0.0f, 3.0f, 3.0f);
}

/* The logo at the bottom right in the closing (not while the memory card is busy). */
/* @orig interview 0x000087C0 */
void interview_end_logo_draw(f32 alpha) {
    FontSprite sprite;

    if (memcard_get_busy()) {
        return;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 3);
    sprite.x = 312.0f;
    sprite.y = 404.0f;
    sprite.z = 3.0f;
    sprite.alpha = alpha;
    sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
}

/* The Diamond cup unlock notice: the cup with its glow, "CONGRATULATIONS!! / YOU GOT / DIAMOND CUP!!"
 * (and "MASTER CLASS!!" when that was unlocked too; then everything sits 22 pixels higher). */
/* @orig interview 0x00008870 */
void interview_diamond_cup_notice_draw(f32 alpha) {
    FontSprite sprite;
    f32 y;

    if (s_master_class_notice != 0) {
        y = -22.0f;
    } else {
        y = 0.0f;
    }
    sprite_push_wide();
    sprite_set_wide_center(320);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_SELGF, 5);
    sprite.x = 320.0f;
    sprite.y = 238.0f + y;
    sprite.z = 3.0f;
    sprite.scale_x = 1.0f;
    sprite.scale_y = 1.0f;
    sprite.alpha = alpha;
    sprite.flags = INTERVIEW_SPRITE_CENTERED;
    sprite_put(&sprite);
    sel_disp_cup_glow_ex(4, (s32)sprite.x, (s32)sprite.y, 2, 1.0f, alpha);
    sprite_pop_wide();

    font_print_reset();
    font_print_set_font(6);
    font_print_add_flags(0xC0000000u);
    font_print_set_align(1);
    font_print_set_space_scale(0.5f);
    font_print_set_scale(1.4f, 1.4f);
    font_print_set_pos(320.0f, 146.0f + y);
    font_print_set_alpha(alpha);
    font_printf("%s", s_congrats_texts[g_language]);
    y = 303.0f + y;
    font_print_set_pos(320.0f, y);
    font_print_set_scale(1.2f, 1.2f);
    font_printf("%s", s_you_got_texts[g_language]);
    font_print_set_pos(320.0f, y);
    font_print_set_scale(1.2f, 1.2f);
    if (s_master_class_notice != 0) {
        font_print_set_pos(320.0f, 308.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s!!\n", s_cup_names[s_language][4]);
        font_print_set_pos(320.0f, 340.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s!!", s_class_names[s_language][3]);
    } else {
        font_print_set_pos(320.0f, 330.0f);
        font_print_set_scale(1.5f, 1.5f);
        font_printf("%s!!\n", s_cup_names[s_language][4]);
    }
}

/* The Master class unlock notice: "CONGRATULATIONS!! / YOU GOT / MASTER CLASS!!". */
/* @orig interview 0x00008B44 */
void interview_master_class_notice_draw(f32 alpha) {
    font_print_reset();
    font_print_set_font(6);
    font_print_add_flags(0xC0000000u);
    font_print_set_align(1);
    font_print_set_space_scale(0.5f);
    font_print_set_scale(1.4f, 1.4f);
    font_print_set_pos(320.0f, 185.0f);
    font_print_set_alpha(alpha);
    font_printf("%s", s_congrats_texts[g_language]);
    font_print_set_pos(320.0f, 242.0f);
    font_print_set_scale(1.2f, 1.2f);
    font_printf("%s", s_you_got_texts[g_language]);
    font_print_set_pos(320.0f, 270.0f);
    font_print_set_scale(1.5f, 1.5f);
    font_printf("%s!!", s_class_names[s_language][3]);
}

/* The picture of the reporter's "int_50" comment, centred on x. */
/* @orig interview 0x00008C7C */
void interview_comment_sprite_draw(s16 x) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 0);
    sprite.y = 412.0f;
    sprite.x = (f32)x;
    sprite.z = 2.0f;
    sprite.scale_x = 1.0f;
    sprite.scale_y = 1.0f;
    sprite.flags = INTERVIEW_SPRITE_CENTERED;
    sprite_put(&sprite);
}

/* The F-ZERO TV overlay: the screen frame (BITMAP 7, drawn as the second texture of the bar, BITMAP 2),
 * the channel mark (BITMAP 1) and the date. */
/* @orig interview 0x00008D28 */
void interview_tv_overlay_draw(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 7);
    sprite_put_secondary(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 2);
    sprite.x = 0.0f;
    sprite.y = 24.0f;
    sprite.z = 5.0f;
    sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
    sprite_use_secondary(&sprite);
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 1);
    sprite.x = 25.0f;
    sprite.y = 26.0f;
    sprite.z = 3.0f;
    sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
    sprite_put(&sprite);
    interview_date_draw(28, 64);
}

/* The date and time of the console clock at (x, y): "<month>/<day> AM|PM<hour>:<minute>". */
/* @orig interview 0x00008E68 */
void interview_date_draw(s16 x, s16 y) {
    OSCalendarTime td;

    OSTicksToCalendarTime(OSGetTime(), &td);
    font_print_reset();
    font_print_set_font(6);
    font_print_add_flags(0x80000000u);
    font_print_set_z(2.0f);
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_shadow();
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_space_scale(0.5f);
    if (td.hour < 12) {
        font_printf("%d/%d AM%d:%02d", td.mon + 1, td.mday, (s16)td.hour, td.min);
    } else {
        font_printf("%d/%d PM%d:%02d", td.mon + 1, td.mday, (s16)(td.hour - 12), td.min);
    }
}

/* The reporter's name caption during his introduction ("F-ZERO REPORTER", "Mr. ZERO") with the news
 * ticker below it (the champion's name and three headlines). */
/* @orig interview 0x00008F84 */
void interview_reporter_caption_draw(void) {
    FontSprite sprite;
    char text[0x400];
    s32 lang;

    /* Two red sprites at y 410: the caption band across the screen and a darker one. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 9);
    sprite.x = 0.0f;
    sprite.y = 410.0f;
    sprite.z = 5.0f;
    sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
    sprite.scale_x = (f32)(640 / (s32)bitmap_get_width(sprite.id));
    sprite.color = (GXColor){0x9B, 0x00, 0x00, 0xFF};
    sprite.scale_y = (f32)(150 / (s32)bitmap_get_height(sprite.id));
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 5);
    sprite.x = 0.0f;
    sprite.y = 410.0f;
    sprite.z = 4.0f;
    sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
    sprite.color = (GXColor){0x6E, 0x00, 0x00, 0xFF};
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(6);
    font_print_add_flags(0x80000000u);
    font_print_set_z(2.0f);
    font_print_set_shadow();
    font_print_set_pos(25.0f, 415.0f);
    font_print_set_space_scale(0.3f);
    font_print("F-ZERO REPORTER");
    font_print_reset();
    font_print_set_font(0x2A);
    font_print_add_flags(0x80000000u);
    font_print_set_z(2.0f);
    font_print_set_shadow();
    font_print_set_pos(391.0f, 418.0f);
    font_print_set_scale(1.2f, 1.2f);
    font_print_set_space_scale(0.3f);
    font_print("Mr. ZERO");

    /* The ticker text: the champion's name (Japanese names for Japanese) and the three headlines of the language. */
    lang = s_language;
    if (lang == INTERVIEW_LANG_JAPANESE) {
        sprintf(text, "TOPICS: %s %s       Headline News:  %s   %s   %s         ", g_pilot_names_jp[s_robs[0]->model],
                s_headline_champion[lang], s_headlines_a[lang][s_topics[0]], s_headlines_b[lang][s_topics[1]],
                s_headlines_c[lang][s_topics[2]]);
    } else {
        sprintf(text, "TOPICS: %s %s       Headline News:  %s   %s   %s         ", g_pilot_names[s_robs[0]->model],
                s_headline_champion[lang], s_headlines_a[lang][s_topics[0]], s_headlines_b[lang][s_topics[1]],
                s_headlines_c[lang][s_topics[2]]);
    }
    /* Scroll the ticker across the bottom line. */
    interview_ticker_draw(text);

    /* The darker red band of the ticker line (y 448). */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_INT, 5);
    sprite.x = 0.0f;
    sprite.y = 448.0f;
    sprite.z = 4.0f;
    sprite.scale_x = 6.0f;
    sprite.scale_y = 3.0f;
    sprite.flags = INTERVIEW_SPRITE_TOP_LEFT;
    sprite.color = (GXColor){0x6E, 0x00, 0x00, 0xFF};
    sprite_put(&sprite);
}

/* The news ticker: `text` twice in a row, scrolling to the left with the frame counter, clipped to the
 * bottom line; black covers at both ends of the line. */
/* @orig interview 0x00009314 */
void interview_ticker_draw(const char* text) {
    FontSprite sprite;
    f32 width;
    f32 offset;

    font_print_reset();
    font_print_set_z(3.0f);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_space_scale(0.5f);
    font_print_add_flags(0x80000000u);
    width = font_get_text_width(text);
    offset = (f32)((u32)g_frame_counter % (u32)(s32)width);
    font_print_set_clip_rect(-32, 450, 672, 20);
    font_print_set_clip_enable(1);
    font_print_set_pos(0.0f - offset, 450.0f);
    font_print(text);
    font_print_set_pos((0.0f + width) - offset, 450.0f);
    font_print(text);
    font_print_set_clip_enable(0);
    if (prog_is_wide_screen()) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 5);
        sprite.x = -8.0f;
        sprite.y = 450.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x = sprite.scale_x * (12.0f / (f32)bitmap_get_width(BITMAP_ID(0, 5)));
        sprite.z = 1.0f;
        sprite.scale_y = sprite.scale_y * (12.0f / (f32)bitmap_get_height(sprite.id));
        sprite.flags = SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
        sprite.x = 710.0f;
        sprite.flags = 0;
        sprite_put(&sprite);
    } else {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 5);
        sprite.x = -8.0f;
        sprite.y = 450.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x = sprite.scale_x * (12.0f / (f32)bitmap_get_width(BITMAP_ID(0, 5)));
        sprite.z = 1.0f;
        sprite.scale_y = sprite.scale_y * (12.0f / (f32)bitmap_get_height(sprite.id));
        sprite.flags = SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
        sprite.x = 710.0f;
        sprite.flags = 0;
        sprite_put(&sprite);
    }
}
