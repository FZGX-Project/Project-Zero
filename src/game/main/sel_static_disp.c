/* sel_static_disp.c - the drawing helpers of the selection screens that stay in main.rel (backgrounds,
 * frames, machine icons and panels, name entry checks, race result screens, part tables) (main.rel
 * 0x1332FC-0x150500). See sel_static_disp.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include <ctype.h>
#include "game.h"
#include "main/sel_static_disp.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/msl_math.h"
#include "dol/msl_stdlib.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/ax_data.h"
#include "main/background.h"
#include "main/bg_aur.h"
#include "main/bg_lig.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/face.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/ranking.h"
#include "main/relocation.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/stcoli.h"
#include "main/camera.h"
#include "main/enemy_ctrl.h"
#include "main/screen_effect.h"
/* clang-format on */

/* ---- .bss ---- */

/* g_sel_sorted_table (.bss 0x8E6B0): the keys of the named part combinations (SEL_PART_COMBO_KEY),
 * sorted at start-up by sel_init_part_combo_keys; sel_get_parts_machine_name looks a custom machine up in it. */
s32 g_sel_sorted_table[SEL_SORTED_TABLE_NUM];

/* The ring buffer of the machine names sel_get_parts_machine_name made of the parts' names (.bss 0x8E7E4, 0x5A4
 * bytes): s_sel_name_cache_next (0x8E7E4, the slot written next) and g_sel_slots (0x8E7E8-). On the console
 * main_init_sel_tables clears the index with the slots; it runs once at start-up, while the index is still 0. */
static s16 s_sel_name_cache_next;
SelSlot g_sel_slots[SEL_SLOT_NUM];

/* The race result screens (s_sel_result_screens): .bss 0x8E51D-0x8E52C (MWCC addresses them from
 * 0x8E518). */
/* g_sel_result_screen (.bss 0x8E51D): the result screen to show (SEL_RESULT_*). */
u8 g_sel_result_screen;
/* g_sel_result_check_record (.bss 0x8E520): set by sel_result_reset and when the time attack ranking is left for
 * another screen than "time" (sel_result_tm_rank_exit); the name entry (sel_result_tm_input_init) looks for a
 * new record once while it is set and clears it. */
s32 g_sel_result_check_record;
/* .bss 0x8E524: the result screen being shown (0xFF: none; sel_result_reset forces a new start). */
static u8 s_sel_result_cur;
/* g_sel_result_start_frame (.bss 0x8E528): g_frame_counter_b when the current result screen started. */
u32 g_sel_result_start_frame;
/* g_sel_result_toggle (.bss 0x8E52C): flipped by Z on controller 1 while a result screen runs. */
u8 g_sel_result_toggle;

/* .bss 0x8E424: g_frame_counter when Z was last pressed on the course screen (sel_disp_bgm_alt). */
static s32 s_sel_bgm_alt_frame;
/* .bss 0x8E598 / 0x8E62C: the forbidden words that still match the name (sel_name_filter). */
static u8 s_sel_name_cand_jp[SEL_NAME_WORD_JP_NUM];
static u8 s_sel_name_cand_en[SEL_NAME_WORD_EN_NUM];

/* ---- .data ---- */

/* One race result screen (s_sel_result_screens, .data 0x42B94). */
typedef struct SelResultScreen {
    /* 0x0 */ void (*init)(void);   /* when the screen starts */
    /* 0x4 */ void (*update)(void); /* every frame (while no racer is busy) */
    /* 0x8 */ void (*exit)(void);   /* when another screen replaces it */
    /* 0xC */ const char* name;
} SelResultScreen; /* size = 0x10 (console) */

/* .data 0x42B94, indexed by SEL_RESULT_* (g_sel_result_screen). */
static const SelResultScreen s_sel_result_screens[SEL_RESULT_NUM] = {
    {sel_result_time_init, sel_result_time_update, sel_result_time_exit, "time"},
    {sel_result_gp_rank_init, sel_result_gp_rank_update, sel_result_gp_rank_exit, "gp_rank"},
    {sel_result_gp_total_init, sel_result_gp_total_update, sel_result_gp_total_exit, "gp_total"},
    {sel_result_vs_rank_init, sel_result_vs_rank_update, sel_result_vs_rank_exit, "vs_rank"},
    {sel_result_vs_total_init, sel_result_vs_total_update, sel_result_vs_total_exit, "vs_total"},
    {sel_result_tm_rank_init, sel_result_tm_rank_update, sel_result_tm_rank_exit, "tm_rank"},
    {sel_result_tm_input_init, sel_result_tm_input_update, sel_result_tm_input_exit, "tm_input"},
    {sel_result_practice_init, sel_result_practice_update, sel_result_practice_exit, "practice"},
    {sel_result_to_menu_init, sel_result_to_menu_update, sel_result_to_menu_exit, "to_menu"},
    {sel_result_mission_init, sel_result_mission_update, sel_result_mission_exit, "mission"},
    {sel_result_none_init, sel_result_none_update, sel_result_none_exit, "none"},
};

/* .bss 0x8E3D0: per player, 1 once the player has decided on the machine set-up screen
 * (sel_player_is_decided keeps it). */
static s32 s_sel_player_decided[PAD_MAX_CONTROLLERS];

/* .bss 0x8E3E4: the custom machine views (SelCustomView, main_rel 0x13F848 allocates them). */
static SelCustomView* s_sel_custom_views[SEL_VIEW_NUM];
/* .bss 0x8E404: the machine display models (main_rel 0x13F974 allocates them, 0x440 bytes each). */
static struct SelMachineModel* s_sel_machine_models[SEL_VIEW_NUM];

/* .bss 0x8E3E0: how far the corner marks of the selected course are still open (40: open .. 0: closed;
 * sel_disp_course_info). */
static f32 s_sel_course_mark_open;
/* .data 0x41DE8: the size of the glow over the selected course (1 .. 0.05; sel_disp_course_info). */
static f32 s_sel_course_glow_size = 1.0f;

/* clang-format off */
/* .data 0x414D8: the texts of the selection screens per language (sel_get_label; the European languages
 * have none). */
static const char* const s_sel_labels[SEL_LABEL_NUM][SEL_LANG_NUM] = {
    /* コントローラ%dがぬけています / コントローラポート%dにさしてください */
    {"Controller %d is disconnected\n", "", "", "", "",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89%d\x82\xAA\x82\xCA\x82\xAF\x82\xC4\x82\xA2\x82\xDC\x82\xB7\n\x83R\x83\x93"
     "\x83g\x83\x8D\x81[\x83\x89\x83|\x81[\x83g%d\x82\xC9\x82\xB3\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2"},
    /* マシンをセッティングしてください。 */
    {"Please set up your machine. ", "", "", "", "",
     "\x83}\x83V\x83\x93\x82\xF0\x83Z\x83" "b\x83" "e\x83" "B\x83\x93\x83O\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
     "\x82\xA2\x81" "B"},
    /* コントロールスティックの左右で、マシンをセッティングしてください。 */
    {"Press the Control Stick Left or Right to select Machine Settings.", "", "", "", "",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83" "e\x83" "B\x83" "b\x83N\x82\xCC\x8D\xB6\x89" "E\x82\xC5\x81"
     "A\x83}\x83V\x83\x93\x82\xF0\x83Z\x83" "b\x83" "e\x83" "B\x83\x93\x83O\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
     "\x82\xA2\x81" "B"},
    {" Enter", "", "", "", "", " \x8C\x88\x92\xE8" /* 決定 */},
    {" Cancel", "", "", "", "", " \x83L\x83\x83\x83\x93\x83Z\x83\x8B" /* キャンセル */},
    {" Change Color", "", "", "", "", " \x90" "F\x91\xD6\x82\xA6" /* 色替え */},
    {" Return ", "", "", "", "", " \x96\xDF\x82\xE9" /* 戻る */},
    {" Delete ", "", "", "", "", " \x8F\xC1\x82\xB7" /* 消す */},
    {" Load Ghost", "", "", "", "", " \x83S\x81[\x83X\x83g\x83\x8D\x81[\x83h" /* ゴーストロード */},
    {" Select Ghost", "", "", "", "", " \x83S\x81[\x83X\x83g\x91I\x91\xF0" /* ゴースト選択 */},
    {" Pen size", "", "", "", "", " \x83y\x83\x93\x83T\x83" "C\x83Y" /* ペンサイズ */},
    {" Rotate", "", "", "", "", " \x89\xF1\x93]" /* 回転 */},
    {" Invert", "", "", "", "", " \x94\xBD\x93]" /* 反転 */},
    {" Help", "", "", "", "", " \x83w\x83\x8B\x83v" /* ヘルプ */},
    {" Save", "", "", "", "", " \x83Z\x81[\x83u" /* セーブ */},
    {" Load Garage", "", "", "", "", " \x83K\x83\x8C\x81[\x83W\x83\x8D\x81[\x83h" /* ガレージロード */},
    {" Select slot", "", "", "", "", " \x83X\x83\x8D\x83" "b\x83g\x91I\x91\xF0" /* スロット選択 */},
    {" Peel off ", "", "", "", "", " \x82\xCD\x82\xAA\x82\xB7" /* はがす */},
    {" Difficulty\x81" "F" /* ： */, "", "", "", "", " \x93\xEF\x88\xD5\x93x\x81" "F" /* 難易度： */},
    {"The Next Course is %s.", "", "", "", "",
     "\x8E\x9F\x82\xCC\x83R\x81[\x83X\x82\xCD%s\x82\xC5\x82\xB7\x81" "B" /* 次のコースは%sです。 */},
};
/* clang-format on */

/* clang-format off */
/* .data 0x42CC8: Shift-JIS symbols sel_name_filter ignores (only the first SEL_NAME_SYMBOL_CHECKED are
 * tested): 、 。 ´ ｀ ・ ， ． ： ； ？ ！ ＋ － ／ ＝ ＜ ＞ ＾ ＿ ～ ｜ 「 」 （ ） ｛ ｝ ［ ］ ￥ ＄ ％ ＃ ＆ ＊ ＠ ∫ ∬ */
static const u8 s_sel_name_symbols[SEL_NAME_SYMBOL_NUM][2] = {
    {0x81, 0x41}, {0x81, 0x42}, {0x81, 0x4C}, {0x81, 0x4D}, {0x81, 0x45}, {0x81, 0x43}, {0x81, 0x44}, {0x81, 0x46},
    {0x81, 0x47}, {0x81, 0x48}, {0x81, 0x49}, {0x81, 0x7B}, {0x81, 0x7C}, {0x81, 0x5E}, {0x81, 0x81}, {0x81, 0x83},
    {0x81, 0x84}, {0x81, 0x4F}, {0x81, 0x51}, {0x81, 0x60}, {0x81, 0x62}, {0x81, 0x75}, {0x81, 0x76}, {0x81, 0x69},
    {0x81, 0x6A}, {0x81, 0x6F}, {0x81, 0x70}, {0x81, 0x6D}, {0x81, 0x6E}, {0x81, 0x8F}, {0x81, 0x90}, {0x81, 0x93},
    {0x81, 0x94}, {0x81, 0x95}, {0x81, 0x96}, {0x81, 0x97}, {0x81, 0xE7}, {0x81, 0xE8}, {0x00, 0x00}, {0x00, 0x00},
};
/* clang-format on */

/* clang-format off */
/* .rodata 0x9828: the hiragana (sel_name_filter matches hiragana words in both):
 * あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわゐゑをんうがぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽぁぃぅぇぉっゃゅょゎ */
static const char s_sel_hiragana[] =
    "\x82\xA0\x82\xA2\x82\xA4\x82\xA6\x82\xA8\x82\xA9\x82\xAB\x82\xAD\x82\xAF\x82\xB1\x82\xB3\x82\xB5\x82"
    "\xB7\x82\xB9\x82\xBB\x82\xBD\x82\xBF\x82\xC2\x82\xC4\x82\xC6\x82\xC8\x82\xC9\x82\xCA\x82\xCB\x82\xCC"
    "\x82\xCD\x82\xD0\x82\xD3\x82\xD6\x82\xD9\x82\xDC\x82\xDD\x82\xDE\x82\xDF\x82\xE0\x82\xE2\x82\xE4\x82"
    "\xE6\x82\xE7\x82\xE8\x82\xE9\x82\xEA\x82\xEB\x82\xED\x82\xEE\x82\xEF\x82\xF0\x82\xF1\x82\xA4\x82\xAA"
    "\x82\xAC\x82\xAE\x82\xB0\x82\xB2\x82\xB4\x82\xB6\x82\xB8\x82\xBA\x82\xBC\x82\xBE\x82\xC0\x82\xC3\x82"
    "\xC5\x82\xC7\x82\xCE\x82\xD1\x82\xD4\x82\xD7\x82\xDA\x82\xCF\x82\xD2\x82\xD5\x82\xD8\x82\xDB\x82\x9F"
    "\x82\xA1\x82\xA3\x82\xA5\x82\xA7\x82\xC1\x82\xE1\x82\xE3\x82\xE5\x82\xEC";
/* clang-format on */

/* clang-format off */
/* .rodata 0x98D4: the katakana at the same offsets (sel_name_filter matches hiragana words in both):
 * アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヰヱヲンヴガギグゲゴザジズゼゾダヂヅデドバビブベボパピプペポァィゥェォッャュョヮ */
static const char s_sel_katakana[] =
    "\x83" "A\x83" "C\x83" "E\x83G\x83I\x83J\x83L\x83N\x83P\x83R\x83T\x83V\x83X\x83Z\x83\\\x83^\x83`\x83" ""
    "c\x83" "e\x83g\x83i\x83j\x83k\x83l\x83m\x83n\x83q\x83t\x83w\x83z\x83}\x83~\x83\x80\x83\x81\x83\x82"
    "\x83\x84\x83\x86\x83\x88\x83\x89\x83\x8A\x83\x8B\x83\x8C\x83\x8D\x83\x8F\x83\x90\x83\x91\x83\x92\x83"
    "\x93\x83\x94\x83K\x83M\x83O\x83Q\x83S\x83U\x83W\x83Y\x83[\x83]\x83_\x83" "a\x83" "d\x83" "f\x83h\x83"
    "o\x83r\x83u\x83x\x83{\x83p\x83s\x83v\x83y\x83|\x83@\x83" "B\x83" "D\x83" "F\x83H\x83" "b\x83\x83\x83"
    "\x85\x83\x87\x83\x8E";
/* clang-format on */

/* clang-format off */
/* .data 0x43030-0x43617: the forbidden English words (matched in full-width letters). */
static const char* const s_sel_name_words_en[SEL_NAME_WORD_EN_NUM] = {
    "4skin", "69", "anal", "anus", "arse", "arshole", "ass", "baps",
    "bastard", "beaver", "bellend", "bitch", "blojob", "blowjob", "blowme", "bollock",
    "bollox", "boner", "boobs", "bottom", "bum", "butt", "cack", "chinco",
    "chinko", "chinpo", "clit", "cock", "coon", "crack", "crammit", "crap",
    "cum", "cunny", "cunt", "cuntish", "dick", "dildo", "dirtbox", "dumbwop",
    "dyke", "fag", "fanny", "felatio", "felchin", "flanges", "forskin", "frig",
    "fuck", "gash", "gay", "gonads", "hardon", "homo", "hooker", "incest",
    "jerkoff", "jew", "jism", "jiz", "kike", "kkk", "knob", "lesbian",
    "lesbo", "luvplum", "luvpump", "manko", "massdb8", "melons", "minge", "mother",
    "mufdive", "muff", "nigger", "nignog", "nonce", "omanko", "omeko", "oral",
    "pakki", "penis", "pisflap", "pislips", "piss", "ponce", "poof", "prick",
    "pubes", "pussy", "queer", "quim", "rape", "rectum", "retard", "rsole",
    "rswipe", "scrote", "scrotum", "scumbag", "sex", "shag", "shit", "shoveit",
    "slag", "slappa", "slapper", "slut", "sperm", "spic", "spunk", "stiffy",
    "suck", "tadger", "tits", "tinco", "tinko", "tinpo", "titwank", "titz",
    "toejob", "toss", "turd", "twat", "vagina", "wank", "whore", "willy",
    "wog", "xx",
};
/* clang-format on */

/* clang-format off */
/* .data 0x43618-0x43E77: the forbidden Japanese words (Shift-JIS hiragana; matched in katakana too). */
static const char* const s_sel_name_words_jp[SEL_NAME_WORD_JP_NUM] = {
    "\x82\xA0\x82\xA8\x82\xA9\x82\xF1", /* あおかん */
    "\x82\xA0\x82\xAD\x82\xDF", /* あくめ */
    "\x82\xA0\x82\xB7\x82\xD9\x81[\x82\xE9", /* あすほーる */
    "\x82\xA0\x82\xB7\x82\xD9\x82\xA8\x82\xE9", /* あすほおる */
    "\x82\xA0\x82\xBB\x82\xB1", /* あそこ */
    "\x82\xA0\x82\xC8\x82\xE9", /* あなる */
    "\x82\xA0\x82\xCA\x82\xB7", /* あぬす */
    "\x82\xA2\x82\xA9\x82\xAD\x82\xB3\x82\xA2", /* いかくさい */
    "\x82\xA2\x82\xAD\x81[", /* いくー */
    "\x82\xA2\x82\xAD\x82\xA4", /* いくう */
    "\x82\xA2\x82\xB4\x82\xE8", /* いざり */
    "\x82\xA2\x82\xC1\x82\xAD\x81[", /* いっくー */
    "\x82\xA2\x82\xC1\x82\xAD\x82\xA4", /* いっくう */
    "\x82\xA2\x82\xCA\x82\xB2\x82\xEB\x82\xB5", /* いぬごろし */
    "\x82\xA2\x82\xDC\x82\xE7\x82\xBF\x82\xA8", /* いまらちお */
    "\x82\xA2\x82\xF1\x82\xAF\x81[", /* いんけー */
    "\x82\xA2\x82\xF1\x82\xAF\x82\xA2", /* いんけい */
    "\x82\xA2\x82\xF1\x82\xB1\x81[", /* いんこー */
    "\x82\xA2\x82\xF1\x82\xB1\x82\xA4", /* いんこう */
    "\x82\xA2\x82\xF1\x82\xDB", /* いんぽ */
    "\x82\xA2\x82\xF1\x82\xE0\x82\xA4", /* いんもう */
    "\x83\x94\x82\x9F\x82\xAC\x82\xC8", /* ヴぁぎな */
    "\x83\x94\x82\xA0\x82\xAC\x82\xC8", /* ヴあぎな */
    "\x82\xA4\x82\xB7\x82\xCC\x82\xEB", /* うすのろ */
    "\x82\xA4\x82\xF1\x82\xB1", /* うんこ */
    "\x82\xA8\x82\xA9\x82\xB7", /* おかす */
    "\x82\xA8\x82\xBF\x82\xF1\x82\xBF\x82\xF1", /* おちんちん */
    "\x82\xA8\x82\xC8\x82\xC9", /* おなに */
    "\x82\xA8\x82\xC8\x82\xE9", /* おなる */
    "\x82\xA8\x82\xC8\x82\xD8\x82\xC1\x82\xC6", /* おなぺっと */
    "\x82\xA8\x82\xC8\x82\xD8\x82\xC2\x82\xC6", /* おなぺつと */
    "\x82\xA8\x82\xDC\x82\xED\x82\xE8", /* おまわり */
    "\x82\xA8\x82\xDC\x82\xF1\x82\xB1", /* おまんこ */
    "\x82\xA8\x82\xDF\x82\xB1", /* おめこ */
    "\x82\xA8\x82\xF1\x82\xDA\x82\xA4", /* おんぼう */
    "\x82\xA9\x82\xBD\x82\xDF", /* かため */
    "\x82\xA9\x82\xBD\x82\xED", /* かたわ */
    "\x82\xAA\x82\xBF\x82\xE1\x82\xDF", /* がちゃめ */
    "\x82\xAA\x82\xDC\x82\xF1\x82\xB6\x82\xE9", /* がまんじる */
    "\x82\xAA\x82\xF1\x82\xB5\x82\xE1", /* がんしゃ */
    "\x82\xAB\x82\xF1\x82\xBD\x82\xDC", /* きんたま */
    "\x82\xAB\x82\xBF\x82\xAA\x82\xA2", /* きちがい */
    "\x82\xAD\x82\xBF\x82\xC5\x82\xB5\x82\xE6", /* くちでしよ */
    "\x82\xAD\x82\xBF\x82\xC5\x82\xB5\x82\xEB", /* くちでしろ */
    "\x82\xAD\x82\xBF\x82\xC5\x82\xB7\x82\xE9", /* くちでする */
    "\x82\xAD\x82\xE8\x82\xC6\x82\xE8\x82\xB7", /* くりとりす */
    "\x82\xAD\x82\xEB\x82\xF1\x82\xDA", /* くろんぼ */
    "\x82\xAD\x82\xF1\x82\xC9", /* くんに */
    "\x82\xAF\x82\xC2\x82\xCC\x82\xA0\x82\xC8", /* けつのあな */
    "\x82\xAF\x82\xC6\x82\xA4", /* けとう */
    "\x82\xB1\x81[\x82\xDC\x82\xF1", /* こーまん */
    "\x82\xB1\x82\xA4\x82\xE0\x82\xF1", /* こうもん */
    "\x82\xB1\x82\xA8\x82\xDC\x82\xF1", /* こおまん */
    "\x82\xB1\x82\xA9\x82\xA2\x82\xF1", /* こかいん */
    "\x82\xB1\x82\xB6\x82\xAB", /* こじき */
    "\x82\xB1\x82\xEB\x82\xB7", /* ころす */
    "\x82\xB1\x82\xF1\x82\xC7\x81[\x82\xDE", /* こんどーむ */
    "\x82\xB1\x82\xF1\x82\xC7\x82\xA4\x82\xDE", /* こんどうむ */
    "\x82\xB1\x82\xF1\x82\xC7\x82\xA8\x82\xDE", /* こんどおむ */
    "\x82\xB2\x82\xA4\x82\xA9\x82\xF1", /* ごうかん */
    "\x82\xB4\x81[\x82\xDF\x82\xF1", /* ざーめん */
    "\x82\xB4\x82\xA0\x82\xDF\x82\xF1", /* ざあめん */
    "\x82\xB3\x82\xF1\x82\xB7\x82\xAF", /* さんすけ */
    "\x82\xB5\x82\xB1\x82\xB5\x82\xB1", /* しこしこ */
    "\x82\xB5\x82\xB1\x82\xE9", /* しこる */
    "\x82\xB5\x82\xE1\x82\xAD\x82\xCD\x82\xBF", /* しゃくはち */
    "\x82\xB6\x82\xE1\x82\xC1\x82\xD5", /* じゃっぷ */
    "\x82\xB5\x82\xC8\x82\xBF\x82\xAD", /* しなちく */
    "\x82\xB5\x82\xE1\x82\xB9\x82\xA2", /* しゃせい */
    "\x82\xB7\x82\xA9\x82\xC6\x82\xEB", /* すかとろ */
    "\x82\xB7\x82\xD8\x82\xE9\x82\xDC", /* すぺるま */
    "\x82\xB8\x82\xE8\x82\xB9\x82\xF1", /* ずりせん */
    "\x82\xB9\x82\xC1\x82\xAD\x82\xB7", /* せっくす */
    "\x82\xB9\x82\xC2\x82\xAD\x82\xB7", /* せつくす */
    "\x82\xB9\x82\xDE\x82\xB5", /* せむし */
    "\x82\xB9\x82\xF1\x82\xB8\x82\xE8", /* せんずり */
    "\x82\xB9\x82\xF1\x82\xB7\x82\xA2\x82\xD3", /* せんすいふ */
    "\x82\xBD\x82\xBF\x82\xF1\x82\xDA\x82\xA4", /* たちんぼう */
    "\x82\xBD\x82\xDC\x82\xAB\x82\xF1", /* たまきん */
    "\x82\xBF\x82\xAD\x82\xD1", /* ちくび */
    "\x82\xBF\x82\xE5\x82\xF1", /* ちょん */
    "\x82\xBF\x82\xF1\x82\xA9\x82\xB7", /* ちんかす */
    "\x82\xBF\x82\xF1\x82\xB0", /* ちんげ */
    "\x82\xBF\x82\xF1\x82\xB1", /* ちんこ */
    "\x82\xBF\x82\xF1\x82\xBF\x82\xF1", /* ちんちん */
    "\x82\xBF\x82\xF1\x82\xCE", /* ちんば */
    "\x82\xBF\x82\xF1\x82\xDB", /* ちんぽ */
    "\x82\xC2\x82\xF1\x82\xDA", /* つんぼ */
    "\x82\xC4\x82\xB1\x82\xAB", /* てこき */
    "\x82\xC5\x82\xA9\x82\xDC\x82\xE7", /* でかまら */
    "\x82\xC4\x82\xF1\x82\xA9\x82\xF1", /* てんかん */
    "\x82\xC4\x82\xF1\x82\xDA\x82\xA4", /* てんぼう */
    "\x82\xC7\x82\xB6\x82\xF1", /* どじん */
    "\x82\xC7\x82\xE0\x82\xE8", /* どもり */
    "\x82\xC6\x82\xE9\x82\xB1\x82\xD3\x82\xEB", /* とるこふろ */
    "\x82\xC6\x82\xE9\x82\xB1\x82\xD4\x82\xEB", /* とるこぶろ */
    "\x82\xC9\x82\xAA\x81[", /* にがー */
    "\x82\xC9\x82\xAE\x82\xEB", /* にぐろ */
    "\x82\xCE\x82\xA2\x82\xBD", /* ばいた */
    "\x82\xCE\x82\xA2\x82\xD4", /* ばいぶ */
    "\x82\xCF\x82\xA2\x82\xCF\x82\xF1", /* ぱいぱん */
    "\x82\xCE\x82\xA9\x82\xBF\x82\xE5\x82\xF1", /* ばかちょん */
    "\x82\xCD\x82\xAD\x82\xBF", /* はくち */
    "\x82\xCE\x82\xBD\x81[\x82\xAF\x82\xF1", /* ばたーけん */
    "\x82\xCE\x82\xBD\x82\xA0\x82\xAF\x82\xF1", /* ばたあけん */
    "\x82\xCD\x82\xE8\x82\xC2\x82\xAF", /* はりつけ */
    "\x82\xD1\x81[\x82\xBF\x82\xAD", /* びーちく */
    "\x82\xD1\x82\xA2\x82\xBF\x82\xAD", /* びいちく */
    "\x82\xD1\x82\xC1\x82\xB1", /* びっこ */
    "\x82\xD0\x82\xC9\x82\xF1", /* ひにん */
    "\x82\xD0\x82\xE1\x82\xAD\x82\xB5\x82\xE5\x82\xA4", /* ひゃくしょう */
    "\x82\xD3\x82\x9F\x82\xC1\x82\xAD", /* ふぁっく */
    "\x82\xD3\x82\x9F\x82\xC2\x82\xAD", /* ふぁつく */
    "\x82\xD3\x82\xA0\x82\xC1\x82\xAD", /* ふあっく */
    "\x82\xD3\x82\xA0\x82\xC2\x82\xAD", /* ふあつく */
    "\x82\xD3\x82\xA6\x82\xE7", /* ふえら */
    "\x82\xD3\x82\xA5\x82\xE7", /* ふぇら */
    "\x82\xD3\x82\xE9\x82\xBF\x82\xF1", /* ふるちん */
    "\x82\xD4\x82\xC1\x82\xB1\x82\xEB\x82\xB7", /* ぶっころす */
    "\x82\xD4\x82\xC2\x82\xB1\x82\xEB\x82\xB7", /* ぶつころす */
    "\x82\xD5\x82\xC1\x82\xB5\x81[", /* ぷっしー */
    "\x82\xD5\x82\xC1\x82\xB5\x82\xA2", /* ぷっしい */
    "\x82\xD5\x82\xC2\x82\xB5\x81[", /* ぷつしー */
    "\x82\xD5\x82\xC2\x82\xB5\x82\xA2", /* ぷつしい */
    "\x82\xD4\x82\xE7\x82\xAD", /* ぶらく */
    "\x82\xD9\x81[\x82\xAF\x81[", /* ほーけー */
    "\x82\xD9\x81[\x82\xAF\x82\xA2", /* ほーけい */
    "\x82\xD9\x82\xA4\x82\xAF\x81[", /* ほうけー */
    "\x82\xD9\x82\xA4\x82\xAF\x82\xA2", /* ほうけい */
    "\x82\xDB\x82\xB1\x82\xBF\x82\xF1", /* ぽこちん */
    "\x82\xDB\x82\xE8\x82\xB1\x82\xA4", /* ぽりこう */
    "\x82\xDC\x82\xBD\x82\xF1\x82\xAB", /* またんき */
    "\x82\xDC\x82\xE2\x82\xAD", /* まやく */
    "\x82\xDC\x82\xF1\x82\xB1", /* まんこ */
    "\x82\xDC\x82\xF1\x82\xB6\x82\xE9", /* まんじる */
    "\x82\xDD\x82\xC2\x82\xAD\x82\xBF", /* みつくち */
    "\x82\xDF\x82\xC1\x82\xA9\x82\xBF", /* めっかち */
    "\x82\xDF\x82\xAD\x82\xE7", /* めくら */
    "\x82\xE0\x82\xE8\x82\xDC\x82\xF1", /* もりまん */
    "\x82\xE7\x82\xD4\x82\xB6\x82\xE3\x81[\x82\xB7", /* らぶじゅーす */
    "\x82\xE9\x82\xF1\x82\xD8\x82\xF1", /* るんぺん */
    "\x82\xEA\x82\xA2\x82\xD5", /* れいぷ */
    "\x82\xEB\x82\xF1\x82\xCF\x82\xE8", /* ろんぱり */
    "\x82\xED\x82\xAC\x82\xC8", /* わぎな */
    "\x82\xED\x82\xEA\x82\xDF", /* われめ */
};
/* clang-format on */

/* ---- functions ---- */

/* Draws a vertical bar ("tatebou") from (x, y) downwards: five long pieces of bmp_9D image 3 (8 x 96 each)
 * and four short joints (8 x 12 from v 96) at the heights of style (SEL_TATEBOU_STYLE_NUM). */
/* @orig main_rel 0x001332FC */
void sels_disp_tatebou(s32 x, s32 y, u8 style) {
    s32 joints[SEL_TATEBOU_STYLE_NUM][4] = {{44, 158, 245, 378}, {16, 158, 228, 378}};
    FontSprite sprite;
    s32 piece_y;
    s32 i;

    if (style >= SEL_TATEBOU_STYLE_NUM) {
        GAME_PANIC_AT("sel_static_disp.c", 1001, "Error!:sels_disp_tatebou \n");
    }
    piece_y = y;
    for (i = 0; i < 5; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9D, 0x03);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, 0x60);
        sprite.x = (f32)x;
        sprite.y = (f32)piece_y;
        sprite.z = 200.0f;
        sprite_put(&sprite);
        piece_y += 0x60;
    }
    for (i = 0; i < 4; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9D, 0x03);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0x60, 8, 0xC);
        sprite.x = (f32)x;
        sprite.y = (f32)(y + joints[style][i]);
        sprite.z = 180.0f;
        sprite_put(&sprite);
    }
}

/* Draws the bracket of a vertical bar ("tatebou_kagi"): four pieces of bmp_9D image 9 stacked from (x, y)
 * (the left column of the image for style 0, the right one, mirrored, for style 1). */
/* @orig main_rel 0x0013354C */
void sels_disp_tatebou_kagi(s32 x, s32 y, u8 style) {
    /* u, v, width, height of the pieces */
    s16 pieces[SEL_TATEBOU_STYLE_NUM][4][4] = {
        {{0, 0, 12, 88}, {0, 88, 12, 88}, {0, 88, 12, 88}, {0, 176, 12, 88}},
        {{12, 0, 12, 88}, {12, 88, 12, 88}, {12, 88, 12, 88}, {12, 176, 12, 88}},
    };
    FontSprite sprite;
    s32 dy = 0;
    s32 i;

    if (style >= SEL_TATEBOU_STYLE_NUM) {
        GAME_PANIC_AT("sel_static_disp.c", 1063, "Error!:sels_disp_tatebou_kagi \n");
    }
    for (i = 0; i < 4; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9D, 0x09);
        sprite_set_sub_image(&sprite, sprite.id, pieces[style][i][0], pieces[style][i][1], pieces[style][i][2],
                             pieces[style][i][3]);
        sprite.x = (f32)x;
        sprite.y = (f32)(y + dy);
        dy += pieces[style][i][3];
        sprite.z = 250.0f;
        if (style == 1) {
            sprite.flags = 7;
        } else {
            sprite.flags = 5;
        }
        sprite_put(&sprite);
    }
}

/* Draws a horizontal bar from (x, y) to the right: the pieces of sels_disp_tatebou turned by -90 degrees
 * (six long ones, four joints). */
/* @orig main_rel 0x00133748 */
void sel_disp_bar_horizontal(s32 x, s32 y) {
    s32 joints[4] = {29, 238, 330, 539};
    FontSprite sprite;
    s32 piece_x;
    s32 i;

    piece_x = x;
    for (i = 0; i < 6; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9D, 0x03);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, 0x60);
        sprite.x = (f32)piece_x;
        sprite.y = (f32)y;
        sprite.z = 200.0f;
        sprite.rot_z = -0x4000;
        sprite.flags = SPRITE_FLAG_FLIP_V;
        sprite_put(&sprite);
        piece_x += 0x60;
    }
    for (i = 0; i < 4; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9D, 0x03);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0x60, 8, 0xC);
        sprite.x = (f32)(x + (joints[i] - 0x55));
        sprite.y = (f32)y;
        sprite.z = 180.0f;
        sprite.rot_z = -0x4000;
        sprite.flags = SPRITE_FLAG_FLIP_V;
        sprite_put(&sprite);
    }
}

/* Draws the row of nine bmp_sel marks (image 0x10) at the bottom of the screen. */
/* @orig main_rel 0x00133968 */
void sel_disp_bottom_marks(void) {
    s16 xs[9] = {15, 125, 178, 288, 342, 452, 508, 595, 616};
    FontSprite sprite;
    u32 i;

    for (i = 0; i < 9; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x10);
        sprite.y = 454.0f;
        sprite.x = (f32)xs[i];
        sprite.z = 141.0f;
        sprite_put(&sprite);
    }
}

/* Draws the brackets on both sides of the screen (the left 20 and the right 18 pixel columns of bmp_9D
 * image 0, centred on x 25 and 615). */
/* @orig main_rel 0x00133A8C */
void sel_disp_side_brackets(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x00);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, 0x14, (s16)bitmap_get_height(BITMAP_ID(0x9D, 0x00)));
    sprite.x = 25.0f;
    sprite.y = 257.0f;
    sprite.z = 180.0f;
    sprite.flags = 10;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x00);
    sprite_set_sub_image(&sprite, sprite.id, 0x32, 0, 0x12, (s16)bitmap_get_height(BITMAP_ID(0x9D, 0x00)));
    sprite.x = 615.0f;
    sprite.y = 257.0f;
    sprite.z = 180.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* sel_disp_side_brackets with the middle part of bmp_9D image 0 (28 pixels from u 20) at the centre. */
/* @orig main_rel 0x00133BD8 */
void sel_disp_side_brackets_center(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x00);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, 0x14, (s16)bitmap_get_height(BITMAP_ID(0x9D, 0x00)));
    sprite.x = 25.0f;
    sprite.y = 257.0f;
    sprite.z = 180.0f;
    sprite.flags = 10;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x00);
    sprite_set_sub_image(&sprite, sprite.id, 0x14, 0, 0x1C, (s16)bitmap_get_height(BITMAP_ID(0x9D, 0x00)));
    sprite.x = 320.0f;
    sprite.y = 257.0f;
    sprite.z = 180.0f;
    sprite.flags = 10;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x00);
    sprite_set_sub_image(&sprite, sprite.id, 0x32, 0, 0x12, (s16)bitmap_get_height(BITMAP_ID(0x9D, 0x00)));
    sprite.x = 615.0f;
    sprite.y = 257.0f;
    sprite.z = 180.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* Draws the selection screen background (sel_disp_bg_ex with the long rows). */
/* @orig main_rel 0x00133DBC */
void sel_disp_bg(s32 with_frame) { sel_disp_bg_ex(with_frame, 0); }

/* Draws the selection screen background with the short rows (sel_disp_bg_ex). */
/* @orig main_rel 0x00133DE0 */
void sel_disp_bg_short(s32 with_frame) { sel_disp_bg_ex(with_frame, 1); }

/* Draws one model of the background with the camera of matrix B: at trans, scaled, its bounding sphere
 * centre at the origin. */
static inline void sel_disp_bg_model(GmaModel* model, const Vec* trans, const Vec* scale, const Vec* center,
                                     f32 alpha) {
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(trans);
    mathutil_mtxA_scale(scale);
    mathutil_mtxA_translate_neg(center);
    gxutil_load_mtxa();
    objput_set_alpha(alpha);
    objput_draw_model(model);
}

/* Draws the selection screen background: the models 0-4 of g_game_extra_gma[1] (two large ones with a
 * scrolling texture, then rows of models moving towards the camera; short_rows: fewer of them) and,
 * with with_frame, four bmp_sel bars and on a wide screen a tinted full-screen layer. */
/* @orig main_rel 0x00133E04 */
void sel_disp_bg_ex(s32 with_frame, s32 short_rows) {
    Vec eye = {0.0f, -0.6f, -10.0f};
    Vec at = {0.0f, -1.2f, 0.0f};
    f32 fovy;
    f32 aspect;
    f32 near_z;
    f32 far_z;
    Vec center;
    Vec scale;
    Vec trans;
    Mtx tex_mtx;
    FontSprite sprite;
    GmaModel* model;
    f32 count;
    s32 i;

    mathutil_mtxA_from_lookat_roll(&eye, &at, 0);
    mathutil_mtxA_to_mtxB();
    avdisp_set_light_mask(0);
    prog_get_perspective(&fovy, &aspect, &near_z, &far_z);
    prog_set_perspective(55.0f, 1.3333334f, 0.1f, 90000.0f);
    objput_set_z_mode(0, GX_ALWAYS, 0);

    /* model 1, its texture scrolling */
    trans.x = 0.0f;
    trans.y = 0.3f;
    trans.z = 80.0f;
    scale.z = 0.2f;
    scale.y = 0.2f;
    scale.x = 0.2f;
    model = g_game_extra_gma[1]->models[1].model;
    center = model->center;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&trans);
    mathutil_mtxA_scale(&scale);
    mathutil_mtxA_translate_neg(&center);
    gxutil_load_mtxa();
    objput_set_alpha(1.0f);
    /* port: g_frame_counter is unsigned here (divwu); "% -3000" is the original's unsigned modulo */
    mathutil_mtxA_from_translate_xyz((f32)((u32)g_frame_counter % (u32)-3000) / -3000.0f,
                                     (f32)((u32)g_frame_counter % 4000u) / 4000.0f, 0.0f);
    mathutil_mtxA_to_mtx(tex_mtx);
    avdisp_set_custom_tex_mtx(0, tex_mtx);
    objput_draw_model(g_game_extra_gma[1]->models[1].model);

    /* model 2 */
    trans.x = 0.0f;
    trans.y = 0.3f;
    trans.z = 80.0f;
    scale.z = 0.18f;
    scale.y = 0.18f;
    scale.x = 0.18f;
    model = g_game_extra_gma[1]->models[2].model;
    center = model->center;
    sel_disp_bg_model(g_game_extra_gma[1]->models[2].model, &trans, &scale, &center, 1.0f);

    eye.y = 0.2f;
    eye.z = -25.0f;
    at.y = -1.2f;
    mathutil_mtxA_from_lookat_roll(&eye, &at, 0);
    mathutil_mtxA_to_mtxB();
    prog_set_perspective(30.0f, prog_get_aspect(), 0.1f, 90000.0f);

    /* a row of model 0 moving towards the camera */
    trans.x = 0.0f;
    trans.y = 0.06f;
    scale.x = 0.16f;
    scale.y = 0.16f;
    scale.z = 0.1f;
    model = g_game_extra_gma[1]->models[0].model;
    center = model->center;
    if (short_rows != 0) {
        count = 6.0f;
    } else {
        count = 20.0f;
    }
    for (i = 0; (f32)i < count; i++) {
        trans.z = (f32)(i - 5) * 4.0f - 4.0f * ((f32)((u32)g_frame_counter % (u32)(s32)53.333332f) / 53.333332f);
        sel_disp_bg_model(g_game_extra_gma[1]->models[0].model, &trans, &scale, &center, 0.25f);
    }

    /* four rows of model 3 (mirrored in x and y) */
    trans.x = 4.2f;
    trans.y = 1.8f;
    scale.x = 0.2f;
    scale.y = 0.2f;
    scale.z = 0.2f;
    model = g_game_extra_gma[1]->models[3].model;
    center = model->center;
    if (short_rows != 0) {
        count = 8.0f;
    } else {
        count = 25.0f;
    }
    for (i = 0; (f32)i < count; i++) {
        trans.z = (f32)(i - 5) * 3.2f - 3.2f * ((f32)((u32)g_frame_counter % (u32)(s32)64.0f) / 64.0f);
        sel_disp_bg_model(g_game_extra_gma[1]->models[3].model, &trans, &scale, &center, 0.25f);
        trans.x = -trans.x;
        sel_disp_bg_model(g_game_extra_gma[1]->models[3].model, &trans, &scale, &center, 0.25f);
        trans.y = -trans.y;
        sel_disp_bg_model(g_game_extra_gma[1]->models[3].model, &trans, &scale, &center, 0.25f);
        trans.x = -trans.x;
        sel_disp_bg_model(g_game_extra_gma[1]->models[3].model, &trans, &scale, &center, 0.25f);
    }

    /* a row of model 4 (not drawn with short_rows) */
    trans.x = 0.0f;
    trans.y = -0.14f;
    scale.x = 0.56f;
    scale.y = 0.4f;
    scale.z = 0.5f;
    model = g_game_extra_gma[1]->models[4].model;
    center = model->center;
    if (short_rows != 0) {
        count = 0.0f;
    } else {
        count = 20.0f;
    }
    for (i = 0; (f32)i < count; i++) {
        trans.z = (f32)((i - 5) * msl_pow(4.0f, 1.5) -
                        (f32)((u32)g_frame_counter % (u32)(s32)160.0f) / 160.0f * msl_pow(4.0f, 1.5));
        sel_disp_bg_model(g_game_extra_gma[1]->models[4].model, &trans, &scale, &center, 0.25f);
    }

    objput_set_z_mode(1, GX_LEQUAL, 1);
    prog_set_perspective(fovy, aspect, near_z, far_z);

    if (with_frame != 0) {
        sprite = g_font_sprite_default;
        sprite.x = 320.0f;
        sprite.id = BITMAP_ID(0x9A, 0x1B);
        sprite.y = 44.0f;
        sprite.z = 400.0f;
        sprite.flags = 0x100007;
        sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
        sprite.alpha = 0.5f;
        sprite_draw(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x1B);
        sprite.x = 320.0f;
        sprite.y = 44.0f;
        sprite.z = 400.0f;
        sprite.flags = 0x180000;
        sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
        sprite.alpha = 0.5f;
        sprite_draw(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x1B);
        sprite.x = 320.0f;
        sprite.y = 388.0f;
        sprite.z = 400.0f;
        sprite.flags = 7;
        sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
        sprite.alpha = 0.5f;
        sprite_draw(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x1B);
        sprite.x = 320.0f;
        sprite.y = 388.0f;
        sprite.z = 400.0f;
        sprite.flags = 0x80000;
        sprite.color = (GXColor){0x16, 0x18, 0x46, 0xFF};
        sprite.alpha = 0.5f;
        sprite_draw(&sprite);
    }

    if (prog_is_wide_screen()) {
        sprite_clear_wide();
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x12);
        sprite.scale_x *= 640.0f / (f32)bitmap_get_width(BITMAP_ID(0, 0x12));
        sprite.scale_y *= 480.0f / (f32)bitmap_get_height(BITMAP_ID(0, 0x12));
        sprite.color.r = 0x22;
        sprite.color.g = 0x22;
        sprite.color.b = 0x62;
        sprite.alpha = 0.4f;
        sprite.z = 9999.0f;
        sprite_draw(&sprite);
        sprite_set_wide_center(0x140);
    }
}

/* Draws bmp_sel image 0x14 centred on (167, 38). */
/* @orig main_rel 0x00134A4C */
void sel_disp_header_plate(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.x = 167.0f;
    sprite.id = BITMAP_ID(0x9A, 0x14);
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = 10;
    sprite_put(&sprite);
}

/* Draws the frame of the selection screens (bmp_sel images 1, 4, 5; on a wide screen the side parts
 * from images 3 and 6, each half of the image on one side). */
/* @orig main_rel 0x00134AD4 */
void sel_disp_frame(void) {
    FontSprite sprite;

    /* In every screen mode: images 4 and 5 at y 0 (x 0 and 320) and image 1 at y 436. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x04);
    sprite.x = 0.0f;
    sprite.y = 0.0f;
    sprite.z = 100.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x05);
    sprite.x = 320.0f;
    sprite.y = 0.0f;
    sprite.z = 120.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x01);
    sprite.x = 0.0f;
    sprite.y = 436.0f;
    sprite.z = 300.0f;
    sprite_put(&sprite);

    /* Wide screen only: the side parts, the left halves of images 6 and 3 at x -107 and their right halves
     * at x 747. */
    if (prog_is_wide_screen()) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x06);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, bitmap_get_width(sprite.id) >> 1, bitmap_get_height(sprite.id));
        sprite.x = -107.0f;
        sprite.y = 0.0f;
        sprite.z = 121.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x06);
        sprite_set_sub_image(&sprite, sprite.id, bitmap_get_width(sprite.id) >> 1, 0, bitmap_get_width(sprite.id) >> 1,
                             bitmap_get_height(sprite.id));
        sprite.x = 747.0f;
        sprite.y = 0.0f;
        sprite.z = 122.0f;
        sprite.flags = 7;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x03);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, bitmap_get_width(sprite.id) >> 1, bitmap_get_height(sprite.id));
        sprite.x = -107.0f;
        sprite.y = 421.0f;
        sprite.z = 302.0f;
        sprite.scale_y *= 0.98f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x03);
        sprite_set_sub_image(&sprite, sprite.id, bitmap_get_width(sprite.id) >> 1, 0, bitmap_get_width(sprite.id) >> 1,
                             bitmap_get_height(sprite.id));
        sprite.x = 747.0f;
        sprite.y = 421.0f;
        sprite.z = 302.0f;
        sprite.scale_y *= 0.98f;
        sprite.flags = 7;
        sprite_put(&sprite);
    }
}

/* The x margin of the machine panel's side parts (smaller on a wide screen). */
static inline s32 sel_disp_panel_margin(void) { return prog_is_wide_screen() ? 0x48 : 0x58; }

/* Draws the machine panel at the bottom of the selection screens (bmp_9B image 0, or bmp_9E image 3 with
 * alt); with_sides: the side parts (bmp_9C images 2, 3 and, while t < 0.5, 0 and 1); on a wide screen
 * the side columns (bmp_9B image 1) and, with with_edges, the edge parts (bmp_9B image 2). */
/* @orig main_rel 0x00134EE4 */
void sel_disp_machine_panel(s32 with_sides, s32 alt, s32 with_edges, f32 t) {
    s32 ys[6] = {0, 24, 24, 24, 24, 40};
    s32 hs[6] = {24, 16, 16, 16, 16, 32};
    FontSprite sprite;
    s32 y;
    s32 i;

    sprite = g_font_sprite_default;
    sprite.id = (alt != 0) ? BITMAP_ID(0x9E, 0x03) : BITMAP_ID(0x9B, 0x00);
    sprite.x = 0.0f;
    sprite.y = 298.0f;
    sprite.z = 94.0f;
    sprite_put(&sprite);

    /* with_sides: side parts 2 and 3 at x margin and 640 - margin (sel_disp_panel_margin), symmetric
     * about x 320. */
    if (with_sides != 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9C, 0x02);
        sprite.y = 366.0f;
        sprite.x = (f32)sel_disp_panel_margin();
        sprite.z = 65.0f;
        sprite.flags = 10;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9C, 0x03);
        sprite.x = 640.0f - (f32)sel_disp_panel_margin();
        sprite.y = 366.0f;
        sprite.z = 65.0f;
        sprite.flags = 10;
        sprite_put(&sprite);

        /* While t < 0.5: images 0 and 1 at 57 to the left and 58 to the right of each side part's x. */
        if (t < 0.5f) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9C, 0x00);
            sprite.y = 366.0f;
            sprite.x = (f32)(sel_disp_panel_margin() - 0x39);
            sprite.z = 75.0f;
            sprite.flags = 9;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9C, 0x01);
            sprite.y = 366.0f;
            sprite.x = (f32)(sel_disp_panel_margin() + 0x3A);
            sprite.z = 76.0f;
            sprite.flags = 11;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9C, 0x00);
            sprite.flags = 9;
            sprite.y = 366.0f;
            sprite.z = 75.0f;
            sprite.x = 27.0f + (640.0f - (f32)sel_disp_panel_margin() - 84.0f);
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9C, 0x01);
            sprite.flags = 11;
            sprite.y = 366.0f;
            sprite.z = 76.0f;
            sprite.x = 142.0f + (640.0f - (f32)sel_disp_panel_margin() - 84.0f);
            sprite_put(&sprite);
        }
    }

    if (prog_is_wide_screen()) {
        /* with_edges: image 2's left half at x -107, its right half at x 747 and its first 10 columns at
         * x 0 and at x 640. */
        if (with_edges != 0) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9B, 0x02);
            sprite_set_sub_image(&sprite, sprite.id, 0, 0, bitmap_get_width(sprite.id) >> 1,
                                 bitmap_get_height(sprite.id));
            sprite.x = -107.0f;
            sprite.y = 309.0f;
            sprite.z = 78.0f;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9B, 0x02);
            sprite_set_sub_image(&sprite, sprite.id, 0, 0, 10, bitmap_get_height(sprite.id));
            sprite.x = 0.0f;
            sprite.y = 309.0f;
            sprite.z = 78.0f;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9B, 0x02);
            sprite_set_sub_image(&sprite, sprite.id, bitmap_get_width(sprite.id) >> 1, 0,
                                 bitmap_get_width(sprite.id) >> 1, bitmap_get_height(sprite.id));
            sprite.x = 747.0f;
            sprite.y = 309.0f;
            sprite.z = 78.0f;
            sprite.flags = 7;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9B, 0x02);
            sprite_set_sub_image(&sprite, sprite.id, 0, 0, 10, bitmap_get_height(sprite.id));
            sprite.x = 640.0f;
            sprite.y = 309.0f;
            sprite.z = 78.0f;
            sprite.flags = 7;
            sprite_put(&sprite);
        }

        /* With or without with_edges: six strips of image 1 (rows ys, heights hs), each one's left half at
         * x -107 and right half at x 747, their y adding up the heights from 338. */
        y = 338;
        for (i = 0; i < 6; i++) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9B, 0x01);
            sprite_set_sub_image(&sprite, sprite.id, 0, ys[i], bitmap_get_width(BITMAP_ID(0x9B, 0x01)) >> 1, hs[i]);
            sprite.x = -107.0f;
            sprite.z = 220.0f;
            sprite.y = (f32)y;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x9B, 0x01);
            sprite_set_sub_image(&sprite, sprite.id, bitmap_get_width(sprite.id) >> 1, ys[i],
                                 bitmap_get_width(BITMAP_ID(0x9B, 0x01)) >> 1, hs[i]);
            sprite.x = 747.0f;
            sprite.z = 220.0f;
            sprite.y = (f32)y;
            sprite.flags = 7;
            sprite_put(&sprite);
            y += hs[i];
        }
        /* Then the wide-screen squeeze around x 320 for the sprites drawn after this (sprite_set_wide_center). */
        sprite_set_wide_center(0x140);
    }
}

/* sel_disp_machine_icon_ex at depth 6. */
/* @orig main_rel 0x00135894 */
void sel_disp_machine_icon(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 player, s32 hide, f32 scale_x,
                           f32 scale_y) {
    sel_disp_machine_icon_ex(x, y, flags, machine, language, player, hide, scale_x, scale_y, 6.0f);
}

/* The machine icons (bitmap categories 0x2E-0x56, image 0) per machine id. */
static const u32 s_sel_machine_icons[SEL_MACHINE_NUM] = {
    BITMAP_ID(0x4A, 0), BITMAP_ID(0x54, 0), BITMAP_ID(0x38, 0), BITMAP_ID(0x3E, 0), BITMAP_ID(0x37, 0),
    BITMAP_ID(0x55, 0), BITMAP_ID(0x30, 0), BITMAP_ID(0x35, 0), BITMAP_ID(0x3A, 0), BITMAP_ID(0x40, 0),
    BITMAP_ID(0x44, 0), BITMAP_ID(0x50, 0), BITMAP_ID(0x33, 0), BITMAP_ID(0x2E, 0), BITMAP_ID(0x31, 0),
    BITMAP_ID(0x4F, 0), BITMAP_ID(0x39, 0), BITMAP_ID(0x3D, 0), BITMAP_ID(0x4C, 0), BITMAP_ID(0x3F, 0),
    BITMAP_ID(0x48, 0), BITMAP_ID(0x52, 0), BITMAP_ID(0x45, 0), BITMAP_ID(0x53, 0), BITMAP_ID(0x3C, 0),
    BITMAP_ID(0x56, 0), BITMAP_ID(0x43, 0), BITMAP_ID(0x42, 0), BITMAP_ID(0x32, 0), BITMAP_ID(0x2F, 0),
    BITMAP_ID(0x34, 0), BITMAP_ID(0x36, 0), BITMAP_ID(0x4D, 0), BITMAP_ID(0x46, 0), BITMAP_ID(0x41, 0),
    BITMAP_ID(0x51, 0), BITMAP_ID(0x4E, 0), BITMAP_ID(0x47, 0), BITMAP_ID(0x3B, 0), BITMAP_ID(0x4B, 0),
    BITMAP_ID(0x49, 0),
};

/* Sets the text alignment (font_print_set_align) that matches a sprite alignment (FontSprite.flags 5..15: x anchor
 * in bits 0-1, y anchor in bits 2-3); other values leave it. */
static inline void sel_set_text_align_of_sprite(u32 flags) {
    switch (flags) {
        case 5:
            font_print_set_align(0);
            break;
        case 9:
            font_print_set_align(8);
            break;
        case 13:
            font_print_set_align(0x10);
            break;
        case 6:
            font_print_set_align(1);
            break;
        case 10:
            font_print_set_align(9);
            break;
        case 14:
            font_print_set_align(0x11);
            break;
        case 7:
            font_print_set_align(2);
            break;
        case 11:
            font_print_set_align(0xA);
            break;
        case 15:
            font_print_set_align(0x12);
            break;
    }
}

/* Draws the icon of a machine at (x, y) (flags: the FontSprite flags, i.e. its alignment); for a machine
 * id outside 0..40 the name of the part combination (body, cockpit, booster) as text instead.
 * language is not used. */
/* @orig main_rel 0x001358BC */
void sel_disp_parts_icon(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 body, s16 cockpit, s16 booster,
                         f32 scale_x, f32 scale_y, f32 z) {
    char name[0x20];
    FontSprite sprite;
    s32 index;

    (void)language;
    /* port: the original copies its own table of the icons (.rodata 0x88BC, the same values as
     * s_sel_machine_icons) to the stack */
    if (machine >= SEL_MACHINE_NUM || machine < 0) {
        font_print_reset();
        sel_set_text_align_of_sprite(flags);
        font_print_set_font(0x23);
        font_print_set_pos((f32)x, (f32)y);
        font_print_set_z(z);
        font_print_set_scale(scale_x, scale_y);
        font_print_set_uppercase();
        font_printf_fit_width("%s\n", 168.0f * scale_x, sel_get_parts_machine_name(body, cockpit, booster, name, 0));
    } else {
        sprite = g_font_sprite_default;
        if (machine < 0) {
            index = 0;
        } else if ((u32)machine > SEL_MACHINE_NUM - 1) {
            index = SEL_MACHINE_NUM - 1;
        } else {
            index = machine;
        }
        sprite.id = s_sel_machine_icons[index];
        sprite.z = z;
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.scale_x *= scale_x;
        sprite.scale_y *= scale_y;
        sprite.flags = flags;
        sprite_put(&sprite);
    }
}

/* Writes the name of a machine at (x, y) in English (flags: the alignment as FontSprite flags); for a
 * machine id outside 0..40 the name of the part combination (body, cockpit, booster). language is not
 * used. */
/* @orig main_rel 0x00135B80 */
void sel_disp_parts_name(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 body, s16 cockpit, s16 booster,
                         f32 scale_x, f32 scale_y, f32 z) {
    char name[0x20];
    char machine_name[0x40];

    (void)language;
    font_print_reset();
    sel_set_text_align_of_sprite(flags);
    font_print_set_font(0x1C);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_z(z);
    font_print_set_scale(scale_x, scale_y);
    font_print_set_uppercase();
    if (machine >= SEL_MACHINE_NUM || machine < 0) {
        font_printf_fit_width("%s\n", 168.0f * scale_x, sel_get_parts_machine_name(body, cockpit, booster, name, 0));
    } else {
        font_printf_fit_width("%s\n", 168.0f * scale_x, car_get_display_name(machine, 0, machine_name));
    }
}

/* Draws the icon of a machine at (x, y) (flags: the FontSprite flags, i.e. its alignment). A custom
 * machine (id >= SEL_MACHINE_NUM; the player's own record when the custom machine table is the
 * game's) shows the icon of its base machine, or with CUSTOM_MACHINE_FLAG_PARTS the name of its part
 * combination as text. Nothing is drawn for machine < 0 or with hide. */
/* Called by memcard_browser_ghost_details, memcard_browser_draw, sel_disp_machine_icon, sel_disp_player_panel,
 * sel_disp_player_panel_multi and sel_disp_ax_record. */
/* @orig main_rel 0x00135D7C */
void sel_disp_machine_icon_ex(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 player, s32 hide, f32 scale_x,
                              f32 scale_y, f32 z) {
    char name[0x1C];
    FontSprite sprite;
    CustomMachine* machines;
    CustomMachine* custom;
    s16 base;
    s32 index;

    if (machine < 0 || hide != 0) {
        return;
    }
    /* A custom machine: the slot is player in the game's own custom list, else machine - SEL_MACHINE_NUM. */
    if (machine >= SEL_MACHINE_NUM) {
        machines = sel_get_custom_machines();
        if (machines == game_get_custom_machines()) {
            custom = &machines[player];
        } else {
            custom = &machines[machine - SEL_MACHINE_NUM];
        }
        if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            base = custom->base_machine;
            sprite = g_font_sprite_default;
            /* The base machine's icon; a base below 0 uses icon 0, one above SEL_MACHINE_NUM - 1 the last icon. */
            if (base < 0) {
                index = 0;
            } else if ((u32)base > SEL_MACHINE_NUM - 1) {
                index = SEL_MACHINE_NUM - 1;
            } else {
                index = base;
            }
            sprite.id = s_sel_machine_icons[index];
            sprite.x = (f32)x;
            sprite.y = (f32)y;
            sprite.z = z;
            sprite.scale_x *= scale_x;
            sprite.scale_y *= scale_y;
            sprite.flags = flags;
            sprite_put(&sprite);
        } else {
            font_print_reset();
            /* The text alignment follows the sprite flags 5-7, 9-11 and 13-15; with other flags no alignment
             * is set after font_print_reset. */
            switch (flags) {
                case 5:
                    font_print_set_align(0);
                    break;
                case 9:
                    font_print_set_align(8);
                    break;
                case 13:
                    font_print_set_align(0x10);
                    break;
                case 6:
                    font_print_set_align(1);
                    break;
                case 10:
                    font_print_set_align(9);
                    break;
                case 14:
                    font_print_set_align(0x11);
                    break;
                case 7:
                    font_print_set_align(2);
                    break;
                case 11:
                    font_print_set_align(0xA);
                    break;
                case 15:
                    font_print_set_align(0x12);
                    break;
            }
            font_print_set_font(0x23);
            font_print_set_pos((f32)x, (f32)y);
            font_print_set_z(z);
            font_print_set_scale(scale_x, scale_y);
            font_print_set_uppercase();
            /* The parts' name in font 0x23, upper case, fitted to a width of 168 * scale_x. */
            font_printf_fit_width("%s\n", 168.0f * scale_x,
                                  sel_get_parts_machine_name(custom->parts[0].part_id, custom->parts[1].part_id,
                                                             custom->parts[2].part_id, name, language));
        }
    } else {
        /* A standard machine's icon, its id clamped to 0 .. SEL_MACHINE_NUM - 1. */
        sprite = g_font_sprite_default;
        if (machine < 0) {
            index = 0;
        } else if ((u32)machine > SEL_MACHINE_NUM - 1) {
            index = SEL_MACHINE_NUM - 1;
        } else {
            index = machine;
        }
        sprite.id = s_sel_machine_icons[index];
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.z = z;
        sprite.scale_x *= scale_x;
        sprite.scale_y *= scale_y;
        sprite.flags = flags;
        sprite_put(&sprite);
    }
}

/* Writes the name of a machine at (x, y) in language (nothing for language 0 or machine < 0): "?????"
 * with unknown, the name of the base machine of a custom machine, or the name of its part combination
 * (CUSTOM_MACHINE_FLAG_PARTS). */
/* @orig main_rel 0x00136174 */
void sel_disp_machine_name(s16 x, s16 y, s32 align, s16 machine, s16 language, s16 player, s32 unknown, f32 scale_x,
                           f32 scale_y) {
    char name[0x24];
    CustomMachine* machines;
    CustomMachine* custom;

    if (language == 0 || machine < 0) {
        return;
    }
    font_print_reset();
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_scale(scale_x, scale_y);
    font_print_set_color((GXColor){0xB7, 0xCE, 0xEA, 0xFF});
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_set_z(50.0f);
    font_print_set_align(align);
    if (unknown != 0) {
        font_printf_fit_width("?????\n", 122.0f);
        return;
    }
    if (machine >= SEL_MACHINE_NUM) {
        machines = sel_get_custom_machines();
        if (machines == game_get_custom_machines()) {
            custom = &machines[player];
        } else {
            custom = &machines[machine - SEL_MACHINE_NUM];
        }
        if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            font_printf_fit_width("%s\n", 122.0f, car_get_display_name(custom->base_machine, language, name));
        } else {
            font_print_set_pos((f32)x, (f32)y);
            font_print_set_uppercase();
            font_printf_fit_width("%s\n", 122.0f,
                                  sel_get_parts_machine_name(custom->parts[0].part_id, custom->parts[1].part_id,
                                                             custom->parts[2].part_id, name, language));
        }
    } else {
        font_printf_fit_width("%s\n", 122.0f, car_get_display_name(machine, language, name));
    }
}

/* clang-format off */
/* g_sel_machine_params (main_rel .data 0x28060, 0x2060 bytes): the parameter records of the 41 machines, five
 * empty records and 8 zero bytes. */
CarParam g_sel_machine_params[SEL_MACHINE_PARAM_NUM] = {
    {
        "Red Gazelle",
        {
            1330.0f, 0.5f, 0.198f, 0.51f, 0.15f, 0.12f, 1.8f, 175.0f, 15.0f, 30.0f, 0.0f, 0.5f, 13.3f, 1.8f, 0.036f,
            0.01f, 1.3f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 0.4f, 0.7f, 0.0f, -1.8f, -0.7f, 0.0f, -1.8f, 0.9f, 0.0f, 1.8f, -0.9f, 0.0f, 1.8f, 0.9f, -0.1f, -2.0f,
            -0.9f, -0.1f, -2.0f, 1.1f, -0.1f, 2.0f, -1.1f, -0.1f, 2.0f,
        },
    },
    {
        "White Cat",
        {
            1150.0f, 0.45f, 0.14f, 4.5f, 0.32f, 0.008f, 1.75f, 130.0f, 20.0f, 30.0f, 0.0f, 0.8f, 12.8f, 1.7f, 0.01f,
            0.01f, 1.0f,
        },
        {0x03, 0x03, 0x00, 0x00},
        {
            0.9f, 1.0f, 0.8f, 0.0f, -1.6f, -0.8f, 0.0f, -1.6f, 0.8f, 0.0f, 1.6f, -0.8f, 0.0f, 1.6f, 1.0f, -0.1f, -1.8f,
            -1.0f, -0.1f, -1.8f, 1.0f, -0.1f, 1.8f, -1.0f, -0.1f, 1.8f,
        },
    },
    {
        "Golden Fox",
        {
            1420.0f, 0.6f, 0.13f, 0.6f, 0.1f, 0.06f, 1.3f, 120.0f, 20.0f, 17.0f, 10.0f, 0.8f, 13.5f, 1.8f, 0.014f,
            0.01f, 1.1f,
        },
        {0x07, 0x02, 0x00, 0x00},
        {
            1.0f, 0.8f, 0.9f, 0.0f, -1.6f, -0.9f, 0.0f, -1.6f, 0.9f, 0.0f, 1.5f, -0.9f, 0.0f, 1.5f, 1.1f, -0.1f, -1.8f,
            -1.1f, -0.1f, -1.8f, 1.1f, -0.1f, 1.7f, -1.1f, -0.1f, 1.7f,
        },
    },
    {
        "Iron Tiger",
        {
            1780.0f, 0.45f, 0.14f, 0.69f, 0.15f, 0.12f, 0.4f, 170.0f, 30.0f, 28.0f, 17.0f, 0.75f, 13.9f, 1.5f, 0.015f,
            0.01f, 0.8f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            0.9f, 1.2f, 1.1f, 0.0f, -1.6f, -1.1f, 0.0f, -1.6f, 1.1f, 0.0f, 1.8f, -1.1f, 0.0f, 1.8f, 1.3f, -0.1f, -1.8f,
            -1.3f, -0.1f, -1.8f, 1.3f, -0.1f, 2.0f, -1.3f, -0.1f, 2.0f,
        },
    },
    {
        "Fire Stingray",
        {
            1960.0f, 0.3f, 0.15f, 0.8f, 0.2f, 0.1f, 0.7f, 155.0f, 25.0f, 35.0f, 15.0f, 0.7f, 14.2f, 1.7f, 0.04f, 0.01f,
            0.8f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            0.7f, 0.9f, 1.0f, 0.0f, -1.7f, -1.0f, 0.0f, -1.7f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.2f, -0.1f, -1.9f,
            -1.2f, -0.1f, -1.9f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Wild Goose",
        {
            1620.0f, 0.43f, 0.1f, 0.65f, 0.1f, 0.14f, 0.9f, 165.0f, 15.0f, 18.0f, 28.0f, 0.7f, 12.7f, 1.1f, 0.03f,
            0.01f, 0.4f,
        },
        {0x02, 0x01, 0x00, 0x00},
        {
            1.5f, 1.0f, 1.0f, 0.0f, -1.9f, -1.0f, 0.0f, -1.9f, 1.0f, 0.0f, 1.8f, -1.0f, 0.0f, 1.8f, 1.2f, -0.1f, -2.1f,
            -1.2f, -0.1f, -2.1f, 1.2f, -0.1f, 2.0f, -1.2f, -0.1f, 2.0f,
        },
    },
    {
        "Blue Falcon",
        {
            1260.0f, 0.45f, 0.1f, 0.47f, 0.2f, 0.12f, 0.4f, 145.0f, 20.0f, 35.0f, 10.0f, 0.7f, 14.0f, 1.5f, 0.02f,
            0.01f, 0.85f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 1.1f, 0.0f, 1.7f, -1.1f, 0.0f, 1.7f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.3f, -0.1f, 1.9f, -1.3f, -0.1f, 1.9f,
        },
    },
    {
        "Deep Claw",
        {
            990.0f, 0.4f, 0.1f, 0.6f, 0.3f, 0.06f, 0.5f, 90.0f, 25.0f, 30.0f, 10.0f, 0.75f, 12.3f, 1.6f, 0.02f, 0.01f,
            0.9f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Great Star",
        {
            1870.0f, 0.61f, 0.12f, 0.6f, 0.16f, 0.07f, 0.9f, 140.0f, 35.0f, 40.0f, 10.0f, 0.5f, 13.6f, 1.55f, 0.03f,
            0.01f, 1.3f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.1f, 0.0f, -1.6f, -1.1f, 0.0f, -1.6f, 1.1f, 0.0f, 1.6f, -1.1f, 0.0f, 1.6f, 1.3f, -0.1f, -1.8f,
            -1.3f, -0.1f, -1.8f, 1.3f, -0.1f, 1.8f, -1.3f, -0.1f, 1.8f,
        },
    },
    {
        "Little Wyvern",
        {
            1390.0f, 0.45f, 0.13f, 0.55f, 0.17f, 0.14f, 0.65f, 160.0f, 35.0f, 20.0f, 12.0f, 0.78f, 14.0f, 1.3f, 0.015f,
            0.01f, 1.0f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.6f, -0.8f, 0.0f, -1.6f, 1.0f, 0.0f, 1.8f, -1.0f, 0.0f, 1.8f, 1.0f, -0.1f, -1.8f,
            -1.0f, -0.1f, -1.8f, 1.2f, -0.1f, 2.0f, -1.2f, -0.1f, 2.0f,
        },
    },
    {
        "Mad Wolf",
        {
            1490.0f, 0.42f, 0.13f, 0.66f, 0.11f, 0.11f, 1.9f, 155.0f, 20.0f, 18.0f, 27.0f, 0.4f, 13.7f, 1.2f, 0.038f,
            0.01f, 0.8f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.0f, 0.0f, -1.5f, -1.0f, 0.0f, -1.5f, 1.0f, 0.0f, 1.6f, -1.0f, 0.0f, 1.6f, 1.2f, -0.1f, -1.7f,
            -1.2f, -0.1f, -1.7f, 1.2f, -0.1f, 1.8f, -1.2f, -0.1f, 1.8f,
        },
    },
    {
        "Super Piranha",
        {
            1010.0f, 0.53f, 0.18f, 0.7f, 0.24f, 0.12f, 1.6f, 146.0f, 20.0f, 30.0f, 23.0f, 0.4f, 13.6f, 1.25f, 0.039f,
            0.01f, 0.9f,
        },
        {0x03, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.7f, 0.0f, -1.3f, -0.7f, 0.0f, -1.3f, 0.8f, 0.0f, 1.3f, -0.8f, 0.0f, 1.3f, 0.9f, -0.1f, -1.5f,
            -0.9f, -0.1f, -1.5f, 1.0f, -0.1f, 1.5f, -1.0f, -0.1f, 1.5f,
        },
    },
    {
        "Death Anchor",
        {
            1620.0f, 0.38f, 0.14f, 0.3f, 0.18f, 0.21f, 1.0f, 180.0f, 35.0f, 36.0f, 8.0f, 0.95f, 14.7f, 1.68f, 0.021f,
            0.01f, 1.2f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.0f, 0.0f, -1.8f, -1.0f, 0.0f, -1.8f, 1.0f, 0.0f, 1.6f, -1.0f, 0.0f, 1.6f, 1.2f, -0.1f, -2.0f,
            -1.2f, -0.1f, -2.0f, 1.2f, -0.1f, 1.8f, -1.2f, -0.1f, 1.8f,
        },
    },
    {
        "Astro Robin",
        {
            1050.0f, 0.65f, 0.21f, 0.7f, 0.07f, 0.087f, 1.3f, 123.0f, 20.0f, 20.0f, 15.0f, 1.0f, 18.0f, 1.5f, 0.035f,
            0.01f, 0.9f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 1.0f, 0.0f, 1.7f, -1.0f, 0.0f, 1.7f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.2f, -0.1f, 1.9f, -1.2f, -0.1f, 1.9f,
        },
    },
    {
        "Big Fang",
        {
            1520.0f, 0.31f, 0.22f, 0.525f, 0.2f, 0.1f, 1.0f, 153.0f, 20.0f, 25.0f, 15.0f, 0.44f, 14.5f, 1.65f, 0.04f,
            0.01f, 0.9f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.4f, -0.8f, 0.0f, -1.4f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.6f,
            -1.0f, -0.1f, -1.6f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Sonic Phantom",
        {
            1010.0f, 0.38f, 0.14f, 0.25f, 0.12f, 0.22f, 0.9f, 140.0f, 30.0f, 30.0f, 5.0f, 0.8f, 13.6f, 1.7f, 0.014f,
            0.01f, 1.0f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.9f, 0.0f, -1.7f, -0.9f, 0.0f, -1.7f, 0.9f, 0.0f, 1.7f, -0.9f, 0.0f, 1.7f, 1.1f, -0.1f, -1.9f,
            -1.1f, -0.1f, -1.9f, 1.1f, -0.1f, 1.9f, -1.1f, -0.1f, 1.9f,
        },
    },
    {
        "Green Panther",
        {
            2060.0f, 0.7f, 0.17f, 0.565f, 0.12f, 0.06f, 1.05f, 160.0f, 30.0f, 20.0f, 15.0f, 0.7f, 13.3f, 1.8f, 0.02f,
            0.01f, 0.5f,
        },
        {0x04, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.4f, -0.8f, 0.0f, -1.4f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.6f,
            -1.0f, -0.1f, -1.6f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Hyper Speeder",
        {
            1460.0f, 0.33f, 0.2f, 0.9f, 0.15f, 0.2f, 0.9f, 155.0f, 60.0f, 16.0f, 25.0f, 0.55f, 17.5f, 1.7f, 0.02f,
            0.01f, 0.9f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            0.9f, 1.0f, 1.1f, 0.0f, -1.6f, -1.1f, 0.0f, -1.6f, 1.1f, 0.0f, 1.8f, -1.1f, 0.0f, 1.8f, 1.3f, -0.1f, -1.8f,
            -1.3f, -0.1f, -1.8f, 1.3f, -0.1f, 2.0f, -1.3f, -0.1f, 2.0f,
        },
    },
    {
        "Space Angler",
        {
            910.0f, 0.3f, 0.14f, 0.57f, 0.12f, 0.1f, 1.0f, 75.0f, 5.0f, 28.0f, 12.0f, 0.6f, 13.9f, 1.6f, 0.032f,
            0.011f, 1.1f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            0.9f, 1.0f, 1.1f, 0.0f, -1.6f, -1.1f, 0.0f, -1.6f, 1.1f, 0.0f, 1.4f, -1.1f, 0.0f, 1.4f, 1.3f, -0.1f, -1.8f,
            -1.3f, -0.1f, -1.8f, 1.3f, -0.1f, 1.6f, -1.3f, -0.1f, 1.6f,
        },
    },
    {
        "King Meteor",
        {
            860.0f, 0.5f, 0.185f, 0.44f, 0.1f, 0.12f, 1.8f, 110.0f, 20.0f, 15.0f, 10.0f, 0.65f, 12.5f, 1.8f, 0.035f,
            0.01f, 1.0f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.1f, 1.0f, 0.6f, 0.0f, -1.6f, -0.6f, 0.0f, -1.6f, 0.9f, 0.0f, 1.8f, -0.9f, 0.0f, 1.8f, 0.8f, -0.1f, -1.8f,
            -0.8f, -0.1f, -1.8f, 1.1f, -0.1f, 2.0f, -1.1f, -0.1f, 2.0f,
        },
    },
    {
        "Queen Meteor",
        {
            1140.0f, 0.5f, 0.21f, 0.48f, 0.14f, 0.1f, 1.7f, 125.0f, 20.0f, 20.0f, 5.0f, 0.45f, 12.7f, 1.8f, 0.035f,
            0.01f, 1.2f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            0.8f, 1.0f, 0.6f, 0.0f, -1.6f, -0.6f, 0.0f, -1.6f, 0.9f, 0.0f, 1.6f, -0.9f, 0.0f, 1.6f, 0.8f, -0.1f, -1.8f,
            -0.8f, -0.1f, -1.8f, 1.1f, -0.1f, 1.8f, -1.1f, -0.1f, 1.8f,
        },
    },
    {
        "Twin Noritta",
        {
            780.0f, 0.6f, 0.2f, 0.46f, 0.07f, 0.1f, 1.0f, 115.0f, 15.0f, 20.0f, 15.0f, 1.0f, 20.0f, 1.5f, 0.04f, 0.01f,
            1.3f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.9f, 1.5f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 0.8f, 0.0f, 1.5f, -0.8f, 0.0f, 1.5f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.0f, -0.1f, 1.7f, -1.0f, -0.1f, 1.7f,
        },
    },
    {
        "Night Thunder",
        {
            1530.0f, 0.7f, 0.17f, 0.42f, 0.1f, 0.07f, 1.3f, 123.0f, 25.0f, 20.0f, 10.0f, 0.26f, 13.5f, 1.75f, 0.016f,
            0.01f, 1.0f,
        },
        {0x03, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.7f, 0.0f, -1.6f, -0.7f, 0.0f, -1.6f, 1.0f, 0.0f, 1.7f, -1.0f, 0.0f, 1.7f, 0.9f, -0.1f, -1.8f,
            -0.9f, -0.1f, -1.8f, 1.2f, -0.1f, 1.9f, -1.2f, -0.1f, 1.9f,
        },
    },
    {
        "Wild Boar",
        {
            2110.0f, 0.36f, 0.1f, 0.46f, 0.16f, 0.06f, 1.0f, 135.0f, 15.0f, 17.5f, 12.0f, 0.5f, 13.25f, 1.8f, 0.02f,
            0.01f, 0.78f,
        },
        {0x03, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Blood Hawk",
        {
            1170.0f, 0.54f, 0.1f, 0.515f, 0.08f, 0.07f, 1.4f, 110.0f, 15.0f, 21.0f, 10.0f, 0.3f, 13.5f, 1.7f, 0.01f,
            0.01f, 0.9f,
        },
        {0x05, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.6f, -0.8f, 0.0f, -1.6f, 0.8f, 0.0f, 1.6f, -0.8f, 0.0f, 1.6f, 1.0f, -0.1f, -1.8f,
            -1.0f, -0.1f, -1.8f, 1.0f, -0.1f, 1.8f, -1.0f, -0.1f, 1.8f,
        },
    },
    {
        "Wonder Wasp",
        {
            900.0f, 0.43f, 0.1f, 4.5f, 0.32f, 0.01f, 1.4f, 120.0f, 15.0f, 20.0f, 0.0f, 0.7f, 13.2f, 1.65f, 0.01f,
            0.01f, 1.2f,
        },
        {0x01, 0x03, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.4f, -0.8f, 0.0f, -1.4f, 1.0f, 0.0f, 1.4f, -1.0f, 0.0f, 1.4f, 1.0f, -0.1f, -1.6f,
            -1.0f, -0.1f, -1.6f, 1.2f, -0.1f, 1.6f, -1.2f, -0.1f, 1.6f,
        },
    },
    {
        "Mighty Typhoon",
        {
            950.0f, 0.4f, 0.12f, 1.4f, 0.1f, 0.06f, 0.8f, 75.0f, 25.0f, 30.0f, 30.0f, 0.7f, 13.8f, 1.5f, 0.01f, 0.01f,
            1.0f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Mighty Hurricane",
        {
            1780.0f, 0.41f, 0.13f, 1.35f, 0.3f, 0.06f, 0.8f, 135.0f, 30.0f, 28.0f, 28.0f, 0.8f, 13.6f, 1.5f, 0.01f,
            0.01f, 1.0f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            0.9f, 0.8f, 0.8f, 0.0f, -1.4f, -0.8f, 0.0f, -1.4f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.6f,
            -1.0f, -0.1f, -1.6f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Crazy Bear",
        {
            2220.0f, 0.7f, 0.13f, 0.44f, 0.18f, 0.07f, 1.3f, 175.0f, 33.0f, 21.0f, 10.0f, 0.43f, 12.5f, 1.8f, 0.013f,
            0.01f, 0.65f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 0.8f, 0.0f, -1.5f, -0.8f, 0.0f, -1.5f, 1.0f, 0.0f, 1.5f, -1.0f, 0.0f, 1.5f, 1.0f, -0.1f, -1.7f,
            -1.0f, -0.1f, -1.7f, 1.2f, -0.1f, 1.7f, -1.2f, -0.1f, 1.7f,
        },
    },
    {
        "Black Bull",
        {
            2340.0f, 0.38f, 0.17f, 0.63f, 0.12f, 0.06f, 1.3f, 160.0f, 10.0f, 38.0f, 15.0f, 0.3f, 15.5f, 1.85f, 0.025f,
            0.01f, 0.7f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.1f, 0.0f, -2.0f, -1.1f, 0.0f, -2.0f, 1.2f, 0.0f, 2.0f, -1.2f, 0.0f, 2.0f, 1.3f, -0.1f, -2.2f,
            -1.3f, -0.1f, -2.2f, 1.5f, -0.1f, 2.2f, -1.5f, -0.1f, 2.2f,
        },
    },
    {
        "Dark Schneider",
        {
            2080.0f, 0.39f, 0.35f, 1.1f, 0.25f, 0.12f, 1.2f, 180.0f, 70.0f, 40.0f, 20.0f, 0.65f, 17.5f, 1.5f, 0.026f,
            0.015f, 0.7f,
        },
        {0x03, 0x00, 0x00, 0x00},
        {
            0.9f, 1.0f, 1.2f, 0.0f, -2.0f, -1.2f, 0.0f, -2.0f, 1.4f, 0.0f, 2.0f, -1.4f, 0.0f, 2.0f, 1.4f, -0.1f, -2.2f,
            -1.4f, -0.1f, -2.2f, 1.6f, -0.1f, 2.2f, -1.6f, -0.1f, 2.2f,
        },
    },
    {
        "Fat Shark",
        {
            2490.0f, 0.52f, 0.4f, 0.6f, 0.2f, 0.12f, 0.75f, 175.0f, 100.0f, 40.0f, 17.0f, 0.6f, 22.0f, 2.0f, 0.07f,
            0.01f, 0.35f,
        },
        {0x04, 0x02, 0x00, 0x00},
        {
            0.9f, 1.0f, 1.0f, 0.0f, -1.9f, -1.0f, 0.0f, -1.9f, 1.4f, 0.0f, 1.9f, -1.4f, 0.0f, 1.9f, 1.2f, -0.1f, -2.1f,
            -1.2f, -0.1f, -2.1f, 1.6f, -0.1f, 2.1f, -1.6f, -0.1f, 2.1f,
        },
    },
    {
        "Cosmic Dolphin",
        {
            900.0f, 0.46f, 0.1f, 0.38f, 0.15f, 0.18f, 0.2f, 135.0f, 35.0f, 25.0f, 8.0f, 0.65f, 12.0f, 1.65f, 0.028f,
            0.011f, 1.3f,
        },
        {0x03, 0x02, 0x00, 0x00},
        {
            1.1f, 1.1f, 1.1f, 0.0f, -1.7f, -1.1f, 0.0f, -1.7f, 1.1f, 0.0f, 1.7f, -1.1f, 0.0f, 1.7f, 1.3f, -0.1f, -1.9f,
            -1.3f, -0.1f, -1.9f, 1.3f, -0.1f, 1.9f, -1.3f, -0.1f, 1.9f,
        },
    },
    {
        "Pink Spider",
        {
            1100.0f, 0.49f, 0.11f, 0.45f, 0.22f, 0.09f, 1.3f, 160.0f, 35.0f, 28.0f, 5.0f, 0.65f, 13.8f, 1.65f, 0.015f,
            0.01f, 1.0f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.4f, 0.0f, -1.8f, -1.4f, 0.0f, -1.8f, 1.4f, 0.0f, 2.0f, -1.4f, 0.0f, 2.0f, 1.6f, -0.1f, -2.0f,
            -1.6f, -0.1f, -2.0f, 1.6f, -0.1f, 2.2f, -1.6f, -0.1f, 2.2f,
        },
    },
    {
        "Magic Seagull",
        {
            1330.0f, 0.5f, 0.1f, 0.52f, 0.35f, 0.09f, 0.78f, 150.0f, 40.0f, 17.0f, 5.0f, 0.8f, 14.0f, 1.6f, 0.02f,
            0.01f, 0.8f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            0.8f, 1.2f, 1.5f, 0.0f, -1.9f, -1.5f, 0.0f, -1.9f, 2.0f, 0.0f, 1.9f, -2.0f, 0.0f, 1.9f, 1.7f, -0.1f, -2.1f,
            -1.7f, -0.1f, -2.1f, 2.2f, -0.1f, 2.1f, -2.2f, -0.1f, 2.1f,
        },
    },
    {
        "Silver Rat",
        {
            880.0f, 0.5f, 0.1f, 0.6f, 0.3f, 0.09f, 0.33f, 85.0f, 25.0f, 20.0f, 13.0f, 0.6f, 11.2f, 1.3f, 0.03f, 0.01f,
            1.2f,
        },
        {0x04, 0x02, 0x00, 0x00},
        {
            1.2f, 1.3f, 0.9f, 0.0f, -1.0f, -0.9f, 0.0f, -1.0f, 0.9f, 0.0f, 1.2f, -0.9f, 0.0f, 1.2f, 1.1f, -0.1f, -1.2f,
            -1.1f, -0.1f, -1.2f, 1.1f, -0.1f, 1.4f, -1.1f, -0.1f, 1.4f,
        },
    },
    {
        "Spark Moon",
        {
            1620.0f, 0.52f, 0.13f, 0.46f, 0.12f, 0.08f, 1.05f, 175.0f, 40.0f, 20.0f, 15.0f, 0.68f, 13.7f, 1.62f,
            0.012f, 0.01f, 0.9f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.0f, 0.0f, -1.4f, -1.0f, 0.0f, -1.4f, 1.0f, 0.0f, 1.8f, -1.0f, 0.0f, 1.8f, 1.2f, -0.1f, -1.6f,
            -1.2f, -0.1f, -1.6f, 1.2f, -0.1f, 2.0f, -1.2f, -0.1f, 2.0f,
        },
    },
    {
        "Bunny Flash",
        {
            1414.0f, 0.55f, 0.13f, 0.65f, 0.15f, 0.12f, 0.8f, 138.0f, 40.0f, 25.0f, 23.0f, 0.8f, 13.9f, 1.55f, 0.011f,
            0.01f, 1.2f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.1f, 0.0f, -1.1f, -1.1f, 0.0f, -1.1f, 1.1f, 0.0f, 1.4f, -1.1f, 0.0f, 1.4f, 1.3f, -0.1f, -1.3f,
            -1.3f, -0.1f, -1.3f, 1.3f, -0.1f, 1.6f, -1.3f, -0.1f, 1.6f,
        },
    },
    {
        "Groovy Taxi",
        {
            1280.0f, 0.47f, 0.11f, 0.5f, 0.1f, 0.16f, 0.4f, 160.0f, 30.0f, 20.0f, 12.0f, 0.8f, 13.7f, 1.6f, 0.01f,
            0.011f, 0.9f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.2f, 1.0f, 1.1f, 0.0f, -1.8f, -1.1f, 0.0f, -1.8f, 1.1f, 0.0f, 1.8f, -1.1f, 0.0f, 1.8f, 1.3f, -0.1f, -2.0f,
            -1.3f, -0.1f, -2.0f, 1.3f, -0.1f, 2.0f, -1.3f, -0.1f, 2.0f,
        },
    },
    {
        "Rolling Turtle",
        {
            999.0f, 0.4f, 0.115f, 0.465f, 0.14f, 0.1f, 0.7f, 120.0f, 25.0f, 20.0f, 10.0f, 0.75f, 11.3f, 1.55f, 0.035f,
            0.01f, 0.65f,
        },
        {0x02, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.1f, 0.0f, -1.6f, -1.1f, 0.0f, -1.6f, 1.1f, 0.0f, 1.8f, -1.1f, 0.0f, 1.8f, 1.3f, -0.1f, -1.8f,
            -1.3f, -0.1f, -1.8f, 1.3f, -0.1f, 2.0f, -1.3f, -0.1f, 2.0f,
        },
    },
    {
        "Rainbow Phoenix",
        {
            1080.0f, 0.42f, 0.14f, 0.51f, 0.25f, 0.1f, 0.6f, 175.0f, 32.0f, 25.0f, 10.0f, 0.7f, 16.0f, 1.5f, 0.018f,
            0.01f, 0.85f,
        },
        {0x01, 0x02, 0x00, 0x00},
        {
            1.0f, 1.0f, 1.2f, 0.0f, -1.7f, -1.2f, 0.0f, -1.7f, 1.7f, 0.0f, 2.0f, -1.7f, 0.0f, 2.0f, 1.4f, -0.1f, -1.9f,
            -1.4f, -0.1f, -1.9f, 1.9f, -0.1f, 2.2f, -1.9f, -0.1f, 2.2f,
        },
    },
    {NULL, {0.0f}, {0}, {0.0f}}, /* 41: empty */
    {NULL, {0.0f}, {0}, {0.0f}}, /* 42: empty */
    {NULL, {0.0f}, {0}, {0.0f}}, /* 43: empty */
    {NULL, {0.0f}, {0}, {0.0f}}, /* 44: empty */
    {NULL, {0.0f}, {0}, {0.0f}}, /* 45: empty */
};

/* g_sel_machine_grades (main_rel .data 0x416B8): body / boost / grip grade per machine. */
s32 g_sel_machine_grades[CARDATA_MACHINE_NUM][SEL_GRADE_NUM] = {
    {5, 1, 3}, {3, 3, 1}, {4, 1, 4}, {2, 4, 1}, {1, 4, 2}, {1, 2, 3}, {2, 3, 2}, {2, 2, 3}, {5, 1, 4}, {5, 2, 2},
    {2, 2, 3}, {2, 3, 2}, {5, 1, 3}, {2, 4, 1}, {2, 4, 1}, {3, 1, 4}, {1, 2, 4}, {3, 3, 1}, {3, 3, 1}, {5, 2, 2},
    {5, 2, 2}, {5, 1, 3}, {2, 1, 5}, {1, 3, 3}, {2, 1, 5}, {4, 1, 4}, {3, 1, 4}, {5, 2, 2}, {1, 2, 5}, {1, 5, 1},
    {1, 2, 4}, {1, 2, 5}, {5, 1, 3}, {3, 3, 1}, {2, 1, 5}, {4, 1, 4}, {2, 3, 2}, {4, 2, 1}, {2, 4, 2}, {1, 4, 2},
    {2, 2, 3},
};

/* g_sel_machine_view_y (main_rel .rodata 0x8558, followed by one zero s16 of padding). */
const s16 g_sel_machine_view_y[CARDATA_MACHINE_NUM] = {
    -10, -10, -15, 0, 0, 0, 0, 0, 0, 0, 0, -10, 10, -10, 0, -10, 0, 0, 10, 10, 10, -10, -10, 0, -10, 0, 0, 0, 0, 10, 0,
    0, 25, 0, -5, -10, -5, 0, 0, 25, 0,
};
/* clang-format on */

/* Draws the weight box of the machine of the focused player (g_race_setup.main_port): bmp_sel images
 * 0x24 / 0x25 and the weight in kg ("????" with unknown; a custom machine of parts adds up the weights
 * of its parts); with_bar: the weight bar (main_rel 0x136714). */
/* @orig main_rel 0x001363F0 */
void sel_disp_machine_weight(s16 player, s32 unknown, s32 with_bar) {
    FontSprite sprite;
    SelPartInfo info;
    CustomMachine* machines;
    CustomMachine* custom;
    s16 machine;
    s16 weight;
    s16 i;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x24);
    sprite.x = 209.0f;
    sprite.y = 399.0f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x25);
    sprite.x = 313.0f;
    sprite.y = 399.0f;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(0x22);
    font_print_set_pos(265.0f, 399.0f);
    machine = g_race_setup.players[(s16)g_race_setup.main_port].machine;
    if (machine >= SEL_MACHINE_NUM) {
        machines = sel_get_custom_machines();
        if (machines == game_get_custom_machines()) {
            custom = &machines[player];
        } else {
            custom = &machines[machine - SEL_MACHINE_NUM];
        }
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            weight = 0;
            for (i = 0; i < SEL_PART_NUM; i++) {
                sel_get_part_info(custom->parts[i].part_id, &info);
                weight = (s16)(s32)((f32)weight + info.weight);
            }
        } else {
            weight = (s16)(s32)g_sel_machine_params[custom->base_machine].stats[CAR_PARAM_WEIGHT];
        }
    } else {
        weight = (s16)(s32)g_sel_machine_params[machine].stats[CAR_PARAM_WEIGHT];
    }
    font_print_set_gap(-5.0f, 0.0f);
    font_print_set_color((GXColor){0xF0, 0xF2, 0x00, 0xFF});
    if (unknown != 0) {
        font_print_reset();
        font_print_set_scale(0.55f, 0.7f);
        font_print_set_gap(-2.0f, 0.0f);
        font_print_set_z(50.0f);
        font_printf("????");
    } else {
        font_printf("%4d", weight);
    }
    if (with_bar != 0) {
        sel_disp_weight_value(weight, 0x8F, 0x197, 9, NULL, 0.1f, 11.0f, 1.0f);
    }
}

/* Writes a number (a weight) at (x, y) with the text alignment align, size / 24 large (narrower except in
 * Japanese), at depth z with the given alpha; vertex_func (if any) becomes the glyphs' vertex function. */
/* @orig main_rel 0x00136714 */
void sel_disp_weight_value(s32 value, s32 x, s32 y, s8 align, FontSpriteVertexFunc vertex_func, f32 z, f32 size,
                           f32 alpha) {
    char text[0x40];
    f32 scale;

    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_align(align);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_z(z);
    scale = size / 24.0f;
    font_print_set_scale(scale, scale);
    if (vertex_func != NULL) {
        font_print_set_vertex_func(vertex_func);
    }
    font_print_set_alpha(alpha);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.9f * size / 24.0f, scale);
    }
    font_printf(sel_get_weight_class_name((s16)g_language, text, (f32)value));
}

/* Draws the grade box of a machine (bmp_sel image 0x20) at (x, y) and the body / boost / grip grades in
 * it (letters of bmp_sel image 0x21, grade_x to the right; "?" with unknown). */
/* @orig main_rel 0x001368A0 */
void sel_disp_machine_grades(s16 machine, s16 player, s32 unknown, f32 x, f32 y, f32 grade_x, f32 scale_x,
                             f32 scale_y) {
    GXColor color = {0xF0, 0xF2, 0x00, 0xFF};
    FontSprite sprite;
    u8 body;
    u8 boost;
    u8 grip;
    f32 text_x;

    sel_get_machine_grades(machine, &body, &boost, &grip, player);

    sprite = g_font_sprite_default;
    sprite.scale_x *= scale_x;
    sprite.scale_y *= scale_y;
    sprite.id = BITMAP_ID(0x9A, 0x20);
    sprite.x = x;
    sprite.y = y;
    sprite.z = 6.0f;
    sprite_put(&sprite);

    /* unknown != 0: three "?" at y + 1, 21 and 41 (times scale_y) instead of the grade letters. */
    if (unknown != 0) {
        font_print_reset();
        font_print_set_scale(0.7f * scale_x, 0.7f * scale_y);
        font_print_set_z(50.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        font_print_set_color(color);
        text_x = x + grade_x * scale_x;
        font_print_set_pos(text_x, y + scale_y);
        font_printf("?");
        font_print_set_pos(text_x, y + 21.0f * scale_y);
        font_printf("?");
        font_print_set_pos(text_x, y + 41.0f * scale_y);
        font_printf("?");
    } else {
        /* Else the body, boost and grip letters at y + 2, 22 and 42 (times scale_y): cell (grade % 3,
         * grade / 3) of image 0x21's grid of 3 x 2 cells of 16 x 16 pixels. */
        sprite_grid_set(0, 0, 0x10, 0x10, 3, 2);

        sprite = g_font_sprite_default;
        text_x = x + grade_x * scale_x;
        sprite.id = BITMAP_ID(0x9A, 0x21);
        sprite.x = text_x;
        sprite.y = y + 2.0f * scale_y;
        sprite.z = 6.0f;
        sprite.scale_x *= scale_x;
        sprite.scale_y *= scale_y;
        sprite.color = color;
        sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x21), body % 3, body / 3);
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x21);
        sprite.x = text_x;
        sprite.y = y + 22.0f * scale_y;
        sprite.z = 6.0f;
        sprite.scale_x *= scale_x;
        sprite.scale_y *= scale_y;
        sprite.color = color;
        sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x21), boost % 3, boost / 3);
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x21);
        sprite.x = text_x;
        sprite.y = y + 42.0f * scale_y;
        sprite.z = 6.0f;
        sprite.scale_x *= scale_x;
        sprite.scale_y *= scale_y;
        sprite.color = color;
        sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x21), grip % 3, grip / 3);
        sprite_put(&sprite);
    }
}

/* Draws the body / boost / grip grades of a machine in a row from (x, y): the three captions (cells of
 * bmp_sel image 0x20) and the grade letters (cells of image 0x21) right of them, at 0.8 scale. */
/* @orig main_rel 0x00136CC4 */
void sel_disp_grades_row(s32 x, s32 y, s16 machine, s16 player) {
    GXColor color = {0xF0, 0xF2, 0x00, 0xFF};
    FontSprite sprite;
    u8 body;
    u8 boost;
    u8 grip;

    sel_get_machine_grades(machine, &body, &boost, &grip, player);

    /* the captions */
    sprite_grid_set(0, 0, 0x40, 0x14, 1, 3);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x20);
    sprite.x = (f32)(x + 2);
    sprite.y = (f32)y;
    sprite.z = 6.0f;
    sprite.scale_x *= 0.8f;
    sprite.scale_y *= 0.8f;
    sprite.flags = 9;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x20), 0, 0);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x20);
    sprite.x = (f32)(x + 0x5B);
    sprite.y = (f32)y;
    sprite.z = 6.0f;
    sprite.scale_x *= 0.8f;
    sprite.scale_y *= 0.8f;
    sprite.flags = 9;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x20), 0, 1);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x20);
    sprite.x = (f32)(x + 0xB3);
    sprite.y = (f32)y;
    sprite.z = 6.0f;
    sprite.scale_x *= 0.8f;
    sprite.scale_y *= 0.8f;
    sprite.flags = 9;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x20), 0, 2);
    sprite_put(&sprite);

    /* the grades */
    sprite_grid_set(0, 0, 0x10, 0x10, 3, 2);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x21);
    sprite.x = (f32)(x + 0x4A);
    sprite.y = (f32)y;
    sprite.z = 6.0f;
    sprite.scale_x *= 0.8f;
    sprite.scale_y *= 0.8f;
    sprite.flags = 10;
    sprite.color = color;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x21), body % 3, body / 3);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x21);
    sprite.x = (f32)(x + 0xA2);
    sprite.y = (f32)y;
    sprite.z = 6.0f;
    sprite.scale_x *= 0.8f;
    sprite.scale_y *= 0.8f;
    sprite.flags = 10;
    sprite.color = color;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x21), boost % 3, boost / 3);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x21);
    sprite.x = (f32)(x + 0xFA);
    sprite.y = (f32)y;
    sprite.z = 6.0f;
    sprite.scale_x *= 0.8f;
    sprite.scale_y *= 0.8f;
    sprite.flags = 10;
    sprite.color = color;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9A, 0x21), grip % 3, grip / 3);
    sprite_put(&sprite);
}

/* The body / boost / grip grades of a machine (a custom machine of parts: sel_get_parts_grades works
 * them out from its parts; another custom machine: those of its base machine). */
/* @orig main_rel 0x00137288 */
void sel_get_machine_grades(s16 machine, u8* body, u8* boost, u8* grip, s16 player) {
    CustomMachine* machines;
    CustomMachine* custom;

    if (machine >= SEL_MACHINE_NUM) {
        machines = sel_get_custom_machines();
        if (machines == game_get_custom_machines()) {
            custom = &machines[player];
        } else {
            custom = &machines[machine - SEL_MACHINE_NUM];
        }
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            sel_get_parts_grades(machine, body, boost, grip, player);
        } else {
            sel_get_base_machine_grades(custom->base_machine, body, boost, grip);
        }
    } else {
        sel_get_base_machine_grades(machine, body, boost, grip);
    }
}

/* The grades of one of the 41 machines (g_sel_machine_grades; 2 for anything else). */
/* @orig main_rel 0x00137364 */
void sel_get_base_machine_grades(s16 machine, u8* body, u8* boost, u8* grip) {
    if (machine < SEL_MACHINE_NUM) {
        *body = g_sel_machine_grades[machine][SEL_GRADE_BODY];
        *boost = g_sel_machine_grades[machine][SEL_GRADE_BOOST];
        *grip = g_sel_machine_grades[machine][SEL_GRADE_GRIP];
    } else {
        *boost = 2;
        *body = 2;
        *grip = 2;
    }
}

/* The grades of a custom machine of parts: the grade of each part is class / 2 + 1 (SelPartInfo.grade_class,
 * 0..9); the body gives the body grade, the cockpit the grip, the booster the boost. */
/* @orig main_rel 0x001373B0 */
void sel_get_parts_grades(s16 machine, u8* body, u8* boost, u8* grip, s16 player) {
    SelPartInfo info;
    CustomMachine* machines;
    CustomMachine* custom;
    /* port: the original leaves the grade unset (the previous part's) for a class above 9 */
    u8 grade = 0;
    s16 i;

    machines = sel_get_custom_machines();
    if (machines == game_get_custom_machines()) {
        custom = &machines[player];
    } else {
        custom = &machines[machine - SEL_MACHINE_NUM];
    }
    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        sel_get_part_info(custom->parts[i].part_id, &info);
        switch (info.grade_class) {
            case 0:
                grade = 1;
                break;
            case 1:
                grade = 1;
                break;
            case 2:
                grade = 2;
                break;
            case 3:
                grade = 2;
                break;
            case 4:
                grade = 3;
                break;
            case 5:
                grade = 3;
                break;
            case 6:
                grade = 4;
                break;
            case 7:
                grade = 4;
                break;
            case 8:
                grade = 5;
                break;
            case 9:
                grade = 5;
                break;
        }
        switch (i) {
            case 0:
                *body = grade;
                break;
            case 1:
                *grip = grade;
                break;
            case 2:
                *boost = grade;
                break;
        }
    }
}

/* sel_disp_balance_slider in layout 0. */
/* @orig main_rel 0x0013750C */
void sel_disp_balance_slider_0(s32 x, s32 y, s32 unused, s32 player) {
    sel_disp_balance_slider(0, x, y, unused, player);
}

/* sel_disp_balance_slider in layout 1. */
/* @orig main_rel 0x00137548 */
void sel_disp_balance_slider_1(s32 x, s32 y, s32 unused, s32 player) {
    sel_disp_balance_slider(1, x, y, unused, player);
}

/* sel_disp_balance_slider in layout 2. */
/* @orig main_rel 0x00137584 */
void sel_disp_balance_slider_2(s32 x, s32 y, s32 unused, s32 player) {
    sel_disp_balance_slider(2, x, y, unused, player);
}

/* A layout of the balance slider (sel_disp_balance_slider); offsets from its (x, y). */
typedef struct SelSliderStyle {
    /* 0x00 */ u32 frame_id; /* BITMAP_ID of the frame */
    /* 0x04 */ f32 frame_dy;
    /* 0x08 */ f32 graph_dx; /* the area of the acceleration graph (sel_accel_graph_vertex_func) */
    /* 0x0C */ f32 graph_dy;
    /* 0x10 */ f32 graph_w; /* 16 more than the graph's width */
    /* 0x14 */ f32 graph_h;
    /* 0x18 */ f32 knob_dx; /* the knob runs from knob_dx + 16 (slider 0) to knob_dx + graph_w - 2 (100) */
    /* 0x1C */ f32 knob_dy;
    /* 0x20 */ f32 knob_h;        /* height of the knob's line */
    /* 0x24 */ f32 left_label_dx; /* the captions at both ends (bmp_sel image 0x23) */
    /* 0x28 */ f32 right_label_dx;
    /* 0x2C */ f32 caption_dx; /* "BALANCE" (layouts 1 and 2) */
    /* 0x30 */ f32 caption_dy;
} SelSliderStyle; /* size = 0x34 */

/* Draws the balance slider of a player (g_race_setup.slider, 0..100) on the machine set-up screen in
 * layout style (SEL_BALANCE_SLIDER_STYLE_NUM): the frame, the machine's acceleration graph for the
 * setting (drawn from the vertex function of an invisible sprite), the knob with its pulsing arrows
 * (steady once the player has decided) and the captions at both ends (dimmed while the knob covers
 * them). unused is not read. */
/* @orig main_rel 0x001375C0 */
void sel_disp_balance_slider(s32 style, s32 x, s32 y, s32 unused, s32 player) {
    /* .rodata 0x8A5C */
    static const SelSliderStyle styles[SEL_BALANCE_SLIDER_STYLE_NUM] = {
        {BITMAP_ID(0x9B, 0x03), 0.0f, 16.0f, 12.0f, 246.0f, 143.0f, 0.0f, 159.0f, 147.0f, 15.0f, 245.0f, 0.0f, 0.0f},
        {BITMAP_ID(0x9D, 0x01), 3.0f, 0.0f, -4.0f, 169.0f, 98.0f, -16.0f, 108.0f, 104.0f, 0.0f, 152.0f, -6.0f, -3.0f},
        {BITMAP_ID(0x9D, 0x02), 0.0f, 0.0f, -7.0f, 139.0f, 88.0f, -16.0f, 95.0f, 95.0f, 0.0f, 122.0f, -1.0f, -16.0f},
    };
    /* the widths of the two captions in bmp_sel image 0x23 per language */
    s32 left_widths[SEL_LANG_NUM] = {67, 67, 67, 67, 67, 30};
    s32 right_widths[SEL_LANG_NUM] = {52, 52, 52, 52, 52, 43};
    const SelSliderStyle* layout = &styles[style];
    FontSprite sprite;
    f32 pulse;
    f32 knob_alpha;
    s32 knob_x;
    u8 value;

    (void)unused;
    sprite = g_font_sprite_default;
    sprite.id = layout->frame_id;
    sprite.x = (f32)x;
    sprite.y = (f32)y + layout->frame_dy;
    sprite.z = 8.0f;
    sprite_put(&sprite);

    /* an invisible sprite over the graph area: its vertex function draws the graph */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 0x12);
    sprite.x = (f32)x + layout->graph_dx;
    sprite.y = (f32)y + layout->graph_dy;
    sprite.z = 6.0f;
    sprite.scale_x *= (layout->graph_w - 16.0f) / (f32)bitmap_get_width(BITMAP_ID(0, 0x12));
    sprite.scale_y *= layout->graph_h / (f32)bitmap_get_height(sprite.id);
    sprite.alpha = 0.0f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC;
    sprite.vertex_func = sel_accel_graph_vertex_func;
    sprite.vertex_param = (f32)player;
    sprite_put(&sprite);

    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        player = 0;
    }
    if (sel_player_is_decided((s16)player) != 0) {
        pulse = 0.0f;
    } else {
        pulse =
            0.4f + 0.6f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) * 0.5f;
    }
    value = g_race_setup.slider[player];
    knob_x = (s32)(16.0f * (f32)(100 - value) / 100.0f + ((f32)x + layout->knob_dx) +
                   (layout->graph_w - 2.0f) * (f32)value / 100.0f);

    knob_alpha = 1.0f - 0.5f * pulse;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x0B);
    sprite.x = (f32)knob_x;
    sprite.y = (f32)y + layout->knob_dy;
    sprite.z = 5.0f;
    sprite.flags = 6;
    sprite.alpha = knob_alpha;
    sprite_put(&sprite);

    /* the arrows left and right of the knob (not at the ends) */
    if ((f32)knob_x > 16.0f + ((f32)x + layout->knob_dx)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x0C);
        sprite.x = (f32)(knob_x - 12);
        sprite.y = (f32)y + layout->knob_dy;
        sprite.z = 5.0f;
        sprite.flags = 7;
        sprite.alpha = pulse;
        sprite_put(&sprite);
    }
    if ((f32)knob_x < layout->graph_w + ((f32)x + layout->knob_dx) - 2.0f) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9A, 0x0C);
        sprite.x = (f32)(knob_x + 12);
        sprite.y = (f32)y + layout->knob_dy;
        sprite.z = 5.0f;
        sprite.flags = SPRITE_FLAG_FLIP_U | 5;
        sprite.alpha = pulse;
        sprite_put(&sprite);
    }

    /* the knob's line */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x0D);
    sprite.x = (f32)knob_x;
    sprite.y = (f32)y + layout->knob_dy;
    sprite.z = 5.5f;
    sprite.flags = 0xE;
    sprite.alpha = knob_alpha;
    sprite.scale_y = layout->knob_h / (f32)bitmap_get_height(BITMAP_ID(0x9A, 0x0D));
    sprite_put(&sprite);

    /* the captions */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x23);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, (s16)left_widths[g_language], 0x14);
    sprite.x = (f32)x + layout->left_label_dx;
    sprite.y = (f32)y + layout->knob_dy;
    sprite.z = 7.0f;
    sprite.flags = 5;
    if ((f32)knob_x < 16.0f + ((f32)x + layout->knob_dx) + (f32)left_widths[g_language]) {
        sprite.alpha = 0.4f;
    }
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x23);
    sprite_set_sub_image(&sprite, sprite.id, (s16)(0x48 - right_widths[g_language]), 0x14,
                         (s16)right_widths[g_language], 0x14);
    sprite.x = (f32)x + layout->right_label_dx;
    sprite.y = (f32)y + layout->knob_dy;
    sprite.z = 7.0f;
    sprite.flags = 7;
    if ((f32)knob_x > layout->graph_w + ((f32)x + layout->knob_dx) - 16.0f - (f32)right_widths[g_language]) {
        sprite.alpha = 0.4f;
    }
    sprite_put(&sprite);

    if (style != 0) {
        font_print_reset();
        font_print_set_font(4);
        font_print_set_gap(-4.0f, 0.0f);
        font_print_set_pos((f32)x + layout->caption_dx, (f32)y + layout->caption_dy);
        font_print("BALANCE");
    }
}

/* Draws the title bar of the selection screens with text (narrow with RACE_SETUP_FLAG_AX, only on a 4:3 screen). */
/* @orig main_rel 0x001380F0 */
void sel_disp_title(const char* text) { sel_disp_title_bar(text, g_race_setup.flags & RACE_SETUP_FLAG_AX); }

/* Draws the title bar with text, full length. */
/* @orig main_rel 0x00138120 */
void sel_disp_title_bar_full(const char* text) { sel_disp_title_bar(text, 0); }

/* Draws the title bar: text scrolling from right to left in the window 312..right (repeated every text
 * width + 80 pixels), the bar's ends (bmp_com images 5 and 0x12; narrow, on a 4:3 screen only: the second
 * image 5 part at x 520 instead of 616). */
/* @orig main_rel 0x00138144 */
void sel_disp_title_bar(const char* text, s32 narrow) {
    FontSprite sprite;
    s16 right;
    f32 width;
    f32 scroll;

    right = (s16)(prog_is_wide_screen() ? 747.0f : 640.0f);
    font_print_reset();
    font_print_set_z(110.0f);
    font_print_set_scale(0.6666667f, 0.6666667f);
    font_print_set_clip_enable(1);
    font_print_set_clip_rect(312, 27, (s16)((f32)right - 312.0f), 16);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000);
    }
    /* Outside Japanese, a text wider than 200 gets the x scale 0.53 (from 0.67) and is measured again. */
    width = font_get_text_width(text);
    if (g_language != LANGUAGE_JAPANESE && width > 200.0f) {
        font_print_set_scale(0.53333336f, 0.6666667f);
        width = font_get_text_width(text);
    }
    /* Copies one step (text width + 80) apart, two more on a wide screen; all are moved left by the frame
     * counter modulo the step. */
    width += 80.0f;
    scroll = (f32)((u32)g_frame_counter % (u32)(s32)width);
    if (prog_is_wide_screen()) {
        font_print_set_pos(328.0f + 4.0f * width - scroll, 27.0f);
        font_print(text);
        font_print_set_pos(328.0f + 3.0f * width - scroll, 27.0f);
        font_print(text);
    }
    font_print_set_pos(328.0f + 2.0f * width - scroll, 27.0f);
    font_print(text);
    font_print_set_pos(328.0f + width - scroll, 27.0f);
    font_print(text);
    font_print_set_pos(328.0f - scroll, 27.0f);
    font_print(text);
    font_print_set_pos(328.0f - width - scroll, 27.0f);
    font_print(text);
    font_print_set_clip_enable(0);

    /* Wide screen: black parts (category 0): image 5 at x 320 (mirrored) and 715, image 0x12 at x 747 and -106. */
    if (prog_is_wide_screen()) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x05);
        sprite.x = 320.0f;
        sprite.y = 27.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x *= 16.0f / (f32)bitmap_get_width(BITMAP_ID(0, 0x05));
        sprite.scale_y *= 16.0f / (f32)bitmap_get_height(sprite.id);
        sprite.z = 90.0f;
        sprite.flags = 0x80000;
        sprite_put(&sprite);
        sprite.flags = 0;
        sprite.x = 715.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x12);
        sprite.x = (f32)right;
        sprite.y = 27.0f;
        sprite.z = 90.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x *= 16.0f / (f32)bitmap_get_height(BITMAP_ID(0, 0x12));
        sprite.scale_y *= 16.0f / (f32)bitmap_get_height(sprite.id);
        sprite.flags = 7;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x12);
        sprite.x = -106.0f;
        sprite.y = 27.0f;
        sprite.z = 90.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x *= 120.0f / (f32)bitmap_get_height(BITMAP_ID(0, 0x12));
        sprite.scale_y *= 16.0f / (f32)bitmap_get_height(sprite.id);
        sprite_put(&sprite);
    } else {
        /* 4:3 screen: the second image 5 part at x 520 when narrow, else at x 616. */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x05);
        sprite.x = 320.0f;
        sprite.y = 27.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_x *= 16.0f / (f32)bitmap_get_width(BITMAP_ID(0, 0x05));
        sprite.scale_y *= 16.0f / (f32)bitmap_get_height(sprite.id);
        sprite.z = 90.0f;
        sprite.flags = 0x80000;
        sprite_put(&sprite);
        sprite.flags = 0;
        sprite.x = (f32)((narrow != 0) ? 0x208 : 0x268);
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0, 0x12);
        sprite.x = 640.0f;
        sprite.y = 27.0f;
        sprite.z = 90.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
            sprite.scale_x *= 16.0f / (f32)bitmap_get_height(BITMAP_ID(0, 0x12));
        }
        sprite.scale_y *= 16.0f / (f32)bitmap_get_height(sprite.id);
        sprite.flags = 7;
        sprite_put(&sprite);
    }
}

/* Draws the panel of a player on the colour screen of a single view: the panel (bmp_9D image 0xC, 285
 * pixels wide), the player number (a cell of bmp_9D image 0xB by sel_get_player_slot), bmp_9D image 8,
 * the machine icon, its grades, the pilot name (English and Japanese) and the help line
 * "COLOR OK" with the button glyphs at the height of the player's slot. */
/* @orig main_rel 0x00138A04 */
void sel_disp_player_panel(s32 x, s32 y, s32 player) {
    FontSprite sprite;
    s16 machine;
    u8 slot;
    s32 help_y;

    machine = g_race_setup.players[player].machine;
    slot = sel_get_player_slot((u8)player);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x0C);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, 0x11D, (s16)bitmap_get_height(BITMAP_ID(0x9D, 0x0C)));
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 100.0f;
    sprite_put(&sprite);

    sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 0x12);
    sprite.y = (f32)(y + 0x12);
    sprite.z = 80.0f;
    sprite.id = BITMAP_ID(0x9D, 0x0B);
    sprite.flags = 10;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9D, 0x0B), slot % 2, slot / 2);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x08);
    sprite.x = (f32)(x + 7);
    sprite.y = (f32)(y + 0x21);
    sprite.z = 80.0f;
    sprite_put(&sprite);

    sel_disp_machine_icon_ex((s16)(x + 0x24), (s16)(y + 0x12), 9, machine, 0, (s16)player, 0, 0.87f, 0.87f, 6.0f);
    sel_disp_grades_row(x + 0x10, y + 0x2A, machine, (s16)player);
    sel_disp_pilot_name((s16)(x + 0x1D3), (s16)(y + 0x81), 1, machine, 0, 0.6f, 0.64f);
    sel_disp_pilot_name_jp_nolimit((s16)(x + 0x1D3), (s16)(y + 0x94), 1, machine, (s16)g_language, 0, 0.6f, 0.6f);

    font_print_reset();
    font_print_set_align(10);
    font_print_set_font(4);
    font_print_set_gap(-4.0f, 0.0f);
    font_print_set_z(1.0f);
    help_y = slot * 0xC9 + 0xF2;
    font_print_set_pos(613.0f, (f32)help_y);
    font_print("    COLOR    OK");
    font_print_reset();
    font_print_set_align(10);
    font_print_set_z(1.0f);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_pos(519.0f, (f32)help_y);
    font_print("\x83\xA1\x83\xAF" /* ΓΡ: left / right */);
    font_print_set_z(1.0f);
    font_print_set_pos(591.0f, (f32)help_y);
    font_print("\x83\x9F" /* Α: the A button */);
}

/* sel_disp_player_panel for the four views: the panel lies deeper the higher the player's slot and the
 * pilot name is left out; the help line sits in the player's quarter of the screen. */
/* @orig main_rel 0x00138E44 */
void sel_disp_player_panel_multi(s32 x, s32 y, s32 player) {
    FontSprite sprite;
    s16 machine;
    u8 slot;
    s32 col;
    s32 row;
    s32 help_x;
    s32 help_y;

    machine = g_race_setup.players[player].machine;
    slot = sel_get_player_slot((u8)player);

    sprite = g_font_sprite_default;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)(100 - slot);
    sprite.id = BITMAP_ID(0x9D, 0x0C);
    sprite_put(&sprite);

    sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
    col = slot % 2;
    row = slot / 2;
    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 0x12);
    sprite.y = (f32)(y + 0x12);
    sprite.z = 80.0f;
    sprite.id = BITMAP_ID(0x9D, 0x0B);
    sprite.flags = 10;
    sprite_set_grid_cell(&sprite, BITMAP_ID(0x9D, 0x0B), col, row);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x08);
    sprite.x = (f32)(x + 7);
    sprite.y = (f32)(y + 0x21);
    sprite.z = 80.0f;
    sprite_put(&sprite);

    sel_disp_machine_icon_ex((s16)(x + 0x24), (s16)(y + 0x12), 9, machine, 0, (s16)player, 0, 0.87f, 0.87f, 6.0f);
    sel_disp_grades_row(x + 0x10, y + 0x2A, machine, (s16)player);

    font_print_reset();
    font_print_set_align(10);
    font_print_set_font(4);
    font_print_set_gap(-4.0f, 0.0f);
    font_print_set_z(10.0f);
    help_x = col * 0x12D;
    help_y = row * 0xC9 + 0xF2;
    font_print_set_pos((f32)(help_x + 0x138), (f32)help_y);
    font_print("    COLOR    OK");
    font_print_reset();
    font_print_set_align(10);
    font_print_set_z(1.0f);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_pos((f32)(help_x + 0xDA), (f32)help_y);
    font_print("\x83\xA1\x83\xAF" /* ΓΡ: left / right */);
    font_print_set_z(1.0f);
    font_print_set_pos((f32)(help_x + 0x122), (f32)help_y);
    font_print("\x83\x9F" /* Α: the A button */);
}

/* Draws bmp_9D image 0xA at (x, y). */
/* @orig main_rel 0x0013923C */
void sel_disp_panel_mark(s32 x, s32 y) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9D, 0x0A);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 300.0f;
    sprite_put(&sprite);
}

/* FontSprite.vertex_func of the graph area of sel_disp_balance_slider (FontSprite.vertex_param: the player):
 * draws the acceleration graph of the player's machine and setting into the sprite's rectangle (in a
 * linked game that is not the host, the machine and setting of player 0 of the link). */
/* @orig main_rel 0x001392E0 */
void sel_accel_graph_vertex_func(FontSprite* sprite, FontVertex* vertices) {
    s32 player;
    s16 machine;
    f32 t;
    s8 link_machine;
    s8 link_color;

    player = (s32)sprite->vertex_param;
    t = (f32)g_race_setup.slider[player] / 100.0f;
    machine = g_race_setup.players[player].machine;
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && !ax_link_is_host()) {
        ax_link_get_machine(0, &link_machine, &link_color);
        t = (f32)g_race_setup.slider[0] / 100.0f;
        machine = link_machine;
    }
    sel_disp_accel_graph((s32)vertices[0].x, (s32)vertices[0].y, (s32)(vertices[3].x - vertices[0].x),
                         (s32)(vertices[3].y - vertices[0].y), machine, (s16)player, t);
}

/* Steps of the simulated start of sel_disp_accel_graph and the vertices it draws (a column every 10
 * steps and at the last one). */
#define SEL_GRAPH_STEPS 750
#define SEL_GRAPH_VTX_NUM 0x98

/* Draws the acceleration graph of a machine with the balance setting t (0..1) in the rectangle (x, y, w, h):
 * the start of a race is simulated (stcoli.c 0x22B10 / 0x229EC) for SEL_GRAPH_STEPS steps and the throttle
 * level drawn as a triangle strip of columns, its colours running yellow / cyan (red / blue from left to right
 * once the player has decided). */
/* Called by sel_accel_graph_vertex_func. */
/* @orig main_rel 0x00139440 */
void sel_disp_accel_graph(s32 x, s32 y, s32 w, s32 h, s16 machine, s16 player, f32 t) {
    GXColor yellow = {0xEB, 0xEB, 0x14, 0xFF};
    GXColor cyan = {0x13, 0xEB, 0xEB, 0xFF};
    GXColor red = {0xEB, 0x14, 0x14, 0xFF};
    GXColor blue = {0x14, 0x14, 0xEB, 0xFF};
    s16 xs[SEL_GRAPH_VTX_NUM];
    s16 ys[SEL_GRAPH_VTX_NUM];
    GXColor colors[SEL_GRAPH_VTX_NUM];
    CarParam param;
    CustomMachine* machines;
    GXColor color;
    f32 level = 0.0f;
    f32 speed = 0.0f;
    f32 u;
    f32 frac;
    s32 decided;
    s32 frame;
    s32 bottom;
    s32 col_x;
    s32 n;
    s32 i;
    s16 p;

    /* With RACE_SETUP_FLAG_AX the decided state and the event of player 0 are read. */
    p = player;
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        p = 0;
    }
    decided = sel_player_is_decided(p);
    /* The parameters: a standard machine's, the base machine's for the player's custom machine without
     * parts, or sel_get_custom_machine_param's for one with parts; then the balance t is applied. */
    if (machine < SEL_MACHINE_NUM) {
        mem_copy_fast(&param, &g_sel_machine_params[machine], sizeof(CarParam));
    } else {
        machines = game_get_custom_machines();
        if (!(machines[player].flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            machines = game_get_custom_machines();
            mem_copy_fast(&param, &g_sel_machine_params[machines[player].base_machine], sizeof(CarParam));
        } else {
            sel_get_custom_machine_param(player, &param);
        }
    }
    coli_car_param_apply_slider(&param, t);

    bottom = y + h;
    n = 0;
    /* Steps 0, 10, 20 .. 740 and the last step (749) each add a column of two vertices: one at y + h and one
     * at y + h - h * level / 6, at x + i * w / SEL_GRAPH_STEPS. */
    for (i = 0; i < SEL_GRAPH_STEPS; i++) {
        frame = g_frame_counter;
        coli_car_param_simulate(&param, &level, &speed);
        if (i % 10 == 0 || i == SEL_GRAPH_STEPS - 1) {
            /* The colour's phase u changes with the step and with g_frame_counter (it repeats every 220
             * counts). Red / blue once the player has decided and more than i / 50 counts have passed since
             * the player's event, or the event is RACE_SETUP_EVENT_SETTINGS; yellow / cyan otherwise. */
            u = 1.0f + 0.5f * ((f32)i / 750.0f) - (f32)(frame % 220) / 220.0f;
            frac = u - (f32)(s32)u;
            if (decided != 0 && ((u32)(frame - g_race_setup.event_frame[p]) > (u32)(i / 50) ||
                                 g_race_setup.event[p] == RACE_SETUP_EVENT_SETTINGS)) {
                if (frac < 0.5f) {
                    color = font_color_lerp(&red, &blue, 1.0f - 2.0f * frac);
                } else {
                    color = font_color_lerp(&blue, &red, 1.0f - (2.0f * frac - 1.0f));
                }
            } else {
                if (frac < 0.5f) {
                    color = font_color_lerp(&yellow, &cyan, 1.0f - 2.0f * frac);
                } else {
                    color = font_color_lerp(&cyan, &yellow, 1.0f - (2.0f * frac - 1.0f));
                }
            }
            color.a = 0xA0;
            col_x = x + (i * w) / SEL_GRAPH_STEPS;
            colors[n] = color;
            xs[n] = (s16)col_x;
            ys[n] = (s16)bottom;
            colors[n + 1] = color;
            xs[n + 1] = (s16)col_x;
            ys[n + 1] = (s16)(s32)((f32)bottom - (f32)h * level / 6.0f);
            n += 2;
        }
    }

    /* The 152 vertices (SEL_GRAPH_VTX_NUM) as one triangle strip, alpha blended. */
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    draw2d_begin();
    draw2d_triangle_strip(xs, ys, colors, SEL_GRAPH_VTX_NUM);
    draw2d_end();

    /* back to the usual sprite state */
    gxutil_nop();
    gxutil_set_vtx_desc_direct(0x2200);
    gxutil_set_num_chans(0);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_C1);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_A0, GX_CA_TEXA, GX_CA_A1);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_enable_fog(0);
    gxutil_set_cull_mode(GX_CULL_BACK);
}

/* Whether a player has decided on the machine set-up screen (RACE_SETUP_EVENT_SETUP_DECIDED with argument 1 sets
 * it; RACE_SETUP_EVENT_SETUP_BACK or _SETTINGS with argument 0 clears it, so does an empty event frame). */
/* @orig main_rel 0x00139A3C */
s32 sel_player_is_decided(s16 player) {
    if (g_race_setup.event_frame[player] == 0) {
        s_sel_player_decided[player] = 0;
    }
    if (g_race_setup.event[player] == RACE_SETUP_EVENT_SETUP_DECIDED && g_race_setup.event_arg[player] != 0) {
        s_sel_player_decided[player] = 1;
    } else if ((g_race_setup.event[player] == RACE_SETUP_EVENT_SETUP_BACK ||
                g_race_setup.event[player] == RACE_SETUP_EVENT_SETTINGS) &&
               g_race_setup.event_arg[player] == 0) {
        s_sel_player_decided[player] = 0;
    }
    return s_sel_player_decided[player];
}

/* In a linked game (RACE_SETUP_FLAG_AX): renders the machines of the other linked players into
 * arg's views 1.. (140 x 100, fovy 30, main_rel 0x131C08 draws them) and shows them in a row at the
 * bottom (y 294). */
/* @orig main_rel 0x00139AEC */
void sel_disp_link_machine_views(SelMachineViewArg* arg) {
    FontSprite sprite;
    CarView* view;
    s16 i;
    s16 n;

    sprite = g_font_sprite_default;
    arg->pos.x = 0.5f;
    arg->pos.y = -4.5f;
    arg->pos.z = -17.5f;
    arg->look_at.x = 0.5f;
    arg->look_at.y = 0.0f;
    arg->look_at.z = 0.0f;

    sprite = g_font_sprite_default;
    sprite.x = 420.0f;
    sprite.y = 240.0f;
    sprite.z = 180.0f;
    sprite.flags = 10;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x *= 2.0f;
        sprite.scale_y *= 2.0f;
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        return;
    }
    sprite.scale_x *= 0.6f;
    sprite.scale_y *= 0.72f;
    sprite.scale_x *= 1.2f;
    sprite.scale_y *= 1.2f;
    sprite.y = 294.0f;
    view = &arg->views[1];
    n = 1;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (!ax_link_player_present((u8)i) || i == ax_link_get_own_player()) {
            continue;
        }
        sprite.x = (f32)((n - 1) * 0x57 + 0x42);
        car_view_init(view, 0x8C, 0x64);
        view->fovy = 30.0f;
        arg->link_player = i;
        car_view_render_sprite(view, &sprite, sel_machine_view_draw, arg);
        view++;
        n++;
    }
}

/* Renders the machine of arg's player (in a linked game the own player of the link) into arg's first
 * view (560 x 400, fovy 30, main_rel 0x131C08) and shows it at (420, 240 + g_sel_machine_view_y). */
/* @orig main_rel 0x00139D60 */
void sel_disp_machine_view(SelMachineViewArg* arg) {
    FontSprite sprite;
    s16 machine;
    s32 y;

    machine = g_race_setup.players[arg->player].machine;
    arg->pos.x = 0.5f;
    arg->pos.y = -4.5f;
    arg->pos.z = -17.5f;
    arg->look_at.x = 0.5f;
    arg->look_at.y = 0.0f;
    arg->look_at.z = 0.0f;

    sprite = g_font_sprite_default;
    sprite.x = 420.0f;
    if (machine < SEL_MACHINE_NUM) {
        y = g_sel_machine_view_y[machine] + 0xF0;
    } else {
        y = 0xF0;
    }
    sprite.flags = 10;
    sprite.z = 180.0f;
    sprite.y = (f32)y;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x *= 2.0f;
        sprite.scale_y *= 2.0f;
    }
    arg->link_player = ax_link_get_own_player();
    car_view_init(arg->views, 0x230, 0x190);
    arg->views->fovy = 30.0f;
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        arg->link_player = ax_link_get_own_player();
    }
    car_view_render_sprite(arg->views, &sprite, sel_machine_view_draw, arg);
}

/* Renders arg's player's car (main_rel 0x131B90) into arg's first second-set view (640 x 396, fovy 30)
 * and shows it at (442, 200). */
/* @orig main_rel 0x00139F18 */
void sel_disp_car_view(SelMachineViewArg* arg) {
    FontSprite sprite;

    arg->pos.x = 0.0f;
    arg->pos.y = 0.5f;
    arg->pos.z = -2.9f;
    arg->look_at.x = 0.0f;
    arg->look_at.y = 0.5f;
    arg->look_at.z = 0.0f;

    sprite = g_font_sprite_default;
    sprite.x = 442.0f;
    sprite.y = 200.0f;
    sprite.z = 10.0f;
    sprite.flags = 10;
    if (g_sel_half_size_views != 0) {
        sprite.scale_x *= 2.0f;
        sprite.scale_y *= 2.0f;
    }
    car_view_init(arg->views2, 0x280, 0x18C);
    arg->views2->fovy = 30.0f;
    car_view_render_sprite(arg->views2, &sprite, sel_pilot_view_draw, arg);
}

/* Renders the machine of every player with one into arg's views in turn (416 x 192, fovy 30,
 * main_rel 0x131C08; a model offset per machine) and shows them in a column at x 312 (y 140, 341, ...). */
/* @orig main_rel 0x0013A038 */
void sel_disp_machine_views(SelMachineViewArg* arg) {
    FontSprite sprite;
    CarView* view;
    s32 y;
    s32 i;

    arg->pos.x = 0.0f;
    arg->pos.y = -4.2f;
    arg->pos.z = -17.0f;
    arg->look_at.x = 0.0f;
    arg->look_at.z = 0.0f;
    view = arg->views;
    y = 0x8C;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_race_setup.players[i].machine == -1) {
            continue;
        }
        arg->player = i;
        if (g_race_setup.players[i].machine == 0x20) {
            arg->look_at.y = 3.48f;
        } else if (g_race_setup.players[i].machine == 0x27) {
            arg->look_at.y = 3.12f;
        } else {
            arg->look_at.y = 2.2f;
        }
        sprite = g_font_sprite_default;
        sprite.x = 312.0f;
        sprite.y = (f32)y;
        sprite.z = 161.0f;
        sprite.flags = 10;
        if (g_sel_half_size_views != 0) {
            sprite.scale_x *= 2.0f;
            sprite.scale_y *= 2.0f;
        }
        sprite.scale_x *= 1.18229163f;
        sprite.scale_y *= 1.18229163f;
        car_view_init(view, 0x1A0, 0xC0);
        view->fovy = 30.0f;
        car_view_render_sprite(view, &sprite, sel_machine_view_draw, arg);
        y += 0xC9;
        view++;
    }
}

/* sel_disp_machine_views for the four views (160 x 120 each, in the quarter of the player's slot). */
/* @orig main_rel 0x0013A21C */
void sel_disp_machine_views_multi(SelMachineViewArg* arg) {
    FontSprite sprite;
    CarView* view;
    s16 machine;
    u8 slot;
    s32 i;

    arg->pos.x = 0.6f;
    arg->pos.y = -1.3f;
    arg->pos.z = -16.0f;
    arg->look_at.x = 0.2f;
    arg->look_at.z = 0.0f;
    view = arg->views;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = g_race_setup.players[i].machine;
        slot = sel_get_player_slot((u8)i);
        if (machine == -1) {
            continue;
        }
        arg->player = i;
        if (machine == 0x20) {
            arg->look_at.y = 1.12f;
        } else if (machine == 0x27) {
            arg->look_at.y = 0.6f;
        } else if (machine == 0x1D) {
            arg->look_at.y = 0.12f;
        } else {
            arg->look_at.y = 0.0f;
        }
        sprite = g_font_sprite_default;
        sprite.flags = 10;
        sprite.x = (f32)(slot % 2 * 0x12D + 0xE3);
        sprite.y = (f32)(slot / 2 * 0xCA + 0xB0);
        sprite.z = 161.0f;
        if (g_sel_half_size_views != 0) {
            sprite.scale_x *= 2.0f;
            sprite.scale_y *= 2.0f;
        }
        sprite.scale_x *= 1.1f;
        sprite.scale_y *= 1.1f;
        car_view_init(view, 0xA0, 0x78);
        view->fovy = 30.0f;
        car_view_render_sprite(view, &sprite, sel_machine_view_draw, arg);
        view++;
    }
}

/* Renders the car of every player with a machine into arg's second-set views in turn (416 x 192, fovy 30,
 * main_rel 0x131B90) and shows them in a column at x 406 (y 156, 357, ...; 16 higher for machine 0x21). */
/* @orig main_rel 0x0013A460 */
void sel_disp_car_views(SelMachineViewArg* arg) {
    FontSprite sprite;
    CarView* view;
    s16 machine;
    s32 y;
    s32 i;

    arg->pos.x = 0.2f;
    arg->pos.y = 0.5f;
    arg->pos.z = -2.5f;
    arg->look_at.x = 0.45f;
    arg->look_at.y = 0.6f;
    arg->look_at.z = 0.0f;
    view = arg->views2;
    y = 0x9C;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = g_race_setup.players[i].machine;
        if (machine == -1) {
            continue;
        }
        arg->player = i;
        sprite = g_font_sprite_default;
        sprite.z = 160.0f;
        sprite.x = 406.0f;
        sprite.y = (f32)y;
        sprite.flags = 10;
        if (g_sel_half_size_views != 0) {
            sprite.scale_x *= 2.0f;
            sprite.scale_y *= 2.0f;
        }
        sprite.scale_x *= 1.01923072f;
        sprite.scale_y *= 1.01923072f;
        if (machine == 0x21) {
            sprite.y -= 16.0f;
        }
        car_view_init(view, 0x1A0, 0xC0);
        view->fovy = 30.0f;
        car_view_render_sprite(view, &sprite, sel_pilot_view_draw, arg);
        y += 0xC9;
        view++;
    }
}

/* sel_disp_car_views for the four views (160 x 140 each, in the quarter of the player's slot). */
/* @orig main_rel 0x0013A654 */
void sel_disp_car_views_multi(SelMachineViewArg* arg) {
    FontSprite sprite;
    CarView* view;
    s16 machine;
    u8 slot;
    s32 i;

    arg->pos.x = 0.0f;
    arg->pos.y = 0.62f;
    arg->pos.z = -2.64f;
    arg->look_at.x = 0.03f;
    arg->look_at.y = 0.64f;
    arg->look_at.z = 0.0f;
    view = arg->views2;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = g_race_setup.players[i].machine;
        slot = sel_get_player_slot((u8)i);
        if (machine == -1) {
            continue;
        }
        arg->player = i;
        sprite = g_font_sprite_default;
        sprite.flags = 10;
        sprite.x = (f32)(slot % 2 * 0x12C + 0xE0);
        sprite.y = (f32)(slot / 2 * 0xC8 + 0xB0);
        sprite.z = 160.0f;
        if (g_sel_half_size_views != 0) {
            sprite.scale_x *= 2.0f;
            sprite.scale_y *= 2.0f;
        }
        sprite.scale_x *= 1.08571434f;
        sprite.scale_y *= 1.08571434f;
        car_view_init(view, 0xA0, 0x8C);
        view->fovy = 30.0f;
        car_view_render_sprite(view, &sprite, sel_pilot_view_draw, arg);
        view++;
    }
}

/* Writes the pilot name of a machine at (x, y) ("?????" with unknown == 1). */
/* @orig main_rel 0x0013A848 */
void sel_disp_pilot_name(s16 x, s16 y, s32 align, s16 machine, s32 unknown, f32 scale_x, f32 scale_y) {
    font_print_reset();
    font_print_set_font(8);
    font_print_add_flags(0x80010000);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_set_z(6.0f);
    font_print_set_align(align);
    font_print_set_gap(1.0f, 0.0f);
    font_print_set_scale(scale_x, scale_y);
    font_print_set_space_scale(0.5f);
    font_print_set_pos((f32)x, (f32)y);
    if (unknown == 1) {
        font_print("?????");
    } else {
        font_print(g_pilot_names[sel_machine_get_model(machine)]);
    }
}

/* sel_disp_pilot_name_jp without a width limit. */
/* @orig main_rel 0x0013A994 */
void sel_disp_pilot_name_jp_nolimit(s16 x, s16 y, s32 align, s16 machine, s16 language, s32 unknown, f32 scale_x,
                                    f32 scale_y) {
    sel_disp_pilot_name_jp(x, y, align, machine, language, unknown, -1, scale_x, scale_y);
}

/* Writes the Japanese pilot name of a machine at (x, y) (nothing for language 0): "???????" with
 * unknown; with width != -1 squeezed into that width. */
/* @orig main_rel 0x0013A9B8 */
void sel_disp_pilot_name_jp(s16 x, s16 y, s32 align, s16 machine, s16 language, s32 unknown, s32 width, f32 scale_x,
                            f32 scale_y) {
    if (language == 0) {
        return;
    }
    font_print_reset();
    font_print_set_color((GXColor){0xB7, 0xCE, 0xEA, 0xFF});
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_set_z(6.0f);
    font_print_set_align(align);
    font_print_set_scale(scale_x, scale_y);
    font_print_set_space_scale(0.5f);
    font_print_set_pos((f32)x, (f32)y);
    if (width != -1) {
        if (unknown != 0) {
            font_printf_fit_width("???????\n", (f32)width);
        } else {
            font_printf_fit_width("%s\n", (f32)width, g_pilot_names_jp[sel_machine_get_model(machine)]);
        }
    } else {
        if (unknown != 0) {
            font_printf("???????\n");
        } else {
            font_printf("%s\n", g_pilot_names_jp[sel_machine_get_model(machine)]);
        }
    }
}

/* Draws the help bar at the bottom of the selection screens (bmp_sel image 2) and, unless the memory
 * card is busy, one button glyph and label per SEL_HELP_* bit of buttons, centred (a first pass
 * measures the width). */
/* @orig main_rel 0x0013ABA8 */
void sel_disp_help(u32 buttons) {
    s32 spacing[SEL_LANG_NUM] = {6, 10, 10, 10, 10, 10};
    s32 sizes[SEL_LANG_NUM] = {14, 15, 15, 15, 15, 15};
    FontSprite sprite;
    s32 total = 0;
    s32 pass;
    s32 size;
    s32 left;
    s32 x;
    u32 mask;
    u8 bit;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9A, 0x02);
    sprite.x = 0.0f;
    sprite.y = 415.0f;
    sprite.z = 140.0f;
    sprite_put(&sprite);
    if (memcard_get_busy() != 0) {
        return;
    }

    font_print_reset();
    font_print_set_align(8);
    font_print_set_space_scale(0.5f);
    font_print_add_flags(0x80000000);
    for (pass = 0; pass <= 1; pass++) {
        size = sizes[g_language];
        left = 320 - total / 2;
        mask = buttons;
        x = 0;
        bit = (u8)ppc_cntlzw(buttons);
        while (mask != 0) {
            /* the glyphs are the font's button characters (Shift-JIS Greek letters) */
            switch (bit) {
                case 4: /* Enter */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\x9F" /* Α */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_ENTER, g_language));
                    break;
                case 1: /* Cancel */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xA0" /* Β */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_CANCEL, g_language));
                    break;
                case 0: /* Change Color */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xA1\x83\xAF" /* ΓΡ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size,
                                            sel_get_label(SEL_LABEL_CHANGE_COLOR, g_language));
                    break;
                case 8: /* Load Ghost */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xB2" /* Υ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size,
                                            sel_get_label(SEL_LABEL_LOAD_GHOST, g_language));
                    break;
                case 9: /* Select Ghost */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xB4" /* Χ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size,
                                            sel_get_label(SEL_LABEL_SELECT_GHOST, g_language));
                    break;
                case 2: /* Return */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xA0" /* Β */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_RETURN, g_language));
                    break;
                case 5: /* Pen size */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xA4" /* Ζ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_PEN_SIZE, g_language));
                    break;
                case 6: /* Rotate */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xAD\x83\xB5\x83\xD0" /* ΟΨσ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_ROTATE, g_language));
                    break;
                case 7: /* Invert */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xAD\x83\xB5" /* ΟΨ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_INVERT, g_language));
                    break;
                case 10: /* Help */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xB0" /* Σ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_HELP, g_language));
                    break;
                case 3: /* Delete */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xA0" /* Β */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_DELETE, g_language));
                    break;
                case 11: /* Save */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xB2" /* Υ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_SAVE, g_language));
                    break;
                case 12: /* Load Garage */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xB2" /* Υ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size,
                                            sel_get_label(SEL_LABEL_LOAD_GARAGE, g_language));
                    break;
                case 13: /* Select slot */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xA1\x83\xAF" /* ΓΡ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size,
                                            sel_get_label(SEL_LABEL_SELECT_SLOT, g_language));
                    break;
                case 14: /* Peel off */
                    x += sel_disp_help_text(pass, left + x, 0x1B7, 0x15, "\x83\xB4" /* Χ */);
                    x += sel_disp_help_text(pass, left + x, 0x1B7, size, sel_get_label(SEL_LABEL_PEEL_OFF, g_language));
                    break;
            }
            mask &= ~(0x80000000u >> bit);
            bit = (u8)ppc_cntlzw(mask);
            x += spacing[g_language];
        }
        x -= spacing[g_language];
        if (pass == 0) {
            total = x;
        }
    }
}

/* Sets the text size for a help bar entry (size / 24) and, with draw, writes text at (x, y); returns
 * the width of the text. */
/* @orig main_rel 0x0013B24C */
s32 sel_disp_help_text(s32 draw, s32 x, s32 y, s32 size, const char* text) {
    font_print_set_scale((f32)size / 24.0f, (f32)size / 24.0f);
    if (draw != 0) {
        font_print_set_pos((f32)x, (f32)y);
        font_print(text);
    }
    return (s32)font_get_text_width(text);
}

/* The button icons of sel_disp_help_icons (bit n of its mask counted from the top bit). */
#define SEL_HELP_ICON_STICK 0      /* the control stick, tilting in turn */
#define SEL_HELP_ICON_STICK_LR_A 1 /* the stick tilting left and right */
#define SEL_HELP_ICON_STICK_LR_B 2
#define SEL_HELP_ICON_PAD_LR_A 3 /* the +control pad left and right, blinking in turn */
#define SEL_HELP_ICON_PAD_LR_B 4
#define SEL_HELP_ICON_ERASE 5      /* caption "erase" */
#define SEL_HELP_ICON_NO_CAPTION 6 /* two glyphs, no caption */
#define SEL_HELP_ICON_SKIP 7       /* caption "skip" */
#define SEL_HELP_ICON_CONFIRM 8    /* caption "confirm" */
#define SEL_HELP_ICON_NUM 9

/* Draws the help bar (bmp_sel image 2, with alt bmp_9E image 2) and, while g_race_setup.help_icons_on is set,
 * one animated button icon (sel_disp_help_icon) and caption per bit of buttons (SEL_HELP_ICON_*,
 * counted from the top bit), centred (a first pass measures the width). The captions are the Japanese
 * ones. */
/* @orig main_rel 0x0013B328 */
void sel_disp_help_icons(u32 buttons, s32 alt) {
    FontSprite sprite;
    const char* text;
    s32 total = 0;
    s32 pass;
    s32 left;
    s32 x;
    u32 mask;
    u8 bit;

    sprite = g_font_sprite_default;
    sprite.id = (alt != 0) ? BITMAP_ID(0x9E, 0x02) : BITMAP_ID(0x9A, 0x02);
    sprite.x = 0.0f;
    sprite.y = 415.0f;
    sprite.z = 140.0f;
    sprite_put(&sprite);
    if (g_race_setup.help_icons_on == 0) {
        return;
    }

    font_print_reset();
    font_print_set_space_scale(0.5f);
    for (pass = 0; pass <= 1; pass++) {
        left = 320 - total / 2;
        mask = buttons;
        x = 0;
        bit = (u8)ppc_cntlzw(buttons);
        while (mask != 0) {
            /* clang-format off */
            /* .rodata 0x8C4C */
            const char* captions[SEL_HELP_ICON_NUM] = {
                " \x95\xB6\x8E\x9A\x91I\x91\xF0" /* 文字選択 */,
                " \x91I\x91\xF0" /* 選択 */,
                " \x83Z\x83" "b\x83" "e\x83" "B\x83\x93\x83O" /* セッティング */,
                " \x90" "F\x91\xD6\x82\xA6" /* 色替え */,
                " \x83S\x81[\x83X\x83g\x91I\x91\xF0" /* ゴースト選択 */,
                " \x8F\xC1\x82\xB7" /* 消す */,
                "",
                " \x83X\x83L\x83" "b\x83v" /* スキップ */,
                " \x8C\x88\x92\xE8" /* 決定 */,
            };
            /* clang-format on */

            x += sel_disp_help_icon(pass, left + x, 0x1AC, bit);
            if (bit != SEL_HELP_ICON_NO_CAPTION) {
                text = captions[bit];
                font_print_set_scale(0.583333313f, 0.583333313f);
                if (pass != 0) {
                    font_print_set_pos((f32)(left + x), 432.0f);
                    font_print(text);
                }
                x += (s32)font_get_text_width(text);
                x += 0x18;
            }
            mask &= ~(0x80000000u >> bit);
            bit = (u8)ppc_cntlzw(mask);
        }
        if (pass == 0) {
            total = x - 0x18;
        }
    }
}

/* Draws button icon `icon` (SEL_HELP_ICON_*) of the help bar at (x, y) when draw is set (a frame, bmp_9E
 * image 9 or 0x11, and the animated parts: the stick and arrows of bmp_9E images 0x12 / 0xB, the blinking
 * pad halves of image 0x10, ...); returns the width it takes. */
/* @orig main_rel 0x0013B548 */
s32 sel_disp_help_icon(s32 draw, s32 x, s32 y, u8 icon) {
    GXColor blink_a = {0x00, 0x00, 0x00, 0x00};
    GXColor blink_b = {0x00, 0x00, 0x00, 0x00};
    FontSprite sprite;
    s32 width = 0;
    u32 t;
    u32 phase_frame;
    s32 phase;
    s32 left = 0;  /* how far the left arrow has lit up */
    s32 right = 0; /* the right one */
    s32 stick_v = 9;
    u32 step;

    /* With draw == 0 nothing is drawn; only the width below is returned. */
    if (draw != 0) {
        /* The frame: image 9 for icons 0..4 and 6, image 0x11 for icons 5, 7 and 8. */
        sprite = g_font_sprite_default;
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.z = 13.0f;
        if (icon == 6 || icon < 5) {
            sprite.id = BITMAP_ID(0x9E, 0x09);
            sprite_put(&sprite);
        } else if (icon < 9) {
            sprite.id = BITMAP_ID(0x9E, 0x11);
            sprite_put(&sprite);
        }

        /* blink_a is white while g_frame_counter % 60 < 30 and blink_b the rest of the time (color_add of the
         * blinking parts). */
        t = (u32)g_frame_counter % 60;
        if (t < 30) {
            blink_a = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        }
        if (!(t < 30)) {
            blink_b = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        }
        switch (icon) {
            case SEL_HELP_ICON_STICK:
                /* the stick tilts left, right, up, down in turn (60 frames each) */
                phase_frame = (u32)g_frame_counter % 240;
                phase = (s32)phase_frame / 60;
                step = t / 3;
                switch (phase) {
                    case 0:
                        left = (step < 11) ? (s32)step : 11;
                        break;
                    case 1:
                        right = (step < 11) ? (s32)step : 11;
                        break;
                    case 2:
                        stick_v = 9 - ((step < 9) ? (s32)step : 9);
                        break;
                    case 3:
                        stick_v = ((step < 9) ? (s32)step : 9) + 10;
                        break;
                }
                /* The stick and both arrows, each put a second time in white (color_add) for a part: 10 rows
                 * of the stick from row stick_v, the first left / right rows of the arrows. */
                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(0x9E, 0x12);
                sprite.x = (f32)(15.5 + (f64)x);
                sprite.y = (f32)(y - 2);
                sprite.z = 9.0f;
                sprite_put(&sprite);
                sprite_set_sub_image(&sprite, sprite.id, 0, (s16)stick_v, (s16)bitmap_get_width(sprite.id), 10);
                sprite.z = 7.0f;
                sprite.y = sprite.y + (f32)stick_v;
                sprite.color_add = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                sprite_put(&sprite);

                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(0x9E, 0x0B);
                sprite.x = (f32)(x - 8);
                sprite.y = (f32)y;
                sprite.z = 9.0f;
                sprite_put(&sprite);
                sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, (s16)left);
                sprite.z = 7.0f;
                sprite.color_add = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                sprite_put(&sprite);

                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(0x9E, 0x0B);
                sprite.x = (f32)(x + 0x25);
                sprite.y = (f32)y;
                sprite.z = 9.0f;
                sprite.flags = SPRITE_FLAG_FLIP_U;
                sprite_put(&sprite);
                sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, (s16)right);
                sprite.z = 7.0f;
                sprite.color_add = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                sprite_put(&sprite);
                break;
            case SEL_HELP_ICON_STICK_LR_A:
            case SEL_HELP_ICON_STICK_LR_B:
                /* the arrows light up left, then right (60 frames each) */
                phase_frame = (u32)g_frame_counter % 120;
                phase = (s32)phase_frame / 60;
                step = t / 3;
                switch (phase) {
                    case 0:
                        left = (step < 11) ? (s32)step : 11;
                        break;
                    case 1:
                        right = (step < 11) ? (s32)step : 11;
                        break;
                }
                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(0x9E, 0x0B);
                sprite.x = (f32)(x - 8);
                sprite.y = (f32)y;
                sprite.z = 9.0f;
                sprite_put(&sprite);
                sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, (s16)left);
                sprite.z = 7.0f;
                sprite.color_add = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                sprite_put(&sprite);

                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(0x9E, 0x0B);
                sprite.x = (f32)(x + 0x25);
                sprite.y = (f32)y;
                sprite.z = 9.0f;
                sprite.flags = SPRITE_FLAG_FLIP_U;
                sprite_put(&sprite);
                sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, (s16)right);
                sprite.z = 7.0f;
                sprite.color_add = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
                sprite_put(&sprite);
                break;
            case SEL_HELP_ICON_PAD_LR_A:
            case SEL_HELP_ICON_PAD_LR_B:
                /* Image 0x10 at x + 6 and again at x + 0x18 mirrored (SPRITE_FLAG_FLIP_U), white by turns with
                 * blink_a and blink_b. */
                sprite = g_font_sprite_default;
                sprite.x = (f32)(x + 6);
                sprite.y = (f32)(y + 6);
                sprite.z = 9.0f;
                sprite.id = BITMAP_ID(0x9E, 0x10);
                sprite.color_add = blink_a;
                sprite_put(&sprite);

                sprite = g_font_sprite_default;
                sprite.x = (f32)(x + 0x18);
                sprite.y = (f32)(y + 6);
                sprite.z = 9.0f;
                sprite.id = BITMAP_ID(0x9E, 0x10);
                sprite.flags = SPRITE_FLAG_FLIP_U;
                sprite.color_add = blink_b;
                sprite_put(&sprite);
                break;
            /* NO_CAPTION, ERASE, SKIP and CONFIRM: their images (7, 8, 6) blink white with blink_a. */
            case SEL_HELP_ICON_NO_CAPTION:
                sprite = g_font_sprite_default;
                sprite.x = (f32)(16.5 + (f64)x);
                sprite.y = (f32)(y + 9);
                sprite.z = 9.0f;
                sprite.id = BITMAP_ID(0x9E, 0x07);
                sprite.color_add = blink_a;
                sprite_put(&sprite);

                sprite = g_font_sprite_default;
                sprite.x = (f32)(x + 0x1B);
                sprite.y = (f32)(y + 9);
                sprite.z = 9.0f;
                sprite.id = BITMAP_ID(0x9E, 0x07);
                sprite.scale_x *= 0.5f;
                sprite.scale_y *= 0.5f;
                sprite.color_add = blink_a;
                sprite_put(&sprite);
                break;
            case SEL_HELP_ICON_ERASE:
                sprite = g_font_sprite_default;
                sprite.x = (f32)(x + 3);
                sprite.y = (f32)(y + 5);
                sprite.z = 9.0f;
                sprite.id = BITMAP_ID(0x9E, 0x08);
                sprite.color_add = blink_a;
                sprite_put(&sprite);
                break;
            case SEL_HELP_ICON_SKIP:
            case SEL_HELP_ICON_CONFIRM:
                sprite = g_font_sprite_default;
                sprite.x = (f32)(x + 0xE);
                sprite.y = (f32)(y + 1);
                sprite.z = 9.0f;
                sprite.id = BITMAP_ID(0x9E, 0x06);
                sprite.color_add = blink_a;
                sprite_put(&sprite);
                break;
        }
    }

    /* The width of each icon, also when nothing is drawn (0 for an icon past SEL_HELP_ICON_CONFIRM). */
    switch (icon) {
        case SEL_HELP_ICON_STICK:
        case SEL_HELP_ICON_STICK_LR_A:
        case SEL_HELP_ICON_STICK_LR_B:
            width = 0x2B;
            break;
        case SEL_HELP_ICON_PAD_LR_A:
        case SEL_HELP_ICON_PAD_LR_B:
            width = 0x23;
            break;
        case SEL_HELP_ICON_NO_CAPTION:
            width = 0x27;
            break;
        case SEL_HELP_ICON_ERASE:
        case SEL_HELP_ICON_SKIP:
        case SEL_HELP_ICON_CONFIRM:
            width = 0x18;
            break;
    }
    return width;
}

/* Dims the models drawn after it (multiplied colour black, alpha 0.75). */
/* @orig main_rel 0x0013C134 */
void sel_model_color_dim(void) { objput_set_color_mul(0.0f, 0.0f, 0.0f, 0.75f); }

/* Draws the models with their own colours again (undoes sel_model_color_dim). */
/* @orig main_rel 0x0013C16C */
void sel_model_color_reset(void) { objput_set_color_mul(1.0f, 1.0f, 1.0f, 1.0f); }

/* Story chapters with a hint in sel_mini_stage_disp (g_race_mode.kind 0..9). */
#define SEL_STORY_HINT_NUM 10

/* The event "SelS_MiniStageDisp" (sel_mini_stage_start; arg: the course, a u8): the selection background
 * and frame, the course preview in the screen effect window and the title bar. In story mode the hint of
 * the chapter (g_race_mode.kind) scrolls in the title bar, otherwise "The Next Course is ..." with the
 * course's name. */
/* @orig main_rel 0x0013C1A0 */
void sel_mini_stage_disp(void* arg) {
    u8* course = arg;
    FontSprite sprite;
    char text[0x100];
    f32 scale;
    u32 x0;
    u32 y0;
    u32 x1;
    u32 y1;
    s8 chapter;
    s32 language;

    sel_disp_bg_ex(1, 0);
    sel_disp_frame();
    if (g_game_mode == MD_STORY) {
        /* clang-format off */
        /* .rodata 0x8CB0: per chapter five times its hint (the index is chapter * 5 + g_language, so the
         * Japanese language reads the next chapter's).
         * port: a 51st entry; the original reads past the table (its own stack) for chapter 9 in
         * Japanese */
        const char* hints[SEL_STORY_HINT_NUM * 5 + 1] = {
            "", "", "", "", "",
#define SEL_HINT5(s) s, s, s, s, s
            SEL_HINT5("Relax and pick up all of the capsules on the course!"),
            SEL_HINT5("Dodge the boulders falling in your path! Use your booster wisely!"),
            SEL_HINT5("Make the most of the jumps along your route!"),
            SEL_HINT5("Restore your energy by making the rival machines crash!"),
            SEL_HINT5("Get the energy tanks along the course to slightly restore energy!"),
            SEL_HINT5("If you use the Drift Turn effectively, your speed won't drop!"),
            SEL_HINT5("Make sure you get the most out of the Pit Areas along the course!"),
            SEL_HINT5("Avoid Deathborn's attacks while dodging the land mines!"),
            SEL_HINT5("There's no guardrail! Use your Slide and Drift Turns wisely!"),
#undef SEL_HINT5
            "",
        };
        /* clang-format on */

        chapter = g_race_mode.kind;
        sprite = g_font_sprite_default;
        sprite.x = 167.0f;
        sprite.id = BITMAP_ID(0xBA, 0x16);
        sprite.y = 38.0f;
        sprite.z = 90.0f;
        sprite.flags = 10;
        sprite_put(&sprite);
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
        sel_disp_course_preview(*course, 0, 1);
        if (chapter == 2 || (u8)(chapter - 4) <= 1 || chapter == 6) {
            scale = 1.1f;
        } else {
            scale = 1.5f;
        }
        y1 = (u32)((f32)video_get_xfb_height() - 110.0f - 10.0f);
        x1 = (u32)(1.0f * (f32)video_get_fb_width());
        y0 = (u32)110.0f;
        x0 = (u32)(0.0f * (f32)video_get_fb_width());
        stage_draw_sel(1, 1, x0, y0, x1, y1, scale);
        sprintf(text, "%s", hints[chapter * 5 + g_language]);
        sel_disp_title_bar(text, g_race_setup.flags & RACE_SETUP_FLAG_AX);
    } else {
        sprite = g_font_sprite_default;
        sprite.x = 167.0f;
        sprite.id = BITMAP_ID(0x9A, 0x12);
        sprite.y = 38.0f;
        sprite.z = 90.0f;
        sprite.flags = 10;
        sprite_put(&sprite);
        sel_disp_help(SEL_HELP_ENTER);
        sel_disp_course_info(*course);
        y1 = (u32)(0.8f * (f32)video_get_xfb_height());
        x1 = (u32)(0.8f * (f32)video_get_fb_width());
        x0 = (u32)(0.1f * (f32)video_get_fb_width());
        stage_draw_sel(1, 1, x0, 0, x1, y1, 1.3f);
        language = g_language;
        sprintf(text, sel_get_label(SEL_LABEL_NEXT_COURSE, (s16)language), g_course_names[*course][language]);
        sel_disp_title_bar(text, g_race_setup.flags & RACE_SETUP_FLAG_AX);
    }
}

/* Draws the countdown (sel_timer_get), only with RACE_SETUP_FLAG_AX (bmp_9E image 0x18
 * and two pulsing digits; they turn red near the end, depending on the submode). */
/* Called by sel_machine_config_disp_link, sel_machine_config_disp_local, pilotpoint_garage_draw,
 * sel_mode_ax_disp, sel_course_disp, sel_car_map_ax_disp, sel_car_map_full_disp, sel_name_input_disp,
 * sel_challenger_standby_disp, sel_challenger_wait_disp and sel_card_all_disp. */
/* @orig main_rel 0x0013D02C */
void sel_disp_timer(void) {
    GXColor yellow;
    GXColor white;
    GXColor red;
    GXColor color;
    FontSprite sprite;
    s32 secs;
    s32 warn;
    u8 tens;
    u8 ones;
    f32 pulse;

    /* secs = frames left / 60 + 1, or 0 when the countdown is off (-1). */
    if (sel_timer_get() != -1) {
        secs = (u32)sel_timer_get() / 60 + 1;
    } else {
        secs = 0;
    }
    yellow = (GXColor){0xFF, 0xE6, 0x00, 0x00};
    white = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
    red = (GXColor){0xFF, 0x00, 0x00, 0x00};
    pulse = mathutil_sin((s16)(s32)(65536.0f * (f32)((sel_timer_get() % 60) % 120) / 120.0f));
    warn = 0;
    /* Only with RACE_SETUP_FLAG_AX; the two digits show 99 at most. */
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        return;
    }
    if (secs > 99) {
        tens = 9;
        ones = 9;
    } else {
        tens = secs / 10;
        ones = secs % 10;
    }
    /* The warning colour (red instead of yellow, pulsing towards white) when secs is below 10 in submodes
     * 16 and 24, below 6 in submodes 15, 18, 19 and 23, below 4 in submode 14. */
    switch (g_game_submode) {
        case 16:
        case 24:
            if (secs < 10) {
                warn = 1;
            }
            break;
        case 15:
        case 18:
        case 19:
        case 23:
            if (secs < 6) {
                warn = 1;
            }
            break;
        case 14:
            if (secs < 4) {
                warn = 1;
            }
            break;
    }
    if (warn != 0) {
        color = font_color_lerp(&red, &white, 1.0f - pulse);
    } else {
        color = font_color_lerp(&yellow, &white, 1.0f - pulse);
    }

    /* Image 0x18 of bmp_9E at (536, 10); then each digit twice at y 35, in font 0x25 in the pulsing colour
     * and in font 0x26 yellow at alpha 0.3 + 0.4 * pulse: the tens at x 561, the ones at x 599. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x18);
    sprite.x = 536.0f;
    sprite.y = 10.0f;
    sprite.z = 15.0f;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_pos(561.0f, 35.0f);
    font_print_set_align(9);
    font_print_set_font(0x25);
    font_print_set_color(color);
    font_print_set_z(13.0f);
    font_printf("%1d", tens);
    font_print_set_font(0x26);
    font_print_set_pos(561.0f, 35.0f);
    font_print_set_color(yellow);
    font_print_set_z(11.0f);
    pulse = 0.3f + 0.4f * pulse;
    font_print_set_alpha(pulse);
    font_printf("%1d", tens);

    font_print_reset();
    font_print_set_pos(599.0f, 35.0f);
    font_print_set_align(9);
    font_print_set_font(0x25);
    font_print_set_color(color);
    font_print_set_z(13.0f);
    font_printf("%1d", ones);
    font_print_set_font(0x26);
    font_print_set_pos(599.0f, 35.0f);
    font_print_set_color(yellow);
    font_print_set_z(11.0f);
    font_print_set_alpha(pulse);
    font_printf("%1d", ones);
}

/* The course screen of a course (sel_mini_stage_disp outside story mode): the alternative music mark,
 * the venue preview, the cup emblems, the course name and frame and the five courses of the cup (venue
 * pictures, bmp_A1 images 0, 0xE, 0x2F). The selected course is lit; after 40 frames of the scene
 * (game_get_state_frame) its four corner marks (bmp_A1 image 0xD) close in, it flashes from frame 60 to 75 and a
 * glow (bmp_A1 image 0xC) over it gets flatter from frame 190 until it is no longer drawn. Then the difficulty.
 * Only the alternative music mark and the preview while the memory card is busy. */
/* @orig main_rel 0x0013C5EC */
void sel_disp_course_info(u8 course) {
    FontSprite sprite;
    GXColor add;
    GXColor mul;
    s16 cup;
    s16 index = 0;
    s32 i;
    s32 x;
    s32 sel;
    s32 bright;
    s32 flash;
    s32 t;
    s16 id;
    u8 group;
    f32 fade;
    f32 grow;
    f32 v;

    /* The alternative music mark outside story mode, then the preview; nothing more while the memory card is
     * busy. */
    if (g_game_mode != MD_STORY) {
        sel_disp_bgm_alt(course);
    }
    sel_cup_find_course(course, &cup, &index);
    sel_disp_course_preview(course, 0, 0);
    if (memcard_get_busy() != 0) {
        return;
    }
    /* Cup emblems, course name and frame, then the five course slots from x 154, 82 apart. */
    sel_disp_cup_emblems(cup, 0x44, 0x78);
    sel_disp_course_name(course);
    sel_disp_course_frame(0x4D, 0x15C);
    for (i = 0, x = 0x9A; i < 5; i++, x += 0x52) {
        /* The selected slot pulses brighter (color_add 0..40, one sine period per 60 of g_frame_counter);
         * the others are darkened (color 0xA0). */
        add = (GXColor){0x00, 0x00, 0x00, 0x00};
        sel = (i == index);
        mul = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        if (sel) {
            bright =
                (s32)(40.0f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f))) *
                      0.5f);
            add.r = add.g = add.b = (u8)bright;
        }
        if (!sel) {
            mul.r = mul.g = mul.b = 0xA0;
        }
        if (i == index) {
            /* Corner marks at 40 + open around the slot; open is held at 40 before frame 40 of the scene and
             * falls to 0 after it; their alpha (fade) rises from 0 to 1 as open falls. */
            if (game_get_state_frame() >= 40) {
                v = s_sel_course_mark_open + 0.3f * (s_sel_course_mark_open - 41.0f);
                s_sel_course_mark_open = v;
                if (v < 0.0f) {
                    v = 0.0f;
                } else if (v > 40.0f) {
                    v = 40.0f;
                }
                s_sel_course_mark_open = v;
            } else {
                s_sel_course_mark_open = 40.0f;
            }
            /* bright: 255 * sin of (frame - 60) / 30 of a turn while the scene frame is 60..75, else 0; only
             * the glow below uses it. */
            if (game_get_state_frame() > 75) {
                flash = 0;
            } else {
                flash = game_get_state_frame() >= 60;
            }
            if (flash) {
                t = game_get_state_frame() - 60;
                bright = (s32)(255.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)(t % 30) / 30.0f)));
            } else {
                bright = 0;
            }
            /* The glow size is held at 1 before frame 190 of the scene and then falls towards 0.05 by half the
             * gap each time. */
            if (game_get_state_frame() >= 190) {
                v = s_sel_course_glow_size + 0.5f * (0.05f - s_sel_course_glow_size);
                s_sel_course_glow_size = v;
                if (v < 0.05f) {
                    v = 0.05f;
                } else if (v > 1.0f) {
                    v = 1.0f;
                }
                s_sel_course_glow_size = v;
            } else {
                s_sel_course_glow_size = 1.0f;
            }
            fade = (40.0f - s_sel_course_mark_open) / 40.0f;

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xA1, 0x0D);
            sprite.z = 35.0f;
            sprite.y = 366.0f - (40.0f + s_sel_course_mark_open);
            sprite.x = (f32)x - (40.0f + s_sel_course_mark_open);
            sprite.alpha = fade;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xA1, 0x0D);
            sprite.z = 35.0f;
            sprite.x = (f32)x + (40.0f + s_sel_course_mark_open);
            sprite.y = 366.0f - (40.0f + s_sel_course_mark_open);
            sprite.flags = SPRITE_FLAG_FLIP_U | 7;
            sprite.alpha = fade;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xA1, 0x0D);
            sprite.z = 35.0f;
            sprite.x = (f32)x - (40.0f + s_sel_course_mark_open);
            sprite.y = 366.0f + (40.0f + s_sel_course_mark_open);
            sprite.flags = SPRITE_FLAG_FLIP_V | 0xD;
            sprite.alpha = fade;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0xA1, 0x0D);
            sprite.z = 35.0f;
            sprite.x = (f32)x + (40.0f + s_sel_course_mark_open);
            sprite.y = 366.0f + (40.0f + s_sel_course_mark_open);
            sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 0xF;
            sprite.alpha = fade;
            sprite_put(&sprite);

            /* The glow, drawn while its size is above 0.06: x scale (2 - fade) / size, y scale
             * (2 - fade) * size, color_add 128 * (1 - size) + bright clamped to 0..255. */
            if (s_sel_course_glow_size > 0.060000002f) {
                sprite = g_font_sprite_default;
                grow = 2.0f - fade;
                sprite.id = BITMAP_ID(0xA1, 0x0C);
                sprite.y = 366.0f;
                sprite.x = (f32)x;
                sprite.z = 35.0f;
                sprite.scale_x *= grow / s_sel_course_glow_size;
                sprite.scale_y *= grow * s_sel_course_glow_size;
                sprite.flags = 10;
                sprite.alpha = fade;
                v = 128.0f * (1.0f - s_sel_course_glow_size) + (f32)bright;
                if (v < 0.0f) {
                    v = 0.0f;
                } else if (v > 255.0f) {
                    v = 255.0f;
                }
                sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = (u8)(s32)v;
                sprite_put(&sprite);
            }
        }

        /* The slot's pictures (images 0, 0xE, 0x2F); image 0 shows cell group - 1 of its 7 x 2 grid of 72 x 72
         * pixels for the course's venue group; with RaceSetup.cup 0 every slot uses RaceSetup.course. */
        id = sel_cup_get_course(cup, (s16)i);
        if (g_race_setup.cup == 0) {
            id = g_race_setup.course;
        }
        group = g_bg_venue_group[g_course_venue[id]];
        sprite = g_font_sprite_default;
        sprite.y = 366.0f;
        sprite.z = 60.0f;
        sprite.x = (f32)x;
        sprite.flags = 10;
        sprite.id = BITMAP_ID(0xA1, 0x00);
        sprite_grid_set(0, 0, 0x48, 0x48, 7, 2);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)((group - 1) % 7), (s16)((group - 1) / 7));
        sprite.color_add = add;
        sprite.color = mul;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xA1, 0x0E);
        sprite.y = 366.0f;
        sprite.x = (f32)x;
        sprite.z = 50.0f;
        sprite.color_add = add;
        sprite.flags = 10;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xA1, 0x2F);
        sprite.y = 366.0f;
        sprite.x = (f32)x;
        sprite.z = 40.0f;
        sprite.flags = 10;
        sprite_put(&sprite);
    }
    /* The difficulty, unless no course list holds the course (index -1). */
    if (index != -1) {
        sel_disp_course_difficulty(course);
    }
}

/* The four small marks drawn on a rail of sel_disp_rail from x (12, 4 pixels at (12, 0) of its image). */
static inline void sel_disp_rail_marks(const FontSprite* base, s32 x) {
    FontSprite sprite;

    sprite = *base;
    sprite.z -= 0.1f;
    sprite.x = (f32)x;
    sprite_set_sub_image(&sprite, base->id, 12, 0, 4, 4);
    sprite_put(&sprite);
    sprite.x += 9.0f;
    sprite_put(&sprite);
    sprite.x += 19.0f;
    sprite_put(&sprite);
    sprite.x += 9.0f;
    sprite_put(&sprite);
}

/* Draws a horizontal rail of width w at (x, y) from slices of bmp_97 image 8 (alt: bmp_9E image 1): the
 * two end caps, the middle repeated, and marks near both ends (and at x + 256 on rails wider than 350). */
/* @orig main_rel 0x0013D460 */
void sel_disp_rail(s32 x, s32 y, s32 w, s32 alt) {
    FontSprite base;
    FontSprite sprite;
    s32 right;
    s32 i;
    s32 x0;

    base = g_font_sprite_default;
    base.id = BITMAP_ID(0x97, 0x08);
    if (alt != 0) {
        base.id = BITMAP_ID(0x9E, 0x01);
    }
    base.z = 60.0f;
    base.y = (f32)y;

    sprite = base;
    sprite.x = (f32)x;
    sprite_set_sub_image(&sprite, base.id, 0, 0, 12, 4);
    sprite_put(&sprite);

    sprite = base;
    right = x + w;
    sprite.x = (f32)right;
    sprite_set_sub_image(&sprite, base.id, 0, 0, 12, 4);
    sprite.flags = SPRITE_FLAG_FLIP_U | 7;
    sprite_put(&sprite);

    for (i = 0; i < (w - 24) / bitmap_get_width(base.id); i++) {
        sprite = base;
        sprite.x = (f32)(x + i * bitmap_get_width(base.id) + 12);
        sprite_set_sub_image(&sprite, base.id, 0, 4, 16, 4);
        sprite_put(&sprite);
    }

    sprite = base;
    x0 = x + i * bitmap_get_width(base.id) + 12;
    sprite.x = (f32)x0;
    sprite_set_sub_image(&sprite, base.id, 0, 4, (s16)(s32)((f32)(right - 12) - (f32)x0), 4);
    sprite_put(&sprite);

    sel_disp_rail_marks(&base, x + 12);
    sel_disp_rail_marks(&base, right - 0x34);
    if (w > 350) {
        sel_disp_rail_marks(&base, x + 0x100);
    }
}

/* The backdrop of the memory card data screens (custom_memcard, the sel module's AX / magnetic card
 * screens): bmp_9E image 0x1C mirrored four times around the centre and the side pieces (images 0x1D,
 * 0x1E), cyan and translucent. */
/* @orig main_rel 0x0013DA0C */
void sel_disp_data_backdrop(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x1C);
    sprite.x = 320.0f;
    sprite.y = 172.0f;
    sprite.z = 300.0f;
    sprite.alpha = 0.3f;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.flags = 0xF;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_U | 0xD;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x1D);
    sprite.x = 44.0f;
    sprite.y = 172.0f;
    sprite.z = 200.0f;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.alpha = 0.3f;
    sprite.flags = 0xD;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | 5;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x1E);
    sprite.x = 596.0f;
    sprite.y = 172.0f;
    sprite.z = 200.0f;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.alpha = 0.3f;
    sprite.flags = 0xF;
    sprite_put(&sprite);
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite_put(&sprite);
}

/* The memory card slots at the bottom of the data screens: slot A (bmp_9E image 0xA) and slot B (image
 * 0xC, grey without a card; with a card a cyan glow, image 0x26, over it). */
/* @orig main_rel 0x0013DC54 */
void sel_disp_memcard_slots(void) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.x = 53.0f;
    sprite.id = BITMAP_ID(0x9E, 0x0A);
    sprite.y = 389.0f;
    sprite.z = 60.0f;
    sprite.flags = 10;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.x = 587.0f;
    sprite.y = 389.0f;
    sprite.z = 60.0f;
    if (memcard_has_card(1) == 0) {
        sprite.color = (GXColor){0x40, 0x40, 0x40, 0x00};
    }
    sprite.flags = 10;
    sprite.id = BITMAP_ID(0x9E, 0x0C);
    sprite_put(&sprite);
    if (memcard_has_card(1) != 0) {
        sprite.color = (GXColor){0xA0, 0xFF, 0xFF, 0x00};
        sprite.id = BITMAP_ID(0x9E, 0x26);
        sprite.alpha = 0.65f;
        sprite.z += 5.0f;
        sprite_put(&sprite);
    }
}

/* The pulsing lights of the memory card slots (bmp_9E image 0x21: orange at slot A, green at slot B
 * while a card is in it), a sine over 120 frames. */
/* @orig main_rel 0x0013DDB8 */
void sel_disp_memcard_slot_lights(void) {
    FontSprite sprite;
    f32 s;
    u8 v;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x21);
    sprite.x = 62.0f;
    sprite.y = 396.0f;
    sprite.z = 80.0f;
    sprite.alpha = 0.3f;
    sprite.flags = 10;
    sprite.color = (GXColor){0xFF, 0x94, 0x15, 0x00};
    s = mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) / 120.0f));
    sprite.alpha = 0.3f;
    v = (u8)(s32)(160.0f * (1.0f + s) * 0.5f);
    sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = v;
    sprite_put(&sprite);

    if (memcard_has_card(1) != 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9E, 0x21);
        sprite.x = 578.0f;
        sprite.y = 396.0f;
        sprite.z = 80.0f;
        sprite.flags = SPRITE_FLAG_FLIP_U | 10;
        sprite.color = (GXColor){0x00, 0xFF, 0x00, 0x00};
        s = mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 120) / 120.0f));
        sprite.alpha = 0.3f;
        v = (u8)(s32)(80.0f * (1.0f + s) * 0.5f);
        sprite.color_add.r = sprite.color_add.g = sprite.color_add.b = v;
        sprite_put(&sprite);
    }
}

/* sel_disp_ax_record in its usual frame (bmp_A2 image 4, the record 31 pixels below it). */
/* @orig main_rel 0x0013E054 */
void sel_disp_ax_record_panel(s32 x, s32 y) { sel_disp_ax_record(x, y, BITMAP_ID(0xA2, 0x04), 31); }

/* The AX record of the current course (ax_get_record of its AX course list entry) in a frame (image
 * frame_id at (x, y + dy)): the slider bar (bmp_9E images 5, 4), the time, the machine (or its parts)
 * and the pilot. A record without data (or the default time 8'44"287) shows "NO DATA" instead. */
/* @orig main_rel 0x0013E080 */
void sel_disp_ax_record(s32 x, s32 y, u32 frame_id, s32 dy) {
    AxRecord rec;
    FontSprite sprite;
    s16 cup;
    s16 index;
    s32 frame_y;
    s32 col;
    s32 row;
    f32 h;
    f32 ty;

    sel_cup_find_course(g_race_setup.course, &cup, &index);
    ax_get_record((u8)(index + (cup - 6) * 6), &rec);
    if (rec.runs == 0 || (rec.minutes == 8 && rec.seconds == 44 && rec.milliseconds == 287)) {
        /* No runs, or the time 8'44"287: a grey frame of the frame image's size with "NO DATA" printed at its
         * center point. */
        sprite = g_font_sprite_default;
        frame_y = y + dy;
        sprite.id = BITMAP_ID(0x00, 0x0C);
        sprite.x = (f32)x;
        sprite.y = (f32)frame_y;
        sprite.z = 50.0f;
        sprite.color = (GXColor){0x80, 0x80, 0x80, 0xFF};
        h = (f32)bitmap_get_height(frame_id);
        sprite_put_frame(&sprite, (f32)bitmap_get_width(frame_id), h, 8.0f, 8.0f);
        font_print_reset();
        font_print_set_font(5);
        font_print_add_flags(0x80000000);
        font_print_set_vertex_func(sprite_vtx_slant);
        font_print_set_vertex_param(5.0f);
        font_print_set_align(9);
        ty = (f32)(frame_y + (bitmap_get_height(frame_id) >> 1));
        font_print_set_pos((f32)(x + (bitmap_get_width(frame_id) >> 1)), ty);
        font_printf("NO DATA");
        return;
    }

    sprite = g_font_sprite_default;
    sprite.id = frame_id;
    sprite.x = (f32)x;
    sprite.y = (f32)(y + dy);
    sprite.z = 50.0f;
    sprite_put(&sprite);

    /* The slider bar and its knob, which is 24 further to the right per 100 of setting. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x05);
    sprite.flags = 5;
    sprite.x = (f32)(x + 0xA9);
    sprite.y = (f32)(y + 0x25);
    sprite.z = 0.11f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x04);
    sprite.flags = 6;
    sprite.x = (f32)(x + 0xAD) + 24.0f * ((f32)rec.setting / 100.0f);
    sprite.y = (f32)(y + 0x24);
    sprite.z = 0.09f;
    sprite_put(&sprite);

    /* A green strip of image 0x28 (v 0.5..0.625), then the time as mm;ss<mmm in font 0x24. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x28);
    sprite.flags = 5;
    sprite.u0 = 0.0f;
    sprite.u1 = 1.0f;
    sprite.v0 = 0.5f;
    sprite.v1 = 0.625f;
    sprite.x = (f32)(x + 0x3E);
    sprite.y = (f32)(y + 0x3B);
    sprite.scale_x = 1.0f;
    sprite.scale_y = 0.125f;
    sprite.z = 0.09f;
    sprite.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
    sprite_put(&sprite);

    font_print_reset();
    font_print_add_flags(0x80000000);
    font_print_set_align(0);
    font_print_set_font(0x24);
    font_print_set_z(0.09f);
    font_print_set_scale(0.86f, 0.86f);
    font_print_set_pos((f32)(x + 0x4A), (f32)(y + 0x46));
    font_printf("%02d;%02d<%03d", rec.minutes, rec.seconds, rec.milliseconds);

    /* machine < SEL_MACHINE_NUM: its cell of the 6 x 7 icon sheet (image 0x2D) and its icon; any other
     * value: the sheet's last cell and, as text, the name of the parts rec.parts (sel_disp_parts_icon). */
    if (rec.machine < SEL_MACHINE_NUM) {
        sprite = g_font_sprite_default;
        col = rec.machine % 6;
        row = rec.machine / 6;
        sprite.id = BITMAP_ID(0x9E, 0x2D);
        sprite.flags = 10;
        sprite.u0 = 0.16666667f * (f32)col;
        sprite.u1 = 0.16666667f * (f32)(col + 1);
        sprite.v0 = 0.14285715f * (f32)row;
        sprite.v1 = 0.14285715f * (f32)(row + 1);
        sprite.x = (f32)(x + 0x1D);
        sprite.y = (f32)(y + 0x3C);
        sprite.scale_x = 0.13333334f;
        sprite.scale_y = 0.11428572f;
        sprite.z = 0.09f;
        sprite_put(&sprite);
        sel_disp_machine_icon_ex((s16)(x + 0x84), (s16)(y + 0x2D), 10, rec.machine, (s16)g_language, 0, 0, 0.6f, 0.6f,
                                 6.0f);
    } else {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x9E, 0x2D);
        sprite.flags = 10;
        sprite.u0 = 0.8333334f;
        sprite.u1 = 1.0f;
        sprite.v0 = 0.8571429f;
        sprite.v1 = 1.0f;
        sprite.x = (f32)(x + 0x1D);
        sprite.y = (f32)(y + 0x3C);
        sprite.scale_x = 0.13333334f;
        sprite.scale_y = 0.11428572f;
        sprite.z = 0.09f;
        sprite_put(&sprite);
        sel_disp_parts_icon((s16)(x + 0x84), (s16)(y + 0x2E), 10, rec.machine, (s16)g_language, rec.parts[0],
                            rec.parts[1], rec.parts[2], 0.49f, 0.49f, 6.0f);
    }

    /* The pilot's face: cell (face % 6, face / 6) of the face sheet (category 0xA0, image 0). */
    sprite = g_font_sprite_default;
    col = rec.face % 6;
    row = rec.face / 6;
    sprite.id = BITMAP_ID(0xA0, 0x00);
    sprite.flags = 10;
    sprite.u0 = 0.16666667f * (f32)col;
    sprite.u1 = 0.16666667f * (f32)(col + 1);
    sprite.v0 = 0.14285715f * (f32)row;
    sprite.v1 = 0.14285715f * (f32)(row + 1);
    sprite.x = (f32)(x + 0xE2);
    sprite.y = (f32)(y + 0x3C);
    sprite.scale_x = 0.062222224f;
    sprite.scale_y = 0.053333335f;
    sprite.z = 0.09f;
    sprite_put(&sprite);
}

/* The header of the license card (custom_memcard): a window with the main player's controller mark
 * (bmp_9E image 0x14, 2x2 cells), a name and a license text (fixed placeholders in the game) with the
 * mark bmp_95 image 0. */
/* @orig main_rel 0x0013EA9C */
void sel_disp_license_header(void) {
    char name[0x11] = "\x82\xB2\x82\xDD\x82\xA8\x82\xA9\x82\xBD\x82\xDC\x82\xAB\x81\x9A"; /* ごみおかたまき★ */
    char license[0x1D] =
        "\x82\xB1\x82\xD0\x82\xC2\x82\xB6\x82\xCC\x82Q\x82P\x8B\x89\x83\x89\x83" /* こひつじの２１級ラ */
        "C\x83Z\x83\x93\x83X\x81\x9A";                                           /* イセンス★ */
    FontSprite sprite;
    s32 player;

    player = car_get_main_player();
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x00, 0x0C);
    sprite.flags = 5;
    sprite.x = 360.0f;
    sprite.y = 68.0f;
    sprite.z = 0.09f;
    sprite_put_frame(&sprite, 260.0f, 30.0f, 8.0f, 8.0f);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x9E, 0x14);
    sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(player % 2), (s16)(player / 2));
    sprite.x = 365.0f;
    sprite.y = 83.0f;
    sprite.z = 0.08f;
    sprite.scale_x *= 0.75f;
    sprite.scale_y *= 0.75f;
    sprite.flags = 9;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_pos(388.0f, 83.0f);
    font_print_set_align(8);
    font_print_set_scale(0.5833333f, 0.5833333f);
    font_print_set_style(2);
    font_print_add_flags(0x40000000);
    font_print_set_space_scale(0.5f);
    font_print_fit_width(name, 72.0f);

    sprite = g_font_sprite_default;
    sprite.y = 83.0f;
    sprite.x = 476.0f;
    sprite.z = 0.08f;
    sprite.flags = 10;
    sprite.id = BITMAP_ID(0x95, 0x00);
    sprite_put_cell20(&sprite, 0);

    font_print_reset();
    font_print_set_pos(488.0f, 83.0f);
    font_print_set_align(8);
    font_print_set_scale(0.5833333f, 0.5833333f);
    font_print_set_style(2);
    font_print_add_flags(0x40000000);
    font_print_set_space_scale(0.5f);
    font_print_fit_width(license, 124.0f);
}

/* The shape of a machine's performance (sel_disp_machine_shape, bmp_9E image 0x20 in red) for a machine
 * of a player at (x, y), unless hide is 1. */
/* @orig main_rel 0x0013EDDC */
void sel_disp_machine_shape_of(s16 x, s16 y, s16 machine, s16 player, s32 hide) {
    CarParam param;

    if (hide == 1) {
        return;
    }
    sel_get_machine_param(machine, player, &param);
    sel_disp_machine_shape(x, y, 2, &param, BITMAP_ID(0x9E, 0x20), (GXColor){0xFF, 0xFF, 0x00, 0x00}, NULL, 0.5f);
}

/* Copies the parameter record of a machine to out: a machine's own record, or for a custom machine (of
 * the garage table, or the player's own one) the record of its parts (CUSTOM_MACHINE_FLAG_PARTS) or of
 * its base machine. */
/* @orig main_rel 0x0013EE60 */
void sel_get_machine_param(s16 machine, s16 player, CarParam* out) {
    CustomMachine* machines;
    CustomMachine* custom;

    if (machine >= SEL_MACHINE_NUM) {
        machines = sel_get_custom_machines();
        if (machines == game_get_custom_machines()) {
            custom = &machines[player];
        } else {
            custom = &machines[machine - SEL_MACHINE_NUM];
        }
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            sel_get_parts_param(custom->parts[0].part_id, custom->parts[1].part_id, custom->parts[2].part_id, out);
        } else {
            mem_copy_fast(out, &g_sel_machine_params[custom->base_machine], sizeof(CarParam));
        }
    } else {
        mem_copy_fast(out, &g_sel_machine_params[machine], sizeof(CarParam));
    }
}

/* Draws the performance shape of a machine record: image id four times, mirrored around (x, y), each
 * quarter stretched by a value 0..5 computed from the record (from the damage factor; from the acceleration
 * and the top speed; from the turn torque, the weight and the size given by the contact points; from the
 * acceleration and the weight); id 0x12 draws it
 * three times larger. color is multiplied, vertex_func (if any) is set on the sprites. */
/* @orig main_rel 0x0013EF64 */
void sel_disp_machine_shape(s16 x, s16 y, s16 z, const CarParam* param, u32 id, GXColor color,
                            FontSpriteVertexFunc vertex_func, f32 alpha) {
    FontSprite sprite;
    f32 a;
    f32 b;
    f32 top;
    f32 d;
    f32 e;
    f32 g;
    f32 left;
    f32 bottom;
    f32 right;
    f32 size;
    f32 v;
    f32 sx_left;
    f32 sy_top;
    f32 sx_right;

    /* first: from the damage factor (0.4 .. 1.3) */
    a = param->stats[CAR_PARAM_DAMAGE_FACTOR];
    if (a < 0.4f) {
        a = 0.4f;
    } else if (a > 1.3f) {
        a = 1.3f;
    }
    b = (a - 0.4f) / 0.9f;
    if (b < 0.0f) {
        b = 0.0f;
    } else if (b > 1.0f) {
        b = 1.0f;
    }
    v = 1.0f + 5.0f * (1.0f - b);
    if (v < 0.0f) {
        v = 0.0f;
    } else if (v > 5.0f) {
        v = 5.0f;
    }
    top = v;

    /* left: from the acceleration and the top speed */
    d = 0.45f - param->stats[CAR_PARAM_ACCELERATION];
    e = param->stats[CAR_PARAM_TOP_SPEED] - 0.1f;
    g = d;
    if (d < 0.0f) {
        g = d * 0.25f;
        e = e * 0.75f;
    }
    v = 0.5f + 2.5f * ((e + 1.0f) * (g + 1.0f) - 1.0f);
    if (v < 0.1f) {
        v = 0.1f;
    } else if (v > 1.0f) {
        v = 1.0f;
    }
    left = v;
    if (v < 0.5f) {
        left = v * 0.7f;
    }

    /* bottom: from the turn torque, the weight and the size (the contact points 0 and 2) */
    a = 1.0f + (param->stats[CAR_PARAM_TURN_TORQUE] - 70.0f) / 130.0f;
    b = (param->stats[CAR_PARAM_WEIGHT] - 700.0f) / 1700.0f;
    d = 0.5f * (param->view_and_points[CAR_PARAM_CONTACT_POINTS + 3 * 2 + 2] -
                param->view_and_points[CAR_PARAM_CONTACT_POINTS + 2]);
    e = 0.5f *
        (param->view_and_points[CAR_PARAM_CONTACT_POINTS] + param->view_and_points[CAR_PARAM_CONTACT_POINTS + 3 * 2]);
    left *= 5.0f;
    size = mathutil_sqrt(e * e + d * d);
    v = 0.8f * ((a - b) - param->stats[CAR_PARAM_WEIGHT] * size / 9000.0f);
    if (v < 0.0f) {
        v = 0.0f;
    } else if (v > 1.0f) {
        v = 1.0f;
    }
    bottom = v * 5.0f;

    /* right: from the acceleration and the weight */
    v = (param->stats[CAR_PARAM_WEIGHT] - 200.0f) / 2800.0f;
    if (v < 0.0f) {
        v = 0.0f;
    } else if (v > 0.75f) {
        v = 0.75f;
    }
    v = param->stats[CAR_PARAM_ACCELERATION] * (1.35f - v);
    if (v < 0.3f) {
        v = 0.3f;
    } else if (v > 0.7f) {
        v = 0.7f;
    }
    v = (v - 0.3f) / 0.39999998f;
    if (v < 0.0f) {
        v = 0.0f;
    } else if (v > 1.0f) {
        v = 1.0f;
    }
    v = 1.0f + 5.0f * v;
    if (v < 0.0f) {
        v = 0.0f;
    } else if (v > 5.0f) {
        v = 5.0f;
    }
    right = v;

    if (id == 0x12) {
        top *= 3.0f;
        left *= 3.0f;
        right = v * 3.0f;
    }

    sprite = g_font_sprite_default;
    sx_left = left / 5.0f;
    sy_top = top / 5.0f;
    sprite.id = id;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.flags = SPRITE_FLAG_FLIP_U | 0xD;
    sprite.scale_x = sx_left;
    sprite.scale_y = sy_top;
    sprite.color = color;
    sprite.alpha = alpha;
    if (vertex_func != NULL) {
        sprite.vertex_func = vertex_func;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_U | 0xD;
    }
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sx_right = right / 5.0f;
    sprite.id = id;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.flags = 0xF;
    sprite.scale_x = sx_right;
    sprite.scale_y = sy_top;
    sprite.color = color;
    sprite.alpha = alpha;
    if (vertex_func != NULL) {
        sprite.vertex_func = vertex_func;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | 0xF;
    }
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    bottom = bottom / 5.0f;
    sprite.id = id;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.flags = SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    sprite.scale_x = sx_left;
    sprite.scale_y = bottom;
    sprite.color = color;
    sprite.alpha = alpha;
    if (vertex_func != NULL) {
        sprite.vertex_func = vertex_func;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_V | SPRITE_FLAG_FLIP_U | 5;
    }
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = id;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.flags = SPRITE_FLAG_FLIP_V | 7;
    sprite.scale_x = sx_right;
    sprite.scale_y = bottom;
    sprite.color = color;
    sprite.alpha = alpha;
    if (vertex_func != NULL) {
        sprite.vertex_func = vertex_func;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_V | 7;
    }
    sprite_put(&sprite);
}

/* The weight classes of sel_get_weight_class_name: the first entry whose limit the weight reaches. */
typedef struct SelWeightClass {
    /* 0x0 */ s16 min_weight;
    /* 0x4 */ const char* names[SEL_LANG_NUM];
} SelWeightClass; /* size = 0x1C (console) */

/* Writes the name of the weight class of a machine weight in a language to buf (for
 * sel_disp_weight_value) and returns buf. */
/* @orig main_rel 0x0013F72C */
char* sel_get_weight_class_name(s16 language, char* buf, f32 weight) {
    /* .rodata 0x8EB4 */
    const SelWeightClass classes[5] = {
        {2800,
         {"Very Heavy Load", "", "", "", "",
          "\x92\xB4\x8F"
          "d\x97\xCA\x8B\x89" /* 超重量級 */}},
        {1800,
         {"Heavy Load", "", "", "", "",
          "\x8F"
          "d\x97\xCA\x8B\x89" /* 重量級 */}},
        {1200, {"Medium Load", "", "", "", "", "\x92\x86\x97\xCA\x8B\x89" /* 中量級 */}},
        {800, {"Light Load", "", "", "", "", "\x8Cy\x97\xCA\x8B\x89" /* 軽量級 */}},
        {0, {"Very Light Load", "", "", "", "", "\x92\xB4\x8Cy\x97\xCA\x8B\x89" /* 超軽量級 */}},
    };
    const SelWeightClass* entry = classes;

    /* port: like the original the search has no bound (a negative weight would run past the table) */
    for (;;) {
        if (weight >= (f32)entry->min_weight) {
            strcpy(buf, entry->names[language]);
            return buf;
        }
        entry++;
    }
}

/* A text of the selection screens in a language (SEL_LABEL_*). */
/* @orig main_rel 0x0013F7F8 */
const char* sel_get_label(s16 label, s16 language) { return s_sel_labels[label][language]; }

/* Forgets the custom machine views (s_sel_custom_views). */
/* @orig main_rel 0x0013F81C */
void sel_custom_views_clear(void) {
    s32 i;

    for (i = 0; i < SEL_VIEW_NUM; i++) {
        s_sel_custom_views[i] = NULL;
    }
}

/* Allocates the custom machine view of a player (s_sel_custom_views) and initialises it for one machine. */
/* @orig main_rel 0x0013F848 */
void sel_custom_view_alloc(u8 player) {
    /* port: natively the view is sizeof(SelCustomView) bytes (console: 0x10440) */
    s_sel_custom_views[player] = alloc_malloc(g_main_heap, sizeof(SelCustomView), "sel_static_disp.c", 5369);
    emblem_views_init(s_sel_custom_views[player], 1);
}

/* The custom machine view of a player (NULL: none allocated). */
/* @orig main_rel 0x0013F8B0 */
SelCustomView* sel_custom_view_get(u8 player) { return s_sel_custom_views[player]; }

/* Frees the custom machine views (s_sel_custom_views). */
/* @orig main_rel 0x0013F8C4 */
void sel_custom_views_free(void) {
    u8 i;

    for (i = 0; i < SEL_VIEW_NUM; i++) {
        if (s_sel_custom_views[i] != NULL) {
            alloc_free(g_main_heap, s_sel_custom_views[i], "sel_static_disp.c", 5387);
        }
        s_sel_custom_views[i] = NULL;
    }
}

/* Forgets the machine display models (s_sel_machine_models). */
/* @orig main_rel 0x0013F948 */
void sel_machine_model_slots_clear(void) {
    s32 i;

    for (i = 0; i < SEL_VIEW_NUM; i++) {
        s_sel_machine_models[i] = NULL;
    }
}

/* Allocates the (cleared) machine display model of a player (s_sel_machine_models). */
/* @orig main_rel 0x0013F974 */
void sel_machine_model_slot_alloc(u8 player) {
    /* port: natively the model is sizeof(SelMachineModel) bytes (console: 0x440) */
    s_sel_machine_models[player] = alloc_malloc(g_main_heap, sizeof(SelMachineModel), "sel_static_disp.c", 5416);
    mem_set_fast(s_sel_machine_models[player], 0, sizeof(SelMachineModel));
}

/* The machine display model of a player (NULL: none allocated). */
/* @orig main_rel 0x0013F9DC */
struct SelMachineModel* sel_machine_model_slot_get(u8 player) { return s_sel_machine_models[player]; }

/* Frees the machine display models (s_sel_machine_models) with their emblem models. */
/* @orig main_rel 0x0013F9F0 */
void sel_machine_model_slots_free(void) {
    u8 i;

    for (i = 0; i < SEL_VIEW_NUM; i++) {
        if (s_sel_machine_models[i] != NULL) {
            if (s_sel_machine_models[i]->emblem_set != NULL) {
                car_emblem_free(s_sel_machine_models[i]);
            }
            alloc_free(g_main_heap, s_sel_machine_models[i], "sel_static_disp.c", 5438);
        }
        s_sel_machine_models[i] = NULL;
    }
}

/* The pulse of the race settings cursor (a sine over 60 frames of g_frame_counter_c). */
static inline f32 sel_race_setting_cursor_wave(void) {
    return mathutil_sin((s16)(s32)(16384.0f + 65536.0f * (f32)(g_frame_counter_c % 60) / 60.0f));
}

/* sel_disp_race_settings in mode 0 (and the sel module's VS Battle settings menu, which skips them
 * with the cursor): the rows that are left out (by the number of players). */
/* @orig main_rel 0x0013FA88 */
s32 sel_race_setting_is_off_vs(s16 row) {
    switch (row) {
        case SEL_RACE_SETTING_CPU:
            if (g_race_setup.player_count == 4) {
                return 1;
            }
            break;
        case SEL_RACE_SETTING_CPU_NUM:
            return 1;
        case SEL_RACE_SETTING_CLASS:
            return 1;
        case SEL_RACE_SETTING_MONITOR:
            if (g_race_setup.player_count != 3) {
                return 1;
            }
            break;
        case SEL_RACE_SETTING_SPLIT:
            if (g_race_setup.player_count != 2) {
                return 1;
            }
            break;
    }
    return 0;
}

/* sel_disp_race_settings in mode 1 (and the sel module's Practice settings menu): the rows that are
 * left out (the class row is still drawn, greyed out, while there are no computer machines). */
/* @orig main_rel 0x0013FB24 */
s32 sel_race_setting_is_off_practice(s16 row) {
    switch (row) {
        case SEL_RACE_SETTING_MONITOR:
            return 1;
        case SEL_RACE_SETTING_CPU:
            return 1;
        case SEL_RACE_SETTING_SPLIT:
            return 1;
        case SEL_RACE_SETTING_HANDICAP:
            return 1;
        case SEL_RACE_SETTING_CLASS:
            if (g_race_setup.practice_cpu_count == 0) {
                return 1;
            }
            break;
    }
    return 0;
}

/* Draws the race settings menu (laps, handicap, restore, computer machines, class, fourth monitor, split
 * screen, OK) in the window (x, y, w, h) at depth z, fading with the screen transition of g_race_setup
 * like sel_disp_window: the pulsing cursor bar on row g_race_setup.settings_row, the captions, the arrows and
 * the values. mode 1 (and 0) leave out the rows that do not apply. */
/* @orig main_rel 0x0013FB8C */
void sel_disp_race_settings(s16 x, s16 y, s16 w, s16 h, s32 mode, f32 z) {
    /* clang-format off */
    /* .rodata 0x8F40: the values */
    static const char* const values[9][SEL_LANG_NUM] = {
        {"Live Camera", "", "", "", "", "\x83\x89\x83" "C\x83u\x83J\x83\x81\x83\x89" /* ライブカメラ */},
        {"Course Map", "", "", "", "", "\x83R\x81[\x83X\x83}\x83" "b\x83v" /* コースマップ */},
        {"On", "", "", "", "", "\x82\xA0\x82\xE8" /* あり */},
        {"Off", "", "", "", "", "\x82\xC8\x82\xB5" /* なし */},
        {"With", "", "", "", "", "\x82\xA0\x82\xE8" /* あり */},
        {"Without", "", "", "", "", "\x82\xC8\x82\xB5" /* なし */},
        {"Vertical", "", "", "", "", "\x82\xBD\x82\xC4" /* たて */},
        {"Horizontal", "", "", "", "", "\x82\xE6\x82\xB1" /* よこ */},
        {"Free Run", "", "", "", "", "\x83t\x83\x8A\x81[\x83\x89\x83\x93" /* フリーラン */},
    };
    /* .rodata 0x9018: the captions of the rows */
    static const char* const captions[SEL_RACE_SETTING_NUM][SEL_LANG_NUM] = {
        {"LAP(S)", "", "", "", "", "\x8E\xFC\x89\xF1\x90\x94" /* 周回数 */},
        {"Handicap", "", "", "", "", "\x83n\x83\x93\x83" "f\x83" "B\x83L\x83\x83\x83" "b\x83v" /* ハンディキャップ */},
        {"Restore", "", "", "", "", "\x95\x9C\x8A\x88" /* 復活 */},
        {"CPU", "", "", "", "", "CPU"},
        {"CPU", "", "", "", "", "CPU"},
        {"Class", "", "", "", "", "\x83N\x83\x89\x83X" /* クラス */},
        {"Fourth Monitor", "", "", "", "", "4th\x83\x82\x83j\x83^\x81[" /* 4thモニター */},
        {"Split Screen", "", "", "", "", "\x89\xE6\x96\xCA\x95\xAA\x8A\x84" /* 画面分割 */},
        {"OK", "", "", "", "", "OK"},
    };
    /* .rodata 0x90F0: the classes (g_race_setup.race_class) */
    static const char* const classes[4][SEL_LANG_NUM] = {
        {"Novice", "Novice GER", "Novice FRA", "Novice SPA", "Novice ITA", "\x83m\x81[\x83r\x83X" /* ノービス */},
        {"Standard", "Standard GER", "Standard FRA", "Standard SPA", "Standard ITA",
         "\x83X\x83^\x83\x93\x83_\x81[\x83h" /* スタンダード */},
        {"Expert", "Expert GER", "Expert FRA", "Expert SPA", "Expert ITA",
         "\x83G\x83L\x83X\x83p\x81[\x83g" /* エキスパート */},
        {"Master", "Master GER", "Master FRA", "Master SPA", "Master ITA", "\x83}\x83X\x83^\x81[" /* マスター */},
    };
    /* clang-format on */
    FontSprite sprite;
    f32 alpha = 1.0f;
    f32 scale = 0.8f;
    f32 half;
    f32 rest;
    f32 t;
    f32 cell;
    f32 left_arrow_x;
    f32 right_arrow_x;
    f32 cursor_alpha;
    f32 arrow_y;
    s32 value_x;
    s32 old;
    s16 left;
    s16 row_y;
    s16 row;

    left = (s16)(x + 0x15 - w / 2);
    row_y = (s16)(y + 0x15 - h / 2);
    if (g_language != LANGUAGE_JAPANESE) {
        scale = 0.733333349f;
    }
    if ((g_race_setup.trans.flags & RACE_SETUP_TRANS_ACTIVE) &&
        (g_race_setup.trans.flags & RACE_SETUP_TRANS_SETTINGS)) {
        half = (f32)g_race_setup.trans.end * 0.5f;
        if (g_race_setup.trans.flags & RACE_SETUP_TRANS_FADE_IN) {
            rest = (f32)g_race_setup.trans.pos - half;
            t = ((rest > 0.0f) ? rest : 0.0f) / half;
            alpha = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
        } else if (g_race_setup.trans.flags & RACE_SETUP_TRANS_FADE_OUT) {
            t = (f32)g_race_setup.trans.pos / half;
            alpha = 1.0f - ((t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t));
        }
    } else if (g_race_setup.mode == RACE_SETUP_MODE_NONE) {
        return;
    }

    font_print_reset();
    font_print_set_shadow();
    font_print_add_flags(0x80000000);
    font_print_set_style(2);
    font_print_set_scale(scale, scale);
    font_print_set_alpha(alpha);
    font_print_set_z(z);
    cell = 12.0f * scale;
    left_arrow_x = (f32)(left + 0x9E) + cell;
    cursor_alpha = 0.5f * alpha;
    value_x = left + 0xEE;
    right_arrow_x = (f32)(left + 0x12D) + cell;
    for (row = 0; row < SEL_RACE_SETTING_NUM; row++) {
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        if (row == g_race_setup.settings_row) {
            /* the cursor bar */
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0, 0x12);
            sprite.z = 0.0100099994f;
            sprite.x = (f32)x;
            sprite.y = (f32)(row_y - 2);
            sprite.scale_x *= 44.0f;
            sprite.scale_y *= 3.0f;
            sprite.flags = 6;
            sprite.color.r = (u8)(s32)(52.0f + 27.0f * sel_race_setting_cursor_wave());
            sprite.color.g = (u8)(s32)(112.0f + 47.0f * sel_race_setting_cursor_wave());
            sprite.color.b = (u8)(s32)(112.0f + 47.0f * sel_race_setting_cursor_wave());
            sprite.alpha = cursor_alpha;
            sprite_put(&sprite);
        }
        if (mode == 1 && sel_race_setting_is_off_practice(row) && row != SEL_RACE_SETTING_CLASS) {
            continue;
        }
        if (mode == 0 && sel_race_setting_is_off_vs(row)) {
            continue;
        }

        if (row == SEL_RACE_SETTING_OK) {
            font_print_set_pos((f32)x, (f32)row_y);
            font_print_set_align(1);
            font_printf("%s ", captions[row][g_language]);
        } else {
            if (mode == 1 && sel_race_setting_is_off_practice(row) && row == SEL_RACE_SETTING_CLASS) {
                font_print_set_color((GXColor){0x80, 0x80, 0x80, 0x00});
            }
            font_print_set_pos((f32)left, (f32)row_y);
            font_print_set_align(0);
            font_printf("%s ", captions[row][g_language]);

            /* the arrows left and right of the value (the triangle glyph turned) */
            arrow_y = (f32)row_y + cell;
            font_print_set_pos(left_arrow_x, arrow_y);
            old = font_print_set_sprite_flags(10);
            font_print_set_rot_z(0x4444);
            font_printf("\x81\xA3" /* ▲ */);
            font_print_set_sprite_flags(old);
            font_print_set_pos(right_arrow_x, arrow_y);
            old = font_print_set_sprite_flags(10);
            font_print_set_rot_z(-0x4445);
            font_printf("\x81\xA3" /* ▲ */);
            font_print_set_sprite_flags(old);
            font_print_set_rot_z(0);
        }

        font_print_set_pos((f32)value_x, (f32)row_y);
        font_print_set_align(1);
        switch (row) {
            case SEL_RACE_SETTING_CPU_NUM:
                font_printf("%02d", g_race_setup.practice_cpu_count);
                break;
            case SEL_RACE_SETTING_MONITOR:
                if (g_race_setup.vs_monitor_shows_map == 0) {
                    font_printf("%s", values[0][g_language]);
                } else {
                    font_printf("%s", values[1][g_language]);
                }
                break;
            case SEL_RACE_SETTING_CPU:
                if (g_race_setup.vs_with_cpu == 0) {
                    font_printf("%s", values[5][g_language]);
                } else {
                    font_printf("%s", values[4][g_language]);
                }
                break;
            case SEL_RACE_SETTING_HANDICAP:
                if (g_race_setup.vs_handicap_on == 0) {
                    font_printf("%s", values[3][g_language]);
                } else {
                    font_printf("%s", values[2][g_language]);
                }
                break;
            case SEL_RACE_SETTING_SPLIT:
                if (g_race_setup.vs_split_is_vertical == 0) {
                    font_printf("%s", values[7][g_language]);
                } else {
                    font_printf("%s", values[6][g_language]);
                }
                break;
            case SEL_RACE_SETTING_RESTORE:
                if (mode == 1) {
                    if (g_race_setup.practice_restore_on == 0) {
                        font_printf("%s", values[3][g_language]);
                    } else {
                        font_printf("%s", values[2][g_language]);
                    }
                } else {
                    if (g_race_setup.vs_restore_on == 0) {
                        font_printf("%s", values[3][g_language]);
                    } else {
                        font_printf("%s", values[2][g_language]);
                    }
                }
                break;
            case SEL_RACE_SETTING_LAPS:
                if (mode == 1) {
                    if (g_race_setup.practice_laps == 0) {
                        font_printf("%s", values[8][g_language]);
                    } else {
                        font_printf("%02d", g_race_setup.practice_laps);
                    }
                } else {
                    font_printf("%02d", g_race_setup.vs_laps);
                }
                break;
            case SEL_RACE_SETTING_CLASS:
                font_printf("%s", classes[g_race_setup.race_class][g_language]);
                break;
        }
        row_y += 0x17;
    }
}

/* Draws a window of the selection screens centred on (x, y): the frame (bmp_A1 image 9, at least
 * 97 x 57), a dark inside (bmp_com image 0x12) and the top and bottom edges. While the screen
 * transition of g_race_setup runs it opens (RACE_SETUP_TRANS_FADE_IN) or closes (RACE_SETUP_TRANS_FADE_OUT) with it;
 * without a transition nothing is drawn while g_race_setup.mode is -1. */
/* @orig main_rel 0x0014083C */
void sel_disp_window(s16 x, s16 y, s16 w, s16 h, s32 flags, f32 z, f32 alpha) {
    FontSprite sprite;
    f32 scale = 1.0f;
    f32 half;
    f32 t;
    f32 rest;
    f32 width;
    f32 height;
    f32 fade;

    /* scale is 1, except while a transition runs: FADE_IN pos / (end / 2) and FADE_OUT
     * 1 - (pos - end / 2) / (end / 2), both clamped to 0..1. */
    if (g_race_setup.trans.flags & RACE_SETUP_TRANS_ACTIVE) {
        half = (f32)g_race_setup.trans.end * 0.5f;
        if (g_race_setup.trans.flags & RACE_SETUP_TRANS_FADE_IN) {
            t = (f32)g_race_setup.trans.pos / half;
            scale = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
        } else if (g_race_setup.trans.flags & RACE_SETUP_TRANS_FADE_OUT) {
            rest = (f32)g_race_setup.trans.pos - half;
            t = ((rest > 0.0f) ? rest : 0.0f) / half;
            scale = 1.0f - ((t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t));
        }
    } else if (g_race_setup.mode == RACE_SETUP_MODE_NONE) {
        return;
    }

    /* The frame (at least 97 x 57) and the black inside (0.99 of the width and 0.9 of the height, at least
     * 96 x 56), from the size w x h times scale. */
    sprite = g_font_sprite_default;
    width = (f32)w * scale;
    fade = width / 96.0f;
    sprite.id = BITMAP_ID(0xA1, 0x09);
    sprite.z = z;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.alpha = alpha * ((fade < 0.0f) ? 0.0f : ((fade > 1.0f) ? 1.0f : fade));
    sprite.flags = flags;
    height = (f32)h * scale;
    sprite_put_frame(&sprite, (width > 97.0f) ? width : 97.0f, (height > 57.0f) ? height : 57.0f, 44.0f, 28.0f);

    sprite = g_font_sprite_default;
    t = 0.99f * width / 96.0f;
    sprite.id = BITMAP_ID(0, 0x12);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 0.5f + z;
    sprite.flags = flags;
    sprite.alpha = 0.64705884f * ((t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t));
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    sprite_put_frame(&sprite, (0.99f * width > 96.0f) ? 0.99f * width : 96.0f,
                     (0.9f * height > 56.0f) ? 0.9f * height : 56.0f, 2.0f, 2.0f);

    /* The top and bottom edge pieces of image 9, at y minus and plus half the frame's height. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xA1, 0x09);
    sprite.flags = 6;
    sprite.x = (f32)x;
    sprite.z = z - 0.000001f;
    sprite.y = (f32)y - ((height > 57.0f) ? height : 57.0f) * 0.5f;
    sprite.alpha = alpha * ((fade < 0.0f) ? 0.0f : ((fade > 1.0f) ? 1.0f : fade));
    sprite_set_sub_image(&sprite, sprite.id, 0x44, 0, 8, 0x1C);
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xA1, 0x09);
    sprite.flags = 0xE;
    sprite.x = (f32)x;
    if (!(height > 57.0f)) {
        height = 57.0f;
    }
    sprite.z = z - 0.000001f;
    sprite.y = (f32)y + height * 0.5f;
    sprite.alpha = alpha * ((fade < 0.0f) ? 0.0f : ((fade > 1.0f) ? 1.0f : fade));
    sprite_set_sub_image(&sprite, sprite.id, 0x44, 0x40, 8, 0x1C);
    sprite_put(&sprite);
}

/* The venue groups of g_bg_venue_group (background.c) and the story courses (0x24..0x2D, one per chapter). */
#define SEL_VENUE_GROUP_NUM 15
#define SEL_STORY_COURSE_FIRST 0x24
#define SEL_STORY_COURSE_NUM 10

/* Draws the picture of a course's venue (bitmap groups 0xAD-0xB9 by venue group, .rodata 0x85AC; in story
 * mode the chapter's picture of groups 0xA4-0xAC, courses 0x24..0x2D) immediately at the centre of the screen,
 * 80 % opaque: dimmed to grey unless `highlight`, enlarged by 1.34 on the 16:9 screen modes or with
 * `highlight`. */
/* @orig main_rel 0x00140EE8 */
void sel_disp_course_preview(u8 course, s32 highlight, s32 story) {
    /* .rodata 0x85AC: per venue group (g_bg_venue_group) */
    static const u32 venue_pictures[SEL_VENUE_GROUP_NUM] = {
        0,
        BITMAP_ID(0xB5, 0x00),
        BITMAP_ID(0xB6, 0x00),
        BITMAP_ID(0xAD, 0x00),
        BITMAP_ID(0xB3, 0x00),
        BITMAP_ID(0xB8, 0x00),
        BITMAP_ID(0xB2, 0x00),
        BITMAP_ID(0xB1, 0x00),
        BITMAP_ID(0xAE, 0x00),
        BITMAP_ID(0xB4, 0x00),
        BITMAP_ID(0xB9, 0x00),
        BITMAP_ID(0xB0, 0x00),
        BITMAP_ID(0xAF, 0x00),
        BITMAP_ID(0xB7, 0x00),
        0,
    };
    FontSprite sprite;
    s32 chapter;

    sprite = g_font_sprite_default;
    if (story != 0) {
        /* .rodata 0x9194: per story chapter (the story courses are 0x24..0x2D) */
        u32 chapter_pictures[SEL_STORY_COURSE_NUM] = {
            BITMAP_ID(0xA4, 0x00), BITMAP_ID(0xA4, 0x00), BITMAP_ID(0xA5, 0x00), BITMAP_ID(0xA6, 0x00),
            BITMAP_ID(0xA7, 0x00), BITMAP_ID(0xA8, 0x00), BITMAP_ID(0xA9, 0x00), BITMAP_ID(0xAA, 0x00),
            BITMAP_ID(0xAB, 0x00), BITMAP_ID(0xAC, 0x00),
        };

        chapter = course - SEL_STORY_COURSE_FIRST;
        sprite.id = chapter_pictures[(chapter < 0)
                                         ? 0
                                         : ((chapter > SEL_STORY_COURSE_NUM - 1) ? SEL_STORY_COURSE_NUM - 1 : chapter)];
    } else {
        sprite.id = venue_pictures[g_bg_venue_group[g_course_venue[course]]];
    }
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    if (highlight == 0) {
        sprite.color.b = 0xB4;
        sprite.color.g = 0xB4;
        sprite.color.r = 0xB4;
    }
    sprite.flags = 10;
    sprite.alpha = 0.8f;
    if ((s8)prog_is_wide_screen() != 0 || highlight != 0) {
        sprite.scale_x *= 1.34f;
        sprite.scale_y *= 1.34f;
    }
    sprite_draw(&sprite);
}

/* Draws the emblem of a cup (bmp_A1 images 2-6) on both sides of the screen (at x and 640 - x) with
 * its plate (bmp_A1 image 9) and glow. */
/* @orig main_rel 0x0014108C */
void sel_disp_cup_emblems(s16 cup, s32 x, s32 y) {
    u32 ids[SEL_CUP_NUM] = {
        BITMAP_ID(0xA1, 0x02), BITMAP_ID(0xA1, 0x02), BITMAP_ID(0xA1, 0x03), BITMAP_ID(0xA1, 0x04),
        BITMAP_ID(0xA1, 0x05), BITMAP_ID(0xA1, 0x06), BITMAP_ID(0xA1, 0x06), BITMAP_ID(0xA1, 0x06),
        BITMAP_ID(0xA1, 0x06), BITMAP_ID(0xA1, 0x02), BITMAP_ID(0xA1, 0x02),
    };
    FontSprite sprite;
    f32 mirror_x;

    sprite = g_font_sprite_default;
    sprite.scale_x *= 0.58f;
    sprite.scale_y *= 0.58f;
    sprite.z = 50.0f;
    sprite.id = ids[cup];
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.flags = 10;
    sprite_put(&sprite);
    mirror_x = 640.0f - (f32)x;
    sprite.x = mirror_x;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xA1, 0x09);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 60.0f;
    sprite.scale_x *= 0.47f;
    sprite.scale_y *= 0.58f;
    sprite.flags = 10;
    sprite_put(&sprite);
    sprite.x = mirror_x;
    sprite_put(&sprite);

    sel_disp_cup_glow((u8)cup, x, y, 0x2D, 0.58f);
    sel_disp_cup_glow((u8)cup, (s32)mirror_x, y, 0x2D, 0.58f);
}

/* sel_disp_cup_glow_ex, opaque. */
/* @orig main_rel 0x00141338 */
void sel_disp_cup_glow(u8 cup, s32 x, s32 y, s32 z, f32 scale) { sel_disp_cup_glow_ex(cup, x, y, z, scale, 1.0f); }

/* Draws the pulsing glow (bmp_A1 image 0x12, additive) in the colour of a cup (cups 1-5). */
/* @orig main_rel 0x00141360 */
void sel_disp_cup_glow_ex(u8 cup, s32 x, s32 y, s32 z, f32 scale, f32 alpha) {
    GXColor colors[5] = {
        {0xFF, 0x83, 0xF2, 0x00}, {0x00, 0xCA, 0xFF, 0x00}, {0x00, 0xF0, 0xAE, 0x00},
        {0xF0, 0xEC, 0xAA, 0x00}, {0xD4, 0x18, 0x93, 0x00},
    };
    FontSprite sprite;
    s32 index;
    f32 bright;

    index = cup - 1;
    if (index < 0) {
        index = 0;
    } else if ((u32)index > 4) {
        index = 4;
    }
    bright =
        alpha *
        (0.55f + 0.1f * (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 4) * 0.25f))) * 0.5f);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xA1, 0x12);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite.color.r = (u8)(s32)(bright * (f32)colors[index].r);
    sprite.color.g = (u8)(s32)(bright * (f32)colors[index].g);
    sprite.color.b = (u8)(s32)(bright * (f32)colors[index].b);
    sprite.flags = 0x0400000A;
    sprite.vertex_func = sprite_vtx_additive;
    sprite_put(&sprite);
}

/* Writes the venue name and the name of a course (in g_language) at the top of the course screens. */
/* @orig main_rel 0x00141614 */
void sel_disp_course_name(s16 course) {
    font_print_reset();
    font_print_set_font(8);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(0x80000000);
    font_print_set_align(1);
    font_print_set_scale(0.9583333f, 0.9583333f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_pos(320.0f, 79.0f);
    font_print(g_bg_venue_names[g_course_venue[course]]);

    font_print_reset();
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(0x80000000);
    font_print_set_align(1);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_pos(320.0f, 105.0f);
    font_print(g_course_names[course][g_language]);
}

/* Draws the frame of the course information from six slices of bmp_A1 image 0xF, from (x, y). */
/* @orig main_rel 0x00141754 */
void sel_disp_course_frame(s32 x, s32 y) {
    u16 widths[6] = {0x2C, 0x14, 0x14, 0x14, 0x14, 0x2C};
    /* port: the original's table has 5 entries and the last iteration reads one past it (the value is
     * not used); a sixth 0 keeps that read in bounds */
    u16 steps[6] = {0x60, 0x52, 0x52, 0x52, 0x60, 0};
    FontSprite sprite;
    s32 dx = 0;
    s32 u = 0;
    u32 i;

    for (i = 0; i < 6; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xA1, 0x0F);
        sprite_set_sub_image(&sprite, sprite.id, (s16)u, 0, (s16)widths[i],
                             (s16)bitmap_get_height(BITMAP_ID(0xA1, 0x0F)));
        sprite.x = (f32)(x + dx + 0x16);
        sprite.z = 70.0f;
        sprite.y = (f32)(y + 0x12);
        sprite.flags = 10;
        sprite_put(&sprite);
        dx += steps[i];
        u += widths[i];
        if (i == 4) {
            u += 0x14;
        }
    }
}

/* Draws the frame of the course list (sel module) from seven slices of bmp_A1 image 0xF, from (x, y). */
/* @orig main_rel 0x001418EC */
void sel_disp_course_list_frame(s32 x, s32 y) {
    u16 widths[7] = {0x2C, 0x14, 0x14, 0x14, 0x14, 0x14, 0x2C};
    /* port: the original's table has 6 entries and the last iteration reads one past it (the value is
     * not used); a seventh 0 keeps that read in bounds */
    u16 steps[7] = {0x60, 0x52, 0x52, 0x52, 0x52, 0x60, 0};
    FontSprite sprite;
    s32 dx = 0;
    s32 u = 0;
    u32 i;

    for (i = 0; i < 7; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0xA1, 0x0F);
        sprite_set_sub_image(&sprite, sprite.id, (s16)u, 0, (s16)widths[i],
                             (s16)bitmap_get_height(BITMAP_ID(0xA1, 0x0F)));
        sprite.x = (f32)(x + dx + 0x16);
        sprite.z = 70.0f;
        sprite.y = (f32)(y + 0x12);
        sprite.flags = 10;
        sprite_put(&sprite);
        dx += steps[i];
        u += widths[i];
    }
}

/* Writes "Difficulty:" and the difficulty stars of a course. */
/* @orig main_rel 0x00141A80 */
void sel_disp_course_difficulty(s16 course) {
    u8 stars[COURSE_NAME_NUM] = {
        0, 1, 0, 4, 0, 4, 0, 2, 3, 4, 3, 3, 0, 3, 2, 2, 1, 4, 0,
        0, 0, 5, 0, 0, 3, 4, 2, 5, 6, 3, 0, 2, 3, 4, 5, 6, 1, 1, /* the other courses: 0 */
    };
    u8 i;

    font_print_reset();
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_pos(220.0f, 300.0f);
    font_print_add_flags(0x80000000);
    font_print_fit_width(s_sel_labels[SEL_LABEL_DIFFICULTY][(s16)g_language], 100.0f);
    for (i = 1; i <= stars[(course < 0) ? 0 : ((course > COURSE_NAME_NUM - 1) ? COURSE_NAME_NUM - 1 : course)]; i++) {
        font_print_set_pos((f32)(i * 18 + 300), 300.0f);
        font_print("\x81\x9A" /* ★ */);
    }
}

/* Shows that the alternative music of a course's venue can be chosen with Z (venues 1 and 0x11: music
 * 0, venue 4: music 1, once unlocked): bmp_A1 image 0xB (grey while it is off, flashing for 15 frames
 * after Z) and the Z button glyph (pulsing while it is off). */
/* @orig main_rel 0x00141C10 */
void sel_disp_bgm_alt(u8 course) {
    FontSprite sprite;
    GXColor color;
    s32 shown = 0;
    s32 alt = 0;
    u8 v;

    if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_TRIGGER_Z) {
        s_sel_bgm_alt_frame = g_frame_counter;
    }
    if (g_course_venue[course] == 1 || g_course_venue[course] == 0x11) {
        if (progress_is_bgm_unlocked(0)) {
            shown = 1;
            if (g_sel_bgm_alt_a == 1) {
                alt = 1;
            } else {
                alt = 0;
            }
        }
    }
    if (g_course_venue[course] == 4) {
        if (progress_is_bgm_unlocked(1)) {
            shown = 1;
            if (g_sel_bgm_alt_b == 1) {
                alt = 1;
            } else {
                alt = 0;
            }
        }
    }
    if (shown == 0) {
        return;
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0xA1, 0x0B);
    sprite.x = 320.0f;
    sprite.y = 144.0f;
    sprite.z = 10.0f;
    sprite.flags = 10;
    if (alt == 0) {
        sprite.color.b = 0x80;
        sprite.color.g = 0x80;
        sprite.color.r = 0x80;
    }
    if (alt != 0 && (u32)(g_frame_counter - s_sel_bgm_alt_frame) < 15) {
        v = (s32)(128.0f *
                  mathutil_sin(
                      (s16)(s32)(16384.0f + 65536.0f * (f32)((g_frame_counter - s_sel_bgm_alt_frame) % 60) / 60.0f)));
        sprite.color_add.b = v;
        sprite.color_add.g = v;
        sprite.color_add.r = v;
    }
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_pos(320.0f, 168.0f);
    font_print_set_z(9.0f);
    font_print_set_align(9);
    if (alt == 0) {
        v = (s32)(64.0f *
                  (1.0f +
                   mathutil_sin(
                       (s16)(s32)(16384.0f + 65536.0f * (f32)((g_frame_counter - s_sel_bgm_alt_frame) % 60) / 60.0f))) *
                  0.5f);
        color.a = 0;
        color.b = v;
        color.g = v;
        color.r = v;
        font_print_set_color_add(color);
    }
    font_print("\x83\xA4" /* Ζ: the Z button */);
}

/* The number of players with a machine in front of player (0 for a player without one). */
/* @orig main_rel 0x00141F94 */
u8 sel_get_player_slot(u8 player) {
    u8 slot = 0;
    s32 i;

    if (player >= PAD_MAX_CONTROLLERS) {
        return 0;
    }
    if (g_race_setup.players[player].machine == -1) {
        return 0;
    }
    for (i = 0; i < player; i++) {
        if (g_race_setup.players[i].machine != -1) {
            slot++;
        }
    }
    return slot;
}

/* The player in front of whom there are `slot` players with a machine (the inverse of sel_get_player_slot;
 * 0 if there is none). */
/* @orig main_rel 0x00142004 */
u8 sel_get_slot_player(u8 slot) {
    s32 n = -1;
    s32 i;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_race_setup.players[i].machine != -1) {
            n++;
            if (n == slot) {
                return i;
            }
        }
    }
    return 0;
}

/* ---- the race information and the ranking tables of the result screens: data ---- */

/* The fields of a PROGRESS_TIME value (spline.h). */
#define SEL_TIME_MIN(t) (((t) >> 20) & 0xFF)
#define SEL_TIME_SEC(t) (((t) >> 12) & 0xFF)
#define SEL_TIME_MSEC(t) ((t) & 0xFFF)

/* The last part id (boosters 50..74; sel_ranking_disp_row_machine names a custom machine only from valid
 * parts). */
#define SEL_PART_ID_LAST 74

/* .data 0x4244C: what sel_result_disp draws per result screen (SEL_RESULT_*). */
static void (*const s_sel_result_disp_funcs[SEL_RESULT_NUM])(void) = {
    sel_result_disp_time,     sel_result_disp_gp_rank, sel_result_disp_gp_total, sel_result_disp_vs_rank,
    sel_result_disp_vs_total, sel_result_disp_tm_rank, sel_result_disp_tm_input, sel_result_disp_practice,
    sel_result_disp_to_menu,  sel_result_disp_mission, sel_result_disp_none,
};

/* The scissor ranges of the ranking tables (.bss 0x8E428-0x8E443; dtk splits it into 0x8E428, 0x8E43C and
 * the first word of the 0xD8-byte object 0x8E440, whose other bytes nothing references): the result screens
 * point order at the racers to list, sel_ranking_disp sets the ranges for every row and the vertex
 * functions of s_sel_ranking_sprites clip to them. */
typedef struct SelRankingClip {
    /* 0x00 */ const u8* order; /* racer indexes: GameSettings.rank_order or GameSettings.total_order */
    /* 0x04 */ u32 left_x;      /* left part of the rows */
    /* 0x08 */ u32 left_w;
    /* 0x0C */ u32 right_x; /* right part of the rows */
    /* 0x10 */ u32 right_w;
    /* 0x14 */ u32 y; /* the rows */
    /* 0x18 */ u32 h;
} SelRankingClip; /* size = 0x1C (console) */

static SelRankingClip s_sel_ranking_clip;

/* .rodata 0x92C0, 0x9318, 0x9370: the sprites of the ranking rows, clipped to the left part, to the right
 * part and to the rows of the table (SelRankingWork.sprites starts as a copy; some row parts start from
 * these directly). */
static const FontSprite s_sel_ranking_sprites[3] = {
    {0,
     0.0f,
     0.0f,
     0.1f,
     1.0f,
     1.0f,
     0.0f,
     0.0f,
     1.0f,
     1.0f,
     0,
     0,
     1.0f,
     SPRITE_FLAG_VERTEX_FUNC,
     0.0f,
     {0xFF, 0xFF, 0xFF, 0xFF},
     {0x00, 0x00, 0x00, 0x00},
     0,
     0,
     0,
     NULL,
     NULL,
     sel_ranking_vertex_clip_left,
     0.0f},
    {0,
     0.0f,
     0.0f,
     0.1f,
     1.0f,
     1.0f,
     0.0f,
     0.0f,
     1.0f,
     1.0f,
     0,
     0,
     1.0f,
     SPRITE_FLAG_VERTEX_FUNC,
     0.0f,
     {0xFF, 0xFF, 0xFF, 0xFF},
     {0x00, 0x00, 0x00, 0x00},
     0,
     0,
     0,
     NULL,
     NULL,
     sel_ranking_vertex_clip_right,
     0.0f},
    {0,
     0.0f,
     0.0f,
     0.1f,
     1.0f,
     1.0f,
     0.0f,
     0.0f,
     1.0f,
     1.0f,
     0,
     0,
     1.0f,
     SPRITE_FLAG_VERTEX_FUNC,
     0.0f,
     {0xFF, 0xFF, 0xFF, 0xFF},
     {0x00, 0x00, 0x00, 0x00},
     0,
     0,
     0,
     NULL,
     NULL,
     sel_ranking_vertex_clip_rows,
     0.0f},
};

/* .bss 0x8E518 (first word of the 5-byte dtk object): cleared when the record list loads another course;
 * nothing reads it. */
static s32 s_sel_ranking_unk_8E518;
/* .bss 0x8E51C (5th byte of the dtk object 0x8E518): A was pressed while the rows of a result screen still
 * scrolled to the player's row (sel_result_scroll_fast): they scroll faster (sel_ranking_scroll_update). */
static u8 s_sel_result_fast;
/* .bss 0x8E530 / 0x8E534: the first row the ranking tables show (the fraction scrolls the rows): of the race and
 * record tables (a) / of the total tables (b); sel_ranking_scroll_update moves them towards
 * s_sel_ranking_arrow_scroll_a / _b. */
static f32 s_sel_ranking_scroll_a;
static f32 s_sel_ranking_scroll_b;
/* .bss 0x8E538 / 0x8E53C: the row the tables scroll to (a / b): the player's row when a result screen starts,
 * then moved with up / down; the scroll arrows are drawn for it. */
static s32 s_sel_ranking_arrow_scroll_a;
static s32 s_sel_ranking_arrow_scroll_b;
/* .bss 0x8E540 / 0x8E544: a race / total ranking was shown before during this race result (its next start skips
 * the entry animation, SEL_RESULT_SEEN_SKIP; sel_result_clear_scroll clears them). */
static s32 s_sel_result_race_seen;
static s32 s_sel_result_total_seen;
/* .bss 0x8E548: the visible rows of the ranking table (sel_ranking_set_rows, the result screens). */
static u8 s_sel_ranking_rows;
/* .bss 0x8E54C (second word of the 8-byte dtk object 0x8E548): the scroll position of the previous frame
 * (sel_ranking_scroll_update ticks when the first visible row changes). */
static f32 s_sel_ranking_prev_scroll;
/* .bss 0x8E550: the entries of the table (sel_ranking_scroll_update; the down arrow shows while some are below
 * the visible rows). */
static u8 s_sel_ranking_entry_num;
/* .bss 0x8E554: frames after the start of the result screen before the scroll arrows show and the rows follow
 * the cursor (sel_ranking_scroll_update). */
static u32 s_sel_ranking_arrow_delay;
/* .bss 0x8E558 (5th byte of the dtk object 0x8E554): the machine filter of the record list (ranking_build;
 * always RANKING_MACHINE_ALL). */
static u8 s_sel_ranking_machine;
/* .bss 0x8E559: the record column of the record tables and the sort order of the record list (RANKING_SORT_*:
 * 0: total time, 1: maximum speed, 2: best lap; X cycles 0 -> 2 -> 1 -> 0, sel_ranking_records_input). */
static u8 s_sel_ranking_column;

/* A page of characters of the record name entry: num Shift-JIS characters of 2 bytes. */
typedef struct SelNamePage {
    /* 0x0 */ const char* chars;
    /* 0x4 */ s32 num;
} SelNamePage; /* size = 0x8 (console) */

/* The name entry pages of a language (.data 0x42FC4: Japanese, 0x42FE8: the other languages). */
#define SEL_NAME_PAGE_NUM 4
typedef struct SelNamePages {
    /* 0x00 */ SelNamePage pages[SEL_NAME_PAGE_NUM];
    /* 0x20 */ s32 num;
} SelNamePages; /* size = 0x24 (console) */

/* Bytes of SelNameEntry.name that sel_result_tm_input_init clears. */
#define SEL_NAME_ENTRY_LEN 0x13

/* The name entry of a new time attack record (.bss 0x8E570, a 0x24-byte object). */
typedef struct SelNameEntry {
    /* 0x00 */ s32 charset; /* the page of characters (0..3: capital letters, small letters, signs, numbers) */
    /* 0x04 */ s32 cursor;  /* the selected character of the page */
    /* 0x08 */ char name[SEL_NAME_ENTRY_LEN]; /* Shift-JIS, 2 bytes per character */
    /* 0x1B */ u8 pad_1B;
    /* 0x1C */ s32 active; /* 1 while the name of a new record is entered */
    /* 0x20 */ s32 rank;   /* the place of the new record (ranking_get_new_record_rank) */
} SelNameEntry;            /* size = 0x24 */

/* .bss 0x8E564 (second word of the 0x10-byte dtk object 0x8E560): the characters entered. */
static s32 s_sel_name_len;
/* .bss 0x8E568 (bytes 8..15 of the dtk object 0x8E560): the page of characters of the name entry. */
static SelNamePage s_sel_name_page;
/* .bss 0x8E570 */
static SelNameEntry s_sel_name;
/* .bss 0x8E594: the name of the record name entry is full (SEL_NAME_LEN characters; the cursor is kept on the end
 * mark, sel_name_entry_update). */
static u8 s_sel_name_cursor_end;

/* clang-format off */
/* .data 0x42C44: the full-width letters and digits of the Japanese name entry (64 characters):
 * ＡＢＣＤＥＦＧＨＩＪＫＬＭＮＯＰＱＲＳＴＵＶＷＸＹＺａｂｃｄｅｆｇｈｉｊｋｌｍｎｏｐｑｒｓｔｕｖｗｘｙｚ０１２３４５６７８９∫∬ */
static const char s_sel_name_chars_latin_jp[] =
    "\x82\x60\x82\x61\x82\x62\x82\x63\x82\x64\x82\x65\x82\x66\x82\x67\x82\x68\x82\x69\x82\x6A\x82\x6B"
    "\x82\x6C\x82\x6D\x82\x6E\x82\x6F\x82\x70\x82\x71\x82\x72\x82\x73\x82\x74\x82\x75\x82\x76\x82\x77"
    "\x82\x78\x82\x79\x82\x81\x82\x82\x82\x83\x82\x84\x82\x85\x82\x86\x82\x87\x82\x88\x82\x89\x82\x8A"
    "\x82\x8B\x82\x8C\x82\x8D\x82\x8E\x82\x8F\x82\x90\x82\x91\x82\x92\x82\x93\x82\x94\x82\x95\x82\x96"
    "\x82\x97\x82\x98\x82\x99\x82\x9A\x82\x4F\x82\x50\x82\x51\x82\x52\x82\x53\x82\x54\x82\x55\x82\x56"
    "\x82\x57\x82\x58\x81\xE7\x81\xE8";
/* .data 0x42D18: the hiragana of the Japanese name entry (85 characters):
 * あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわゐゑをんがぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽぁぃぅぇぉっゃゅょゎ∫∬ */
static const char s_sel_name_chars_hiragana[] =
    "\x82\xA0\x82\xA2\x82\xA4\x82\xA6\x82\xA8\x82\xA9\x82\xAB\x82\xAD\x82\xAF\x82\xB1\x82\xB3\x82\xB5"
    "\x82\xB7\x82\xB9\x82\xBB\x82\xBD\x82\xBF\x82\xC2\x82\xC4\x82\xC6\x82\xC8\x82\xC9\x82\xCA\x82\xCB"
    "\x82\xCC\x82\xCD\x82\xD0\x82\xD3\x82\xD6\x82\xD9\x82\xDC\x82\xDD\x82\xDE\x82\xDF\x82\xE0\x82\xE2"
    "\x82\xE4\x82\xE6\x82\xE7\x82\xE8\x82\xE9\x82\xEA\x82\xEB\x82\xED\x82\xEE\x82\xEF\x82\xF0\x82\xF1"
    "\x82\xAA\x82\xAC\x82\xAE\x82\xB0\x82\xB2\x82\xB4\x82\xB6\x82\xB8\x82\xBA\x82\xBC\x82\xBE\x82\xC0"
    "\x82\xC3\x82\xC5\x82\xC7\x82\xCE\x82\xD1\x82\xD4\x82\xD7\x82\xDA\x82\xCF\x82\xD2\x82\xD5\x82\xD8"
    "\x82\xDB\x82\x9F\x82\xA1\x82\xA3\x82\xA5\x82\xA7\x82\xC1\x82\xE1\x82\xE3\x82\xE5\x82\xEC\x81\xE7"
    "\x81\xE8";
/* .data 0x42DC4: the katakana of the Japanese name entry (88 characters; へ, べ and ぺ are the hiragana ones):
 * アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフへホマミムメモヤユヨラリルレロワヰヱヲンヴガギグゲゴザジズゼゾダヂヅデドバビブべボパピプぺポァィゥェォヵヶッャュョヮ∫∬ */
static const char s_sel_name_chars_katakana[] =
    "\x83\x41\x83\x43\x83\x45\x83\x47\x83\x49\x83\x4A\x83\x4C\x83\x4E\x83\x50\x83\x52\x83\x54\x83\x56"
    "\x83\x58\x83\x5A\x83\x5C\x83\x5E\x83\x60\x83\x63\x83\x65\x83\x67\x83\x69\x83\x6A\x83\x6B\x83\x6C"
    "\x83\x6D\x83\x6E\x83\x71\x83\x74\x82\xD6\x83\x7A\x83\x7D\x83\x7E\x83\x80\x83\x81\x83\x82\x83\x84"
    "\x83\x86\x83\x88\x83\x89\x83\x8A\x83\x8B\x83\x8C\x83\x8D\x83\x8F\x83\x90\x83\x91\x83\x92\x83\x93"
    "\x83\x94\x83\x4B\x83\x4D\x83\x4F\x83\x51\x83\x53\x83\x55\x83\x57\x83\x59\x83\x5B\x83\x5D\x83\x5F"
    "\x83\x61\x83\x64\x83\x66\x83\x68\x83\x6F\x83\x72\x83\x75\x82\xD7\x83\x7B\x83\x70\x83\x73\x83\x76"
    "\x82\xD8\x83\x7C\x83\x40\x83\x42\x83\x44\x83\x46\x83\x48\x83\x95\x83\x96\x83\x62\x83\x83\x83\x85"
    "\x83\x87\x83\x8E\x81\xE7\x81\xE8";
/* .data 0x42E78: the capital letters of the name entry of the other languages (28 characters):
 * ＡＢＣＤＥＦＧＨＩＪＫＬＭＮＯＰＱＲＳＴＵＶＷＸＹＺ∫∬ */
static const char s_sel_name_chars_caps[] =
    "\x82\x60\x82\x61\x82\x62\x82\x63\x82\x64\x82\x65\x82\x66\x82\x67\x82\x68\x82\x69\x82\x6A\x82\x6B"
    "\x82\x6C\x82\x6D\x82\x6E\x82\x6F\x82\x70\x82\x71\x82\x72\x82\x73\x82\x74\x82\x75\x82\x76\x82\x77"
    "\x82\x78\x82\x79\x81\xE7\x81\xE8";
/* .data 0x42EB4: the small letters (28 characters): ａｂｃｄｅｆｇｈｉｊｋｌｍｎｏｐｑｒｓｔｕｖｗｘｙｚ∫∬ */
static const char s_sel_name_chars_small[] =
    "\x82\x81\x82\x82\x82\x83\x82\x84\x82\x85\x82\x86\x82\x87\x82\x88\x82\x89\x82\x8A\x82\x8B\x82\x8C"
    "\x82\x8D\x82\x8E\x82\x8F\x82\x90\x82\x91\x82\x92\x82\x93\x82\x94\x82\x95\x82\x96\x82\x97\x82\x98"
    "\x82\x99\x82\x9A\x81\xE7\x81\xE8";
/* .data 0x42EF0: the signs (32 characters): ，．？！＋－／＼＝＜＞：；´｀＾＿｜（）［］｛｝＄％＃＆＊＠∫∬ */
static const char s_sel_name_chars_signs[] =
    "\x81\x43\x81\x44\x81\x48\x81\x49\x81\x7B\x81\x7C\x81\x5E\x81\x5F\x81\x81\x81\x83\x81\x84\x81\x46"
    "\x81\x47\x81\x4C\x81\x4D\x81\x4F\x81\x51\x81\x62\x81\x69\x81\x6A\x81\x6D\x81\x6E\x81\x6F\x81\x70"
    "\x81\x90\x81\x93\x81\x94\x81\x95\x81\x96\x81\x97\x81\xE7\x81\xE8";
/* .data 0x42F34: the digits (12 characters): ０１２３４５６７８９∫∬ */
static const char s_sel_name_chars_digits[] =
    "\x82\x4F\x82\x50\x82\x51\x82\x52\x82\x53\x82\x54\x82\x55\x82\x56\x82\x57\x82\x58\x81\xE7\x81\xE8";
/* clang-format on */

/* .data 0x42F50, 0x42F70, 0x42F90, 0x42FB4: the ASCII characters of a registered user name that the time attack
 * name entry takes over as the full-width character at the same index of s_sel_name_chars_caps, _small, _signs
 * and _digits (a space becomes ∫). */
static const char s_sel_name_ascii_caps[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ  ";
static const char s_sel_name_ascii_small[] = "abcdefghijklmnopqrstuvwxyz  ";
static const char s_sel_name_ascii_signs[] = ",.?!+-/\\=<>:;'`^_|()[]{}$%#&*@  ";
static const char s_sel_name_ascii_digits[] = "0123456789  ";

/* .data 0x42FC4: the pages of the Japanese name entry (the signs are s_sel_name_symbols). */
static const SelNamePages s_sel_name_pages_jp = {
    {{s_sel_name_chars_latin_jp, 64},
     {(const char*)s_sel_name_symbols, 38},
     {s_sel_name_chars_hiragana, 85},
     {s_sel_name_chars_katakana, 88}},
    SEL_NAME_PAGE_NUM,
};
/* .data 0x42FE8: the pages of the name entry of the other languages. */
static const SelNamePages s_sel_name_pages_en = {
    {{s_sel_name_chars_caps, 28},
     {s_sel_name_chars_small, 28},
     {s_sel_name_chars_signs, 32},
     {s_sel_name_chars_digits, 12}},
    SEL_NAME_PAGE_NUM,
};
/* The entries the ranking tables list are ranking.c's g_ranking_list (.bss 0x8EF68: ranking_build fills it with
 * the course ranking, main_rel 0x14B500 with the race results). */
_Static_assert(SEL_RANK_ENTRY_NUM <= RANKING_ENTRY_NUM, "the ranking tables list g_ranking_list");

/* The groups of ranking table kinds (the tests are written the way the original evaluates them). */
static inline s32 sel_ranking_is_race(s32 kind) {
    return kind == SEL_RANKING_GP_RACE || kind == SEL_RANKING_VS_RACE || kind == SEL_RANKING_VS_RACE_LIST ||
           kind == SEL_RANKING_PRACTICE;
}
/* TRUE for the time attack record tables: SEL_RANKING_TIME_ATTACK, _TIME_ATTACK_INPUT, _RECORDS_LIST, _DEMO
 * and _RECORDS. */
static inline s32 sel_ranking_is_records(s32 kind) {
    return kind == SEL_RANKING_TIME_ATTACK || kind == SEL_RANKING_TIME_ATTACK_INPUT ||
           kind == SEL_RANKING_RECORDS_LIST || kind == SEL_RANKING_DEMO || kind == SEL_RANKING_RECORDS;
}
/* TRUE for the list tables: SEL_RANKING_VS_RACE_LIST, _RECORDS_LIST and _DEMO. */
static inline s32 sel_ranking_is_list(s32 kind) {
    return kind == SEL_RANKING_VS_RACE_LIST || kind == SEL_RANKING_RECORDS_LIST || kind == SEL_RANKING_DEMO;
}
/* TRUE for the Grand Prix tables SEL_RANKING_GP_RACE and SEL_RANKING_GP_TOTAL. */
static inline s32 sel_ranking_is_gp(s32 kind) { return kind == SEL_RANKING_GP_RACE || kind == SEL_RANKING_GP_TOTAL; }
/* TRUE for the versus tables SEL_RANKING_VS_RACE_LIST, _VS_RACE and _VS_TOTAL. */
static inline s32 sel_ranking_is_vs(s32 kind) {
    return kind == SEL_RANKING_VS_RACE_LIST || kind == SEL_RANKING_VS_RACE || kind == SEL_RANKING_VS_TOTAL;
}
/* TRUE for the total tables SEL_RANKING_GP_TOTAL and SEL_RANKING_VS_TOTAL. */
static inline s32 sel_ranking_is_total(s32 kind) {
    return kind == SEL_RANKING_GP_TOTAL || kind == SEL_RANKING_VS_TOTAL;
}

/* The smaller of a screen coordinate and max, as a float (sel_ranking_disp clamps the scissor ranges). */
static inline f32 sel_min_coord(u32 value, f32 max) { return (f32)value > max ? max : (f32)value; }

/* The pulse of a marked row's text (0xFF, 0..0xFF, 0xFF): green follows a 60-frame sine. */
static inline GXColor sel_ranking_pulse_color(void) {
    GXColor color;

    color.r = 0xFF;
    color.b = 0xFF;
    color.a = 0xFF;
    color.g = (s32)(255.0f *
                    ((1.0f - mathutil_sin((s16)(s32)(65536.0f * (f32)((s32)g_frame_counter_b % 60) / 60.0f))) * 0.5f));
    return color;
}

/* The ordinal suffix of n (cell of bmp_97 image 5: 0 "st", 1 "nd", 2 "rd", 3 "th"). */
static inline u8 sel_ordinal_suffix(s32 n) {
    s32 teen = 0;
    s32 th;
    s32 mod = n % 100;

    if (mod >= 10 && n % 100 <= 20) {
        teen = 1;
    }
    if (teen != 0) {
        return 3;
    }
    th = 0;
    if (mod % 10 >= 4 || mod % 10 == 0) {
        th = 1;
    }
    if (th != 0) {
        return 3;
    }
    return mod % 10 - 1;
}

/* ---- functions ---- */

/* Draws the overlay of the result screen being shown (g_sel_result_screen) on the current screen (bg_win.c). */
/* @orig main_rel 0x001420A4 */
void sel_result_disp(void) { s_sel_result_disp_funcs[g_sel_result_screen](); }

/* The "time" result screen: the race information of the player of this screen (with one screen only), if
 * the screen shows it (g_game_screens_at_goal). */
/* @orig main_rel 0x001420E0 */
void sel_result_disp_time(void) {
    u8 screen = camera_get_current_view();
    u8 bit = 1 << screen;

    if (g_game_settings.players < 1) {
        return;
    }
    if (!(g_game_screens_at_goal & bit)) {
        return;
    }
    sprite_set_wide_center(320);
    if (camera_get_view_num() == 1) {
        sel_time_disp_course(0x25, 0x31, screen);
        sel_time_disp_machine(0x2C, 0x40, screen);
        sel_time_disp_marks(0xDB, 0x14A, screen);
        sel_time_disp_rank(0x39, 0x128, screen);
        sel_time_disp_mode_plate(0x25, 0x31, screen);
        sel_time_disp_laps(0xF2, 0x40, screen);
        sel_time_disp_speed(0xF2, 0x122, screen);
        sel_time_disp_faces(0x2C, 0x15A, screen);
    }
    sprite_clear_wide();
}

/* The course title "[venue] course" at (x, y) and a rail to the right edge after it. */
/* @orig main_rel 0x001421D8 */
void sel_time_disp_course(s32 x, s32 y, u8 screen) {
    const char* venue;
    const char* course;
    s32 text_x;

    (void)screen;
    font_print_reset();
    font_print_set_font(8);
    font_print_add_flags(0x80000000);
    font_print_set_vertex_func(sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_set_align(8);
    font_print_set_scale(0.9583333f, 0.9583333f);
    font_print_set_pos((f32)x, (f32)y);
    font_printf("[");
    venue = g_bg_venue_names[g_course_venue[g_game_settings.course]];
    text_x = (s32)((f32)x + 23.0f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(0.6666667f, 0.6666667f);
    font_print_set_pos((f32)text_x, (f32)y);
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    font_print(venue);
    text_x = (s32)((f32)text_x + font_get_text_width(venue));
    course = g_course_names[g_game_settings.course][g_language];
    text_x += 14;
    font_print_set_font(0x2A);
    font_print_set_gap(0.0f, 0.0f);
    font_print_set_scale(0.5833333f, 0.5833333f);
    font_print_set_pos((f32)text_x, (f32)y);
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    font_print(course);
    text_x = (s32)((f32)text_x + font_get_text_width(course));
    font_print_set_font(8);
    font_print_set_scale(0.9583333f, 0.9583333f);
    font_print_set_pos((f32)text_x, (f32)y);
    font_printf("]");
    text_x = (s32)((f32)text_x + 23.0f);
    sel_disp_rail(text_x, y + 8, 0x254 - text_x, 0);
}

/* The plate of the race mode at the right edge (row of bmp_99 image 1: the Grand Prix difficulties 0..4,
 * 5: modes 0 and 6, 6: mode 2, 7: the others and races with GameSettings flag 0x04000000). */
/* @orig main_rel 0x001424E8 */
void sel_time_disp_mode_plate(s32 x, s32 y, u8 screen) {
    FontSprite sprite;
    s16 row;

    (void)x;
    (void)screen;
    if (g_game_settings.flags & 0x04000000) {
        row = 7;
    } else {
        switch (g_game_settings.race_kind) {
            case 1:
                switch (g_game_settings.cup) {
                    case 1:
                        row = 0;
                        break;
                    case 2:
                        row = 1;
                        break;
                    case 3:
                        row = 2;
                        break;
                    case 4:
                        row = 3;
                        break;
                    case 5:
                        row = 4;
                        break;
                    default:
                        row = 0;
                        break;
                }
                break;
            case 0:
            case 6:
                row = 5;
                break;
            case 2:
                row = 6;
                break;
            default:
                row = 7;
                break;
        }
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x99, 0x01);
    sprite_grid_set(0, 0, 0xA0, 0x10, 1, 8);
    sprite_set_grid_cell(&sprite, sprite.id, 0, row);
    sprite.flags = 7;
    sprite.x = 596.0f;
    sprite.y = (f32)(y - 8);
    sprite_put(&sprite);
}

/* The machine panel: frame, "NAME:" with the pilot, "MACHINE" with the machine's name, the machine model
 * turning in it (orthographic, scissored to the panel) and the colour variant's picture. */
/* @orig main_rel 0x0014267C */
void sel_time_disp_machine(s32 x, s32 y, u8 screen) {
    const s32 marks_x[4] = {26, 35, 156, 165};           /* .rodata 0x93F8 */
    const s32 marks_y[6] = {24, 33, 133, 142, 242, 251}; /* .rodata 0x9408 */
    SelInfoPanel panel;
    FontSprite sprite;
    Mtx44 proj;
    f32 saved_proj[7];
    LightDesc light;
    char parts_buf[32];
    char name_buf[32];
    u32 scissor_x;
    u32 scissor_y;
    u32 scissor_w;
    u32 scissor_h;
    struct SelMachineModel* model;
    CustomMachine* custom;
    s16 picture;
    s16 color;
    s8 machine;
    s8 slot;
    s32 i;

    panel.x = x;
    panel.y = y;
    panel.w = 0xC0;
    panel.h = 0x116;
    panel.inner_w = 0xB4;
    panel.inner_h = 0x10E;
    panel.marks_x = marks_x;
    panel.marks_x_num = 4;
    panel.marks_y = marks_y;
    panel.marks_y_num = 6;
    sel_disp_info_panel(&panel);

    model = car_model_find_player((s8)screen);
    if (model == NULL) {
        for (i = 0; i < 4; i++) {
            model = car_model_find_player((s8)i);
            if (model != NULL) {
                break;
            }
        }
        if (model == NULL) {
            return;
        }
    }

    machine = model->machine;
    picture = sel_machine_get_model(machine);
    font_print_reset();
    font_print_set_font(4);
    font_print_set_uppercase();
    font_print_set_gap(-4.0f, 0.0f);
    font_print_set_color((GXColor){0xC0, 0xC0, 0xC0, 0x00});
    font_print_set_pos((f32)(x + 15), (f32)(y + 16));
    font_print_set_z(40.0f);
    font_printf("NAME:");
    font_print_set_pos((f32)(x + 15), (f32)(y + 32));
    font_print(g_pilot_names[picture]);
    font_print_set_pos((f32)(x + 15), (f32)(y + 54));
    font_printf("MACHINE");
    font_print_set_pos((f32)(x + 15), (f32)(y + 70));
    font_print_set_uppercase();
    if (machine > 40) {
        car_get_custom_machine(model->car);
        if (model != NULL && (custom = car_get_custom_machine(model->car)) != NULL) {
            font_print(sel_get_parts_machine_name(custom->parts[0].part_id, custom->parts[1].part_id,
                                                  custom->parts[2].part_id, parts_buf, 0));
        }
    } else {
        font_print(car_get_display_name(machine, 0, name_buf));
    }

    if (model != NULL) {
        slot = car_model_find_slot_near(model, 0);
        GXGetProjectionv(saved_proj);
        GXGetScissor(&scissor_x, &scissor_y, &scissor_w, &scissor_h);
        C_MTXOrtho(proj, 0.0f, 480.0f, 0.0f, 640.0f, 0.0f, 90000.0f);
        /* port: ultrawide (prog.h): the model is placed in the 640 x 480 screen like the panel's 2D; not recorded as
         * the 2D projection, since saved_proj is loaded again below */
        prog_port_display_projection_unrecorded(proj);
        gxutil_set_projection(proj, GX_ORTHOGRAPHIC);
        light = g_light_menu_desc;
        light.dir.x = 0.3f;
        light.dir.y = 0.7f;
        light.dir.z = -1.0f;
        light_load_single(&light);
        sel_set_scissor_screen(0x30, 0x45, 0xB4, 0x10E);
        mathutil_mtxA_from_translate_xyz(sprite_wide_x(0x8A), 208.0f, -1000.0f);
        mathutil_mtxA_scale_s(-50.0f);
        mathutil_mtxA_scale_xyz(sprite_wide_width(1), 1.0f, 1.0f);
        mathutil_mtxA_rotate_z(-0x8000);
        mathutil_mtxA_rotate_x(-0x4000);
        gxutil_load_mtxa();
        gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
        machine_color_set_custom(car_get_custom_machine(model->car));
        car_model_draw(model, slot, model, 0, (u8)model->color, 1.0f);
        gxutil_set_scissor(scissor_x, scissor_y, scissor_w, scissor_h);
        gxutil_set_projectionv(saved_proj);
    }

    if (model->color < 0) {
        color = 0;
    } else if (model->color > 3) {
        color = 3;
    } else {
        color = model->color;
    }
    sprite = g_font_sprite_default;
    sprite.id = ((u32)g_bitmap_cha_ctgrs[picture] << 8) | (u32)color;
    sprite.x = (f32)(x + 0x60);
    sprite.y = (f32)(y + 0xB);
    sprite.z = 10.0f;
    sprite.alpha = 1.0f;
    sprite.flags = 6;
    sprite_put(&sprite);
}

/* The player's place ("1st", ...; on the screens of mode 2 with the "winner" plates). */
/* @orig main_rel 0x00142BDC */
void sel_time_disp_rank(s32 x, s32 y, u8 screen) {
    FontSprite sprite;
    char text[16];
    s32 rank;
    s32 text_x;
    s32 text_y;
    f32 width;
    u8 suffix;

    rank = sel_result_get_rank(screen);
    if (rank == -1) {
        return;
    }
    /* Race kind 2: rank 0 gets two parts of image 0x30, any other rank a third part; then the number
     * (rank + 1), its suffix cell of image 5 and a fourth part of image 0x30. */
    if (g_game_settings.race_kind == 2) {
        if (rank == 0) {
            sprite = g_font_sprite_default;
            sprite.flags = 6;
            sprite.id = BITMAP_ID(0x97, 0x30);
            sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x30), 0, 0, 0x74, 0x20);
            sprite.x = 140.0f;
            sprite.y = 224.0f;
            sprite_put(&sprite);

            sprite = g_font_sprite_default;
            sprite.flags = 6;
            sprite.id = BITMAP_ID(0x97, 0x30);
            sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x30), 0, 0x20, 0xA0, 0x20);
            sprite.x = 140.0f;
            sprite.y = 254.0f;
            sprite_put(&sprite);
        } else {
            sprite = g_font_sprite_default;
            sprite.flags = 6;
            sprite.id = BITMAP_ID(0x97, 0x30);
            sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x30), 0, 0x40, 0xA0, 0x20);
            sprite.x = 140.0f;
            sprite.y = 256.0f;
            sprite_put(&sprite);
        }
        text_x = x + 0x46;
        text_y = y - 3;
        font_print_reset();
        font_print_set_font(0x13);
        font_print_set_gap(-6.0f, 0.0f);
        font_print_set_z(5.0f);
        font_print_set_align(2);
        font_print_set_pos((f32)text_x, (f32)text_y);
        sprintf(text, "%d", rank + 1);
        font_print(text);
        suffix = sel_ordinal_suffix(rank + 1);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x05);
        sprite_grid_set(0, 0, 0x18, 0x18, 2, 2);
        sprite.x = (f32)(text_x - 4);
        sprite.y = (f32)(text_y + 8);
        sprite.z = 5.0f;
        sprite_set_grid_cell(&sprite, sprite.id, suffix % 2, suffix / 2);
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x30);
        sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x30), 0x74, 0, 0x2C, 0x20);
        sprite.x = (f32)(text_x + 0x1A);
        sprite.y = (f32)(text_y + 6);
        sprite_put(&sprite);
    } else {
        /* Other race kinds: the number at (x, y); its suffix (a 24 x 24 cell of image 5) at x + the number's
         * width - 4. */
        font_print_reset();
        font_print_set_font(0x13);
        font_print_set_gap(-6.0f, 0.0f);
        font_print_set_z(5.0f);
        font_print_set_pos((f32)x, (f32)y);
        sprintf(text, "%d", rank + 1);
        font_print(text);
        width = font_get_text_width(text);
        suffix = sel_ordinal_suffix(rank + 1);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x05);
        sprite_grid_set(0, 0, 0x18, 0x18, 2, 2);
        sprite.z = 5.0f;
        sprite.y = (f32)(y + 7);
        sprite.x = ((f32)x + width) - 4.0f;
        sprite_set_grid_cell(&sprite, sprite.id, suffix % 2, suffix / 2);
        sprite_put(&sprite);
    }
}

/* g_game_screen_destroyed[screen] as icons going left from (x, y): the ones as small icons (bmp_97 image 0x13, 12
 * pixels; with six or more, the sixth and following in a row first and then all of them again a row
 * higher), the tens as larger ones (image 0x12) another row higher. */
/* @orig main_rel 0x0014328C */
void sel_time_disp_marks(s32 x, s32 y, u8 screen) {
    FontSprite sprite;
    s32 count = g_game_screen_destroyed[screen];
    s32 ones = count % 10;
    s32 tens = count / 10;
    s32 i;

    sprite = g_font_sprite_default;
    sprite.y = (f32)y;
    if (ones >= 6) {
        for (i = 6; i <= ones; i++) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x97, 0x13);
            sprite.x = (f32)x - (f32)((i - 1) % 5) * 12.0f;
            sprite.y = (f32)y;
            sprite.flags = 0xF;
            sprite.scale_x *= 12.0f / (f32)bitmap_get_width(sprite.id);
            sprite.scale_y *= 12.0f / (f32)bitmap_get_width(sprite.id);
            sprite_put(&sprite);
        }
        y = (s32)((f32)y - 15.0f);
    }
    if (ones >= 1) {
        for (i = 1; i <= ones; i++) {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x97, 0x13);
            sprite.x = (f32)x - (f32)((i - 1) % 5) * 12.0f;
            sprite.y = (f32)y;
            sprite.flags = 0xF;
            sprite.scale_x *= 12.0f / (f32)bitmap_get_width(sprite.id);
            sprite.scale_y *= 12.0f / (f32)bitmap_get_width(sprite.id);
            sprite_put(&sprite);
        }
        y = (s32)((f32)y - 15.0f);
    }
    for (i = 0; i < tens; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x12);
        sprite.x = (f32)(x - i * 12);
        sprite.y = (f32)y;
        sprite.flags = 0xF;
        sprite.scale_x *= 12.0f / (f32)bitmap_get_width(sprite.id);
        sprite.scale_y *= 12.0f / (f32)bitmap_get_width(sprite.id);
        sprite_put(&sprite);
    }
}

/* The lap times panel: the last laps (up to five, the best one green; with more laps only the best lap),
 * the total time and a bar pulsing between two blues under it. */
/* @orig main_rel 0x00143780 */
void sel_time_disp_laps(s32 x, s32 y, u8 screen) {
    const s32 marks_x[4] = {26, 35, 316, 325};           /* .rodata 0x94B8 */
    const s32 marks_y[6] = {24, 33, 101, 110, 178, 187}; /* .rodata 0x94C8 */
    /* port: the original also fills a third, unused copy of colors (green, cyan, white) */
    const GXColor colors[3] = {{0xA0, 0xFF, 0x00, 0xFF}, {0x00, 0xF0, 0xE6, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}};
    const GXColor row_colors[4] = {
        {0xA0, 0xFF, 0x00, 0xFF}, {0x00, 0x78, 0x73, 0xFF}, {0x00, 0xF0, 0xE6, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}};
    SelInfoPanel panel;
    FontSprite sprite;
    GamePlayerTimes* times;
    GameLapTime* lap;
    GXColor color;
    f32 t;
    f32 u;
    u8 laps;
    s32 i;

    panel.x = x;
    panel.y = y;
    panel.w = 0x162;
    panel.h = 0xDE;
    panel.inner_w = 0x154;
    panel.inner_h = 0xD0;
    panel.marks_x = marks_x;
    panel.marks_x_num = 4;
    panel.marks_y = marks_y;
    panel.marks_y_num = 6;
    sel_disp_info_panel(&panel);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x99, 0x03);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x99, 0x03), 0, 0x6C, 0x60, 0x24);
    sprite.x = (f32)(x + 0x16);
    sprite.z = 30.0f;
    sprite.y = (f32)(y + 0xB3);
    sprite.scale_x *= 0.75f;
    sprite.scale_y *= 0.75f;
    sprite_put(&sprite);

    times = &g_game_player_times[screen];
    laps = game_get_laps();
    if (laps <= 5) {
        for (i = 0; i < laps; i++) {
            if (i < 5) {
                lap = &times->laps[(laps - 1) - i];
                if (lap->frames == times->best_lap.frames && lap->frac == times->best_lap.frac) {
                    color = row_colors[0];
                } else {
                    color = row_colors[3];
                }
                sel_time_disp_lap_time(x + 0x14C, y + 0x12 + i * 0x20, screen, lap->min, lap->sec, lap->msec, color);

                sprite = g_font_sprite_default;
                sprite.id = BITMAP_ID(0x99, 0x03);
                sprite_set_sub_image(&sprite, BITMAP_ID(0x99, 0x03), 0, 0x24, 0x60, 0x24);
                sprite.x = (f32)(x + 0x16);
                sprite.z = 30.0f;
                sprite.y = (f32)(y + 0x10 + i * 0x20);
                sprite.scale_x *= 0.75f;
                sprite.scale_y *= 0.75f;
                sprite.color = color;
                sprite_put(&sprite);

                font_print_reset();
                font_print_set_font(0x13);
                font_print_set_pos((f32)(x + 0x50), (f32)(y + 0x12 + i * 0x20));
                font_print_set_color(color);
                font_print_set_scale(0.75f, 0.75f);
                font_printf("%1d", i + 1);
            }
        }
    } else {
        sprite = g_font_sprite_default;
        sprite.x = (f32)(x + 0x16);
        sprite.y = (f32)(y + 7);
        sprite.z = 30.0f;
        sprite.id = BITMAP_ID(0x99, 0x00);
        sprite_put(&sprite);
        sel_time_disp_lap_time(x + 0x14C, y + 0x12, screen, times->best_lap.min, times->best_lap.sec,
                               times->best_lap.msec, colors[0]);
    }
    sel_time_disp_lap_time(x + 0x14C, y + 0xB3, screen, times->total.min, times->total.sec, times->total.msec,
                           colors[2]);

    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 1);
    sprite.y = (f32)(y + 0xB0);
    sprite.z = 54.0f;
    sprite.id = BITMAP_ID(0x00, 0x12);
    sprite.color = colors[1];
    sprite.scale_x *= 343.0f / (f32)bitmap_get_width(BITMAP_ID(0x00, 0x12));
    sprite.scale_y *= 30.0f / (f32)bitmap_get_height(sprite.id);
    t = (1.0f + mathutil_sin((s16)(s32)(65536.0f * (f32)((s32)g_frame_counter_b % 120) / 120.0f))) * 0.5f;
    u = 1.0f - t;
    sprite.alpha = 0.35f;
    sprite.color.r = (s32)((f32)row_colors[2].r * u + (f32)row_colors[1].r * t);
    sprite.color.g = (s32)((f32)row_colors[2].g * u + (f32)row_colors[1].g * t);
    sprite.color.b = (s32)((f32)row_colors[2].b * u + (f32)row_colors[1].b * t);
    sprite_put(&sprite);
}

/* One lap time "mm'ss"ms" (the font's glyphs for '<' and '=') right-aligned at (x, y) in color. */
/* @orig main_rel 0x00143E7C */
void sel_time_disp_lap_time(s32 x, s32 y, u8 screen, u8 min, u8 sec, u16 msec, GXColor color) {
    (void)screen;
    font_print_reset();
    font_print_set_font(0x13);
    font_print_add_flags(0x80000000);
    font_print_set_align(2);
    font_print_set_color(color);
    font_print_set_gap(-2.0f, 0.0f);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_pos((f32)x, (f32)y);
    font_printf("%02d<%02d=%03d", min, sec, msec);
}

/* The speed panel: the speed of the player's machine in km/h. */
/* @orig main_rel 0x00143F5C */
void sel_time_disp_speed(s32 x, s32 y, u8 screen) {
    const s32 marks_x[4] = {26, 35, 316, 325}; /* .rodata 0x95AC */
    const s32 marks_y[2] = {24, 33};           /* .rodata 0x95BC */
    SelInfoPanel panel;
    FontSprite sprite;
    GXColor color;

    panel.x = x;
    panel.y = y;
    panel.w = 0x162;
    panel.h = 0x34;
    panel.inner_w = 0x154;
    panel.inner_h = 0x2A;
    panel.marks_x = marks_x;
    panel.marks_x_num = 4;
    panel.marks_y = marks_y;
    panel.marks_y_num = 2;
    sel_disp_info_panel(&panel);

    color.r = 0xA0;
    color.g = 0xFF;
    color.b = 0x00;
    color.a = 0xFF;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x99, 0x03);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x99, 0x03), 0, 0x90, 0x60, 0x24);
    sprite.x = (f32)(x + 0x1A);
    sprite.z = 30.0f;
    sprite.y = (f32)(y + 0xE);
    sprite.scale_x *= 0.75f;
    sprite.scale_y *= 0.75f;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(0x13);
    font_print_add_flags(0x80000000);
    font_print_set_align(2);
    font_print_set_pos((f32)(x + 0x14C - bitmap_get_width(BITMAP_ID(0x99, 0x04))), (f32)(y + 0x10));
    font_print_set_color(color);
    font_print_set_scale(0.75f, 0.75f);
    font_printf("%4d", (s32)g_game_player_speed[screen]);

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x99, 0x04);
    sprite.x = (f32)(x + 0x14C);
    sprite.y = (f32)(y + 0x17);
    sprite.z = 30.0f;
    sprite.flags = 7;
    sprite.scale_x *= 0.75f;
    sprite.scale_y *= 0.75f;
    sprite_put(&sprite);
}

/* The faces of the Grand Prix (modes 1 and 6 with more than one racer): a slot per face of face.c's list
 * (with face.c's other layout also placeholder names and licences - development data: racing drivers'
 * names), empty slots up to 4 or 6, the frame of the row and the marker of enemy_ctrl.c's choice. */
/* @orig main_rel 0x00144254 */
void sel_time_disp_faces(s32 x, s32 y, u8 screen) {
    /* .rodata 0x95FC -> .data 0x424D0..: アイルトン　セナ, Ａ．チェザリス　, ネルソン　ピケ　, アラン　プロスト */
    const char* const names[4] = {
        "\x83\x41\x83\x43\x83\x8B\x83\x67\x83\x93\x81\x40\x83\x5A\x83\x69",
        "\x82\x60\x81\x44\x83\x60\x83\x46\x83\x55\x83\x8A\x83\x58\x81\x40",
        "\x83\x6C\x83\x8B\x83\x5C\x83\x93\x81\x40\x83\x73\x83\x50\x81\x40",
        "\x83\x41\x83\x89\x83\x93\x81\x40\x83\x76\x83\x8D\x83\x58\x83\x67",
    };
    /* .rodata 0x960C -> .data 0x42520..: マスターライセンス, ３２級ライセンス, パイロット候補生, ＳＳ級ライセンス */
    const char* const licenses[4] = {
        "\x83\x7D\x83\x58\x83\x5E\x81\x5B\x83\x89\x83\x43\x83\x5A\x83\x93\x83\x58",
        "\x82\x52\x82\x51\x8B\x89\x83\x89\x83\x43\x83\x5A\x83\x93\x83\x58",
        "\x83\x70\x83\x43\x83\x8D\x83\x62\x83\x67\x8C\xF3\x95\xE2\x90\xB6",
        "\x82\x72\x82\x72\x8B\x89\x83\x89\x83\x43\x83\x5A\x83\x93\x83\x58",
    };
    SelHudFaceSlot slots[SEL_HUD_FACE_SLOT_NUM];
    FontSprite sprite;
    char name[0x14];
    const char* license;
    f32 cx;
    f32 cy;
    f32 half;
    s16 chosen;
    u8 count;
    u8 slot_num;
    s32 cell_num;
    s32 i;

    /* Only race kinds 1 and 6 with more than one racer. */
    (void)screen;
    if (g_game_settings.race_kind != 1 && g_game_settings.race_kind != 6) {
        return;
    }
    if (g_game_settings.racers <= 1) {
        return;
    }

    /* Image 6 (image 7 with face_is_players_only) at (x, y + 2), then sel_disp_rail at y + 0x12. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x06) + (face_is_players_only() != 0);
    sprite.x = (f32)x;
    sprite.y = (f32)(y + 2);
    sprite.z = 5.0f;
    sprite_put(&sprite);
    sel_disp_rail(x, y + 0x12, 0x254 - x, 0);

    /* One slot per face, 0x58 apart from x + 0x16; with face_is_players_only each slot also gets a plate
     * with a name and a licence from the tables above ("NO DATA" when the name is empty). */
    count = face_get_slot_count();
    for (i = 0; i < count; i++) {
        slots[i].x = x + 0x16 + i * 0x58;
        slots[i].y = y + 0x1E;
        slots[i].size = 68.0f;
        slots[i].frame_x = x + 0x16 + i * 0x58;
        slots[i].frame_y = y + 0x1A;
        if (face_is_players_only() != 0) {
            half = slots[i].size * 0.5f;
            cy = 10.0f + ((f32)slots[i].y + half);
            cx = (f32)slots[i].x + half;
            mem_set_fast(name, 0, 0x11);
            strncpy(name, names[i], 0x10);
            license = licenses[i];

            sprite = g_font_sprite_default;
            sprite.flags = 6;
            sprite.id = BITMAP_ID(0x00, 0x0C);
            sprite.x = cx;
            sprite.y = 10.0f + cy;
            sprite.z = 1.0f;
            sprite.flags = 6;
            sprite_put_frame(&sprite, 86.0f, 30.0f, 8.0f, 8.0f);
            if (name[0] != 0) {
                font_print_reset();
                font_print_set_pos(cx, 15.0f + cy);
                font_print_set_align(1);
                font_print_set_scale(0.375f, 0.375f);
                font_print_set_style(2);
                font_print_add_flags(0x40000000);
                font_print_set_space_scale(0.5f);
                font_print_fit_width(name, 80.0f);

                font_print_reset();
                font_print_set_pos(cx, 12.0f + (14.0f + cy));
                font_print_set_align(1);
                font_print_set_scale(0.375f, 0.375f);
                font_print_set_style(2);
                font_print_set_space_scale(0.5f);
                font_print_add_flags(0xC0000000);
                font_print_fit_width(license, 80.0f);
            } else {
                font_print_reset();
                font_print_set_pos(cx, 21.0f + cy);
                font_print_set_align(1);
                font_print_set_scale(0.375f, 0.375f);
                font_print_set_style(2);
                font_print_set_space_scale(0.5f);
                font_print_add_flags(0xC0000000);
                font_print("NO DATA");
            }
        }
    }
    /* The faces (hud_draw_faces with the selection screens' images); it returns the placing of the followed
     * racer's face. */
    chosen = hud_draw_faces(slots, count, 0);

    /* Empty slots (images 0x35 and 0x14) after the faces, up to 4 slots with face_is_players_only, else 6. */
    slot_num = (face_is_players_only() != 0) ? 4 : 6;
    for (i = count; i < slot_num; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x35);
        sprite.x = (f32)(x + i * 0x58 + 0x16);
        sprite.y = (f32)(y + 0x1E);
        sprite.z = 10.0f;
        sprite_put(&sprite);

        sprite.id = BITMAP_ID(0x97, 0x14);
        sprite.x = (f32)(x + i * 0x58 + 0x12);
        sprite.y = (f32)(y + 0x1A);
        sprite.z = 2.0f;
        sprite_put(&sprite);
    }

    /* The row's frame: two 22-column parts of image 0x26 (at x 44 and at x 399 or 574) and 3 or 5 parts of
     * image 9 between them (x 144 + 88 * i). */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x26);
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, 0x16, (s16)bitmap_get_height(BITMAP_ID(0x97, 0x26)));
    sprite.x = 44.0f;
    sprite.z = 100.0f;
    sprite.y = (f32)(y + 0x40);
    sprite.flags = 9;
    sprite_put(&sprite);

    cell_num = (face_is_players_only() != 0) ? 3 : 5;
    for (i = 0; i < cell_num; i++) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x09);
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, 0x14, (s16)bitmap_get_height(BITMAP_ID(0x97, 0x09)));
        sprite.x = (f32)(0x90 + i * 0x58);
        sprite.z = 100.0f;
        sprite.y = (f32)(y + 0x40);
        sprite.scale_x *= 1.1f;
        sprite.flags = 10;
        sprite_put(&sprite);
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x26);
    sprite_set_sub_image(&sprite, sprite.id, 0x6E, 0, 0x16, (s16)bitmap_get_height(BITMAP_ID(0x97, 0x26)));
    if (face_is_players_only() != 0) {
        sprite.x = 399.0f;
    } else {
        sprite.x = 574.0f;
    }
    sprite.z = 100.0f;
    sprite.y = (f32)(y + 0x40);
    sprite.flags = 9;
    sprite_put(&sprite);

    /* face_is_players_only: a mark at x 510, image 0xA of category 0x98 pulsing when hud_draw_faces returned
     * 0, else image 8. */
    if (face_is_players_only() != 0) {
        sprite = g_font_sprite_default;
        if (chosen == 0) {
            sprite.id = BITMAP_ID(0x98, 0x0A);
            sprite_color_pulse(60, 50, &sprite.color_add, &sprite.color, 0.85f);
        } else {
            sprite.id = BITMAP_ID(0x98, 0x08);
        }
        sprite.x = 510.0f;
        sprite.z = 100.0f;
        sprite.y = (f32)(y + 0x40);
        sprite.flags = 10;
        sprite_put(&sprite);
    }
}

/* A frame panel (bmp_97 image 0xC stretched to w x h), with rivets (image 0xF) near the top, the bottom and
 * halfway up both sides when it is taller than 56, and its inner area (image 0xD, inner_w x inner_h,
 * centred). */
/* @orig main_rel 0x00144A5C */
void sel_disp_info_panel(const SelInfoPanel* panel) {
    FontSprite sprite;

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x0C);
    sprite.x = (f32)panel->x;
    sprite.y = (f32)panel->y;
    sprite.z = 48.0f;
    sprite_put_frame_tiled(&sprite, 0x28, 0x10, panel->w, panel->h);
    if (panel->h > 0x38) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x0F);
        sprite.x = (f32)(panel->x + 5);
        sprite.y = (f32)(panel->y + 0x1C);
        sprite.z = 46.0f;
        sprite.flags = 10;
        sprite_put(&sprite);
        sprite.x = (f32)(panel->x + 5);
        sprite.y = (f32)(panel->y + (panel->h - 0x1C));
        sprite_put(&sprite);
        sprite.x = (f32)(panel->x + 5);
        sprite.y = (f32)(panel->y + panel->h / 2);
        sprite_put(&sprite);
        sprite.x = (f32)(panel->x + (panel->w - 5));
        sprite.y = (f32)(panel->y + 0x1C);
        sprite_put(&sprite);
        sprite.x = (f32)(panel->x + (panel->w - 5));
        sprite.y = (f32)(panel->y + (panel->h - 0x1C));
        sprite_put(&sprite);
        sprite.x = (f32)(panel->x + (panel->w - 5));
        sprite.y = (f32)(panel->y + panel->h / 2);
        sprite_put(&sprite);
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x0D);
    sprite.x = (f32)(panel->x + (panel->w - panel->inner_w) / 2);
    sprite.y = (f32)(panel->y + (panel->h - panel->inner_h) / 2);
    sprite.z = 55.0f;
    sprite_put_tiled(&sprite, (f32)panel->inner_w, (f32)panel->inner_h);
}

/* The Grand Prix race result: the ranking of the race (racers in GameSettings.rank_order order). */
/* @orig main_rel 0x00144E90 */
void sel_result_disp_gp_rank(void) {
    s_sel_ranking_clip.order = g_game_settings.rank_order;
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_GP_RACE, NULL);
    }
}

/* The Grand Prix total ranking (racers in GameSettings.total_order order). */
/* @orig main_rel 0x00144EE8 */
void sel_result_disp_gp_total(void) {
    s_sel_ranking_clip.order = g_game_settings.total_order;
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_GP_TOTAL, NULL);
    }
}

/* Draws a ranking table (SEL_RANKING_*): the header, then every visible row (plus rows_before / rows_after
 * partly visible ones) from the time attack entries (g_ranking_list) or the race results
 * (GameSettings.results in s_sel_ranking_clip.order), sliding in from the right during the first frames of
 * the result screen, and the scroll arrows. course: NULL (g_game_settings.course) or a pointer to the
 * course byte. */
/* Called by sel_result_disp_gp_rank, sel_result_disp_gp_total, sel_result_disp_tm_rank, sel_result_disp_tm_input,
 * sel_result_disp_vs_rank, sel_result_disp_vs_total, sel_result_disp_practice, sel_record_disp and
 * operation_ranking_update. */
/* @orig main_rel 0x00144F40 */
void sel_ranking_disp(s32 kind, const void* course) {
    SelRankingWork work;
    FontSprite sprite;
    RankingEntry* entry;
    GameRacerResult* result;
    GXColor color;
    GXColor color_add;
    u8 race;
    s32 dx;
    s32 i;
    s32 k;

    /* Race and records tables read scroll a, the other kinds scroll b. */
    sprite_set_wide_center(320);
    mem_set_fast(&work, 0, sizeof(work));
    if (sel_ranking_is_race(kind) || sel_ranking_is_records(kind)) {
        work.scroll = s_sel_ranking_scroll_a;
        work.arrow_scroll = (f32)s_sel_ranking_arrow_scroll_a;
    } else {
        work.scroll = s_sel_ranking_scroll_b;
        work.arrow_scroll = (f32)s_sel_ranking_arrow_scroll_b;
    }
    if (course == NULL) {
        work.course = g_game_settings.course;
    } else {
        work.course = *(const u8*)course;
    }
    /* Image 0x37 of bmp_94 through sprite_put_secondary, then the header. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x37);
    sprite_put_secondary(&sprite);
    sel_ranking_disp_header(kind, &work);
    work.arrow_up_dy = 0;
    work.arrow_down_dy = 0;
    /* The layout per kind: the top y, the row height and the extra rows drawn before and after the visible
     * ones (none in a table of at most 4 rows that is not records, list or GP); records also move the arrows. */
    if (sel_ranking_is_records(kind)) {
        work.top = 0x9E;
        work.row_h = 0x48;
        work.rows_before = 1;
        work.rows_after = 1;
        work.arrow_up_dy = -2;
        work.arrow_down_dy = -4;
    } else if (sel_ranking_is_list(kind)) {
        work.top = 0x68;
        work.row_h = 0x41;
        work.rows_before = 1;
        work.rows_after = 1;
    } else if (sel_ranking_is_gp(kind)) {
        work.top = 0x6C;
        work.row_h = 0x38;
        work.rows_before = 1;
        work.rows_after = 1;
    } else if (s_sel_ranking_rows <= 4) {
        work.top = 0x77;
        work.row_h = 0x48;
        work.rows_before = 0;
        work.rows_after = 0;
    } else {
        work.top = 0x6C;
        work.row_h = 0x38;
        work.rows_before = 1;
        work.rows_after = 1;
    }
    /* Race and records tables have no x shift, the others 10. Sound 0xA9010600 plays when
     * g_frame_counter_b - g_sel_result_start_frame is 0x10. */
    work.x_shift = (sel_ranking_is_race(kind) || sel_ranking_is_records(kind)) ? 0 : 10;
    work.frame = g_frame_counter_b - g_sel_result_start_frame;
    if (work.frame == 0x10) {
        sound_se_play(0xA9010600);
    }

    /* Every row: for records the time attack entry g_ranking_list[row] (rows 0 .. SEL_RANK_ENTRY_NUM - 1),
     * else the racer s_sel_ranking_clip.order[row] (rows 0 .. racers - 1) with its result of the cup race. */
    for (i = -work.rows_before; i < s_sel_ranking_rows + work.rows_after; i++) {
        work.row = (s32)work.scroll + i;
        if (sel_ranking_is_records(kind)) {
            if (!(work.row <= SEL_RANK_ENTRY_NUM - 1 && work.row >= 0)) {
                continue;
            }
            entry = &g_ranking_list[work.row];
            work.face = entry->record.face;
            work.name = entry->record.name;
            work.time = entry->record.time;
            work.lap_time = entry->record.best_lap;
            work.speed = entry->record.max_speed;
            work.machine = entry->record.machine;
            work.energy = entry->record.slider;
            work.parts[0] = entry->record.parts[0];
            work.parts[1] = entry->record.parts[1];
            work.parts[2] = entry->record.parts[2];
        } else if (sel_ranking_is_list(kind)) {
            if (!(work.row <= g_game_settings.racers - 1 && work.row >= 0)) {
                continue;
            }
            work.racer = s_sel_ranking_clip.order[work.row];
            race = g_game_settings.cup_race;
            result = &g_game_settings.results[work.racer];
            work.placing = result->placing[race];
            work.face = result->face;
            work.racer_name = result->name;
            work.machine = result->machine;
            work.time = result->time[race];
        } else {
            if (!(work.row <= g_game_settings.racers - 1 && work.row >= 0)) {
                continue;
            }
            work.racer = s_sel_ranking_clip.order[work.row];
            race = g_game_settings.cup_race;
            result = &g_game_settings.results[work.racer];
            work.placing = result->placing[race];
            work.points = result->points;
            work.wins = result->wins;
            work.face = result->face;
            work.machine = result->machine;
            work.racer_name = result->name;
            for (k = 0; k < SEL_RANKING_RACE_NUM; k++) {
                work.race_points[k] = result->race_points[k];
                work.weighted_score[k] = result->weighted_score[k];
            }
            work.time = result->time[race];
            work.prev_rank = result->prev_rank;
            work.rank = result->rank;
        }

        /* A marked row (sel_ranking_row_is_marked) gets colour 0xFA, 0xDC, 0x82 on its three sprites and no
         * added colour. */
        work.sprites[0] = s_sel_ranking_sprites[0];
        work.sprites[1] = s_sel_ranking_sprites[1];
        work.sprites[2] = s_sel_ranking_sprites[2];
        if (sel_ranking_row_is_marked(kind, &work)) {
            color = (GXColor){0xFA, 0xDC, 0x82, 0xFF};
            color_add = (GXColor){0x00, 0x00, 0x00, 0x00};
            work.sprites[2].color = color;
            work.sprites[1].color = color;
            work.sprites[0].color = color;
            work.sprites[2].color_add = color_add;
            work.sprites[1].color_add = color_add;
            work.sprites[0].color_add = color_add;
        }

        /* the rows slide in from the right: the right part first, then the left part, then the rest */
        dx = 0x22B - work.frame * 40;
        work.slide_x = (dx < 0) ? 0 : ((dx > 0x22B) ? 0x22B : 0x22B - work.frame * 40);
        dx = 0x262 - work.frame * 40;
        work.left_x = work.slide_x + ((dx < 0) ? 0 : ((dx > 0x37) ? 0x37 : 0x262 - work.frame * 40));
        dx = work.frame * 60 - 0x587;
        if (dx < -0x1C7) {
            dx = -0x1C7;
        } else if (dx > 0) {
            dx = 0;
        }
        work.right_x = work.slide_x + dx;
        /* The row's y: top + row_h * (i - the fraction of the scroll). */
        work.y = (s32)((f32)work.top + (f32)work.row_h * ((f32)i - (work.scroll - (f32)(s32)work.scroll)));

        /* The clip rectangles: the left part from x 0 to x_shift + slide_x + 0x78, the right part from there
         * on; both end at x 639 and y 479 at most. */
        s_sel_ranking_clip.left_x = 0;
        s_sel_ranking_clip.left_w = work.x_shift + work.slide_x + 0x78;
        s_sel_ranking_clip.right_x = work.x_shift + work.slide_x + 0x78;
        s_sel_ranking_clip.right_w = 0x280;
        s_sel_ranking_clip.y = work.top - 6;
        s_sel_ranking_clip.h = s_sel_ranking_rows * work.row_h;
        s_sel_ranking_clip.left_x = (u32)sel_min_coord(s_sel_ranking_clip.left_x, 639.0f);
        s_sel_ranking_clip.left_w = (u32)(sel_min_coord(s_sel_ranking_clip.left_x + s_sel_ranking_clip.left_w, 639.0f) -
                                          (f32)s_sel_ranking_clip.left_x);
        s_sel_ranking_clip.right_x = (u32)sel_min_coord(s_sel_ranking_clip.right_x, 639.0f);
        s_sel_ranking_clip.right_w =
            (u32)(sel_min_coord(s_sel_ranking_clip.right_x + s_sel_ranking_clip.right_w, 639.0f) -
                  (f32)s_sel_ranking_clip.right_x);
        s_sel_ranking_clip.y = (u32)sel_min_coord(s_sel_ranking_clip.y, 479.0f);
        s_sel_ranking_clip.h =
            (u32)(sel_min_coord(s_sel_ranking_clip.y + s_sel_ranking_clip.h, 479.0f) - (f32)s_sel_ranking_clip.y);

        /* The row's parts, each function drawing its part for this kind. */
        sel_ranking_disp_row_frame(kind, &work);
        sel_ranking_disp_row_number(kind, &work);
        sel_ranking_disp_row_icon(kind, &work);
        sel_ranking_disp_row_player(kind, &work);
        sel_ranking_disp_row_machine(kind, &work);
        sel_ranking_disp_row_name(kind, &work);
        sel_ranking_disp_row_points(kind, &work);
        sel_ranking_disp_row_energy(kind, &work);
        sel_ranking_disp_row_time(kind, &work);
        sel_ranking_disp_row_wins(kind, &work);
    }
    /* The records header, and the scroll arrows except in MD_TITLE. */
    sel_ranking_disp_records_header(kind, &work);
    if (g_game_mode != MD_TITLE) {
        sel_ranking_disp_arrows(kind, s_sel_ranking_rows, work.row_h, work.top, work.arrow_up_dy, work.arrow_down_dy,
                                work.arrow_scroll);
    }
    sprite_clear_wide();
}

/* Whether a row is highlighted: the first row of the record lists, the new time attack record, the racers
 * of the players (the first GameSettings.players racers). */
/* @orig main_rel 0x00145B58 */
s32 sel_ranking_row_is_marked(s32 kind, SelRankingWork* work) {
    s32 marked;

    if (kind == SEL_RANKING_DEMO || kind == SEL_RANKING_RECORDS) {
        return work->row == 0;
    }
    if (sel_ranking_is_records(kind)) {
        marked = 0;
        if (ranking_is_new_record() && work->row == ranking_get_new_record_rank()) {
            marked = 1;
        }
        return marked;
    }
    return work->racer < g_game_settings.players;
}

/* The header of the ranking table: for the list kinds the course title "[venue] course" centred at the top
 * (measured in a first pass, printed in a second), the course's emblems on both sides and the title plates;
 * for the others sel_ranking_disp_title. */
/* @orig main_rel 0x00145C6C */
void sel_ranking_disp_header(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    const char* text;
    s16 cup;
    s16 index;
    s32 width;
    s32 start_x;
    s32 pass;
    u8 course;

    if (sel_ranking_is_list(kind)) {
        width = 0;
        font_print_reset();
        font_print_add_flags(0x80000000);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        course = work->course;
        /* Pass 0 only measures the title's width; pass 1 prints it from x 320 - width / 2. */
        for (pass = 0; pass <= 1; pass++) {
            start_x = (s32)(320.0f - (f32)(width / 2));
            font_print_set_font(8);
            font_print_set_scale(0.5f, 0.5f);
            if (pass != 0) {
                font_print_set_pos((f32)start_x, 70.0f);
                font_printf("[");
            }
            text = g_bg_venue_names[g_course_venue[course]];
            width = 12;
            font_print_set_font(8);
            font_print_set_scale(0.5f, 0.5f);
            if (pass != 0) {
                font_print_set_pos((f32)(start_x + 12), 70.0f);
                font_print(text);
            }
            width = (s32)((f32)width + font_get_text_width(text));
            font_print_set_font(8);
            font_print_set_scale(0.5f, 0.5f);
            if (pass != 0) {
                font_print_set_pos((f32)(start_x + width), 70.0f);
                font_printf("]");
            }
            text = g_course_names[course][g_language];
            width += 18;
            font_print_set_font(0x2A);
            font_print_set_scale(0.5f, 0.5f);
            if (pass != 0) {
                font_print_set_pos((f32)(start_x + width), 70.0f);
                font_print(text);
            }
            width = (s32)((f32)width + font_get_text_width(text));
        }
        /* The emblems at x 112 and 492: cell index (the course's place in its course list) of the 36 x 36
         * cell grids of images 0 and 6; then the two plates at x 320 (image 4, or 3 for the record kinds,
         * and image 0xB). */
        sel_cup_find_course(work->course, &cup, &index);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x98, 0x00);
        sprite_grid_set(0, 0, 0x24, 0x24, 6, 1);
        sprite_set_grid_cell(&sprite, sprite.id, index, 0);
        sprite.x = 112.0f;
        sprite.y = 30.0f;
        sprite.z = 5.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x98, 0x06);
        sprite_grid_set(0, 0, 0x24, 0x24, 6, 1);
        sprite_set_grid_cell(&sprite, sprite.id, index, 0);
        sprite.x = 492.0f;
        sprite.y = 30.0f;
        sprite.z = 5.0f;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x98, 0x04) - (sel_ranking_is_records(kind) ? 1 : 0);
        sprite.x = 320.0f;
        sprite.y = 33.0f;
        sprite.z = 10.0f;
        sprite.flags = 6;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x98, 0x0B);
        sprite.x = 320.0f;
        sprite.y = 19.0f;
        sprite.z = 20.0f;
        sprite.flags = 6;
        sprite_put(&sprite);
    } else {
        sel_ranking_disp_title(kind, work->course);
    }
}

/* The title plate (bmp_99 image 9) with the table's title and under it the course title "venue course",
 * centred (measured in a first pass, printed in a second). */
/* Called by sel_ranking_disp_header and sel_record_disp. */
/* @orig main_rel 0x001461C8 */
void sel_ranking_disp_title(s32 kind, u8 course) {
    FontSprite sprite;
    const char* text;
    s32 width = 0;
    s32 start_x;
    u8 pass;

    /* The plate at (320, 24), z 50, flags 6; the title in font 0x1D at (320, 29). A kind without a case prints
     * no title. */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x99, 0x09);
    sprite.x = 320.0f;
    sprite.y = 24.0f;
    sprite.z = 50.0f;
    sprite.flags = 6;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(0x1D);
    font_print_set_pos(320.0f, 29.0f);
    font_print_set_align(1);
    font_print_add_flags(0x80000000);
    font_print_set_z(40.0f);
    font_print_set_space_scale(0.5f);
    switch (kind) {
        case SEL_RANKING_GP_RACE:
            font_printf("RESULTS");
            break;
        case SEL_RANKING_GP_TOTAL:
            font_printf("TOTAL RANKING");
            break;
        case SEL_RANKING_VS_RACE:
            font_printf("VS RESULTS");
            break;
        case SEL_RANKING_VS_TOTAL:
            font_printf("VS TOTAL RANKING");
            break;
        case SEL_RANKING_TIME_ATTACK:
        case SEL_RANKING_TIME_ATTACK_INPUT:
        case SEL_RANKING_RECORDS:
            font_printf("TIME ATTACK");
            break;
        case SEL_RANKING_PRACTICE:
            font_printf("PRACTICE");
            break;
    }

    /* Pass 0 only measures: venue name + 10 + course name. Pass 1 prints them at y 72 from x 320 - width / 2,
     * the course name in font 0x2A at scale 0.5833333 with sprite_vtx_outline. */
    for (pass = 0; pass <= 1; pass++) {
        text = g_bg_venue_names[g_course_venue[course]];
        start_x = (s32)(320.0f - (f32)(width / 2));
        width = 0;
        font_print_reset();
        font_print_set_font(0x1E);
        font_print_add_flags(0x80000000);
        font_print_set_z(40.0f);
        font_print_set_align(8);
        font_print_set_space_scale(0.5f);
        font_print_set_gap(-1.0f, 0.0f);
        if (pass != 0) {
            font_print_set_pos((f32)start_x, 72.0f);
            font_print(text);
        }
        width = (s32)((f32)width + font_get_text_width(text));
        text = g_course_names[course][g_language];
        width += 10;
        font_print_reset();
        font_print_set_font(0x2A);
        font_print_set_scale(0.5833333f, 0.5833333f);
        font_print_add_flags(0x80000000);
        font_print_set_z(40.0f);
        font_print_set_align(8);
        font_print_set_space_scale(0.5f);
        font_print_set_gap(-1.0f, 0.0f);
        font_print_set_vertex_func(sprite_vtx_outline);
        font_print_set_vertex_param(1.0f);
        if (pass != 0) {
            font_print_set_pos((f32)(start_x + width), 72.0f);
            font_print(text);
        }
        width = (s32)((f32)width + font_get_text_width(text));
    }
}

/* The frame of a row (bmp_97 images 0x23, 0x09, 0x0A), in the left and the right part of the table (the
 * total tables draw only the first 10 columns of the cell just before the first image 0x0A piece). */
/* @orig main_rel 0x00146550 */
void sel_ranking_disp_row_frame(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    FontSprite part;
    s32 i;

    /* Columns 0..0x11 of image 0x23 in the left part (x left_x + x_shift + 0x20) and columns 0x12..0x23 in
     * the right part (x right_x + 0x24E). */
    sprite = work->sprites[0];
    sprite.id = BITMAP_ID(0x97, 0x23);
    sprite.x = (f32)(work->x_shift + work->left_x + 0x20);
    sprite.y = (f32)work->y;
    sprite.z = 50.0f;
    sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x23), 0, 0, 0x12, 0x30);
    sprite_put(&sprite);

    sprite = work->sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x23);
    sprite.x = (f32)(work->right_x + 0x24E);
    sprite.y = (f32)work->y;
    sprite.z = 50.0f;
    sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x23), 0x12, 0, 0x12, 0x30);
    sprite_put(&sprite);

    /* Cells of image 9 every 20: 3 in the left part, 7 in the right part (the last of them cut to 10 columns
     * in the total tables), then groups of 5, 5 and 4 cells. */
    sprite = work->sprites[0];
    sprite.id = BITMAP_ID(0x97, 0x09);
    sprite.z = 50.0f;
    sprite.y = (f32)work->y;
    for (i = 0; i < 3; i++) {
        sprite.x = (f32)(work->x_shift + i * 20 + work->left_x + 0x32);
        sprite_put(&sprite);
    }

    sprite = work->sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x09);
    sprite.z = 50.0f;
    sprite.y = (f32)work->y;
    for (i = 3; i < 10; i++) {
        sprite.x = (f32)(work->x_shift + i * 20 + work->right_x + 0x32);
        if (i == 9 && sel_ranking_is_total(kind)) {
            part = sprite;
            sprite_set_sub_image(&part, sprite.id, 0, 0, 0xA, 0x30);
            sprite_put(&part);
        } else {
            sprite_put(&sprite);
        }
    }
    for (i = 0; i < 5; i++) {
        sprite.x = (f32)(work->right_x + 0x10E + i * 20);
        sprite_put(&sprite);
    }
    for (i = 0; i < 5; i++) {
        sprite.x = (f32)(work->right_x + 0x186 + i * 20);
        sprite_put(&sprite);
    }
    for (i = 0; i < 4; i++) {
        sprite.x = (f32)(work->right_x + 0x1FE + i * 20);
        sprite_put(&sprite);
    }

    /* Image 0x0A pieces at right_x + 0xFA, 0x172 and 0x1EA, each 20 left of the first cell of a group. */
    sprite = work->sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x0A);
    sprite.x = (f32)(work->right_x + 0xFA);
    sprite.y = (f32)work->y;
    sprite.z = 50.0f;
    sprite_put(&sprite);

    sprite = work->sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x0A);
    sprite.x = (f32)(work->right_x + 0x172);
    sprite.y = (f32)work->y;
    sprite.z = 50.0f;
    sprite_put(&sprite);

    sprite = work->sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x0A);
    sprite.x = (f32)(work->right_x + 0x1EA);
    sprite.y = (f32)work->y;
    sprite.z = 50.0f;
    sprite_put(&sprite);
}

/* The number of the row's place (cell row % 10, row / 10 of bmp_97 image 0x3E, 10 x 4 cells). */
/* @orig main_rel 0x00146B5C */
void sel_ranking_disp_row_number(s32 kind, SelRankingWork* work) {
    FontSprite sprite;

    (void)kind;
    sprite_grid_set(0, 0, 0x24, 0x28, 10, 4);
    sprite = s_sel_ranking_sprites[0];
    sprite.id = BITMAP_ID(0x97, 0x3E);
    sprite.x = (f32)(work->x_shift + work->left_x + 0x37);
    sprite.y = (f32)(work->y + 4);
    sprite.z = 47.0f;
    sprite_set_grid_cell(&sprite, sprite.id, work->row % 10, work->row / 10);
    sprite_put(&sprite);
}

/* The icon of the row: the frame of the record and list kinds, the icon frame, and (with g_sel_result_toggle)
 * the pilot's face or else the machine's icon in the colour of the racer's machine model. */
/* @orig main_rel 0x00146C88 */
void sel_ranking_disp_row_icon(s32 kind, SelRankingWork* work) {
    /* .rodata 0x9710 / 0x9720: the face and machine icon sheets per colour variant */
    const u32 face_ids[4] = {BITMAP_ID(0x97, 0x36), BITMAP_ID(0x97, 0x37), BITMAP_ID(0x97, 0x38),
                             BITMAP_ID(0x97, 0x39)};
    const u32 machine_ids[4] = {BITMAP_ID(0x97, 0x3A), BITMAP_ID(0x97, 0x3B), BITMAP_ID(0x97, 0x3C),
                                BITMAP_ID(0x97, 0x3D)};
    FontSprite sprite;
    struct SelMachineModel* model;
    s32 x;
    s32 y;
    s32 cell;
    u8 color;

    y = work->y + 0x17;
    x = work->x_shift + work->slide_x + 0x78;
    if (sel_ranking_is_list(kind) || sel_ranking_is_records(kind)) {
        sprite = work->sprites[2];
        sprite.id = BITMAP_ID(0x97, 0x18);
        sprite.x = (f32)x;
        sprite.y = (f32)y;
        sprite.z = 46.0f;
        sprite.flags |= 0xA;
        sprite_put(&sprite);
    }

    sprite = work->sprites[2];
    sprite.id = BITMAP_ID(0x97, 0x19);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 45.0f;
    sprite.flags |= 0xA;
    sprite_put(&sprite);

    sprite = work->sprites[2];
    sprite.id = BITMAP_ID(0x97, 0x17);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 40.0f;
    sprite.flags |= 0xA;
    sprite_put(&sprite);

    if (sel_ranking_is_records(kind)) {
        color = 0;
    } else {
        model = car_model_get((s8)work->racer);
        if (model != NULL) {
            color = model->color % 4;
        } else {
            color = 0;
        }
    }

    sprite = s_sel_ranking_sprites[2];
    if (g_sel_result_toggle != 0) {
        sprite.id = face_ids[color];
        sprite_grid_set(0, 0, 0x24, 0x24, 6, 7);
        sprite.x = (f32)x;
        sprite.z = 42.0f;
        cell = work->face;
        sprite.y = (f32)y;
    } else {
        sprite.id = machine_ids[color];
        sprite_grid_set(0, 0, 0x40, 0x40, 6, 7);
        cell = (work->machine > 0x29) ? 0x29 : work->machine;
        sprite.x = (f32)x;
        sprite.y = (f32)(y - 2);
        sprite.z = 38.0f;
    }
    sprite_set_grid_cell(&sprite, sprite.id, cell % 6, cell / 6);
    sprite.flags |= 0xA;
    sprite_put(&sprite);
}

/* The player plate of the VS tables (bmp_99 image 7) and the player's number (bmp_97 image 0x1E for the
 * racers of players, else the grey place number of image 0x1F). */
/* @orig main_rel 0x00147188 */
void sel_ranking_disp_row_player(s32 kind, SelRankingWork* work) {
    FontSprite sprite;

    if (!sel_ranking_is_vs(kind) || sel_ranking_is_list(kind)) {
        return;
    }
    sprite = work->sprites[2];
    sprite.id = BITMAP_ID(0x99, 0x07);
    sprite.x = (f32)(work->slide_x + 0x8A);
    sprite.y = (f32)(work->y + 3);
    sprite.z = 41.0f;
    sprite_put(&sprite);

    sprite = s_sel_ranking_sprites[2];
    if (sel_ranking_row_is_marked(kind, work)) {
        sprite.id = BITMAP_ID(0x97, 0x1E);
        sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
        sprite_set_grid_cell(&sprite, sprite.id, work->racer % 2, work->racer / 2);
    } else {
        sprite.id = BITMAP_ID(0x97, 0x1F);
        sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
        sprite_set_grid_cell(&sprite, sprite.id, work->row % 2, (work->row / 2) % 2);
        if (s_sel_ranking_rows > 4) {
            sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
            sprite.color_add = (GXColor){0xC0, 0xC0, 0xC0, 0x00};
        }
    }
    sprite.x = (f32)(work->slide_x + 0xA4);
    sprite.y = (f32)(work->y + 0x15);
    sprite.z = 33.0f;
    sprite_put(&sprite);
}

/* The machine column of the record and list tables: the frame (bmp_97 image 0x24) and, in the record
 * tables, the pilot's name (with g_sel_result_toggle) or the machine's name (a custom machine named after
 * its parts), pulsing on a marked row. */
/* @orig main_rel 0x00147508 */
void sel_ranking_disp_row_machine(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    char name[0x100];
    GXColor color;
    u32 text_x;
    u32 text_y;
    s16 model;

    text_x = work->right_x + 0xA0;
    text_y = work->y + 0x25;
    if (sel_ranking_is_list(kind) || sel_ranking_is_records(kind)) {
        sprite = work->sprites[1];
        sprite.id = BITMAP_ID(0x97, 0x24);
        sprite.x = (f32)(work->right_x + 0x7E);
        sprite.y = (f32)(work->y + 0x20);
        sprite.z = 48.0f;
        sprite_put(&sprite);
    }
    if (!sel_ranking_is_records(kind)) {
        return;
    }
    font_print_reset();
    font_print_set_font(0x16);
    font_print_add_flags(0x80000000);
    font_print_set_vertex_func(sel_ranking_vertex_clip_right);
    font_print_set_z(47.0f);
    font_print_set_uppercase();
    font_print_set_space_scale(0.5f);
    font_print_set_pos((f32)text_x, (f32)text_y);
    if (sel_ranking_row_is_marked(kind, work)) {
        color = sel_ranking_pulse_color();
        font_print_set_color(color);
    }
    if (g_sel_result_toggle != 0) {
        model = sel_machine_get_model((s16)work->face);
        if (str_equal(g_pilot_names[model], "GOMAR & SHIOH")) {
            font_print("GOMAR , SHIOH");
        } else {
            font_print(g_pilot_names[sel_machine_get_model((s16)work->face)]);
        }
    } else if (work->machine < CARDATA_MACHINE_NUM) {
        font_print(car_get_display_name(work->machine, 0, name));
    } else if (work->parts[0] <= SEL_PART_ID_LAST && work->parts[1] <= SEL_PART_ID_LAST &&
               work->parts[2] <= SEL_PART_ID_LAST) {
        font_print(sel_get_parts_machine_name(work->parts[0], work->parts[1], work->parts[2], name, 0));
    }
}

/* The name column: in the record tables the record's name (Shift-JIS; while the new record's name is being
 * entered with its cursor, the help line of the name entry and the character set), pulsing on a marked row;
 * in the race tables the racer's name, or with g_sel_result_toggle the pilot's name. */
/* @orig main_rel 0x00147A04 */
void sel_ranking_disp_row_name(s32 kind, SelRankingWork* work) {
    /* .rodata 0x9758: the character sets of the name entry per language (.data 0x425E8..) */
    const char* const charsets[4][SEL_LANG_NUM] = {
        {"Capital Letters", "GER Capital Letters", "FRE Capital Letters", "SPA Capital Letters", "ITA Capital Letters",
         "\x89\x70\x90\x94" /* 英数 */},
        {" Small Letters ", "GER Small Letters", "FRE Small Letters", "SPA Small Letters", "ITA Small Letters",
         "\x8B\x4C\x8D\x86" /* 記号 */},
        {"     Signs     ", "GER Signs", "FRE Signs", "SPA Signs", "ITA Signs", "\x82\xA9\x82\xC8" /* かな */},
        {"    Numbers   ", "GER Numbers", "FRE Numbers", "SPA Numbers", "ITA Numbers", "\x83\x4A\x83\x69" /* カナ */},
    };
    /* .rodata 0x97B8: the help line of the name entry per language (.data 0x42748..; the glyphs of the
     * buttons and the stick) */
    const char* const help_lines[SEL_LANG_NUM] = {
        "\x83\xA0 Delete \x83\x9F Enter \x83\xB4[%s]",
        "GER \x83\xA0 Delete \x83\x9F Enter \x83\xB4[%s]",
        "FRE \x83\xA0 Delete \x83\x9F Enter \x83\xB4[%s]",
        "SPA \x83\xA0 Delete \x83\x9F Enter \x83\xB4[%s]",
        "ITA \x83\xA0 Delete \x83\x9F Enter \x83\xB4[%s]",
        "\x83\xA0 \x8F\xC1\x82\xB7 \x83\x9F \x8C\x88\x92\xE8 \x83\xB4[%s]", /* 消す, 決定 */
    };
    char name[0x14];
    char text[0x100];
    GXColor color;
    GXColor color_add;
    char* p;
    size_t len;
    u32 i;
    s32 charset;
    s16 model;
    f32 x;
    f32 y;
    f32 t;

    if (sel_ranking_is_records(kind)) {
        font_print_reset();
        font_print_set_vertex_func(sel_ranking_vertex_split);
        font_print_set_vertex_param(0.0f);
        font_print_set_align(8);
        font_print_set_pos((f32)(work->x_shift + work->right_x + 0xB4), (f32)(work->y + 0x15));
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_z(48.0f);
        name[0x10] = 0;
        strncpy(name, work->name, 0x10);
        if (g_sel_result_screen == SEL_RESULT_TM_INPUT && work->row == ranking_get_new_record_rank()) {
            if (s_sel_name_cursor_end != 0) {
                len = strlen(name);
            } else {
                len = strlen(name) - 2;
            }
        } else {
            len = strlen(name);
        }
        /* the full-width "∵" of the name entry prints as a single space */
        p = name;
        for (i = 0; i < len; i += 2) {
            if (strncmp(p, "\x81\xE7", 2) == 0) {
                strncpy(p, "  ", 2);
                /* port: the original moves the rest of the string with an overlapping strcpy(p + 1, p + 2) */
                memmove(p + 1, p + 2, strlen(p + 2) + 1);
                p += 1;
            } else {
                p += 2;
            }
        }
        if (g_sel_result_screen == SEL_RESULT_TM_INPUT && work->row == ranking_get_new_record_rank()) {
            color = (GXColor){0xFF, 0xFF, 0x00, 0xFF};
            font_print_set_color(color);
            color_add = (GXColor){0x00, 0x00, 0x00, 0x00};
            color_add.g = (s32)(255.0f * mathutil_sin((s16)(g_frame_counter_b << 8)));
            color_add.b = (s32)(255.0f * mathutil_sin((s16)(g_frame_counter_b << 8)));
            font_print_set_color_add(color_add);
            if (s_sel_name_cursor_end != 0) {
                if (g_frame_counter_b % 60 > 10) {
                    strncpy(name + strlen(name), "\x81\xE8", 3);
                }
            } else if (g_frame_counter_b % 60 > 50 && strlen(name) >= 2) {
                name[strlen(name) - 2] = 0;
            }
        }
        font_print(name);

        if (g_sel_result_screen == SEL_RESULT_TM_INPUT && work->row == ranking_get_new_record_rank()) {
            /* port: the original leaves text uninitialised when frame <= 45 (the Japanese window below
             * still draws it) */
            text[0] = 0;
            if ((f32)work->frame > 45.0f) {
                charset = (s_sel_name.charset < 0) ? 0 : ((s_sel_name.charset > 3) ? 3 : s_sel_name.charset);
                sprintf(text, help_lines[g_language], charsets[charset][g_language]);
            }
            font_print_reset();
            font_print_add_flags(0x80000000);
            font_print_set_space_scale(0.5f);
            if (g_language != LANGUAGE_JAPANESE) {
                x = (f32)(work->x_shift + 0x9E);
                y = (f32)(work->y + 0x2E);
                if ((f32)work->frame > 45.0f) {
                    font_print_set_pos(x, y);
                    font_print_set_z(0.01f - 0.0005);
                    font_print_set_scale(0.6666667f, 0.6666667f);
                    font_print_set_align(8);
                    font_print(text);
                    font_draw_panel(NULL, 166.0f + x, y, 348.33334f, 13.333334f + font_get_text_height(text), 0.01f);
                }
            } else {
                t = ((f32)work->frame - 40.0f) / 5.0f;
                font_draw_text_window(NULL, text, (f32)(work->x_shift + 0x122), (f32)(work->y + 0x2E), 0.01f, 20.0f,
                                      (9.0f + 7.0f * ((1.0f >= t) ? t : 1.0f)) / 24.0f);
            }
        }
        return;
    }

    font_print_reset();
    font_print_set_font(0x15);
    font_print_add_flags(0x80000000);
    font_print_set_vertex_func(sel_ranking_vertex_shift);
    if (sel_ranking_is_list(kind) || sel_ranking_is_records(kind)) {
        font_print_set_pos((f32)(work->x_shift + work->right_x + 0xA6), (f32)(work->y + 0xB));
    } else if (sel_ranking_is_gp(kind)) {
        font_print_set_pos((f32)(work->x_shift + work->right_x + 0x96), (f32)(work->y + 0xD));
    } else {
        font_print_set_pos((f32)(work->right_x + 0xC4), (f32)(work->y + 0xD));
    }
    font_print_set_z(47.0f);
    font_print_set_uppercase();
    font_print_set_space_scale(0.5f);
    font_print_set_gap(-1.0f, 0.0f);
    if (sel_ranking_row_is_marked(kind, work)) {
        color = sel_ranking_pulse_color();
        font_print_set_color(color);
    }
    if (g_sel_result_toggle != 0) {
        model = sel_machine_get_model((s16)work->face);
        if (str_equal(g_pilot_names[model], "GOMAR & SHIOH")) {
            font_print_fit_width("GOMAR , SHIOH", 170.0f);
        } else {
            font_print_fit_width(g_pilot_names[sel_machine_get_model((s16)work->face)], 170.0f);
        }
    } else {
        font_print_fit_width(work->racer_name, 170.0f);
    }
}

/* The points of the total tables: the points won in the race ("%03d", GP; "%02d", VS) with the "pts" mark
 * (bmp_99 image 5), unless the racer is still running. */
/* @orig main_rel 0x00148444 */
void sel_ranking_disp_row_points(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    char text[0x100];
    s32 x;
    s32 y;
    s32 width;
    s32 points;

    if (!(sel_ranking_is_vs(kind) || sel_ranking_is_gp(kind))) {
        return;
    }
    if (!sel_ranking_is_total(kind)) {
        return;
    }
    if (work->placing == GAME_RACER_PLACING_RUNNING) {
        return;
    }
    x = work->x_shift + work->right_x + 0x1A7;
    y = work->y + 0xE;
    if (kind == SEL_RANKING_VS_TOTAL) {
        x -= 10;
    }
    font_print_reset();
    font_print_set_font(0x1B);
    font_print_set_vertex_func(sel_ranking_vertex_clip_right);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_z(47.0f);
    font_print_set_align(2);
    if (sel_ranking_is_gp(kind)) {
        points = work->race_points[g_game_settings.cup_race];
    } else {
        points = work->race_points[0];
    }
    if (sel_ranking_is_vs(kind)) {
        sprintf(text, "%02d", (points < 0) ? 0 : ((points > 99) ? 99 : points));
    } else {
        sprintf(text, "%03d", (points < 0) ? 0 : ((points > 999) ? 999 : points));
    }
    font_print(text);
    width = (s32)font_get_text_width(text);

    sprite = s_sel_ranking_sprites[1];
    sprite.id = BITMAP_ID(0x99, 0x05);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x99, 0x05), 0x64, 0, 0xA, 0x10);
    sprite.x = (f32)(x - width);
    sprite.z = 47.0f;
    sprite.y = (f32)y;
    sprite.flags |= 7;
    sprite_put(&sprite);
}

/* The energy gauge of the record tables: the gauge (bmp_97 image 0x1D) and its marker (image 0xB) at
 * SelRankingWork.energy percent. */
/* @orig main_rel 0x00148738 */
void sel_ranking_disp_row_energy(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    s32 x;
    s32 y;

    x = work->x_shift + work->right_x + 0x17F;
    y = work->y + 0x10;
    if (!sel_ranking_is_records(kind)) {
        return;
    }
    sprite = s_sel_ranking_sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x1D);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 46.0f;
    sprite_put(&sprite);

    sprite = s_sel_ranking_sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x0B);
    sprite.x = (f32)(x - 4) + ((f32)work->energy * (f32)(bitmap_get_width(BITMAP_ID(0x97, 0x1D)) - 2)) / 100.0f;
    sprite.y = (f32)(y - 10);
    sprite.z = 45.0f;
    sprite_put(&sprite);
}

/* The time column: "RUNNING" / "DISQUALIFIED" for racers that did not finish; the race time (record tables:
 * the column s_sel_ranking_column selects, maximum speed with the km/h mark); in the total tables the points
 * with the "pts" mark and an arrow with the number of places won or lost since the previous race. */
/* Called by sel_ranking_disp. */
/* @orig main_rel 0x00148950 */
void sel_ranking_disp_row_time(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    char text[0x100];
    s32 points_x;
    s32 text_y;
    u8 diff;

    /* The column's frame, image 0x00 of bmp_97 at x x_shift + right_x + 0x1AB (10 less in SEL_RANKING_VS_TOTAL). */
    sprite = s_sel_ranking_sprites[1];
    sprite.id = BITMAP_ID(0x97, 0x00);
    sprite.x = (f32)(work->x_shift + work->right_x + 0x1AB);
    sprite.y = (f32)(work->y + 0xE);
    if (kind == SEL_RANKING_VS_TOTAL) {
        sprite.x = sprite.x + -10.0f;
    }
    sprite.z = 47.0f;
    sprite_put(&sprite);

    /* The points' x is 0x1BD in SEL_RANKING_VS_TOTAL, 0x1C7 otherwise; the text's y is y + 0xC. */
    points_x = (kind == SEL_RANKING_VS_TOTAL) ? 0x1BD : 0x1C7;
    text_y = work->y + 0xC;
    /* Not in total tables: placing RUNNING or DISQUALIFIED prints that word in font 0x15 instead of a time. */
    if (!sel_ranking_is_total(kind) && work->placing == GAME_RACER_PLACING_RUNNING) {
        font_print_reset();
        font_print_set_font(0x15);
        font_print_add_flags(0x80000000);
        font_print_set_vertex_func(sel_ranking_vertex_shift);
        font_print_set_pos((f32)(work->right_x + 0x1C0), (f32)text_y);
        font_print_set_z(47.0f);
        font_print_set_scale(0.8f, 1.0f);
        font_print_set_gap(-1.0f, 0.0f);
        font_print("RUNNING");
    } else if (!sel_ranking_is_total(kind) && work->placing == GAME_RACER_PLACING_DISQUALIFIED) {
        font_print_reset();
        font_print_set_font(0x15);
        font_print_add_flags(0x80000000);
        font_print_set_vertex_func(sel_ranking_vertex_shift);
        font_print_set_pos((f32)(work->right_x + 0x1C0), (f32)text_y);
        font_print_set_z(47.0f);
        font_print_set_scale(0.8f, 1.0f);
        font_print_set_gap(-1.0f, 0.0f);
        font_print("DISQUALIFIED");
        /* Race and records tables print a time "mm:ss;mmm"; in records, s_sel_ranking_column 1 prints the
         * maximum speed (4 digits) with image 0x04 of bmp_97, column 2 the best lap, the others the time. */
    } else if (sel_ranking_is_race(kind) || sel_ranking_is_records(kind)) {
        if (sel_ranking_is_records(kind)) {
            switch (s_sel_ranking_column) {
                case 1:
                    sprintf(text, "%04d", work->speed);
                    sprite = s_sel_ranking_sprites[1];
                    sprite.id = BITMAP_ID(0x97, 0x04);
                    sprite.x = (f32)(work->x_shift + work->right_x + 0x205);
                    sprite.y = (f32)(work->y + 0x15);
                    sprite.z = 47.0f;
                    sprite_put(&sprite);
                    break;
                case 2:
                    sprintf(text, "%02d:%02d;%03d", SEL_TIME_MIN(work->lap_time), SEL_TIME_SEC(work->lap_time),
                            SEL_TIME_MSEC(work->lap_time));
                    break;
                default:
                    sprintf(text, "%02d:%02d;%03d", SEL_TIME_MIN(work->time), SEL_TIME_SEC(work->time),
                            SEL_TIME_MSEC(work->time));
                    break;
            }
        } else {
            sprintf(text, "%02d:%02d;%03d", SEL_TIME_MIN(work->time), SEL_TIME_SEC(work->time),
                    SEL_TIME_MSEC(work->time));
        }
        font_print_reset();
        font_print_set_font(0x12);
        font_print_add_flags(0x80000000);
        font_print_set_pos((f32)(work->right_x + 0x1C0), (f32)text_y);
        font_print_set_vertex_func(sel_ranking_vertex_clip_right);
        font_print_set_z(47.0f);
        font_print(text);
        /* The other kinds: the points (4 digits) with image 0x21 of bmp_97; when the rank changed, image 0x02
         * (rank grew) or 0x01 (rank fell) with the number of places, the image shown while
         * g_frame_counter_b % 60 > 30 (alpha 1, else 0). */
    } else {
        font_print_reset();
        font_print_set_font(0x12);
        font_print_set_pos((f32)(points_x + work->right_x), (f32)text_y);
        font_print_set_vertex_func(sel_ranking_vertex_clip_right);
        font_print_set_z(47.0f);
        font_printf("%04d", work->points);

        sprite = s_sel_ranking_sprites[1];
        sprite.id = BITMAP_ID(0x97, 0x21);
        sprite.x = (f32)(points_x + work->right_x + 0x42);
        sprite.y = (f32)(work->y + 0xF);
        sprite.z = 47.0f;
        sprite_put(&sprite);

        if (work->prev_rank != work->rank) {
            sprite = s_sel_ranking_sprites[0];
            sprite.x = (f32)(work->left_x + 0x18);
            sprite.y = (f32)(work->y + 0xC);
            sprite.z = 40.0f;
            sprite.alpha = (g_frame_counter_b % 60 > 30) ? 1.0f : 0.0f;
            if (work->prev_rank < work->rank) {
                sprite.id = BITMAP_ID(0x97, 0x02);
                sprite_put(&sprite);
                diff = work->rank - work->prev_rank;
            } else {
                sprite.id = BITMAP_ID(0x97, 0x01);
                sprite_put(&sprite);
                diff = work->prev_rank - work->rank;
            }
            font_print_reset();
            font_print_set_font(0x1A);
            font_print_set_pos((f32)(work->left_x + 0x18), (f32)(work->y + 0x1C));
            font_print_set_vertex_func(sel_ranking_vertex_clip_left);
            font_print_set_z(47.0f);
            font_printf("%2d", diff);
        }
    }
}

/* The wins of the VS total table (from one win on): the plate (bmp_99 image 8), the mark (image 0xC) and the
 * number (at most 99). */
/* @orig main_rel 0x001490FC */
void sel_ranking_disp_row_wins(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    s32 x;
    s32 y;
    s32 wins;

    x = work->right_x + 0x21D;
    y = work->y - 4;
    if (kind != SEL_RANKING_VS_TOTAL) {
        return;
    }
    wins = work->wins;
    if (wins < 1) {
        return;
    }
    sprite = s_sel_ranking_sprites[1];
    sprite.id = BITMAP_ID(0x99, 0x08);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 46.0f;
    sprite_put(&sprite);

    sprite = s_sel_ranking_sprites[1];
    sprite.id = BITMAP_ID(0x99, 0x0C);
    sprite.x = (f32)(x + 0xB);
    sprite.y = (f32)(y + 0xC);
    sprite.z = 45.0f;
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(0x1F);
    font_print_set_align(1);
    font_print_set_pos((f32)(x + 0x22), (f32)(y + 0x18));
    font_print_set_z(44.0f);
    font_print_set_vertex_func(sel_ranking_vertex_clip_right);
    font_printf("%d", (wins >= 99) ? 99 : wins);
}

/* The column header of the record tables (bmp_97 image 0x26 in slices) with the captions and the course's
 * best total time, maximum speed and best lap (ranking_get_course_records); the column of
 * s_sel_ranking_column is left out (the rows show it). */
/* Called by sel_ranking_disp. */
/* @orig main_rel 0x001492E0 */
void sel_ranking_disp_records_header(s32 kind, SelRankingWork* work) {
    FontSprite sprite;
    RankingEntry lap;
    RankingEntry speed;
    RankingEntry best;
    char text[0x100];
    s32 time_x;
    s32 speed_x;
    s32 lap_x;
    s32 x;
    s32 i;

    if (!sel_ranking_is_records(kind)) {
        return;
    }
    /* The plate from slices of image 0x26 of bmp_97 at y 92: the first slice at x 74, nine middle slices
     * 0x28 apart from x 0xA1, the last slice at x 0x209 (where the loop leaves x: 0xA1 + 9 * 0x28). */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x26);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x26), 0, 0, 0x57, 0x28);
    sprite.x = 74.0f;
    sprite.y = 92.0f;
    sprite.z = 60.0f;
    sprite_put(&sprite);
    for (i = 0, x = 0xA1; i < 9; i++, x += 0x28) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x26);
        sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x26), 0x2F, 0, 0x28, 0x28);
        sprite.y = 92.0f;
        sprite.z = 60.0f;
        sprite.x = (f32)x;
        sprite_put(&sprite);
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x97, 0x26);
    sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x26), 0x57, 0, 0x2D, 0x28);
    sprite.x = (f32)x;
    sprite.y = 92.0f;
    sprite.z = 60.0f;
    sprite_put(&sprite);

    ranking_get_course_records(work->course, &best, &speed, &lap);
    /* port: the original leaves the positions unset for a column above 2 (it never is) */
    time_x = -1;
    speed_x = -1;
    lap_x = -1;
    if (s_sel_ranking_column == 0) {
        time_x = -1;
        speed_x = 0x73;
        lap_x = 0x13F;
    }
    if (s_sel_ranking_column == 1) {
        time_x = 0x65;
        speed_x = -1;
        lap_x = 0x146;
    }
    if (s_sel_ranking_column == 2) {
        time_x = 0x6A;
        speed_x = 0x155;
        lap_x = -1;
    }
    /* The captions in font 0x15 at y 105, then the values in font 0x12: the column the rows show is left out
     * (s_sel_ranking_column 0 the total time, 1 the maximum speed, 2 the best lap). */
    if (time_x != -1) {
        font_print_reset();
        font_print_set_font(0x15);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8f, 0.8f);
        font_print_set_pos((f32)time_x, 105.0f);
        font_printf("TOTAL TIME");
    }
    if (speed_x != -1) {
        font_print_reset();
        font_print_set_font(0x15);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8f, 0.8f);
        font_print_set_pos((f32)speed_x, 105.0f);
        font_printf("MAX SPEED");
    }
    if (lap_x != -1) {
        font_print_reset();
        font_print_set_font(0x15);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8f, 0.8f);
        font_print_set_pos((f32)lap_x, 105.0f);
        font_printf("BEST LAP");
    }
    if (time_x != -1) {
        font_print_reset();
        font_print_set_font(0x12);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8f, 0.8f);
        sprintf(text, "%02d:%02d;%03d", SEL_TIME_MIN(best.record.time), SEL_TIME_SEC(best.record.time),
                SEL_TIME_MSEC(best.record.time));
        font_print_set_pos((f32)(time_x + 0x6A), 105.0f);
        font_print(text);
    }
    if (speed_x != -1) {
        font_print_reset();
        font_print_set_font(0x12);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8f, 0.8f);
        sprintf(text, "  %04d", speed.record.max_speed);
        font_print_set_pos((f32)(speed_x + 0x59), 105.0f);
        font_print(text);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x04);
        sprite.x = (f32)(speed_x + 0x9C);
        sprite.y = 110.0f;
        sprite_put(&sprite);
    }
    if (lap_x != -1) {
        font_print_reset();
        font_print_set_font(0x12);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.8f, 0.8f);
        sprintf(text, "%02d:%02d;%03d", SEL_TIME_MIN(lap.record.best_lap), SEL_TIME_SEC(lap.record.best_lap),
                SEL_TIME_MSEC(lap.record.best_lap));
        font_print_set_pos((f32)(lap_x + 0x65), 105.0f);
        font_print(text);
    }
}

/* The scroll arrows of the ranking tables (bmp_97 image 0x1C, flashing), once s_sel_ranking_arrow_delay frames
 * of the result screen have passed: down while entries are below the visible rows, up while the table is
 * scrolled. */
/* @orig main_rel 0x001498B8 */
void sel_ranking_disp_arrows(s32 kind, u8 rows, s32 row_h, s32 top, s32 up_dy, s32 down_dy, f32 scroll) {
    FontSprite sprite;

    if (g_frame_counter_b - g_sel_result_start_frame < s_sel_ranking_arrow_delay) {
        return;
    }
    if (kind == SEL_RANKING_TIME_ATTACK_INPUT) {
        return;
    }
    if (scroll < (f32)(s_sel_ranking_entry_num - rows)) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x1C);
        sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x1C), 0x14, 0, 0x14, 0xC);
        sprite.x = 302.0f;
        sprite.z = 50.0f;
        sprite.y = (f32)(top + (rows * row_h - 6 + down_dy));
        sprite.alpha = (g_frame_counter_b % 60 > 30) ? 1.0f : 0.0f;
        sprite_put(&sprite);
    }
    if (scroll > 0.0f) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x97, 0x1C);
        sprite_set_sub_image(&sprite, BITMAP_ID(0x97, 0x1C), 0, 0, 0x14, 0xC);
        sprite.x = 302.0f;
        sprite.z = 50.0f;
        sprite.y = (f32)(top + up_dy - 0x10);
        sprite.alpha = (g_frame_counter_b % 60 > 30) ? 1.0f : 0.0f;
        sprite_put(&sprite);
    }
}

/* Text vertex function of the name column: slants the text (moves the first two corners 5 pixels right)
 * and clips it to the right part of the rows. */
/* @orig main_rel 0x00149B24 */
void sel_ranking_vertex_shift(FontSprite* sprite, FontVertex* vertices) {
    vertices[0].x += 5.0f;
    vertices[1].x += 5.0f;
    sel_ranking_vertex_clip_right(sprite, vertices);
}

/* Text vertex function of the record names: the font's slant (main_rel 0x5233C) inside the right part of the
 * rows, then the scissor back to the whole screen and clipped to the right part again. */
/* @orig main_rel 0x00149B64 */
void sel_ranking_vertex_split(FontSprite* sprite, FontVertex* vertices) {
    u32 height;
    u32 width;

    sel_set_scissor_screen(s_sel_ranking_clip.right_x, s_sel_ranking_clip.y, s_sel_ranking_clip.right_w,
                           s_sel_ranking_clip.h);
    sprite_vtx_outline(sprite, vertices);
    height = video_get_xfb_height();
    width = video_get_fb_width();
    gxutil_set_scissor(0, 0, width, height);
    sel_ranking_vertex_clip_right(sprite, vertices);
}

/* Sprite vertex function: clips to the left part of the rows. */
/* @orig main_rel 0x00149BF4 */
void sel_ranking_vertex_clip_left(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    sel_set_scissor_screen(s_sel_ranking_clip.left_x, s_sel_ranking_clip.y, s_sel_ranking_clip.left_w,
                           s_sel_ranking_clip.h);
}

/* Sprite vertex function: clips to the right part of the rows. */
/* @orig main_rel 0x00149C2C */
void sel_ranking_vertex_clip_right(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    sel_set_scissor_screen(s_sel_ranking_clip.right_x, s_sel_ranking_clip.y, s_sel_ranking_clip.right_w,
                           s_sel_ranking_clip.h);
}

/* Sprite vertex function: clips to the rows of the table (whole width). */
/* @orig main_rel 0x00149C64 */
void sel_ranking_vertex_clip_rows(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    sel_set_scissor_screen(0, s_sel_ranking_clip.y, 0x280, s_sel_ranking_clip.h);
}

/* Sets the scissor to a rectangle of the 640x480 screen (converted to the frame buffer, squeezed around the
 * centre on the 16:9 screen modes like the sprites). */
/* @orig main_rel 0x00149CA4 */
void sel_set_scissor_screen(u32 x, u32 y, u32 w, u32 h) {
    u32 height;
    u32 width;
    u32 top;
    u32 left;

    sprite_push_wide();
    sprite_set_wide_center(320);
    height = (u32)((f32)(h * video_get_xfb_height()) / 480.0f);
    width = (u32)sprite_wide_width(w);
    top = (u32)((f32)(y * video_get_xfb_height()) / 480.0f);
    left = (u32)sprite_wide_x(x);
    /* port: ultrawide (prog.h): the box moves with the 2D it clips into the 16:9 layout in the middle */
    prog_port_display_scissor(&left, &width);
    gxutil_set_scissor(left, top, width, height);
    sprite_pop_wide();
}

/* The time attack ranking of the race (SEL_RESULT_TM_RANK). */
/* @orig main_rel 0x00149DA4 */
void sel_result_disp_tm_rank(void) {
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_TIME_ATTACK, NULL);
    }
}

/* The time attack ranking while the new record's name is entered (SEL_RESULT_TM_INPUT). */
/* @orig main_rel 0x00149DE8 */
void sel_result_disp_tm_input(void) {
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_TIME_ATTACK_INPUT, NULL);
    }
}

/* The VS race result: the ranking of the race (racers in GameSettings.rank_order order). Afterwards it looks
 * for the best lap and the highest speed of the racers that were not disqualified, and uses neither. */
/* @orig main_rel 0x00149E2C */
void sel_result_disp_vs_rank(void) {
    GameRacerResult* result;
    u32 best_lap;
    u16 max_speed;
    s32 i;

    s_sel_ranking_clip.order = g_game_settings.rank_order;
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_VS_RACE, NULL);
    }
    font_print_reset();
    font_print_set_shadow();
    font_print_set_align(9);
    best_lap = 0x0633B063;
    max_speed = 0;
    for (i = 0; i < g_game_settings.racers; i++) {
        result = &g_game_settings.results[g_game_settings.rank_order[i]];
        if (result->placing[0] != GAME_RACER_PLACING_DISQUALIFIED) {
            if (best_lap > result->best_lap[0]) {
                best_lap = result->best_lap[0];
            }
            if (max_speed < result->max_speed[0]) {
                max_speed = result->max_speed[0];
            }
        }
    }
    (void)best_lap;
    (void)max_speed;
    font_print_clear_shadow();
}

/* The VS total ranking (racers in GameSettings.total_order order). */
/* @orig main_rel 0x00149F04 */
void sel_result_disp_vs_total(void) {
    s_sel_ranking_clip.order = g_game_settings.total_order;
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_VS_TOTAL, NULL);
    }
}

/* The practice result: the ranking of the race (racers in GameSettings.rank_order order). */
/* @orig main_rel 0x00149F5C */
void sel_result_disp_practice(void) {
    s_sel_ranking_clip.order = g_game_settings.rank_order;
    if (g_sel_result_screen == s_sel_result_cur) {
        sel_ranking_disp(SEL_RANKING_PRACTICE, NULL);
    }
}

/* The place of a player in the race (0: first): in time attack (GameSettings.race_kind 2) the place of the new
 * record (-1: none, ranking_get_new_record_rank), else GamePlayerTimes.rank. */
/* @orig main_rel 0x00149FB4 */
s32 sel_result_get_rank(s32 player) {
    GamePlayerTimes* times = &g_game_player_times[player];

    if (g_game_settings.race_kind == 2) {
        return ranking_get_new_record_rank();
    }
    return times->rank;
}

/* The "to_menu" result screen draws nothing. */
/* @orig main_rel 0x0014A000 */
void sel_result_disp_to_menu(void) {}

/* The "mission" result screen draws nothing. */
/* @orig main_rel 0x0014A004 */
void sel_result_disp_mission(void) {}

/* The "none" result screen draws nothing. */
/* @orig main_rel 0x0014A008 */
void sel_result_disp_none(void) {}

/* Makes the next sel_result_update start the requested result screen again. */
/* @orig main_rel 0x0014A00C */
void sel_result_reset(void) {
    g_sel_result_check_record = 1;
    s_sel_result_cur = 0xFF;
}

/* The race result screens, once per frame (installed by game.c): switches to the requested screen
 * (g_sel_result_screen; exit of the old one, init of the new one), draws it (main_rel 0x14A1AC) and, while
 * no racer is busy, runs its update and flips g_sel_result_toggle with Z on controller 1. */
/* @orig main_rel 0x0014A028 */
void sel_result_update(void) {
    s32 run = 1;
    s32 i;

    if (!(g_game_settings.flags & GAME_SETTINGS_FLAG_NO_RESULTS) &&
        (g_game_settings.flags & GAME_SETTINGS_FLAG_RECORD)) {
        if (g_game_result_delay != 0) {
            run = 0;
        } else {
            for (i = 0; i < g_game_settings.players; i++) {
                if (g_game_goal_timers[i] != 0) {
                    run = 0;
                    break;
                }
            }
        }
        if (s_sel_result_cur != g_sel_result_screen) {
            if (s_sel_result_cur != 0xFF) {
                s_sel_result_screens[s_sel_result_cur].exit();
            }
            s_sel_result_cur = g_sel_result_screen;
            g_sel_result_start_frame = g_frame_counter_b;
            s_sel_result_screens[g_sel_result_screen].init();
        }
        sel_ranking_set_rows(g_sel_result_screen);
        if (run != 0) {
            s_sel_result_screens[g_sel_result_screen].update();
            if (g_pad_buttons[0].pressed & PAD_TRIGGER_Z) {
                g_sel_result_toggle ^= 1;
            }
        }
    }
}

/* Clears the scrolling of the ranking tables (game.c calls it when the race result starts, main_rel
 * 0x3B11C): both tables at the top, no table shown yet. */
/* @orig main_rel 0x0014A17C */
void sel_result_clear_scroll(void) {
    s_sel_ranking_arrow_scroll_a = 0;
    s_sel_ranking_scroll_a = 0.0f;
    s_sel_ranking_scroll_b = 0.0f;
    s_sel_ranking_arrow_scroll_b = 0;
    s_sel_result_race_seen = 0;
    s_sel_result_total_seen = 0;
}

/* The visible rows of a ranking table: n entries, at most SEL_RANKING_ROWS_MAX. */
static inline u8 sel_ranking_rows_of(u8 n) { return n < SEL_RANKING_ROWS_MAX ? n : SEL_RANKING_ROWS_MAX; }

/* Sets the visible rows of the ranking table of a result screen (SEL_RESULT_*): SEL_RANKING_ROWS_SHORT in the
 * selection mode (the record list) and on the time attack tables, else the racers (the players on the VS
 * total ranking), at most SEL_RANKING_ROWS_MAX. */
/* @orig main_rel 0x0014A1AC */
void sel_ranking_set_rows(u8 screen) {
    if (g_game_mode == MD_SEL) {
        s_sel_ranking_rows = SEL_RANKING_ROWS_SHORT;
        return;
    }
    switch (screen) {
        case SEL_RESULT_VS_RANK:
            s_sel_ranking_rows = sel_ranking_rows_of(g_game_settings.racers);
            break;
        case SEL_RESULT_VS_TOTAL:
            s_sel_ranking_rows = sel_ranking_rows_of(g_game_settings.players);
            break;
        case SEL_RESULT_TM_RANK:
        case SEL_RESULT_TM_INPUT:
            s_sel_ranking_rows = SEL_RANKING_ROWS_SHORT;
            break;
        default:
            s_sel_ranking_rows = sel_ranking_rows_of(g_game_settings.racers);
            break;
    }
}

/* The "none" result screen (SEL_RESULT_NONE) does nothing. */
/* @orig main_rel 0x0014A278 */
void sel_result_none_init(void) {}

/* The update function of the "none" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014A27C */
void sel_result_none_update(void) {}

/* The exit function of the "none" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014A280 */
void sel_result_none_exit(void) {}

/* The "time" result screen starts: in a race that counts (main_rel 0x3F864) the announcer calls the place of
 * a new time attack record ("1st" .. "30th", sound_number_voice), in the other modes a jingle plays. */
/* @orig main_rel 0x0014A284 */
void sel_result_time_init(void) {
    u8 screen = camera_get_current_view();
    s32 rank;
    s32 place;

    sel_result_get_rank(screen);
    if (game_is_own_scene_or_replay() != 0) {
        if (g_game_settings.race_kind == 2) {
            rank = sel_result_get_rank(screen);
            place = rank + 1;
            if (place <= 30 && place >= 1) {
                sound_number_voice((u8)(rank + 1));
            }
        } else {
            sound_se_play(0xA9071F00);
        }
    }
}

/* The entries of the ranking of the result screen being shown: the players on the VS total ranking, else the
 * racers. */
static inline u8 sel_result_entry_num(void) {
    return (g_sel_result_screen == SEL_RESULT_VS_TOTAL) ? g_game_settings.players : g_game_settings.racers;
}

/* Points a ranking table (scroll / target: s_sel_ranking_scroll_a / _arrow_scroll_a or the _b pair) at row
 * (the place of the player's machine) so that it shows in the upper half of the rows: a table shown before
 * (seen) shows it at once, else the rows start at the bottom and scroll there (sel_ranking_scroll_update). */
static inline void sel_result_scroll_init(s32 seen, s32 row, f32* scroll, s32* target) {
    *target = row;
    *target -= s_sel_ranking_rows / 2 - 1;
    if (seen != 0) {
        if (*target < 0) {
            *target = 0;
        } else if (*target >= g_game_settings.racers - s_sel_ranking_rows) {
            *target = g_game_settings.racers - s_sel_ranking_rows;
        }
        *scroll = (f32)*target;
    } else {
        if (*target < 0) {
            *target = 0;
        } else if (*target >= sel_result_entry_num() - s_sel_ranking_rows) {
            *target = sel_result_entry_num() - s_sel_ranking_rows;
        }
        *scroll = (f32)sel_result_entry_num() - (f32)s_sel_ranking_rows;
    }
}

/* Switches to the ranking of the race (screen: SEL_RESULT_GP_RANK, _VS_RANK or _PRACTICE), pointed at the
 * place of the player's machine in the race. */
static inline void sel_result_show_race(u8 screen) {
    g_sel_result_screen = screen;
    s_sel_result_fast = 0;
    if (g_game_mode == MD_SEL) {
        s_sel_ranking_rows = SEL_RANKING_ROWS_SHORT;
    } else {
        s_sel_ranking_rows = sel_ranking_rows_of(g_game_settings.racers);
    }
    sel_result_scroll_init(s_sel_result_race_seen,
                           g_game_settings.results[car_get_main_player()].placing[g_game_settings.cup_race],
                           &s_sel_ranking_scroll_a, &s_sel_ranking_arrow_scroll_a);
}

/* Switches to a total ranking (screen: SEL_RESULT_GP_TOTAL, or SEL_RESULT_VS_TOTAL with the players only),
 * pointed at the player's machine (GameRacerResult.prev_rank, after game.c main_rel 0x3F2A0). */
static inline void sel_result_show_total(u8 screen) {
    g_sel_result_screen = screen;
    s_sel_result_fast = 0;
    if (g_game_mode == MD_SEL) {
        s_sel_ranking_rows = SEL_RANKING_ROWS_SHORT;
    } else if (screen == SEL_RESULT_VS_TOTAL) {
        s_sel_ranking_rows = sel_ranking_rows_of(g_game_settings.players);
    } else {
        s_sel_ranking_rows = sel_ranking_rows_of(g_game_settings.racers);
    }
    game_calc_total_ranking();
    sel_result_scroll_init(s_sel_result_total_seen, g_game_settings.results[car_get_main_player()].prev_rank,
                           &s_sel_ranking_scroll_b, &s_sel_ranking_arrow_scroll_b);
}

/* The "time" result screen, every frame: A (unless game.c's g_game_leaving is set) moves on to the next
 * screen of the mode (GameSettings.race_kind 1: Grand Prix ranking, 0 and 6: VS ranking, 2: the time attack
 * name entry; races with GameSettings flag 0x04000000: the practice ranking with 2 racers or more). */
/* @orig main_rel 0x0014A328 */
void sel_result_time_update(void) {
    if (g_game_leaving != 0) {
        return;
    }
    if (!(g_pad_buttons[0].pressed & PAD_BUTTON_A)) {
        return;
    }
    if (g_game_settings.flags & 0x04000000) {
        if (g_game_settings.racers >= 2) {
            sel_result_show_race(SEL_RESULT_PRACTICE);
        } else {
            g_sel_result_screen = SEL_RESULT_TO_MENU;
        }
        return;
    }
    switch (g_game_settings.race_kind) {
        case 1:
            sel_result_show_race(SEL_RESULT_GP_RANK);
            break;
        case 2:
            g_sel_result_screen = SEL_RESULT_TM_INPUT;
            break;
        case 0:
        case 6:
            sel_result_show_race(SEL_RESULT_VS_RANK);
            break;
        default:
            g_sel_result_screen = SEL_RESULT_TO_MENU;
            break;
    }
}

/* The exit function of the "time" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014A9CC */
void sel_result_time_exit(void) {}

/* The table has arrived at its target row (within 0.1 rows). */
static inline s32 sel_ranking_scroll_arrived(f32 scroll, s32 target) {
    if (scroll > 0.1f + (f32)target) {
        return 0;
    }
    if (scroll < (f32)target - 0.1f) {
        return 0;
    }
    return 1;
}

/* A scroll position limited to the rows of the table (0 .. entries - visible rows). */
static inline f32 sel_ranking_scroll_clamp(f32 scroll) {
    if (scroll < 0.0f) {
        return 0.0f;
    }
    if (scroll > (f32)(s_sel_ranking_entry_num - s_sel_ranking_rows)) {
        return (f32)(s_sel_ranking_entry_num - s_sel_ranking_rows);
    }
    return scroll;
}

/* Scrolls a ranking table of entry_num entries (total: the total tables' s_sel_ranking_scroll_b, else _a)
 * towards its target row, timed from the start of the result screen: nothing before start_delay frames; until
 * follow_delay the rows glide there (smooth: by a part of the distance, faster after A, s_sel_result_fast; else
 * 0.05 rows per frame) with a tick per row, and arriving ends this phase; afterwards up / down on controller 1
 * move the target and the rows follow it. unused is not used. */
/* @orig main_rel 0x0014A9D0 */
void sel_ranking_scroll_update(u8 entry_num, s32 smooth, u32 start_delay, u32 follow_delay, s32 unused, s32 total) {
    f32* scroll;
    s32* target;
    f32 step;
    f32 value;
    u32 elapsed;

    (void)unused;
    s_sel_ranking_entry_num = entry_num;
    s_sel_ranking_arrow_delay = follow_delay;
    if (total != 0) {
        scroll = &s_sel_ranking_scroll_b;
        target = &s_sel_ranking_arrow_scroll_b;
    } else {
        scroll = &s_sel_ranking_scroll_a;
        target = &s_sel_ranking_arrow_scroll_a;
    }

    if (g_frame_counter_b - g_sel_result_start_frame > follow_delay) {
        if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_STICK_UP)) {
            if (*target > 0) {
                *target -= 1;
                sound_se_play(0xA9010400);
            }
        } else if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_STICK_DOWN)) {
            if (*target < s_sel_ranking_entry_num - s_sel_ranking_rows) {
                *target += 1;
                sound_se_play(0xA9010400);
            }
        }
    }

    elapsed = g_frame_counter_b - g_sel_result_start_frame;
    if (elapsed <= start_delay) {
        return;
    }
    if (elapsed >= s_sel_ranking_arrow_delay) {
        /* following the target */
        *scroll = *scroll + 0.2f * ((f32)*target - *scroll);
        *scroll = sel_ranking_scroll_clamp(*scroll);
        if (sel_ranking_scroll_arrived(*scroll, *target)) {
            *scroll = (f32)*target;
        }
        return;
    }

    /* gliding to the target */
    if (smooth != 0) {
        step = (s_sel_result_fast != 0) ? 0.06f : 0.015f;
        value = step * ((f32)*target - *scroll);
        if (value < 0.0f) {
            if (value > -0.1f) {
                value = -0.1f;
            }
        } else if (value < 0.1f) {
            value = 0.1f;
        }
        *scroll += value;
    } else if ((f32)*target > *scroll) {
        value = *scroll + 0.05f;
        if (value >= (f32)*target) {
            value = (f32)*target;
        }
        *scroll = value;
    } else if ((f32)*target < *scroll) {
        value = *scroll - 0.05f;
        if (value <= (f32)*target) {
            value = (f32)*target;
        }
        *scroll = value;
    }
    *scroll = sel_ranking_scroll_clamp(*scroll);
    if ((s32)s_sel_ranking_prev_scroll != (s32)*scroll) {
        sound_se_play(0xA9010500);
    }
    s_sel_ranking_prev_scroll = *scroll;
    if (sel_ranking_scroll_arrived(*scroll, *target)) {
        *scroll = (f32)*target;
        g_sel_result_start_frame = g_frame_counter_b - s_sel_ranking_arrow_delay;
    }
}

/* A ranking shown before during this race result starts at the end of its entry animation. */
static inline void sel_result_skip_seen(s32* seen) {
    if (*seen != 0) {
        g_sel_result_start_frame = g_frame_counter_b - SEL_RESULT_SEEN_SKIP;
    }
    if (*seen == 0) {
        *seen = 1;
    }
}

/* A on controller 1 (without START on any controller) on a ranking screen. */
static inline s32 sel_result_accept_pressed(void) {
    return (g_pad_buttons[0].pressed & PAD_BUTTON_A) && !(g_pad_buttons_all.pressed & PAD_BUTTON_START);
}

/* A leaves the ranking screen (else it only speeds the scrolling up, sel_result_scroll_fast). */
static inline s32 sel_result_can_leave(void) {
    return g_frame_counter_b - g_sel_result_start_frame >= SEL_RESULT_ACCEPT_DELAY;
}

/* The Grand Prix race ranking starts. */
/* @orig main_rel 0x0014AE94 */
void sel_result_gp_rank_init(void) { sel_result_skip_seen(&s_sel_result_race_seen); }

/* The Grand Prix race ranking, every frame: scrolling; A: the total ranking, B: back to the "time" screen. */
/* @orig main_rel 0x0014AED4 */
void sel_result_gp_rank_update(void) {
    sel_ranking_scroll_update(sel_result_entry_num(), 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 1, 0);
    if (sel_result_accept_pressed()) {
        if (sel_result_can_leave()) {
            sel_result_show_total(SEL_RESULT_GP_TOTAL);
            sound_se_play(0xA9010400);
        } else {
            sel_result_scroll_fast();
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        g_sel_result_screen = SEL_RESULT_TIME;
        sound_se_play(0xA9010400);
    }
}

/* The exit function of the "gp_rank" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014B1B8 */
void sel_result_gp_rank_exit(void) {}

/* The Grand Prix total ranking starts. */
/* @orig main_rel 0x0014B1BC */
void sel_result_gp_total_init(void) { sel_result_skip_seen(&s_sel_result_total_seen); }

/* The Grand Prix total ranking, every frame: scrolling; A: to the menu, B: back to the race ranking. */
/* @orig main_rel 0x0014B1FC */
void sel_result_gp_total_update(void) {
    game_calc_total_ranking();
    if (g_game_leaving != 0) {
        return;
    }
    sel_ranking_scroll_update(sel_result_entry_num(), 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 0, 1);
    if (sel_result_accept_pressed()) {
        if (sel_result_can_leave()) {
            g_sel_result_screen = SEL_RESULT_TO_MENU;
            sound_se_play(0xA9010400);
        } else {
            sel_result_scroll_fast();
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        sel_result_show_race(SEL_RESULT_GP_RANK);
        sound_se_play(0xA9010400);
    }
}

/* The exit function of the "gp_total" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014B4FC */
void sel_result_gp_total_exit(void) {}

/* A racer index of GameSettings.rank_order that has no result (0xFF: none). */
static const GameRacerResult s_sel_no_result;

/* The VS race ranking starts: copies the time, best lap, maximum speed, face and GameRacerResult.slider of the
 * race of the first SEL_RANK_ENTRY_NUM places into g_ranking_list (record.machine: the racer index), plays
 * the result music in a race that counts (main_rel 0x3F864). */
/* @orig main_rel 0x0014B500 */
void sel_result_vs_rank_init(void) {
    RankingEntry* entry = g_ranking_list;
    const GameRacerResult* result;
    u8 race = g_game_settings.cup_race;
    s32 i;

    for (i = 0; i < SEL_RANK_ENTRY_NUM; i++, entry++) {
        entry->record.machine = g_game_settings.rank_order[i];
        /* port: an unused place (0xFF) made the original read whatever follows the results */
        result = (entry->record.machine < GAME_RACER_RESULT_NUM) ? &g_game_settings.results[entry->record.machine]
                                                                 : &s_sel_no_result;
        entry->record.time = result->time[race];
        entry->record.best_lap = result->best_lap[race];
        entry->record.max_speed = result->max_speed[race];
        entry->record.face = result->face;
        entry->record.slider = result->slider;
    }
    if (game_is_own_scene_or_replay() != 0) {
        sound_se_play(0xA9070000);
    }
    sel_result_skip_seen(&s_sel_result_race_seen);
}

/* The VS race ranking, every frame (unless g_game_leaving): scrolling; A: the VS total ranking. */
/* @orig main_rel 0x0014B62C */
void sel_result_vs_rank_update(void) {
    if (g_game_leaving != 0) {
        return;
    }
    sel_ranking_scroll_update(sel_result_entry_num(), 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 1, 0);
    if (sel_result_accept_pressed()) {
        if (sel_result_can_leave()) {
            sel_result_show_total(SEL_RESULT_VS_TOTAL);
            sound_se_play(0xA9010400);
        } else {
            sel_result_scroll_fast();
        }
    }
}

/* The exit function of the "vs_rank" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014B8F8 */
void sel_result_vs_rank_exit(void) {}

/* The VS total ranking starts. */
/* @orig main_rel 0x0014B8FC */
void sel_result_vs_total_init(void) { sel_result_skip_seen(&s_sel_result_total_seen); }

/* The VS total ranking, every frame: scrolling; A: to the menu, B: back to the VS race ranking. */
/* @orig main_rel 0x0014B93C */
void sel_result_vs_total_update(void) {
    game_calc_total_ranking();
    if (g_game_leaving != 0) {
        return;
    }
    sel_ranking_scroll_update(sel_result_entry_num(), 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 0, 1);
    if (sel_result_accept_pressed()) {
        if (sel_result_can_leave()) {
            g_sel_result_screen = SEL_RESULT_TO_MENU;
            sound_se_play(0xA9010400);
        } else {
            sel_result_scroll_fast();
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        sel_result_show_race(SEL_RESULT_VS_RANK);
        sound_se_play(0xA9010400);
    }
}

/* The exit function of the "vs_total" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014BC3C */
void sel_result_vs_total_exit(void) {}

/* Puts the record list back to its first row (the target clamped like a player's row, the rows at the top). */
static inline void sel_ranking_records_top(void) {
    s32 row;

    s_sel_ranking_arrow_scroll_a = 0;
    s_sel_ranking_arrow_scroll_a -= s_sel_ranking_rows / 2 - 1;
    if (s_sel_ranking_arrow_scroll_a < 0) {
        row = 0;
    } else if (s_sel_ranking_arrow_scroll_a > SEL_RANK_ENTRY_NUM - s_sel_ranking_rows) {
        row = SEL_RANK_ENTRY_NUM - s_sel_ranking_rows;
    } else {
        row = s_sel_ranking_arrow_scroll_a;
    }
    s_sel_ranking_arrow_scroll_a = row;
}

/* The record list of a course starts (the sel module's record screen, the title module's attract ranking;
 * the rows are set before with sel_ranking_set_rows): at the top, then as the time attack ranking. */
/* @orig main_rel 0x0014BC40 */
void sel_ranking_records_init(void) {
    sel_ranking_records_top();
    s_sel_ranking_scroll_a = 0.0f;
    g_sel_result_start_frame = g_frame_counter_b;
    sel_result_tm_rank_init();
}

/* The record list, every frame: left / right change the course, X the record column
 * (sel_ranking_records_input), Z on the controller flips g_sel_result_toggle, the rows scroll. */
/* @orig main_rel 0x0014BCBC */
void sel_ranking_records_update(void* course, s16 pad) {
    sel_ranking_records_input(pad, (u8*)course, 1);
    if (g_pad_buttons[pad].pressed & PAD_TRIGGER_Z) {
        g_sel_result_toggle ^= 1;
    }
    sel_ranking_scroll_update(SEL_RANK_ENTRY_NUM, 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 0, 0);
}

/* Left / right on the controller change the course of the record list (without the record column). */
/* @orig main_rel 0x0014BD44 */
void sel_ranking_records_select_course(u8* course, u8 port) { sel_ranking_records_input(port, course, 0); }

/* The record list ends. */
/* @orig main_rel 0x0014BD74 */
void sel_ranking_records_exit(void) { sel_result_tm_rank_exit(); }

/* Reloads the records of the course into the list (after they were erased) and shows its top. */
/* @orig main_rel 0x0014BD94 */
void sel_ranking_records_reload(u8* course) {
    sel_ranking_records_top();
    s_sel_ranking_scroll_a = 0.0f;
    ranking_load(*course);
    ranking_build(s_sel_ranking_machine, s_sel_ranking_column);
    s_sel_ranking_unk_8E518 = 0;
    (void)s_sel_ranking_unk_8E518; /* port: never read by the game; silences -Wunused-but-set-global */
    g_sel_result_start_frame = g_frame_counter_b;
}

/* The time attack ranking starts: the records of every machine sorted by the total time; a jingle in a race. */
/* @orig main_rel 0x0014BE30 */
void sel_result_tm_rank_init(void) {
    s_sel_ranking_machine = RANKING_MACHINE_ALL;
    s_sel_ranking_column = RANKING_SORT_TIME;
    ranking_build(RANKING_MACHINE_ALL, RANKING_SORT_TIME);
    g_sel_result_start_frame = g_frame_counter_b;
    if (g_game_mode == MD_GAME) {
        sound_se_play(0xA9072000);
    }
    sel_result_skip_seen(&s_sel_result_race_seen);
}

/* The time attack ranking, every frame: X changes the record column, the rows scroll; unless g_game_leaving:
 * A: to the menu, B: back to the "time" screen. */
/* @orig main_rel 0x0014BED0 */
void sel_result_tm_rank_update(void) {
    sel_ranking_records_input(0, NULL, 1);
    sel_ranking_scroll_update(SEL_RANK_ENTRY_NUM, 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 1, 0);
    if (g_game_leaving != 0) {
        return;
    }
    if (sel_result_accept_pressed()) {
        if (sel_result_can_leave()) {
            g_sel_result_screen = SEL_RESULT_TO_MENU;
            sound_se_play(0xA9010400);
        } else {
            sel_result_scroll_fast();
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        g_sel_result_screen = SEL_RESULT_TIME;
        sound_se_play(0xA9010400);
    }
}

/* The time attack ranking ends: unless the "time" screen follows, the name entry looks for a new record again
 * when it starts the next time. */
/* @orig main_rel 0x0014BFB8 */
void sel_result_tm_rank_exit(void) {
    if (g_sel_result_screen != SEL_RESULT_TIME) {
        g_sel_result_check_record = 1;
    }
}

/* Courses per cup (sel_cup_get_course index 0..5) and the AX cup, whose courses unlock one by one. */
#define SEL_RECORDS_CUP_COURSE_LAST 5
#define SEL_RECORDS_CUP_AX 5

/* The controls of the record list on controller pad: with course, left / right (not while up or down is held)
 * go to the previous / next course of its cup that is available (the AX courses once unlocked), flash the
 * arrow, reload the list at the top; with sortable, X cycles the record column (and re-sorts the list). */
/* @orig main_rel 0x0014BFD8 */
void sel_ranking_records_input(s16 pad, u8* course, s32 sortable) {
    PadButtons* buttons = &g_pad_buttons[pad];
    s32 vertical = 0;
    s32 left;
    s32 right;
    s32 sort_pressed;
    s32 machine_changed;
    s32 column_changed;
    s32 dir;
    s16 found;
    s16 cup;
    s16 index;
    u32 se = 0; /* port: uninitialised in the original for a column above 2 (never happens) */

    if ((buttons->held & PAD_BUTTON_UP) || (buttons->stick & PAD_STICK_UP) || (buttons->held & PAD_BUTTON_DOWN) ||
        (buttons->stick & PAD_STICK_DOWN)) {
        vertical = 1;
    }
    left = 0;
    if ((buttons->repeat & PAD_BUTTON_LEFT) || (buttons->stick_repeat & PAD_STICK_LEFT)) {
        if (vertical == 0) {
            left = 1;
        }
    }
    right = 0;
    if ((buttons->repeat & PAD_BUTTON_RIGHT) || (buttons->stick_repeat & PAD_STICK_RIGHT)) {
        if (vertical == 0) {
            right = 1;
        }
    }
    sort_pressed = (buttons->pressed & PAD_BUTTON_X) != 0;

    if (course != NULL) {
        index = 0;
        cup = 0;
        dir = 0;
        found = -1;
        sel_cup_find_course(*course, &cup, &index);
        if (left) {
            dir = -1;
            g_sel_arrow_left_flash_frame = (u32)g_frame_counter;
        } else if (right) {
            dir = 1;
            g_sel_arrow_right_flash_frame = (u32)g_frame_counter;
        }
        if (dir != 0) {
            index += dir;
            while (index >= 0 && index <= SEL_RECORDS_CUP_COURSE_LAST) {
                found = sel_cup_get_course(cup, index);
                if (cup == SEL_RECORDS_CUP_AX) {
                    if ((index == SEL_RECORDS_CUP_COURSE_LAST && !progress_is_ax_course_unlocked(0)) ||
                        (index != SEL_RECORDS_CUP_COURSE_LAST && !progress_is_ax_course_unlocked((u8)(index + 1)))) {
                        found = -1;
                    }
                }
                if (found != -1) {
                    break;
                }
                index += dir;
            }
            if (found != -1 && *course != found) {
                *course = (u8)found;
                sel_ranking_records_top();
                s_sel_ranking_scroll_a = 0.0f;
                ranking_load(*course);
                ranking_build(s_sel_ranking_machine, s_sel_ranking_column);
                s_sel_ranking_unk_8E518 = 0;
                g_sel_result_start_frame = g_frame_counter_b;
                sound_se_play(0xA9010000);
            }
        }
    }

    if (sortable != 0) {
        machine_changed = 0; /* nothing changes the machine filter */
        column_changed = 0;
        if (sort_pressed) {
            switch (s_sel_ranking_column) {
                case RANKING_SORT_TIME:
                    s_sel_ranking_column = RANKING_SORT_BEST_LAP;
                    se = 0xA9121900;
                    break;
                case RANKING_SORT_BEST_LAP:
                    s_sel_ranking_column = RANKING_SORT_MAX_SPEED;
                    se = 0xA9121A00;
                    break;
                case RANKING_SORT_MAX_SPEED:
                    s_sel_ranking_column = RANKING_SORT_TIME;
                    se = 0xA9121800;
                    break;
            }
            column_changed = 1;
            sound_se_play(se);
        }
        if (machine_changed != 0 || column_changed != 0) {
            ranking_build(s_sel_ranking_machine, s_sel_ranking_column);
            sel_ranking_records_top();
            s_sel_ranking_scroll_a = 0.0f;
            g_sel_result_start_frame = g_frame_counter_b;
        }
    }
}

/* The full-width character of the name entry pages for an ASCII character of a user name (the same index in
 * s_sel_name_chars_caps / _small / _signs / _digits), NULL if there is none. */
static inline const char* sel_name_find_wide(u8 c) {
    s32 i;

    for (i = 0; i < (s32)sizeof(s_sel_name_ascii_caps); i++) {
        if (c == (u8)s_sel_name_ascii_caps[i]) {
            return &s_sel_name_chars_caps[i * 2];
        }
    }
    for (i = 0; i < (s32)sizeof(s_sel_name_ascii_small); i++) {
        if (c == (u8)s_sel_name_ascii_small[i]) {
            return &s_sel_name_chars_small[i * 2];
        }
    }
    for (i = 0; i < (s32)sizeof(s_sel_name_ascii_signs); i++) {
        if (c == (u8)s_sel_name_ascii_signs[i]) {
            return &s_sel_name_chars_signs[i * 2];
        }
    }
    for (i = 0; i < (s32)sizeof(s_sel_name_ascii_digits); i++) {
        if (c == (u8)s_sel_name_ascii_digits[i]) {
            return &s_sel_name_chars_digits[i * 2];
        }
    }
    return NULL;
}

/* The row the time attack tables scroll to for the new record's place: two rows above it, within the list. */
static inline s32 sel_result_record_row(void) {
    if (ranking_get_new_record_rank() - 2 < 0) {
        return 0;
    }
    if (ranking_get_new_record_rank() - 2 > SEL_RANK_ENTRY_NUM - s_sel_ranking_rows) {
        return SEL_RANK_ENTRY_NUM - s_sel_ranking_rows;
    }
    return ranking_get_new_record_rank() - 2;
}

/* The time attack name entry starts: the ranking of every machine by total time, the name entry preset with
 * the registered user name (other languages: its ASCII characters as the full-width ones of the pages) on the
 * first page; once after a race (g_sel_result_check_record) a new record starts the entry of its name (scrolled to
 * its place, g_game_unk_3C04 1860), else the ranking only (g_game_unk_3C04 660). */
/* @orig main_rel 0x0014C35C */
void sel_result_tm_input_init(void) {
    char buf[0x28];
    const char* user;
    const u8* src;
    char* dst;
    const char* wide;
    size_t len;
    s32 row;

    s_sel_ranking_machine = RANKING_MACHINE_ALL;
    s_sel_ranking_column = RANKING_SORT_TIME;
    ranking_build(RANKING_MACHINE_ALL, RANKING_SORT_TIME);
    s_sel_name_len = 0;
    if (g_language == LANGUAGE_JAPANESE) {
        s_sel_name_page = s_sel_name_pages_jp.pages[0];
    } else {
        s_sel_name_page = s_sel_name_pages_en.pages[0];
    }
    memset(s_sel_name.name, 0, sizeof(s_sel_name.name));
    s_sel_name.charset = 0;
    s_sel_name.cursor = s_sel_name_page.num - 1;

    user = g_save_data.user_name;
    len = strlen(user);
    /* port: the original copies all strlen(user) bytes; a name longer than the buffer (the game registers at
     * most 8 characters) would run into the fields behind it */
    if (len > sizeof(s_sel_name.name) - 1) {
        len = sizeof(s_sel_name.name) - 1;
    }
    strncpy(s_sel_name.name, user, len);
    s_sel_name_len = (s32)(strlen(user) / 2);
    if (g_language != LANGUAGE_JAPANESE) {
        s_sel_name_len = (s32)strlen(user);
        strcpy(buf, s_sel_name.name);
        src = (const u8*)buf;
        dst = s_sel_name.name;
        while (*src != 0) {
            /* port: stop before the buffer would overflow (cannot happen with names the game registers) */
            if (dst + 2 > s_sel_name.name + sizeof(s_sel_name.name) - 1) {
                break;
            }
            if (*src < 0x80) {
                wide = sel_name_find_wide(*src);
                if (wide != NULL) {
                    strncpy(dst, wide, 2);
                    dst += 2;
                }
                src += 1;
            } else {
                strncpy(dst, (const char*)src, 2);
                dst += 2;
                src += 2;
            }
        }
        *dst = 0;
    }
    if (s_sel_name_len == 0) {
        s_sel_name.cursor = 0;
    }

    if (g_sel_result_check_record != 0) {
        if (ranking_is_new_record()) {
            g_sel_result_check_record = 0;
            s_sel_name.active = 1;
            s_sel_name.rank = ranking_get_new_record_rank();
            ranking_set_new_record_name("");
            g_game_unk_3C04 = 0x744;
            if (s_sel_name.rank - 2 < 0) {
                row = 0;
            } else {
                row = s_sel_name.rank - 2;
                if (s_sel_name.rank - 2 > SEL_RANK_ENTRY_NUM - s_sel_ranking_rows) {
                    row = SEL_RANK_ENTRY_NUM - s_sel_ranking_rows;
                }
            }
            s_sel_ranking_arrow_scroll_a = row;
            s_sel_ranking_scroll_a = (f32)row;
        } else {
            g_sel_result_check_record = 0;
            s_sel_name.active = 0;
            g_game_unk_3C04 = 0x294;
        }
    }
}

/* The time attack name entry, every frame (unless g_game_leaving): the entry of the new record's name
 * (sel_name_entry_update) while it is active, else on to the time attack ranking, scrolled to the record's place. */
/* @orig main_rel 0x0014C6F8 */
void sel_result_tm_input_update(void) {
    s32 row;

    if (g_game_leaving != 0) {
        return;
    }
    if (s_sel_name.active != 0) {
        sel_name_entry_update();
        return;
    }
    g_sel_result_screen = SEL_RESULT_TM_RANK;
    row = sel_result_record_row();
    s_sel_ranking_arrow_scroll_a = row;
    if (s_sel_result_race_seen != 0) {
        s_sel_ranking_scroll_a = (f32)row;
    } else {
        s_sel_ranking_scroll_a = (f32)(SEL_RANK_ENTRY_NUM - s_sel_ranking_rows);
    }
    g_game_unk_3C04 = 0x294;
}

/* The exit function of the "tm_input" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014C7F4 */
void sel_result_tm_input_exit(void) {}

/* The practice ranking starts: the result music in a race that counts (main_rel 0x3F864). */
/* @orig main_rel 0x0014C7F8 */
void sel_result_practice_init(void) {
    if (game_is_own_scene_or_replay() != 0) {
        sound_se_play(0xA9070000);
    }
    sel_result_skip_seen(&s_sel_result_race_seen);
}

/* The practice ranking, every frame (unless g_game_leaving): scrolling; A: to the menu, B: back to the "time"
 * screen. */
/* @orig main_rel 0x0014C864 */
void sel_result_practice_update(void) {
    if (g_game_leaving != 0) {
        return;
    }
    sel_ranking_scroll_update(sel_result_entry_num(), 1, SEL_RESULT_SCROLL_DELAY, SEL_RESULT_FOLLOW_DELAY, 1, 0);
    if (sel_result_accept_pressed()) {
        if (sel_result_can_leave()) {
            g_sel_result_screen = SEL_RESULT_TO_MENU;
            sound_se_play(0xA9010400);
        } else {
            sel_result_scroll_fast();
        }
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        g_sel_result_screen = SEL_RESULT_TIME;
        sound_se_play(0xA9010400);
    }
}

/* The exit function of the "practice" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014C964 */
void sel_result_practice_exit(void) {}

/* The "to menu" screen starts: after a time attack (race kind 2) game_notice_start_in_race of game.c, then the
 * automatic save to the memory card. */
/* @orig main_rel 0x0014C968 */
void sel_result_to_menu_init(void) {
    if (g_game_settings.race_kind == 2) {
        game_notice_start_in_race();
    }
    memcard_autosave_start();
}

/* The "to menu" screen, every frame: A skips the "new item unlocked" notice ahead (while its timer is 15..120);
 * without a notice, once the automatic save is done and the memory card is idle, game_result_menu_open (game.c) and no
 * result screen any more. */
/* @orig main_rel 0x0014C9A0 */
void sel_result_to_menu_update(void) {
    u8 notice = g_game_unlock_notice.active;

    if (notice != 0 && (g_pad_buttons[0].pressed & PAD_BUTTON_A) && g_game_unlock_notice.timer >= 15 &&
        g_game_unlock_notice.timer <= 120) {
        g_game_unlock_notice.timer = 120;
    }
    if (notice == 0 && memcard_autosave_update() == 0 && memcard_get_busy() == 0) {
        game_result_menu_open();
        g_sel_result_screen = SEL_RESULT_NONE;
    }
}

/* The exit function of the "to_menu" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014CA3C */
void sel_result_to_menu_exit(void) {}

/* The init function of the "mission" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014CA40 */
void sel_result_mission_init(void) {}

/* The update function of the "mission" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014CA44 */
void sel_result_mission_update(void) {}

/* The exit function of the "mission" result screen (its s_sel_result_screens entry): empty. */
/* @orig main_rel 0x0014CA48 */
void sel_result_mission_exit(void) {}

/* A was pressed before a ranking screen can be left: the rows scroll to the player's row faster (once; with a
 * tick when the table has more entries than rows). */
/* @orig main_rel 0x0014CA4C */
void sel_result_scroll_fast(void) {
    if (s_sel_result_fast == 0) {
        s_sel_result_fast = 1;
        if (sel_result_entry_num() > s_sel_ranking_rows) {
            sound_se_play(0xA9010400);
        }
    }
}

/* The name of the name entry goes to the new record (the course's record, the shown list and ranking.c). */
static inline void sel_name_entry_store(void) {
    /* the course's record (game.c's g_game_record, .bss 0x25CD0) */
    strncpy(g_game_record->ranking[s_sel_name.rank].name, s_sel_name.name, PROGRESS_RECORD_NAME_LEN);
    ranking_set_new_record_name(s_sel_name.name);
}

/* The name entry of a new time attack record, every frame ("name_entry_name"): left / right choose a character of
 * the page (with key repeat), X turns to the next page of characters, A enters the character (on the last one of
 * the page, the end mark, it ends the entry), B deletes the last character (the cursor goes to it), START jumps to
 * the end mark. The name with the character under the cursor goes to the new record after every input; at the
 * end an empty name becomes "Ｆ－ＺＥＲＯ" (Japanese: "エフゼロ") and is checked by sel_name_filter. */
/* @orig main_rel 0x0014CAC8 */
void sel_name_entry_update(void) {
    const char none[2] = {0, 0};
    u16 pressed;
    s32 i;

    if (g_pad_buttons[0].pressed & PAD_BUTTON_START) {
        s_sel_name.cursor = s_sel_name_page.num - 1;
    }
    pressed = g_pad_buttons[0].pressed;
    if (pressed & PAD_BUTTON_A) {
        sound_se_play_unmuted(0xA9011100);
        if (s_sel_name.cursor == s_sel_name_page.num - 1) {
            s_sel_name.active = 0;
            strncpy(&s_sel_name.name[s_sel_name_len * 2], none, 2);
            s_sel_name.name[s_sel_name_len * 2] = 0;
            if (s_sel_name.name[0] == 0) {
                if (g_language == LANGUAGE_JAPANESE) {
                    sprintf(s_sel_name.name, "%s", "\x83G\x83t\x83[\x83\x8D"); /* エフゼロ */
                } else {
                    sprintf(s_sel_name.name, "%s",
                            "\x82"
                            "e\x81|\x82y\x82"
                            "d\x82q\x82n"); /* Ｆ－ＺＥＲＯ */
                }
            }
            sel_name_filter(s_sel_name.name);
            OSReport("name_entry_name DEC: %s\n", s_sel_name.name);
            sel_name_entry_store();
            return;
        }
        s_sel_name_len++;
        if (s_sel_name_len > SEL_NAME_LEN) {
            s_sel_name_len = SEL_NAME_LEN;
        }
        strncpy(&s_sel_name.name[s_sel_name_len * 2], s_sel_name_page.chars, 2);
    } else if (pressed & PAD_BUTTON_B) {
        sound_se_play_unmuted(0xA9011000);
        if (s_sel_name_len > 0) {
            strncpy(&s_sel_name.name[s_sel_name_len * 2], none, 2);
            s_sel_name.cursor = 0;
            s_sel_name_len--;
            for (i = 0; i < s_sel_name_page.num; i++) {
                if (strncmp(&s_sel_name.name[s_sel_name_len * 2], &s_sel_name_page.chars[i * 2], 2) == 0) {
                    s_sel_name.cursor = i;
                }
            }
        }
    } else if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT) ||
               (g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) {
        sound_se_play_unmuted(0xA9011300);
        if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT)) {
            s_sel_name.cursor--;
        } else if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) {
            s_sel_name.cursor++;
        }
        s_sel_name.cursor = (s_sel_name.cursor + s_sel_name_page.num) % s_sel_name_page.num;
    } else if (pressed & PAD_BUTTON_X) {
        sound_se_play_unmuted(0xA9011300);
        s_sel_name.charset++;
        s_sel_name.cursor = 0;
        /* (the page count of the Japanese pages for every language; both have SEL_NAME_PAGE_NUM) */
        s_sel_name.charset = (s_sel_name.charset + s_sel_name_pages_jp.num) % s_sel_name_pages_jp.num;
        if (g_language == LANGUAGE_JAPANESE) {
            s_sel_name_page = s_sel_name_pages_jp.pages[s_sel_name.charset];
        } else {
            s_sel_name_page = s_sel_name_pages_en.pages[s_sel_name.charset];
        }
    }

    if (s_sel_name_len == SEL_NAME_LEN) {
        s_sel_name_cursor_end = 1;
        s_sel_name.cursor = s_sel_name_page.num - 1;
    } else {
        s_sel_name_cursor_end = 0;
    }
    strncpy(&s_sel_name.name[s_sel_name_len * 2], &s_sel_name_page.chars[s_sel_name.cursor * 2], 2);
    sel_name_entry_store();
}

/* Checks a player name (8 Shift-JIS characters) against the lists of forbidden words, ignoring spaces and
 * the symbols of s_sel_name_symbols; Japanese words also match in katakana, English words in full-width
 * letters of either case. A forbidden name (also a lone "W", or a full name that starts a forbidden word)
 * is overwritten with "＊" and 1 is returned; a name of spaces only is cleared. */
/* @orig main_rel 0x0014CEB8 */
s32 sel_name_filter(char* name) {
    u8* s = (u8*)name;
    u8* p;
    const u8* word;
    const char* kana;
    const char* kata;
    char kana_char[3];
    s32 found = 0;
    s32 empty = 1;
    s32 symbol;
    s32 offset;
    u32 lead;
    u32 count;
    u32 i;
    u32 k;
    u8 c;
    u8 upper;
    u8 lower;

    for (lead = 0; lead < SEL_NAME_LEN; lead++) {
        if (s[lead * 2] != 0x81 || s[lead * 2 + 1] != 0x40) { /* "　" */
            break;
        }
    }
    if (lead == SEL_NAME_LEN) {
        name[0] = 0;
        return 0;
    }
    if (s[lead * 2] == 0x82 && (s[lead * 2 + 1] == 0x77 || s[lead * 2 + 1] == 0x98)) { /* "Ｗ" / "ｗ" */
        found = 1;
        for (p = &s[(lead + 1) * 2]; p[0] != 0; p += 2) {
            if (p[0] != 0x81 || p[1] != 0x40) {
                found = 0;
                break;
            }
        }
        if (found != 0) {
            goto replace;
        }
    }

    mem_set_fast(s_sel_name_cand_jp, 1, sizeof(s_sel_name_cand_jp));
    mem_set_fast(s_sel_name_cand_en, 1, sizeof(s_sel_name_cand_en));
    kana_char[2] = 0;
    p = s;
    offset = 0;
    count = 0;
    for (i = 0; i < SEL_NAME_LEN; i++, p += 2) {
        if (p[0] == 0) {
            break;
        }
        if (p[0] == 0x81 && p[1] == 0x40) {
            continue;
        }
        symbol = 0;
        for (k = 0; k < SEL_NAME_SYMBOL_CHECKED; k++) {
            if (p[0] == s_sel_name_symbols[k][0] && p[1] == s_sel_name_symbols[k][1]) {
                symbol = 1;
                break;
            }
        }
        if (symbol != 0) {
            continue;
        }

        empty = 0;
        for (k = 0; k < SEL_NAME_WORD_JP_NUM; k++) {
            if (s_sel_name_cand_jp[k] == 0) {
                continue;
            }
            word = (const u8*)s_sel_name_words_jp[k];
            kana_char[0] = word[offset];
            kana_char[1] = word[offset + 1];
            kana = strstr(s_sel_hiragana, kana_char);
            if (kana == NULL) {
                if (!(p[0] == word[offset] && p[1] == word[offset + 1])) {
                    s_sel_name_cand_jp[k] = 0;
                }
            } else {
                /* port: the original adds the distance between the two strings to the pointer */
                kata = &s_sel_katakana[kana - s_sel_hiragana];
                if (!(p[0] == word[offset] && p[1] == word[offset + 1]) &&
                    !((u8)kata[0] == p[0] && (u8)kata[1] == p[1])) {
                    s_sel_name_cand_jp[k] = 0;
                }
            }
            if (word[offset + 2] == 0 && s_sel_name_cand_jp[k] != 0) {
                found = 1;
                goto replace;
            }
        }
        for (k = 0; k < SEL_NAME_WORD_EN_NUM; k++) {
            if (s_sel_name_cand_en[k] == 0) {
                continue;
            }
            word = (const u8*)s_sel_name_words_en[k];
            c = word[count];
            if (c < 0x40) {
                lower = (u8)(c + 0x1F); /* digits: full-width digits */
                upper = lower;
            } else {
                upper = (u8)(c - 1);    /* letters: full-width capitals ... */
                lower = (u8)(c + 0x20); /* ... and small letters */
            }
            if (!(p[0] == 0x82 && upper == p[1]) && !(p[0] == 0x82 && lower == p[1])) {
                s_sel_name_cand_en[k] = 0;
            }
            if (word[count + 1] == 0 && s_sel_name_cand_en[k] != 0) {
                found = 1;
                goto replace;
            }
        }
        offset += 2;
        count++;
    }

    if (empty != 0) {
        return 0;
    }
    if (count == SEL_NAME_LEN) {
        for (k = 0; k < SEL_NAME_WORD_JP_NUM; k++) {
            if (s_sel_name_cand_jp[k] != 0) {
                found = 1;
                goto replace;
            }
        }
        for (k = 0; k < SEL_NAME_WORD_EN_NUM; k++) {
            if (s_sel_name_cand_en[k] != 0) {
                found = 1;
                goto replace;
            }
        }
    }

replace:
    if (found != 0) {
        for (i = 0; i < SEL_NAME_LEN; i++) {
            if (s[i * 2] == 0) {
                break;
            }
            s[i * 2] = 0x81; /* "＊" */
            s[i * 2 + 1] = 0x96;
        }
        return 1;
    }
    return 0;
}

/* The next value of the game's random numbers (0 .. 0x7FFF; inlined in the original). */
static inline s32 sel_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* A random part of kind (0: body, 1: cockpit, 2: booster) whose flags (sel_get_part_flags) have a bit of
 * want_flags and none of reject_flags. */
/* @orig main_rel 0x0014D5CC */
s16 sel_get_random_part(s16 kind, u32 want_flags, u32 reject_flags) {
    s16 part;
    s32 r;

    do {
        r = sel_rand();
        part = sel_get_part_of_kind(kind, (s16)(r % sel_get_part_kind_num(kind)));
    } while (!(want_flags & sel_get_part_flags(part)) || (reject_flags & sel_get_part_flags(part)));
    return part;
}

/* A random machine 0 .. SEL_RANDOM_MACHINE_NUM - 1 other than 2, 4, 5 and 6 (the F-ZERO AX link, pilotpoint). */
/* @orig main_rel 0x0014D670 */
s16 sel_get_random_machine(void) {
    s16 machine;

    do {
        machine = (s16)(sel_rand() % SEL_RANDOM_MACHINE_NUM);
    } while (machine == 2 || (u16)(machine - 4) <= 2);
    return machine;
}

/* The flags of a custom part (SEL_PART_FLAG_*; spline.c's progress decides with them which parts are
 * unlocked or in the shop at the start of a new game). */
/* @orig main_rel 0x0014D6D8 */
u32 sel_get_part_flags(s16 part) {
    static const u32 part_flags[PROGRESS_PART_NUM] = {
        /* bodies */
        0x80000000,
        0x10000000,
        0x80000000,
        0x80000000,
        0x80000000,
        0x80000000,
        0x00000000,
        0x80000000,
        0x10000000,
        0x60000000,
        0x80000000,
        0x90000000,
        0x00000000,
        0x20000000,
        0x20000000,
        0x80000000,
        0x80000000,
        0x10000000,
        0x00000000,
        0x20000000,
        0x20000000,
        0x80000000,
        0x90000000,
        0x00000000,
        0x00000000,
        /* cockpits */
        0x80000000,
        0x10000000,
        0x80000000,
        0x00000000,
        0x80000000,
        0x80000000,
        0x80000000,
        0x20000000,
        0x80000000,
        0x60000000,
        0x80000000,
        0x00000000,
        0x20000000,
        0x10000000,
        0x00000000,
        0x80000000,
        0x00000000,
        0x80000000,
        0x80000000,
        0x10000000,
        0x20000000,
        0x90000000,
        0x00000000,
        0x90000000,
        0x20000000,
        /* boosters */
        0x80000009,
        0x8000001A,
        0x10000002,
        0x60000001,
        0x00000018,
        0x8000000A,
        0x80000002,
        0x90000003,
        0x0000000A,
        0x8000000B,
        0x0000001B,
        0x20000010,
        0x90000002,
        0x80000013,
        0x2000001A,
        0x0000000B,
        0x80000019,
        0x20000000,
        0x8000001B,
        0x20000011,
        0x10000012,
        0x80000008,
        0x80000012,
        0x10000003,
        0x00000003,
    };

    return part_flags[part];
}

/* clang-format off */
/* .data 0x44F58-0x451AD: the file names of the parts (8 bytes apart). The functions that make file names of them
 * (sel_machine_disp_load, main_rel 0x14F46C and 0x1502BC, each through a local copy of a table of pointers to them)
 * turn them into lower case in place. */
static char s_sel_part_file_names[PROGRESS_PART_NUM][SEL_PART_FILE_NAME_LEN] = {
    "BDY01", "BDY02", "BDY03", "BDY04", "BDY05", "BDY06", "BDY07", "BDY08", "BDY09", "BDY10", "BDY11", "BDY12", "BDY13",
    "BDY14", "BDY15", "BDY16", "BDY17", "BDY18", "BDY19", "BDY20", "BDY21", "BDY22", "BDY23", "BDY24", "BDY25",
    "CPT01", "CPT02", "CPT03", "CPT04", "CPT05", "CPT06", "CPT07", "CPT08", "CPT09", "CPT10", "CPT11", "CPT12", "CPT13",
    "CPT14", "CPT15", "CPT16", "CPT17", "CPT18", "CPT19", "CPT20", "CPT21", "CPT22", "CPT23", "CPT24", "CPT25",
    "BST01", "BST02", "BST03", "BST04", "BST05", "BST06", "BST07", "BST08", "BST09", "BST10", "BST11", "BST12", "BST13",
    "BST14", "BST15", "BST16", "BST17", "BST18", "BST19", "BST20", "BST21", "BST22", "BST23", "BST24", "BST25",
};
/* clang-format on */

/* Colour variants (model slots) of a part sel_machine_disp_load can load (SelPartsSpec.variant_mask bits). */
#define SEL_PART_VARIANT_NUM 4

/* Loads the parts of spec into disp (from the current archive directory, vehicle_parts/): per part (not -1) the
 * models of the colour variants of spec->variant_mask that are not loaded yet ("parts_<name>.gma" for variant 0,
 * else "parts_<name>_0<n + 1>.gma"; bound to the common machine textures) and the part's .fmi file. */
/* @orig main_rel 0x0014D728 */
void sel_machine_disp_load(const SelPartsSpec* spec, SelMachineDisp* disp) {
    char fmi_name[0x20];
    char gma_name[0x20];
    SelMachineDispRecord* record;
    char* name;
    s16 part;
    s16 i;
    s16 j;
    s16 k;

    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        record = &disp->records[i];
        part = spec->parts[i];
        record->part_id = part;
        if (part == -1) {
            continue;
        }
        name = s_sel_part_file_names[part];
        for (j = 0; (size_t)j < strlen(name); j++) {
            name[j] = (char)tolower((u8)name[j]);
        }
        for (k = 0; k < SEL_PART_VARIANT_NUM; k++) {
            if (record->models[k] == NULL && (spec->variant_mask & (1u << k))) {
                if (k == 0) {
                    sprintf(gma_name, "parts_%s.gma", name);
                } else {
                    sprintf(gma_name, "parts_%s_0%d.gma", name, k + 1);
                }
                record->models[k] = archive_load_model(gma_name, record->tpl);
                car_gma_bind_common_tex(record->models[k]);
            }
        }
        sprintf(fmi_name, "parts_%s.fmi", name);
        /* port: the file is converted into the native MachineFmi (the original reads its bytes,
         * archive_read_file(fmi_name, record->fmi, SEL_MACHINE_FMI_SIZE)) */
        fmi_file_read(fmi_name, &record->fmi);
    }
}

/* Loads count machines of parts (entries[i] into disps[i]) from vehicle_parts/; first the common machine textures
 * ("vehicle/carcmntex.tpl") if they are not loaded. */
/* @orig main_rel 0x0014D8DC */
void sel_machine_disps_load(const SelPartsSpecEntry* entries, SelMachineDisp* disps, s16 count) {
    s16 i;

    if (g_car_common_tpl == NULL) {
        archive_change_dir("vehicle/");
        g_car_common_tpl = mdlload_tpl("carcmntex.tpl");
        archive_change_dir("..");
    }
    archive_change_dir("vehicle_parts/");
    for (i = 0; i < count; i++) {
        sel_machine_disp_load(&entries[i].spec, &disps[i]);
    }
    archive_change_dir("..");
}

/* Loads the CARDATA_PART_NUM machines of the part catalogue (disps[i]: body i, cockpit i, booster i) with the colour
 * variants of variant_mask; with_common_tex: first the common machine textures (if they are not loaded). */
/* @orig main_rel 0x0014D994 */
void sel_machine_disps_load_catalogue(SelMachineDisp* disps, u32 variant_mask, s32 with_common_tex) {
    SelPartsSpecEntry entries[CARDATA_PART_NUM];
    s16 i;

    for (i = 0; i < CARDATA_PART_NUM; i++) {
        entries[i].spec.parts[0] = i;
        entries[i].spec.parts[1] = i + CARDATA_PART_NUM;
        entries[i].spec.parts[2] = i + CARDATA_PART_NUM * 2;
        entries[i].spec.variant_mask = variant_mask;
    }
    if (with_common_tex != 0) {
        sel_machine_disps_load(entries, disps, CARDATA_PART_NUM);
    } else {
        archive_change_dir("vehicle_parts/");
        for (i = 0; i < CARDATA_PART_NUM; i++) {
            sel_machine_disp_load(&entries[i].spec, &disps[i]);
        }
        archive_change_dir("..");
    }
}

/* Loads the parts of a custom machine (with CUSTOM_MACHINE_FLAG_VALID and _40000000) into disp with the colour
 * variants of variant_mask. */
/* @orig main_rel 0x0014DB48 */
void sel_machine_disp_load_custom(const CustomMachine* machine, SelMachineDisp* disp, u32 variant_mask) {
    SelPartsSpec spec;

    if (!(machine->flags & CUSTOM_MACHINE_FLAG_VALID)) {
        return;
    }
    if (!(machine->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        return;
    }
    spec.variant_mask = variant_mask;
    spec.parts[0] = machine->parts[0].part_id;
    spec.parts[1] = machine->parts[1].part_id;
    spec.parts[2] = machine->parts[2].part_id;
    archive_change_dir("vehicle_parts/");
    sel_machine_disp_load(&spec, disp);
    archive_change_dir("..");
}

/* Frees the models (the first four model slots) and textures of the three parts of a SelMachineDisp. */
/* @orig main_rel 0x0014DBCC */
void sel_machine_disp_unload(SelMachineDisp* disp) {
    SelMachineDispRecord* record;
    s16 i;
    s16 j;

    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        record = &disp->records[i];
        for (j = 0; j < 4; j++) {
            if (record->models[j] != NULL) {
                avload_free_gma(record->models[j]);
                record->models[j] = NULL;
            }
        }
        if (record->tpl != NULL) {
            avload_free_tpl(record->tpl);
            record->tpl = NULL;
        }
    }
}

/* Frees the common machine textures and the models of count machines of parts. */
/* @orig main_rel 0x0014DC68 */
void sel_machine_disps_unload(SelMachineDisp* disps, s16 count) {
    s16 i;

    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
    archive_change_dir("vehicle_parts/");
    for (i = 0; i < count; i++) {
        sel_machine_disp_unload(&disps[i]);
    }
    archive_change_dir("..");
}

/* Where the cockpit sits on the body of disp (a position of the body's .fmi file); NULL without a body. */
/* @orig main_rel 0x0014DD68 */
Vec* sel_machine_disp_get_cockpit_pos(SelMachineDisp* disp) {
    Vec* pos = NULL;
    s16 i;

    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        if (sel_get_part_kind(disp->records[i].part_id) == 0) {
            pos = &disp->records[i].fmi.parts[SEL_PART_FMI_POS_COCKPIT].pos;
            break;
        }
    }
    return pos;
}

/* Where the booster sits on the body of disp (a position of the body's .fmi file); NULL without a body. */
/* @orig main_rel 0x0014DDF4 */
Vec* sel_machine_disp_get_booster_pos(SelMachineDisp* disp) {
    Vec* pos = NULL;
    s16 i;

    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        if (sel_get_part_kind(disp->records[i].part_id) == 0) {
            pos = &disp->records[i].fmi.parts[SEL_PART_FMI_POS_BOOSTER].pos;
            break;
        }
    }
    return pos;
}

/* Draws the body of disp (sorted by depth unless opaque or alpha is 1). */
/* @orig main_rel 0x0014DE80 */
void sel_machine_disp_draw_body(SelMachineDisp* disp, Vec** cockpit_pos, Vec** booster_pos, s16 color, f32 alpha) {
    sel_machine_disp_draw_body_ex(disp, cockpit_pos, booster_pos, color, 0, alpha);
}

/* Draws the body of disp at once (not sorted). */
/* @orig main_rel 0x0014DEA4 */
void sel_machine_disp_draw_body_opaque(SelMachineDisp* disp, Vec** cockpit_pos, Vec** booster_pos, s16 color,
                                       f32 alpha) {
    sel_machine_disp_draw_body_ex(disp, cockpit_pos, booster_pos, color, 1, alpha);
}

/* The model of model slot `color` of a part (the first model of its GMA). port: NULL for a slot without a GMA (the
 * console read through the NULL pointer). */
static inline GmaModel* sel_machine_disp_part_model(const SelMachineDispRecord* record, s16 color) {
    const Gma* gma = record->models[color];

    return gma != NULL ? gma->models[0].model : NULL;
}

/* Draws the body of disp (the first body part with a model in slot `color`) with matrix A in its part colours;
 * alpha below 1: translucent (objput_set_alpha), the model sorted by depth unless opaque. Then *cockpit_pos and
 * *booster_pos get where the cockpit and the booster go on it. */
/* @orig main_rel 0x0014DEC8 */
void sel_machine_disp_draw_body_ex(SelMachineDisp* disp, Vec** cockpit_pos, Vec** booster_pos, s16 color, s32 opaque,
                                   f32 alpha) {
    SelMachineDispRecord* record;
    GmaModel* model;
    s32 full = alpha == 1.0f;
    s16 i;

    if (!full) {
        objput_set_alpha(alpha);
    }
    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        record = &disp->records[i];
        if (sel_get_part_kind(record->part_id) != 0) {
            continue;
        }
        model = sel_machine_disp_part_model(record, color);
        if (model == NULL) {
            continue;
        }
        gxutil_load_mtxa();
        machine_color_begin(0, record->part_id);
        if (full || opaque) {
            objput_draw_model(model);
        } else {
            objput_draw_model_sorted(model);
        }
        machine_color_end();
        *cockpit_pos = sel_machine_disp_get_cockpit_pos(disp);
        *booster_pos = sel_machine_disp_get_booster_pos(disp);
        break;
    }
}

/* Draws the cockpit of disp at pos (sorted by depth unless alpha is 1). */
/* @orig main_rel 0x0014E054 */
void sel_machine_disp_draw_cockpit(SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha) {
    sel_machine_disp_draw_cockpit_ex(disp, pos, color, 0, alpha);
}

/* Draws the cockpit of disp at pos at once (not sorted). */
/* @orig main_rel 0x0014E078 */
void sel_machine_disp_draw_cockpit_opaque(SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha) {
    sel_machine_disp_draw_cockpit_ex(disp, pos, color, 1, alpha);
}

/* Draws the cockpit parts of disp that have a model in slot `color` with matrix A translated by pos (nothing when
 * pos is NULL), as sel_machine_disp_draw_body_ex. */
/* @orig main_rel 0x0014E09C */
void sel_machine_disp_draw_cockpit_ex(SelMachineDisp* disp, const Vec* pos, s16 color, s32 opaque, f32 alpha) {
    SelMachineDispRecord* record;
    GmaModel* model;
    s32 full = alpha == 1.0f;
    s16 i;

    if (pos == NULL) {
        return;
    }
    if (!full) {
        objput_set_alpha(alpha);
    }
    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        record = &disp->records[i];
        if (sel_get_part_kind(record->part_id) != 1) {
            continue;
        }
        model = sel_machine_disp_part_model(record, color);
        if (model == NULL) {
            continue;
        }
        mathutil_mtxA_translate(pos);
        gxutil_load_mtxa();
        machine_color_begin(1, record->part_id);
        if (full || opaque) {
            objput_draw_model(model);
        } else {
            objput_draw_model_sorted(model);
        }
        machine_color_end();
    }
}

/* Draws the booster of disp at pos (sorted by depth unless alpha is 1). */
/* @orig main_rel 0x0014E198 */
void sel_machine_disp_draw_booster(SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha) {
    sel_machine_disp_draw_booster_ex(disp, pos, color, 0, alpha);
}

/* Draws the booster of disp at pos at once (not sorted). */
/* @orig main_rel 0x0014E1BC */
void sel_machine_disp_draw_booster_opaque(SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha) {
    sel_machine_disp_draw_booster_ex(disp, pos, color, 1, alpha);
}

/* Draws the booster parts of disp that have a model in slot `color` with matrix A translated by pos (nothing when
 * pos is NULL), as sel_machine_disp_draw_body_ex. */
/* @orig main_rel 0x0014E1E0 */
void sel_machine_disp_draw_booster_ex(SelMachineDisp* disp, const Vec* pos, s16 color, s32 opaque, f32 alpha) {
    SelMachineDispRecord* record;
    GmaModel* model;
    s32 full = alpha == 1.0f;
    s16 i;

    if (pos == NULL) {
        return;
    }
    if (!full) {
        objput_set_alpha(alpha);
    }
    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        record = &disp->records[i];
        if (sel_get_part_kind(record->part_id) != 2) {
            continue;
        }
        model = sel_machine_disp_part_model(record, color);
        if (model == NULL) {
            continue;
        }
        mathutil_mtxA_translate(pos);
        gxutil_load_mtxa();
        machine_color_begin(2, record->part_id);
        if (full || opaque) {
            objput_draw_model(model);
        } else {
            objput_draw_model_sorted(model);
        }
        machine_color_end();
    }
}

/* Draws the whole machine of parts disp with matrix A: the body, then the cockpit and the booster at their places
 * on it (matrix A is kept on the matrix stack meanwhile); sorted by depth unless alpha is 1. (The three parts are
 * the inlined sel_machine_disp_draw_body / _cockpit / _booster.) */
/* @orig main_rel 0x0014E2DC */
void sel_machine_disp_draw(SelMachineDisp* disp, s16 color, f32 alpha) {
    Vec* cockpit_pos = NULL;
    Vec* booster_pos = NULL;

    sel_machine_disp_draw_body_ex(disp, &cockpit_pos, &booster_pos, color, 0, alpha);
    mathutil_mtxA_push();
    sel_machine_disp_draw_cockpit_ex(disp, cockpit_pos, color, 0, alpha);
    mathutil_mtxA_peek();
    sel_machine_disp_draw_booster_ex(disp, booster_pos, color, 0, alpha);
    mathutil_mtx_stack_drop();
}

/* sel_machine_disp_draw with every part drawn at once (not sorted; ghost.c, the interview module). */
/* @orig main_rel 0x0014E5E4 */
void sel_machine_disp_draw_direct(SelMachineDisp* disp, s16 color, f32 alpha) {
    Vec* cockpit_pos = NULL;
    Vec* booster_pos = NULL;

    sel_machine_disp_draw_body_ex(disp, &cockpit_pos, &booster_pos, color, 1, alpha);
    mathutil_mtxA_push();
    sel_machine_disp_draw_cockpit_ex(disp, cockpit_pos, color, 1, alpha);
    mathutil_mtxA_peek();
    sel_machine_disp_draw_booster_ex(disp, booster_pos, color, 1, alpha);
    mathutil_mtx_stack_drop();
}

/* qsort comparisons of SelPartInfo records (ties: by id). */

/* By kind. */
/* @orig main_rel 0x0014E8A4 */
int sel_part_info_compare_kind(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->kind != pb->kind) {
        return pa->kind - pb->kind;
    }
    return pa->id - pb->id;
}

/* By price, cheapest first. */
/* @orig main_rel 0x0014E8CC */
int sel_part_info_compare_price(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->price != pb->price) {
        return pa->price - pb->price;
    }
    return pa->id - pb->id;
}

/* By price, dearest first. */
/* @orig main_rel 0x0014E8F4 */
int sel_part_info_compare_price_desc(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->price != pb->price) {
        return pb->price - pa->price;
    }
    return pa->id - pb->id;
}

/* By grade class, lowest first. */
/* @orig main_rel 0x0014E91C */
int sel_part_info_compare_class(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->grade_class != pb->grade_class) {
        return pa->grade_class - pb->grade_class;
    }
    return pa->id - pb->id;
}

/* By grade class, highest first. */
/* @orig main_rel 0x0014E944 */
int sel_part_info_compare_class_desc(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->grade_class != pb->grade_class) {
        return pb->grade_class - pa->grade_class;
    }
    return pa->id - pb->id;
}

/* By weight, lightest first (the difference truncated to an integer). */
/* @orig main_rel 0x0014E96C */
int sel_part_info_compare_weight(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->weight != pb->weight) {
        return (s32)(pa->weight - pb->weight);
    }
    return pa->id - pb->id;
}

/* By weight, heaviest first. */
/* @orig main_rel 0x0014E9A8 */
int sel_part_info_compare_weight_desc(const void* a, const void* b) {
    const SelPartInfo* pa = a;
    const SelPartInfo* pb = b;

    if (pa->weight != pb->weight) {
        return (s32)(pb->weight - pa->weight);
    }
    return pa->id - pb->id;
}

/* .data 0x45214 (nothing in the game references it). */
int (*const g_sel_part_info_compares[SEL_PART_INFO_COMPARE_NUM])(const void* a, const void* b) = {
    sel_part_info_compare_kind,        sel_part_info_compare_price,      sel_part_info_compare_price_desc,
    sel_part_info_compare_class,       sel_part_info_compare_class_desc, sel_part_info_compare_weight,
    sel_part_info_compare_weight_desc,
};

/* clang-format off */
/* .rodata 0x9CDC: the records of the parts (the weights are 0: sel_get_part_info takes them from the parameter
 * records). */
#define SEL_PART_INFO(id_, kind_, class_, price_, flags_) \
    {.id = (id_), .kind = (kind_), .grade_class = (class_), .price = (price_), .flags = (flags_)}
static const SelPartInfo s_sel_part_infos[PROGRESS_PART_NUM] = {
    SEL_PART_INFO(0, 0, 7, 8, 0x80000000),
    SEL_PART_INFO(1, 0, 9, 15, 0x10000000),
    SEL_PART_INFO(2, 0, 3, 8, 0x80000000),
    SEL_PART_INFO(3, 0, 1, 8, 0x80000000),
    SEL_PART_INFO(4, 0, 9, 8, 0x80000000),
    SEL_PART_INFO(5, 0, 3, 8, 0x80000000),
    SEL_PART_INFO(6, 0, 3, 4, 0x00000000),
    SEL_PART_INFO(7, 0, 5, 8, 0x80000000),
    SEL_PART_INFO(8, 0, 5, 15, 0x10000000),
    SEL_PART_INFO(9, 0, 7, 99, 0x60000000),
    SEL_PART_INFO(10, 0, 7, 8, 0x80000000),
    SEL_PART_INFO(11, 0, 3, 15, 0x90000000),
    SEL_PART_INFO(12, 0, 1, 5, 0x00000000),
    SEL_PART_INFO(13, 0, 1, 5, 0x20000000),
    SEL_PART_INFO(14, 0, 3, 3, 0x20000000),
    SEL_PART_INFO(15, 0, 1, 8, 0x80000000),
    SEL_PART_INFO(16, 0, 5, 8, 0x80000000),
    SEL_PART_INFO(17, 0, 7, 15, 0x10000000),
    SEL_PART_INFO(18, 0, 5, 5, 0x00000000),
    SEL_PART_INFO(19, 0, 5, 4, 0x20000000),
    SEL_PART_INFO(20, 0, 5, 4, 0x20000000),
    SEL_PART_INFO(21, 0, 5, 8, 0x80000000),
    SEL_PART_INFO(22, 0, 3, 15, 0x90000000),
    SEL_PART_INFO(23, 0, 9, 10, 0x00000000),
    SEL_PART_INFO(24, 0, 7, 7, 0x00000000),
    SEL_PART_INFO(25, 1, 7, 8, 0x80000000),
    SEL_PART_INFO(26, 1, 7, 15, 0x10000000),
    SEL_PART_INFO(27, 1, 1, 8, 0x80000000),
    SEL_PART_INFO(28, 1, 5, 4, 0x00000000),
    SEL_PART_INFO(29, 1, 5, 8, 0x80000000),
    SEL_PART_INFO(30, 1, 3, 8, 0x80000000),
    SEL_PART_INFO(31, 1, 9, 8, 0x80000000),
    SEL_PART_INFO(32, 1, 9, 3, 0x20000000),
    SEL_PART_INFO(33, 1, 3, 8, 0x80000000),
    SEL_PART_INFO(34, 1, 7, 99, 0x60000000),
    SEL_PART_INFO(35, 1, 9, 8, 0x80000000),
    SEL_PART_INFO(36, 1, 1, 10, 0x00000000),
    SEL_PART_INFO(37, 1, 5, 4, 0x20000000),
    SEL_PART_INFO(38, 1, 3, 15, 0x10000000),
    SEL_PART_INFO(39, 1, 3, 5, 0x00000000),
    SEL_PART_INFO(40, 1, 7, 8, 0x80000000),
    SEL_PART_INFO(41, 1, 9, 5, 0x00000000),
    SEL_PART_INFO(42, 1, 5, 8, 0x80000000),
    SEL_PART_INFO(43, 1, 5, 8, 0x80000000),
    SEL_PART_INFO(44, 1, 1, 15, 0x10000000),
    SEL_PART_INFO(45, 1, 7, 4, 0x20000000),
    SEL_PART_INFO(46, 1, 1, 15, 0x90000000),
    SEL_PART_INFO(47, 1, 5, 7, 0x00000000),
    SEL_PART_INFO(48, 1, 5, 15, 0x90000000),
    SEL_PART_INFO(49, 1, 3, 5, 0x20000000),
    SEL_PART_INFO(50, 2, 9, 8, 0x80000009),
    SEL_PART_INFO(51, 2, 5, 8, 0x8000001A),
    SEL_PART_INFO(52, 2, 5, 15, 0x10000002),
    SEL_PART_INFO(53, 2, 9, 99, 0x60000001),
    SEL_PART_INFO(54, 2, 7, 4, 0x00000018),
    SEL_PART_INFO(55, 2, 5, 8, 0x8000000A),
    SEL_PART_INFO(56, 2, 1, 8, 0x80000002),
    SEL_PART_INFO(57, 2, 7, 15, 0x90000003),
    SEL_PART_INFO(58, 2, 3, 5, 0x0000000A),
    SEL_PART_INFO(59, 2, 3, 8, 0x8000000B),
    SEL_PART_INFO(60, 2, 1, 10, 0x0000001B),
    SEL_PART_INFO(61, 2, 5, 5, 0x20000010),
    SEL_PART_INFO(62, 2, 3, 15, 0x90000002),
    SEL_PART_INFO(63, 2, 3, 8, 0x80000013),
    SEL_PART_INFO(64, 2, 5, 4, 0x2000001A),
    SEL_PART_INFO(65, 2, 3, 5, 0x0000000B),
    SEL_PART_INFO(66, 2, 7, 8, 0x80000019),
    SEL_PART_INFO(67, 2, 7, 3, 0x20000000),
    SEL_PART_INFO(68, 2, 3, 8, 0x8000001B),
    SEL_PART_INFO(69, 2, 5, 4, 0x20000011),
    SEL_PART_INFO(70, 2, 1, 15, 0x10000012),
    SEL_PART_INFO(71, 2, 7, 8, 0x80000008),
    SEL_PART_INFO(72, 2, 5, 8, 0x80000012),
    SEL_PART_INFO(73, 2, 7, 15, 0x10000003),
    SEL_PART_INFO(74, 2, 1, 7, 0x00000003),
};
#undef SEL_PART_INFO
/* clang-format on */

/* The record of a part (out), with the weight of the part's parameter record (sel_get_part_param). */
/* @orig main_rel 0x0014E9E4 */
void sel_get_part_info(s16 part, SelPartInfo* out) {
    SelPartInfo infos[PROGRESS_PART_NUM];

    memcpy(infos, s_sel_part_infos, sizeof(infos));
    infos[part].weight = sel_get_part_param(part)->stats[CAR_PARAM_WEIGHT];
    mem_copy_fast(out, &infos[part], sizeof(SelPartInfo));
}

/* clang-format off */
/* .data 0x452A0-: the names of the parts per language (g_language; the European languages share the English name):
 * two halves of two words each (sel_get_part_name_first / _second). The original keeps three equal copies of the
 * pointer table (.rodata 0xA18C, 0xA894; 0xAF9C with more rows) and copies one to the stack per call. */
static const char* const s_sel_part_names[PROGRESS_PART_NUM][SEL_LANG_NUM] = {
    {"Brave Eagle Strike Condor", "Brave Eagle Strike Condor", "Brave Eagle Strike Condor", "Brave Eagle Strike Condor", "Brave Eagle Strike Condor",
     "\x83u\x83\x8C\x83" "C\x83u \x83" "C\x81[\x83O\x83\x8B \x83X\x83g\x83\x89\x83" "C\x83N \x83R\x83\x93\x83h\x83\x8B"}, /* 0: ブレイブ イーグル ストライク コンドル */
    {"Galaxy Falcon Cosmo Tercel", "Galaxy Falcon Cosmo Tercel", "Galaxy Falcon Cosmo Tercel", "Galaxy Falcon Cosmo Tercel", "Galaxy Falcon Cosmo Tercel",
     "\x83M\x83\x83\x83\x89\x83N\x83V\x81[ \x83t\x83@\x83\x8B\x83R\x83\x93 \x83R\x83X\x83\x82 \x83^\x81[\x83Z\x83\x8B"}, /* 1: ギャラクシー ファルコン コスモ ターセル */
    {"Giant Planet Cosmic Circle", "Giant Planet Cosmic Circle", "Giant Planet Cosmic Circle", "Giant Planet Cosmic Circle", "Giant Planet Cosmic Circle",
     "\x83W\x83\x83\x83" "C\x83" "A\x83\x93\x83g \x83v\x83\x89\x83l\x83" "b\x83g \x83R\x83Y\x83~\x83" "b\x83N \x83T\x81[\x83N\x83\x8B"}, /* 2: ジャイアント プラネット コズミック サークル */
    {"Megalo Cruiser Heavy Bruiser", "Megalo Cruiser Heavy Bruiser", "Megalo Cruiser Heavy Bruiser", "Megalo Cruiser Heavy Bruiser", "Megalo Cruiser Heavy Bruiser",
     "\x83\x81\x83K\x83\x8D \x83N\x83\x8B\x81[\x83U\x81[ \x83w\x83r\x81[ \x83u\x83\x8B\x81[\x83U\x81["}, /* 3: メガロ クルーザー ヘビー ブルーザー */
    {"Splash Whale Flush Grampus", "Splash Whale Flush Grampus", "Splash Whale Flush Grampus", "Splash Whale Flush Grampus", "Splash Whale Flush Grampus",
     "\x83X\x83v\x83\x89\x83" "b\x83V\x83\x85 \x83z\x83G\x81[\x83\x8B \x83t\x83\x89\x83" "b\x83V\x83\x85 \x83O\x83\x89\x83\x93\x83p\x83X"}, /* 4: スプラッシュ ホエール フラッシュ グランパス */
    {"Wild Chariot Strong Tank", "Wild Chariot Strong Tank", "Wild Chariot Strong Tank", "Wild Chariot Strong Tank", "Wild Chariot Strong Tank",
     "\x83\x8F\x83" "C\x83\x8B\x83h \x83`\x83\x83\x83\x8A\x83I\x83" "b\x83g \x83X\x83g\x83\x8D\x83\x93\x83O \x83^\x83\x93\x83N"}, /* 5: ワイルド チャリオット ストロング タンク */
    {"Valiant Jaguar Berserk Panther", "Valiant Jaguar Berserk Panther", "Valiant Jaguar Berserk Panther", "Valiant Jaguar Berserk Panther", "Valiant Jaguar Berserk Panther",
     "\x83o\x83\x8A\x83" "A\x83\x93\x83g \x83W\x83\x83\x83K\x81[ \x83o\x81[\x83T\x83N \x83p\x83\x93\x83T\x81["}, /* 6: バリアント ジャガー バーサク パンサー */
    {"Holy Spider Sacred Glider", "Holy Spider Sacred Glider", "Holy Spider Sacred Glider", "Holy Spider Sacred Glider", "Holy Spider Sacred Glider",
     "\x83z\x81[\x83\x8A\x81[ \x83X\x83p\x83" "C\x83_\x81[ \x83Z\x83" "C\x83N\x83\x8A\x83" "b\x83h \x83O\x83\x89\x83" "C\x83_\x81["}, /* 7: ホーリー スパイダー セイクリッド グライダー */
    {"Blood Raven Slash Crow", "Blood Raven Slash Crow", "Blood Raven Slash Crow", "Blood Raven Slash Crow", "Blood Raven Slash Crow",
     "\x83u\x83\x89\x83" "b\x83h \x83\x8C\x83" "C\x83u\x83\x93 \x83X\x83\x89\x83" "b\x83V\x83\x85 \x83N\x83\x8D\x83" "E"}, /* 8: ブラッド レイブン スラッシュ クロウ */
    {"Funny Swallow Pretty Pigeon", "Funny Swallow Pretty Pigeon", "Funny Swallow Pretty Pigeon", "Funny Swallow Pretty Pigeon", "Funny Swallow Pretty Pigeon",
     "\x83t\x83@\x83j\x81[ \x83X\x83\x8F\x83\x8D\x81[ \x83v\x83\x8A\x83" "e\x83" "B\x81[ \x83s\x83W\x83\x87\x83\x93"}, /* 9: ファニー スワロー プリティー ピジョン */
    {"Optical Wing Photon Blade", "Optical Wing Photon Blade", "Optical Wing Photon Blade", "Optical Wing Photon Blade", "Optical Wing Photon Blade",
     "\x83I\x83v\x83" "e\x83" "B\x83J\x83\x8B \x83" "E\x83" "B\x83\x93\x83O \x83t\x83H\x83g\x83\x93 \x83u\x83\x8C\x81[\x83h"}, /* 10: オプティカル ウィング フォトン ブレード */
    {"Mad Bull Rowdy Beetle", "Mad Bull Rowdy Beetle", "Mad Bull Rowdy Beetle", "Mad Bull Rowdy Beetle", "Mad Bull Rowdy Beetle",
     "\x83}\x83" "b\x83h \x83u\x83\x8B \x83\x89\x83" "E\x83" "f\x83" "B \x83r\x81[\x83g\x83\x8B"}, /* 11: マッド ブル ラウディ ビートル */
    {"Big Tyrant Jumbo Emperor", "Big Tyrant Jumbo Emperor", "Big Tyrant Jumbo Emperor", "Big Tyrant Jumbo Emperor", "Big Tyrant Jumbo Emperor",
     "\x83r\x83" "b\x83O \x83^\x83" "C\x83\x89\x83\x93\x83g \x83W\x83\x83\x83\x93\x83{ \x83G\x83\x93\x83y\x83\x89\x81["}, /* 12: ビッグ タイラント ジャンボ エンペラー */
    {"Grand Base Great General", "Grand Base Great General", "Grand Base Great General", "Grand Base Great General", "Grand Base Great General",
     "\x83O\x83\x89\x83\x93\x83h \x83x\x81[\x83X \x83O\x83\x8C\x81[\x83g \x83W\x83" "F\x83l\x83\x89\x83\x8B"}, /* 13: グランド ベース グレート ジェネラル */
    {"Fire Wolf Burning Coyote", "Fire Wolf Burning Coyote", "Fire Wolf Burning Coyote", "Fire Wolf Burning Coyote", "Fire Wolf Burning Coyote",
     "\x83t\x83@\x83" "C\x83\x84\x81[ \x83" "E\x83\x8B\x83t \x83o\x81[\x83j\x83\x93\x83O \x83R\x83\x88\x81[\x83" "e"}, /* 14: ファイヤー ウルフ バーニング コヨーテ */
    {"Dread Hammer Gallant Gantlet", "Dread Hammer Gallant Gantlet", "Dread Hammer Gallant Gantlet", "Dread Hammer Gallant Gantlet", "Dread Hammer Gallant Gantlet",
     "\x83h\x83\x8C\x83" "b\x83h \x83n\x83\x93\x83}\x81[ \x83K\x81[\x83\x89\x83\x93\x83g \x83K\x83\x93\x83g\x83\x8C\x83" "b\x83g"}, /* 15: ドレッド ハンマー ガーラント ガントレット */
    {"Silver Sword Arch Javelin", "Silver Sword Arch Javelin", "Silver Sword Arch Javelin", "Silver Sword Arch Javelin", "Silver Sword Arch Javelin",
     "\x83V\x83\x8B\x83o\x81[ \x83\\\x81[\x83h \x83" "A\x81[\x83N \x83W\x83\x83\x83x\x83\x8A\x83\x93"}, /* 16: シルバー ソード アーク ジャベリン */
    {"Rage Knight Stormy Bouncer", "Rage Knight Stormy Bouncer", "Rage Knight Stormy Bouncer", "Rage Knight Stormy Bouncer", "Rage Knight Stormy Bouncer",
     "\x83\x8C\x83" "C\x83W \x83i\x83" "C\x83g \x83X\x83g\x81[\x83~\x81[ \x83o\x83" "E\x83\x93\x83T\x81["}, /* 17: レイジ ナイト ストーミー バウンサー */
    {"Rapid Barrel Shock Magnum", "Rapid Barrel Shock Magnum", "Rapid Barrel Shock Magnum", "Rapid Barrel Shock Magnum", "Rapid Barrel Shock Magnum",
     "\x83\x89\x83s\x83" "b\x83h \x83o\x83\x8C\x83\x8B \x83V\x83\x87\x83" "b\x83N \x83}\x83O\x83i\x83\x80"}, /* 18: ラピッド バレル ショック マグナム */
    {"Sky Horse Acro Mustang", "Sky Horse Acro Mustang", "Sky Horse Acro Mustang", "Sky Horse Acro Mustang", "Sky Horse Acro Mustang",
     "\x83X\x83J\x83" "C \x83z\x81[\x83X \x83" "A\x83N\x83\x8D \x83\x80\x83X\x83^\x83\x93\x83O"}, /* 19: スカイ ホース アクロ ムスタング */
    {"Aqua Goose Frost Drake", "Aqua Goose Frost Drake", "Aqua Goose Frost Drake", "Aqua Goose Frost Drake", "Aqua Goose Frost Drake",
     "\x83" "A\x83N\x83" "A \x83O\x81[\x83X \x83t\x83\x8D\x83X\x83g \x83h\x83\x8C\x83" "C\x83N"}, /* 20: アクア グース フロスト ドレイク */
    {"Space Cancer Astro Crab", "Space Cancer Astro Crab", "Space Cancer Astro Crab", "Space Cancer Astro Crab", "Space Cancer Astro Crab",
     "\x83X\x83y\x81[\x83X \x83L\x83\x83\x83\x93\x83T\x81[ \x83" "A\x83X\x83g\x83\x8D \x83N\x83\x89\x83u"}, /* 21: スペース キャンサー アストロ クラブ */
    {"Metal Shell Steel Turtle", "Metal Shell Steel Turtle", "Metal Shell Steel Turtle", "Metal Shell Steel Turtle", "Metal Shell Steel Turtle",
     "\x83\x81\x83^\x83\x8B \x83V\x83" "F\x83\x8B \x83X\x83" "e\x83" "B\x81[\x83\x8B \x83^\x81[\x83g\x83\x8B"}, /* 22: メタル シェル スティール タートル */
    {"Speedy Dragon Quick Wyvern", "Speedy Dragon Quick Wyvern", "Speedy Dragon Quick Wyvern", "Speedy Dragon Quick Wyvern", "Speedy Dragon Quick Wyvern",
     "\x83X\x83s\x81[\x83" "f\x83" "B\x81[ \x83h\x83\x89\x83S\x83\x93 \x83N\x83" "C\x83" "b\x83N \x83\x8F\x83" "C\x83o\x81[\x83\x93"}, /* 23: スピーディー ドラゴン クイック ワイバーン */
    {"Liberty Manta Flying Squid", "Liberty Manta Flying Squid", "Liberty Manta Flying Squid", "Liberty Manta Flying Squid", "Liberty Manta Flying Squid",
     "\x83\x8A\x83o\x83" "e\x83" "B \x83}\x83\x93\x83^ \x83t\x83\x89\x83" "C\x83\x93\x83O \x83X\x83N\x83" "C\x83h"}, /* 24: リバティ マンタ フライング スクイド */
    {"Wonder Worm Miracle Insect", "Wonder Worm Miracle Insect", "Wonder Worm Miracle Insect", "Wonder Worm Miracle Insect", "Wonder Worm Miracle Insect",
     "\x83\x8F\x83\x93\x83_\x81[ \x83\x8F\x81[\x83\x80 \x83~\x83\x89\x83N\x83\x8B \x83" "C\x83\x93\x83Z\x83N\x83g"}, /* 25: ワンダー ワーム ミラクル インセクト */
    {"Rush Cyclone Dash Twister", "Rush Cyclone Dash Twister", "Rush Cyclone Dash Twister", "Rush Cyclone Dash Twister", "Rush Cyclone Dash Twister",
     "\x83\x89\x83" "b\x83V\x83\x85 \x83T\x83" "C\x83N\x83\x8D\x83\x93 \x83_\x83" "b\x83V\x83\x85 \x83" "c\x83" "C\x83X\x83^\x81["}, /* 26: ラッシュ サイクロン ダッシュ ツイスター */
    {"Combat Cannon Tornado Master", "Combat Cannon Tornado Master", "Combat Cannon Tornado Master", "Combat Cannon Tornado Master", "Combat Cannon Tornado Master",
     "\x83R\x83\x93\x83o\x83" "b\x83g \x83L\x83\x83\x83m\x83\x93 \x83g\x83\x8B\x83l\x81[\x83h \x83}\x83X\x83^\x81["}, /* 27: コンバット キャノン トルネード マスター */
    {"Muscle Gorilla Spicy Tusk", "Muscle Gorilla Spicy Tusk", "Muscle Gorilla Spicy Tusk", "Muscle Gorilla Spicy Tusk", "Muscle Gorilla Spicy Tusk",
     "\x83}\x83" "b\x83X\x83\x8B \x83S\x83\x8A\x83\x89 \x83X\x83p\x83" "C\x83V\x81[ \x83^\x83X\x83N"}, /* 28: マッスル ゴリラ スパイシー タスク */
    {"Cyber Fox Jet Vixen", "Cyber Fox Jet Vixen", "Cyber Fox Jet Vixen", "Cyber Fox Jet Vixen", "Cyber Fox Jet Vixen",
     "\x83T\x83" "C\x83o\x81[ \x83t\x83H\x83" "b\x83N\x83X \x83W\x83" "F\x83" "b\x83g \x83r\x83N\x83Z\x83\x93"}, /* 29: サイバー フォックス ジェット ビクセン */
    {"Heat Snake Flame Lizard", "Heat Snake Flame Lizard", "Heat Snake Flame Lizard", "Heat Snake Flame Lizard", "Heat Snake Flame Lizard",
     "\x83q\x81[\x83g \x83X\x83l\x81[\x83N \x83t\x83\x8C\x83" "C\x83\x80 \x83\x8A\x83U\x81[\x83h"}, /* 30: ヒート スネーク フレイム リザード */
    {"Rave Drifter Active Gambler", "Rave Drifter Active Gambler", "Rave Drifter Active Gambler", "Rave Drifter Active Gambler", "Rave Drifter Active Gambler",
     "\x83\x8C\x83" "C\x83u \x83h\x83\x8A\x83t\x83^\x81[ \x83" "A\x83N\x83" "e\x83" "B\x83u \x83M\x83\x83\x83\x93\x83u\x83\x89\x81["}, /* 31: レイブ ドリフター アクティブ ギャンブラー */
    {"Aerial Bullet Air Shot", "Aerial Bullet Air Shot", "Aerial Bullet Air Shot", "Aerial Bullet Air Shot", "Aerial Bullet Air Shot",
     "\x83G\x83" "A\x83\x8A\x83" "A\x83\x8B \x83o\x83\x8C\x83" "b\x83g \x83G\x83" "A\x81[ \x83V\x83\x87\x83" "b\x83g"}, /* 32: エアリアル バレット エアー ショット */
    {"Spark Bird Plasma Kite", "Spark Bird Plasma Kite", "Spark Bird Plasma Kite", "Spark Bird Plasma Kite", "Spark Bird Plasma Kite",
     "\x83X\x83p\x81[\x83N \x83o\x81[\x83h \x83v\x83\x89\x83Y\x83} \x83J\x83" "C\x83g"}, /* 33: スパーク バード プラズマ カイト */
    {"Blast Camel Blaze Giraffe", "Blast Camel Blaze Giraffe", "Blast Camel Blaze Giraffe", "Blast Camel Blaze Giraffe", "Blast Camel Blaze Giraffe",
     "\x83u\x83\x89\x83X\x83g \x83L\x83\x83\x83\x81\x83\x8B \x83u\x83\x8C\x83" "C\x83Y \x83W\x83\x89\x83t"}, /* 34: ブラスト キャメル ブレイズ ジラフ */
    {"Dark Chaser Shadow Sniper", "Dark Chaser Shadow Sniper", "Dark Chaser Shadow Sniper", "Dark Chaser Shadow Sniper", "Dark Chaser Shadow Sniper",
     "\x83_\x81[\x83N \x83`\x83" "F\x83" "C\x83T\x81[ \x83V\x83\x83\x83h\x83" "E \x83X\x83i\x83" "C\x83p\x81["}, /* 35: ダーク チェイサー シャドウ スナイパー */
    {"Garnet Phantom Jewel Mirage", "Garnet Phantom Jewel Mirage", "Garnet Phantom Jewel Mirage", "Garnet Phantom Jewel Mirage", "Garnet Phantom Jewel Mirage",
     "\x83K\x81[\x83l\x83" "b\x83g \x83t\x83@\x83\x93\x83g\x83\x80 \x83W\x83\x85\x83G\x83\x8B \x83~\x83\x89\x81[\x83W\x83\x85"}, /* 36: ガーネット ファントム ジュエル ミラージュ */
    {"Bright Spear Shining Lancer", "Bright Spear Shining Lancer", "Bright Spear Shining Lancer", "Bright Spear Shining Lancer", "Bright Spear Shining Lancer",
     "\x83u\x83\x89\x83" "C\x83g \x83X\x83s\x83" "A\x81[ \x83V\x83\x83\x83" "C\x83j\x83\x93\x83O \x83\x89\x83\x93\x83T\x81["}, /* 37: ブライト スピアー シャイニング ランサー */
    {"Hyper Stream Battle Vortex", "Hyper Stream Battle Vortex", "Hyper Stream Battle Vortex", "Hyper Stream Battle Vortex", "Hyper Stream Battle Vortex",
     "\x83n\x83" "C\x83p\x81[ \x83X\x83g\x83\x8A\x81[\x83\x80 \x83o\x83g\x83\x8B \x83{\x83\x8B\x83" "e\x83" "b\x83N\x83X"}, /* 38: ハイパー ストリーム バトル ボルテックス */
    {"Super Lynx Ultra Legion", "Super Lynx Ultra Legion", "Super Lynx Ultra Legion", "Super Lynx Ultra Legion", "Super Lynx Ultra Legion",
     "\x83X\x81[\x83p\x81[ \x83\x8A\x83\x93\x83N\x83X \x83" "E\x83\x8B\x83g\x83\x89 \x83\x8C\x83M\x83I\x83\x93"}, /* 39: スーパー リンクス ウルトラ レギオン */
    {"Crystal Egg Royal Rider", "Crystal Egg Royal Rider", "Crystal Egg Royal Rider", "Crystal Egg Royal Rider", "Crystal Egg Royal Rider",
     "\x83N\x83\x8A\x83X\x83^\x83\x8B \x83G\x83" "b\x83O \x83\x8D\x83" "C\x83\x84\x83\x8B \x83\x89\x83" "C\x83_\x81["}, /* 40: クリスタル エッグ ロイヤル ライダー */
    {"Windy Shark Slash Typhoon", "Windy Shark Slash Typhoon", "Windy Shark Slash Typhoon", "Windy Shark Slash Typhoon", "Windy Shark Slash Typhoon",
     "\x83" "E\x83" "C\x83\x93\x83" "f\x83" "B \x83V\x83\x83\x81[\x83N \x83X\x83\x89\x83" "b\x83V\x83\x85 \x83^\x83" "C\x83t\x81[\x83\x93"}, /* 41: ウインディ シャーク スラッシュ タイフーン */
    {"Red Rex Crimson King", "Red Rex Crimson King", "Red Rex Crimson King", "Red Rex Crimson King", "Red Rex Crimson King",
     "\x83\x8C\x83" "b\x83h \x83\x8C\x83" "b\x83N\x83X \x83N\x83\x8A\x83\x80\x83]\x83\x93 \x83L\x83\x93\x83O"}, /* 42: レッド レックス クリムゾン キング */
    {"Sonic Soldier Highway Fighter", "Sonic Soldier Highway Fighter", "Sonic Soldier Highway Fighter", "Sonic Soldier Highway Fighter", "Sonic Soldier Highway Fighter",
     "\x83\\\x83j\x83" "b\x83N \x83\\\x83\x8B\x83W\x83\x83\x81[ \x83n\x83" "C\x83" "E\x83" "F\x83" "C \x83t\x83@\x83" "C\x83^\x81["}, /* 43: ソニック ソルジャー ハイウェイ ファイター */
    {"Maximum Star Omega Wizard", "Maximum Star Omega Wizard", "Maximum Star Omega Wizard", "Maximum Star Omega Wizard", "Maximum Star Omega Wizard",
     "\x83}\x83L\x83V\x83}\x83\x80 \x83X\x83^\x81[ \x83I\x83\x81\x83K \x83" "E\x83" "B\x83U\x81[\x83h"}, /* 44: マキシマム スター オメガ ウィザード */
    {"Moon Snail Lunar Lobster", "Moon Snail Lunar Lobster", "Moon Snail Lunar Lobster", "Moon Snail Lunar Lobster", "Moon Snail Lunar Lobster",
     "\x83\x80\x81[\x83\x93 \x83X\x83l\x83" "C\x83\x8B \x83\x8B\x83i\x81[ \x83\x8D\x83u\x83X\x83^\x81["}, /* 45: ムーン スネイル ルナー ロブスター */
    {"Crazy Buffalo Mighty Bison", "Crazy Buffalo Mighty Bison", "Crazy Buffalo Mighty Bison", "Crazy Buffalo Mighty Bison", "Crazy Buffalo Mighty Bison",
     "\x83N\x83\x8C\x83" "C\x83W\x81[ \x83o\x83" "b\x83t\x83@\x83\x8D\x81[ \x83}\x83" "C\x83" "e\x83" "B\x81[ \x83o\x83" "C\x83\\\x83\x93"}, /* 46: クレイジー バッファロー マイティー バイソン */
    {"Scud Viper Misty Serpent", "Scud Viper Misty Serpent", "Scud Viper Misty Serpent", "Scud Viper Misty Serpent", "Scud Viper Misty Serpent",
     "\x83X\x83J\x83" "b\x83h \x83o\x83" "C\x83p\x81[ \x83~\x83X\x83" "e\x83" "B \x83T\x81[\x83y\x83\x93\x83g"}, /* 47: スカッド バイパー ミスティ サーペント */
    {"Round Disk Flat Saucer", "Round Disk Flat Saucer", "Round Disk Flat Saucer", "Round Disk Flat Saucer", "Round Disk Flat Saucer",
     "\x83\x89\x83" "E\x83\x93\x83h \x83" "f\x83" "B\x83X\x83N \x83t\x83\x89\x83" "b\x83g \x83\\\x81[\x83T\x81["}, /* 48: ラウンド ディスク フラット ソーサー */
    {"Energy Crest Fever Unicorn", "Energy Crest Fever Unicorn", "Energy Crest Fever Unicorn", "Energy Crest Fever Unicorn", "Energy Crest Fever Unicorn",
     "\x83G\x83i\x83W\x81[ \x83N\x83\x8C\x83X\x83g \x83t\x83" "B\x81[\x83o\x81[ \x83\x86\x83j\x83R\x81[\x83\x93"}, /* 49: エナジー クレスト フィーバー ユニコーン */
    {"Euros -01", "Euros -01", "Euros -01", "Euros -01", "Euros -01",
     "\x83G\x83" "E\x83\x8D\x83X-01"}, /* 50: エウロス-01 */
    {"Triangle -GT -GT", "Triangle -GT -GT", "Triangle -GT -GT", "Triangle -GT -GT", "Triangle -GT -GT",
     "\x83g\x83\x89\x83" "C\x83" "A\x83\x93\x83O\x83\x8B GT GT"}, /* 51: トライアングル GT GT */
    {"Velocity -J -J", "Velocity -J -J", "Velocity -J -J", "Velocity -J -J", "Velocity -J -J",
     "\x83x\x83\x8D\x83V\x83" "e\x83" "B J J"}, /* 52: ベロシティ J J */
    {"Sunrise 140", "Sunrise 140", "Sunrise 140", "Sunrise 140", "Sunrise 140",
     "\x83T\x83\x93\x83\x89\x83" "C\x83Y 140"}, /* 53: サンライズ 140 */
    {"Saturn -SG", "Saturn -SG", "Saturn -SG", "Saturn -SG", "Saturn -SG",
     "\x83T\x83^\x81[\x83\x93 SG"}, /* 54: サターン SG */
    {"Bluster -X -X", "Bluster -X -X", "Bluster -X -X", "Bluster -X -X", "Bluster -X -X",
     "\x83u\x83\x89\x83X\x83^\x81[ X X"}, /* 55: ブラスター X X */
    {"Devilfish -RX -RX", "Devilfish -RX -RX", "Devilfish -RX -RX", "Devilfish -RX -RX", "Devilfish -RX -RX",
     "\x83" "f\x83r\x83\x8B\x83t\x83" "B\x83" "b\x83V\x83\x85 RX RX"}, /* 56: デビルフィッシュ RX RX */
    {"Mars -EX -EX", "Mars -EX -EX", "Mars -EX -EX", "Mars -EX -EX", "Mars -EX -EX",
     "\x83}\x81[\x83Y EX EX"}, /* 57: マーズ EX EX */
    {"Titan -G4 -G4", "Titan -G4 -G4", "Titan -G4 -G4", "Titan -G4 -G4", "Titan -G4 -G4",
     "\x83^\x83" "C\x83^\x83\x93 G4 G4"}, /* 58: タイタン G4 G4 */
    {"Extreme -ZZ -ZZ", "Extreme -ZZ -ZZ", "Extreme -ZZ -ZZ", "Extreme -ZZ -ZZ", "Extreme -ZZ -ZZ",
     "\x83G\x83N\x83X\x83g\x83\x8A\x81[\x83\x80 ZZ ZZ"}, /* 59: エクストリーム ZZ ZZ */
    {"Thunderbolt -V2 -V2", "Thunderbolt -V2 -V2", "Thunderbolt -V2 -V2", "Thunderbolt -V2 -V2", "Thunderbolt -V2 -V2",
     "\x83T\x83\x93\x83_\x81[\x83{\x83\x8B\x83g V2 V2"}, /* 60: サンダーボルト V2 V2 */
    {"Boxer -2C", "Boxer -2C", "Boxer -2C", "Boxer -2C", "Boxer -2C",
     "\x83{\x83N\x83T\x81[ 2C"}, /* 61: ボクサー 2C */
    {"Shuttle -M2 -M2", "Shuttle -M2 -M2", "Shuttle -M2 -M2", "Shuttle -M2 -M2", "Shuttle -M2 -M2",
     "\x83V\x83\x83\x83g\x83\x8B M2 M2"}, /* 62: シャトル M2 M2 */
    {"Punisher -4X -4X", "Punisher -4X -4X", "Punisher -4X -4X", "Punisher -4X -4X", "Punisher -4X -4X",
     "\x83p\x83j\x83V\x83\x83\x81[ 4X 4X"}, /* 63: パニシャー 4X 4X */
    {"Scorpion -R -R", "Scorpion -R -R", "Scorpion -R -R", "Scorpion -R -R", "Scorpion -R -R",
     "\x83X\x83R\x81[\x83s\x83I\x83\x93 R R"}, /* 64: スコーピオン R R */
    {"Raiden -88 -88", "Raiden -88 -88", "Raiden -88 -88", "Raiden -88 -88", "Raiden -88 -88",
     "\x83\x89\x83" "C\x83" "f\x83\x93 88 88"}, /* 65: ライデン 88 88 */
    {"Impulse 220", "Impulse 220", "Impulse 220", "Impulse 220", "Impulse 220",
     "\x83" "C\x83\x93\x83p\x83\x8B\x83X 220"}, /* 66: インパルス 220 */
    {"Bazooka -YS", "Bazooka -YS", "Bazooka -YS", "Bazooka -YS", "Bazooka -YS",
     "\x83o\x83Y\x81[\x83J YS"}, /* 67: バズーカ YS */
    {"Meteor -RR -RR", "Meteor -RR -RR", "Meteor -RR -RR", "Meteor -RR -RR", "Meteor -RR -RR",
     "\x83\x81\x83" "e\x83I RR RR"}, /* 68: メテオ RR RR */
    {"Tiger -RZ", "Tiger -RZ", "Tiger -RZ", "Tiger -RZ", "Tiger -RZ",
     "\x83^\x83" "C\x83K\x81[ RZ"}, /* 69: タイガー RZ */
    {"Hornet -FX -FX", "Hornet -FX -FX", "Hornet -FX -FX", "Hornet -FX -FX", "Hornet -FX -FX",
     "\x83z\x81[\x83l\x83" "b\x83g FX FX"}, /* 70: ホーネット FX FX */
    {"Jupiter -Q", "Jupiter -Q", "Jupiter -Q", "Jupiter -Q", "Jupiter -Q",
     "\x83W\x83\x85\x83s\x83^\x81[ Q"}, /* 71: ジュピター Q */
    {"Comet -V -V", "Comet -V -V", "Comet -V -V", "Comet -V -V", "Comet -V -V",
     "\x83R\x83\x81\x83" "b\x83g V V"}, /* 72: コメット V V */
    {"Crown -77 -77", "Crown -77 -77", "Crown -77 -77", "Crown -77 -77", "Crown -77 -77",
     "\x83N\x83\x89\x83" "E\x83\x93 77 77"}, /* 73: クラウン 77 77 */
    {"Triple -Z -Z", "Triple -Z -Z", "Triple -Z -Z", "Triple -Z -Z", "Triple -Z -Z",
     "\x83g\x83\x8A\x83v\x83\x8B Z Z"}, /* 74: トリプル Z Z */
};
/* clang-format on */

/* The first half of a part's name in language (its first two words, "Brave Eagle"; a name of one word as it is),
 * written to buf. Returns buf. */
/* @orig main_rel 0x0014EA74 */
char* sel_get_part_name_first(s16 part, char* buf, s16 language) {
    char second[0x40];
    char first[0x40];
    const char* name = s_sel_part_names[part][language];
    const char* word0;
    const char* word1;

    if (sel_count_words(name, " ") < 2) {
        sprintf(buf, "%s", sel_get_word(name, " ", 0, first));
    } else {
        if (sel_get_part_kind(part) == 0) {
            /* (a body: without the space when the second word starts with "-"; overwritten right below) */
            sel_get_word(name, " ", 0, first);
            sel_get_word(name, " ", 1, second);
            if (second[0] == '-') {
                sprintf(buf, "%s%s", first, second);
            } else {
                sprintf(buf, "%s %s", first, second);
            }
        }
        word1 = sel_get_word(name, " ", 1, second);
        word0 = sel_get_word(name, " ", 0, first);
        sprintf(buf, "%s %s", word0, word1);
    }
    return buf;
}

/* The second half of a part's name in language (its third and fourth words, "Strike Condor"; a name of one word as
 * it is), written to buf. Returns buf. */
/* @orig main_rel 0x0014EBF8 */
char* sel_get_part_name_second(s16 part, char* buf, s16 language) {
    char fourth[0x40];
    char third[0x40];
    const char* name = s_sel_part_names[part][language];
    const char* word2;
    const char* word3;

    if (sel_count_words(name, " ") < 2) {
        sprintf(buf, "%s", sel_get_word(name, " ", 0, third));
    } else {
        word3 = sel_get_word(name, " ", 3, fourth);
        word2 = sel_get_word(name, " ", 2, third);
        sprintf(buf, "%s %s", word2, word3);
    }
    return buf;
}

/* The third word of a part's name in language ("-GT" of "Triangle -GT -GT"; a name of one word as it is), written
 * to buf. Returns buf. (Nothing in the game calls it but sel_get_parts_machine_name.) */
/* @orig main_rel 0x0014ED00 */
char* sel_get_part_name_third(s16 part, char* buf, s16 language) {
    char word[0x40];
    const char* name = s_sel_part_names[part][language];

    if (sel_count_words(name, " ") < 2) {
        sprintf(buf, "%s", sel_get_word(name, " ", 0, word));
    } else {
        sprintf(buf, "%s", sel_get_word(name, " ", 2, word));
    }
    return buf;
}

/* clang-format off */
/* .rodata 0xB794: the names of the grade classes 0..9 per language (sel_get_grade_name shows only the plain
 * letters). */
static const char* const s_sel_grade_names[SEL_GRADE_CLASS_NUM][SEL_LANG_NUM] = {
    {"A+", "A+", "A+", "A+", "A+", "A+"},
    {"A", "A", "A", "A", "A", "A"},
    {"B+", "B+", "B+", "B+", "B+", "B+"},
    {"B", "B", "B", "B", "B", "B"},
    {"C+", "C+", "C+", "C+", "C+", "C+"},
    {"C", "C", "C", "C", "C", "C"},
    {"D+", "D+", "D+", "D+", "D+", "D+"},
    {"D", "D", "D", "D", "D", "D"},
    {"E+", "E+", "E+", "E+", "E+", "E+"},
    {"E", "E", "E", "E", "E", "E"},
};
/* clang-format on */

/* The letter of a grade class in language ("A".."E": the even classes count as the odd class above them), written
 * to buf. Returns buf. */
/* @orig main_rel 0x0014EE00 */
char* sel_get_grade_name(s16 grade, char* buf, s16 language) {
    switch (grade) {
        case 0:
            grade = 1;
            break;
        case 2:
            grade = 3;
            break;
        case 4:
            grade = 5;
            break;
        case 6:
            grade = 7;
            break;
        case 8:
            grade = 9;
            break;
    }
    strcpy(buf, s_sel_grade_names[grade][language]);
    return buf;
}

/* clang-format off */
/* .rodata 0xB884: the names of the part kinds (SEL_PART_KIND_*) per language. */
static const char* const s_sel_part_kind_names[SEL_PART_KIND_NUM][SEL_LANG_NUM] = {
    {"Body", "Body", "Body", "Body", "Body", "\x83{\x83" "f\x83" "B"},                         /* ボディ */
    {"CockPit", "CockPit", "CockPit", "CockPit", "CockPit", "\x83R\x83" "b\x83N\x83s\x83" "b\x83g"}, /* コックピット */
    {"Boost", "Boost", "Boost", "Boost", "Boost", "\x83u\x81[\x83X\x83g"},                     /* ブースト */
};
/* clang-format on */

/* The name of a part kind (SEL_PART_KIND_*) in language, written to buf. Returns buf. */
/* @orig main_rel 0x0014EEC4 */
char* sel_get_part_kind_name(s16 kind, char* buf, s16 language) {
    strcpy(buf, s_sel_part_kind_names[kind][language]);
    return buf;
}

/* The weight of a machine of parts: the sum of the weights of the three parts (each step truncated). */
/* @orig main_rel 0x0014EF40 */
s16 sel_get_parts_weight(s16 body, s16 cockpit, s16 booster) {
    SelPartInfo info;
    s16 weight;

    sel_get_part_info(body, &info);
    weight = (s16)(s32)info.weight;
    sel_get_part_info(cockpit, &info);
    weight = (s16)(s32)(weight + info.weight);
    sel_get_part_info(booster, &info);
    return (s16)(s32)(weight + info.weight);
}

/* The number of parts. */
/* @orig main_rel 0x0014F014 */
s16 sel_get_part_num(void) { return PROGRESS_PART_NUM; }

/* The part functions below (to sel_get_part_kind) each copy a table of the part records of their own to the stack
 * (.rodata 0xB8D8, 0xBD88, 0xC6E8: the ids and kinds of s_sel_part_infos, other values in the fields they do not
 * read) and the flag functions one of the flags of sel_get_part_flags (.rodata 0x99D8); here they read those
 * tables directly. */

/* The number of parts of a kind (SEL_PART_KIND_*). */
/* @orig main_rel 0x0014F01C */
s16 sel_get_part_kind_num(s16 kind) {
    s16 count = 0;
    s16 i;

    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        if (kind == s_sel_part_infos[i].kind) {
            count++;
        }
    }
    return count;
}

/* Part n of a kind (in id order), -1 if the kind has fewer parts. */
/* @orig main_rel 0x0014F090 */
s16 sel_get_part_of_kind(s16 kind, s16 n) {
    s16 found = 0;
    s16 i;

    for (i = 0; i < PROGRESS_PART_NUM; i++) {
        if (kind == s_sel_part_infos[i].kind) {
            if (found == n) {
                return i;
            }
            found++;
        }
    }
    return -1;
}

/* The position of part among the parts of kind, -1 if it is not of that kind. */
/* @orig main_rel 0x0014F118 */
s16 sel_get_part_index_in_kind(s16 part, s16 kind) {
    s16 i;

    for (i = 0; i < sel_get_part_kind_num(kind); i++) {
        if (part == sel_get_part_of_kind(kind, i)) {
            return i;
        }
    }
    return -1;
}

/* The position of part among the parts of kind whose flags (sel_get_part_flags) have a bit of mask, -1 if it is not
 * one of them. */
/* @orig main_rel 0x0014F19C */
s16 sel_get_part_index_in_kind_flags(s16 part, s16 kind, u32 mask) {
    s16 found = 0;
    s16 other;
    s16 i;

    for (i = 0; i < sel_get_part_kind_num(kind); i++) {
        other = sel_get_part_of_kind(kind, i);
        if (mask & sel_get_part_flags(other)) {
            if (other == part) {
                return found;
            }
            found++;
        }
    }
    return -1;
}

/* Part n of a kind counting only the parts whose flags (sel_get_part_flags) have a bit of mask, -1 if there are
 * fewer. */
/* @orig main_rel 0x0014F270 */
s16 sel_get_part_of_kind_flags(s16 n, s16 kind, u32 mask) {
    s16 found = 0;
    s16 part;
    s16 i;

    for (i = 0; i < sel_get_part_kind_num(kind); i++) {
        part = sel_get_part_of_kind(kind, i);
        if (mask & sel_get_part_flags(part)) {
            if (found == n) {
                return part;
            }
            found++;
        }
    }
    return -1;
}

/* The kind of a part (SEL_PART_KIND_*). */
/* @orig main_rel 0x0014F344 */
s16 sel_get_part_kind(s16 part) { return s_sel_part_infos[part].kind; }

/* For a custom machine (id >= SEL_MACHINE_NUM): copies the parts of `custom` into the model parameters
 * (a part that is not in its category's list becomes the category's first part) and marks them
 * CAR_MODEL_PARAMS_FLAG_PARTS. */
/* @orig main_rel 0x0014F38C */
void sel_model_params_set_parts(CarModelParams* params, CustomMachine* custom) {
    s16 part;
    s16 i;
    s16 j;

    if (params->machine <= SEL_MACHINE_NUM - 1) {
        return;
    }
    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        params->parts.parts[i] = custom->parts[i].part_id;
        part = params->parts.parts[i];
        for (j = 0;; j++) {
            if (j >= sel_get_part_kind_num(i)) {
                j = -1;
                break;
            }
            if (part == sel_get_part_of_kind(i, j)) {
                break;
            }
        }
        if (j == -1) {
            params->parts.parts[i] = sel_get_part_of_kind(i, 0);
        }
    }
    params->flags |= CAR_MODEL_PARAMS_FLAG_PARTS;
}

/* Queues the files of the parts of spec for loading (all three must be parts): per part "parts_<name>.tpl", the
 * models of the colour variants of spec->variant_mask ("parts_<name>.gma" for variant 0, else
 * "parts_<name>_0<n + 1>.gma") and "parts_<name>.fmi" (the names are turned into lower case in place, as
 * sel_machine_disp_load does). */
/* @orig main_rel 0x0014F46C */
void sel_machine_disp_request_files(const SelPartsSpec* spec) {
    char fmi_name[0x20];
    char tpl_name[0x20];
    char gma_name[0x20];
    char* name;
    s16 i;
    s16 j;
    s16 k;

    for (i = 0; (u32)i < SEL_PART_NUM; i++) {
        name = s_sel_part_file_names[spec->parts[i]];
        for (j = 0; (size_t)j < strlen(name); j++) {
            name[j] = (char)tolower((u8)name[j]);
        }
        sprintf(tpl_name, "parts_%s.tpl", name);
        load_request_file(tpl_name, LOAD_REQ_FILE);
        for (k = 0; k < SEL_PART_VARIANT_NUM; k++) {
            if (spec->variant_mask & (1u << k)) {
                if (k == 0) {
                    sprintf(gma_name, "parts_%s.gma", name);
                } else {
                    sprintf(gma_name, "parts_%s_0%d.gma", name, k + 1);
                }
                load_request_file(gma_name, LOAD_REQ_FILE);
            }
        }
        sprintf(fmi_name, "parts_%s.fmi", name);
        load_request_file(fmi_name, LOAD_REQ_FILE);
    }
}

/* The parameter record of a part: &g_car_part_params[kind][position of the part among the parts of its kind] (the
 * console returns its address in the page-table mapped cardata.lz, 0x23801F04 + ...). */
/* @orig main_rel 0x0014F608 */
CarParam* sel_get_part_param(s16 part) {
    CarParam* params;
    s16 kind;

    kind = sel_get_part_kind(part);
    switch (kind) {
        case SEL_PART_KIND_BODY:
            params = g_car_part_params[SEL_PART_KIND_BODY];
            break;
        case SEL_PART_KIND_COCKPIT:
            params = g_car_part_params[SEL_PART_KIND_COCKPIT];
            break;
        case SEL_PART_KIND_BOOSTER:
            params = g_car_part_params[SEL_PART_KIND_BOOSTER];
            break;
        default:
            params = g_car_part_params[SEL_PART_KIND_BODY];
            break;
    }
    /* (a part that is not found gives index -1, the record before the kind's first one; not for valid parts) */
    return &params[sel_get_part_index_in_kind(part, kind)];
}

/* The parameter record of a machine of parts in out (returned): the name "Customize"; the weight and most values the
 * sums of the three parts' values; CAR_PARAM_BOOST_STRENGTH (0x34) scaled by the weight (heavier than 1200 a
 * little more, lighter a little less); CAR_PARAM_DAMAGE_FACTOR (0x44) the product of the body's and the cockpit's;
 * the contact points and wall corners (0x54-0xB3), CAR_PARAM_GRIP_LIMIT and CAR_PARAM_SLIDE_GRIP_LIMIT (0x10,
 * 0x14) the body's, the camera factors (0x4C, 0x50) the cockpit's; CAR_PARAM_BYTE_GRIP_HOLD_LEN the sum and
 * CAR_PARAM_BYTE_FLAGS the bitwise or of the parts' bytes (bytes 2 and 3 of byte_params are left as they are). A
 * balance made of the fourth characters of the body's and the cockpit's names changes the grip limits,
 * CAR_PARAM_SIDE_GRIP_STRENGTH and CAR_PARAM_TURN_TORQUE (the parts share one name in cardata.lz, so it is 0). */
/* @orig main_rel 0x0014F6F8 */
CarParam* sel_get_parts_param(s16 body, s16 cockpit, s16 booster, CarParam* out) {
    const CarParam* body_param;
    const CarParam* cockpit_param;
    const CarParam* booster_param;
    f32 balance;
    f32 weight_factor;

    body_param = sel_get_part_param(body);
    cockpit_param = sel_get_part_param(cockpit);
    booster_param = sel_get_part_param(booster);

    out->name = "Customize";
    balance = (f32)((u8)body_param->name[3] - (u8)cockpit_param->name[3]) * 0.125f;
    out->stats[CAR_PARAM_WEIGHT] = body_param->stats[CAR_PARAM_WEIGHT] + cockpit_param->stats[CAR_PARAM_WEIGHT] +
                                   booster_param->stats[CAR_PARAM_WEIGHT]; /* 0x04 weight */
    weight_factor = out->stats[CAR_PARAM_WEIGHT] - 1200.0f;
    if (weight_factor > 0.0f) {
        weight_factor *= 0.000222222225f; /* 1 / 4500 */
    } else {
        weight_factor *= 0.000214285727f; /* 3 / 14000 */
    }
    weight_factor += 1.0f;
    out->stats[CAR_PARAM_ACCELERATION] = body_param->stats[CAR_PARAM_ACCELERATION] +
                                         cockpit_param->stats[CAR_PARAM_ACCELERATION] +
                                         booster_param->stats[CAR_PARAM_ACCELERATION]; /* 0x08 */
    out->stats[CAR_PARAM_TOP_SPEED] = body_param->stats[CAR_PARAM_TOP_SPEED] +
                                      cockpit_param->stats[CAR_PARAM_TOP_SPEED] +
                                      booster_param->stats[CAR_PARAM_TOP_SPEED]; /* 0x0C */
    out->stats[CAR_PARAM_DRIFT_FACTOR] = body_param->stats[CAR_PARAM_DRIFT_FACTOR] +
                                         cockpit_param->stats[CAR_PARAM_DRIFT_FACTOR] +
                                         booster_param->stats[CAR_PARAM_DRIFT_FACTOR]; /* 0x1C */
    out->stats[CAR_PARAM_SIDE_GRIP_STRENGTH] = body_param->stats[CAR_PARAM_SIDE_GRIP_STRENGTH] +
                                               cockpit_param->stats[CAR_PARAM_SIDE_GRIP_STRENGTH] +
                                               booster_param->stats[CAR_PARAM_SIDE_GRIP_STRENGTH]; /* 0x18 */
    out->stats[CAR_PARAM_SIDE_GRIP_STRENGTH] =
        out->stats[CAR_PARAM_SIDE_GRIP_STRENGTH] + 0.3f * out->stats[CAR_PARAM_SIDE_GRIP_STRENGTH] * balance;
    out->stats[CAR_PARAM_TURN_TORQUE] = body_param->stats[CAR_PARAM_TURN_TORQUE] +
                                        cockpit_param->stats[CAR_PARAM_TURN_TORQUE] +
                                        booster_param->stats[CAR_PARAM_TURN_TORQUE]; /* 0x20 */
    out->stats[CAR_PARAM_TURN_TORQUE] =
        out->stats[CAR_PARAM_TURN_TORQUE] - 0.3f * out->stats[CAR_PARAM_TURN_TORQUE] * balance;
    out->stats[CAR_PARAM_STRAFE_TURN_TORQUE] = body_param->stats[CAR_PARAM_STRAFE_TURN_TORQUE] +
                                               cockpit_param->stats[CAR_PARAM_STRAFE_TURN_TORQUE] +
                                               booster_param->stats[CAR_PARAM_STRAFE_TURN_TORQUE]; /* 0x24 */
    out->stats[CAR_PARAM_STRAFE_THRUST_ANGLE] = body_param->stats[CAR_PARAM_STRAFE_THRUST_ANGLE] +
                                                cockpit_param->stats[CAR_PARAM_STRAFE_THRUST_ANGLE] +
                                                booster_param->stats[CAR_PARAM_STRAFE_THRUST_ANGLE]; /* 0x28 */
    out->stats[CAR_PARAM_STEER_THRUST_ANGLE] = body_param->stats[CAR_PARAM_STEER_THRUST_ANGLE] +
                                               cockpit_param->stats[CAR_PARAM_STEER_THRUST_ANGLE] +
                                               booster_param->stats[CAR_PARAM_STEER_THRUST_ANGLE]; /* 0x2C */
    out->stats[CAR_PARAM_SLIDE_SPIN_DAMPING] = body_param->stats[CAR_PARAM_SLIDE_SPIN_DAMPING] +
                                               cockpit_param->stats[CAR_PARAM_SLIDE_SPIN_DAMPING] +
                                               booster_param->stats[CAR_PARAM_SLIDE_SPIN_DAMPING]; /* 0x30 */
    out->stats[CAR_PARAM_BOOST_STRENGTH] =
        weight_factor * (body_param->stats[CAR_PARAM_BOOST_STRENGTH] + cockpit_param->stats[CAR_PARAM_BOOST_STRENGTH] +
                         booster_param->stats[CAR_PARAM_BOOST_STRENGTH]); /* 0x34 */
    out->stats[CAR_PARAM_BOOST_DURATION] = body_param->stats[CAR_PARAM_BOOST_DURATION] +
                                           cockpit_param->stats[CAR_PARAM_BOOST_DURATION] +
                                           booster_param->stats[CAR_PARAM_BOOST_DURATION]; /* 0x38 */
    out->stats[CAR_PARAM_SIDE_DRAG] = body_param->stats[CAR_PARAM_SIDE_DRAG] +
                                      cockpit_param->stats[CAR_PARAM_SIDE_DRAG] +
                                      booster_param->stats[CAR_PARAM_SIDE_DRAG]; /* 0x3C */
    out->stats[CAR_PARAM_THROTTLE_DECAY] = body_param->stats[CAR_PARAM_THROTTLE_DECAY] +
                                           cockpit_param->stats[CAR_PARAM_THROTTLE_DECAY] +
                                           booster_param->stats[CAR_PARAM_THROTTLE_DECAY]; /* 0x40 */
    out->stats[CAR_PARAM_DAMAGE_FACTOR] =
        body_param->stats[CAR_PARAM_DAMAGE_FACTOR] * cockpit_param->stats[CAR_PARAM_DAMAGE_FACTOR]; /* 0x44 */
    out->byte_params[CAR_PARAM_BYTE_GRIP_HOLD_LEN] = (u8)(body_param->byte_params[CAR_PARAM_BYTE_GRIP_HOLD_LEN] +
                                                          cockpit_param->byte_params[CAR_PARAM_BYTE_GRIP_HOLD_LEN] +
                                                          booster_param->byte_params[CAR_PARAM_BYTE_GRIP_HOLD_LEN]);
    out->stats[CAR_PARAM_GRIP_LIMIT] =
        body_param->stats[CAR_PARAM_GRIP_LIMIT] + body_param->stats[CAR_PARAM_GRIP_LIMIT] * balance; /* 0x10 */
    out->stats[CAR_PARAM_SLIDE_GRIP_LIMIT] = body_param->stats[CAR_PARAM_SLIDE_GRIP_LIMIT] +
                                             body_param->stats[CAR_PARAM_SLIDE_GRIP_LIMIT] * balance; /* 0x14 */
    out->view_and_points[CAR_PARAM_CAMERA_TURN_FOLLOW] =
        cockpit_param->view_and_points[CAR_PARAM_CAMERA_TURN_FOLLOW]; /* 0x4C */
    out->view_and_points[CAR_PARAM_CAMERA_UP_FOLLOW] =
        cockpit_param->view_and_points[CAR_PARAM_CAMERA_UP_FOLLOW]; /* 0x50 */
    out->byte_params[CAR_PARAM_BYTE_FLAGS] = body_param->byte_params[CAR_PARAM_BYTE_FLAGS] |
                                             cockpit_param->byte_params[CAR_PARAM_BYTE_FLAGS] |
                                             booster_param->byte_params[CAR_PARAM_BYTE_FLAGS];
    /* 0x54-0xB3: the body's contact points and wall corners (eight Vec), copied word by word */
    memcpy(&out->view_and_points[CAR_PARAM_CONTACT_POINTS], &body_param->view_and_points[CAR_PARAM_CONTACT_POINTS],
           sizeof(out->view_and_points) - CAR_PARAM_CONTACT_POINTS * sizeof(out->view_and_points[0]));
    return out;
}

/* The parameter record of player's custom machine of parts (game.c's custom machines) in out. */
/* @orig main_rel 0x0014FC80 */
void sel_get_custom_machine_param(s16 player, CarParam* out) {
    CustomMachine* machine = &game_get_custom_machines()[player];

    sel_get_parts_param(machine->parts[0].part_id, machine->parts[1].part_id, machine->parts[2].part_id, out);
}

/* Copies the first count keys of the named part combinations, sorted, to dst (start-up). */
/* @orig main_rel 0x0014FCE4 */
void sel_init_part_combo_keys(s32* dst, s16 count) {
    static const s32 combo_keys[SEL_SORTED_TABLE_NUM] = {
        SEL_PART_COMBO_KEY(1, 26, 70),  SEL_PART_COMBO_KEY(1, 39, 59),  SEL_PART_COMBO_KEY(1, 46, 62),
        SEL_PART_COMBO_KEY(2, 31, 55),  SEL_PART_COMBO_KEY(2, 48, 63),  SEL_PART_COMBO_KEY(3, 27, 60),
        SEL_PART_COMBO_KEY(3, 31, 68),  SEL_PART_COMBO_KEY(3, 40, 54),  SEL_PART_COMBO_KEY(3, 49, 71),
        SEL_PART_COMBO_KEY(4, 30, 51),  SEL_PART_COMBO_KEY(4, 40, 72),  SEL_PART_COMBO_KEY(5, 33, 50),
        SEL_PART_COMBO_KEY(6, 31, 59),  SEL_PART_COMBO_KEY(6, 33, 50),  SEL_PART_COMBO_KEY(6, 36, 53),
        SEL_PART_COMBO_KEY(7, 25, 51),  SEL_PART_COMBO_KEY(7, 26, 53),  SEL_PART_COMBO_KEY(7, 30, 50),
        SEL_PART_COMBO_KEY(7, 44, 71),  SEL_PART_COMBO_KEY(8, 44, 73),  SEL_PART_COMBO_KEY(9, 35, 54),
        SEL_PART_COMBO_KEY(9, 37, 61),  SEL_PART_COMBO_KEY(9, 41, 67),  SEL_PART_COMBO_KEY(9, 47, 55),
        SEL_PART_COMBO_KEY(10, 29, 66), SEL_PART_COMBO_KEY(10, 30, 50), SEL_PART_COMBO_KEY(10, 31, 62),
        SEL_PART_COMBO_KEY(10, 36, 71), SEL_PART_COMBO_KEY(10, 42, 71), SEL_PART_COMBO_KEY(10, 45, 66),
        SEL_PART_COMBO_KEY(11, 46, 57), SEL_PART_COMBO_KEY(11, 48, 70), SEL_PART_COMBO_KEY(12, 28, 61),
        SEL_PART_COMBO_KEY(12, 31, 67), SEL_PART_COMBO_KEY(12, 34, 52), SEL_PART_COMBO_KEY(12, 34, 67),
        SEL_PART_COMBO_KEY(12, 38, 53), SEL_PART_COMBO_KEY(12, 44, 67), SEL_PART_COMBO_KEY(12, 48, 73),
        SEL_PART_COMBO_KEY(13, 32, 60), SEL_PART_COMBO_KEY(13, 33, 59), SEL_PART_COMBO_KEY(13, 39, 58),
        SEL_PART_COMBO_KEY(13, 43, 68), SEL_PART_COMBO_KEY(14, 28, 58), SEL_PART_COMBO_KEY(14, 30, 66),
        SEL_PART_COMBO_KEY(14, 36, 61), SEL_PART_COMBO_KEY(15, 31, 68), SEL_PART_COMBO_KEY(15, 35, 53),
        SEL_PART_COMBO_KEY(15, 46, 63), SEL_PART_COMBO_KEY(15, 46, 66), SEL_PART_COMBO_KEY(15, 49, 53),
        SEL_PART_COMBO_KEY(16, 25, 51), SEL_PART_COMBO_KEY(16, 37, 63), SEL_PART_COMBO_KEY(16, 44, 63),
        SEL_PART_COMBO_KEY(17, 26, 53), SEL_PART_COMBO_KEY(17, 38, 52), SEL_PART_COMBO_KEY(17, 46, 73),
        SEL_PART_COMBO_KEY(18, 26, 54), SEL_PART_COMBO_KEY(18, 27, 56), SEL_PART_COMBO_KEY(18, 32, 64),
        SEL_PART_COMBO_KEY(18, 34, 65), SEL_PART_COMBO_KEY(19, 26, 55), SEL_PART_COMBO_KEY(19, 33, 66),
        SEL_PART_COMBO_KEY(19, 45, 58), SEL_PART_COMBO_KEY(20, 27, 60), SEL_PART_COMBO_KEY(20, 29, 66),
        SEL_PART_COMBO_KEY(20, 43, 56), SEL_PART_COMBO_KEY(20, 49, 73), SEL_PART_COMBO_KEY(21, 31, 68),
        SEL_PART_COMBO_KEY(21, 35, 64), SEL_PART_COMBO_KEY(22, 38, 57), SEL_PART_COMBO_KEY(22, 48, 62),
        SEL_PART_COMBO_KEY(23, 36, 50), SEL_PART_COMBO_KEY(23, 37, 65), SEL_PART_COMBO_KEY(23, 44, 67),
        SEL_PART_COMBO_KEY(24, 43, 71), SEL_PART_COMBO_KEY(24, 47, 74),
    };
    s32 keys[SEL_SORTED_TABLE_NUM];

    memcpy(keys, combo_keys, sizeof(keys));
    sel_sort_s32(keys, SEL_SORTED_TABLE_NUM);
    mem_copy_fast(dst, keys, count * sizeof(s32));
}

/* qsort comparison of two s32 (ascending). */
/* @orig main_rel 0x0014FD6C */
int sel_compare_s32(const void* a, const void* b) { return *(const s32*)a - *(const s32*)b; }

/* Sorts count s32 values in ascending order. */
/* @orig main_rel 0x0014FD7C */
void sel_sort_s32(s32* values, s16 count) { msl_qsort(values, count, sizeof(s32), sel_compare_s32); }

/* Word `index` of str (words separated by the characters of delim: strtok on a copy) copied to out; the whole str
 * when it has fewer words. Returns out. */
/* @orig main_rel 0x0014FDAC */
char* sel_get_word(const char* str, const char* delim, s16 index, char* out) {
    char copy[0x40];
    char* word;
    s16 i;

    strcpy(copy, str);
    for (word = strtok(copy, delim), i = 0; word != NULL; word = strtok(NULL, delim), i++) {
        if (i == index) {
            strcpy(out, word);
            return out;
        }
    }
    strcpy(out, str);
    return out;
}

/* The number of words of str (strtok on a copy with delim). */
/* @orig main_rel 0x0014FE48 */
s16 sel_count_words(const char* str, const char* delim) {
    char copy[0x40];
    char* word;
    s16 count;

    strcpy(copy, str);
    for (word = strtok(copy, delim), count = 0; word != NULL; word = strtok(NULL, delim)) {
        count++;
    }
    return count;
}

/* clang-format off */
/* .data 0x44818: the names of the named part combinations per language, in the order of the sorted keys
 * (g_sel_sorted_table; the European languages have none). 8 bytes 0xFF follow (.data 0x44F50) that nothing reads. */
static const char* const s_sel_combo_names[SEL_SORTED_TABLE_NUM][SEL_LANG_NUM] = {
    {"Gladiator", "", "", "", "", "\x83O\x83\x89\x83" "f\x83" "B\x83G\x81[\x83^\x81["}, /* 0: グラディエーター */
    {"Jabberwock", "", "", "", "", "\x83W\x83\x83\x83o\x83" "E\x83H\x83" "b\x83N"}, /* 1: ジャバウォック */
    {"Final Evolution", "", "", "", "", "\x83t\x83@\x83" "C\x83i\x83\x8B\x81@\x83G\x83{\x83\x8A\x83\x85\x81[\x83V\x83\x87\x83\x93"}, /* 2: ファイナル　エボリューション */
    {"Super Nova", "", "", "", "", "\x83X\x81[\x83p\x81[\x81@\x83m\x83\x94\x83@"}, /* 3: スーパー　ノヴァ */
    {"Satellite Orb", "", "", "", "", "\x83T\x83" "e\x83\x89\x83" "C\x83g \x83I\x81[\x83u"}, /* 4: サテライト オーブ */
    {"Hard Banger", "", "", "", "", "\x83n\x81[\x83h\x81@\x83o\x83\x93\x83K\x81["}, /* 5: ハード　バンガー */
    {"Big Ace", "", "", "", "", "\x83r\x83" "b\x83O\x81@\x83G\x81[\x83X"}, /* 6: ビッグ　エース */
    {"Hippopotamus", "", "", "", "", "\x83q\x83|\x83p\x83^\x83}\x83X"}, /* 7: ヒポパタマス */
    {"Don Quixote", "", "", "", "", "\x83h\x83\x93\x81@\x83L\x83z\x81[\x83" "e"}, /* 8: ドン　キホーテ */
    {"Red Salamander", "", "", "", "", "\x83\x8C\x83" "b\x83h\x81@\x83T\x83\x89\x83}\x83\x93\x83_\x81["}, /* 9: レッド　サラマンダー */
    {"Queen Sapphire", "", "", "", "", "\x83N\x83" "C\x81[\x83\x93 \x83T\x83t\x83@\x83" "C\x83" "A"}, /* 10: クイーン サファイア */
    {"Centaurus", "", "", "", "", "\x83P\x83\x93\x83^\x83" "E\x83\x8B\x83X"}, /* 11: ケンタウルス */
    {"Grand Elephant", "", "", "", "", "\x83O\x83\x89\x83\x93\x83h \x83G\x83\x8C\x83t\x83@\x83\x93\x83g"}, /* 12: グランド エレファント */
    {"Triumph", "", "", "", "", "\x83g\x83\x89\x83" "C\x83" "A\x83\x93\x83t"}, /* 13: トライアンフ */
    {"Scorcher", "", "", "", "", "\x83X\x83R\x83" "b\x83`\x83\x83\x81["}, /* 14: スコッチャー */
    {"Blue Streak", "", "", "", "", "\x83u\x83\x8B\x81[\x83X\x81@\x83g\x83\x8A\x81[\x83N"}, /* 15: ブルース　トリーク */
    {"White Sylph", "", "", "", "", "\x83z\x83\x8F\x83" "C\x83g\x81@\x83V\x83\x8B\x83t"}, /* 16: ホワイト　シルフ */
    {"Carbuncle", "", "", "", "", "\x83J\x81[\x83o\x83\x93\x83N\x83\x8B"}, /* 17: カーバンクル */
    {"Pleiades", "", "", "", "", "\x83v\x83\x8C\x83" "A\x83" "f\x83" "B\x81[\x83Y"}, /* 18: プレアディーズ */
    {"Chrono Symphony", "", "", "", "", "\x83N\x83\x8D\x83m \x83V\x83\x93\x83t\x83H\x83j\x81["}, /* 19: クロノ シンフォニー */
    {"Icarus Wing", "", "", "", "", "\x83" "C\x83J\x83\x8D\x83X \x83" "E\x83" "C\x83\x93\x83O"}, /* 20: イカロス ウイング */
    {"Gargoyle", "", "", "", "", "\x83K\x81[\x83S\x83" "C\x83\x8B"}, /* 21: ガーゴイル */
    {"Out Rider", "", "", "", "", "\x83" "A\x83" "E\x83g\x83\x89\x83" "C\x83_\x81["}, /* 22: アウトライダー */
    {"Liberator", "", "", "", "", "\x83\x8A\x83x\x83\x8C\x83" "C\x83^\x81["}, /* 23: リベレイター */
    {"Trickster", "", "", "", "", "\x83g\x83\x8A\x83" "b\x83N\x83X\x83^\x81["}, /* 24: トリックスター */
    {"Savanna Buggy", "", "", "", "", "\x83T\x83o\x83\x93\x83i \x83o\x83M\x81["}, /* 25: サバンナ バギー */
    {"Blue Undine", "", "", "", "", "\x83u\x83\x8B\x81[\x81@\x83" "E\x83\x93\x83" "f\x83" "B\x81[\x83l"}, /* 26: ブルー　ウンディーネ */
    {"Valkyrie", "", "", "", "", "\x83\x94\x83@\x83\x8B\x83L\x83\x8A\x81["}, /* 27: ヴァルキリー */
    {"Fortissimo", "", "", "", "", "\x83t\x83H\x83\x8B\x83" "e\x83" "B\x83" "b\x83V\x83\x82"}, /* 28: フォルティッシモ */
    {"Bird Of Paradise", "", "", "", "", "\x83o\x81[\x83h\x81@\x83I\x83u\x81@\x83p\x83\x89\x83_\x83" "C\x83X"}, /* 29: バード　オブ　パラダイス */
    {"Bahamut", "", "", "", "", "\x83o\x83n\x83\x80\x81[\x83g"}, /* 30: バハムート */
    {"Southern Cross", "", "", "", "", "\x83T\x83U\x83\x93\x81@\x83N\x83\x8D\x83X"}, /* 31: サザン　クロス */
    {"Sockdolager", "", "", "", "", "\x83\\\x83" "b\x83N\x83h\x83\x8C\x83" "C\x83K\x81["}, /* 32: ソックドレイガー */
    {"High Roller", "", "", "", "", "\x83n\x83" "C \x83\x8D\x81[\x83\x89\x81["}, /* 33: ハイ ローラー */
    {"Strong Gustav", "", "", "", "", "\x83X\x83g\x83\x8D\x83\x93\x83O \x83O\x83X\x83^\x83t"}, /* 34: ストロング グスタフ */
    {"Desert Camel", "", "", "", "", "\x83" "f\x83U\x81[\x83g\x81@\x83L\x83\x83\x83\x81\x83\x8B"}, /* 35: デザート　キャメル */
    {"Mammoth Impact", "", "", "", "", "\x83}\x83\x93\x83\x82\x83X\x81@\x83" "C\x83\x93\x83p\x83N\x83g"}, /* 36: マンモス　インパクト */
    {"Curio Rider", "", "", "", "", "\x83N\x83\x8A\x83I\x81@\x83\x89\x83" "C\x83_\x81["}, /* 37: クリオ　ライダー */
    {"Muscle Empress", "", "", "", "", "\x83}\x83" "b\x83X\x83\x8B \x83G\x83\x93\x83v\x83\x8C\x83X"}, /* 38: マッスル エンプレス */
    {"Nightmare", "", "", "", "", "\x83i\x83" "C\x83g\x83\x81\x83" "A"}, /* 39: ナイトメア */
    {"Almagest", "", "", "", "", "\x83" "A\x83\x8B\x83}\x83Q\x83X\x83g"}, /* 40: アルマゲスト */
    {"King Neptune", "", "", "", "", "\x83L\x83\x93\x83O \x83l\x83v\x83`\x83\x85\x81[\x83\x93"}, /* 41: キング ネプチューン */
    {"Bandersnatch", "", "", "", "", "\x83o\x83\x93\x83_\x81[\x83X\x83i\x83" "b\x83`"}, /* 42: バンダースナッチ */
    {"Beat The Beast", "", "", "", "", "\x83r\x81[\x83g \x83U \x83r\x81[\x83X\x83g"}, /* 43: ビート ザ ビースト */
    {"Liberty Triton", "", "", "", "", "\x83\x8A\x83o\x83" "e\x83" "B \x83g\x83\x8A\x83g\x83\x93"}, /* 44: リバティ トリトン */
    {"Fire Ball", "", "", "", "", "\x83t\x83@\x83" "C\x83" "A\x81[\x81@\x83{\x81[\x83\x8B"}, /* 45: ファイアー　ボール */
    {"Poseidon", "", "", "", "", "\x83|\x83Z\x83" "C\x83h\x83\x93"}, /* 46: ポセイドン */
    {"Leviathan", "", "", "", "", "\x83\x8A\x83o\x83" "C\x83" "A\x83T\x83\x93"}, /* 47: リバイアサン */
    {"Final Revolution", "", "", "", "", "\x83t\x83@\x83" "C\x83i\x83\x8B\x81@\x83\x8C\x83{\x83\x8A\x83\x85\x81[\x83V\x83\x87\x83\x93"}, /* 48: ファイナル　レボリューション */
    {"Notorious Gear", "", "", "", "", "\x83m\x81[\x83g\x83\x8A\x83" "A\x83X\x81@\x83M\x83" "A"}, /* 49: ノートリアス　ギア */
    {"Trailblazer", "", "", "", "", "\x83g\x83\x8C\x83" "C\x83\x8B\x83u\x83\x8C\x83" "C\x83U\x81["}, /* 50: トレイルブレイザー */
    {"Enigma", "", "", "", "", "\x83G\x83j\x83O\x83}"}, /* 51: エニグマ */
    {"Alexander", "", "", "", "", "\x83" "A\x83\x8C\x83N\x83T\x83\x93\x83_\x81["}, /* 52: アレクサンダー */
    {"Excalibur", "", "", "", "", "\x83G\x83N\x83X\x83J\x83\x8A\x83o\x81["}, /* 53: エクスカリバー */
    {"Hermes Star", "", "", "", "", "\x83w\x83\x8B\x83\x81\x83X \x83X\x83^\x81["}, /* 54: ヘルメス スター */
    {"Thunder Storm", "", "", "", "", "\x83T\x83\x93\x83_\x81[\x81@\x83X\x83g\x81[\x83\x80"}, /* 55: サンダー　ストーム */
    {"Crazy Minotaur", "", "", "", "", "\x83N\x83\x8C\x83" "C\x83W\x81[\x81@\x83~\x83m\x83^\x83" "E\x83\x89\x83X"}, /* 56: クレイジー　ミノタウラス */
    {"Kaleidoscope", "", "", "", "", "\x83J\x83\x8C\x83" "C\x83h\x83X\x83R\x81[\x83v"}, /* 57: カレイドスコープ */
    {"Eliminator", "", "", "", "", "\x83G\x83\x8A\x83~\x83l\x83" "C\x83^\x81["}, /* 58: エリミネイター */
    {"Long Shot", "", "", "", "", "\x83\x8D\x83\x93\x83O\x81@\x83V\x83\x87\x83" "b\x83g"}, /* 59: ロング　ショット */
    {"Salvation", "", "", "", "", "\x83T\x83\x8B\x83x\x83" "C\x83V\x83\x87\x83\x93"}, /* 60: サルベイション */
    {"Sleipnir", "", "", "", "", "\x83X\x83\x8C\x83" "C\x83v\x83j\x83\x8B"}, /* 61: スレイプニル */
    {"Emerald Pegasus", "", "", "", "", "\x83G\x83\x81\x83\x89\x83\x8B\x83h \x83y\x83K\x83T\x83X"}, /* 62: エメラルド ペガサス */
    {"Master Work", "", "", "", "", "\x83}\x83X\x83^\x81[\x81@\x83\x8F\x81[\x83N"}, /* 63: マスター　ワーク */
    {"Van Guard", "", "", "", "", "\x83\x94\x83@\x83\x93\x81@\x83K\x81[\x83h"}, /* 64: ヴァン　ガード */
    {"Splash Mermaid", "", "", "", "", "\x83X\x83v\x83\x89\x83" "b\x83V\x83\x85 \x83}\x81[\x83\x81\x83" "C\x83h"}, /* 65: スプラッシュ マーメイド */
    {"Aqua Griffin", "", "", "", "", "\x83" "A\x83N\x83" "A\x81@\x83O\x83\x8A\x83t\x83" "B\x83\x93"}, /* 66: アクア　グリフィン */
    {"Turbulence", "", "", "", "", "\x83^\x81[\x83r\x83\x85\x83\x89\x83\x93\x83X"}, /* 67: タービュランス */
    {"Hermit Crab", "", "", "", "", "\x83n\x81[\x83~\x83" "b\x83g \x83N\x83\x89\x83u"}, /* 68: ハーミット クラブ */
    {"Astro Scorpion", "", "", "", "", "\x83" "A\x83X\x83g\x83\x8D\x81@\x83X\x83R\x81[\x83s\x83I\x83\x93"}, /* 69: アストロ　スコーピオン */
    {"Prominence", "", "", "", "", "\x83v\x83\x8D\x83~\x83l\x83\x93\x83X"}, /* 70: プロミネンス */
    {"El Dorado", "", "", "", "", "\x83G\x83\x8B \x83h\x83\x89\x81[\x83h"}, /* 71: エル ドラード */
    {"Paper Craft", "", "", "", "", "\x83y\x81[\x83p\x81[\x81@\x83N\x83\x89\x83t\x83g"}, /* 72: ペーパー　クラフト */
    {"Dragoon", "", "", "", "", "\x83h\x83\x89\x83O\x81[\x83\x93"}, /* 73: ドラグーン */
    {"Junk Rider", "", "", "", "", "\x83W\x83\x83\x83\x93\x83N\x81@\x83\x89\x83" "C\x83_\x81["}, /* 74: ジャンク　ライダー */
    {"Ground Wave", "", "", "", "", "\x83O\x83\x89\x83\x93\x83h\x81@\x83" "E\x83" "F\x83" "C\x83u"}, /* 75: グランド　ウェイブ */
    {"Fantasista", "", "", "", "", "\x83t\x83@\x83\x93\x83^\x83W\x83X\x83^"}, /* 76: ファンタジスタ */
};
/* clang-format on */

/* The name of the part combination (body, cockpit, booster) in language, written to buf (returned): the name of a
 * named combination; else a name from the parts' names kept in the ring buffer g_sel_slots: by the booster's
 * SEL_PART_NAME_FLAG_* the first or second half of each part's name, "<front> <back><suffix>" of the first two
 * words of the body's and the cockpit's halves, the suffix the third word of the booster's name. */
/* Called by cdisp_machine_info, cars_create, memcard_draw_machine_name, memcard_draw_machine_name_slanted,
 * sel_disp_parts_icon, sel_disp_parts_name, sel_disp_machine_icon_ex, sel_disp_machine_name,
 * sel_time_disp_machine, sel_ranking_disp_row_machine and pilotpoint_garage_draw_stats. */
/* @orig main_rel 0x0014FEAC */
char* sel_get_parts_machine_name(s16 body, s16 cockpit, s16 booster, char* buf, s16 language) {
    char booster_words[2][0x20];
    char cockpit_words[2][0x20];
    char body_words[2][0x20];
    char booster_half[0x40];
    char cockpit_half[0x40];
    char body_half[0x40];
    const char* front;
    const char* back;
    const char* suffix;
    const s32* found;
    SelSlot* slot;
    u32 key;
    s32 search_key;
    u32 flags;
    s32 next;
    s16 index;
    s16 i;

    /* A named combination: the key, as a signed 16-bit value, is looked up in g_sel_sorted_table. */
    key = SEL_PART_COMBO_KEY(body, cockpit, booster);
    search_key = (s16)key;
    found = bsearch(&search_key, g_sel_sorted_table, SEL_SORTED_TABLE_NUM, sizeof(s32), sel_compare_s32);
    index = (found == NULL) ? -1 : (s16)(found - g_sel_sorted_table);
    if (index != -1) {
        strcpy(buf, s_sel_combo_names[index][language]);
        return buf;
    }

    /* A name made before for the same key and language is copied from the ring buffer. */
    for (i = 0; i < SEL_SLOT_NUM; i++) {
        if (g_sel_slots[i].key == key && language == g_sel_slots[i].language) {
            strcpy(buf, g_sel_slots[i].name);
            return buf;
        }
    }

    /* The booster's flags pick the first or the second half of each part's name. */
    suffix = NULL;
    flags = sel_get_part_flags(booster);
    if (flags & SEL_PART_NAME_FLAG_BODY_SECOND) {
        sel_get_part_name_second(body, body_half, language);
    } else {
        sel_get_part_name_first(body, body_half, language);
    }
    if (flags & SEL_PART_NAME_FLAG_BOOSTER_SECOND) {
        sel_get_part_name_second(booster, booster_half, language);
    } else {
        sel_get_part_name_first(booster, booster_half, language);
    }
    if (flags & SEL_PART_NAME_FLAG_COCKPIT_SECOND) {
        sel_get_part_name_second(cockpit, cockpit_half, language);
    } else {
        sel_get_part_name_first(cockpit, cockpit_half, language);
    }
    for (i = 0; i < 2; i++) {
        sel_get_word(body_half, " ", i, body_words[i]);
        sel_get_word(cockpit_half, " ", i, cockpit_words[i]);
        sel_get_word(booster_half, " ", i, booster_words[i]);
    }
    /* front = the body's first word, back = the cockpit's second word; SEL_PART_NAME_FLAG_COCKPIT_FIRST takes
     * the cockpit's first word and the body's second word instead. */
    front = body_words[0];
    back = cockpit_words[1];
    if (flags & SEL_PART_NAME_FLAG_COCKPIT_FIRST) {
        front = cockpit_words[0];
        back = body_words[1];
    }
    if (flags & SEL_PART_NAME_FLAG_SUFFIX) {
        suffix = sel_get_part_name_third(booster, booster_half, language);
    }
    /* port: without a suffix the console passes NULL, which MSL's printf prints as "" */
    sprintf(buf, "%s %s%s", front, back, suffix != NULL ? suffix : "");

    /* The new name goes into the ring buffer's next slot; the index goes back to 0 after SEL_SLOT_NUM - 1. */
    slot = &g_sel_slots[s_sel_name_cache_next];
    strcpy(slot->name, buf);
    g_sel_slots[s_sel_name_cache_next].key = key;
    g_sel_slots[s_sel_name_cache_next].language = language;
    next = s_sel_name_cache_next + 1;
    if (next > SEL_SLOT_NUM - 1) {
        s_sel_name_cache_next = 0;
    } else if (next < 0) {
        s_sel_name_cache_next = SEL_SLOT_NUM - 1;
    } else {
        s_sel_name_cache_next = (s16)next;
    }
    return buf;
}

/* Loads the emblem models of the parts (sets[i]: parts[i]) of the model slots of mask (bit n: models[n], those not
 * loaded yet) from vehicle_parts/: "parts_<name>_emb.gma" (slot 0), "parts_<name>_0<n + 1>emb.gma" (slot n), bound
 * to the common machine textures. Returns sets. */
/* @orig main_rel 0x001502BC */
CarEmblemSet* sel_parts_emblems_load(CarEmblemSet* sets, const s16* parts, s16 mask) {
    char gma_name[0x40];
    CarEmblemModel* model;
    char* name;
    s16 i;
    s16 j;
    s16 k;

    archive_change_dir("vehicle_parts/");
    for (i = 0; i < SEL_PART_NUM; i++) {
        name = s_sel_part_file_names[parts[i]];
        for (j = 0; (size_t)j < strlen(name); j++) {
            name[j] = (char)tolower((u8)name[j]);
        }
        for (k = 0; k < CAR_EMBLEM_MODEL_NUM; k++) {
            model = &sets[i].models[k];
            if ((mask & (1 << k)) && model->gma == NULL) {
                if (k != 0) {
                    sprintf(gma_name, "parts_%s_0%demb.gma", name, k + 1);
                } else {
                    sprintf(gma_name, "parts_%s_emb.gma", name);
                }
                model->tpl = NULL;
                model->gma = archive_load_model(gma_name, model->tpl);
                car_gma_bind_common_tex(model->gma);
            }
        }
    }
    archive_change_dir("..");
    return sets;
}

/* Frees the emblem models and textures of the SEL_PART_NUM sets of sel_parts_emblems_load. */
/* @orig main_rel 0x00150464 */
void sel_parts_emblems_free(CarEmblemSet* sets) {
    CarEmblemModel* model;
    s16 i;
    s16 k;

    for (i = 0; i < SEL_PART_NUM; i++) {
        for (k = 0; k < CAR_EMBLEM_MODEL_NUM; k++) {
            model = &sets[i].models[k];
            if (model->gma != NULL) {
                avload_free_gma(model->gma);
                model->gma = NULL;
            }
            if (model->tpl != NULL) {
                avload_free_tpl(model->tpl);
                model->tpl = NULL;
            }
        }
    }
}
