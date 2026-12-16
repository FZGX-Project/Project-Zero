/* pilotpoint.c - the pilot points module (fze.pilotpoint.rel, source file "pilotpoint.c", the file name of its
 * allocations): the result screen that counts up the pilot points of a race per category, the garage where the
 * parts of a custom machine are won, the machine get, password, memory card and game over screens. Entry point:
 * pilotpoint_prolog (module table), which installs the driver hooks pilotpoint_run_tasks, pilotpoint_count_down
 * and pilotpoint_scene_start; the submodes are in s_scenes. The structures and the order of the screens are in
 * pilotpoint.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "pilotpoint/pilotpoint.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/ax_data.h"
#include "main/bg_aur.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/ranking.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/ghost.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Event lists of the module (event_init) and the level of the light task. */
#define PILOTPOINT_TASK_NUM 0x80
#define PILOTPOINT_EVENT_LEVEL_LIGHT 2

/* Bitmap categories and scenes of the module. */
#define PILOTPOINT_BITMAP_HEAP 2
#define PILOTPOINT_BITMAP_POOL 2
#define PILOTPOINT_EXTRA_GMA 1

/* Music of the module (sound_bgm_play). */
#define PILOTPOINT_BGM 0x1F

/* Sound effects (sound_se_play). */
#define PILOTPOINT_SE_OPEN 0xA9110000u       /* the result window opens */
#define PILOTPOINT_SE_TOTAL_STEP 0xA9010700u /* the total moves into the current points */
#define PILOTPOINT_SE_TOTAL_DONE 0xA9010800u
#define PILOTPOINT_SE_LABEL 0xA9010900u      /* a label fades in */
#define PILOTPOINT_SE_COUNT_STEP 0xA9010A00u /* a category's points are counted up */
#define PILOTPOINT_SE_COUNT_DONE 0xA9010B00u
#define PILOTPOINT_SE_RANK_UP 0xA9150300u /* "Pilot Rank upgraded!" */
#define PILOTPOINT_SE_NOTICE_PARTS 0xA9110300u /* the notice "You have the required Pilot Points!" opens */
#define PILOTPOINT_SE_NOTICE_TITLE 0xA9110200u /* the notices "Promoted to Pilot Title!" / "Pilot Title upgraded!" */
#define PILOTPOINT_SE_GARAGE_CURSOR 0xA9010000u
#define PILOTPOINT_SE_GARAGE_CLOSE 0xA9010100u /* the garage's message is closed */
#define PILOTPOINT_SE_GARAGE_EXIT 0xA9010200u
#define PILOTPOINT_SE_GARAGE_PART 0xA9110400u /* a part is chosen */

/* Prices of the garage's items (pilot points) and the pilot points this version of the module works with. */
#define PILOTPOINT_PRICE_PART 15000
#define PILOTPOINT_PRICE_MACHINE 20000
#define PILOTPOINT_DEBUG_POINTS 99900

/* The set-up timer of the sel module (sel_timer_set, frames) shown with the screens. */
#define PILOTPOINT_PREPARE_TIMER 0x21B
#define PILOTPOINT_RESULT_TIMER 2339

/* Frames of the scenes (s_timer). */
#define PILOTPOINT_PREPARE_FRAMES 60
#define PILOTPOINT_RESULT_FRAMES 2340
#define PILOTPOINT_RESULT_SKIP_FRAMES 540 /* after A skipped the count-up: frames of the whole screen */
#define PILOTPOINT_RESULT_END_FRAMES 120  /* once everything is counted */

/* The window of the result screen (pilotpoint_prepare_update opens it). */
#define PILOTPOINT_WINDOW_W 396
#define PILOTPOINT_WINDOW_H 190

/* Height of a row of the result screen and the first row. */
#define PILOTPOINT_ROW_Y 139
#define PILOTPOINT_ROW_H 22

/* Pilot ranks (s_rank_old, s_rank_new: cells of the rank icon sheet BITMAP_ID(0x95, 0), 10 x 4 cells); from
 * PILOTPOINT_RANK_TITLE on a rank is a pilot title. */
#define PILOTPOINT_RANK_TITLE 20

/* Frames the notices of the result screen are shown (s_rank_up_timer, ...); the crossfade of the old and new
 * pilot rank runs while they are below PILOTPOINT_NOTICE_FADE. */
#define PILOTPOINT_NOTICE_FRAMES 240
#define PILOTPOINT_NOTICE_FADE 120

/* Bitmaps of the module. */
#define PILOTPOINT_BMP_LOGO BITMAP_ID(0x92, 5)
#define PILOTPOINT_BMP_FRAME BITMAP_ID(0x9E, 0x2B)
#define PILOTPOINT_BMP_RANKS BITMAP_ID(0x95, 0)
#define PILOTPOINT_BMP_CURSOR BITMAP_ID(0x84, 3)      /* the garage's cursor frame */
#define PILOTPOINT_BMP_CURSOR_BACK BITMAP_ID(0x84, 2) /* the layer behind it */

/* FontSprite.flags of the corners of the cursor frame (anchors and mirroring). */
#define PILOTPOINT_CORNER_TL (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define PILOTPOINT_CORNER_TR (SPRITE_FLAG_FLIP_U | 3u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define PILOTPOINT_CORNER_BL (SPRITE_FLAG_FLIP_V | 1u | (3u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define PILOTPOINT_CORNER_BR (SPRITE_FLAG_FLIP_U | SPRITE_FLAG_FLIP_V | 3u | (3u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* FontSprite.flags of the module's sprites: centred. */
#define PILOTPOINT_SPRITE_CENTERED (2u | (2u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* Colours of the result screen. */
#define PILOTPOINT_COLOR_LABEL ((GXColor){0xA0, 0xFF, 0x00, 0xFF})
#define PILOTPOINT_COLOR_TEXT ((GXColor){0xFF, 0xFF, 0xFF, 0x00})
#define PILOTPOINT_COLOR_PARTS_GAINED ((GXColor){0xFF, 0x80, 0x80, 0xFF})

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* port: .data 0x0 .. 0x2B3 hold the state names of an arcade link mode ("NON", "MASTER RECV", "MASTER SEND",
 * ..., "PAUSE", "ERROR") and their pointer table, from a header every source file of the game includes;
 * nothing in the module references them. */

/* .data 0x2B4 .. 0x387: the scenes, indexed by g_game_submode - SMD_PP_PREPARE. */
static const PilotPointScene s_scenes[] = {
    {"prepare", pilotpoint_prepare_init, pilotpoint_prepare_update, pilotpoint_prepare_exit},
    {"result_point", pilotpoint_result_init, pilotpoint_result_update, pilotpoint_result_exit},
    {"garage", pilotpoint_garage_init, pilotpoint_garage_update, pilotpoint_garage_exit},
    {"password", pilotpoint_password_init, pilotpoint_password_update, pilotpoint_password_exit},
    {"machine_get", pilotpoint_machine_get_init, pilotpoint_machine_get_update, pilotpoint_machine_get_exit},
    {"memcard", pilotpoint_memcard_init, pilotpoint_memcard_update, pilotpoint_memcard_exit},
    {"gameover", pilotpoint_gameover_init, pilotpoint_gameover_update, pilotpoint_gameover_exit},
    {"dest", pilotpoint_dest_init, pilotpoint_dest_update, pilotpoint_dest_exit},
};

/* .data 0x388 .. 0x7FF: the texts of the garage [PP_TEXT_*][language] (pilotpoint_get_text); the European
 * languages have empty texts (.data 0x3D4). */
static const char* const s_texts[PP_TEXT_NUM][PILOTPOINT_LANG_NUM] = {
    {
        "You have the required Pilot Points. Please select the parts or the pilot. ",
        "",
        "",
        "",
        "",
        /* パイロットポイントが貯まりました。交換したいパーツやパイロットを選択して下さい。 */
        ("\x83p\x83"
         "C\x83\x8D\x83"
         "b\x83g\x83|\x83"
         "C\x83\x93\x83g\x82\xAA\x92\x99\x82\xDC\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81"
         "B\x8C\xF0\x8A\xB7\x82\xB5\x82\xBD\x82\xA2\x83p\x81[\x83"
         "c\x82\xE2\x83p\x83"
         "C\x83\x8D\x83"
         "b\x83g\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x89\xBA\x82\xB3\x82\xA2\x81"
         "B"),
    }, /* PP_TEXT_SELECT */
    {
        ("You can exchange your Pilot Points for parts items. \n"
         "You will spend your Pilot Points as you get the new parts. \n"
         "The original parts \x81iformer pilot\x81j will be scrapped \x81ifired\x81j. \n"
         "Please think carefully before making any decisions. "),
        "",
        "",
        "",
        "",
        /* パイロットポイントをパーツ等に交換できます。\n交換するとポイントは消費されます。\n
         * 変更前のパーツ（パイロット）は廃棄処分（解雇）されます。\nよく考えて決定してください。 */
        ("\x83p\x83"
         "C\x83\x8D\x83"
         "b\x83g\x83|\x83"
         "C\x83\x93\x83g\x82\xF0\x83p\x81[\x83"
         "c\x93\x99\x82\xC9\x8C\xF0\x8A\xB7\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81"
         "B\n"
         "\x8C\xF0\x8A\xB7\x82\xB7\x82\xE9\x82\xC6\x83|\x83"
         "C\x83\x93\x83g\x82\xCD\x8F\xC1\x94\xEF\x82\xB3\x82\xEA\x82\xDC\x82\xB7\x81"
         "B\n"
         "\x95\xCF\x8DX\x91O\x82\xCC\x83p\x81[\x83"
         "c\x81i\x83p\x83"
         "C\x83\x8D\x83"
         "b\x83g\x81j\x82\xCD\x94p\x8A\xFC\x8F\x88\x95\xAA\x81i\x89\xF0\x8C\xD9\x81j"
         "\x82\xB3\x82\xEA\x82\xDC\x82\xB7\x81"
         "B\n"
         "\x82\xE6\x82\xAD\x8Dl\x82\xA6\x82\xC4\x8C\x88\x92\xE8\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
         "B"),
    }, /* PP_TEXT_EXCHANGE */
    {
        "PILOT POINTS", "", "", "", "",
        "\x83p\x83" "C\x83\x8D\x83" "b\x83g\x83|\x83" "C\x83\x93\x83g", /* パイロットポイント */
    }, /* PP_TEXT_PILOT_POINTS */
    {
        "BODY PARTS", "", "", "", "",
        "\x83{\x83" "f\x83" "B\x83p\x81[\x83" "c", /* ボディパーツ */
    }, /* PP_TEXT_BODY_PARTS */
    {
        "COCKPIT PARTS", "", "", "", "",
        "\x83R\x83" "b\x83N\x83s\x83" "b\x83g\x83p\x81[\x83" "c", /* コックピットパーツ */
    }, /* PP_TEXT_COCKPIT_PARTS */
    {
        "BOOST PARTS", "", "", "", "",
        "\x83u\x81[\x83X\x83g\x83p\x81[\x83" "c", /* ブーストパーツ */
    }, /* PP_TEXT_BOOST_PARTS */
    {
        "BODY", "", "", "", "",
        "\x83{\x83" "f\x83" "B", /* ボディ */
    }, /* PP_TEXT_BODY */
    {
        "COCKPIT", "", "", "", "",
        "\x83R\x83" "b\x83N\x83s\x83" "b\x83g", /* コックピット */
    }, /* PP_TEXT_COCKPIT */
    {
        "BOOST", "", "", "", "",
        "\x83u\x81[\x83X\x83g", /* ブースト */
    }, /* PP_TEXT_BOOST */
    {
        "GRIP", "", "", "", "",
        "\x83O\x83\x8A\x83" "b\x83v", /* グリップ */
    }, /* PP_TEXT_GRIP */
    {
        "PILOT", "", "", "", "",
        "\x83p\x83" "C\x83\x8D\x83" "b\x83g", /* パイロット */
    }, /* PP_TEXT_PILOT */
    {
        "Weight", "", "", "", "",
        "\x83" "E\x83G\x83" "C\x83g", /* ウエイト */
    }, /* PP_TEXT_WEIGHT */
    {
        "EXIT", "", "", "", "",
        "\x83" "C\x83O\x83W\x83" "b\x83g", /* イグジット */
    }, /* PP_TEXT_EXIT */
};

/* .data 0x800 .. 0x9B4: the labels of the categories per language. */
static const char* const s_texts_place[PILOTPOINT_LANG_NUM] = {"PLACE", "PLACE", "PLACE", "PLACE", "PLACE", "PLACE"};
static const char* const s_texts_destroy[PILOTPOINT_LANG_NUM] = {
    "DESTROY", "DESTROY", "DESTROY", "DESTROY", "DESTROY", "DESTROY",
};
static const char* const s_texts_total_time[PILOTPOINT_LANG_NUM] = {
    "TOTAL TIME", "TOTAL TIME", "TOTAL TIME", "TOTAL TIME", "TOTAL TIME", "TOTAL TIME",
};
static const char* const s_texts_rank_in[PILOTPOINT_LANG_NUM] = {
    "RANK IN", "RANK IN", "RANK IN", "RANK IN", "RANK IN", "RANK IN",
};
static const char* const s_texts_safe_driving[PILOTPOINT_LANG_NUM] = {
    "SAFE DRIVING", "SAFE DRIVING", "SAFE DRIVING", "SAFE DRIVING", "SAFE DRIVING", "SAFE DRIVING",
};
static const char* const s_texts_booster[PILOTPOINT_LANG_NUM] = {
    "BOOSTER", "BOOSTER", "BOOSTER", "BOOSTER", "BOOSTER", "BOOSTER",
};
static const char* const s_texts_max_speed[PILOTPOINT_LANG_NUM] = {
    "MAX SPEED", "MAX SPEED", "MAX SPEED", "MAX SPEED", "MAX SPEED", "MAX SPEED",
};
static const char* const s_texts_champion[PILOTPOINT_LANG_NUM] = {
    "CHAMPION", "CHAMPION", "CHAMPION", "CHAMPION", "CHAMPION", "CHAMPION",
};
static const char* const s_texts_target_time[PILOTPOINT_LANG_NUM] = {
    "TARGET TIME", "TARGET TIME", "TARGET TIME", "TARGET TIME", "TARGET TIME", "TARGET TIME",
};
static const char* const s_texts_staff_ghost[PILOTPOINT_LANG_NUM] = {
    "STAFF GHOST", "STAFF GHOST", "STAFF GHOST", "STAFF GHOST", "STAFF GHOST", "STAFF GHOST",
};
static const char* const s_texts_special[PILOTPOINT_LANG_NUM] = {
    "SPECIAL", "SPECIAL", "SPECIAL", "SPECIAL", "SPECIAL", "SPECIAL",
};
static const char* const s_texts_total[PILOTPOINT_LANG_NUM] = {"TOTAL", "TOTAL", "TOTAL", "TOTAL", "TOTAL", "TOTAL"};
static const char* const s_texts_current[PILOTPOINT_LANG_NUM] = {
    "CURRENT PILOT POINTS", "CURRENT PILOT POINTS", "CURRENT PILOT POINTS",
    "CURRENT PILOT POINTS", "CURRENT PILOT POINTS", "CURRENT PILOT POINTS",
};

/* .data 0x9CC .. 0xA3F: "UNTIL GET PARTS" (パーツゲットまで pts). */
static const char* const s_texts_until_parts[PILOTPOINT_LANG_NUM] = {
    "          more\npoints to get\nthe parts.",
    "UNTIL GET PARTS",
    "UNTIL GET PARTS",
    "UNTIL GET PARTS",
    "UNTIL GET PARTS",
    "\x83p\x81[\x83"
    "c\x83Q\x83"
    "b\x83g\x82\xDC\x82\xC5\n            pts",
};

/* .data 0xA40 .. 0xA93: once the parts are reached (パーツをゲットできます). */
static const char* const s_texts_parts_gained[PILOTPOINT_LANG_NUM] = {
    "Parts can be\n       gained",
    "UNTIL GET PARTS",
    "UNTIL GET PARTS",
    "UNTIL GET PARTS",
    "UNTIL GET PARTS",
    "\x83p\x81[\x83"
    "c\x82\xF0\x83Q\x83"
    "b\x83g\n        \x82\xC5\x82\xAB\x82\xDC\x82\xB7",
};

/* .data 0xA94 .. 0xAD7: the headings of the pilot line of the result screen. */
static const char* const s_texts_name[PILOTPOINT_LANG_NUM] = {"NAME", "NAME", "NAME", "NAME", "NAME", "NAME"};
static const char* const s_texts_pilot_rank[PILOTPOINT_LANG_NUM] = {
    "PILOT RANK", "PILOT RANK", "PILOT RANK", "PILOT RANK", "PILOT RANK", "PILOT RANK",
};

/* .data 0xAF8 .. 0xB63: the notice "Pilot Rank upgraded!" (パイロットランクが上がりました). */
static const char* const s_texts_rank_up[PILOTPOINT_LANG_NUM] = {
    "Pilot Rank upgraded!",
    "PILOT RANK\x82\xAA\x8F\xE3\x82\xAA\x82\xE8\x82\xDC\x82\xB5\x82\xBD",
    "PILOT RANK\x82\xAA\x8F\xE3\x82\xAA\x82\xE8\x82\xDC\x82\xB5\x82\xBD",
    "PILOT RANK\x82\xAA\x8F\xE3\x82\xAA\x82\xE8\x82\xDC\x82\xB5\x82\xBD",
    "PILOT RANK\x82\xAA\x8F\xE3\x82\xAA\x82\xE8\x82\xDC\x82\xB5\x82\xBD",
    "\x83p\x83" "C\x83\x8D\x83" "b\x83g\x83\x89\x83\x93\x83N\x82\xAA\x8F\xE3\x82\xAA\x82\xE8\x82\xDC"
    "\x82\xB5\x82\xBD",
};

/* port: .data 0xB64 .. 0xB8B hold "Congratulation!" and a table of it for every language, .data 0xBEC .. 0xC0F
 * "Wonderful!" and its table; nothing references them. */

/* .data 0xB8C .. 0xBEB: the notice "You have the required Pilot Points!" (パイロットポイントが貯まりました). */
static const char s_parts_notice_jp[] = "\x83p\x83"
                                        "C\x83\x8D\x83"
                                        "b\x83g\x83|\x83"
                                        "C\x83\x93\x83g\x82\xAA\n"
                                        "\x92\x99\x82\xDC\x82\xE8\x82\xDC\x82\xB5\x82\xBD";
static const char* const s_texts_parts_notice[PILOTPOINT_LANG_NUM] = {
    "You have the required\nPilot Points!",
    s_parts_notice_jp,
    s_parts_notice_jp,
    s_parts_notice_jp,
    s_parts_notice_jp,
    s_parts_notice_jp,
};

/* .data 0xC10 .. 0xC6B: the notice "Promoted to Pilot Title!" (パイロットランクが称号に変わりました). */
static const char s_title_new_jp[] = "\x83p\x83"
                                     "C\x83\x8D\x83"
                                     "b\x83g\x83\x89\x83\x93\x83N\x82\xAA\x8F\xCC\x8D\x86\x82\xC9\n"
                                     "\x95\xCF\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD";
static const char* const s_texts_title_new[PILOTPOINT_LANG_NUM] = {
    "Promoted to Pilot Title!", s_title_new_jp, s_title_new_jp, s_title_new_jp, s_title_new_jp, s_title_new_jp,
};

/* .data 0xC6C .. 0xCB3: the notice "Pilot Title upgraded!" (新たな称号を得ました). */
static const char s_title_up_jp[] = "\x90V\x82\xBD\x82\xC8\x8F\xCC\x8D\x86\x82\xF0\x93\xBE\x82\xDC\x82\xB5\x82\xBD";
static const char* const s_texts_title_up[PILOTPOINT_LANG_NUM] = {
    "Pilot Title upgraded!", s_title_up_jp, s_title_up_jp, s_title_up_jp, s_title_up_jp, s_title_up_jp,
};

/* .data 0xCB4 .. 0xD67: the title bar of the result screen (パイロットポイントを規定数貯めるとオリジナルマシンを
 * カスタマイズできます。); the European languages show the Japanese text. */
static const char s_title_jp[] =
    "\x83p\x83"
    "C\x83\x8D\x83"
    "b\x83g\x83|\x83"
    "C\x83\x93\x83g\x82\xF0\x8BK\x92\xE8\x90\x94\x92\x99\x82\xDF\x82"
    "\xE9\x82\xC6\x83I\x83\x8A\x83W\x83i\x83\x8B\x83}\x83V\x83\x93\x82\xF0\x83J\x83X\x83^\x83}\x83"
    "C\x83Y\x82\xC5"
    "\x82\xAB\x82\xDC\x82\xB7\x81"
    "B";
static const char* const s_title_texts[PILOTPOINT_LANG_NUM] = {
    "You can customize your original machine as you earn the required Pilot Points. ",
    s_title_jp,
    s_title_jp,
    s_title_jp,
    s_title_jp,
    s_title_jp,
};

/* .data 0x2AF4: the label of the UNTIL GET PARTS row once the parts are reached. */
static const PilotPointLabel s_label_parts_gained = {s_texts_parts_gained, 533, 337, 0.45f, 0.55f};

/* .data 0x2B08: the labels of the categories (PP_SCORE_*). */
static const PilotPointLabel s_score_labels[PP_SCORE_NUM] = {
    {s_texts_place, 136, 0, 0.5f, 0.5f},        {s_texts_destroy, 136, 0, 0.5f, 0.5f},
    {s_texts_total_time, 136, 0, 0.5f, 0.5f},   {s_texts_rank_in, 136, 0, 0.5f, 0.5f},
    {s_texts_safe_driving, 136, 0, 0.5f, 0.5f}, {s_texts_booster, 136, 0, 0.5f, 0.5f},
    {s_texts_max_speed, 136, 0, 0.5f, 0.5f},    {s_texts_champion, 136, 0, 0.5f, 0.5f},
    {s_texts_target_time, 136, 0, 0.5f, 0.5f},  {s_texts_staff_ghost, 136, 0, 0.5f, 0.5f},
    {s_texts_special, 136, 0, 0.5f, 0.5f},      {s_texts_total, 136, 336, 0.7f, 0.7f},
    {s_texts_current, 136, 380, 0.5f, 0.7f},    {s_texts_until_parts, 533, 335, 0.45f, 0.55f},
};

/* .data 0x2C20: the points of the categories (PP_SCORE_*). */
static PilotPointScore s_scores[PP_SCORE_NUM] = {
    {0, 0, 0, 504, 0, 0.6f, 0.6666666f},   {0, 0, 0, 504, 0, 0.6f, 0.6666666f},
    {0, 0, 0, 504, 0, 0.6f, 0.6666666f},   {0, 0, 0, 504, 0, 0.6f, 0.6666666f},
    {0, 0, 0, 504, 0, 0.6f, 0.6666666f},   {0, 0, 0, 504, 0, 0.6f, 0.6666666f},
    {0, 0, 0, 504, 0, 0.6f, 0.6666666f},   {0, 0, 0, 504, 0, 0.6f, 0.6666666f},
    {0, 0, 0, 504, 0, 0.6f, 0.6666666f},   {0, 0, 0, 504, 0, 0.6f, 0.6666666f},
    {0, 0, 0, 504, 0, 0.6f, 0.6666666f},   {0, 0, 0, 504, 336, 0.8f, 0.8333333f},
    {0, 0, 0, 504, 380, 0.8f, 0.8333333f}, {0, 0, 0, 597, 344, 0.45f, 0.5833333f},
};

/* .data 0x2DA8: the rows of the result screen in display order (the total rows first: they take no time). */
static const PilotPointScoreDef s_score_defs[PP_SCORE_NUM] = {
    {PP_SCORE_TOTAL, 0, PP_MODE_AX_RACE | PP_MODE_OTHER, {0}, 0, 0, 0, 0},
    {PP_SCORE_CURRENT, 0, PP_MODE_AX_RACE | PP_MODE_OTHER, {0}, 0, 0, 0, 0},
    {PP_SCORE_UNTIL_PARTS, 0, PP_MODE_AX_RACE | PP_MODE_OTHER, {0}, 0, 0, 0, 0},
    {PP_SCORE_PLACE, 0, PP_MODE_AX_RACE, {0}, 25, 10, 5, 10},
    {PP_SCORE_DESTROY, 0, PP_MODE_AX_RACE, {0}, 25, 10, 5, 10},
    {PP_SCORE_TOTAL_TIME, 0, PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_RANK_IN, 1, PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_SAFE_DRIVING, 0, PP_MODE_AX_RACE | PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_BOOSTER, 0, PP_MODE_AX_RACE | PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_MAX_SPEED, 0, PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_CHAMPION, 1, PP_MODE_AX_RACE, {0}, 25, 10, 5, 10},
    {PP_SCORE_TARGET_TIME, 1, PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_STAFF_GHOST, 1, PP_MODE_OTHER, {0}, 25, 10, 5, 10},
    {PP_SCORE_SPECIAL, 1, PP_MODE_AX_RACE | PP_MODE_OTHER, {0}, 25, 10, 5, 10},
};

/* .data 0x2AB4: the items of the garage (pilotpoint_garage_setup picks their parts / machines): two parts
 * of each kind and a machine. */
static const PilotPointGarageItem s_garage_items_init[PP_GARAGE_ITEM_NUM] = {
    {-1, {0}, PP_GARAGE_ITEM_LAST | PP_GARAGE_ITEM_EXIT},
    {-1, {0}, PP_GARAGE_ITEM_PART},
    {-1, {0}, PP_GARAGE_ITEM_LAST | PP_GARAGE_ITEM_PART | PP_GARAGE_ITEM_GROUPED},
    {-1, {0}, PP_GARAGE_ITEM_PART},
    {-1, {0}, PP_GARAGE_ITEM_LAST | PP_GARAGE_ITEM_PART | PP_GARAGE_ITEM_GROUPED},
    {-1, {0}, PP_GARAGE_ITEM_PART},
    {-1, {0}, PP_GARAGE_ITEM_LAST | PP_GARAGE_ITEM_PART | PP_GARAGE_ITEM_GROUPED},
    {-1, {0}, PP_GARAGE_ITEM_LAST | PP_GARAGE_ITEM_MACHINE},
};

/* .data 0x2F30 (the dtk symbol lbl_14_data_2F36 is its field disp_color). */
static PilotPointGarageConfig s_garage_config = {0x80000000u, 30, 1, 2, 0x00010000u, 0x40000000u, 0x80000000u};

/* .data 0x2F48: the "pilotpoint_garage_disp" task (pilotpoint_garage_draw; event_add id, -1: none). */
static s32 s_garage_task = -1;
/* .data 0x2F4C: the "RobExec" tasks of the garage's pilot models (event_add ids, -1: none). */
static s32 s_rob_events[6] = {-1, -1, -1, -1, -1, -1};

/* .data 0x27FC (strings .data 0xD68 .. 0x27F7): the messages of the memory card screens [text][language]
 * (PP_MEMCARD_TEXT_*). */
static const char* const s_memcard_texts[PP_MEMCARD_TEXT_NUM][PILOTPOINT_LANG_NUM] = {
    {
        ("Now Loading. \n"
         "\tDo not pull out the Memory Card. \n"
         "\tIt can damage the file. \n"),
        "Now Loading GER",
        "Now Loading FRA",
        "Now Loading SPA",
        "Now Loading ITA",
        ("\x83\x8D\x81[\x83h\x92\x86\x82\xC5\x82\xB7\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA9\x82\xC8\x82\xA2\x82\xC5\x82"
         "\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
         "\x83t\x83@\x83" "C\x83\x8B\x82\xAA\x89\xF3\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xA0\x82"
         "\xE8\x82\xDC\x82\xB7\x81" "B\n"),
    }, /* 0 */
    {
        ("Failed to load. \n"
         "\tPlease remove the Memory Card. \n"),
        "Load Failed GER",
        "Load Failed FRA",
        "Load Failed SPA",
        "Load Failed ITA",
        ("\x83\x8D\x81[\x83h\x82\xC9\x8E\xB8\x94s\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81" "B\n"),
    }, /* 1 */
    {
        ("This Memory Card can not be used. \n"
         "\tThere is no F-ZERO GX game data. \n"
         "\tPlease remove the Memory Card. \n"),
        "No File GER",
        "No File FRA",
        "No File SPA",
        "No File ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB"
         "\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\t\x82" "e\x81|\x82y\x82" "d\x82q\x82n \x82" "f\x82w\x82\xCC\x83Q\x81[\x83\x80\x83" "f\x81[\x83^"
         "\x82\xAA\x93\xFC\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\t\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE"
         "\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 2 */
    {
        ("This Memory Card can not be used. \n"
         "F-ZERO GX game data is corrupted. \n"
         "\tPlease remove the Memory Card. \n"),
        "File Broken GER",
        "File Broken FRA",
        "File Broken SPA",
        "File Broken ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB"
         "\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\t\x82" "e\x81|\x82y\x82" "d\x82q\x82n \x82" "f\x82w\x82\xCC\x83Q\x81[\x83\x80\x83" "f\x81[\x83^"
         "\x82\xAA\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n"
         "\t\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE"
         "\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 3 */
    {
        ("This Memory Card can not be used. \n"
         "\tThis Memory Card needs to be\n"
         "\tformatted by NINTENDO GAMECUBE. \n"
         "\tPlease remove the Memory Card. \n"),
        "Encoding GER",
        "Encoding FRA",
        "Encoding SPA",
        "Encoding ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB"
         "\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\t\x82m\x82h\x82m\x82s\x82" "d\x82m\x82" "c\x82n\x81@\x82" "f\x82`\x82l\x82" "d\x82" "b\x82t\x82"
         "a\x82" "d\x82\xC5\x8F\x89\x8A\xFA\x89\xBB\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B"
         "\n"
         "\t\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE"
         "\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 4 */
    {
        ("This Memory Card can not be used. \n"
         "\tThis Memory Card is broken or unformatted.  \n"
         "\tPlease remove the Memory Card. \n"),
        "IO Error GER",
        "IO Error FRA",
        "IO Error SPA",
        "IO Error ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB"
         "\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\t\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xE9"
         "\x82\xA9\x81" "A\n"
         "\t\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB3\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81" "B"
         "\n"
         "\t\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE"
         "\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 5 */
    {
        ("This Memory Card can not be used. \n"
         "\tPlease remove the Memory Card. \n"),
        "Other Error GER",
        "Other Error FRA",
        "Other Error SPA",
        "Other Error ITA",
        ("\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xC5\x82\xAB"
         "\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81" "B\n"),
    }, /* 6 */
    {
        "Playing without the Memory Card. \n",
        "Memcard no use GER",
        "Memcard no use FRA",
        "Memcard no use SPA",
        "Memcard no use ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x82\xED\x82\xB8\x82\xC9\x83v\x83\x8C"
         "\x83" "C\x82\xB5\x82\xDC\x82\xB7\x81" "B\n"),
    }, /* 7 */
    {
        ("Wrong Memory Card. Please remove\n"
         "\t the Memory Card and insert \n"
         "\tthe /bcff0000/Original Memory Card/bcffffff/ which you started\n"
         "\t the game. Save within the given time. \n"
         " "),
        "not same card GER",
        "not same card FRA",
        "not same card SPA",
        "not same card ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8D\xB7\x82\xB5\x91\xD6\x82\xA6\x82\xE7\x82"
         "\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81" "B\n"
         "\t\x83Q\x81[\x83\x80\x8AJ\x8En\x8E\x9E\x82\xC9\x8Eg\x97p\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A"
         "\x81[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
         "\t\x83^\x83" "C\x83\x80\x83" "A\x83" "E\x83g\x82\xC9\x82\xC8\x82\xE9\x82\xC6\x83Z\x81[\x83u\x82"
         "\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"),
    }, /* 8 */
    {
        "Canceled \n",
        "canceled GER\n",
        "canceled FRA",
        "canceled SPA",
        "not same card ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83Z\x81[\x83u\x82\xB5\x82\xDC\x82\xB9\x82"
         "\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B\n"),
    }, /* 9 */
    {
        ("Cound not read the data from the Memory Card. \n"
         "\t Please remove the Memory Card. \n"),
        "Can not read GER",
        "Can not read FRA",
        "Can not read SPA",
        "Can not read ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x83" "f\x81[\x83^\x82\xAA\x93\xC7\x82\xDF"
         "\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81" "B\n"),
    }, /* 10 */
    {
        ("There is no Memory Card. Please insert\n"
         "\t the /bcff0000/original/bcffffff/ Memory Card which started\n"
         "\t the game. Save within the given time. \n"
         "\tSave within the given time. \n"),
        "Pull out Memcard GER",
        "Pull out Memcard FRA",
        "Pull out Memcard SPA",
        "Pull out Memcard ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x94\xB2\x82\xA9\x82\xEA\x82\xC4\x82\xA2\x82"
         "\xDC\x82\xB7\x81" "B\n"
         "\x83Q\x81[\x83\x80\x8AJ\x8En\x8E\x9E\x82\xC9\x8Eg\x97p\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A"
         "\x81[\x83J\x81[\x83h\x82\xF0\n"
         "\t\x8D\xB7\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
         "\t\x83^\x83" "C\x83\x80\x83" "A\x83" "E\x83g\x82\xC9\x82\xC8\x82\xE9\x82\xC6\x83Z\x81[\x83u\x82"
         "\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"),
    }, /* 11 */
    {
        ("Now saving. \n"
         "\tDo not pull out the Memory Card. \n"
         "\tIt can damage the file. \n"),
        "Now saving GER",
        "Now Saving FRA",
        "Now Saving SPA",
        "Now Saving ITA",
        ("\x83Z\x81[\x83u\x92\x86\x82\xC5\x82\xB7\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA9\x82\xC8\x82\xA2\x82\xC5\x82"
         "\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
         "\x83t\x83@\x83" "C\x83\x8B\x82\xAA\x89\xF3\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xA0\x82"
         "\xE8\x82\xDC\x82\xB7\x81" "B\n"),
    }, /* 12 */
    {
        "Finished saving in the Memory card. \n",
        "Save ok GER",
        "Save ok FRA",
        "Save ok SPA",
        "Save ok ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xD6\x82\xCC\x83Z\x81[\x83u\x82\xAA\x8FI\x97\xB9"
         "\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B\n"),
    }, /* 13 */
    {
        ("Failed to save in the Memory Card. \n"
         "\tPlease remove the Memory Card. \n"),
        "Save failed GER",
        "Save failed FRA",
        "Save failed SPA",
        "Save failed ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xD6\x82\xCC\x83Z\x81[\x83u\x82\xAA\x90\xB3\x8F"
         "\xED\x82\xC9\n"
         "\t\x8Ds\x82\xC8\x82\xED\x82\xEA\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81" "B\n"),
    }, /* 14 */
    {
        ("The Memory Card is ready. \n"
         "\tDo not touch the Memory Card during the play. \n"
         "\tIt can damage the file. \n"
         " "),
        "Memcard ready GER",
        "Memcard ready FRA",
        "Memcard ready SPA",
        "Memcard ready ITA",
        ("/bcffff00/\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x8F\x80\x94\xF5\x82\xAA\x82\xC5"
         "\x82\xAB\x82\xDC\x82\xB5\x82\xBD\x81" "B/bcffffff/\n"
         "\t\x83v\x83\x8C\x83" "C\x92\x86\x82\xCC\x94\xB2\x82\xAB\x8D\xB7\x82\xB5\x82\xCD\x8Ds\x82\xC8\x82"
         "\xED\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
         "\t\x83t\x83@\x83" "C\x83\x8B\x82\xAA\x89\xF3\x82\xEA\x82\xE9\x82\xB1\x82\xC6\x82\xAA\x82\xA0\x82"
         "\xE8\x82\xDC\x82\xB7\x81" "B\n"),
    }, /* 15 */
    {
        ("Now checking. \n"
         "Do not pull out the Memory Card. \n"
         "It can damage the file\n"
         " "),
        "Memcard checking GER",
        "Memcard checking FRA",
        "Memcard checking SPA",
        "Memcard checking ITA",
        ("\x83`\x83" "F\x83" "b\x83N\x92\x86\x82\xC5\x82\xB7\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2\x82\xA9\x82\xC8\x82\xA2\x82\xC5\x82"
         "\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 16 */
    {
        ("Please insert F-ZERO LICENSE CARD after\n"
         "\tthe data is loaded from the Memory Card. "),
        "Defalut GER",
        "Default FRA",
        "Default SPA",
        "Default ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x83" "f\x81[\x83^\x83\x8D\x81[\x83h\x82\xAA"
         "\x8A\xAE\x97\xB9\x82\xB7\x82\xE9\x82\xDC\x82\xC5\n"
         "\t \x83\x89\x83" "C\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xCC\x91}\x93\xFC\x82\xF0\x82\xA8\x91"
         "\xD2\x82\xBF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 17 */
    {
        ("Please make sure there is no foreign objectin the slot,\tbefore you insert the Memory Card. \n"
         "It is recommended to only save F-ZERO GX data in the Memory Card.  \n"
         "Do not touch the Memory Cardduring the play. It can damage to file. \n"),
        "Caution GER",
        "Caution FRA",
        "Caution SPA",
        "Caution ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x8D\x9E\x82\xDE\x91O\x82"
         "\xC9\x83X\x83\x8D\x83" "b\x83g\x82\xC9\x88\xD9\x8F\xED\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x8Am\x94" "F"
         "\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
         "\t\x81u\x82" "e\x82y\x82" "d\x82q\x82n\x81@\x82" "f\x82w\x81v\x88\xC8\x8AO\x82\xCC\x83" "f\x81["
         "\x83^\x82\xF0\x93\xFC\x82\xEA\x82\xC8\x82\xA2\x82\xC5\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6"
         "\x82\xF0\x90\x84\x8F\xA7\x82\xB5\x82\xDC\x82\xB7\x81" "B\n"
         "\t\x83v\x83\x8C\x83" "C\x92\x86\x82\xCC\x83J\x81[\x83h\x82\xCC\x94\xB2\x82\xAB\x8D\xB7\x82\xB5"
         "\x82\xCD\x81" "A\x90\xE2\x91\xCE\x82\xC9\x82\xA8\x82\xE2\x82\xDF\x82\xAD\x82\xBE\x82\xB3\x82\xA2"
         "\x81" "B"),
    }, /* 18 */
    {
        ("NINTENDO GAMECUBE Memory Card\n"
         "\tcan not\tbe used at this time. \n"),
        "Memcard Off GER",
        "Memcard Off FRA",
        "Memcard Off SPA",
        "Memcard Off ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81" "A\x82m\x82h\x82m\x82s\x82" "d\x82m\x82" "c\x82n\x81@\x82" "f\x82`"
         "\x82l\x82" "d\x82" "b\x82t\x82" "a\x82" "d\n"
         "\t\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x97p\x82\xB7\x82\xE9\x82\xB1\x82\xC6"
         "\x82\xAA\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"),
    }, /* 19 */
    {
        "Memory Card ca not be used at this time. \n",
        "All Card Off GER",
        "All Card Off FRA",
        "All Card Off SPA",
        "All Card Off ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81" "A\x83J\x81[\x83h\x82\xCC\x8Eg\x97p\x82\xCD\x82\xC5\x82\xAB\x82"
         "\xDC\x82\xB9\x82\xF1\x81" "B\n"),
    }, /* 20 */
    {
        ("Error occurred in the Memory Card Slot\n"
         "\tPlease Follow the instructions on the screen"),
        "Slot Error GER",
        "Slot Error FRA",
        "Slot Error SPA",
        "Slot Error ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x83X\x83\x8D\x83" "b\x83g\x82\xC9\x83G\x83\x89\x81["
         "\x82\xAA\x94\xAD\x90\xB6\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B\n"
         "\x89\xE6\x96\xCA\x82\xCC\x8Ew\x8E\xA6\x82\xC9\x8F]\x82\xC1\x82\xC4\x89\xBA\x82\xAD\x82\xBE\x82"
         "\xB3\x82\xA2\x81" "B\n"),
    }, /* 21 */
    {
        "Memory Cad can not be used at this time. \n",
        "No Receive GER",
        "No Receive FRA",
        "No Receive SPA",
        "No Receive ITA",
        ("\x82\xBD\x82\xBE\x8D\xA1\x81" "A\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x8E\xF3\x95"
         "t\x82\xCD\x8Ds\x82\xC8\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB9\x82\xF1\x81" "B\n"
         "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8Eg\x97p\x82\xC5\x82\xAB\x82\xDC\x82\xB9"
         "\x82\xF1\x81" "B\n"),
    }, /* 22 */
    {
        "Insert the Memory Card with F-ZERO GX data. \n",
        "Insert Memcard GER",
        "Insert Memcard FRA",
        "Insert Memcard SPA",
        "Insert Memcard ITA",
        ("\x82" "e\x81|\x82y\x82" "d\x82q\x82n\x81@\x82" "f\x82w\x82\xCC\x83" "f\x81[\x83^\x82\xAA\x93\xFC"
         "\x82\xC1\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x8D\xB7\x82\xB5\x82\xC4\x89"
         "\xBA\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"),
    }, /* 23 */
    {
        ("Do not insert the Memory Card with an important data. \n"
         "It can get damaged\n"),
        "No use Important card GER",
        "No use Important card FRA",
        "No use Important card SPA",
        "No use Important card ITA",
        ("\x83" "f\x81[\x83^\x82\xAA\x8E\xB8\x82\xED\x82\xEA\x82\xE9\x8B\xB0\x82\xEA\x82\xAA\x82\xA0\x82"
         "\xE9\x82\xCC\x82\xC5\x91\xE5\x90\xD8\x82\xC8\x83J\x81[\x83h\x82\xCD\x8Eg\x97p\x82\xB5\x82\xC8"
         "\x82\xA2\x82\xC5\x89\xBA\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B"),
    }, /* 24 */
    {
        "Now checking...\n",
        "Now checking GER",
        "Now checking FRA",
        "Now checking SPA",
        "Now checking ITA",
        "\x83`\x83" "F\x83" "b\x83N\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "E\x81" "E\x81" "E\n",
    }, /* 25 */
    {
        "Succeeded to read/write\n",
        "Read Write OK GER",
        "Read Write OK FRA",
        "Read Write OK SPA",
        "Read Write OK ITA",
        "\x83\x8A\x81[\x83h\x81^\x83\x89\x83" "C\x83g\x82\xC5\x82\xAB\x82\xDC\x82\xB5\x82\xBD\n",
    }, /* 26 */
    {
        "Failed to read/write\n",
        "Read Write falied GER",
        "Read Write failed FRA",
        "Read Write failed SPA",
        "Read Write failed ITA",
        ("\x83\x8A\x81[\x83h\x81^\x83\x89\x83" "C\x83g\x82\xC9\x8E\xB8\x94s\x82\xB5\x82\xDC\x82\xB5\x82"
         "\xBD\n"),
    }, /* 27 */
    {
        ("Please insert the Memory Card\n"
         "before you insert the F-ZERO LICENSE CARD.\n"),
        "Read Write falied GER",
        "Read Write failed FRA",
        "Read Write failed SPA",
        "Read Write failed ITA",
        ("\x83\x81\x83\x82\x83\x8A\x81|\x83J\x81[\x83h\x82\xF0\x82\xB2\x8Eg\x97p\x82\xB7\x82\xE9\x95\xFB"
         "\x82\xCD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x90\xE6\x82\xC9\x8D\xB7\x82\xB5\x82"
         "\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2"),
    }, /* 28 */
};

/* .data 0x2F64: the pictures of the machine get screen's course row (one at random), of its part rows (body,
 * cockpit, booster) and of its machine row (machines 31 .. 40). */
static const u32 s_reward_course_bitmaps[6] = {
    BITMAP_ID(0x8D, 0x00), BITMAP_ID(0x8D, 0x01), BITMAP_ID(0x8D, 0x02),
    BITMAP_ID(0x8D, 0x03), BITMAP_ID(0x8D, 0x04), BITMAP_ID(0x8D, 0x05),
};
static const u32 s_reward_part_bitmaps[SEL_PART_NUM] = {
    BITMAP_ID(0x8D, 0x12),
    BITMAP_ID(0x8D, 0x11),
    BITMAP_ID(0x8D, 0x13),
};
static const u32 s_reward_machine_bitmaps[10] = {
    BITMAP_ID(0x8D, 0x06), BITMAP_ID(0x8D, 0x07), BITMAP_ID(0x8D, 0x08), BITMAP_ID(0x8D, 0x09),
    BITMAP_ID(0x8D, 0x0A), BITMAP_ID(0x8D, 0x0B), BITMAP_ID(0x8D, 0x0C), BITMAP_ID(0x8D, 0x0D),
    BITMAP_ID(0x8D, 0x0E), BITMAP_ID(0x8D, 0x0F),
};

/* .data 0x2FB0 */
static const char s_file_name[] = "pilotpoint.c";

/* port: the console reads fze.pilotpoint.rel from the disc every time the module starts, so the timers and flags
 * below (which the code never resets) start from these values on every visit. Natively the module's statics get the
 * same fresh .data and zeroed .bss before every load (dol/module_sections.h, dol/modules.c modules_fresh_data;
 * ctests game_module_data and game_module_sections). */
/* .data 0x3064 .. 0x3077: the machine get screen: the fade-out of its end (and of the "Canceled" message), the
 * frames left of the "no memory card" countdown, the opening of its window and the zoom-in of its model (once). */
static f32 s_machine_get_fade = 1.0f;
static s16 s_machine_get_timer = 3720;
static f32 s_machine_get_window = 0.1f;
/* (.data 0x3070: 0.1f, not used) */
static s32 s_machine_get_intro = 1;

/* .data 0x30EC .. 0x30F9: the memory card screen: the fade of its last message, the opening of its window, the
 * frames of the last message, the frames before A can give up, the frames left of its countdown. */
static f32 s_memcard_fade = 1.0f;
static f32 s_memcard_window = 0.1f;
static s16 s_memcard_end_frames = 30;
static s16 s_memcard_wait = 480;
static s16 s_memcard_timer = 3600;

/* .data 0x324C .. 0x3533: the notes of the arcade link under the password and game over screens
 * (pilotpoint_draw_card_notes), per language (the European languages have empty texts). Not referenced:
 * "Please unfasten your seatbelt.\n" (.data 0x3290), "Please take your cards.\n" (.data 0x3448) and
 * "Please take your F-ZERO LICENSE CARD.\n" (.data 0x3518), with their Japanese texts. */
/* .data 0x32FC: ライセンスカードが使用制限に達しました。 */
static const char s_license_expired_jp[] = "\x83\x89\x83"
                                           "C\x83Z\x83\x93\x83X\x83J\x81[\x83h\x82\xAA\x8Eg\x97p\x90\xA7\x8C\xC0\x82"
                                           "\xC9\x92"
                                           "B\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81"
                                           "B\n";
static const char* const s_texts_license_expired[PILOTPOINT_LANG_NUM] = {
    "Your F-ZERO LICENSE CARD has expired.\n", "", "", "", "", s_license_expired_jp,
};
/* .data 0x3370: このデータで引き続きプレイする場合は次回の */
static const char s_license_renew_jp[] = "\x82\xB1\x82\xCC\x83"
                                         "f\x81[\x83^\x82\xC5\x88\xF8\x82\xAB\x91\xB1\x82\xAB\x83v\x83\x8C\x83"
                                         "C\x82\xB7\x82\xE9\x8F\xEA\x8D\x87\x82\xCD\x8E\x9F\x89\xF1\x82\xCC\n";
static const char* const s_texts_license_renew[PILOTPOINT_LANG_NUM] = {
    "You can transfer your play data by renewing\n", "", "", "", "", s_license_renew_jp,
};
/* .data 0x33F0: プレイ時に「カードの引き継ぎ」を行ってください。 */
static const char s_license_next_time_jp[] = "\x83v\x83\x8C\x83"
                                             "C\x8E\x9E\x82\xC9\x81u\x83J\x81[\x83h\x82\xCC\x88\xF8\x82\xAB\x8Cp\x82"
                                             "\xAC\x81v\x82\xF0\x8Ds\x82\xC1\x82\xC4\x82\xAD"
                                             "\x82\xBE\x82\xB3\x82\xA2\x81"
                                             "B\n";
static const char* const s_texts_license_next_time[PILOTPOINT_LANG_NUM] = {
    "your F-ZERO LICENSE CARD when you play next time.\n", "", "", "", "", s_license_next_time_jp,
};
/* .data 0x34AC: メモリーカードを忘れずにお持ち帰りください */
static const char s_take_memcard_jp[] = "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x96Y\x82\xEA\x82\xB8\x82"
                                        "\xC9\x82\xA8\x8E\x9D\x82\xBF\x8B"
                                        "A\x82\xE8\x82\xAD\x82\xBE\x82\xB3\x82\xA2\n";
static const char* const s_texts_take_memcard[PILOTPOINT_LANG_NUM] = {
    "Please take your Memory Card.\n", "", "", "", "", s_take_memcard_jp,
};

/* ---- .bss ---- */

/* .bss 0x0: frames left in the current scene (pilotpoint_count_down counts it down). */
static s32 s_timer;
/* .bss 0x4: the result screen was ended with A after the count-up. */
static s32 s_result_done;
/* .bss 0x8: frame of the result screen's animation. */
static s32 s_result_frame;
/* .bss 0xC: y of the next row of the result screen. */
static s32 s_result_row_y;
/* .bss 0x10: rows the result screen shows. */
static s32 s_result_rows;
/* .bss 0x14: the light registry's buffer (light_init; "LightMain" task). */
static void* s_light_work;
/* .bss 0x1C, 0x20: the event lists of the module (pilotpoint_run_tasks runs them). */
/* .bss 0x18: the model of the machine get screen (model 10 of the "init/operation" archive of the language). */
static GmaModel* s_machine_get_model;
static EventList* s_tasks;
static EventList* s_tasks2;
/* .bss 0x24 .. 0x34: the result window opening (pilotpoint_prepare_update). */
static s32 s_window_w;
static s32 s_window_h;
static s32 s_window_w_speed;
static s32 s_window_h_speed;
static s32 s_window_fade; /* frames until the small frames are fully shown */
/* .bss 0x38, 0x3C: the CHAMPION and TARGET TIME categories are counted (both 0: they never are). */
static s32 s_target_time_enabled;
static s32 s_champion_enabled;
/* .bss 0x40: frame of the result screen at which the total is moved into the current points. */
static s32 s_result_count_frames;
/* .bss 0x44: the pilot points the next parts need. */
static s32 s_parts_goal;
/* .bss 0x48: the pilot points collected. */
static s32 s_pilot_points;
/* .bss 0x4C: the points of this race reach s_parts_goal (the garage follows). */
static s32 s_parts_reached;
/* .bss 0x50: frames left of "You have the required Pilot Points!". */
static s32 s_parts_notice_timer;
/* .bss 0x54: s_parts_goal when it was reached. */
static s32 s_parts_reached_goal;
/* .bss 0x58: the pilot's name. */
static char s_pilot_name[0x14];
/* .bss 0x6C, 0xAC: the pilot rank before and after the race. */
static char s_rank_name_old[0x40];
static char s_rank_name_new[0x40];
/* .bss 0xEC .. 0x100: the notices of the result screen: their flags and frames left. */
static s32 s_rank_up; /* "Pilot Rank upgraded!" */
static s32 s_rank_up_timer;
static s32 s_title_new_timer; /* "Promoted to Pilot Title!" */
static s32 s_title_up_timer;  /* "Pilot Title upgraded!" */
static s32 s_title_new;
static s32 s_title_up;
/* .bss 0x104, 0x108: the pilot rank (0 .. 39) before and after the race. */
static s32 s_rank_old;
static s32 s_rank_new;
/* .bss 0x10C: A was pressed while the garage faded in (set, never read). */
static s32 s_garage_fade_a_pressed;
/* .bss 0x110: the garage. */
static PilotPointGarage s_garage;
/* .bss 0x160: the number of its items. */
static PilotPointGarageCounts s_garage_counts;
/* .bss 0x180: the custom machine of the garage (its parts: the first unlocked part of each kind). */
static CustomMachine s_custom_machine;
/* .bss 0x8340 .. 0x8350: the models and views of the garage (pilotpoint_garage_load_models): the machines of
 * the part rows (twice), the views of the parts and of the machines, the pilot models of the machines offered
 * (three per machine: the pilot and its variants). */
static SelMachineDisp* s_garage_disps;
static SelMachineDisp* s_garage_disps_alt;
static CarView* s_garage_part_views;
static CarView* s_garage_machine_views;
static SelCar* s_garage_robs;
/* .bss 0x8354: the pilot models of the AX machine (the pilot and its variants). */
static SelCar s_ax_cars[3];
/* .bss 0x91F4, 0x9258: full-width and half-width views of the garage. */
static CarView s_view_full;
static CarView s_view_half;
/* .bss 0x92BC: frames since the garage started (input waits for the first 30). */
static s32 s_garage_frame;
/* .bss 0x92C0: 1 while the garage's message is shown (A or 300 frames close it). */
static s32 s_garage_message;
/* .bss 0x92C4: the camera of the garage's previews. */
static PilotPointPreviewCam s_preview_cam;
/* .bss 0x92E8, 0x92F0: the scissor boxes of the garage's machine sprite and of its pilot preview (set while those
 * sprites are drawn: pilotpoint_garage_scissor_machine, pilotpoint_garage_scissor_preview). */
static PilotPointScissor s_scissor_machine;
static PilotPointScissor s_scissor_preview;
/* .bss 0x92F8: the submode the garage goes to on the next frame (-1: none). */
static s32 s_garage_next_submode;
/* .bss 0x92FC: the rows of the machine get screen (ended by PP_REWARD_END). */
/* port: one more row than the original: pilotpoint_machine_get_update reads the row after the last one (on the
 * console the unused zero bytes after the array) */
static PilotPointReward s_rewards[PP_REWARD_NUM + 1];
/* .bss 0x9444 .. 0x9450: the machine get screen: its window closed, (never set), the row shown and the frame of
 * the row's animation. */
static u8 s_machine_get_window_done;
static u8 s_machine_get_skip;
static s16 s_machine_get_row;
static u8 s_machine_get_frame;
/* .bss 0x9452: the "pilotpoint_memcard_disp" task (pilotpoint_memcard_draw). */
static s16 s_memcard_task;
/* .bss 0x9454: the game data was handed to the memory card (until the card is pulled out). */
static s32 s_memcard_requested;
/* .bss 0x9459 .. 0x945C: set by pilotpoint_memcard_draw: (cleared, never read), (cleared, never read), "Now saving"
 * was shown, the game data was saved (no countdown until the card is pulled out). */
static u8 s_memcard_unk_9459;
static u8 s_memcard_unk_945A;
static u8 s_memcard_busy_shown;
static u8 s_memcard_saved;
/* .bss 0x9460: the F-ZERO LICENSE CARD has expired (pilotpoint_draw_card_notes shows the notes about it); only
 * cleared (by the password and game over screens): the arcade link that set it is not part of the game. */
static s32 s_license_card_expired;
/* .bss 0x9464: the AX record the password is made of. */
static AxRecord s_password_record;

/* ---------------------------------------------------------------------------------------------- */
/* Code                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* The sel module's set-up timer (sel_timer_set) with RaceSetup.flags 0x40000000 set during the call. */
static void pilotpoint_sel_timer_set(s32 frames) {
    u32 flags = g_race_setup.flags;

    g_race_setup.flags = flags | RACE_SETUP_FLAG_AX;
    sel_timer_set(frames);
    g_race_setup.flags = flags;
}

/* The game's random numbers (g_rand_seed, stepped inline by the original). */
static inline s32 pilotpoint_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* A colour of the part colour table (machine_color_get_default: 0xRRGGBBAA). */
static inline GXColor pilotpoint_color_from_u32(u32 value) {
    GXColor color;

    color.r = (u8)(value >> 24);
    color.g = (u8)(value >> 16);
    color.b = (u8)(value >> 8);
    color.a = (u8)value;
    return color;
}

/* 1 << n as the console's slw computes it (0 for n outside 0..31, e.g. -1). */
static inline u32 pilotpoint_bit(s16 n) { return ((u16)n & 0x3F) < 32 ? 1u << ((u16)n & 0x3F) : 0u; }

/* `value` wrapped into lo .. hi (above hi: lo, below lo: hi). */
static inline s16 pilotpoint_wrap(s32 value, s32 lo, s32 hi) {
    if (value > hi) {
        return (s16)lo;
    }
    if (value < lo) {
        return (s16)hi;
    }
    return (s16)value;
}

/* The price of a garage item in pilot points: a part 15000, a machine 20000, else -1. */
static inline s16 pilotpoint_garage_item_price(u32 flags) {
    if (flags & PP_GARAGE_ITEM_PART) {
        return PILOTPOINT_PRICE_PART;
    }
    if (flags & PP_GARAGE_ITEM_MACHINE) {
        return PILOTPOINT_PRICE_MACHINE;
    }
    return -1;
}

/* Whether a garage item can be picked with the pilot points: EXIT always, else its price against the fixed
 * PILOTPOINT_DEBUG_POINTS (so always). */
static inline s32 pilotpoint_garage_item_affordable(u32 flags) {
    s32 points = PILOTPOINT_DEBUG_POINTS;

    if (flags & PP_GARAGE_ITEM_EXIT) {
        return 1;
    }
    return pilotpoint_garage_item_price(flags) <= points ? 1 : 0;
}

/* A corner of the cursor frame (pilotpoint_draw_cursor): the sprite with image, position, anchors and colour. */
static void pilotpoint_cursor_piece(FontSprite* sprite, u32 id, s32 x, s32 y, s32 z, u32 flags, GXColor color) {
    sprite->x = (f32)x;
    sprite->y = (f32)y;
    sprite->z = (f32)z;
    sprite->id = id;
    sprite->flags = flags;
    sprite->color = color;
    sprite_put(sprite);
}

/* A piece of the wide cursor frame: the corner (u 0, 24 pixels) or the edge (u 24, 8 pixels, stretched 9.625
 * times) of the image. */
static void pilotpoint_cursor_sub_piece(FontSprite* sprite, u32 id, s16 u, s16 width, s32 stretch, s32 x, s32 y, s32 z,
                                        u32 flags, GXColor color) {
    *sprite = g_font_sprite_default;
    sprite->id = id;
    sprite_set_sub_image(sprite, id, u, 0, width, 20);
    sprite->x = (f32)x;
    sprite->y = (f32)y;
    sprite->z = (f32)z;
    if (stretch) {
        sprite->scale_x = sprite->scale_x * 9.625f;
    }
    sprite->flags = flags;
    sprite->color = color;
    sprite_put(sprite);
}

/* PP_GARAGE_FLAG_ON_EXIT from the item under the cursor. */
static inline void pilotpoint_garage_update_exit_flag(void) {
    u32 flags = s_garage.flags;
    u32 next = flags & ~PP_GARAGE_FLAG_ON_EXIT;

    if (s_garage.items[s_garage.cursor].flags & PP_GARAGE_ITEM_EXIT) {
        next = flags | PP_GARAGE_FLAG_ON_EXIT;
    }
    s_garage.flags = next;
}

/* Whether the blinking of the garage's last choice is over (s_garage.state frames after s_garage.choice_frame);
 * resets choice_frame to -1 once it is. */
static inline s32 pilotpoint_garage_choice_over(void) {
    if (s_garage.choice_frame == -1) {
        return 1;
    }
    if ((u32)(g_frame_counter - s_garage.choice_frame) > (u32)s_garage.state) {
        s_garage.choice_frame = -1;
        return 1;
    }
    return 0;
}

/* `value` limited to 0 .. 1 (0 for NaN). */
static inline f32 pilotpoint_clamp01(f32 value) {
    if (value >= 0.0f) {
        if (value <= 1.0f) {
            return value;
        }
        return 1.0f;
    }
    return 0.0f;
}

/* The light of the garage's previews: the menu light with its direction turned in the x-y plane. */
static void pilotpoint_load_preview_light(void) {
    LightDesc light = g_light_menu_desc;
    f32 x = g_light_menu_desc.dir.x * 0.7f;
    f32 y = g_light_menu_desc.dir.y * 0.7f;

    light.dir.x = x - y;
    light.dir.y = x + y;
    light.dir.z = g_light_menu_desc.dir.z;
    light_load_single(&light);
}

/* Tilts matrix A down and turns it about y once every 360 frames. */
static void pilotpoint_preview_turn(void) {
    mathutil_mtxA_rotate_x(0x2000);
    mathutil_mtxA_rotate_y((s16)(s32)(182.044449f * (f32)((u32)g_frame_counter % 360)));
}

/* Draws a pilot model of the garage (and its variants) at the origin, seen from the front. */
static void pilotpoint_draw_rob_preview(SelCar* car) {
    s16 machine = sel_find_machine_by_model(car->model);
    s16 v;

    s_preview_cam.eye.y = 0.83f;
    s_preview_cam.eye.x = (f32)(0.55 * -mathutil_sin(0xEEE));
    s_preview_cam.eye.z = (f32)(0.55 * -mathutil_sin(0x4EEE));
    s_preview_cam.at.x = 0.0f;
    if (machine == 10) {
        s_preview_cam.at.x = 0.0666666701f;
    }
    s_preview_cam.at.y = 0.83f;
    s_preview_cam.at.z = 0.0f;
    mathutil_mtxA_from_lookat_roll(&s_preview_cam.eye, &s_preview_cam.at, 0);
    mathutil_mtxA_to_mtxB();
    pilotpoint_load_preview_light();
    mathutil_mtxA_from_mtxB();
    car->pos.x = 0.0f;
    car->pos.y = 0.0f;
    car->pos.z = 0.0f;
    rob_draw(car);
    for (v = 0; v < (s16)sel_machine_get_kind(machine); v++) {
        /* port: as in the original the pointer advances by v + 1 cars (only correct for one variant) */
        car += v + 1;
        car->pos.x = 0.0f;
        car->pos.y = 0.0f;
        car->pos.z = 0.0f;
        rob_draw(car);
    }
}

/* The race kinds a PilotPointScoreDef row is shown for (PP_MODE_*) of the current race. */
static u8 pilotpoint_result_mode_mask(void) {
    return (g_race_setup.mode == RACE_SETUP_MODE_AX_RACE) ? PP_MODE_AX_RACE : PP_MODE_OTHER;
}

/* The small frames next to the rows of the result window (the sprite carries image, flags and alpha). */
static void pilotpoint_draw_row_frames(FontSprite* sprite) {
    sprite->x = 99.0f;
    sprite->y = 96.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 140.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 178.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 216.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 254.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 292.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 336.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 99.0f;
    sprite->y = 380.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 96.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 140.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 178.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 216.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 254.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 292.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
    sprite->x = 575.0f;
    sprite->y = 336.0f;
    sprite_put_frame(sprite, 98.0f, 42.0f, 8.0f, 8.0f);
    sprite->x = 541.0f;
    sprite->y = 380.0f;
    sprite_put_frame(sprite, 30.0f, 30.0f, 8.0f, 8.0f);
}

/* Opacity of the old pilot rank while a notice of the result screen runs (frames left: 0 below 18). */
static f32 pilotpoint_rank_fade_alpha(s32 frames) {
    f64 t = (f32)(frames - 18.0) / 18.0;

    return (f32)(t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t));
}

/* Opacity of a row part of the result screen that starts at `start` and fades in over `frames` frames. */
static f32 pilotpoint_row_alpha(u32 start, s32 frames) {
    if (start > (u32)s_result_frame) {
        return 0.0f;
    }
    if (start + frames <= (u32)s_result_frame) {
        return 1.0f;
    }
    return (f32)((u32)s_result_frame - start) / (f32)frames;
}

/* Module start: the light registry, the event lists, the module's bitmaps and the music. */
/* @orig pilotpoint 0x00000000 */
void pilotpoint_prolog(void) {
    GameSettings settings;

    g_driver_module_tasks = pilotpoint_count_down;
    g_driver_module_frame = pilotpoint_run_tasks;
    g_driver_scene_start = pilotpoint_scene_start;
    s_light_work = alloc_malloc(g_main_heap, light_set_limits(0x20, 0x20, 0x40), s_file_name, 787);
    light_init(s_light_work);
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(PILOTPOINT_TASK_NUM), s_file_name, 788);
    event_init(s_tasks, PILOTPOINT_TASK_NUM);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(PILOTPOINT_TASK_NUM), s_file_name, 789);
    event_init(s_tasks2, PILOTPOINT_TASK_NUM);
    event_set_list(s_tasks2);
    event_add("LightMain", light_reset, s_light_work, PILOTPOINT_EVENT_LEVEL_LIGHT);
    game_load_extra_gma(PILOTPOINT_EXTRA_GMA);
    bitmap_heap_create(PILOTPOINT_BITMAP_HEAP);
    bitmap_load_scene(13);
    bitmap_load_scene(1);
    bitmap_pool_open(PILOTPOINT_BITMAP_POOL, 0);
    g_game_next_submode = SMD_PP_PREPARE;
    screen2d_set_fade_alpha(0.0f);
    print_clear();
    sound_open();
    sound_bgm_play(g_sound_streams->adxt[0], PILOTPOINT_BGM);
    pilotpoint_get_player();
    game_get_settings(&settings);
}

/* Module end. */
/* @orig pilotpoint 0x00000188 */
void pilotpoint_epilog(void) {
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    bitmap_pool_close(PILOTPOINT_BITMAP_POOL);
    bitmap_free_scene(1);
    bitmap_free_scene(13);
    bitmap_heap_destroy(PILOTPOINT_BITMAP_HEAP);
    game_free_extra_gma(PILOTPOINT_EXTRA_GMA);
    sound_close();
    alloc_free(g_main_heap, s_light_work, s_file_name, 860);
    s_light_work = NULL;
}

/* Driver hook (g_driver_module_frame): runs the two event lists. */
/* @orig pilotpoint 0x00000220 */
void pilotpoint_run_tasks(void) {
    event_set_list(s_tasks);
    event_run();
    debug_set_event_flag();
    event_set_list(s_tasks2);
    event_run();
}

/* Driver hook (g_driver_module_tasks): counts the scene's frames and the sel module's set-up timer down. */
/* @orig pilotpoint 0x00000268 */
void pilotpoint_count_down(void) {
    s32 timer = g_race_setup.timer;

    s_timer--;
    if (timer != -1) {
        g_race_setup.timer = timer - 1;
    }
}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig pilotpoint 0x000002A0 */
void pilotpoint_scene_start(void) {
    const PilotPointScene* scene = &s_scenes[g_game_submode - SMD_PP_PREPARE];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* SMD_PP_PREPARE: the result window opens (60 frames). */
/* @orig pilotpoint 0x000002FC */
void pilotpoint_prepare_init(void) {
    s_timer = PILOTPOINT_PREPARE_FRAMES;
    s_window_w = 24;
    s_window_h = 24;
    s_window_w_speed = 16;
    s_window_h_speed = 16;
    s_window_fade = 12;
    pilotpoint_sel_timer_set(PILOTPOINT_PREPARE_TIMER);
    sound_se_play(PILOTPOINT_SE_OPEN);
}

/* SMD_PP_PREPARE: the window grows (first in height, then in width) up to the size of the result screen,
 * then the small frames of the rows fade in; at the end of s_timer the result screen follows. */
/* @orig pilotpoint 0x00000380 */
void pilotpoint_prepare_update(void) {
    FontSprite sprite;
    f32 alpha;

    sel_disp_bg(0);
    sel_disp_frame();
    sel_disp_memcard_slots();
    sel_disp_help_icons(0x1000000, 1);
    sel_disp_title_bar_full(s_title_texts[g_language]);
    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_LOGO;
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_FRAME;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    s_window_h += s_window_h_speed;
    if (s_window_h > PILOTPOINT_WINDOW_H) {
        s_window_h = PILOTPOINT_WINDOW_H;
        s_window_w += s_window_w_speed;
    }
    if (s_window_w > PILOTPOINT_WINDOW_W) {
        s_window_w = PILOTPOINT_WINDOW_W;
    }
    sprite.x = 320.0f;
    sprite.y = 216.0f;
    sprite_put_frame(&sprite, (f32)s_window_w, (f32)s_window_h, 8.0f, 8.0f);
    sprite.x = 320.0f;
    sprite.y = 96.0f;
    sprite_put_frame(&sprite, (f32)s_window_w, 38.0f, 8.0f, 8.0f);
    sprite.x = 320.0f;
    sprite.y = 336.0f;
    sprite_put_frame(&sprite, (f32)s_window_w, 38.0f, 8.0f, 8.0f);
    sprite.x = 320.0f;
    sprite.y = 380.0f;
    sprite_put_frame(&sprite, (f32)s_window_w, 38.0f, 8.0f, 8.0f);

    if (s_window_w == PILOTPOINT_WINDOW_W && s_window_h == PILOTPOINT_WINDOW_H) {
        alpha = (12.0 - s_window_fade) / 12.0;
        if (alpha > 1.0f) {
            alpha = 1.0f;
        }
        sprite.alpha = alpha;
        pilotpoint_draw_row_frames(&sprite);
        s_window_fade--;
    }
    if (s_timer < 0) {
        g_game_next_submode = SMD_PP_RESULT_POINT;
    }
}

/* Exit function of SMD_PP_PREPARE (the "prepare" scene); it does nothing. */
/* @orig pilotpoint 0x00000900 */
void pilotpoint_prepare_exit(void) {}

/* SMD_PP_RESULT_POINT: the points of the race per category (from the player's GameRacerResult, the time attack
 * ranking and the staff ghost), the rows to show and the count-up speeds, the pilot's name and ranks. */
/* @orig pilotpoint 0x00000904 */
void pilotpoint_result_init(void) {
    GameSettings settings;
    GameRacerResult* result;
    PilotPointScore* score;
    s32 rank;
    s32 total;
    s32 i;
    s32 j;
    u8 modes;

    s_target_time_enabled = 0;
    s_champion_enabled = 0;
    for (i = 0; i < PP_SCORE_NUM; i++) {
        s_scores[i].points = 0;
        s_scores[i].step = 0;
        s_scores[i].pending = 0;
    }
    game_get_settings(&settings);
    result = &settings.results[pilotpoint_get_player()];
    s_scores[PP_SCORE_PLACE].points = ((s16)result->pilot_points[0] / 10) * 10;
    s_scores[PP_SCORE_DESTROY].points = ((s16)result->pilot_points[1] / 10) * 10;
    s_scores[PP_SCORE_TOTAL_TIME].points = ((s16)result->pilot_points[2] / 10) * 10;
    if (settings.race_kind == 2) {
        rank = ranking_get_new_record_rank() + 1;
        if (rank == 0 || !(settings.flags & GAME_SETTINGS_FLAG_RECORD)) {
            s_scores[PP_SCORE_RANK_IN].points = 0;
        } else if (rank == 1) {
            s_scores[PP_SCORE_RANK_IN].points = 5000;
        } else if (rank == 2) {
            s_scores[PP_SCORE_RANK_IN].points = 4000;
        } else if (rank == 3) {
            s_scores[PP_SCORE_RANK_IN].points = 3000;
        } else if (rank == 4) {
            s_scores[PP_SCORE_RANK_IN].points = 2000;
        } else if (rank == 5) {
            s_scores[PP_SCORE_RANK_IN].points = 1500;
        } else if (rank >= 6 && rank <= 30) {
            s_scores[PP_SCORE_RANK_IN].points = 999 - (rank - 5) * 10;
        } else {
            s_scores[PP_SCORE_RANK_IN].points = 0;
        }
    } else {
        s_scores[PP_SCORE_RANK_IN].points = 0;
    }
    s_scores[PP_SCORE_RANK_IN].points = (s_scores[PP_SCORE_RANK_IN].points / 10) * 10;
    s_scores[PP_SCORE_SAFE_DRIVING].points = ((s16)result->pilot_points[4] / 10) * 10;
    s_scores[PP_SCORE_BOOSTER].points = ((s16)result->pilot_points[5] / 10) * 10;
    s_scores[PP_SCORE_MAX_SPEED].points = ((s16)result->speed_points / 10) * 10;
    if (s_champion_enabled != 0) {
        s_scores[PP_SCORE_CHAMPION].points = ((s32)result->win_points / 10) * 10;
    } else {
        s_scores[PP_SCORE_CHAMPION].points = 0;
    }
    if (s_target_time_enabled != 0) {
        s_scores[PP_SCORE_TARGET_TIME].points = ((s32)result->target_points / 10) * 10;
    } else {
        s_scores[PP_SCORE_TARGET_TIME].points = 0;
    }
    if (settings.race_kind == 2) {
        if (ghost_get_staff_result() == 1 && result->placing[0] != 0xFE) {
            s_scores[PP_SCORE_STAFF_GHOST].points = 50000;
        } else {
            s_scores[PP_SCORE_STAFF_GHOST].points = 0;
        }
    } else {
        s_scores[PP_SCORE_STAFF_GHOST].points = 0;
    }
    s_scores[PP_SCORE_SPECIAL].points = ((s16)result->special_points / 10) * 10;
    if (settings.race_kind == 2 && ghost_get_staff_result() == 0 && ghost_get_result() == 1) {
        if (g_race_setup.ax_ghost == RACE_SETUP_AX_GHOST_TOP_RANKING) {
            s_scores[PP_SCORE_SPECIAL].points += 3000;
        } else if (g_race_setup.ax_ghost == RACE_SETUP_AX_GHOST_MACHINE_BEST) {
            s_scores[PP_SCORE_SPECIAL].points += 2000;
        } else if (g_race_setup.ax_ghost == RACE_SETUP_AX_GHOST_FASTER) {
            s_scores[PP_SCORE_SPECIAL].points += 1000;
        }
    }

    modes = pilotpoint_result_mode_mask();
    g_race_setup.ax_ghost = RACE_SETUP_AX_GHOST_NONE;
    s_result_rows = 0;
    for (i = 0; i < PP_SCORE_NUM; i++) {
        const PilotPointScoreDef* def = &s_score_defs[i];

        score = &s_scores[def->score];
        if ((score->points + score->pending != 0 || def->hide_if_zero == 0) && (def->modes & modes) &&
            def->score != PP_SCORE_TOTAL && def->score != PP_SCORE_CURRENT && def->score != PP_SCORE_UNTIL_PARTS) {
            s_result_rows++;
        }
    }
    s_result_count_frames = (s32)(60.0 + 25.0 * s_result_rows);

    /* the points become the pending points, counted up in points_frames - 1 frames */
    total = 0;
    for (i = 0; i < PP_SCORE_NUM; i++) {
        for (j = 0; j < PP_SCORE_NUM; j++) {
            if (s_score_defs[j].score == i) {
                break;
            }
        }
        s_scores[i].pending = s_scores[i].points;
        total += s_scores[i].points;
        s_scores[i].step = s_scores[i].pending / (s_score_defs[j].points_frames - 1);
        s_scores[i].points = 0;
    }
    s_scores[PP_SCORE_CURRENT].points = PILOTPOINT_DEBUG_POINTS;
    s_parts_goal = 100000;
    s_pilot_points = PILOTPOINT_DEBUG_POINTS;
    s_scores[PP_SCORE_UNTIL_PARTS].points = 100;
    s_parts_reached = 0;
    s_parts_notice_timer = 0;
    s_scores[PP_SCORE_TOTAL].step = (s32)(total / 29.0);
    if (s_pilot_points + total - s_parts_goal >= 0) {
        s_parts_reached = 1;
        s_parts_notice_timer = PILOTPOINT_NOTICE_FRAMES;
        s_parts_reached_goal = s_parts_goal;
    }
    (void)s_parts_reached_goal; /* port: never read by the game; silences -Wunused-but-set-global */

    /* (placeholder names of the pilot and its ranks: ちょのふじこきょ, いろはにライセンス, ほへとライセンス) */
    sprintf(s_pilot_name, "\x82\xBF\x82\xE6\x82\xCC\x82\xD3\x82\xB6\x82\xBA\x82\xAB\x82\xE6");
    sprintf(s_rank_name_old,
            "\x82\xA2\x82\xEB\x82\xCD\x82\xC9\x83\x89\x83"
            "C\x83Z\x83\x93\x83X");
    sprintf(s_rank_name_new,
            "\x82\xD9\x82\xD6\x82\xC6\x83\x89\x83"
            "C\x83Z\x83\x93\x83X");
    if (total >= 0) {
        s_rank_up = 0;
        s_rank_up_timer = 0;
    }
    s_title_new_timer = 0;
    s_title_up_timer = 0;
    s_title_new = 0;
    s_title_up = 0;
    if (s_rank_old < PILOTPOINT_RANK_TITLE && s_rank_new >= PILOTPOINT_RANK_TITLE) {
        s_title_new = 1;
        s_title_new_timer = PILOTPOINT_NOTICE_FRAMES;
        s_rank_up = 0;
        s_rank_up_timer = 0;
    } else if (s_rank_old != s_rank_new && s_rank_new >= PILOTPOINT_RANK_TITLE) {
        s_title_up = 1;
        s_title_up_timer = PILOTPOINT_NOTICE_FRAMES;
        s_rank_up = 0;
        s_rank_up_timer = 0;
    }
    pilotpoint_result_init_empty();
    s_timer = PILOTPOINT_RESULT_FRAMES;
    s_result_frame = 0;
    s_result_done = 0;
    pilotpoint_sel_timer_set(PILOTPOINT_RESULT_TIMER);
}

/* SMD_PP_RESULT_POINT: the result screen. The pilot line (name, pilot rank, crossfading to the new rank while
 * a notice runs), then the rows fade in one after the other while their points are counted up into the
 * total; after s_result_count_frames the total moves into the current pilot points. The notices (new rank,
 * parts reached, pilot title) follow; A skips the count-up, a second A ends the screen. At the end: the
 * garage if the parts are reached, else the memory card, the game over screen or the password. */
/* @orig pilotpoint 0x00001090 */
void pilotpoint_result_update(void) {
    FontSprite sprite;
    FontSprite frame;
    const PilotPointScoreDef* def;
    const PilotPointLabel* label;
    PilotPointScore* score;
    PilotPointScore* total;
    u32 serial[2];
    u32 start;
    u32 i;
    s32 row_shown;
    f32 alpha;
    f64 limit;
    u8 modes;

    sel_disp_bg(0);
    sel_disp_frame();
    sel_disp_memcard_slots();
    sel_disp_help_icons(0x1000000, 1);
    sel_disp_title_bar_full(s_title_texts[g_language]);
    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_LOGO;
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);

    frame = g_font_sprite_default;
    frame.id = PILOTPOINT_BMP_FRAME;
    frame.flags = PILOTPOINT_SPRITE_CENTERED;
    frame.x = 320.0f;
    frame.y = 96.0f;
    sprite_put_frame(&frame, (f32)PILOTPOINT_WINDOW_W, 38.0f, 8.0f, 8.0f);
    frame.x = 320.0f;
    frame.y = 216.0f;
    sprite_put_frame(&frame, (f32)PILOTPOINT_WINDOW_W, (f32)PILOTPOINT_WINDOW_H, 8.0f, 8.0f);
    frame.x = 320.0f;
    frame.y = 336.0f;
    sprite_put_frame(&frame, (f32)PILOTPOINT_WINDOW_W, 38.0f, 8.0f, 8.0f);
    frame.x = 320.0f;
    frame.y = 380.0f;
    sprite_put_frame(&frame, (f32)PILOTPOINT_WINDOW_W, 38.0f, 8.0f, 8.0f);
    pilotpoint_draw_row_frames(&frame);

    /* the pilot line: name and pilot rank */
    modes = pilotpoint_result_mode_mask();
    font_print_reset();
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    font_print_set_style(2);
    if (s_rank_up != 0 && s_rank_up_timer < PILOTPOINT_NOTICE_FADE) {
        alpha = pilotpoint_rank_fade_alpha(s_rank_up_timer);
    } else if (s_title_new != 0 && s_title_new_timer < PILOTPOINT_NOTICE_FADE) {
        alpha = pilotpoint_rank_fade_alpha(s_title_new_timer);
    } else if (s_title_up != 0 && s_title_up_timer < PILOTPOINT_NOTICE_FADE) {
        alpha = pilotpoint_rank_fade_alpha(s_title_up_timer);
    } else {
        alpha = 1.0f;
    }
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_align(8);
    font_print_set_color(PILOTPOINT_COLOR_LABEL);
    font_print_set_pos(136.0f, 96.0f);
    font_printf("%s ", s_texts_name[g_language]);
    font_print_set_scale(0.5f, 0.55f);
    font_print_set_color(PILOTPOINT_COLOR_TEXT);
    font_printf_fit_width("%s", 108.0f, s_pilot_name);
    font_print_set_alpha(1.0f);

    font_print_set_scale(0.5f, 0.5f);
    font_print_set_color(PILOTPOINT_COLOR_LABEL);
    font_print_set_pos(300.0f, 96.0f);
    font_printf_fit_width("%s ", 80.0f, s_texts_pilot_rank[g_language]);
    font_print_set_scale(0.5f, 0.55f);
    font_print_set_color(PILOTPOINT_COLOR_TEXT);
    font_print_set_alpha(alpha);
    font_print_set_pos(400.0f, 96.0f);
    font_printf_fit_width("%s", 108.0f, s_rank_name_old);
    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_RANKS;
    sprite_grid_set(0, 0, 20, 20, 10, 4);
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(s_rank_old % 10), (s16)(s_rank_old / 10));
    sprite.x = 388.0f;
    sprite.y = 97.0f;
    sprite.z = 0.05f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.alpha = alpha;
    sprite_put(&sprite);
    font_print_set_alpha(1.0f);

    font_print_set_scale(0.5f, 0.5f);
    font_print_set_color(PILOTPOINT_COLOR_LABEL);
    font_print_set_pos(300.0f, 96.0f);
    font_printf_fit_width("%s ", 80.0f, s_texts_pilot_rank[g_language]);
    font_print_set_scale(0.5f, 0.55f);
    font_print_set_color(PILOTPOINT_COLOR_TEXT);
    alpha = 1.0f - alpha;
    font_print_set_alpha(alpha);
    font_print_set_pos(400.0f, 96.0f);
    font_printf_fit_width("%s", 108.0f, s_rank_name_new);
    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_RANKS;
    sprite_grid_set(0, 0, 20, 20, 10, 4);
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(s_rank_new % 10), (s16)(s_rank_new / 10));
    sprite.x = 388.0f;
    sprite.y = 97.0f;
    sprite.z = 0.05f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.alpha = alpha;
    sprite_put(&sprite);
    font_print_set_alpha(1.0f);

    /* the rows */
    font_print_reset();
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    s_result_row_y = PILOTPOINT_ROW_Y;
    start = 0;
    for (i = 0; i < PP_SCORE_NUM; i++) {
        def = &s_score_defs[i];
        score = &s_scores[def->score];
        label = &s_score_labels[def->score];
        row_shown = FALSE;
        if ((score->points + score->pending == 0 && def->hide_if_zero != 0) || !(def->modes & modes)) {
            continue;
        }

        /* the label */
        font_print_set_color(PILOTPOINT_COLOR_LABEL);
        font_print_set_align(8);
        if (label->y == 0) {
            font_print_set_pos((f32)label->x, (f32)s_result_row_y);
        } else {
            font_print_set_pos((f32)label->x, (f32)label->y);
        }
        font_print_set_scale(label->scale_x, label->scale_y);
        alpha = pilotpoint_row_alpha(start, def->label_frames);
        if (alpha > 0.0f && label->x != -1 && label->y != -1) {
            if (alpha < 1.0f) {
                sound_se_play(PILOTPOINT_SE_LABEL);
            }
            if (def->score == PP_SCORE_UNTIL_PARTS && s_scores[PP_SCORE_UNTIL_PARTS].points <= 0) {
                font_print_set_color(PILOTPOINT_COLOR_PARTS_GAINED);
                pilotpoint_result_draw_label(&s_label_parts_gained, 1.0f);
                font_print_set_color(PILOTPOINT_COLOR_LABEL);
            } else {
                pilotpoint_result_draw_label(label, alpha);
                if (def->score != PP_SCORE_TOTAL && def->score != PP_SCORE_CURRENT &&
                    def->score != PP_SCORE_UNTIL_PARTS) {
                    row_shown = TRUE;
                }
            }
        }
        start += def->label_frames;

        /* the points */
        font_print_set_align(10);
        font_print_set_color(PILOTPOINT_COLOR_TEXT);
        if (score->y == 0) {
            font_print_set_pos((f32)score->x, (f32)s_result_row_y);
        } else {
            font_print_set_pos((f32)score->x, (f32)score->y);
        }
        font_print_set_scale(score->scale_x, score->scale_y);
        alpha = pilotpoint_row_alpha(start, def->points_frames);
        if (alpha > 0.0f) {
            if (def->score != PP_SCORE_TOTAL && def->score != PP_SCORE_CURRENT && def->score != PP_SCORE_UNTIL_PARTS) {
                if (score->step >= 0 ? score->pending <= score->step : score->pending >= score->step) {
                    score->points += score->pending;
                    s_scores[PP_SCORE_TOTAL].points += score->pending;
                    if (score->step != 0 || score->pending != 0) {
                        sound_se_play(PILOTPOINT_SE_COUNT_DONE);
                    }
                    score->pending = 0;
                    score->step = 0;
                } else {
                    score->points += score->step;
                    s_scores[PP_SCORE_TOTAL].points += score->step;
                    score->pending -= score->step;
                    sound_se_play(PILOTPOINT_SE_COUNT_STEP);
                }
            }
            if (def->score != PP_SCORE_UNTIL_PARTS || s_scores[PP_SCORE_UNTIL_PARTS].points > 0) {
                pilotpoint_result_draw_points(score, alpha);
                if (def->score != PP_SCORE_TOTAL && def->score != PP_SCORE_CURRENT &&
                    def->score != PP_SCORE_UNTIL_PARTS) {
                    row_shown = TRUE;
                }
            }
        }
        start += def->points_frames + def->wait_frames;
        if (row_shown) {
            s_result_row_y += PILOTPOINT_ROW_H;
        }
    }

    /* the total moves into the current pilot points */
    if (s_result_frame >= s_result_count_frames) {
        total = &s_scores[PP_SCORE_TOTAL];
        if (total->step > 0 ? total->points <= total->step : total->points >= total->step) {
            s_scores[PP_SCORE_CURRENT].points += total->points;
            s_pilot_points += total->points;
            if (total->step != 0 || total->points != 0) {
                sound_se_play(PILOTPOINT_SE_TOTAL_DONE);
            }
            total->step = 0;
            total->points = 0;
        } else {
            total->points -= total->step;
            s_scores[PP_SCORE_CURRENT].points += total->step;
            s_pilot_points += total->step;
            sound_se_play(PILOTPOINT_SE_TOTAL_STEP);
        }
    }
    s_scores[PP_SCORE_UNTIL_PARTS].points = s_parts_goal - s_pilot_points;
    if (s_scores[PP_SCORE_UNTIL_PARTS].points < 0) {
        s_scores[PP_SCORE_UNTIL_PARTS].points = 0;
    }

    /* the notices (the frame counter stands still while one runs) */
    limit = 90.0 + s_result_count_frames;
    if (s_result_frame >= limit && s_rank_up_timer > 0) {
        if (s_rank_up_timer == PILOTPOINT_NOTICE_FRAMES) {
            sound_se_play(PILOTPOINT_SE_RANK_UP);
        }
        s_rank_up_timer--;
        s_result_frame--;
        sprite_queue_draw();
        pilotpoint_result_notice_rank_up(s_rank_up_timer);
    } else if (s_result_frame >= limit && s_parts_notice_timer > 0) {
        s_parts_notice_timer--;
        s_result_frame--;
        sprite_queue_draw();
        pilotpoint_result_notice_parts(s_parts_notice_timer);
    } else if (s_result_frame >= limit && s_title_new_timer > 0) {
        s_title_new_timer--;
        s_result_frame--;
        sprite_queue_draw();
        pilotpoint_result_notice_title_new(s_title_new_timer);
    } else if (s_result_frame >= limit && s_title_up_timer > 0) {
        s_title_up_timer--;
        s_result_frame--;
        sprite_queue_draw();
        pilotpoint_result_notice_title_up(s_title_up_timer);
    }

    /* A: skip the count-up, or (once it is done) end the screen */
    if (s_result_done == 0 && (g_pad_buttons_all.pressed & PAD_BUTTON_A)) {
        limit = 30.0 + s_result_count_frames;
        if (s_result_frame < limit) {
            s_result_frame = (s32)(2.0 + limit);
            s_timer = PILOTPOINT_RESULT_SKIP_FRAMES - s_result_frame;
            for (i = 0; i < PP_SCORE_NUM; i++) {
                def = &s_score_defs[i];
                score = &s_scores[def->score];
                if (def->score != PP_SCORE_TOTAL && def->score != PP_SCORE_CURRENT &&
                    def->score != PP_SCORE_UNTIL_PARTS) {
                    score->points += score->pending;
                    s_scores[PP_SCORE_TOTAL].points += score->pending;
                    score->pending = 0;
                }
            }
            for (i = 0; i < PP_SCORE_NUM; i++) {
                def = &s_score_defs[i];
                if (def->score == PP_SCORE_TOTAL || def->score == PP_SCORE_CURRENT ||
                    def->score == PP_SCORE_UNTIL_PARTS) {
                    /* (the original has the same code for a positive and a non-positive total) */
                    s_scores[PP_SCORE_CURRENT].points += s_scores[PP_SCORE_TOTAL].points;
                    s_scores[PP_SCORE_TOTAL].step = 0;
                    s_pilot_points += s_scores[PP_SCORE_TOTAL].points;
                    s_scores[PP_SCORE_TOTAL].points = 0;
                }
            }
            pilotpoint_sel_timer_set(s_timer);
        } else {
            s_result_done = 1;
            pilotpoint_sel_timer_set(0);
        }
    }

    s_result_frame++;
    if (s_scores[PP_SCORE_TOTAL].points == 0 && s_result_frame >= 30.0 + s_result_count_frames &&
        s_rank_up_timer <= 0 && s_parts_notice_timer <= 0 && s_title_new_timer <= 0 && s_title_up_timer <= 0 &&
        s_timer > PILOTPOINT_RESULT_END_FRAMES) {
        s_timer = PILOTPOINT_RESULT_END_FRAMES;
    }

    if (s_result_done != 0 || s_timer <= 0) {
        if (s_parts_reached != 0) {
            g_game_next_submode = SMD_PP_GARAGE;
        } else {
            serial[1] = 0;
            serial[0] = 0;
            if (g_memcard_boot_check != 0 && memcard_get_game_serial(serial) != 0) {
                g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
                g_game_next_submode = SMD_PP_MACHINE_GET;
            } else if (pilotpoint_has_password() == 0) {
                g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
                g_game_next_submode = SMD_PP_GAMEOVER;
            } else {
                g_sound_bgm_flags |= SOUND_SE_FADE_OUT;
                g_game_next_submode = SMD_PP_PASSWORD;
            }
        }
    }
}

/* Exit function of SMD_PP_RESULT_POINT (the "result_point" scene); it does nothing. */
/* @orig pilotpoint 0x0000258C */
void pilotpoint_result_exit(void) {}

/* SMD_PP_GARAGE (pilotpoint_garage_init): picks the items of the garage at random (two parts of each kind that are not
 * the AX machine's part, not among the excluded colour numbers and not twice the same, and a machine), makes the
 * player's custom machine the AX machine in a random colour variant and the garage's custom machine the first
 * unlocked parts. */
/* @orig pilotpoint 0x00002590 */
void pilotpoint_garage_setup(void) {
    u32 mask = s_garage_config.part_mask;
    s16 part_items = 0;
    s16 machine_items = 0;
    u8 extra;
    u32 used[SEL_PART_NUM];
    u8 picks[SEL_PART_NUM][3];
    PilotPointGarageItem* item;
    CustomMachine* machine;
    s16 kind;
    s16 i;
    s16 n;
    s16 m;
    s16 variant;
    s32 base;
    u8 player;

    mem_set_fast(used, 0, sizeof(used));
    mem_set_fast(picks, 0, sizeof(picks));
    ax_random_colors(&picks[0][0], &picks[0][1], &picks[0][2], &picks[1][0], &picks[1][1], &picks[1][2], &picks[2][0],
                     &picks[2][1], &picks[2][2], &extra);
    picks[0][0] = (u8)sel_get_part_of_kind_flags(picks[0][0], 0, mask);
    picks[0][1] = (u8)sel_get_part_of_kind_flags(picks[0][1], 0, mask);
    picks[0][2] = (u8)sel_get_part_of_kind_flags(picks[0][2], 0, mask);
    picks[1][0] = (u8)sel_get_part_of_kind_flags(picks[1][0], 1, mask);
    picks[1][1] = (u8)sel_get_part_of_kind_flags(picks[1][1], 1, mask);
    picks[1][2] = (u8)sel_get_part_of_kind_flags(picks[1][2], 1, mask);
    picks[2][0] = (u8)sel_get_part_of_kind_flags(picks[2][0], 2, mask);
    picks[2][1] = (u8)sel_get_part_of_kind_flags(picks[2][1], 2, mask);
    picks[2][2] = (u8)sel_get_part_of_kind_flags(picks[2][2], 2, mask);

    /* port: 0x50 / 0x40 bytes on the console (same layout natively) */
    mem_set_fast(&s_garage, 0, sizeof(s_garage));
    mem_copy_fast(s_garage.items, s_garage_items_init, sizeof(s_garage.items));
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_PART) {
            part_items++;
        }
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_MACHINE) {
            machine_items++;
        }
    }
    s_garage.flags |= PP_GARAGE_FLAG_ON_EXIT;
    s_garage_counts.machines = machine_items;
    s_garage.return_cursor = 1;
    s_garage_counts.per_kind = part_items / 3;
    s_garage_counts.per_kind_rows = (s16)(part_items / 3) + 1;
    s_garage_counts.machine_rows = machine_items + 1;

    kind = 0;
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        item = &s_garage.items[i];
        if (item->flags & PP_GARAGE_ITEM_PART) {
            do {
                item->id = sel_get_random_part(kind, mask, SEL_PART_FLAG_EXCLUDED);
            } while (item->id == picks[kind][0] || item->id == picks[kind][1] || item->id == picks[kind][2] ||
                     item->id == sel_get_part_of_kind_flags((s16)ax_machine_get_part(kind), kind, mask) ||
                     (used[kind] & pilotpoint_bit(sel_get_part_index_in_kind_flags(item->id, kind, mask))));
            used[kind] |= pilotpoint_bit(sel_get_part_index_in_kind_flags(item->id, kind, mask));
            if (item->flags & PP_GARAGE_ITEM_LAST) {
                kind++;
            }
        }
        if (item->flags & PP_GARAGE_ITEM_MACHINE) {
            do {
                item->id = sel_get_random_machine();
            } while (item->id == (s16)ax_machine_get_part(3) || item->id == extra);
        }
    }

    picks[0][0] = (u8)s_garage.items[1].id;
    picks[0][1] = (u8)s_garage.items[2].id;
    picks[1][0] = (u8)s_garage.items[3].id;
    picks[1][1] = (u8)s_garage.items[4].id;
    picks[2][0] = (u8)s_garage.items[5].id;
    picks[2][1] = (u8)s_garage.items[6].id;
    variant = (s16)(pilotpoint_rand() & 3);

    /* the player's custom machine: the AX machine's parts in the colour variant */
    player = pilotpoint_get_player();
    machine = &game_get_custom_machines()[player];
    machine->flags |= CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS;
    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        machine->parts[kind].part_id = (u8)sel_get_part_of_kind_flags((s16)ax_machine_get_part(kind), kind, mask);
    }
    sel_set_custom_part_colors(pilotpoint_get_player(), variant);

    /* the garage's custom machine: the first unlocked part of each kind */
    base = variant % 4;
    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        for (n = 0; n < 25; n++) {
            if ((sel_get_part_flags(sel_get_part_of_kind_flags(n, kind, mask)) & SEL_PART_FLAG_AX_GARAGE) &&
                !(sel_get_part_flags(sel_get_part_of_kind_flags(n, kind, mask)) & SEL_PART_FLAG_EXCLUDED)) {
                s_custom_machine.parts[kind].part_id = (u8)sel_get_part_of_kind_flags(n, kind, mask);
                for (m = 0; m < SEL_PART_COLOR_NUM; m++) {
                    s_custom_machine.parts[kind].color[m] = pilotpoint_color_from_u32(
                        machine_color_get_default(s_custom_machine.parts[kind].part_id, (s16)(base + m)));
                }
                break;
            }
        }
    }
    s_custom_machine.flags |= CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS;
    switch (variant) {
        case 0:
            s_garage_config.color_mask = 0x80000000u;
            break;
        case 1:
            s_garage_config.color_mask = 0x40000000u;
            break;
        case 2:
            s_garage_config.color_mask = 0x20000000u;
            break;
        case 3:
            s_garage_config.color_mask = 0x10000000u;
            break;
        default:
            s_garage_config.color_mask = 0x80000000u;
            break;
    }
    pilotpoint_garage_set_state(15);
}

/* The parts chosen (or under the cursor) become the parts of the garage's rows; the chosen parts and machines
 * are collected (the results are not used) and the player's custom machine is marked valid. */
/* @orig pilotpoint 0x00002AFC */
void pilotpoint_garage_apply_choice(void) {
    s16 body;
    s16 cockpit;
    s16 booster;
    s16 list[6];
    u8 player;

    pilotpoint_garage_get_rows(&body, &cockpit, &booster);
    body = s_garage_disps[body].records[0].part_id;
    cockpit = s_garage_disps[cockpit].records[1].part_id;
    booster = s_garage_disps[booster].records[2].part_id;
    pilotpoint_garage_get_machine_rob();
    pilotpoint_garage_get_unchosen_kinds(&body, &cockpit, &booster);
    if (body != 15) {
        body = s_garage_disps[body].records[0].part_id;
    }
    if (cockpit != 15) {
        cockpit = s_garage_disps[cockpit].records[1].part_id;
    }
    if (booster != 15) {
        booster = s_garage_disps[booster].records[2].part_id;
    }
    pilotpoint_garage_get_rob();
    list[0] = 75;
    list[1] = 75;
    list[2] = 75;
    pilotpoint_garage_get_chosen_parts(list);
    list[0] = 75;
    list[1] = 75;
    list[2] = 75;
    list[3] = 75;
    list[4] = 75;
    list[5] = 75;
    pilotpoint_garage_get_parts(list);
    list[0] = 41;
    pilotpoint_garage_get_chosen_machines(list);
    list[0] = 41;
    pilotpoint_garage_get_machines(list);
    player = pilotpoint_get_player();
    game_get_custom_machines()[player].flags |= CUSTOM_MACHINE_FLAG_VALID | CUSTOM_MACHINE_FLAG_PARTS;
}

/* SMD_PP_GARAGE (pilotpoint_garage_init): loads the models of the garage: the machines of the part rows (row 0 the AX
 * machine's parts), the pilot models of the AX machine and of the machines offered (each with a "RobExec"
 * task playing "CAR_SEL") and the views. */
/* @orig pilotpoint 0x00002C80 */
void pilotpoint_garage_load_models(void) {
    u32 mask = s_garage_config.part_mask;
    u32 variant_mask;
    s16 machines[2];
    char motion[8] = "CAR_SEL";
    SelPartsSpecEntry entries[PP_GARAGE_ROW_NUM];
    PilotPointGarageItem* item;
    SelCar* car;
    s16* next_machine;
    s32 ax_machine;
    s16 events;
    s16 kind;
    s16 row;
    s16 i;
    s16 v;

    /* port: the console sizes are 0xA20, 3 * 0x64, 0x64 and 3 * 0x4E0 bytes per entry */
    s_garage_disps =
        alloc_calloc(g_main_heap, s_garage_counts.per_kind_rows * (u32)sizeof(SelMachineDisp), s_file_name, 2184);
    s_garage_disps_alt =
        alloc_calloc(g_main_heap, s_garage_counts.per_kind_rows * (u32)sizeof(SelMachineDisp), s_file_name, 2185);
    s_garage_part_views =
        alloc_calloc(g_main_heap, s_garage_counts.per_kind * (u32)(3 * sizeof(CarView)), s_file_name, 2186);
    s_garage_machine_views =
        alloc_calloc(g_main_heap, s_garage_counts.machines * (u32)sizeof(CarView), s_file_name, 2187);
    s_garage_robs = alloc_calloc(g_main_heap, s_garage_counts.machines * (u32)(3 * sizeof(SelCar)), s_file_name, 2189);

    /* row 0: the AX machine's parts; rows 1..: the parts offered */
    variant_mask = s_garage_config.variant_mask;
    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        entries[0].spec.parts[kind] = sel_get_part_of_kind_flags((s16)ax_machine_get_part(kind), kind, mask);
    }
    entries[0].spec.variant_mask = variant_mask;
    ax_machine = ax_machine_get_part(kind);
    row = 1;
    kind = 0;
    next_machine = machines;
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        item = &s_garage.items[i];
        if (item->flags & PP_GARAGE_ITEM_PART) {
            entries[row].spec.parts[kind] = item->id;
            entries[row].spec.variant_mask = variant_mask;
            if (item->flags & PP_GARAGE_ITEM_LAST) {
                row = 1;
                kind++;
            } else {
                row++;
            }
        }
        if (item->flags & PP_GARAGE_ITEM_MACHINE) {
            *next_machine++ = item->id;
        }
    }
    sel_machine_disps_load(entries, s_garage_disps, s_garage_counts.per_kind_rows);
    sel_machine_disps_load(entries, s_garage_disps_alt, s_garage_counts.per_kind_rows);

    /* the AX machine's pilot and its variants */
    car = s_ax_cars;
    rob_create(car, sel_machine_get_model((s16)ax_machine), s_garage_config.rob_mask, s_garage_config.color_mask);
    event_set_list(s_tasks);
    s_rob_events[0] = event_add("RobExec", rob_update, car, 8);
    events = 1;
    rob_anim_set(car, &car->anim, (u16)mot_name_list_find(car->anim.motion->motions, motion));
    for (v = 0; v < (s16)sel_machine_get_kind((s16)ax_machine); v++) {
        /* port: as in the original the pointer advances by v + 1 cars (only correct for one variant, which is
         * all a random machine has) */
        car += v + 1;
        rob_create(car, (s16)sel_machine_get_variant((s16)ax_machine, v), s_garage_config.rob_mask,
                   s_garage_config.color_mask);
        event_set_list(s_tasks);
        s_rob_events[events] = event_add("RobExec", rob_update, car, 8);
        events++;
        rob_anim_set(car, &car->anim, (u16)mot_name_list_find(car->anim.motion->motions, motion));
    }

    /* the machines offered: their pilots and variants */
    for (i = 0; i < s_garage_counts.machines; i++) {
        car = &s_garage_robs[i * 3];
        rob_create(car, sel_machine_get_model(machines[i]), s_garage_config.rob_mask, s_garage_config.color_mask);
        event_set_list(s_tasks);
        s_rob_events[events] = event_add("RobExec", rob_update, car, 8);
        events++;
        rob_anim_set(car, &car->anim, (u16)mot_name_list_find(car->anim.motion->motions, motion));
        for (v = 0; v < (s16)sel_machine_get_kind(machines[i]); v++) {
            car = &s_garage_robs[i * 3 + v + 1];
            rob_create(car, (s16)sel_machine_get_variant(machines[i], v), s_garage_config.rob_mask,
                       s_garage_config.color_mask);
            event_set_list(s_tasks);
            s_rob_events[events] = event_add("RobExec", rob_update, car, 8);
            events++;
            rob_anim_set(car, &car->anim, (u16)mot_name_list_find(car->anim.motion->motions, motion));
        }
    }

    sel_views_init(s_garage_part_views, (s16)(s_garage_counts.per_kind * 3), video_get_fb_width() / 4, 120);
    sel_views_init(s_garage_machine_views, s_garage_counts.machines, video_get_fb_width() / 4, 120);
    sel_views_init(&s_view_full, 1, video_get_fb_width(), 480);
    sel_views_init(&s_view_half, 1, video_get_fb_width() / 2, 240);
}

/* Sets how many frames the frame of the garage's last choice blinks (s_garage.state); pilotpoint_garage_setup sets
 * 15. */
/* @orig pilotpoint 0x0000315C */
void pilotpoint_garage_set_state(s32 state) { s_garage.state = state; }

/* The rows (1 .. per_kind, 0: none) of the chosen part of each kind, or of the part under the cursor. */
/* @orig pilotpoint 0x0000316C */
void pilotpoint_garage_get_rows(s16* body, s16* cockpit, s16* booster) {
    s16 cursor = s_garage.cursor;
    s16 n = 0;
    s16 i;
    s16 row;

    *booster = 0;
    *cockpit = 0;
    *body = 0;
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_PART) {
            if ((s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN) || i == cursor) {
                row = n % s_garage_counts.per_kind + 1;
                switch ((s16)(n / s_garage_counts.per_kind)) {
                    case 0:
                        *body = row;
                        break;
                    case 1:
                        *cockpit = row;
                        break;
                    case 2:
                        *booster = row;
                        break;
                }
            }
            n++;
        }
    }
}

/* 15 for each kind, 0 for the kinds with a chosen part (the kind taken from the item's index). */
/* @orig pilotpoint 0x00003230 */
void pilotpoint_garage_get_unchosen_kinds(s16* body, s16* cockpit, s16* booster) {
    s32 n = 0;
    s16 i;

    *booster = 15;
    *cockpit = 15;
    *body = 15;
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++, n++) {
        if ((s_garage.items[i].flags & PP_GARAGE_ITEM_PART) && (s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN)) {
            switch ((s16)((s16)n / s_garage_counts.per_kind)) {
                case 0:
                    *body = 0;
                    break;
                case 1:
                    *cockpit = 0;
                    break;
                case 2:
                    *booster = 0;
                    break;
            }
        }
    }
}

/* The chosen parts; returns their number. */
/* @orig pilotpoint 0x000032DC */
s16 pilotpoint_garage_get_chosen_parts(s16* out) {
    s16 n = 0;
    s16 i;

    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if ((s_garage.items[i].flags & PP_GARAGE_ITEM_PART) && (s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN)) {
            out[n++] = s_garage.items[i].id;
        }
    }
    return n;
}

/* The parts offered; returns their number. */
/* @orig pilotpoint 0x00003334 */
s16 pilotpoint_garage_get_parts(s16* out) {
    s16 n = 0;
    s16 i;

    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_PART) {
            out[n++] = s_garage.items[i].id;
        }
    }
    return n;
}

/* The chosen machines; returns their number. */
/* @orig pilotpoint 0x00003384 */
s16 pilotpoint_garage_get_chosen_machines(s16* out) {
    s16 n = 0;
    s16 i;

    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if ((s_garage.items[i].flags & PP_GARAGE_ITEM_MACHINE) && (s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN)) {
            out[n++] = s_garage.items[i].id;
        }
    }
    return n;
}

/* The machines offered; returns their number. */
/* @orig pilotpoint 0x000033DC */
s16 pilotpoint_garage_get_machines(s16* out) {
    s16 n = 0;
    s16 i;

    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_MACHINE) {
            out[n++] = s_garage.items[i].id;
        }
    }
    return n;
}

/* The pilot model of the machine chosen (or under the cursor); the AX machine's pilot if there is none. */
/* @orig pilotpoint 0x0000342C */
SelCar* pilotpoint_garage_get_machine_rob(void) {
    s16 cursor = s_garage.cursor;
    s16 n = 0;
    s16 i;

    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_MACHINE) {
            if ((s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN) || i == cursor) {
                return &s_garage_robs[n];
            }
            n++;
        }
    }
    return s_ax_cars;
}

/* The AX machine's pilot model if a machine was chosen, else the first machine offered. */
/* @orig pilotpoint 0x000034A8 */
SelCar* pilotpoint_garage_get_rob(void) {
    SelCar* car = s_garage_robs;
    s16 i;

    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if ((s_garage.items[i].flags & PP_GARAGE_ITEM_MACHINE) && (s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN)) {
            return s_ax_cars;
        }
    }
    return car;
}

/* The garage's cursor (controller 1): left / right through the items (skipping the taken and unaffordable
 * ones), down to EXIT and up back; A on EXIT returns 1, A on an item chooses it (its group becomes taken).
 * While the "message" is shown (s_garage_message), A or 300 frames close it; nothing moves during the first
 * frames of the garage (s_garage_frame). */
/* @orig pilotpoint 0x000034FC */
s32 pilotpoint_garage_input(void) {
    s32 chosen = 0;
    s16 old_cursor;
    s16 dx = 0;
    s16 dy = 0;
    s16 cursor;
    s16 head;
    s16 i;
    s16 k;
    u32 flags;
    f32 t;

    t = ((f32)s_garage_frame - 10.0f) / 20.0f;
    old_cursor = s_garage.cursor;
    if (s_garage_message == 1) {
        if ((g_pad_buttons[0].pressed & PAD_BUTTON_A) || s_garage_frame > 300) {
            sound_se_play(PILOTPOINT_SE_GARAGE_CLOSE);
            s_garage_message = 0;
            s_garage_frame = 0;
        }
        return 0;
    }
    if (fabsf(t) <= 1.0f && fabsf(t) >= 0.0f) {
        return 0;
    }

    if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_BUTTON_RIGHT)) {
        dx = 1;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_BUTTON_LEFT)) {
        dx--;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_BUTTON_UP)) {
        dy = -1;
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_BUTTON_DOWN)) {
        dy++;
    }

    s_garage.cursor = pilotpoint_wrap(s_garage.cursor + dx, 0, PP_GARAGE_ITEM_NUM - 1);
    while ((s_garage.items[s_garage.cursor].flags & PP_GARAGE_ITEM_TAKEN) ||
           !pilotpoint_garage_item_affordable(s_garage.items[s_garage.cursor].flags)) {
        if (dx == 0) {
            dx = 1;
        }
        s_garage.cursor = pilotpoint_wrap(s_garage.cursor + dx, 0, PP_GARAGE_ITEM_NUM - 1);
    }
    pilotpoint_garage_update_exit_flag();
    if (s_garage.flags & PP_GARAGE_FLAG_ON_EXIT) {
        if (dy < 0) {
            /* up from EXIT: back to the item before, or the next one that can be picked */
            cursor = s_garage.return_cursor;
            for (k = 0; (s_garage.items[cursor].flags & PP_GARAGE_ITEM_TAKEN) ||
                        !pilotpoint_garage_item_affordable(s_garage.items[cursor].flags);
                 k++) {
                cursor = pilotpoint_wrap(cursor + 1, 1, PP_GARAGE_ITEM_NUM - 1);
                if (k > 10) {
                    cursor = 0;
                    break;
                }
            }
            s_garage.cursor = cursor;
        }
    } else if (dy > 0) {
        s_garage.return_cursor = s_garage.cursor;
        s_garage.cursor = 0;
    }
    pilotpoint_garage_update_exit_flag();
    if (s_garage.cursor != old_cursor) {
        sound_se_play(PILOTPOINT_SE_GARAGE_CURSOR);
    }

    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        cursor = s_garage.cursor;
        flags = s_garage.items[cursor].flags;
        if (flags & PP_GARAGE_ITEM_EXIT) {
            chosen = 1;
            sound_se_play(PILOTPOINT_SE_GARAGE_EXIT);
        } else if (pilotpoint_garage_item_affordable(flags) == 1) {
            s_garage.items[cursor].flags |= PP_GARAGE_ITEM_CHOSEN;
            head = cursor;
            while (s_garage.items[head].flags & PP_GARAGE_ITEM_GROUPED) {
                head--;
            }
            s_garage.items[head].flags |= PP_GARAGE_ITEM_TAKEN;
            s_garage.choice_frame = g_frame_counter;
            s_garage.flags &= ~(PP_GARAGE_FLAG_PART_CHOSEN | PP_GARAGE_FLAG_MACHINE_CHOSEN);
            if (s_garage.items[s_garage.cursor].flags & PP_GARAGE_ITEM_PART) {
                s_garage.flags |= PP_GARAGE_FLAG_PART_CHOSEN;
                sound_se_play(PILOTPOINT_SE_GARAGE_PART);
            }
            if (s_garage.items[s_garage.cursor].flags & PP_GARAGE_ITEM_MACHINE) {
                s_garage.flags |= PP_GARAGE_FLAG_MACHINE_CHOSEN;
                sound_pilot_voice_point(s_garage.items[s_garage.cursor].id);
            }
        }
    }

    /* the items of a taken group are taken */
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (!(s_garage.items[i].flags & PP_GARAGE_ITEM_TAKEN)) {
            head = i;
            while (s_garage.items[head].flags & PP_GARAGE_ITEM_GROUPED) {
                head--;
            }
            if (s_garage.items[head].flags & PP_GARAGE_ITEM_TAKEN) {
                s_garage.items[i].flags |= PP_GARAGE_ITEM_TAKEN;
            }
        }
    }
    return chosen;
}

/* CarView draw callback: the part of part row `*(s16*)arg` (kind = index / per_kind) turning on its own,
 * in the garage custom machine's colours. */
/* @orig pilotpoint 0x00003AE8 */
s32 pilotpoint_garage_draw_part(void* arg) {
    s16 index = *(const s16*)arg;
    s16 kind = index / s_garage_counts.per_kind;
    s16 row = index % s_garage_counts.per_kind + 1;
    Vec pos;
    Vec* cockpit_pos;
    Vec* booster_pos;

    mem_set_fast(&s_preview_cam.eye, 0, sizeof(Vec));
    mem_set_fast(&s_preview_cam.at, 0, sizeof(Vec));
    if (kind == 0) {
        Vec eye = {0.0f, 5.41176462f, -3.24705887f};

        mem_copy_fast(&s_preview_cam.eye, &eye, sizeof(Vec));
    } else {
        Vec eye = {0.0f, 5.0f, -3.0f};

        mem_copy_fast(&s_preview_cam.eye, &eye, sizeof(Vec));
    }
    {
        Vec at = {0.0f, 0.0f, 0.0f};

        mem_copy_fast(&s_preview_cam.at, &at, sizeof(Vec));
    }
    mathutil_mtxA_from_lookat_roll(&s_preview_cam.eye, &s_preview_cam.at, 0);
    mathutil_mtxA_to_mtxB();
    pilotpoint_load_preview_light();
    machine_color_set_custom(&s_custom_machine);
    mathutil_mtxA_from_mtxB();
    pilotpoint_preview_turn();
    pos.x = 0.0f;
    pos.y = 0.0f;
    pos.z = 0.0f;
    cockpit_pos = NULL;
    booster_pos = NULL;
    switch (kind) {
        case 0:
            sel_machine_disp_draw_body(&s_garage_disps_alt[row], &cockpit_pos, &booster_pos, s_garage_config.disp_color,
                                       1.0f);
            break;
        case 1:
            sel_machine_disp_draw_cockpit(&s_garage_disps_alt[row], &pos, s_garage_config.disp_color, 1.0f);
            break;
        case 2:
            sel_machine_disp_draw_booster(&s_garage_disps_alt[row], &pos, s_garage_config.disp_color, 1.0f);
            break;
    }
    return 0;
}

/* CarView draw callback: the pilot model (and its variants) of the machine offered `*(s16*)arg`. */
/* @orig pilotpoint 0x00003DF0 */
s32 pilotpoint_garage_draw_machine(void* arg) {
    pilotpoint_draw_rob_preview(&s_garage_robs[*(const s16*)arg * 3]);
    return 0;
}

/* CarView draw callback: the machine the chosen parts (or the parts under the cursor) make, turning; a part that
 * is the AX machine's own part is drawn in the player's custom machine colours. */
/* @orig pilotpoint 0x00004008 */
s32 pilotpoint_garage_draw_preview(void* arg) {
    Vec* cockpit_pos;
    Vec* booster_pos;
    s16 body;
    s16 cockpit;
    s16 booster;
    s16 ax_part;
    u8 player;

    (void)arg;
    mem_set_fast(&s_preview_cam.eye, 0, sizeof(Vec));
    mem_set_fast(&s_preview_cam.at, 0, sizeof(Vec));
    {
        Vec eye = {0.0f, 10.0f, -5.0f};

        mem_copy_fast(&s_preview_cam.eye, &eye, sizeof(Vec));
    }
    {
        Vec at = {0.0f, 0.0f, 0.0f};

        mem_copy_fast(&s_preview_cam.at, &at, sizeof(Vec));
    }
    /* View matrix from the camera (kept as matrix B) and the preview light. */
    mathutil_mtxA_from_lookat_roll(&s_preview_cam.eye, &s_preview_cam.at, 0);
    mathutil_mtxA_to_mtxB();
    pilotpoint_load_preview_light();
    mathutil_mtxA_from_mtxB();
    /* Tilt the view and turn the machine once every 360 frames. */
    pilotpoint_preview_turn();
    cockpit_pos = NULL;
    booster_pos = NULL;
    /* Pick the rows of the chosen parts (or the parts under the cursor). */
    pilotpoint_garage_get_rows(&body, &cockpit, &booster);

    /* Body: use the player's custom colours if this is the AX machine's own body part. */
    ax_part = sel_get_part_of_kind_flags((s16)ax_machine_get_part(0), 0, 0x80000000u);
    if (s_garage_disps[body].records[0].part_id == ax_part) {
        player = pilotpoint_get_player();
        machine_color_set_custom(&game_get_custom_machines()[player]);
    } else {
        machine_color_set_custom(&s_custom_machine);
    }
    /* Draw the body and remember where the cockpit and booster attach. */
    sel_machine_disp_draw_body(&s_garage_disps[body], &cockpit_pos, &booster_pos, s_garage_config.disp_color, 1.0f);
    /* Save matrix A; it is restored (peek) before the booster and dropped at the end. */
    mathutil_mtxA_push();

    /* Cockpit: same custom-colour rule for the AX machine's cockpit part. */
    ax_part = sel_get_part_of_kind_flags((s16)ax_machine_get_part(1), 1, 0x80000000u);
    if (s_garage_disps[cockpit].records[1].part_id == ax_part) {
        player = pilotpoint_get_player();
        machine_color_set_custom(&game_get_custom_machines()[player]);
    } else {
        machine_color_set_custom(&s_custom_machine);
    }
    /* Draw the cockpit at the position the body reported. */
    sel_machine_disp_draw_cockpit(&s_garage_disps[cockpit], cockpit_pos, s_garage_config.disp_color, 1.0f);
    mathutil_mtxA_peek();

    /* Booster: same custom-colour rule for the AX machine's booster part. */
    ax_part = sel_get_part_of_kind_flags((s16)ax_machine_get_part(2), 2, 0x80000000u);
    if (s_garage_disps[booster].records[2].part_id == ax_part) {
        player = pilotpoint_get_player();
        machine_color_set_custom(&game_get_custom_machines()[player]);
    } else {
        machine_color_set_custom(&s_custom_machine);
    }
    /* Draw the booster at the position the body reported. */
    sel_machine_disp_draw_booster(&s_garage_disps[booster], booster_pos, s_garage_config.disp_color, 1.0f);
    mathutil_mtx_stack_drop();
    return 0;
}

/* CarView draw callback: the pilot model of the machine chosen (or under the cursor; the AX machine's pilot if
 * there is none). */
/* @orig pilotpoint 0x00004460 */
s32 pilotpoint_garage_draw_pilot(void* arg) {
    (void)arg;
    pilotpoint_draw_rob_preview(pilotpoint_garage_get_machine_rob());
    return 0;
}

/* The cursor frame of the garage around (x, y): four corners of two layers (BITMAP_ID(0x84, 3) at depth z in
 * magenta over BITMAP_ID(0x84, 2) at z - 1 in white); `wide`: the wide frame, whose corners have a stretched edge
 * piece. */
/* @orig pilotpoint 0x000046D4 */
void pilotpoint_draw_cursor(s16 x, s16 y, s16 z, s32 wide) {
    GXColor back = {0xFF, 0xFF, 0xFF, 0xFF};
    GXColor front = {0xFF, 0x00, 0xFF, 0xFF};
    FontSprite sprite;

    if (wide == 0) {
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR, x - 52, y - 43, z, PILOTPOINT_CORNER_TL, front);
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, x - 52, y - 43, z - 1, PILOTPOINT_CORNER_TL, back);
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR, x + 52, y - 43, z, PILOTPOINT_CORNER_TR, front);
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, x + 52, y - 43, z - 1, PILOTPOINT_CORNER_TR, back);
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR, x - 52, y + 43, z, PILOTPOINT_CORNER_BL, front);
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, x - 52, y + 43, z - 1, PILOTPOINT_CORNER_BL, back);
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR, x + 52, y + 43, z, PILOTPOINT_CORNER_BR, front);
        sprite = g_font_sprite_default;
        pilotpoint_cursor_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, x + 52, y + 43, z - 1, PILOTPOINT_CORNER_BR, back);
    } else {
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 0, 24, FALSE, x - 111, y - 27, z,
                                    PILOTPOINT_CORNER_TL, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 24, 8, TRUE, x - 87, y - 27, z,
                                    PILOTPOINT_CORNER_TL, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 24, 8, TRUE, x - 87, y - 27, z - 1,
                                    PILOTPOINT_CORNER_TL, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 0, 24, FALSE, x - 111, y - 27, z - 1,
                                    PILOTPOINT_CORNER_TL, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 0, 24, FALSE, x + 111, y - 27, z,
                                    PILOTPOINT_CORNER_TR, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 24, 8, TRUE, x + 87, y - 27, z,
                                    PILOTPOINT_CORNER_TR, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 24, 8, TRUE, x + 87, y - 27, z - 1,
                                    PILOTPOINT_CORNER_TR, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 0, 24, FALSE, x + 111, y - 27, z - 1,
                                    PILOTPOINT_CORNER_TR, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 0, 24, FALSE, x - 111, y + 27, z,
                                    PILOTPOINT_CORNER_BL, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 24, 8, TRUE, x - 87, y + 27, z,
                                    PILOTPOINT_CORNER_BL, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 24, 8, TRUE, x - 87, y + 27, z - 1,
                                    PILOTPOINT_CORNER_BL, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 0, 24, FALSE, x - 111, y + 27, z - 1,
                                    PILOTPOINT_CORNER_BL, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 0, 24, FALSE, x + 111, y + 27, z,
                                    PILOTPOINT_CORNER_BR, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR, 24, 8, TRUE, x + 87, y + 27, z,
                                    PILOTPOINT_CORNER_BR, front);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 24, 8, TRUE, x + 87, y + 27, z - 1,
                                    PILOTPOINT_CORNER_BR, back);
        pilotpoint_cursor_sub_piece(&sprite, PILOTPOINT_BMP_CURSOR_BACK, 0, 24, FALSE, x + 111, y + 27, z - 1,
                                    PILOTPOINT_CORNER_BR, back);
    }
}

/* The texts of the garage at (x, y): the headings of the items (body, cockpit and boost parts, pilot) and their
 * prices, the title of the list, and the name and weight (part) or the pilot's name (machine) of the item under
 * the cursor. */
/* @orig pilotpoint 0x000058C4 */
void pilotpoint_garage_draw_texts(s16 x, s16 y) {
    static const s16 kind_texts[SEL_PART_NUM] = {PP_TEXT_BODY, PP_TEXT_COCKPIT, PP_TEXT_BOOST};
    PilotPointGarageItem* item;
    SelPartInfo info;
    char name[0x40];
    s16 cursor;

    /* Headings of the four columns. */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_scale(0.458333343f, 0.458333343f);
    font_print_set_align(9);
    font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
    font_print_set_pos((f32)(x + 85), (f32)(y + 10));
    font_printf(pilotpoint_get_text(PP_TEXT_BODY_PARTS, 0));
    font_print_set_pos((f32)(x + 251), (f32)(y + 10));
    font_printf(pilotpoint_get_text(PP_TEXT_COCKPIT_PARTS, 0));
    font_print_set_pos((f32)(x + 417), (f32)(y + 10));
    font_printf(pilotpoint_get_text(PP_TEXT_BOOST_PARTS, 0));
    font_print_set_pos((f32)(x + 545), (f32)(y + 10));
    font_printf(pilotpoint_get_text(PP_TEXT_PILOT, 0));

    /* Prices under the headings. */
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_pos((f32)(x + 85), (f32)(y + 91));
    font_printf("%dpts", pilotpoint_garage_item_price(s_garage.items[1].flags));
    font_print_set_pos((f32)(x + 251), (f32)(y + 91));
    font_printf("%dpts", pilotpoint_garage_item_price(s_garage.items[3].flags));
    font_print_set_pos((f32)(x + 417), (f32)(y + 91));
    font_printf("%dpts", pilotpoint_garage_item_price(s_garage.items[5].flags));
    font_print_set_pos((f32)(x + 545), (f32)(y + 91));
    font_printf("%dpts", pilotpoint_garage_item_price(s_garage.items[7].flags));

    /* The "EXIT" text (PP_TEXT_EXIT). */
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_scale(0.666666687f, 0.666666687f);
    font_print_set_pos((f32)(x + 167), (f32)(y + 121));
    font_printf(pilotpoint_get_text(PP_TEXT_EXIT, 0));

    /* Text of the item under the cursor. */
    cursor = s_garage.cursor;
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    item = &s_garage.items[cursor];
    /* Part item: kind, name and weight. */
    if (item->flags & PP_GARAGE_ITEM_PART) {
        sel_get_part_info(item->id, &info);
        font_print_set_scale(0.616993487f, 0.666666687f);
        font_print_set_align(8);
        font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
        font_print_set_pos((f32)(x + 8), (f32)(y + 156));
        font_print_set_uppercase();
        font_printf(pilotpoint_get_text(kind_texts[info.kind], 0));
        font_print_set_uppercase();
        font_print_set_pos((f32)(x + 87), (f32)(y + 156));
        font_print_set_scale(0.416666657f, 0.833333313f);
        font_print_set_align(8);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_printf("%s", sel_get_part_name_first(item->id, name, (s16)g_language));
        font_print_set_pos((f32)(x + 326), (f32)(y + 156));
        font_print_set_scale(0.486274511f, 0.666666687f);
        font_print_set_align(10);
        font_printf("%dkg\n", (s16)(s32)info.weight);
    } else if (item->flags & PP_GARAGE_ITEM_MACHINE) {
        /* Machine item: pilot name. */
        font_print_set_scale(0.616993487f, 0.666666687f);
        font_print_set_align(8);
        font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
        font_print_set_pos((f32)(x + 8), (f32)(y + 156));
        font_printf(pilotpoint_get_text(PP_TEXT_PILOT, 0));
        font_print_set_pos((f32)(x + 87), (f32)(y + 156));
        font_print_set_scale(0.416666657f, 0.833333313f);
        font_print_set_align(8);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        /* Language 5 (Japanese) uses the Japanese pilot names. */
        switch (g_language) {
            case 5:
                font_printf("%s", g_pilot_names_jp[sel_machine_get_model(item->id)]);
                break;
            default:
                font_printf("%s", g_pilot_names[sel_machine_get_model(item->id)]);
                break;
        }
    }
}

/* FontSprite vertex function of the garage's machine sprite: limits drawing to s_scissor_machine. */
/* @orig pilotpoint 0x0000600C */
static void pilotpoint_garage_scissor_machine(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    gxutil_set_scissor(s_scissor_machine.left, s_scissor_machine.top, s_scissor_machine.width,
                       s_scissor_machine.height);
}

/* The items of the garage at (x, y): the views of the parts offered (pilotpoint_garage_draw_part) and of the
 * machine offered (pilotpoint_garage_draw_machine, clipped to the machine column), grey when they cannot be
 * picked, and the cursor frame around the item under the cursor (the wide frame on EXIT). */
/* @orig pilotpoint 0x00006044 */
void pilotpoint_garage_draw_items(s16 x, s16 y) {
    FontSprite sprite;
    s16 part = 0;
    s16 machine = 0;
    s16 i;
    f32 scale;
    f32 saved_y;
    PilotPointGarageItem* item;

    scale = (f32)video_get_xfb_height() / 480.0f;
    s_scissor_machine.left = x + 514;
    s_scissor_machine.width = 62;
    s_scissor_machine.height = (s16)(s32)(62.0f * scale);
    s_scissor_machine.top = (s16)(s32)((f32)(y + 16) * scale);
    sprite = g_font_sprite_default;
    sprite.y = (f32)(y + 49);
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        item = &s_garage.items[i];
        sprite.z = 50.0f;
        sprite.scale_y = 1.0f;
        sprite.scale_x = 1.0f;
        sprite.x = (f32)(x + 46 + (i - 1) * 78 + ((i - 1) / 2) * 10);
        if (i == s_garage.cursor) {
            sprite.z = 50.0f - 1.0f;
        }
        sprite.color = (GXColor){0xFF, 0xFF, 0xFF, 0xFF};
        if ((item->flags & PP_GARAGE_ITEM_TAKEN) || !pilotpoint_garage_item_affordable(item->flags)) {
            sprite.color = (GXColor){0x3F, 0x3F, 0x3F, 0x3F};
        }
        if (item->flags & PP_GARAGE_ITEM_PART) {
            saved_y = sprite.y;
            if (sel_get_part_kind(item->id) == 0) {
                sprite.y = sprite.y + 5.0f;
            }
            if (sel_get_part_kind(item->id) == 1) {
                sprite.y = sprite.y + 7.0f;
            }
            car_view_render_sprite(&s_garage_part_views[part], &sprite, pilotpoint_garage_draw_part, &part);
            sprite.y = saved_y;
            part++;
        }
        if (item->flags & PP_GARAGE_ITEM_MACHINE) {
            sprite.x = (f32)(x + 545);
            sprite.vertex_func = pilotpoint_garage_scissor_machine;
            sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
            car_view_render_sprite(&s_garage_machine_views[machine], &sprite, pilotpoint_garage_draw_machine, &machine);
            machine++;
        }
        if (i == s_garage.cursor) {
            if (item->flags & PP_GARAGE_ITEM_EXIT) {
                pilotpoint_draw_cursor(x + 167, y + 121, (s16)(s32)(1.0f + sprite.z), 1);
            } else {
                pilotpoint_draw_cursor((s16)(s32)sprite.x, (s16)(s32)sprite.y, (s16)(s32)(1.0f + sprite.z), 0);
            }
        }
    }
}

/* FontSprite vertex function of the garage's pilot preview: limits drawing to s_scissor_preview. */
/* @orig pilotpoint 0x0000645C */
static void pilotpoint_garage_scissor_preview(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    gxutil_set_scissor(s_scissor_preview.left, s_scissor_preview.top, s_scissor_preview.width,
                       s_scissor_preview.height);
}

/* The pilot preview of the garage (pilotpoint_garage_draw_pilot, clipped to its box) and its magenta frame: while
 * a machine is under the cursor, or blinking white for s_garage.state frames after a machine was chosen. */
/* @orig pilotpoint 0x00006494 */
void pilotpoint_garage_draw_pilot_view(void) {
    FontSprite sprite;
    GXColor white;
    f32 scale;
    s16 cursor;
    s16 i;

    sprite = g_font_sprite_default;
    scale = (f32)video_get_xfb_height() / 480.0f;
    s_scissor_preview.left = 279;
    sprite.x = 321.0f;
    sprite.y = 356.0f;
    sprite.z = 50.0f;
    cursor = s_garage.cursor;
    s_scissor_preview.width = 84;
    s_scissor_preview.top = (s16)(s32)(314.0f * scale);
    s_scissor_preview.height = (s16)(s32)(84.0f * scale);
    /* the machine item chosen or under the cursor (the result is not used) */
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if ((s_garage.items[i].flags & PP_GARAGE_ITEM_MACHINE) &&
            ((s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN) || i == cursor)) {
            break;
        }
    }
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | PILOTPOINT_SPRITE_CENTERED;
    sprite.scale_y = 0.75f;
    sprite.scale_x = 0.75f;
    sprite.vertex_func = pilotpoint_garage_scissor_preview;
    car_view_render_sprite(&s_view_half, &sprite, pilotpoint_garage_draw_pilot, NULL);

    white = (GXColor){0xFF, 0xFF, 0xFF, 0xFF};
    sprite = g_font_sprite_default;
    sprite.id = 0x12;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.x = 321.0f;
    sprite.y = 356.0f;
    sprite.z = 51.0f;
    sprite.color = (GXColor){0xFF, 0x00, 0xFF, 0xFF};
    sprite.alpha = 0.3f;
    if (s_garage.flags & PP_GARAGE_FLAG_MACHINE_CHOSEN) {
        if (pilotpoint_garage_choice_over() == 0) {
            if ((u32)g_frame_counter % 3 != 0) {
                sprite.color = white;
            }
            sprite_put_frame(&sprite, 88.0f, 88.0f, 2.0f, 2.0f);
        }
    } else if (s_garage.items[s_garage.cursor].flags & PP_GARAGE_ITEM_MACHINE) {
        sprite_put_frame(&sprite, 88.0f, 88.0f, 2.0f, 2.0f);
    }
}

/* The rows (1 .. per_kind, 0: none) of the chosen part of each kind (pilotpoint_garage_get_rows without the
 * cursor; inlined by the original). */
static void pilotpoint_garage_get_chosen_rows(s16* body, s16* cockpit, s16* booster) {
    s16 n = 0;
    s16 i;
    s16 row;

    *booster = 0;
    *cockpit = 0;
    *body = 0;
    for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
        if (s_garage.items[i].flags & PP_GARAGE_ITEM_PART) {
            if (s_garage.items[i].flags & PP_GARAGE_ITEM_CHOSEN) {
                row = n % s_garage_counts.per_kind + 1;
                switch ((s16)(n / s_garage_counts.per_kind)) {
                    case 0:
                        *body = row;
                        break;
                    case 1:
                        *cockpit = row;
                        break;
                    case 2:
                        *booster = row;
                        break;
                }
            }
            n++;
        }
    }
}

/* One grade row of the garage's machine panel at y: the label, the grade with the part under the cursor (yellow,
 * x + 242), the grade with the chosen part (red, x + 220) and the arrow between them; adds the part's weight. */
static inline s16 pilotpoint_garage_draw_grade(s16 x, s32 y, s16 text, s16 part, s16 chosen_part, s16 weight,
                                               char* name) {
    FontSprite sprite;
    SelPartInfo info;
    SelPartInfo chosen_info;

    sel_get_part_info(part, &info);
    weight = (s16)(s32)((f32)weight + info.weight);
    font_print_set_pos((f32)(x + 158), (f32)y);
    font_print_set_align(8);
    font_printf(pilotpoint_get_text(text, 0));
    font_print_set_pos((f32)(x + 242), (f32)y);
    font_print_set_align(9);
    font_print_set_color((GXColor){0xFF, 0xFF, 0x00, 0x00});
    font_printf("%s", sel_get_grade_name(info.grade_class, name, (s16)g_language));
    sel_get_part_info(chosen_part, &chosen_info);
    font_print_set_pos((f32)(x + 220), (f32)y);
    font_print_set_align(9);
    font_print_set_color((GXColor){0xFF, 0x00, 0x00, 0x00});
    font_printf("%s", sel_get_grade_name(chosen_info.grade_class, name, (s16)g_language));
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x0C);
    sprite.x = (f32)(x + 230);
    sprite.y = (f32)y;
    sprite.scale_x = sprite.scale_x * 0.5f;
    sprite.scale_y = sprite.scale_y * 0.5f;
    sprite.flags = SPRITE_FLAG_FLIP_U | PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    return weight;
}

/* The machine panel of the garage at (x, y): the name of the machine the parts under the cursor (or chosen) make,
 * the grades of BODY, BOOST and GRIP (yellow: with the part under the cursor, red: with the chosen parts, an arrow
 * between them), the weight class and the weight, and the outlines of both machines. */
/* @orig pilotpoint 0x00006758 */
void pilotpoint_garage_draw_stats(s16 x, s16 y) {
    CarParam param;
    char name[0x40];
    char class_name[0x40];
    s16 rows[SEL_PART_NUM];
    s16 body;
    s16 cockpit;
    s16 booster;
    s16 chosen_body;
    s16 chosen_cockpit;
    s16 chosen_booster;
    s16 weight;

    pilotpoint_garage_get_rows(&rows[0], &rows[1], &rows[2]);
    body = s_garage_disps[rows[0]].records[0].part_id;
    cockpit = s_garage_disps[rows[1]].records[1].part_id;
    booster = s_garage_disps[rows[2]].records[2].part_id;
    pilotpoint_garage_get_chosen_rows(&rows[0], &rows[1], &rows[2]);
    chosen_body = s_garage_disps[rows[0]].records[0].part_id;
    chosen_cockpit = s_garage_disps[rows[1]].records[1].part_id;
    chosen_booster = s_garage_disps[rows[2]].records[2].part_id;

    /* the machine's name */
    font_print_reset();
    font_print_set_shadow();
    font_print_set_pos((f32)(x + 146), (f32)(y + 11));
    font_print_set_scale(0.416666657f, 0.416666657f);
    font_print_set_align(8);
    font_print_set_space_scale(0.5f);
    font_printf("%s\n", sel_get_parts_machine_name(body, cockpit, booster, name, (s16)g_language));
    font_print_set_space_scale(1.0f);
    font_print_set_uppercase();
    font_print_set_font(0x23);
    font_print_set_pos((f32)(x + 146), (f32)(y + 21));
    font_print_set_align(0);
    font_print_set_scale(0.921568632f, 1.0f);
    font_printf("%s\n", sel_get_parts_machine_name(body, cockpit, booster, name, 0));
    font_print_clear_uppercase();

    /* the grades: BODY (body), BOOST (booster), GRIP (cockpit) */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    weight = 0;
    weight = pilotpoint_garage_draw_grade(x, y + 62, PP_TEXT_BODY, body, chosen_body, weight, name);
    weight = pilotpoint_garage_draw_grade(x, y + 79, PP_TEXT_BOOST, booster, chosen_booster, weight, name);
    weight = pilotpoint_garage_draw_grade(x, y + 96, PP_TEXT_GRIP, cockpit, chosen_cockpit, weight, name);

    /* the weight class */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_align(1);
    font_print_set_space_scale(0.5f);
    font_print_set_pos((f32)(x + 189), (f32)(y + 130));
    if (g_language == LANGUAGE_JAPANESE) {
        font_print_set_align(2);
        font_print_set_pos((f32)(x + 248), (f32)(y + 130));
    }
    switch (g_language) {
        case 0:
            font_print_set_scale(0.5f, 0.5f);
            break;
        case 5:
        default:
            font_print_set_scale(0.5f, 0.5f);
            break;
    }
    font_printf(sel_get_weight_class_name((s16)g_language, class_name, (f32)weight));

    /* "Weight <n>kg" */
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_align(0);
    font_print_set_space_scale(0.5f);
    font_print_set_scale(0.458823532f, 0.5f);
    font_print_set_pos((f32)(x + 146), (f32)(y + 110));
    font_printf(pilotpoint_get_text(PP_TEXT_WEIGHT, 0));
    font_printf(" ");
    font_print_set_color((GXColor){0xFF, 0xFF, 0x00, 0x00});
    font_print_set_space_scale(1.0f);
    font_printf("%4d", weight);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_printf("kg");

    /* the outlines: yellow with the parts under the cursor, red with the chosen parts (port: the original passes
     * the result of sel_get_parts_param, which returns its out argument) */
    pilotpoint_garage_get_rows(&rows[0], &rows[1], &rows[2]);
    sel_get_parts_param(s_garage_disps[rows[0]].records[0].part_id, s_garage_disps[rows[1]].records[1].part_id,
                s_garage_disps[rows[2]].records[2].part_id, &param);
    sel_disp_machine_shape(x + 75, y + 75, 10, &param, BITMAP_ID(0x84, 1), (GXColor){0xFF, 0xFF, 0x00, 0x00}, NULL,
                           0.3f);
    pilotpoint_garage_get_chosen_rows(&rows[0], &rows[1], &rows[2]);
    sel_get_parts_param(s_garage_disps[rows[0]].records[0].part_id, s_garage_disps[rows[1]].records[1].part_id,
                s_garage_disps[rows[2]].records[2].part_id, &param);
    sel_disp_machine_shape(x + 75, y + 75, 11, &param, BITMAP_ID(0x84, 1), (GXColor){0xFF, 0x00, 0x00, 0x00}, NULL,
                           0.3f);
}

/* Task "pilotpoint_garage_disp" (SMD_PP_GARAGE): the garage screen. The message window ("You can exchange your
 * Pilot Points ...") fades in while s_garage_message is set and out after; the items, the pilot points, the pilot
 * preview, the preview of the machine of the chosen parts (its frame blinks after a part was chosen), the machine
 * panel and the sel module's frame, title, help and timer. */
/* @orig pilotpoint 0x00007584 */
void pilotpoint_garage_draw(void* arg) {
    FontSprite sprite;
    FontSprite frame;
    FontSprite view;
    GXColor white;
    f32 text_scale = 1.0f;
    s16 width = 470;
    f32 window_alpha;
    f32 text_alpha;
    f32 window_h;
    f32 window_w;
    s32 points;

    (void)arg;
    switch (g_language) {
        case 0:
            text_scale = text_scale * 0.831372559f;
            width = (s16)(s32)((f32)width * 1.29019606f);
            break;
    }
    if (s_garage_message != 0) {
        window_alpha = pilotpoint_clamp01((f32)s_garage_frame / 10.0f);
        text_alpha = pilotpoint_clamp01(((f32)s_garage_frame - 10.0f) / 20.0f);
    } else {
        window_alpha = 1.0f - pilotpoint_clamp01(((f32)s_garage_frame - 10.0f) / 20.0f);
        text_alpha = 1.0f - pilotpoint_clamp01((f32)s_garage_frame / 10.0f);
    }

    /* the message window */
    if (0.0f != window_alpha) {
        sprite = g_font_sprite_default;
        window_h = 100.0f * window_alpha;
        sprite.id = BITMAP_ID(0x84, 7);
        sprite.x = 320.0f;
        sprite.y = 240.0f;
        sprite.z = 0.01f;
        sprite.flags = PILOTPOINT_SPRITE_CENTERED;
        window_w = (f32)width * window_alpha;
        sprite_put_frame(&sprite, window_w > 8.0010004f ? window_w : 8.0010004f,
                         window_h > 8.0010004f ? window_h : 8.0010004f, 8.0f, 8.0f);
        sprite.z = 0.02f;
        sprite.alpha = 0.5f;
        if (!(window_h > 8.0010004f)) {
            window_h = 8.0010004f;
        }
        sprite_put_frame(&sprite, window_w > 8.0010004f ? window_w : 8.0010004f, window_h, 8.0f, 8.0f);
    }
    if (0.0f != text_alpha) {
        font_print_reset();
        font_print_set_align(9);
        font_print_add_flags(0x80000000);
        font_print_set_style(2);
        font_print_set_z(0.0001f);
        font_print_set_alpha(text_alpha);
        font_print_set_scale(16.0f * text_scale / 24.0f, 0.666666687f);
        font_print_set_pos(320.0f, 240.0f);
        font_printf(pilotpoint_get_text(PP_TEXT_EXCHANGE, (s16)g_language));
    }

    /* the items */
    pilotpoint_garage_draw_texts(24, 73);
    pilotpoint_garage_draw_items(24, 73);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x84, 6);
    sprite.x = 24.0f;
    sprite.y = 73.0f;
    sprite.z = 90.0f;
    sprite_put(&sprite);

    /* the pilot points */
    frame = g_font_sprite_default;
    frame.id = BITMAP_ID(0x84, 7);
    frame.x = 368.0f;
    frame.y = 193.0f;
    frame.z = 90.0f;
    sprite_put_frame(&frame, 248.0f, 36.0f, 8.0f, 8.0f);
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_space_scale(0.5f);
    font_print_set_pos(376.0f, 211.0f);
    font_print_set_scale(0.666666687f, 0.666666687f);
    font_print_set_align(8);
    font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
    font_printf(pilotpoint_get_text(PP_TEXT_PILOT_POINTS, 0));
    font_print_set_pos(608.0f, 211.0f);
    font_print_set_scale(0.480392188f, 0.833333313f);
    font_print_set_align(10);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    points = PILOTPOINT_DEBUG_POINTS;
    if ((points < 0 ? -points : points) > 1) {
        font_printf("%dpts\n", points);
    } else {
        font_printf("%dpt\n", points);
    }

    /* the pilot preview and the preview of the machine */
    pilotpoint_garage_draw_pilot_view();
    view = g_font_sprite_default;
    view.x = 492.0f;
    view.y = 332.0f;
    view.z = 40.0f;
    view.flags = PILOTPOINT_SPRITE_CENTERED;
    car_view_render_sprite(&s_view_full, &view, pilotpoint_garage_draw_preview, NULL);
    white = (GXColor){0xFF, 0xFF, 0xFF, 0xFF};
    view = g_font_sprite_default;
    view.id = BITMAP_ID(0x84, 4);
    view.flags = PILOTPOINT_SPRITE_CENTERED;
    view.x = 492.0f;
    view.y = 322.0f;
    view.z = 41.0f;
    view.color = (GXColor){0xFF, 0x00, 0xFF, 0xFF};
    view.alpha = 0.3f;
    if (s_garage.flags & PP_GARAGE_FLAG_PART_CHOSEN) {
        if (pilotpoint_garage_choice_over() == 0) {
            if ((u32)g_frame_counter % 3 != 0) {
                view.color = white;
            }
            sprite_put_frame(&view, 238.0f, 156.0f, 8.0f, 8.0f);
        }
    } else if (s_garage.items[s_garage.cursor].flags & PP_GARAGE_ITEM_PART) {
        sprite_put_frame(&view, 238.0f, 156.0f, 8.0f, 8.0f);
    }

    /* the machine panel and the frames */
    pilotpoint_garage_draw_stats(20, 257);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x84, 0);
    sprite.x = 20.0f;
    sprite.y = 257.0f;
    sprite.z = 90.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x84, 5);
    sprite.x = 176.0f;
    sprite.y = 239.0f;
    sprite.z = 90.0f;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x92, 3);
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);
    sel_disp_title(pilotpoint_get_text(PP_TEXT_SELECT, (s16)g_language));
    sel_disp_bg(0);
    sel_disp_frame();
    sel_disp_help_icons(0x40800000, 1);
    sel_disp_timer();
}

/* SMD_PP_GARAGE: sets up and loads the garage, starts its display task, the music and the message. */
/* @orig pilotpoint 0x00007E04 */
void pilotpoint_garage_init(void) {
    pilotpoint_garage_setup();
    pilotpoint_garage_load_models();
    sel_timer_set(2400);
    event_set_list(s_tasks2);
    s_garage_task = event_add("pilotpoint_garage_disp", pilotpoint_garage_draw, NULL, 8);
    s_garage_next_submode = -1;
    sound_bgm_play(g_sound_streams->adxt[0], 15);
    s_garage_message = 1;
    s_garage_frame = 0;
    sound_se_play(0xA9072A00u);
}

/* SMD_PP_GARAGE: nothing during the first 30 frames and the fade-in (A there is only noted); then a submode
 * requested on the previous frame is started, else the cursor runs; EXIT (or the end of the set-up timer) puts the
 * cursor on EXIT and goes on to the machine get screen (on the next frame, with the music faded out) when the boot
 * check found a memory card game, else to the password or (pilotpoint_has_password() == 0) the game over screen. */
/* @orig pilotpoint 0x00007EAC */
void pilotpoint_garage_update(void) {
    u32 serial[2];
    s32 busy;
    s16 i;

    s_garage_frame++;
    if ((u32)g_submode_frame_count < 30) {
        busy = 1;
    } else if (fade_is_active()) {
        if (s_garage_fade_a_pressed == 0 && (g_pad_buttons[g_race_setup.main_port].pressed & PAD_BUTTON_A)) {
            s_garage_fade_a_pressed = 1;
        }
        busy = 1;
    } else {
        /* (the original tests the blinking of the last choice here but does not wait for it) */
        if (pilotpoint_garage_choice_over() == 0) {
            busy = 0;
        } else {
            busy = 0;
        }
    }
    if (busy != 0) {
        return;
    }
    if (s_garage_next_submode != -1) {
        g_game_next_submode = (s16)s_garage_next_submode;
        s_garage_next_submode = -1;
        return;
    }
    if ((s16)pilotpoint_garage_input() != 0 || sel_timer_is_off()) {
        serial[1] = 0;
        serial[0] = 0;
        for (i = 0; i < PP_GARAGE_ITEM_NUM; i++) {
            if (s_garage.items[i].flags & PP_GARAGE_ITEM_EXIT) {
                s_garage.cursor = i;
                break;
            }
        }
        if (g_memcard_boot_check != 0 && memcard_get_game_serial(serial) != 0) {
            g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
            s_garage_next_submode = SMD_PP_MACHINE_GET;
        } else if (pilotpoint_has_password() == 0) {
            g_game_next_submode = SMD_PP_GAMEOVER;
        } else {
            g_game_next_submode = SMD_PP_PASSWORD;
        }
        sel_timer_set(0);
    }
}

/* SMD_PP_GARAGE: ends the tasks, frees the models and views of the garage and applies the choice. */
/* @orig pilotpoint 0x000080B4 */
void pilotpoint_garage_exit(void) {
    SelCar* car;
    s16 machine;
    s16 i;
    s16 v;

    if (s_garage_task != -1) {
        event_set_list(s_tasks2);
        event_kill(s_garage_task);
        s_garage_task = -1;
    }
    for (i = 0; i < (s16)(sizeof(s_rob_events) / sizeof(s_rob_events[0])); i++) {
        if (s_rob_events[i] != -1) {
            event_set_list(s_tasks);
            event_kill(s_rob_events[i]);
            s_rob_events[i] = -1;
        }
    }
    sel_machine_disps_unload(s_garage_disps, s_garage_counts.per_kind_rows);
    sel_machine_disps_unload(s_garage_disps_alt, s_garage_counts.per_kind_rows);
    for (i = 0; i < 3; i++) {
        rob_free(&s_ax_cars[i]);
    }
    for (i = 0; i < s_garage_counts.machines; i++) {
        car = &s_garage_robs[i * 3];
        machine = sel_find_machine_by_model(car->model);
        rob_free(car);
        for (v = 0; v < (s16)sel_machine_get_kind(machine); v++) {
            rob_free(&car[v + 1]);
        }
    }
    sel_views_free(s_garage_part_views, (s16)(s_garage_counts.per_kind * 3));
    sel_views_free(s_garage_machine_views, s_garage_counts.machines);
    sel_views_free(&s_view_full, 1);
    sel_views_free(&s_view_half, 1);
    alloc_free(g_main_heap, s_garage_robs, s_file_name, 2316);
    alloc_free(g_main_heap, s_garage_machine_views, s_file_name, 2318);
    alloc_free(g_main_heap, s_garage_part_views, s_file_name, 2319);
    alloc_free(g_main_heap, s_garage_disps, s_file_name, 2320);
    alloc_free(g_main_heap, s_garage_disps_alt, s_file_name, 2321);
    pilotpoint_garage_apply_choice();
}

/* The seconds left of `frames` as two digits at (320 + x, 240 + y), each drawn twice: in font 0x17 and as a
 * pulsing blue glow in font 0x18 (once a second). */
/* @orig pilotpoint 0x000082E4 */
void pilotpoint_draw_countdown(s16 x, s16 y, s16 frames) {
    s32 phase = g_frame_counter % 60;
    f32 pulse;
    f32 glow;
    f32 pos_x;
    f32 pos_y;
    s32 seconds;
    s32 digit;

    phase = phase % 120;
    pulse = mathutil_sin((s16)(s32)(65536.0f * (f32)phase / 120.0f));
    seconds = frames / 60;
    font_print_reset();
    pos_x = 320.0f + (f32)x;
    pos_y = 240.0f + (f32)y;
    font_print_set_pos(pos_x, pos_y);
    font_print_set_font(0x17);
    font_print_set_align(9);
    font_print_set_z(5.0f);
    font_print_set_scale(0.7f, 0.7f);
    digit = seconds / 10;
    font_printf("%d", digit);
    font_print_set_pos(pos_x, pos_y);
    font_print_set_color((GXColor){0x00, 0x00, 0xFA, 0x00});
    glow = 0.3f + 0.4f * pulse;
    font_print_set_alpha(glow);
    font_print_set_font(0x18);
    font_print_set_align(9);
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_z(9.0f);
    font_printf("%d", digit);

    font_print_reset();
    pos_x = 20.0f + pos_x;
    font_print_set_pos(pos_x, pos_y);
    font_print_set_color((GXColor){0xFA, 0xFA, 0xFA, 0xFF});
    font_print_set_font(0x17);
    font_print_set_align(9);
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_z(5.0f);
    digit = seconds % 10;
    font_printf("%d", digit);
    font_print_set_pos(pos_x, pos_y);
    font_print_set_color((GXColor){0x00, 0x00, 0xFA, 0x00});
    font_print_set_alpha(glow);
    font_print_set_font(0x18);
    font_print_set_align(9);
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_z(9.0f);
    font_printf("%d", digit);
}

/* The parts of `kind` among the parts of the bits of `mask` (bit n: part n of the kind; up to 12) that were not
 * available yet become available, each in a row of `type` from `entry` on; returns the number of rows written
 * (inlined three times by the original, with mask 1). */
static inline u8 pilotpoint_machine_get_add_parts(PilotPointReward* entry, s16 type, s32 kind, u32 mask) {
    u8 count = 0;
    u8 i = 0;
    s32 bit;

    entry->type = type;
    entry->id = 0;
    entry->bitmap = (u16)s_reward_part_bitmaps[kind];
    while (mask != 0 && i < 12) {
        bit = 31 - ppc_cntlzw(mask);
        if ((u32)bit < 12) {
            entry->type = type;
            entry->id = (u8)sel_get_part_of_kind_flags((s16)bit, kind, 0x80000000u);
            entry->bitmap = (u16)s_reward_part_bitmaps[kind];
            if (progress_is_part_available(entry->id) == 0) {
                progress_make_part_available(entry->id);
                entry++;
                count++;
            }
        }
        i++;
        mask &= ~(0x80000000u >> (31 - bit));
    }
    return count;
}

/* SMD_PP_MACHINE_GET: the rows of the screen: course 32 with a random picture (left out when the first one is
 * picked), a random machine (31 .. 40), the parts made available (part 0 of each kind, if it was not available yet) and
 * two the special music and the F-ZERO tickets; the music and the model of the screen. */
/* @orig pilotpoint 0x00008600 */
void pilotpoint_machine_get_init(void) {
    u32 tick;
    s16 n;

    bitmap_load_ctgr(0x8D);
    bitmap_load_ctgr(0x97);
    mem_set_fast(s_rewards, 0xFF, PP_REWARD_NUM * sizeof(PilotPointReward));
    tick = OSGetTick();
    s_rewards[0].type = PP_REWARD_COURSE;
    s_rewards[0].id = 32;
    s_rewards[0].bitmap = (u16)s_reward_course_bitmaps[(u8)(tick % 6)];
    n = (s_rewards[0].bitmap != BITMAP_ID(0x8D, 0x00));
    s_rewards[n].type = PP_REWARD_MACHINE;
    tick = OSGetTick();
    s_rewards[n].id = (u8)(tick % 10 + 31);
    s_rewards[n].bitmap = (u16)s_reward_machine_bitmaps[s_rewards[n].id - 31];
    n++;
    n += pilotpoint_machine_get_add_parts(&s_rewards[n], PP_REWARD_BODY, 0, 1);
    n += pilotpoint_machine_get_add_parts(&s_rewards[n], PP_REWARD_COCKPIT, 1, 1);
    n += pilotpoint_machine_get_add_parts(&s_rewards[n], PP_REWARD_BOOSTER, 2, 1);
    s_rewards[n].type = PP_REWARD_BGM;
    s_rewards[n].id = 0;
    s_rewards[n].bitmap = BITMAP_ID(0x8D, 0x10);
    progress_set_first_reward_only();
    s_rewards[n + 1].type = PP_REWARD_TICKETS;
    s_rewards[n + 1].id = 0;
    s_rewards[n + 1].bitmap = BITMAP_ID(0x8D, 0x15);
    s_rewards[n + 2].type = PP_REWARD_END;
    s_rewards[n + 2].id = 0xFF;
    s_rewards[n + 2].bitmap = 0xFFFF;
    sound_bgm_play(g_sound_streams->adxt[0], 0x1D);
    if (g_language == LANGUAGE_JAPANESE) {
        game_load_extra_gma(GAME_EXTRA_GMA_OPERATION);
        if (g_game_extra_gma[GAME_EXTRA_GMA_OPERATION] != NULL) {
            s_machine_get_model = g_game_extra_gma[GAME_EXTRA_GMA_OPERATION]->models[10].model;
        }
    } else {
        game_load_extra_gma(GAME_EXTRA_GMA_OPERATION_US);
        if (g_game_extra_gma[GAME_EXTRA_GMA_OPERATION_US] != NULL) {
            s_machine_get_model = g_game_extra_gma[GAME_EXTRA_GMA_OPERATION_US]->models[10].model;
        }
    }
}

/* A window frame of the machine get screen (BITMAP_ID(0, 0xC), tiled with 7-pixel corners) of width x height
 * centred on (x, y). */
static void pilotpoint_machine_get_frame(f32 x, f32 y, s32 width, s32 height) {
    FontSprite sprite = g_font_sprite_default;

    sprite.id = BITMAP_ID(0, 0xC);
    sprite.x = x;
    sprite.y = y;
    sprite.z = 10.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put_frame_tiled(&sprite, 7, 7, width, height);
}

/* The message window of the machine get and memory card screens centred on (320, y) at its size `scale` (wider for
 * Japanese). */
static void pilotpoint_message_frame(f32 y, f32 scale) {
    if (g_language != LANGUAGE_JAPANESE) {
        pilotpoint_machine_get_frame(320.0f, y, (s32)(548.0f * scale), (s32)(134.0f * scale));
    } else {
        pilotpoint_machine_get_frame(320.0f, y, (s32)(586.0f * scale), (s32)(134.0f * scale));
    }
}

/* Sets up the drawing of the model of the machine get screen (s_machine_get_model) at `pos`, scaled by `scale`,
 * with a 45 degree perspective; pilotpoint_machine_get_model_end restores it. */
static void pilotpoint_machine_get_model_begin(const Vec* pos, f32 scale) {
    prog_push_perspective();
    prog_set_perspective(45.0f, prog_get_aspect(), 0.001f, 100.0f);
    objput_set_z_mode(1, 7, 1);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate(pos);
    mathutil_mtxA_scale_s(scale);
    gxutil_load_mtxa();
}

/* Ends what pilotpoint_machine_get_model_begin set up: the z mode back to (1, 3, 1) and its perspective popped. */
static void pilotpoint_machine_get_model_end(void) {
    objput_set_z_mode(1, 3, 1);
    prog_pop_perspective();
}

/* The scale of a reward picture that pops up during frames 10 .. 24 of its row. */
static inline f32 pilotpoint_machine_get_pop_in(u8 frame) { return 0.1f + 0.06f * (f32)(frame - 10); }

/* The scale of a reward picture that shrinks away during frames 65 .. 79 of its row. */
static inline f32 pilotpoint_machine_get_pop_out(u8 frame) { return 1.0f - 0.06f * (f32)(frame - 65); }

/* SMD_PP_MACHINE_GET: without the memory card the game started with (until the window has once closed), a
 * countdown asks for it ("Canceled" when A gives up or the time is over: then the password or game over screen);
 * else the window closes and the rows of s_rewards are presented one after the other (the picture pops up
 * with a flash and a spinning star (BITMAP_ID(0x8D, 0x14)) over the model, its name below; the parts of one kind
 * share the picture; the tickets row counts 20 tickets up); after the last row everything fades out and the
 * memory card screen follows. */
/* @orig pilotpoint 0x00008A54 */
void pilotpoint_machine_get_update(void) {
    FontSprite sprite;
    LightDesc light;
    Vec pos;
    Vec model_pos;
    char name[0x40];
    s16 row;
    s16 type;
    s32 count;
    s32 dir;
    s32 prev_same;
    s32 next_same;
    u8 frame;
    u8 flash;
    f32 t;
    f32 s;
    f32 scale;

    sel_disp_bg(0);
    if ((s_machine_get_window_done == 0 && memcard_has_card(1) == 0) || s_machine_get_timer < 120) {
        /* no memory card: the countdown, A gives up */
        if ((g_pad_buttons_all.pressed & PAD_BUTTON_A) && s_machine_get_timer < 3240 && s_machine_get_timer >= 120) {
            s_machine_get_timer = 119;
            s_machine_get_window = 1.0f;
        }
        if (s_machine_get_timer <= 120 && s_machine_get_timer > 0) {
            if (s_machine_get_timer < 15) {
                s_machine_get_fade = s_machine_get_fade - 0.06f;
            }
            pilotpoint_message_frame(375.0f, s_machine_get_fade);
            if (1.0f == s_machine_get_window) {
                if (1.0f == s_machine_get_fade) {
                    pilotpoint_draw_countdown(-20, 180, 0);
                }
                font_print_reset();
                font_print_set_space_scale(0.5f);
                font_print_set_align(9);
                font_print_set_vertex_func(sprite_vtx_outline);
                font_print_set_vertex_param(7.0f);
                font_print_add_flags(0x80000000);
                if (g_language != LANGUAGE_JAPANESE) {
                    if (s_machine_get_fade >= 0.2f) {
                        font_print_set_scale(0.8f * s_machine_get_fade, 0.8f * s_machine_get_fade);
                        font_print_set_pos(320.0f, 370.0f);
                        font_printf(s_memcard_texts[PP_MEMCARD_TEXT_CANCELED][g_language]);
                    }
                } else if (s_machine_get_fade >= 0.2f) {
                    font_print_set_pos(320.0f, 375.0f);
                    font_print_set_scale(0.8f * s_machine_get_fade, 0.8f * s_machine_get_fade);
                    font_printf(s_memcard_texts[PP_MEMCARD_TEXT_CANCELED][g_language]);
                }
            }
        } else if (s_machine_get_timer > 120) {
            if (s_machine_get_window < 1.0f) {
                s_machine_get_window = s_machine_get_window + 0.06f;
            }
            pilotpoint_message_frame(375.0f, s_machine_get_window);
            if (1.0f == s_machine_get_window) {
                pilotpoint_draw_countdown(-20, 180, s_machine_get_timer - 120);
                font_print_reset();
                font_print_set_space_scale(0.5f);
                if (g_language == LANGUAGE_ENGLISH) {
                    font_print_set_scale(0.8f * s_machine_get_window, 0.8f * s_machine_get_window);
                    font_print_set_pos(320.0f, 358.0f);
                } else {
                    font_print_set_pos(320.0f, 360.0f);
                    font_print_set_scale(s_machine_get_window, s_machine_get_window);
                }
                font_print_set_space_scale(0.5f);
                font_print_set_vertex_func(sprite_vtx_outline);
                font_print_set_vertex_param(7.0f);
                font_print_set_align(9);
                font_print_add_flags(0x80000000);
                font_printf(s_memcard_texts[PP_MEMCARD_TEXT_NO_CARD][g_language]);
            }
        } else if (pilotpoint_has_password() == 0) {
            g_game_next_submode = SMD_PP_GAMEOVER;
        } else {
            g_game_next_submode = SMD_PP_PASSWORD;
        }
        if (s_machine_get_timer > 0) {
            s_machine_get_timer--;
        }
        return;
    }

    /* the message window closes */
    if (s_machine_get_window_done == 0) {
        pilotpoint_message_frame(375.0f, s_machine_get_window);
        scale = s_machine_get_window;
        if (scale <= 1.0f && scale > 0.1f) {
            s_machine_get_window = scale - 0.06f;
        } else if (scale <= 0.1f) {
            s_machine_get_window_done = 1;
        }
    }

    /* after the last row: everything fades out, then the memory card screen */
    if (s_rewards[s_machine_get_row].type == PP_REWARD_END || s_machine_get_skip != 0) {
        if (s_machine_get_fade > 0.1f) {
            pos.x = 0.02f;
            pos.y = -8.8f;
            pos.z = -60.0f;
            s_machine_get_fade = s_machine_get_fade - 0.06f;
            count = (s32)((s_machine_get_fade - 0.1f) / 0.06f);
            pilotpoint_machine_get_frame(320.0f, 402.0f, (s32)(400.0f * s_machine_get_fade),
                                         (s32)(36.0f * s_machine_get_fade));
            pilotpoint_machine_get_frame(449.0f, 329.0f, (s32)(14.21f * (f32)(u8)count), (s32)(3.2f * (f32)(u8)count));
            pilotpoint_machine_get_model_begin(&pos, 0.23f * s_machine_get_fade);
            objput_draw_model(s_machine_get_model);
            pilotpoint_machine_get_model_end();
        } else {
            g_game_next_submode = SMD_PP_MEMCARD;
        }
    }
    if (s_machine_get_window_done == 0) {
        return;
    }

    sprite = g_font_sprite_default;
    light = g_light_menu_desc;
    model_pos.x = 0.02f;
    model_pos.y = -8.8f;
    model_pos.z = -60.0f;
    mathutil_mtxA_to_mtxB();
    {
        f32 x = g_light_menu_desc.dir.x * 0.7f;
        f32 y = g_light_menu_desc.dir.y * 0.7f;

        light.dir.z = g_light_menu_desc.dir.z;
        light.dir.x = x - y;
        light.dir.y = x + y;
    }
    light_load_single(&light);

    /* the model zooms in and the frames open (once) */
    if (s_machine_get_frame < 10 && s_machine_get_intro != 0) {
        pilotpoint_machine_get_model_begin(&model_pos, 0.03f + 0.02f * (f32)s_machine_get_frame);
        objput_draw_model(s_machine_get_model);
        pilotpoint_machine_get_model_end();
        frame = s_machine_get_frame;
        pilotpoint_machine_get_frame(449.0f, 329.0f, (s32)(14.21f * (f32)frame), (s32)(3.2f * (f32)frame));
        scale = 0.1f + 0.09f * (f32)s_machine_get_frame;
        pilotpoint_machine_get_frame(320.0f, 402.0f, (s32)(400.0f * scale), (s32)(36.0f * scale));
        s_machine_get_frame++;
        return;
    }

    frame = s_machine_get_frame;
    if (frame >= 65 || (frame < 45 && s_rewards[s_machine_get_row].type != PP_REWARD_END)) {
        pilotpoint_machine_get_model_begin(&model_pos, 0.23f);
        objput_draw_model(s_machine_get_model);
        pilotpoint_machine_get_model_end();
    }
    if (s_rewards[s_machine_get_row].type != PP_REWARD_END) {
        s_machine_get_intro = 0;
        pilotpoint_machine_get_frame(320.0f, 402.0f, 400, 36);
        pilotpoint_machine_get_frame(449.0f, 329.0f, 142, 32);
    }
    if (s_machine_get_frame == 10 && s_rewards[s_machine_get_row].type != PP_REWARD_END) {
        sound_se_play(0xA9150200u);
    }

    /* the tickets */
    if (s_rewards[s_machine_get_row].type != PP_REWARD_END) {
        font_print_set_pos(383.0f, 321.0f);
        font_print_set_scale(0.6f, 0.7f);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_printf("Tickets");
    }
    if (s_rewards[s_machine_get_row].type != PP_REWARD_END) {
        font_print_set_space_scale(1.0f);
        if (s_rewards[s_machine_get_row].type != PP_REWARD_TICKETS) {
            font_print_set_pos(381.0f, 324.0f);
            font_print_set_scale(0.55f, 0.55f);
            font_printf("\x81\x40%9u\n", progress_get_tickets());
        } else {
            font_print_set_pos(381.0f, 324.0f);
            font_print_set_scale(0.55f, 0.55f);
            frame = s_machine_get_frame;
            if (frame >= 105 && frame < 125) {
                progress_set_tickets(progress_get_tickets() + 1);
                font_printf("\x81\x40%9u\n", progress_get_tickets());
                sound_se_play(0xA9010700u);
            } else if (frame >= 125) {
                font_printf("\x81\x40%9u\n", progress_get_tickets());
            } else {
                font_printf("\x81\x40%9u\n", progress_get_tickets());
            }
        }
    }

    /* the picture of the row */
    row = s_machine_get_row;
    type = s_rewards[row].type;
    if (type != PP_REWARD_END) {
        sprite.id = s_rewards[row].bitmap;
        sprite.x = 320.0f;
        sprite.y = 140.0f;
        sprite.z = 10.0f;
        sprite.flags = PILOTPOINT_SPRITE_CENTERED;
        if (type < PP_REWARD_BODY || type > PP_REWARD_BOOSTER) {
            frame = s_machine_get_frame;
            if (frame < 25 && frame >= 10) {
                sprite.scale_x = sprite.scale_y = pilotpoint_machine_get_pop_in(frame);
            } else if (frame >= 10 && frame < 65) {
                sprite.scale_x = sprite.scale_y = 1.0f;
            } else if (frame < 80 && frame >= 65 && type != PP_REWARD_TICKETS) {
                sprite.scale_x = sprite.scale_y = pilotpoint_machine_get_pop_out(frame);
            }
            if (type == PP_REWARD_TICKETS) {
                /* the tickets row stays until frame 165 */
                if (frame >= 150 && frame < 165) {
                    sprite.scale_x = sprite.scale_y = 1.0f - 0.06f * (f32)(frame - 150);
                    sprite_put(&sprite);
                }
                if (s_machine_get_frame >= 65 && s_machine_get_frame < 150) {
                    sprite.scale_x = sprite.scale_y = 1.0f;
                    sprite_put(&sprite);
                }
            }
            if (s_machine_get_frame < 80) {
                sprite_put(&sprite);
            }
        } else {
            /* parts: the rows of one kind share the picture (it pops up with the first, away with the last) */
            prev_same = 0;
            next_same = 0;
            if (row > 0) {
                prev_same = (s_rewards[row - 1].type == type);
            }
            if (row < PP_REWARD_NUM) {
                next_same = (s_rewards[row + 1].type == type);
            }
            if (prev_same == 0 && next_same != 0) {
                frame = s_machine_get_frame;
                if (frame < 25 && frame >= 10) {
                    sprite.scale_x = sprite.scale_y = pilotpoint_machine_get_pop_in(frame);
                } else {
                    sprite.scale_x = sprite.scale_y = 1.0f;
                }
                sprite_put(&sprite);
            } else if (prev_same != 0 && next_same != 0) {
                sprite.scale_x = sprite.scale_y = 1.0f;
                sprite_put(&sprite);
            } else if (prev_same != 0 && next_same == 0) {
                frame = s_machine_get_frame;
                if (frame < 80 && frame >= 65) {
                    sprite.scale_x = sprite.scale_y = pilotpoint_machine_get_pop_out(frame);
                } else {
                    sprite.scale_x = sprite.scale_y = 1.0f;
                }
                if (frame < 80) {
                    sprite_put(&sprite);
                }
            } else {
                frame = s_machine_get_frame;
                if (frame < 80 && frame >= 65) {
                    sprite.scale_x = sprite.scale_y = pilotpoint_machine_get_pop_out(frame);
                }
                if (frame < 25 && frame >= 10) {
                    sprite.scale_x = sprite.scale_y = pilotpoint_machine_get_pop_in(frame);
                }
                if (frame < 80) {
                    sprite_put(&sprite);
                }
            }
        }
    }

    /* the star: it flies down in a swing (frames 25 .. 44), then flashes over the model (45 .. 64) */
    frame = s_machine_get_frame;
    if (frame >= 25 && frame < 45) {
        dir = -100;
        if (s_machine_get_row % 2 == 0) {
            dir = 100;
        }
        t = (f32)(frame - 25);
        sprite.id = BITMAP_ID(0x8D, 0x14);
        s = mathutil_sin((s16)(s32)(32768.0f * (t / 20.0f)));
        sprite.z = 7.0f;
        sprite.rot_z = (s16)((s_machine_get_frame - 45) * 0x1000); /* (frame - 45) << 12 */
        sprite.y = 140.0f + 10.0f * t;
        sprite.x = 320.0f + (f32)dir * s;
        count = s_machine_get_frame - 25;
        if (count <= 10) {
            sprite.scale_x = sprite.scale_y = 0.3f + 0.07f * t * 1.0f;
            sprite.alpha = 0.3f + 0.04f * t * 1.0f;
        } else if (count <= 20 && count > 10) {
            t = t - 10.0f;
            sprite.scale_x = sprite.scale_y = 1.0f - 0.1f * t * 1.0f;
            sprite.alpha = 0.7f - 0.07f * t * 1.0f;
        }
        sprite.flags = PILOTPOINT_SPRITE_CENTERED;
        sprite_put(&sprite);
    } else if (frame < 65 && frame >= 45) {
        sprite.id = BITMAP_ID(0x8D, 0x14);
        sprite.x = 320.0f;
        sprite.y = 340.0f;
        sprite.z = 7.0f;
        sprite.flags = PILOTPOINT_SPRITE_CENTERED;
        if (frame < 65) {
            flash = (u8)(s32)(12.75f * (f32)(frame - 45));
            sprite.color_add.a = 0;
            sprite.color_add.b = flash;
            sprite.scale_x = sprite.scale_y = 0.01f + 0.1f * (f32)(frame - 45);
            sprite.alpha = 1.0f - 0.05f * (f32)(frame - 45);
            sprite.color_add.g = flash;
            sprite.color_add.r = flash;
        }
        if (frame == 51) {
            sound_se_play(0xA9000800u);
        }
        sprite_put(&sprite);
    }

    /* the model flashes with the star */
    frame = s_machine_get_frame;
    if (frame >= 45 && frame < 65) {
        t = (f32)(s16)(frame - 45);
        s = mathutil_sin((s16)(s32)(32768.0f * (t / 20.0f)));
        pilotpoint_machine_get_model_begin(&model_pos, 0.23f);
        objput_set_color_add_rgba(0.5f * s, 0.5f * s, 0.5f * s, 0.0f);
        objput_set_alpha(1.0f - 0.2f * s);
        objput_draw_model(s_machine_get_model);
        objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
        pilotpoint_machine_get_model_end();
    }

    /* the name of the row */
    frame = s_machine_get_frame;
    if (frame >= 25) {
        scale = 0.2f * (f32)(frame - 25);
        font_print_set_align(9);
        if (scale >= 1.0f) {
            scale = 1.0f;
        }
        font_print_set_scale(scale, scale);
        font_print_set_pos(320.0f, 402.0f);
        row = s_machine_get_row;
        switch (s_rewards[row].type) {
            case PP_REWARD_COURSE:
                font_printf("%s", g_course_names[s_rewards[row].id][g_language]);
                break;
            case PP_REWARD_MACHINE:
                font_printf("%s", car_get_display_name(s_rewards[row].id, (s16)g_language, name));
                break;
            case PP_REWARD_BODY:
            case PP_REWARD_COCKPIT:
            case PP_REWARD_BOOSTER:
                font_printf("%s", sel_get_part_name_first(s_rewards[row].id, name, (s16)g_language));
                break;
            case PP_REWARD_TICKETS:
                if (g_language != LANGUAGE_JAPANESE) {
                    font_printf("%s", "F-ZERO Tickets");
                } else {
                    font_printf("%s", "\x82\x65\x81\x7C\x82\x79\x82\x64\x82\x71\x82\x6E\x83\x60\x83\x50\x83\x62\x83\x67");
                }
                break;
            case PP_REWARD_BGM:
                if (g_language != LANGUAGE_JAPANESE) {
                    font_printf("%s", "Special BGM");
                } else {
                    font_printf("%s", "\x83\x7E\x83\x85\x81\x5B\x83\x67\x83\x56\x83\x65\x83\x42\x82\xCC\x82\x61\x82\x66"
                                      "\x82\x6C");
                }
                break;
        }
    }

    /* next row after 105 frames (225 for the tickets) */
    frame = s_machine_get_frame;
    if ((frame == 105 && s_rewards[s_machine_get_row].type != PP_REWARD_TICKETS) || frame == 225) {
        s_machine_get_frame = 10;
        s_machine_get_row++;
        return;
    }
    if (s_rewards[s_machine_get_row].type != PP_REWARD_END) {
        s_machine_get_frame++;
    }
}

/* SMD_PP_MACHINE_GET: frees its pictures and its model archive. */
/* @orig pilotpoint 0x0000A1F4 */
void pilotpoint_machine_get_exit(void) {
    bitmap_unload_ctgr(0x97);
    bitmap_unload_ctgr(0x8D);
    if (g_language == LANGUAGE_JAPANESE) {
        game_free_extra_gma(GAME_EXTRA_GMA_OPERATION);
    } else {
        game_free_extra_gma(GAME_EXTRA_GMA_OPERATION_US);
    }
}

/* SMD_PP_MEMCARD: its pictures, the set-up timer (80 seconds) and the "pilotpoint_memcard_disp" task. */
/* @orig pilotpoint 0x0000A244 */
void pilotpoint_memcard_init(void) {
    bitmap_load_ctgr(0x97);
    sel_timer_set(4800);
    event_set_list(s_tasks2);
    s_memcard_task = (s16)event_add("pilotpoint_memcard_disp", pilotpoint_memcard_draw, NULL, 8);
}

/* SMD_PP_MEMCARD: once the set-up timer is over, the password or (pilotpoint_has_password() == 0) the game over screen
 * follows; meanwhile the game data is saved (silently) to the card in slot A when one is inserted and ready
 * (once per insertion). */
/* @orig pilotpoint 0x0000A2A4 */
void pilotpoint_memcard_update(void) {
    char comment[0x40];
    MemcardRequest req;

    sel_disp_bg(0);
    if (memcard_get_busy() != 0) {
        return;
    }
    if (sel_timer_is_off()) {
        g_game_next_submode = (pilotpoint_has_password() == 0) ? SMD_PP_GAMEOVER : SMD_PP_PASSWORD;
        return;
    }
    if (memcard_has_card(1) == 0) {
        s_memcard_requested = 0;
    } else if (memcard_get_card_state(1) == 0 && s_memcard_requested == 0) {
        progress_store_to_save();
        memcard_make_comment(1, comment);
        /* port: the original leaves the other fields of the request uninitialised */
        mem_set_fast(&req, 0, sizeof(req));
        req.type = MEMCARD_FILE_GAME;
        req.file_name = comment;
        req.data = &g_save_data;
        req.flags = MEMCARD_FILE_FLAG_SILENT | MEMCARD_FILE_FLAG_QUIET_END | MEMCARD_FILE_FLAG_AUTO;
        memcard_request(MEMMODE_SAVE, 1, &req);
        s_memcard_requested = 1;
        return;
    }
    memcard_is_done();
}

/* SMD_PP_MEMCARD: ends the display task. */
/* @orig pilotpoint 0x0000A398 */
void pilotpoint_memcard_exit(void) {
    bitmap_unload_ctgr(0x97);
    event_set_list(s_tasks2);
    event_kill(s_memcard_task);
}

/* The text style of the memory card screen's messages: centred, outlined, at `scale`. */
static void pilotpoint_memcard_text_style(f32 scale) {
    font_print_set_scale(scale, scale);
    font_print_set_align(9);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(7.0f);
}

/* The last message of the memory card screen (s_memcard_end_frames frames; it fades during the last 15, then the
 * set-up timer is ended): `text` at (320, 240). */
static void pilotpoint_memcard_end_message(const char* text) {
    if (s_memcard_end_frames > 0 && s_memcard_end_frames < 15) {
        s_memcard_fade = s_memcard_fade - 0.06f;
    } else if (s_memcard_end_frames == 0) {
        sel_timer_set(0);
    }
    font_print_set_pos(320.0f, 240.0f);
    pilotpoint_memcard_text_style(0.8f * s_memcard_fade);
    font_printf(text);
    s_memcard_end_frames--;
}

/* Task "pilotpoint_memcard_disp" (SMD_PP_MEMCARD): the messages of the save to the memory card in slot A. Without
 * a card (before the save) a countdown asks for one (A gives up after s_memcard_wait frames: "Canceled"); then
 * "Now saving", "Finished saving" or the error of the last operation (with the countdown). */
/* @orig pilotpoint 0x0000A3DC */
void pilotpoint_memcard_draw(void* arg) {
    const char* text;
    s32 result;

    (void)arg;
    /* port: never read by the game; silences -Wunused-but-set-global */
    (void)s_memcard_unk_9459;
    (void)s_memcard_unk_945A;
    (void)s_memcard_busy_shown;
    if (memcard_has_card(1) == 0 && s_memcard_saved == 0) {
        if (s_memcard_window < 1.0f) {
            s_memcard_window = s_memcard_window + 0.1f;
        }
        s_memcard_unk_9459 = 0;
        s_memcard_busy_shown = 0;
        if ((g_pad_buttons_all.pressed & PAD_BUTTON_A) && s_memcard_wait == 0 && s_memcard_timer > 0) {
            s_memcard_timer = 0;
        }
        pilotpoint_message_frame(240.0f, s_memcard_fade);
        if (s_memcard_fade >= 0.8f) {
            pilotpoint_draw_countdown(-20, 48, s_memcard_timer);
        }
        if (s_memcard_timer == 0) {
            if (s_memcard_end_frames > 15) {
                s_memcard_fade = 1.0f;
            }
            font_print_set_pos(320.0f, 215.0f);
            font_print_reset();
            font_print_set_space_scale(0.5f);
            font_print_set_scale(0.8f * s_memcard_fade, 0.8f * s_memcard_fade);
            font_print_set_vertex_func(sprite_vtx_outline);
            font_print_set_vertex_param(7.0f);
            font_print_set_align(9);
            font_print_add_flags(0x80000000);
            text = s_memcard_texts[PP_MEMCARD_TEXT_CANCELED][g_language];
            pilotpoint_memcard_end_message(text);
            return;
        }
        font_print_reset();
        font_print_set_pos(320.0f, 226.0f);
        font_print_set_scale(0.8f, 0.8f);
        font_print_set_space_scale(0.5f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(7.0f);
        font_print_set_align(9);
        font_print_add_flags(0x80000000);
        font_printf(s_memcard_texts[PP_MEMCARD_TEXT_NO_CARD][g_language]);
        s_memcard_timer--;
        if (s_memcard_wait > 0) {
            s_memcard_wait--;
        }
        return;
    }

    /* given up */
    if (s_memcard_timer == 0) {
        if (s_memcard_end_frames > 15) {
            s_memcard_fade = 1.0f;
        }
        pilotpoint_message_frame(240.0f, s_memcard_fade);
        font_print_set_pos(320.0f, 215.0f);
        font_print_reset();
        font_print_set_scale(0.8f * s_memcard_fade, 0.8f * s_memcard_fade);
        font_print_set_space_scale(0.5f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(7.0f);
        font_print_set_align(9);
        font_print_add_flags(0x80000000);
        text = s_memcard_texts[PP_MEMCARD_TEXT_CANCELED][g_language];
        pilotpoint_memcard_end_message(text);
        return;
    }

    /* not a memory card */
    if (CARDProbeEx(1, NULL, NULL) == CARD_RESULT_WRONGDEVICE) {
        if (s_memcard_window < 1.0f) {
            s_memcard_window = s_memcard_window + 0.1f;
        }
        pilotpoint_message_frame(240.0f, s_memcard_window);
        pilotpoint_draw_countdown(-20, 48, s_memcard_timer);
        font_print_reset();
        pilotpoint_memcard_text_style(0.8f * s_memcard_window);
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000);
        font_print_set_pos(320.0f, 220.0f);
        font_print_set_z(1.0f);
        font_printf(s_memcard_texts[PP_MEMCARD_TEXT_WRONG_DEVICE][g_language]);
        if (s_memcard_timer > 0) {
            s_memcard_timer--;
        }
        return;
    }

    /* "Now saving" */
    if (memcard_card_ready(1) == 0 && memcard_has_card(1) != 0) {
        if (s_memcard_window < 1.0f) {
            s_memcard_window = s_memcard_window + 0.1f;
        }
        pilotpoint_message_frame(240.0f, s_memcard_window);
        font_print_reset();
        font_print_set_pos(320.0f, 240.0f);
        pilotpoint_memcard_text_style(0.8f * s_memcard_window);
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000);
        font_printf(s_memcard_texts[PP_MEMCARD_TEXT_SAVING][g_language]);
        return;
    }
    if (memcard_get_busy() != 0) {
        if (s_memcard_window < 1.0f) {
            s_memcard_window = s_memcard_window + 0.1f;
        }
        pilotpoint_message_frame(240.0f, s_memcard_window);
        s_memcard_unk_945A = 0;
        s_memcard_busy_shown = 1;
        font_print_reset();
        font_print_set_pos(320.0f, 240.0f);
        pilotpoint_memcard_text_style(0.8f * s_memcard_window);
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000);
        font_printf(s_memcard_texts[PP_MEMCARD_TEXT_SAVING][g_language]);
        return;
    }

    /* "Finished saving" */
    if (memcard_is_done() != 0) {
        if (s_memcard_end_frames > 15) {
            s_memcard_fade = 1.0f;
        }
        pilotpoint_message_frame(240.0f, s_memcard_fade);
        font_print_set_pos(320.0f, 240.0f);
        pilotpoint_memcard_text_style(0.8f * s_memcard_window);
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000);
        text = s_memcard_texts[PP_MEMCARD_TEXT_SAVED][g_language];
        if (s_memcard_end_frames > 0 && s_memcard_end_frames < 15) {
            s_memcard_fade = s_memcard_fade - 0.06f;
        } else if (s_memcard_end_frames == 0) {
            sel_timer_set(0);
        }
        font_print_set_pos(320.0f, 240.0f);
        pilotpoint_memcard_text_style(0.8f * s_memcard_fade);
        font_printf(text);
        s_memcard_saved = 1;
        s_memcard_end_frames--;
        return;
    }

    /* the error of the last operation */
    if (s_memcard_window < 1.0f) {
        s_memcard_window = s_memcard_window + 0.1f;
    }
    if (s_memcard_wait == 0) {
        if ((g_pad_buttons_all.pressed & PAD_BUTTON_A) && s_memcard_timer > 0) {
            s_memcard_timer = 0;
        }
    } else {
        s_memcard_wait--;
    }
    if (s_memcard_timer > 0) {
        s_memcard_timer--;
    }
    result = memcard_get_last_result();
    if (s_memcard_window > 0.2f) {
        pilotpoint_message_frame(240.0f, s_memcard_window);
        pilotpoint_draw_countdown(-20, 48, s_memcard_timer);
    }
    font_print_reset();
    pilotpoint_memcard_text_style(0.8f * s_memcard_window);
    font_print_set_space_scale(0.5f);
    font_print_add_flags(0x80000000);
    if (memcard_has_card(1) == 0 && s_memcard_saved != 0) {
        s_memcard_saved = 0;
    }
    switch (result) {
        case CARD_RESULT_NOFILE:
            font_print_set_pos(320.0f, 227.0f);
            text = s_memcard_texts[PP_MEMCARD_TEXT_NO_FILE][g_language];
            break;
        case CARD_RESULT_IOERROR:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(328.0f, 234.0f);
            } else {
                font_print_set_pos(320.0f, 227.0f);
            }
            text = s_memcard_texts[PP_MEMCARD_TEXT_IO_ERROR][g_language];
            break;
        case CARD_RESULT_BROKEN:
        case MEMCARD_RESULT_BROKEN_DATA:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(332.0f, 227.0f);
            } else {
                font_print_set_pos(320.0f, 227.0f);
            }
            text = s_memcard_texts[PP_MEMCARD_TEXT_BROKEN][g_language];
            break;
        case CARD_RESULT_ENCODING:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(317.0f, 227.0f);
            } else {
                font_print_set_pos(320.0f, 227.0f);
            }
            text = s_memcard_texts[PP_MEMCARD_TEXT_ENCODING][g_language];
            break;
        case MEMCARD_RESULT_OTHER_CARD:
            if (g_language != LANGUAGE_JAPANESE) {
                font_print_set_pos(310.0f, 234.0f);
            } else {
                font_print_set_pos(315.0f, 227.0f);
            }
            text = s_memcard_texts[PP_MEMCARD_TEXT_OTHER_CARD][g_language];
            break;
        default:
            font_print_set_pos(320.0f, 227.0f);
            text = s_memcard_texts[PP_MEMCARD_TEXT_SAVE_FAILED][g_language];
            break;
    }
    font_printf(text);
}

/* SMD_PP_PASSWORD: 480 frames; the record of the AX course and its password (record_code_make). */
/* @orig pilotpoint 0x0000B398 */
void pilotpoint_password_init(void) {
    s_license_card_expired = 0;
    s_timer = 480;
    ax_get_record(ax_course_index((u8)g_race_setup.course), &s_password_record);
    record_code_make();
    sound_se_play(0xA9122800u);
}

/* SMD_PP_PASSWORD: the password screen; after the first 60 frames A (or the end of s_timer) goes on to the game over
 * screen with the music faded out. */
/* @orig pilotpoint 0x0000B400 */
void pilotpoint_password_update(void) {
    sel_disp_bg(0);
    sel_disp_memcard_slots();
    pilotpoint_password_draw();
    pilotpoint_draw_card_notes(1.0f);
    if (s_timer < 420 && ((g_pad_buttons_all.pressed & PAD_BUTTON_A) || s_timer < 0)) {
        g_game_next_submode = SMD_PP_GAMEOVER;
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    }
}

/* Exit function of SMD_PP_PASSWORD (the "password" scene); it does nothing. */
/* @orig pilotpoint 0x0000B480 */
void pilotpoint_password_exit(void) {}

/* The password screen (sliding in from the right during the first 30 frames): the course and machine of the AX
 * record with the machine's setting, "Your Record PASSWORD" with the password (record_code_get_text), the time
 * and the custom parts, and the address of the internet ranking. */
/* @orig pilotpoint 0x0000B484 */
void pilotpoint_password_draw(void) {
    FontSprite sprite;
    f32 slide;
    f32 pulse;
    f32 left;
    f32 center;
    f32 text_x;
    f32 width;
    u32 time;
    u8 course;
    u8 machine;
    u8 setting;
    s32 cell;
    s16 body;
    s16 cockpit;
    s16 booster;

    if (s_timer > 450) {
        slide = 0.0333333351f * (640.0f * (f32)(30 - (480 - s_timer)));
    } else {
        slide = 0.0f;
    }
    course = ax_course_index((u8)g_race_setup.course);
    time = (u32)(s_password_record.minutes * 60000 + s_password_record.milliseconds) +
           (u32)(s_password_record.seconds * 1000);
    machine = s_password_record.machine;
    setting = s_password_record.setting;
    pulse = 0.15f * mathutil_sin((s16)(g_frame_counter * 0x444));

    /* the frames, the setting slider, the course and machine names and the machine */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 5);
    left = 48.0f - slide;
    sprite.x = left;
    sprite.y = 87.0f;
    sprite.z = 0.101f;
    sprite.flags = 5;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    center = 320.0f - slide;
    pulse = 0.3f + pulse;
    sprite.id = BITMAP_ID(0x91, 4);
    sprite.x = center;
    sprite.y = 153.0f;
    sprite.z = 0.099f;
    sprite.flags = SPRITE_ALIGN_END | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.color.r = 0x00;
    sprite.color.g = 0xFF;
    sprite.color.b = 0xFF;
    sprite.alpha = pulse;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 4);
    sprite.x = center;
    sprite.y = 153.0f;
    sprite.z = 0.099f;
    sprite.flags = SPRITE_FLAG_FLIP_U | 1u | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.color.r = 0x00;
    sprite.color.g = 0xFF;
    sprite.color.b = 0xFF;
    sprite.alpha = pulse;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 2);
    sprite.x = 346.0f - slide;
    sprite.y = 217.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 3);
    sprite.y = 217.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.z = sprite.z - 0.001f;
    sprite.x = (346.0f + (f32)((setting - 50) * 15 / 50)) - slide;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 0);
    sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(course * 36), (s16)bitmap_get_width(BITMAP_ID(0x91, 0)), 36);
    sprite.x = 228.0f - slide;
    sprite.y = 105.0f;
    sprite.scale_x = sprite.scale_x * 0.8f;
    sprite.scale_y = sprite.scale_y * 0.8f;
    sprite.z = 0.099f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 1);
    sprite_set_sub_image(&sprite, sprite.id, 0, (s16)(course * 28), (s16)bitmap_get_width(BITMAP_ID(0x91, 1)), 28);
    sprite.x = 466.0f - slide;
    sprite.y = 105.0f;
    sprite.z = 0.099f;
    sprite.scale_x = sprite.scale_x * 0.8f;
    sprite.scale_y = sprite.scale_y * 0.8f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x91, 6);
    sprite_grid_set(0, 0, 64, 64, 6, 7);
    cell = machine;
    if (cell < 0) {
        cell = 0;
    } else if (cell > 41) {
        cell = 41;
    }
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(cell % 6), (s16)(cell / 6));
    sprite.x = 286.0f - slide;
    sprite.y = 217.0f;
    sprite.z = 0.099f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(&sprite);

    /* the headings */
    font_print_reset();
    font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
    font_print_set_align(9);
    text_x = 320.0f + slide;
    font_print_set_pos(text_x, 52.0f);
    font_print_set_scale(0.666666687f, 0.583333313f);
    font_print_add_flags(0x80000000);
    font_printf("Your Record PASSWORD");
    font_draw_panel(NULL, text_x, 52.0f, 488.0f, 28.0f, 0.101f);
    font_print_set_pos(226.0f - slide, 189.0f);
    font_print_set_scale(0.5f, 0.416666657f);
    font_printf("MACHINE DATA");
    font_print_set_pos(470.0f - slide, 189.0f);
    font_printf("BEST TOTAL TIME");

    /* the internet ranking */
    font_print_reset();
    font_print_set_color((GXColor){0xFF, 0x80, 0x00, 0x00});
    font_print_set_align(9);
    font_print_set_pos(text_x, 280.0f);
    font_print_add_flags(0x80000000);
    font_print_set_scale(0.5f, 0.5f);
    if (g_language == LANGUAGE_JAPANESE) {
        font_printf("\x82" "e\x81|\x82y\x82" "d\x82q\x82n\x8C\xF6\x8E\xAE\x83y\x81[\x83W\x81w/bcffff00/http://f-zero."
                    "jp//bcff8000/\x81x\x82\xC5\x83p\x83X\x83\x8F\x81[\x83h\x82\xF0\n"
                    "\x93\xFC\x97\xCD\x82\xB7\x82\xEA\x82\xCE\x81" "A\x83" "C\x83\x93\x83^\x81[\x83l\x83" "b\x83g\x83"
                    "\x89\x83\x93\x83L\x83\x93\x83O\x82\xC9\x8EQ\x89\xC1\x82\xC5\x82\xAB\x82\xDC\x82\xB7\x81" "B");
    } else {
        font_printf("Enter your password at the F-ZERO official website\n"
                    "(/bcffff00/http://f-zero.jp/bcff8000/) to join the Internet Ranking! ");
    }
    font_draw_panel(NULL, text_x, 280.0f, 488.0f, 44.0f, 0.101f);

    /* the password (squeezed to 500 pixels), the time and the parts */
    font_print_reset();
    font_print_set_shadow();
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
    font_print_set_align(9);
    font_print_add_flags(0x80000000);
    font_print_set_z(0.09f);
    font_print_set_pos(272.0f + left, 151.0f);
    font_print_set_scale(1.25f, 1.08333337f);
    width = font_get_line_width(record_code_get_text());
    if (width > 500.0f) {
        font_print_set_scale(30.0f * (500.0f / width) / 24.0f, 1.08333337f);
    }
    font_printf("%s", record_code_get_text());
    font_print_set_pos(422.0f + left, 217.0f);
    font_print_set_scale(1.0f, 1.08333337f);
    font_printf("%01d'%02d\"%03d", time / 1000 / 60, time / 1000 - time / 1000 / 60 * 60, time - time / 1000 * 1000);
    booster = sel_get_part_of_kind(2, record_code_get_part2());
    cockpit = sel_get_part_of_kind(1, record_code_get_part1());
    body = sel_get_part_of_kind(0, record_code_get_part0());
    sel_disp_parts_icon((s16)(s32)(166.0f - slide), (s16)(s32)217.0f, 10, machine, (s16)g_language, body, cockpit,
                        booster, 0.9f, 0.9f, 0.1f);
}

/* SMD_PP_GAMEOVER: 366 frames. */
/* @orig pilotpoint 0x0000BCDC */
void pilotpoint_gameover_init(void) {
    s_license_card_expired = 0;
    s_timer = 366;
}

/* SMD_PP_GAMEOVER: the two halves of the "GAME OVER" plate (BITMAP_ID(0x92, 8) from the top, BITMAP_ID(0x92, 7)
 * from the bottom) fall together (30 frames), bounce, shake (frames 306 .. 300 left), then the text plate
 * (BITMAP_ID(0x92, 1)) zooms out; the texts fade in from frame 270 left on; at the end the dest submode follows. */
/* @orig pilotpoint 0x0000BCF8 */
void pilotpoint_gameover_update(void) {
    FontSprite sprite;
    s32 shake_x;
    s32 shake_y;
    s32 timer;
    f32 t;
    f32 y;
    f32 alpha;

    shake_x = (s32)(-5.0f + 10.0f * ((f32)pilotpoint_rand() / 32767.0f));
    shake_y = (s32)(-5.0f + 10.0f * ((f32)pilotpoint_rand() / 32767.0f));
    sel_disp_bg(0);
    sel_disp_memcard_slots();
    sel_disp_help_icons(0, 1);
    if (s_timer == 336.0) {
        sound_se_play(0xA9150100u);
    } else if (s_timer == 318.0) {
        sound_se_play(0xA9150100u);
    } else if (s_timer == 306.0) {
        sound_se_play(0xA9150000u);
        sound_se_play(0xA9110600u);
    }

    /* the plate */
    timer = s_timer;
    if (timer > 336.0) {
        /* falling */
        t = (f32)((f32)(366.0 - timer) / 29.0);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x92, 8);
        sprite.x = 320.0f;
        sprite.flags = 2u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        y = t * (224.0f * t * t);
        sprite.y = y;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x92, 7);
        sprite.x = 320.0f;
        sprite.y = 448.0f - y;
        sprite.flags = 2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_put(&sprite);
    } else if (timer > 318.0) {
        /* bouncing */
        t = (f32)((f32)(336.0 - timer) / 17.0);
        sprite = g_font_sprite_default;
        y = 204.0f + 20.0f * fabsf(mathutil_sin((s16)(s32)(16384.0f + 32768.0f * mathutil_sqrt(t))));
        sprite.id = BITMAP_ID(0x92, 8);
        sprite.x = 320.0f;
        sprite.y = y;
        sprite.flags = 2u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x92, 7);
        sprite.x = 320.0f;
        sprite.y = 448.0f - y;
        sprite.flags = 2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite_put(&sprite);
    } else if (timer > 306.0) {
        sprite = g_font_sprite_default;
        sprite.x = 320.0f;
        sprite.y = 224.0f;
        sprite.flags = 2u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.id = BITMAP_ID(0x92, 8);
        sprite_put(&sprite);
        sprite.flags = 2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.id = BITMAP_ID(0x92, 7);
        sprite_put(&sprite);
    } else if (timer > 300) {
        /* shaking */
        sprite = g_font_sprite_default;
        sprite.x = (f32)(shake_x + 320);
        sprite.flags = 2u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.y = (f32)(shake_y + 224);
        sprite.id = BITMAP_ID(0x92, 8);
        sprite_put(&sprite);
        sprite.flags = 2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.id = BITMAP_ID(0x92, 7);
        sprite_put(&sprite);
    } else {
        sprite = g_font_sprite_default;
        sprite.x = 320.0f;
        sprite.y = 224.0f;
        sprite.flags = 2u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.id = BITMAP_ID(0x92, 8);
        sprite_put(&sprite);
        sprite.flags = 2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
        sprite.id = BITMAP_ID(0x92, 7);
        sprite_put(&sprite);
    }
    if ((u32)g_submode_frame_count == 66.0) {
        sound_bgm_play(g_sound_streams->adxt[0], 0x27);
    }

    /* the texts */
    font_print_reset();
    font_print_set_shadow();
    font_print_set_align(9);
    font_print_add_flags(0x80000000);
    alpha = 1.0f;
    if (s_timer > 300) {
        alpha = 0.0f;
    } else if (s_timer > 270.0) {
        alpha = alpha - (f32)((f32)(s_timer - 270.0) / 30.0);
    }
    font_print_set_alpha(alpha);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
    pilotpoint_draw_card_notes(alpha);

    /* the text plate */
    sprite = g_font_sprite_default;
    timer = s_timer;
    sprite.id = BITMAP_ID(0x92, 1);
    sprite.x = 320.0f;
    sprite.y = 224.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.z = 0.09f;
    if (timer > 318.0) {
        sprite.scale_x = 0.0f;
        sprite.scale_y = 0.0f;
        sprite.alpha = 0.0f;
    } else if (timer > 306.0) {
        t = mathutil_sqrt((f32)((f32)((f64)(timer - 300) - 6.0) / 12.0));
        sprite.scale_x = 1.0f + t;
        sprite.scale_y = 1.0f + t;
        sprite.alpha = 1.0f - t;
    } else if (timer > 300) {
        sprite.x = 320.0f + (f32)shake_x;
        sprite.y = 224.0f + (f32)shake_y;
    }
    sprite_put(&sprite);
    if (s_timer < 0) {
        g_game_next_submode = SMD_PP_DEST;
    }
}

/* Exit function of SMD_PP_GAMEOVER (the "gameover" scene); it does nothing. */
/* @orig pilotpoint 0x0000C4F4 */
void pilotpoint_gameover_exit(void) {}

/* SMD_PP_DEST: the music fades out (60 frames). */
/* @orig pilotpoint 0x0000C4F8 */
void pilotpoint_dest_init(void) {
    g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    s_timer = 60;
}

/* SMD_PP_DEST: the "GAME OVER" plate stays while the screen fades to black (s_timer), then the title follows. */
/* @orig pilotpoint 0x0000C518 */
void pilotpoint_dest_update(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 224.0f;
    sprite.flags = 2u | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.id = BITMAP_ID(0x92, 8);
    sprite_put(&sprite);
    sprite.flags = 2u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.id = BITMAP_ID(0x92, 7);
    sprite_put(&sprite);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x92, 1);
    sprite.x = 320.0f;
    sprite.y = 224.0f;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.z = 0.09f;
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_shadow();
    font_print_set_align(9);
    font_print_add_flags(0x80000000);
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
    pilotpoint_draw_card_notes(1.0f);
    if (s_timer > 0) {
        screen2d_set_fade_alpha(1.0f - (f32)s_timer / 60.0f);
    } else {
        g_game_next_mode = MD_TITLE;
    }
}

/* Exit function of SMD_PP_DEST (the "dest" scene); it does nothing. */
/* @orig pilotpoint 0x0000C698 */
void pilotpoint_dest_exit(void) {}

/* Prints a label of the result screen (at the font position set by the caller): rows whose y is not 0 and fully
 * shown labels at once; while a row label fades in it is typed: the part of the text matching the opacity with a
 * blinking cursor "_" (from opacity 0.6 on the whole text and the cursor). */
/* @orig pilotpoint 0x0000C69C */
void pilotpoint_result_draw_label(const PilotPointLabel* label, f32 alpha) {
    char text[0x100];
    u32 n;

    if (label->y != 0 || 1.0f == alpha) {
        sprintf(text, "%s", label->texts[g_language]);
        font_printf(text);
        return;
    }
    if (alpha < 0.6f) {
        n = (u32)((f32)strlen(label->texts[g_language]) * alpha);
        strncpy(text, label->texts[g_language], n);
        if (((u32)g_frame_counter & 3) < 2) {
            text[n] = '_';
            text[n + 1] = '\0';
        } else {
            text[n] = '\0';
        }
    } else if (((u32)g_frame_counter & 3) < 2) {
        sprintf(text, "%s_", label->texts[g_language]);
    } else {
        sprintf(text, "%s", label->texts[g_language]);
    }
    font_printf(text);
}

/* Prints the points of a category (at the font position set by the caller when they are shown at once): while
 * the row fades in the digits appear one after the other from the right at (x, y; y 0: the current row), the
 * next digit flickering at random. */
/* @orig pilotpoint 0x0000C850 */
void pilotpoint_result_draw_points(PilotPointScore* score, f32 alpha) {
    char glyph[2];
    s32 y;
    f32 progress;
    u32 digits;
    u32 end;
    u32 i;
    s32 value;
    s32 x_offset;
    u8 c;

    if (score == NULL || 0.0f == alpha) {
        return;
    }
    if (1.0f == alpha || score->points == 0) {
        font_print_set_scale(score->scale_x, score->scale_y);
        font_printf("%d", score->points);
        return;
    }
    if (score->y == 0) {
        y = s_result_row_y;
    } else {
        y = score->y;
    }
    progress = alpha * alpha;
    /* the number of digits (the variable holds the power of ten until it is found, as in the original) */
    digits = 10;
    for (i = 0; i < 10; i++) {
        if (fabsf((f32)score->points) < (f64)digits) {
            digits = i + 1;
            break;
        }
        digits *= 10;
    }
    if (score->points < 0) {
        digits++;
    }
    end = digits + 1;
    x_offset = 0;
    value = (s32)fabsf((f32)score->points);
    for (i = 0; i < digits; i++) {
        if (score->points < 0 && i == digits - 1) {
            c = '-';
        } else {
            c = (u8)(value % 10 + '0');
            value = value / 10;
        }
        if ((f32)(i + 2) / (f32)end < progress) {
            font_print_set_pos((f32)(score->x - x_offset), (f32)y);
            font_print_set_scale(score->scale_x, score->scale_y);
            font_printf("%c", c);
            glyph[0] = (char)c;
            glyph[1] = '\0';
            x_offset = (s32)((f32)x_offset + font_get_text_width(glyph));
        } else if ((f32)i / (f32)end < progress) {
            font_print_set_pos((f32)(score->x - x_offset), (f32)y);
            font_print_set_scale(score->scale_x, score->scale_y);
            c = (u8)(pilotpoint_rand() % 10 + '0');
            font_printf("%c", c);
            glyph[0] = (char)c;
            glyph[1] = '\0';
            x_offset = (s32)((f32)x_offset + font_get_text_width(glyph));
        }
    }
}

/* The rank icon `rank` (cell rank % 10, rank / 10 of PILOTPOINT_BMP_RANKS) at x 230 and 410 of the row y 264. */
static void pilotpoint_draw_rank_icons(FontSprite* sprite, s32 rank) {
    *sprite = g_font_sprite_default;
    sprite->id = PILOTPOINT_BMP_RANKS;
    sprite_grid_set(0, 0, 20, 20, 10, 4);
    sprite_set_grid_cell(sprite, sprite->id, (s16)(rank % 10), (s16)(rank / 10));
    sprite->x = 230.0f;
    sprite->y = 264.0f;
    sprite->z = 0.05f;
    sprite->flags = PILOTPOINT_SPRITE_CENTERED;
    sprite_put(sprite);
    sprite->x = 410.0f;
    sprite_put(sprite);
}

/* The notice "Pilot Rank upgraded!" of the result screen (`frames` left of PILOTPOINT_NOTICE_FRAMES): its window
 * opens (18 frames), the old rank flashes over to the new one (frames 168 .. 138 left; the new rank from 153 on),
 * the rank-up banner (BITMAP_ID(0x92, 2)) shrinks in, and the window closes during the last 18 frames. */
/* @orig pilotpoint 0x0000CC70 */
void pilotpoint_result_notice_rank_up(s32 frames) {
    FontSprite sprite;
    f32 t;
    f32 s;
    f32 scale;

    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_FRAME;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.z = 0.09f;
    if (frames > 222.0) {
        /* the window opens */
        t = (f32)((f32)(240 - frames) / 18.0);
        sprite.x = 320.0f;
        sprite.y = 224.0f;
        sprite.alpha = t;
        sprite.alpha = t * t;
        sprite_put_frame(&sprite, 300.0f * (t * t), 160.0f * (t * t), 8.0f, 8.0f);
        return;
    }
    if (!(frames > 18.0)) {
        /* the window closes */
        t = (f32)((f32)frames / 18.0);
        sprite.x = 320.0f;
        sprite.y = 224.0f;
        sprite.alpha = t;
        sprite.alpha = t * t;
        sprite_put_frame(&sprite, 300.0f * (t * t), 160.0f * (t * t), 8.0f, 8.0f);
        return;
    }

    if (frames == 222.0) {
        sound_se_play(0xA9110100u);
    }
    sprite.x = 320.0f;
    sprite.y = 224.0f;
    sprite_put_frame(&sprite, 300.0f, 160.0f, 8.0f, 8.0f);
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    font_print_set_align(9);
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_pos(320.0f, 207.0f);
    font_printf("%s", s_texts_rank_up[g_language]);

    /* the flash between the old and the new rank */
    if (frames < 168.0 && frames > 138.0) {
        t = (f32)((f32)(frames - 138.0) / 30.0);
        s = (f32)(0.5 - fabs(t - 0.5f)) * 2.0f;
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x4D);
        sprite.x = 320.0f;
        sprite.y = 264.0f;
        sprite.z = 0.04f;
        sprite.flags = PILOTPOINT_SPRITE_CENTERED;
        scale = 5.0f * s * s;
        sprite.scale_x = scale;
        sprite.scale_y = scale;
        sprite_put(&sprite);
    }
    if (frames > 153.0) {
        font_print_set_scale(0.7f, 0.7f);
        font_print_set_pos(320.0f, 264.0f);
        font_printf("%s", s_rank_name_old);
        pilotpoint_draw_rank_icons(&sprite, s_rank_old);
    } else {
        font_print_set_style(2);
        font_print_set_pos(320.0f, 264.0f);
        font_print_set_scale(0.7f, 0.7f);
        font_print_set_color((GXColor){0xFF, 0xFF, 0x40, 0xFF});
        font_printf("%s", s_rank_name_new);
        font_print_set_style(0);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
        pilotpoint_draw_rank_icons(&sprite, s_rank_new);
    }

    /* the banner */
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x92, 2);
    sprite.z = 0.07f;
    sprite.x = 320.0f;
    sprite.y = 179.0f;
    t = pilotpoint_clamp01((f32)((f32)(frames - 204.0) / 18.0));
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.alpha = (1.0f - t) * (1.0f - t);
    scale = 1.0f + 2.0f * t;
    sprite.scale_x = scale;
    sprite.scale_y = scale;
    sprite_put(&sprite);
}

/* The notices "You have the required Pilot Points!", "Promoted to Pilot Title!" and "Pilot Title upgraded!" of the
 * result screen (`frames` left of PILOTPOINT_NOTICE_FRAMES; the three functions of the original are copies of each
 * other that differ in the sound, the texts and the banner): the window opens (18 frames), the sound `se` at 222
 * frames left, the text, the banner `banner` shrinking in (frames 222 .. 204 left), and the window closes during the
 * last 18 frames. */
static void pilotpoint_result_notice(s32 frames, u32 se, const char* const* texts, u32 banner) {
    FontSprite sprite;
    f32 t;
    f32 scale;

    sprite = g_font_sprite_default;
    sprite.id = PILOTPOINT_BMP_FRAME;
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.z = 0.09f;
    if (frames > 222.0) {
        /* the window opens */
        t = (f32)((f32)(240 - frames) / 18.0);
        sprite.x = 320.0f;
        sprite.y = 224.0f;
        sprite.alpha = t;
        sprite.alpha = t * t;
        sprite_put_frame(&sprite, 300.0f * (t * t), 160.0f * (t * t), 8.0f, 8.0f);
        return;
    }
    if (!(frames > 18.0)) {
        /* the window closes */
        t = (f32)((f32)frames / 18.0);
        sprite.x = 320.0f;
        sprite.y = 224.0f;
        sprite.alpha = t;
        sprite.alpha = t * t;
        sprite_put_frame(&sprite, 300.0f * (t * t), 160.0f * (t * t), 8.0f, 8.0f);
        return;
    }

    if (frames == 222.0) {
        sound_se_play(se);
    }
    sprite.x = 320.0f;
    sprite.y = 224.0f;
    sprite_put_frame(&sprite, 300.0f, 160.0f, 8.0f, 8.0f);
    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    font_print_set_align(9);
    font_print_set_scale(0.8f, 0.8f);
    font_print_set_pos(320.0f, 244.0f);
    font_printf(texts[g_language]);

    /* the banner */
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    sprite = g_font_sprite_default;
    sprite.id = banner;
    sprite.z = 0.07f;
    sprite.x = 320.0f;
    sprite.y = 179.0f;
    t = pilotpoint_clamp01((f32)((f32)(frames - 204.0) / 18.0));
    sprite.flags = PILOTPOINT_SPRITE_CENTERED;
    sprite.alpha = (1.0f - t) * (1.0f - t);
    scale = 1.0f + 2.0f * t;
    sprite.scale_x = scale;
    sprite.scale_y = scale;
    sprite_put(&sprite);
}

/* The notice "You have the required Pilot Points!" (the banner BITMAP_ID(0x92, 0)). */
/* @orig pilotpoint 0x0000D2EC */
void pilotpoint_result_notice_parts(s32 frames) {
    pilotpoint_result_notice(frames, PILOTPOINT_SE_NOTICE_PARTS, s_texts_parts_notice, BITMAP_ID(0x92, 0));
}

/* The notice "Promoted to Pilot Title!" (the banner BITMAP_ID(0x92, 6)). */
/* @orig pilotpoint 0x0000D600 */
void pilotpoint_result_notice_title_new(s32 frames) {
    pilotpoint_result_notice(frames, PILOTPOINT_SE_NOTICE_TITLE, s_texts_title_new, BITMAP_ID(0x92, 6));
}

/* The notice "Pilot Title upgraded!" (the banner BITMAP_ID(0x92, 6)). */
/* @orig pilotpoint 0x0000D914 */
void pilotpoint_result_notice_title_up(s32 frames) {
    pilotpoint_result_notice(frames, PILOTPOINT_SE_NOTICE_TITLE, s_texts_title_up, BITMAP_ID(0x92, 6));
}

/* Called at the end of pilotpoint_result_init; empty in the retail game. */
/* @orig pilotpoint 0x0000DC28 */
void pilotpoint_result_init_empty(void) {}

/* The racer whose results the module shows (index of GameSettings.results): 0 while GameSettings.result_first_racer is
 * set (game_setup_race sets it to 0xFF), else GameSettings.result_racer. */
/* @orig pilotpoint 0x0000DC2C */
u8 pilotpoint_get_player(void) {
    GameSettings settings;
    u8 player;

    /* (the copy lies at sp + 8: the bytes read at sp + 0x147A / 0x1479 are the fields 0x1472 / 0x1471) */
    game_get_settings(&settings);
    if (settings.result_first_racer != 0) {
        player = 0;
    } else {
        player = settings.result_racer;
    }
    return player;
}

/* The garage's text `text` (PP_TEXT_*) in `language`. */
/* @orig pilotpoint 0x0000DC6C */
const char* pilotpoint_get_text(s16 text, s16 language) { return s_texts[text][language]; }

/* The notes under the password, game over and end screens: with s_license_card_expired the notes that the F-ZERO
 * LICENSE CARD expired, and "Please take your Memory Card." while memcard_has_card(1). The password screen draws
 * them in a window of their own (opacity `alpha`); on the other screens (font already set up by the caller) a panel
 * is drawn around the text with the opacity `alpha`. */
/* @orig pilotpoint 0x0000DC90 */
void pilotpoint_draw_card_notes(f32 alpha) {
    FontSprite sprite;
    GXColor color;

    if (g_game_submode != SMD_PP_PASSWORD) {
        font_frame_begin();
    } else {
        sprite = g_font_sprite_default;
        sprite.id = PILOTPOINT_BMP_FRAME;
        sprite.x = 320.0f;
        sprite.y = 375.0f;
        sprite.z = 0.08f;
        sprite.flags = PILOTPOINT_SPRITE_CENTERED;
        sprite.alpha = alpha;
        sprite_put_frame(&sprite, 428.0f, 130.0f, 8.0f, 8.0f);
        font_print_reset();
        font_print_set_shadow();
        font_print_set_align(9);
        font_print_add_flags(0x80000000);
    }
    font_print_set_space_scale(0.5f);
    font_print_set_z(0.07f);
    if (memcard_has_card(1) != 0) {
        if (s_license_card_expired != 0) {
            font_print_set_pos(320.0f, 364.0f);
            font_print_set_scale(0.5416667f, 0.5416667f);
            font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
            font_printf(s_texts_license_expired[g_language]);
            font_printf(s_texts_license_renew[g_language]);
            font_printf(s_texts_license_next_time[g_language]);
        } else {
            font_print_set_pos(320.0f, 375.0f);
        }
        font_print_set_scale(0.5416667f, 0.5416667f);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
        font_printf(s_texts_take_memcard[g_language]);
    } else if (s_license_card_expired != 0) {
        font_print_set_pos(320.0f, 364.0f);
        font_print_set_scale(0.5416667f, 0.5416667f);
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0xFF});
        font_printf(s_texts_license_expired[g_language]);
        font_printf(s_texts_license_renew[g_language]);
        font_printf(s_texts_license_next_time[g_language]);
    }
    if ((s_license_card_expired != 0 || memcard_has_card(1) != 0) && g_game_submode != SMD_PP_PASSWORD) {
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        color.a = (u8)(s32)(255.0f * alpha);
        font_frame_draw_panel_z(&color, 0.08f, 30.0f);
    }
}

/* Whether the race gets a password (else the game over screen follows): not for the race kind 9, nor while the
 * record of the AX course is 8'44"287. */
/* @orig pilotpoint 0x0000DF70 */
u8 pilotpoint_has_password(void) {
    AxRecord record;

    if (g_race_setup.mode == RACE_SETUP_MODE_AX_RACE) {
        return 0;
    }
    ax_get_record(ax_course_index((u8)g_race_setup.course), &record);
    if (record.minutes == 8 && record.seconds == 44 && record.milliseconds == 287) {
        return 0;
    }
    return 1;
}
