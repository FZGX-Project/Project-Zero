/* _prolog.c - option.c, the options module (fze.option.rel, source file "option.c", the file name of its
 * allocations): the module glue, the option menus and the controller settings (calibration, rumble, button
 * assignment), the screen mode, the memory card screens (game data load / save, the manager of all save data)
 * and the save of changed settings. Entry point: option_prolog (module table), which installs the driver hooks
 * option_frame, option_run_tasks and option_scene_start; the submodes are in s_scenes (an init, update and exit
 * function per SMD_OPTION_* scene). The list of the scenes and the structures (OptionWork, OptionPcustWork) are
 * in option/_prolog.h; the user name entry is option/name_entry.c. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "option/_prolog.h"
#include "cri/cri_adxt.h"
#include "dolphin/si.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/screen2d.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/bitmap.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/memcard.h"
#include "main/ranking.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "option/name_entry.h"
#include "main/game_c.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sound effects of the menus (sound_se_play). */
#define OPTION_SE_CURSOR 0xA9010000u /* cursor moved, a setting switched */
#define OPTION_SE_DECIDE 0xA9010100u
#define OPTION_SE_CANCEL 0xA9010200u
#define OPTION_SE_ADJUST 0xA9010300u /* a calibration value or an input changed */
/* The sounds of the memory card questions (the same as the title module's). */
#define OPTION_SE_CARD_CURSOR 0xA9011300u /* the YES / NO cursor moved (and B) */
#define OPTION_SE_CARD_YES 0xA9011100u    /* A on YES */

/* The game file (MEMCARD_FILE_GAME) as a bit of memcard_find_game_files. */
#define OPTION_GAME_FILE_BIT (1u << MEMCARD_FILE_GAME)
/* The frames the memory card messages are shown. */
#define OPTION_CARD_MSG_SHORT 60
#define OPTION_CARD_MSG_LONG 120

/* g_pad_type bits of a controller that does not answer (SIProbe errors). */
#define OPTION_PAD_ERROR (SI_ERROR_NO_RESPONSE | 0x40u)

/* Priority levels of the module's events. */
#define OPTION_EVENT_LEVEL_DISP 5     /* the scene displays */
#define OPTION_EVENT_LEVEL_RUMBLE 10  /* "RumbleMain" */
#define OPTION_EVENT_LEVEL_BG 0x11    /* the background and the common display */
#define OPTION_EVENT_LEVEL_CALIB 0x14 /* option_calib_disp */

/* Frames of the fades between the scenes. */
#define OPTION_FADE_FRAMES 15

/* Events of each of the module's two event lists. */
#define OPTION_EVENT_NUM 0x40

/* Bitmap ids of the module's sprites (category 0x90, "BMP_OPT"). */
#define OPTION_BMP_LOGO 0x9004   /* the "OPTION" plate of every screen */
#define OPTION_BMP_WHEEL 0x9002  /* steering wheel */
#define OPTION_BMP_PEDALS 0x9003 /* pedal unit */
#define OPTION_BMP_PAD 0x9000    /* GameCube controller */
#define OPTION_CURSOR_BMP 0x12   /* the cursor bar of the menus */

/* FontSprite.flags of the module's sprites (anchor: font.h SPRITE_ALIGN). */
#define OPTION_CURSOR_FLAGS SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_CENTER) /* centred */
#define OPTION_SPRITE_LEFT SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_CENTER)   /* left edge at x */
#define OPTION_SPRITE_RIGHT SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_CENTER)    /* right edge at x */

/* g_submode_timer while the module is left (B in the top menu; option_frame). */
#define OPTION_LEAVE_FADE 1 /* start the fade-out */
#define OPTION_LEAVE_WAIT 2 /* back to the mode menu once the fade has ended */

/* The source file name (option.c .data 0x1218). */
static const char s_file_name[] = "option.c";

/* ---------------------------------------------------------------------------------------------- */
/* Texts (one string per language, g_language)                                                   */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x20 */
static const char* const s_txt_controller[OPTION_LANG_NUM] = {
    "Controller",
    "",
    "",
    "",
    "",
    /* コントローラ */
    "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89",
};

/* .data 0x60 */
static const char* const s_txt_controller_socket[OPTION_LANG_NUM] = {
    "Controller Socket",
    "",
    "",
    "",
    "",
    /* コントローラポート */
    "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x83|\x81[\x83g",
};

/* .data 0x80 */
/* [0] ON, [1] OFF (the AX controls switch). The original's OFF row has only five texts ("OFF" is the
 * fifth, the Japanese entry is NULL); kept as it is. */
static const char* const s_txt_on_off[2][OPTION_LANG_NUM] = {
    {"ON", "", "", "", "", "ON"},     /* 0 */
    {"OFF", "", "", "", "OFF", NULL}, /* 1 */
};

/* .data 0xE8 */
static const char* const s_txt_menu_help[OPTION_LANG_NUM] = {
    "Use \x83\xAD or \x83\xB5 to choose.",
    "",
    "",
    "",
    "",
    /* ΟかΨで項目を選んでください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xC5\x8D\x80\x96\xDA\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x158 */
static const char* const s_txt_pcust_change[OPTION_LANG_NUM] = {
    "Move \x83\xAD or \x83\xB5 Left or Right to change controls.",
    "",
    "",
    "",
    "",
    /* ΟかΨの左右で操作を変更してください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xCC\x8D\xB6\x89"
     "E\x82\xC5\x91\x80\x8D\xEC\x82\xF0\x95\xCF\x8DX\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x1A4 */
static const char* const s_txt_wait[OPTION_LANG_NUM] = {
    "Please wait a moment...",
    "",
    "",
    "",
    "",
    /* しばらくお待ちください。 */
    ("\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x23C */
static const char* const s_txt_calib_select[OPTION_LANG_NUM] = {
    "Press the A Button on the Controller to be adjusted. Press the B Button to finish.",
    "",
    "",
    "",
    "",
    /* 変更するコントローラでΑを押してください。 */
    ("\x95\xCF\x8DX\x82\xB7\x82\xE9\x83R\x83\x93\x83g\x83\x8D\x81["
     "\x83\x89\x82\xC5\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x2B4 */
static const char* const s_txt_rotate_stick[OPTION_LANG_NUM] = {
    "Rotate the Control Stick one full revolution.",
    "",
    "",
    "",
    "",
    /* コントロールスティックを一杯に回してください。 */
    ("\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x82\xF0\x88\xEA\x94t\x82\xC9\x89\xF1\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x314 */
static const char* const s_txt_adjust_wheel[OPTION_LANG_NUM] = {
    "Please adjust the steering wheel.",
    "",
    "",
    "",
    "",
    /* ハンドルの調整を行なってください。 */
    ("\x83n\x83\x93\x83h\x83\x8B\x82\xCC\x92\xB2\x90\xAE\x82\xF0\x8Ds\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3"
     "\x82\xA2\x81"
     "B"),
};

/* .data 0x364 */
static const char* const s_txt_return_default[OPTION_LANG_NUM] = {
    "Return to the default settings?",
    "",
    "",
    "",
    "",
    /* 初期設定に戻しますか？ */
    "\x8F\x89\x8A\xFA\x90\xDD\x92\xE8\x82\xC9\x96\xDF\x82\xB5\x82\xDC\x82\xB7\x82\xA9\x81H",
};

/* .data 0x3E8 */
static const char* const s_txt_rumble_select[OPTION_LANG_NUM] = {
    "Select the Controller to be changed using either \x83\xAD or \x83\xB5.",
    "",
    "",
    "",
    "",
    /* ΟかΨで変更するコントローラを選んでください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xC5\x95\xCF\x8DX\x82\xB7\x82\xE9\x83R\x83\x93\x83g\x83\x8D\x81["
     "\x83\x89\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x468 */
static const char* const s_txt_rumble_change[OPTION_LANG_NUM] = {
    "Move \x83\xAD or \x83\xB5 Left or Right to change Rumble settings.",
    "",
    "",
    "",
    "",
    /* ΟかΨの左右で振動の設定を変更してください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xCC\x8D\xB6\x89"
     "E\x82\xC5\x90U\x93\xAE\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x95\xCF\x8DX\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
     "\xA2\x81"
     "B"),
};

/* .data 0x560 */
static const char* const s_txt_disconnected[OPTION_LANG_NUM] = {
    "The Controller has been disconnected.\n Reconnect the Controller in Socket %d or\n press the A Button on another.",
    "",
    "",
    "",
    "",
    /* コントローラが外されました。\nコントローラポート%dにさしなおすか、\n他のコントローラでΑボタンを押してください。
     */
    ("\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x82\xAA\x8AO\x82\xB3\x82\xEA\x82\xDC\x82\xB5\x82\xBD\x81"
     "B\n\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x83|\x81[\x83g%"
     "d\x82\xC9\x82\xB3\x82\xB5\x82\xC8\x82\xA8\x82\xB7\x82\xA9\x81"
     "A\n\x91\xBC\x82\xCC\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x82\xC5\x83\x9F\x83{\x83^"
     "\x83\x93\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x584 */
static const char* const s_txt_yes[OPTION_LANG_NUM] = {
    "YES",
    "",
    "",
    "",
    "",
    /* はい */
    "\x82\xCD\x82\xA2",
};

/* .data 0x5A8 */
static const char* const s_txt_no[OPTION_LANG_NUM] = {
    "NO",
    "",
    "",
    "",
    "",
    /* いいえ */
    "\x82\xA2\x82\xA2\x82\xA6",
};

/* .data 0x5F8 */
static const char* const s_txt_option_title[OPTION_LANG_NUM] = {
    "Change Option Settings",
    "",
    "",
    "",
    "",
    /* オプション設定を行ないます。 */
    ("\x83I\x83v\x83V\x83\x87\x83\x93\x90\xDD\x92\xE8\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0x6BC */
static const char* const s_txt_calib_intro[OPTION_LANG_NUM] = {
    "Adjust the Calibration.\nPress the A Button on the Controller\nyou want adjusted.",
    "",
    "",
    "",
    "",
    /* コントローラのキャリブレーションを行ないます。\n変更するコントローラでΑを押してください。 */
    ("\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x82\xCC\x83L\x83\x83\x83\x8A\x83u\x83\x8C\x81["
     "\x83V\x83\x87\x83\x93\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B\n\x95\xCF\x8DX\x82\xB7\x82\xE9\x83R\x83\x93\x83g\x83\x8D\x81["
     "\x83\x89\x82\xC5\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x778 */
static const char* const s_txt_pcust_intro[OPTION_LANG_NUM] = {
    "Customize the Controller.\nPress the A Button on the Controller to be adjusted.",
    "",
    "",
    "",
    "",
    /* コントローラのカスタマイズを行ないます。\n変更するコントローラでΑを押してください。 */
    ("\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x82\xCC\x83J\x83X\x83^\x83}\x83"
     "C\x83Y\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B\n\x95\xCF\x8DX\x82\xB7\x82\xE9\x83R\x83\x93\x83g\x83\x8D\x81["
     "\x83\x89\x82\xC5\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x82C */
static const char* const s_txt_rumble_intro[OPTION_LANG_NUM] = {
    "Controller Rumble Settings.\n Press the A Button to select the Controller.",
    "",
    "",
    "",
    "",
    /* コントローラの振動の設定を行ないます。\nコントローラを選んでΑを押してください。 */
    ("\x83R\x83\x93\x83g\x83\x8D\x81["
     "\x83\x89\x82\xCC\x90U\x93\xAE\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B\n\x83R\x83\x93\x83g\x83\x8D\x81["
     "\x83\x89\x82\xF0\x91I\x82\xF1\x82\xC5\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0x844 */
static const char* const s_txt_rumble_change2[OPTION_LANG_NUM] = {
    "Move \x83\xAD or \x83\xB5 Left or Right to change Rumble settings.",
    "",
    "",
    "",
    "",
    /* ΟかΨの左右で振動の設定を変更してください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xCC\x8D\xB6\x89"
     "E\x82\xC5\x90U\x93\xAE\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x95\xCF\x8DX\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82"
     "\xA2\x81"
     "B"),
};

/* .data 0x884 */
static const char* const s_txt_save_changes[OPTION_LANG_NUM] = {
    "Save changes?",
    "",
    "",
    "",
    "",
    /* 変更を保存しますか？ */
    "\x95\xCF\x8DX\x82\xF0\x95\xDB\x91\xB6\x82\xB5\x82\xDC\x82\xB7\x82\xA9\x81H",
};

/* .data 0x8C0 */
static const char* const s_txt_is_this_ok[OPTION_LANG_NUM] = {
    "Is this OK?",
    "",
    "",
    "",
    "",
    /* これでよろしいですか？ */
    "\x82\xB1\x82\xEA\x82\xC5\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H",
};

/* .data 0x8E0 */
static const char* const s_txt_rumble_on[OPTION_LANG_NUM] = {
    /* …ＯＮ */
    ("\x81"
     "c\x82n\x82m"),
    "",
    "",
    "",
    "",
    /* …ＯＮ */
    ("\x81"
     "c\x82n\x82m"),
};

/* .data 0x900 */
static const char* const s_txt_rumble_off[OPTION_LANG_NUM] = {
    /* ＯＦＦ */
    ("\x82n\x82"
     "e\x82"
     "e"),
    "",
    "",
    "",
    "",
    /* ＯＦＦ */
    ("\x82n\x82"
     "e\x82"
     "e"),
};

/* .data 0x958 */
static const char* const s_txt_ctrl_title[OPTION_LANG_NUM] = {
    "Change Controller Settings",
    "",
    "",
    "",
    "",
    /* コントローラの設定を行ないます。 */
    ("\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0x9A8 */
static const char* const s_txt_card_title[OPTION_LANG_NUM] = {
    "Manage Memory Card",
    "",
    "",
    "",
    "",
    /* メモリーカードの管理を行ないます。 */
    ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81["
     "\x83h\x82\xCC\x8A\xC7\x97\x9D\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0x9F8 */
static const char* const s_txt_wide_title[OPTION_LANG_NUM] = {
    "Select Screen Settings ",
    "",
    "",
    "",
    "",
    /* 画面モードの設定を行ないます。 */
    ("\x89\xE6\x96\xCA\x83\x82\x81[\x83h\x82\xCC\x90\xDD\x92\xE8\x82\xF0\x8Ds\x82\xC8\x82\xA2\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0xA58 */
static const char* const s_txt_wide_help[OPTION_LANG_NUM] = {
    "Use \x83\xAD or \x83\xB5 to choose a mode ",
    "",
    "",
    "",
    "",
    /* ΟかΨの左右でモードを選んでください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xCC\x8D\xB6\x89"
     "E\x82\xC5\x83\x82\x81[\x83h\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0xA88 */
static const char* const s_txt_wide_normal[OPTION_LANG_NUM] = {
    "Normal",
    "",
    "",
    "",
    "",
    /* ノーマルテレビ */
    ("\x83m\x81[\x83}\x83\x8B\x83"
     "e\x83\x8C\x83r"),
};

/* .data 0xABC */
static const char* const s_txt_wide_wide[OPTION_LANG_NUM] = {
    "Wide Screen",
    "",
    "",
    "",
    "",
    /* ワイドテレビ */
    ("\x83\x8F\x83"
     "C\x83h\x83"
     "e\x83\x8C\x83r"),
};

/* .data 0xC00 */
static const char* const s_txt_stick_help[OPTION_LANG_NUM] = {
    "Move the Control Stick around in a circle until the figures on the\n left side do not change. Adjust play using "
    "the \x83\xB5 Control Pad.\n Press the X Button to return to the default settings.",
    "",
    "",
    "",
    "",
    /* 左側の図形が変化しなくなるまでΟを一杯に回してください。\nΨで遊びを調整してください。\nΧで初期設定に戻せます。 */
    ("\x8D\xB6\x91\xA4\x82\xCC\x90}\x8C`"
     "\x82\xAA\x95\xCF\x89\xBB\x82\xB5\x82\xC8\x82\xAD\x82\xC8\x82\xE9\x82\xDC\x82\xC5\x83\xAD\x82\xF0\x88\xEA\x94t\x82"
     "\xC9\x89\xF1\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B\n\x83\xB5\x82\xC5\x97V\x82\xD1\x82\xF0\x92\xB2\x90\xAE\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B\n\x83\xB4\x82\xC5\x8F\x89\x8A\xFA\x90\xDD\x92\xE8\x82\xC9\x96\xDF\x82\xB9\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0xD38 */
static const char* const s_txt_wheel_help[OPTION_LANG_NUM] = {
    "Turn the steering wheel Left and Right and press\nthe A Button at the point you want to set as the\n limit. Use "
    "the L and R Buttons to adjust game play. ",
    "",
    "",
    "",
    "",
    /* ハンドルを左右に回し、限界としたい位置でΑを押してください。\nＬ＆Ｒトリガーボタンで遊びを調整してください。\nΧで初期設定に戻せます。
     */
    ("\x83n\x83\x93\x83h\x83\x8B\x82\xF0\x8D\xB6\x89"
     "E\x82\xC9\x89\xF1\x82\xB5\x81"
     "A\x8C\xC0\x8A"
     "E\x82\xC6\x82\xB5\x82\xBD\x82\xA2\x88\xCA\x92u\x82\xC5\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE"
     "\x82\xB3\x82\xA2\x81"
     "B\n\x82k\x81\x95\x82q\x83g\x83\x8A\x83K\x81[\x83{\x83^"
     "\x83\x93\x82\xC5\x97V\x82\xD1\x82\xF0\x92\xB2\x90\xAE\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B\n\x83\xB4\x82\xC5\x8F\x89\x8A\xFA\x90\xDD\x92\xE8\x82\xC9\x96\xDF\x82\xB9\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0xD6C */
static const char* const s_txt_before_correction[OPTION_LANG_NUM] = {
    "Before correction",
    "",
    "",
    "",
    "",
    /* 補正前 */
    "\x95\xE2\x90\xB3\x91O",
};

/* .data 0xDA0 */
static const char* const s_txt_after_correction[OPTION_LANG_NUM] = {
    "After correction",
    "",
    "",
    "",
    "",
    /* 補正後 */
    "\x95\xE2\x90\xB3\x8C\xE3",
};

/* .data 0xE30 */
static const char* const s_txt_gdata_title[OPTION_LANG_NUM] = {
    "Game Data Controls\nInsert a Memory Card into Slot A.",
    "",
    "",
    "",
    "",
    /* ゲームデータの操作 / メモリーカードをスロットＡに入れてください。 */
    ("\x83Q\x81[\x83\x80\x83"
     "f\x81[\x83^\x82\xCC\x91\x80\x8D\xEC\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x83X\x83\x8D\x83"
     "b\x83g\x82`\x82\xC9\x93\xFC\x82\xEA\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* .data 0xE70 */
static const char* const s_txt_gdata_load[OPTION_LANG_NUM] = {
    "Load Game Data",
    "",
    "",
    "",
    "",
    /* ゲームデータのロード */
    ("\x83Q\x81[\x83\x80\x83"
     "f\x81[\x83^\x82\xCC\x83\x8D\x81[\x83h"),
};

/* .data 0xEB0 */
static const char* const s_txt_gdata_save[OPTION_LANG_NUM] = {
    "Save Game Data",
    "",
    "",
    "",
    "",
    /* ゲームデータのセーブ */
    ("\x83Q\x81[\x83\x80\x83"
     "f\x81[\x83^\x82\xCC\x83Z\x81[\x83u"),
};

/* .data 0xF4C */
static const char* const s_txt_gdata_new[OPTION_LANG_NUM] = {
    "There is no Game Data on this Memory Card.\n Saving new data.",
    "",
    "",
    "",
    "",
    /* メモリーカードに / ゲームデータが見つかりません。 / 新規セーブします。 */
    ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\n\x83Q\x81[\x83\x80\x83"
     "f\x81[\x83^\x82\xAA\x8C\xA9\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81"
     "B\n\x90V\x8BK\x83Z\x81[\x83u\x82\xB5\x82\xDC\x82\xB7\x81"
     "B"),
};

/* .data 0x1064 */
static const char* const s_txt_gdata_lose[OPTION_LANG_NUM] = {
    "There is no Game Data on the Memory Card.\nIf you save, the Game Data currently loaded\nwill all be lost. Is "
    "that OK?",
    "",
    "",
    "",
    "",
    /* メモリーカードにゲームデータが見つかりません。 / 新規セーブすると現在ロードされているゲームデータが /
     * 全て消えてしまいますが、よろしいですか? */
    ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83Q\x81[\x83\x80\x83"
     "f\x81[\x83^\x82\xAA\x8C\xA9\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81"
     "B\n\x90V\x8BK\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xC6\x8C\xBB\x8D\xDD\x83\x8D\x81[\x83h\x82\xB3\x82\xEA\x82\xC4"
     "\x82\xA2\x82\xE9\x83Q\x81[\x83\x80\x83"
     "f\x81[\x83^\x82\xAA\n\x91S\x82\xC4\x8F\xC1\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x82\xAA\x81"
     "A\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0x10D0 */
static const char* const s_txt_gdata_no_card[OPTION_LANG_NUM] = {
    "There is no Memory Card in Slot A.",
    "",
    "",
    "",
    "",
    /* スロットＡに / メモリーカードが見つかりません。 */
    ("\x83X\x83\x8D\x83"
     "b\x83g\x82`\x82\xC9\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8C\xA9\x82\xC2\x82\xA9\x82\xE8\x82\xDC"
     "\x82\xB9\x82\xF1\x81"
     "B"),
};

/* .data 0x1154 */
static const char* const s_txt_register_name[OPTION_LANG_NUM] = {
    "Register this name on the Memory Card in Slot A.",
    "",
    "",
    "",
    "",
    /* この名前でメモリーカードに / 登録してもよろしいですか? */
    ("\x82\xB1\x82\xCC\x96\xBC\x91O\x82\xC5\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\n\x93o\x98^\x82\xB5"
     "\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0x11F4 */
static const char* const s_txt_save_no_card[OPTION_LANG_NUM] = {
    "There is no Memory Card in Slot A.\n The game cannot be saved.",
    "",
    "",
    "",
    "",
    /* スロットＡにメモリーカードが見つかりません。 / セーブできませんでした。 */
    ("\x83X\x83\x8D\x83"
     "b\x83g\x82`\x82\xC9\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8C\xA9\x82\xC2\x82\xA9\x82\xE8\x82\xDC"
     "\x82\xB9\x82\xF1\x81"
     "B\n\x83Z\x81[\x83u\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81"
     "B"),
};

/* .data 0x15E8 */
/* The kinds of controller (pad_get_kind) in the customize screen's title. The row of PAD_KIND_FIXED lost
 * its commas in the original (one string of five "Arcade" texts, the other languages NULL); kept as it
 * is (the kind never occurs). */
static const char* const s_txt_kind_names[5][OPTION_LANG_NUM] = {
    {"Not Connected", "\x96\xA2\x90\xDA\x91\xB1", "\x96\xA2\x90\xDA\x91\xB1", "\x96\xA2\x90\xDA\x91\xB1",
     "\x96\xA2\x90\xDA\x91\xB1", "\x96\xA2\x90\xDA\x91\xB1"}, /* 0: 未接続 */
    {"Controller", "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89", "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89", "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89"}, /* 1: コントローラ */
    {"Speed Force", "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X", "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X", "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X"}, /* 2: スピードフォース */
    {"Speed Force and Pedal Unit",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X\x81\x95\x83y\x83_\x83\x8B\x83\x86\x83j\x83"
     "b\x83g",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X\x81\x95\x83y\x83_\x83\x8B\x83\x86\x83j\x83"
     "b\x83g",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X\x81\x95\x83y\x83_\x83\x8B\x83\x86\x83j\x83"
     "b\x83g",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X\x81\x95\x83y\x83_\x83\x8B\x83\x86\x83j\x83"
     "b\x83g",
     "\x83X\x83s\x81[\x83h\x83t\x83H\x81[\x83X\x81\x95\x83y\x83_\x83\x8B\x83\x86\x83j\x83"
     "b\x83g"}, /* 3: スピードフォース＆ペダルユニット */
    {"Arcade",
     "\x83"
     "A\x81[\x83P\x81[\x83h\x83"
     "A\x81[\x83P\x81[\x83h\x83"
     "A\x81[\x83P\x81[\x83h\x83"
     "A\x81[\x83P\x81[\x83h\x83"
     "A\x81[\x83P\x81[\x83h",
     NULL, NULL, NULL, NULL}, /* 4: アーケードアーケードアーケードアーケードアーケード */
};

/* .data 0x182C */
static const char* const s_txt_pcust_controls[9][OPTION_LANG_NUM] = {
    {"Steer", "", "", "", "",
     "\x83X\x83"
     "e\x83"
     "A\x83\x8A\x83\x93\x83O\x8D\xB6\x89"
     "E\x81"
     "c"}, /* 0: ステアリング左右… */
    {"Slide Left Right", "", "", "", "",
     "\x83X\x83\x89\x83"
     "C\x83h\x8D\xB6\x89"
     "E\x81"
     "c\x81"
     "c\x81"
     "c"}, /* 1: スライド左右……… */
    {"Adjust Center of Gravity", "", "", "", "",
     "\x83W\x83\x83\x83\x93\x83v\x8F"
     "d\x90S\x88\xDA\x93\xAE\x81"
     "c"}, /* 2: ジャンプ重心移動… */
    {"Adjust View", "", "", "", "",
     "\x8E\x8B\x93_\x95\xCF\x8DX\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* 3: 視点変更…………… */
    {"Accelerate", "", "", "", "",
     "\x83"
     "A\x83N\x83Z\x83\x8B\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* 4: アクセル…………… */
    {"Air Brake", "", "", "", "",
     "\x83G\x83"
     "A\x83u\x83\x8C\x81[\x83L\x81"
     "c\x81"
     "c\x81"
     "c"}, /* 5: エアブレーキ……… */
    {"Side Attack", "", "", "", "",
     "\x83T\x83"
     "C\x83h\x83"
     "A\x83^\x83"
     "b\x83N\x81"
     "c\x81"
     "c"}, /* 6: サイドアタック…… */
    {"Spin Attack", "", "", "", "",
     "\x83X\x83s\x83\x93\x83"
     "A\x83^\x83"
     "b\x83N\x81"
     "c\x81"
     "c"}, /* 7: スピンアタック…… */
    {"Boost", "", "", "", "",
     "\x83u\x81[\x83X\x83^\x81[\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* 8: ブースター………… */
};

/* .data 0x1AF8 */
static const char* const s_txt_axis_names_pad[16][OPTION_LANG_NUM] = {
    {"\x83\xB5 Control Pad Left and Right", "\x83\xB5 \x83\xD0", "\x83\xB5 \x83\xD0", "\x83\xB5 \x83\xD0",
     "\x83\xB5 \x83\xD0",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8D\xB6\x89"
     "E"}, /* 0: Ψ Control Pad Left and Right */
    {"\x83\xB5 Control Pad Up and Down", "\x83\xB5 \x83\xCF", "\x83\xB5 \x83\xCF", "\x83\xB5 \x83\xCF",
     "\x83\xB5 \x83\xCF", "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8F\xE3\x89\xBA"}, /* 1: Ψ Control Pad Up and Down */
    {"A and B Button", "\x83\x9F \x83\xA0", "\x83\x9F \x83\xA0", "\x83\x9F \x83\xA0", "\x83\x9F \x83\xA0",
     "\x82`\x81\x95\x82"
     "a\x83{\x83^\x83\x93"}, /* 2: Α Β */
    {"X and Y Button", "\x83\xB4 \x83\xB2", "\x83\xB4 \x83\xB2", "\x83\xB4 \x83\xB2", "\x83\xB4 \x83\xB2",
     "\x82w\x81\x95\x82x\x83{\x83^\x83\x93"}, /* 3: Χ Υ */
    {"\x83\xAD Control Stick Left and Right", "\x83\xAD \x83\xD0", "\x83\xAD \x83\xD0", "\x83\xAD \x83\xD0",
     "\x83\xAD \x83\xD0",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8D\xB6\x89"
     "E"}, /* 4: Ο Control Stick Left and Right */
    {"\x83\xAD Control Stick Up and Down", "\x83\xAD \x83\xCF", "\x83\xAD \x83\xCF", "\x83\xAD \x83\xCF",
     "\x83\xAD \x83\xCF",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8F\xE3\x89\xBA"}, /* 5: Ο Control Stick Up and Down */
    {"\x83\xA6 C Stick Left and Right", "\x83\xA6 \x83\xD0", "\x83\xA6 \x83\xD0", "\x83\xA6 \x83\xD0",
     "\x83\xA6 \x83\xD0",
     "\x82"
     "b\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8D\xB6\x89"
     "E"}, /* 6: Θ C Stick Left and Right */
    {"\x83\xA6 C Stick Up and Down", "\x83\xA6 \x83\xCF", "\x83\xA6 \x83\xCF", "\x83\xA6 \x83\xCF", "\x83\xA6 \x83\xCF",
     "\x82"
     "b\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8F\xE3\x89\xBA"}, /* 7: Θ C Stick Up and Down */
    {"L and R Button", "", "", "", "",
     "\x82k\x81\x95\x82q\x83g\x83\x8A\x83K\x81[\x83{\x83^\x83\x93"},                   /* 8: Ｌ＆Ｒトリガーボタン */
    {"", "", "", "", "", ""},                                                          /* 9 */
    {"", "", "", "", "", ""},                                                          /* 10 */
    {"", "", "", "", "", ""},                                                          /* 11 */
    {"", "", "", "", "", ""},                                                          /* 12 */
    {"", "", "", "", "", ""},                                                          /* 13 */
    {"", "", "", "", "", ""},                                                          /* 14 */
    {"No Quotas", "", "", "", "", "\x8A\x84\x82\xE8\x93\x96\x82\xC4\x82\xC8\x82\xB5"}, /* 15: 割り当てなし */
};

/* .data 0x1CE0 */
static const char* const s_txt_axis_names_wheel[16][OPTION_LANG_NUM] = {
    {"\x83\xB5 Control Pad Left and Right", "\x83\xB5 \x83\xD0", "\x83\xB5 \x83\xD0", "\x83\xB5 \x83\xD0",
     "\x83\xB5 \x83\xD0",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8D\xB6\x89"
     "E"}, /* 0: Ψ Control Pad Left and Right */
    {"\x83\xB5 Control Pad Up and Down", "\x83\xB5 \x83\xCF", "\x83\xB5 \x83\xCF", "\x83\xB5 \x83\xCF",
     "\x83\xB5 \x83\xCF", "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8F\xE3\x89\xBA"}, /* 1: Ψ Control Pad Up and Down */
    {"A and B Button", "\x83\x9F \x83\xA0", "\x83\x9F \x83\xA0", "\x83\x9F \x83\xA0", "\x83\x9F \x83\xA0",
     "\x82`\x81\x95\x82"
     "a\x83{\x83^\x83\x93"}, /* 2: Α Β */
    {"X and Y Button", "\x83\xB4 \x83\xB2", "\x83\xB4 \x83\xB2", "\x83\xB4 \x83\xB2", "\x83\xB4 \x83\xB2",
     "\x82w\x81\x95\x82x\x83{\x83^\x83\x93"}, /* 3: Χ Υ */
    {"Steering Wheel Left and Right", "", "", "", "",
     "\x83n\x83\x93\x83h\x83\x8B\x8D\xB6\x89"
     "E"},                    /* 4: ハンドル左右 */
    {"", "", "", "", "", ""}, /* 5 */
    {"", "", "", "", "", ""}, /* 6 */
    {"", "", "", "", "", ""}, /* 7 */
    {"L and R Button", "", "", "", "",
     "\x82k\x81\x95\x82q\x83g\x83\x8A\x83K\x81[\x83{\x83^\x83\x93"}, /* 8: Ｌ＆Ｒトリガーボタン */
    {"Accelerator and Break Pedal", "", "", "", "",
     "\x83"
     "A\x83N\x83Z\x83\x8B\x81\x95\x83u\x83\x8C\x81[\x83L\x83y\x83_\x83\x8B"},          /* 9: アクセル＆ブレーキペダル */
    {"", "", "", "", "", ""},                                                          /* 10 */
    {"", "", "", "", "", ""},                                                          /* 11 */
    {"", "", "", "", "", ""},                                                          /* 12 */
    {"", "", "", "", "", ""},                                                          /* 13 */
    {"", "", "", "", "", ""},                                                          /* 14 */
    {"No Quotas", "", "", "", "", "\x8A\x84\x82\xE8\x93\x96\x82\xC4\x82\xC8\x82\xB5"}, /* 15: 割り当てなし */
};

/* .data 0x2180 */
static const char* const s_txt_button_names_pad[32][OPTION_LANG_NUM] = {
    {"\x83\xB5 Control Pad Left", "\x83\xB5 Left", "\x83\xB5 Left", "\x83\xB5 Left", "\x83\xB5 Left",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8D\xB6"}, /* 0: Ψ Control Pad Left */
    {"\x83\xB5 Control Pad Right", "\x83\xB5 Right", "\x83\xB5 Right", "\x83\xB5 Right", "\x83\xB5 Right",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x89"
     "E"}, /* 1: Ψ Control Pad Right */
    {"\x83\xB5 Control Pad Down", "\x83\xB5 Down", "\x83\xB5 Down", "\x83\xB5 Down", "\x83\xB5 Down",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x89\xBA"}, /* 2: Ψ Control Pad Down */
    {"\x83\xB5 Control Pad Up", "\x83\xB5 Up", "\x83\xB5 Up", "\x83\xB5 Up", "\x83\xB5 Up",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8F\xE3"}, /* 3: Ψ Control Pad Up */
    {"Z Button", "\x83\xA4 ", "\x83\xA4 ", "\x83\xA4 ", "\x83\xA4 ", "\x82y\x83{\x83^\x83\x93"}, /* 4: Ζ */
    {"", "", "", "", "", ""},                                                                    /* 5 */
    {"", "", "", "", "", ""},                                                                    /* 6 */
    {"", "", "", "", "", ""},                                                                    /* 7 */
    {"A Button", "\x83\x9F", "\x83\x9F", "\x83\x9F", "\x83\x9F", "\x82`\x83{\x83^\x83\x93"},     /* 8: Α */
    {"B Button", "\x83\xA0 ", "\x83\xA0 ", "\x83\xA0 ", "\x83\xA0 ",
     "\x82"
     "a\x83{\x83^\x83\x93"},                                                                     /* 9: Β */
    {"X Button", "\x83\xB4 ", "\x83\xB4 ", "\x83\xB4 ", "\x83\xB4 ", "\x82w\x83{\x83^\x83\x93"}, /* 10: Χ */
    {"Y Button", "\x83\xB2 ", "\x83\xB2 ", "\x83\xB2 ", "\x83\xB2 ", "\x82x\x83{\x83^\x83\x93"}, /* 11: Υ */
    {"\x83\xAD Control Stick Left", "", "", "", "",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8D\xB6"}, /* 12: Ο Control Stick Left */
    {"\x83\xAD Control Stick Right", "\x83\xAD Right", "\x83\xAD Right", "\x83\xAD Right", "\x83\xAD Right",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x89"
     "E"}, /* 13: Ο Control Stick Right */
    {"\x83\xAD Control Stick Down", "\x83\xAD Down", "\x83\xAD Down", "\x83\xAD Down", "\x83\xAD Down",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x89\xBA"}, /* 14: Ο Control Stick Down */
    {"\x83\xAD Control Stick Up", "\x83\xAD Up", "\x83\xAD Up", "\x83\xAD Up", "\x83\xAD Up",
     "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8F\xE3"}, /* 15: Ο Control Stick Up */
    {"\x83\xA6 C Stick Left", "\x83\xAD Left", "\x83\xAD Left", "\x83\xAD Left", "\x83\xAD Left",
     "\x82"
     "b\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8D\xB6"}, /* 16: Θ C Stick Left */
    {"\x83\xA6 C Stick Right", "\x83\xA6 Right", "\x83\xA6 Right", "\x83\xA6 Right", "\x83\xA6 Right",
     "\x82"
     "b\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x89"
     "E"}, /* 17: Θ C Stick Right */
    {"\x83\xA6 C Stick Down", "\x83\xA6 Down", "\x83\xA6 Down", "\x83\xA6 Down", "\x83\xA6 Down",
     "\x82"
     "b\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x89\xBA"}, /* 18: Θ C Stick Down */
    {"\x83\xA6 C Stick Up", "\x83\xA6 Up", "\x83\xA6 Up", "\x83\xA6 Up", "\x83\xA6 Up",
     "\x82"
     "b\x83X\x83"
     "e\x83"
     "B\x83"
     "b\x83N\x8F\xE3"}, /* 19: Θ C Stick Up */
    {"L Button", "\x83\xA1 ", "\x83\xA1 ", "\x83\xA1 ", "\x83\xA1 ",
     "\x82k\x83g\x83\x8A\x83K\x81[\x83{\x83^\x83\x93"}, /* 20: Γ */
    {"R Button", " \x83\xAF ", " \x83\xAF ", " \x83\xAF ", " \x83\xAF ",
     "\x82q\x83g\x83\x8A\x83K\x81[\x83{\x83^\x83\x93"},                                /* 21: Ρ */
    {"", "", "", "", "", ""},                                                          /* 22 */
    {"", "", "", "", "", ""},                                                          /* 23 */
    {"", "", "", "", "", ""},                                                          /* 24 */
    {"", "", "", "", "", ""},                                                          /* 25 */
    {"", "", "", "", "", ""},                                                          /* 26 */
    {"", "", "", "", "", ""},                                                          /* 27 */
    {"", "", "", "", "", ""},                                                          /* 28 */
    {"", "", "", "", "", ""},                                                          /* 29 */
    {"", "", "", "", "", ""},                                                          /* 30 */
    {"No Quotas", "", "", "", "", "\x8A\x84\x82\xE8\x93\x96\x82\xC4\x82\xC8\x82\xB5"}, /* 31: 割り当てなし */
};

/* .data 0x2504 */
static const char* const s_txt_button_names_wheel[32][OPTION_LANG_NUM] = {
    {"\x83\xB5 Control Pad Left", "\x83\xB5 Left", "\x83\xB5 Left", "\x83\xB5 Left", "\x83\xB5 Left",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8D\xB6"}, /* 0: Ψ Control Pad Left */
    {"\x83\xB5 Control Pad Right", "\x83\xB5 Right", "\x83\xB5 Right", "\x83\xB5 Right", "\x83\xB5 Right",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x89"
     "E"}, /* 1: Ψ Control Pad Right */
    {"\x83\xB5 Control Pad Down", "\x83\xB5 Down", "\x83\xB5 Down", "\x83\xB5 Down", "\x83\xB5 Down",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x89\xBA"}, /* 2: Ψ Control Pad Down */
    {"\x83\xB5 Control Pad Up", "\x83\xB5 Up", "\x83\xB5 Up", "\x83\xB5 Up", "\x83\xB5 Up",
     "\x8F\x5C\x8E\x9A\x83{\x83^\x83\x93\x8F\xE3"}, /* 3: Ψ Control Pad Up */
    {"Z Button", "\x83\xA4 ", "\x83\xA4 ", "\x83\xA4 ", "\x83\xA4 ", "\x82y\x83{\x83^\x83\x93"}, /* 4: Ζ */
    {"", "", "", "", "", ""},                                                                    /* 5 */
    {"", "", "", "", "", ""},                                                                    /* 6 */
    {"", "", "", "", "", ""},                                                                    /* 7 */
    {"A Button", "\x83\x9F", "\x83\x9F", "\x83\x9F", "\x83\x9F", "\x82`\x83{\x83^\x83\x93"},     /* 8: Α */
    {"B Button", "\x83\xA0 ", "\x83\xA0 ", "\x83\xA0 ", "\x83\xA0 ",
     "\x82"
     "a\x83{\x83^\x83\x93"},                                                                     /* 9: Β */
    {"X Button", "\x83\xB4 ", "\x83\xB4 ", "\x83\xB4 ", "\x83\xB4 ", "\x82w\x83{\x83^\x83\x93"}, /* 10: Χ */
    {"Y Button", "\x83\xB2 ", "\x83\xB2 ", "\x83\xB2 ", "\x83\xB2 ", "\x82x\x83{\x83^\x83\x93"}, /* 11: Υ */
    {"Steering Wheel Left", "", "", "", "", "\x83n\x83\x93\x83h\x83\x8B\x8D\xB6"},               /* 12: ハンドル左 */
    {"Steering Wheel Right", "", "", "", "",
     "\x83n\x83\x93\x83h\x83\x8B\x89"
     "E"},                    /* 13: ハンドル右 */
    {"", "", "", "", "", ""}, /* 14 */
    {"", "", "", "", "", ""}, /* 15 */
    {"", "", "", "", "", ""}, /* 16 */
    {"", "", "", "", "", ""}, /* 17 */
    {"", "", "", "", "", ""}, /* 18 */
    {"", "", "", "", "", ""}, /* 19 */
    {"L Button", "\x83\xA1 ", "\x83\xA1 ", "\x83\xA1 ", "\x83\xA1 ",
     "\x82k\x83g\x83\x8A\x83K\x81[\x83{\x83^\x83\x93"}, /* 20: Γ */
    {"R Button", " \x83\xAF ", " \x83\xAF ", " \x83\xAF ", " \x83\xAF ",
     "\x82q\x83g\x83\x8A\x83K\x81[\x83{\x83^\x83\x93"}, /* 21: Ρ */
    {"Accelerator Pedal", "", "", "", "",
     "\x83"
     "A\x83N\x83Z\x83\x8B\x83y\x83_\x83\x8B"},                                         /* 22: アクセルペダル */
    {"Brake Pedal", "", "", "", "", "\x83u\x83\x8C\x81[\x83L\x83y\x83_\x83\x8B"},      /* 23: ブレーキペダル */
    {"", "", "", "", "", ""},                                                          /* 24 */
    {"", "", "", "", "", ""},                                                          /* 25 */
    {"", "", "", "", "", ""},                                                          /* 26 */
    {"", "", "", "", "", ""},                                                          /* 27 */
    {"", "", "", "", "", ""},                                                          /* 28 */
    {"", "", "", "", "", ""},                                                          /* 29 */
    {"", "", "", "", "", ""},                                                          /* 30 */
    {"No Quotas", "", "", "", "", "\x8A\x84\x82\xE8\x93\x96\x82\xC4\x82\xC8\x82\xB5"}, /* 31: 割り当てなし */
};

/* .data 0x281C */
static const char* const s_txt_ax_controls[OPTION_LANG_NUM] = {
    "AX Controls",
    "",
    "",
    "",
    "",
    /* ＡＸの操作 */
    "\x82`\x82w\x82\xCC\x91\x80\x8D\xEC",
};

/* .data 0x2858 */
static const char* const s_txt_default_settings[OPTION_LANG_NUM] = {
    "Default Settings",
    "",
    "",
    "",
    "",
    /* 初期設定に戻す */
    "\x8F\x89\x8A\xFA\x90\xDD\x92\xE8\x82\xC9\x96\xDF\x82\xB7",
};

/* .data 0x295C */
static const char* const s_txt_attack_help[OPTION_LANG_NUM] = {
    "Side Attack:Quickly press the L or R Button\n               twice.\nSpin Attack:Press the L and R Buttons\n       "
    "        simultaneously and turn the wheel. ",
    "",
    "",
    "",
    "",
    /* サイドアタック…トリガー２回引き\nスピンアタック…トリガーＬＲ両引き＆ハンドル */
    ("\x83T\x83"
     "C\x83h\x83"
     "A\x83^\x83"
     "b\x83N\x81"
     "c\x83g\x83\x8A\x83K\x81[\x82Q\x89\xF1\x88\xF8\x82\xAB\n\x83X\x83s\x83\x93\x83"
     "A\x83^\x83"
     "b\x83N\x81"
     "c\x83g\x83\x8A\x83K\x81[\x82k\x82q\x97\xBC\x88\xF8\x82\xAB\x81\x95\x83n\x83\x93\x83h\x83\x8B"),
};

/* ---------------------------------------------------------------------------------------------- */
/* Tables                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* s_scenes (.data 0x1260): the scenes, indexed by g_game_submode - SMD_OPTION_MENU. */
static const OptionScene s_scenes[SMD_OPTION_CARD_GDATA - SMD_OPTION_MENU + 1] = {
    {"SMD_OPTION_MENU", option_menu_init, option_menu_update, option_menu_exit},
    {"SMD_OPTION_SAVE_WAIT", option_save_wait_init, option_save_wait_update, option_save_wait_exit},
    {"SMD_OPTION_CTRL_MENU", option_ctrl_menu_init, option_ctrl_menu_update, option_ctrl_menu_exit},
    {"SMD_OPTION_CARD_MENU", option_card_menu_init, option_card_menu_update, option_card_menu_exit},
    {"SMD_OPTION_WIDE", option_wide_init, option_wide_update, option_wide_exit},
    {"SMD_OPTION_CALIB", option_calib_init, option_calib_update, option_calib_exit},
    {"SMD_OPTION_RUMBLE", option_rumble_init, option_rumble_update, option_rumble_exit},
    {"SMD_OPTION_PCUST", option_pcust_init, option_pcust_update, option_pcust_exit},
    {"SMD_OPTION_CARD_MANAGE", option_card_manage_init, option_card_manage_update, option_card_manage_exit},
    {"SMD_OPTION_CARD_GDATA", option_card_gdata_init, option_card_gdata_update, option_card_gdata_exit},
};

/* s_menu_items (.data 0x144C): the top menu (cursor g_submode_cursor). */
static const OptionMenuItem s_menu_items[3] = {
    {SMD_OPTION_CTRL_MENU,
     {0},
     {"Controller", "", "", "", "", "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89"}}, /* コントローラ */
    {SMD_OPTION_CARD_MENU,
     {0},
     {"Memory Card", "", "", "", "", "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h"}},             /* メモリーカード */
    {SMD_OPTION_WIDE, {0}, {"Screen Mode", "", "", "", "", "\x89\xE6\x96\xCA\x83\x82\x81[\x83h"}}, /* 画面モード */
};

/* s_ctrl_items (.data 0x2C58): the controller menu (cursor s_ctrl_cursor). */
static const OptionMenuItem s_ctrl_items[3] = {
    {SMD_OPTION_CALIB,
     {0},
     {"Calibration", "", "", "", "",
      "\x83L\x83\x83\x83\x8A\x83u\x83\x8C\x81[\x83V\x83\x87\x83\x93"}}, /* キャリブレーション */
    {SMD_OPTION_PCUST,
     {0},
     {"Customize", "", "", "", "",
      "\x83J\x83X\x83^\x83}\x83"
      "C\x83Y"}}, /* カスタマイズ */
    {SMD_OPTION_RUMBLE,
     {0},
     {"Controller Rumble", "", "", "", "",
      "\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x89\x90U\x93\xAE"}}, /* コントローラ振動 */
};

/* s_card_items (.data 0x2D24): the memory card menu (cursor s_card_cursor). */
static const OptionMenuItem s_card_items[2] = {
    {SMD_OPTION_CARD_MANAGE,
     {0},
     {"Manage All Forms of Game Data", "", "", "", "",
      "\x8A"
      "e\x8E\xED\x83Z\x81[\x83u\x83"
      "f\x81[\x83^\x8A\xC7\x97\x9D"}}, /* 各種セーブデータ管理 */
    {SMD_OPTION_CARD_GDATA,
     {0},
     {"Manage Game Data", "", "", "", "",
      "\x83Q\x81[\x83\x80\x83"
      "f\x81[\x83^\x8A\xC7\x97\x9D"}}, /* ゲームデータ管理 */
};

/* The initial gate of a control stick calibration (an octagon of radius 37; .rodata 0xE0..0xFC). */
static const s8 s_calib_gate_initial[PAD_GATE_POINTS][2] = {
    {37, 0}, {26, 26}, {0, 37}, {-26, 26}, {-37, 0}, {-26, -26}, {0, -37}, {26, -26},
};

/* The default settings of a calibration (.rodata 0xD4..0xDC). */
static const u8 s_calib_deadzone_default[2] = {8, 8};
static const u8 s_calib_wheel_range_default[2] = {120, 120};
static const u8 s_calib_wheel_deadzone_default[2] = {6, 6};

/* s_pcust_axis_masks (.data 0x1520): the axis specs (PAD_AXIS_*) the customize menu offers per kind of
 * controller (wheel, wheel with pedals); bit 15 is PAD_AXIS_NONE ("No Quotas"). The menu
 * writes the value back unchanged after searching it. */
static u16 s_pcust_axis_masks[3] = {0x81FF, 0x811F, 0x831F};

/* s_pcust_button_masks (.data 0x1528): the same for the input specs of the buttons (PAD_SPEC_*); bit 31
 * is PAD_SPEC_NONE. */
static u32 s_pcust_button_masks[3] = {0x803FFF1Fu, 0x80303F1Fu, 0x80F03F1Fu};

/* A row of the customize menu: where the dots between the control and its input are printed. */
typedef struct OptionPcustRow {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ const char* dots;
} OptionPcustRow; /* size = 0x8 (console) */

/* s_pcust_rows (.data 0x16B4; the dots are .data 0x1660..0x16A0). */
static const OptionPcustRow s_pcust_rows[OPTION_PCUST_CONTROL_NUM] = {
    {164, 160,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* …×11 */
    {248, 180,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* …×6 */
    {332, 200,
     "\x81"
     "c"}, /* … */
    {214, 220,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* …×8 */
    {214, 240,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"},
    {198, 260,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"}, /* …×9 */
    {214, 280,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"},
    {214, 300,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"},
    {164, 320,
     "\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c\x81"
     "c"},
};

/* .data 0x2DCC .. 0x2EFF: the full-width (Shift-JIS) characters of the name entry and their half-width
 * ASCII counterparts (option_sjis_to_ascii), in four groups. option_sjis_to_ascii steps two bytes at a
 * time up to the size of the string literal, so its last step compares the terminating NUL and the
 * padding byte that follows it (and then answers the ASCII string's last character): the sizes below
 * include that padding byte (the original's literals are 53, 53, 63 and 21 bytes long; the same tables
 * as title.c's). */
static const char s_sjis_upper[54] = /* "ＡＢ...Ｚ" */
    "\x82\x60\x82\x61\x82\x62\x82\x63\x82\x64\x82\x65\x82\x66\x82\x67\x82\x68\x82\x69\x82\x6A\x82\x6B\x82\x6C"
    "\x82\x6D\x82\x6E\x82\x6F\x82\x70\x82\x71\x82\x72\x82\x73\x82\x74\x82\x75\x82\x76\x82\x77\x82\x78\x82\x79";
static const char s_sjis_lower[54] = /* "ａｂ...ｚ" */
    "\x82\x81\x82\x82\x82\x83\x82\x84\x82\x85\x82\x86\x82\x87\x82\x88\x82\x89\x82\x8A\x82\x8B\x82\x8C\x82\x8D"
    "\x82\x8E\x82\x8F\x82\x90\x82\x91\x82\x92\x82\x93\x82\x94\x82\x95\x82\x96\x82\x97\x82\x98\x82\x99\x82\x9A";
static const char s_sjis_symbols[64] = /* "，．？！＋－／＼＝＜＞：；´｀＾＿｜（）［］｛｝＄％＃＆＊＠　" */
    "\x81\x43\x81\x44\x81\x48\x81\x49\x81\x7B\x81\x7C\x81\x5E\x81\x5F\x81\x81\x81\x83\x81\x84\x81\x46\x81\x47"
    "\x81\x4C\x81\x4D\x81\x4F\x81\x51\x81\x62\x81\x69\x81\x6A\x81\x6D\x81\x6E\x81\x6F\x81\x70\x81\x90\x81\x93"
    "\x81\x94\x81\x95\x81\x96\x81\x97\x81\x40";
static const char s_sjis_digits[22] = /* "０...９" */
    "\x82\x4F\x82\x50\x82\x51\x82\x52\x82\x53\x82\x54\x82\x55\x82\x56\x82\x57\x82\x58";
static const char s_ascii_upper[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char s_ascii_lower[] = "abcdefghijklmnopqrstuvwxyz";
static const char s_ascii_symbols[] = ",.?!+-/\\=<>:;'`^_|()[]{}$%#&*@  ";
static const char s_ascii_digits[] = "0123456789";

/* The memory card manager (SMD_OPTION_CARD_MANAGE) runs as a small state machine: state n calls
 * s_ghost_update_funcs[n] every update and s_ghost_draw_funcs[n] every display; a state change requested
 * in s_ghost_next_state is taken over at the start of the next update once s_ghost_wait has run out.
 * Its data (.data 0x2F00..0x2F77, .bss 0x5628..0x567F) is addressed from its own base and has its own
 * string pool (a second "" at .data 0x2F3C): probably a source file of its own in the original. */
#define OPTION_GHOST_BROWSE 0     /* the file browser runs */
#define OPTION_GHOST_ACTION 1     /* the chosen action (copy, erase) starts */
#define OPTION_GHOST_ACTION_END 2 /* waits for the card operation, then back to the browser */
#define OPTION_GHOST_STATE_NUM 3
#define OPTION_GHOST_NONE (-1)

/* s_ghost_update_funcs (.data 0x2F00), s_ghost_draw_funcs (.data 0x2F0C). */
static void (*const s_ghost_update_funcs[OPTION_GHOST_STATE_NUM])(void) = {
    option_ghost_browse,
    option_ghost_action,
    option_ghost_action_end,
};
static void (*const s_ghost_draw_funcs[OPTION_GHOST_STATE_NUM])(void) = {
    option_ghost_browse_draw,
    option_ghost_action_draw,
    option_ghost_action_end_draw,
};
/* s_ghost_state (.data 0x2F18): the current state (OPTION_GHOST_NONE: none). */
static s32 s_ghost_state = OPTION_GHOST_NONE;
/* s_ghost_next_state (.data 0x2F1C): the state requested (OPTION_GHOST_NONE: none). */
static s32 s_ghost_next_state = OPTION_GHOST_NONE;

/* .data 0x2F60 */
static const char* const s_txt_ghost_help[OPTION_LANG_NUM] = {
    "Use \x83\xAD or \x83\xB5 to choose. ",
    "",
    "",
    "",
    "",
    /* ΟかΨで項目を選んでください。 */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xC5\x8D\x80\x96\xDA\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"),
};

/* ---------------------------------------------------------------------------------------------- */
/* Variables                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* s_disp_event (.bss 0x0): id of the current scene's display event (0: none). */
static u16 s_disp_event;
/* s_cursor_anim (.bss 0x2): frames since the cursor of the current menu moved (the pulse of the cursor
 * bar; option_frame counts it, the displays reset it). */
static u8 s_cursor_anim;
/* s_events_main (.bss 0x4), s_events_disp (.bss 0x8): the module's event lists (run by option_run_tasks:
 * the first for "RumbleMain", the second for the displays). */
static EventList* s_events_main;
static EventList* s_events_disp;
/* s_ctrl_cursor (.bss 0xC), s_card_cursor (.bss 0xD): cursors of the controller and memory card menus. */
static u8 s_ctrl_cursor;
static u8 s_card_cursor;
/* s_settings_dirty (.bss 0xE): settings were copied into g_save_data and must be saved (the scenes then
 * leave through SMD_OPTION_SAVE_WAIT). */
static u8 s_settings_dirty;
/* s_work (.bss 0x10). */
static OptionWork s_work;
/* s_pcust (.bss 0xC4, the first 0x1BC bytes of the dtk object). */
static OptionPcustWork s_pcust;

/* The screen mode scene (option.c .bss 0x280, in the dtk object s_pcust). */
typedef struct OptionWideWork {
    /* 0x0 */ u8 asking;  /* "Save changes?" is shown (B after the mode was changed) */
    /* 0x1 */ u8 choice;  /* its cursor (0: yes) */
    /* 0x2 */ u8 cursor;  /* the mode chosen with left / right (0: normal, 1: wide screen) */
    /* 0x3 */ u8 applied; /* the mode set with A (prog_set_screen_mode) */
} OptionWideWork;         /* size = 0x4 */

/* OptionCardWork.state: the game data scene (SMD_OPTION_CARD_GDATA). */
#define OPTION_GDATA_MENU 0       /* "Load Game Data" / "Save Game Data" (B: leave) */
#define OPTION_GDATA_START 1      /* the chosen operation starts */
#define OPTION_GDATA_LOAD_WAIT 2  /* the load ended */
#define OPTION_GDATA_NAME_ENTRY 3 /* the name entry, then "Register this name ...?" */
#define OPTION_GDATA_SAVE 4       /* the save starts */
#define OPTION_GDATA_SAVE_WAIT 5  /* the save ended */
#define OPTION_GDATA_NAME_ENTRY_START 0x5F
#define OPTION_GDATA_MOUNT_ERROR 0x60 /* the error message of the mount check (no state leads here) */
#define OPTION_GDATA_NO_DATA 0x61     /* the card has no game data: "Saving new data." or "... lost. Is that OK?" */
#define OPTION_GDATA_NO_CARD 0x62     /* "There is no Memory Card in Slot A." */
#define OPTION_GDATA_LEAVE 0x63       /* back to the memory card menu */

/* The work of the memory card scenes (option.c .bss 0x284, in the dtk object s_pcust): the game data
 * scene; the save of SMD_OPTION_SAVE_WAIT uses choice, name and progress_backup too. */
typedef struct OptionCardWork {
    /* 0x0000 */ u8 last_cursor; /* the cursor the cursor animation was started for */
    /* 0x0001 */ u8 state;       /* OPTION_GDATA_* */
    /* 0x0002 */ u8 cursor;      /* 0: load, 1: save */
    /* 0x0003 */ u8 pad_0003;
    /* 0x0004 */ s32 timer;        /* frames left of a message */
    /* 0x0008 */ s32 mount_result; /* memcard_mount_check of the save */
    /* 0x000C */ u8 new_data;      /* the card has no game data: a name is entered and a new file saved */
    /* 0x000D */ u8 choice;        /* cursor of the yes / no questions (0: yes) */
    /* 0x000E */ u8 pad_000E[2];
    /* 0x0010 */ char name[MEMCARD_USER_NAME_SIZE]; /* the name entered for a new file ("": none) */
    /* 0x0030 */ GameProgress progress_backup;      /* g_game_progress before a save (restored when it fails) */
} OptionCardWork;                                   /* size = 0x5390 (console) */

/* The save of SMD_OPTION_SAVE_WAIT (option.c .bss 0x5618). */
typedef struct OptionSaveWork {
    /* 0x0 */ u8 show_title;       /* the display shows the title bar ("Please wait") */
    /* 0x1 */ u8 start_name_entry; /* the name entry starts with the next update */
    /* 0x2 */ u8 asking;           /* "... will all be lost. Is that OK?" is asked before the name entry */
    /* 0x3 */ u8 name_entry;       /* a name is entered before the save (the card has no game data) */
    /* 0x4 */ u32 timer;           /* frames left of "There is no Game Data on this Memory Card." */
    /* 0x8 */ u8 save;             /* the save starts with the next update */
    /* 0x9 */ u8 card_present;     /* a card was in slot A when the scene started */
    /* 0xA */ u8 no_card_timer;    /* frames left of "There is no Memory Card in Slot A." */
    /* 0xB */ u8 pad_B[5];
} OptionSaveWork; /* size = 0x10 */

/* s_wide (.bss 0x280), s_card (.bss 0x284; .bss 0x5614..0x5617 are padding), s_save (.bss 0x5618). */
static OptionWideWork s_wide;
static OptionCardWork s_card;
static OptionSaveWork s_save;

/* The memory card manager: s_ghost_wait (.bss 0x5628): updates left before a requested state is taken
 * over; s_ghost_next_wait (.bss 0x562C): the wait that comes with the requested state (always 0). */
static u32 s_ghost_wait;
static u32 s_ghost_next_wait;
/* s_ghost_browser (.bss 0x5630): the file browser. */
static MemcardBrowser s_ghost_browser;
/* s_ghost_result (.bss 0x5678): what option_ghost_update answers: the submode to go to (0: stay). */
static s32 s_ghost_result;

/* The menu, cursor and submode the cursor animation was last started for (.data 0x120C, 0x120E; the
 * top, controller and memory card menus share them). */
static u8 s_menu_last_cursor = 0xFF;
static s16 s_menu_last_submode = -1;
/* The same for option_draw_choice (.data 0x1213, 0x1214). */
static u8 s_choice_last_cursor = 0xFF;
static s16 s_choice_last_submode = -1;
/* The same for option_rumble_draw_list (.data 0x14E2, 0x14E4; the state instead of the submode). */
static u8 s_rumble_last_cursor = 0xFF;
static s16 s_rumble_last_state = -1;
/* The same for option_wide_disp (.data 0x2D72, 0x2D74). */
static u8 s_wide_last_cursor = 0xFF;
static s16 s_wide_last_submode = -1;

/* Formats the code passes more arguments than it prints (kept in variables so that the compiler does not
 * check them; .data 0x1210, 0x14C4, 0x14E8, 0x14F4). */
static const char* s_fmt_label = "%s";
static const char* s_fmt_label_value = "%s%4d";
static const char* s_fmt_port =
    "%s%d\x81"
    "c   "; /* "%s%d…   " */
static const char* s_fmt_port_value =
    "%s%d\x81"
    "c%s"; /* "%s%d…%s" */

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* The text style of the latin languages (every text of the module sets it). */
static inline void option_font_latin_style(void) {
    if (g_language != OPTION_LANG_JAPANESE) {
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
    }
}

/* The alpha of the pulsing cursor bar. */
static inline f32 option_cursor_alpha(void) {
    return 0.3 * (1.0 + mathutil_sin((s16)((s_cursor_anim << 10) + 0x4000)));
}

/* ---------------------------------------------------------------------------------------------- */
/* Code                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* Moves the cursor of a menu with controller `chan` (-1: the first one), vertically (up / down) or
 * horizontally (left / right), wrapping around between min and max; a menu of two entries does not wrap.
 * Plays the cursor sound when the cursor moved; returns the new cursor. */
/* @orig option 0x00000000 */
u32 option_cursor_move(u32 cursor, s32 min, u32 max, s32 chan, BOOL horizontal) {
    const PadButtons* pad;
    BOOL back;
    BOOL forward;
    s32 delta = 0;
    u32 result = cursor;
    s32 next;

    pad = (chan == -1) ? &g_pad_buttons[0] : &g_pad_buttons[chan];
    if (!horizontal) {
        back = (pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP);
        forward = (pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN);
    } else {
        back = (pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT);
        forward = (pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT);
    }
    if (back) {
        delta = -1;
    }
    if (forward) {
        delta++;
    }
    if (max - (u32)min == 1) {
        if (delta == -1) {
            result = (u32)min;
        } else if (delta == 1) {
            result = max;
        }
    } else {
        next = (s32)cursor + delta;
        if (next < min) {
            result = max;
        } else if ((u32)next > max) {
            result = (u32)min;
        } else {
            result = (u32)next;
        }
    }
    if (cursor != result) {
        sound_se_play(OPTION_SE_CURSOR);
    }
    return result;
}

/* Display event of every scene (level OPTION_EVENT_LEVEL_BG): the "OPTION" plate in the top left corner. */
/* @orig option 0x00000250 */
void option_common_disp(void* arg) {
    FontSprite sprite = g_font_sprite_default;

    (void)arg;
    sprite.id = OPTION_BMP_LOGO;
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 0.5f;
    sprite.flags = OPTION_CURSOR_FLAGS;
    sprite_put(&sprite);
}

/* A yes / no question in a window: the question, YES and NO below it and the pulsing cursor bar on YES
 * (cursor 0) or NO (cursor 1). */
/* @orig option 0x000002D4 */
void option_draw_choice(u8 cursor, const char* question) {
    f32 width;
    f32 yes_w;
    f32 answer_w;
    f32 spacing;
    f64 half;
    FontSprite sprite;

    font_print_reset();
    font_print_set_align(9);
    font_print_set_z(0.005f);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    option_font_latin_style();
    font_print_set_pos(320.0f, 216.0f);
    font_printf("%s", question);
    width = font_get_line_width(question);
    yes_w = font_get_line_width(s_txt_yes[g_language]);
    answer_w = font_get_line_width(s_txt_no[g_language]);
    if (yes_w > answer_w) {
        answer_w = yes_w;
    }
    /* YES and NO are `spacing` apart */
    spacing = 90.0 + answer_w;
    half = 0.5 * spacing;
    font_print_set_pos(320.0 - half, 264.0f);
    font_printf("%s", s_txt_yes[g_language]);
    font_print_set_pos(320.0 + half, 264.0f);
    font_printf("%s", s_txt_no[g_language]);
    if (spacing + answer_w > width) {
        width = spacing + answer_w;
    }

    if (s_choice_last_cursor != cursor || s_choice_last_submode != g_game_submode) {
        s_cursor_anim = 0;
        s_choice_last_cursor = cursor;
        s_choice_last_submode = g_game_submode;
    }
    sprite = g_font_sprite_default;
    sprite.id = OPTION_CURSOR_BMP;
    sprite.x = 320.0 + spacing * (cursor == 0 ? -0.5 : 0.5);
    sprite.y = 264.0f;
    sprite.z = 0.015f;
    sprite.scale_x = (answer_w + 78.0) * 0.125;
    sprite.scale_y = 3.5f;
    sprite.flags = OPTION_CURSOR_FLAGS;
    sprite.alpha = option_cursor_alpha();
    sprite.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
    sprite_put(&sprite);
    font_draw_window(NULL, 320.0f, 240.0f, 96.0 + width, 48.0 + 72.0f, 0.025f);
}

/* port: the background events: on the console the event list calls sel_disp_bg (which takes an s32) and
 * sel_disp_frame (which takes nothing) directly with the event's argument (NULL). */
static void option_disp_bg_event(void* arg) { sel_disp_bg((s32)(intptr_t)arg); }

/* Display event of the option scenes (level OPTION_EVENT_LEVEL_BG, added by option_prolog): draws the frame
 * of the selection screens (sel_disp_frame). */
static void option_disp_frame_event(void* arg) {
    (void)arg;
    sel_disp_frame();
}

/* Module start: the event lists with the background and the common display, the driver hooks, the
 * sprites and the music; the module starts with the top menu. */
/* @orig option 0x000005F8 */
void option_prolog(void) {
    s_events_main = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(OPTION_EVENT_NUM), s_file_name, 800);
    s_events_disp = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(OPTION_EVENT_NUM), s_file_name, 801);
    event_init(s_events_main, OPTION_EVENT_NUM);
    event_init(s_events_disp, OPTION_EVENT_NUM);
    event_set_list(s_events_main);
    event_set_list(s_events_disp);
    event_add("SelS_DispPolygonBG", option_disp_bg_event, NULL, OPTION_EVENT_LEVEL_BG);
    event_add("SelS_DispSpriteBG", option_disp_frame_event, NULL, OPTION_EVENT_LEVEL_BG);
    event_add("option_common_disp", option_common_disp, NULL, OPTION_EVENT_LEVEL_BG);
    g_submode_timer = 0;
    g_submode_cursor = 0;
    s_ctrl_cursor = 0;
    s_card_cursor = 0;
    g_game_next_submode = SMD_OPTION_MENU;
    s_settings_dirty = 0;
    g_driver_module_frame = option_frame;
    g_driver_module_tasks = option_run_tasks;
    g_driver_scene_start = option_scene_start;
    game_load_extra_gma(1);
    bitmap_load_scene(3);
    bitmap_heap_create(2);
    bitmap_pool_open(2, 0);
    if (g_sound_streams != NULL) {
        if (g_sound_streams->adxt[0] == NULL) {
            g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE / 2);
        }
        if (g_sound_streams->adxt[1] == NULL) {
            g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE / 2);
        }
        sound_bgm_change(g_sound_streams->adxt[0], 0x37);
    }
}

/* Driver hook, every frame: the cursor animation, and the exit of the module that B in the top menu
 * starts (g_submode_timer: OPTION_LEAVE_*). */
/* @orig option 0x00000800 */
void option_frame(void) {
    s_cursor_anim++;
    switch (g_submode_timer) {
        case OPTION_LEAVE_FADE:
            fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
            g_submode_timer = OPTION_LEAVE_WAIT;
            break;
        case OPTION_LEAVE_WAIT:
            if (fade_is_active() == 0) {
                g_game_next_mode = MD_SEL;
            }
            break;
    }
}

/* Driver hook: runs the two event lists. */
/* @orig option 0x00000894 */
void option_run_tasks(void) {
    event_set_list(s_events_main);
    event_run();
    debug_set_event_flag();
    event_set_list(s_events_disp);
    event_run();
}

/* Module end: frees the sprites and the events and stops the music. */
/* @orig option 0x000008DC */
void option_epilog(void) {
    screen2d_set_fade_alpha(0.0f);
    bitmap_pool_close(2);
    bitmap_heap_destroy(2);
    bitmap_free_scene(3);
    game_free_extra_gma(1);
    debug_clear_frame_flag();
    event_set_list(s_events_main);
    event_kill_all();
    event_set_list(s_events_disp);
    event_kill_all();
    if (g_sound_streams != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[0], -999);
        ADXT_SetOutVol(g_sound_streams->adxt[1], -999);
        ADXT_Stop(g_sound_streams->adxt[0]);
        ADXT_Stop(g_sound_streams->adxt[1]);
    }
}

/* Driver hook: starts the scene of g_game_submode (its update and exit functions go to the driver). */
/* @orig option 0x000009B0 */
void option_scene_start(void) {
    const OptionScene* scene = &s_scenes[g_game_submode - SMD_OPTION_MENU];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* A menu of the module: its title window, the entries (num of them, centred on y 240, 48 pixels apart)
 * and the pulsing cursor bar on entry `cursor`, in a window. (The three menu displays are the same code
 * in the original.) */
static void option_menu_draw(const char* title, const OptionMenuItem* items, u32 num, u32 cursor) {
    f32 width;
    f32 text_w;
    u32 i;
    FontSprite sprite;

    font_print_reset();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    option_font_latin_style();
    font_draw_title_window(NULL, title, 320.0f, 110.0f, 0.05f, 48.0f, 1.0f);
    font_print_reset();
    font_print_set_align(9);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    width = 0.0f;
    for (i = 0; i < num; i++, items++) {
        font_print_set_pos(320.0f, (f32)((i * 2 + 1 - num) * 24 + 240));
        option_font_latin_style();
        font_printf("%s", items->text[g_language]);
        text_w = font_get_line_width(items->text[g_language]);
        if (text_w > width) {
            width = text_w;
        }
    }

    if (s_menu_last_cursor != cursor || s_menu_last_submode != g_game_submode) {
        s_cursor_anim = 0;
        s_menu_last_cursor = cursor;
        s_menu_last_submode = g_game_submode;
    }
    sprite = g_font_sprite_default;
    sprite.id = OPTION_CURSOR_BMP;
    sprite.x = 320.0f;
    sprite.y = (f32)((cursor * 2 + 1 - num) * 24 + 240);
    sprite.z = 0.15f;
    sprite.scale_x = (width + 78.0) * 0.125;
    sprite.scale_y = 3.5f;
    sprite.flags = OPTION_CURSOR_FLAGS;
    sprite.alpha = option_cursor_alpha();
    sprite.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
    sprite_put(&sprite);
    font_draw_window(NULL, 320.0f, 240.0f, 96.0 + width, 48.0 + 120.0f, 0.25f);
    sel_disp_title(s_txt_menu_help[g_language]);
    sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
}

/* Display event of the top menu. */
/* @orig option 0x00000A0C */
void option_menu_disp(void* arg) {
    (void)arg;
    option_menu_draw(s_txt_option_title[g_language], s_menu_items, 3, g_submode_cursor);
}

/* Scene SMD_OPTION_MENU: start. */
/* @orig option 0x00000D10 */
void option_menu_init(void) {
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_menu_disp", option_menu_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_MENU: A opens the chosen menu, B leaves the module (option_frame). */
/* @orig option 0x00000D7C */
void option_menu_update(void) {
    if (g_submode_timer > 0) {
        return;
    }
    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    g_submode_cursor = option_cursor_move(g_submode_cursor, 0, 2, -1, FALSE);
    if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        sound_se_play(OPTION_SE_CANCEL);
        g_submode_timer = OPTION_LEAVE_FADE;
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_BGM_FADE_OUT_1 | SOUND_SE_FADE_OUT;
    } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        sound_se_play(OPTION_SE_DECIDE);
        s_work.next_submode = s_menu_items[g_submode_cursor].submode;
        fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
    }
}

/* Scene SMD_OPTION_MENU: end. */
/* @orig option 0x00000EA0 */
void option_menu_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* The "gate grew" sound, at most every third frame. */
static inline void option_calib_adjust_sound(OptionWork* work) {
    if (work->se_timer == 0) {
        sound_se_play(OPTION_SE_ADJUST);
        work->se_timer = 3;
    }
}

/* Control stick calibration of controller `chan`, every frame: the control pad sets the dead zone (right /
 * left x, up / down y, 0..50), and the gate grows to the farthest stick position seen in each of the
 * eight directions (diagonals by distance, the four axes by their coordinate); stick_max /
 * stick_max_gated keep the farthest raw positions (uncorrected / corrected by the new gate). */
/* @orig option 0x00000EF8 */
void option_calib_track_stick(s32 chan) {
    OptionWork* work = &s_work;
    const PadButtons* pad;
    u8 prev_deadzone[2];
    s8 x;
    s8 y;
    u16 angle;
    u32 dir;
    f32 gate_dist;
    f32 dist;
    f32 max_dist;

    if (work->se_timer != 0) {
        work->se_timer--;
    }
    pad = &g_pad_buttons[chan];
    prev_deadzone[0] = work->deadzone[0];
    prev_deadzone[1] = work->deadzone[1];
    if ((pad->repeat & PAD_BUTTON_RIGHT) && work->deadzone[0] < 50) {
        work->deadzone[0]++;
    }
    if ((pad->repeat & PAD_BUTTON_LEFT) && work->deadzone[0] != 0) {
        work->deadzone[0]--;
    }
    if ((pad->repeat & PAD_BUTTON_UP) && work->deadzone[1] < 50) {
        work->deadzone[1]++;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) && work->deadzone[1] != 0) {
        work->deadzone[1]--;
    }
    if (prev_deadzone[0] != work->deadzone[0] || prev_deadzone[1] != work->deadzone[1]) {
        sound_se_play(OPTION_SE_ADJUST);
    }

    x = g_pad_status_raw[chan].stickX;
    y = g_pad_status_raw[chan].stickY;
    angle = (u16)mathutil_atan2((f32)y, (f32)x);
    if ((angle & 0x3FFF) >= 0x1000 && (angle & 0x3FFF) <= 0x3000) {
        /* a diagonal */
        if (y > 0) {
            dir = (x > 0) ? 1 : 3;
        } else {
            dir = (x >= 0) ? 7 : 5;
        }
        gate_dist = (f32)work->gate[dir][0] * (f32)work->gate[dir][0];
        dist = (f32)x * (f32)x;
        gate_dist = ppc_fmadds((f32)work->gate[dir][1], (f32)work->gate[dir][1], gate_dist);
        max_dist = (f32)work->stick_max[dir][0] * (f32)work->stick_max[dir][0];
        dist = ppc_fmadds((f32)y, (f32)y, dist);
        max_dist = ppc_fmadds((f32)work->stick_max[dir][1], (f32)work->stick_max[dir][1], max_dist);
        if (gate_dist < dist) {
            option_calib_adjust_sound(work);
            work->gate[dir][0] = x;
            work->gate[dir][1] = y;
        }
        if (max_dist < dist) {
            work->stick_max[dir][0] = x;
            work->stick_max_gated[dir][0] = x;
            work->stick_max_gated[dir][1] = y;
            work->stick_max[dir][1] = y;
            pad_apply_gate(&work->stick_max_gated[dir][0], &work->stick_max_gated[dir][1], work->gate, work->deadzone);
        }
        return;
    }

    /* the four axes */
    if (work->gate[0][0] < x && (angle > 0xF000 || angle < 0x1000)) {
        option_calib_adjust_sound(work);
        work->gate[0][0] = x;
        work->gate[0][1] = y;
    }
    if (work->gate[2][1] < y && angle > 0x3000 && angle < 0x5000) {
        option_calib_adjust_sound(work);
        work->gate[2][0] = x;
        work->gate[2][1] = y;
    }
    if (work->gate[4][0] > x && angle > 0x7000 && angle < 0x9000) {
        option_calib_adjust_sound(work);
        work->gate[4][0] = x;
        work->gate[4][1] = y;
    }
    if (work->gate[6][1] > y && angle > 0xB000 && angle < 0xD000) {
        option_calib_adjust_sound(work);
        work->gate[6][0] = x;
        work->gate[6][1] = y;
    }
    if (work->stick_max[0][0] < x) {
        work->stick_max_gated[0][0] = x;
        work->stick_max[0][0] = x;
        work->stick_max_gated[0][1] = y;
        work->stick_max[0][1] = y;
        pad_apply_gate(&work->stick_max_gated[0][0], &work->stick_max_gated[0][1], work->gate, work->deadzone);
    }
    if (work->stick_max[2][1] < y) {
        work->stick_max[2][0] = x;
        work->stick_max_gated[2][0] = x;
        work->stick_max_gated[2][1] = y;
        work->stick_max[2][1] = y;
        pad_apply_gate(&work->stick_max_gated[2][0], &work->stick_max_gated[2][1], work->gate, work->deadzone);
    }
    if (work->stick_max[4][0] > x) {
        work->stick_max[4][0] = x;
        work->stick_max_gated[4][0] = x;
        work->stick_max_gated[4][1] = y;
        work->stick_max[4][1] = y;
        pad_apply_gate(&work->stick_max_gated[4][0], &work->stick_max_gated[4][1], work->gate, work->deadzone);
    }
    if (work->stick_max[6][1] > y) {
        work->stick_max[6][0] = x;
        work->stick_max_gated[6][0] = x;
        work->stick_max_gated[6][1] = y;
        work->stick_max[6][1] = y;
        pad_apply_gate(&work->stick_max_gated[6][0], &work->stick_max_gated[6][1], work->gate, work->deadzone);
    }
}

/* A panel of the stick calibration screen (280x220 around (160, 210) or (480, 210)) with a title tab;
 * `depth` orders the panels (z = -0.01 * depth). */
/* @orig option 0x00001444 */
void option_calib_draw_panel(u16 depth, BOOL left, GXColor line_color, GXColor fill_color, const char* title) {
    f32 x;
    f32 y;
    f32 z;
    f32 tab_z;
    f32 half_w;
    f32 tab_h;
    f32 tab_x0;
    f32 tab_x1;
    f32 tab_y0;
    f32 tab_y1;

    if (left) {
        x = 160.0f;
        y = 210.0f;
    } else {
        x = 480.0f;
        y = 210.0f;
    }
    z = -0.01f * (f32)depth;
    font_print_reset();
    font_print_set_align(1);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(0.8f, 0.8f);
    option_font_latin_style();
    half_w = 0.5f * (20.0f + font_get_text_width(title));
    tab_h = 10.0f + font_get_text_height(title);

    /* the title tab */
    GXSetTevColor(GX_TEVREG0, fill_color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    tab_x0 = x - half_w;
    tab_y1 = y - 110.0f;
    tab_z = 0.01f + z;
    tab_y0 = tab_y1 - tab_h;
    tab_x1 = x + half_w;
    GXPosition3f32(tab_x0, tab_y0, tab_z);
    GXPosition3f32(tab_x1, tab_y0, tab_z);
    GXPosition3f32(tab_x1, tab_y1, tab_z);
    GXPosition3f32(tab_x0, tab_y1, tab_z);
    gxutil_set_line_width(10, GX_TO_ZERO);
    GXSetTevColor(GX_TEVREG0, line_color);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(tab_x0, tab_y0, tab_z);
    GXPosition3f32(tab_x1, tab_y0, tab_z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(tab_x1, tab_y0, tab_z);
    GXPosition3f32(tab_x1, y - 110.0f, tab_z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(tab_x1, y - 110.0f, tab_z);
    GXPosition3f32(tab_x0, y - 110.0f, tab_z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(tab_x0, y - 110.0f, tab_z);
    GXPosition3f32(tab_x0, tab_y0, tab_z);
    font_print_set_pos(x, 5.0f + tab_y0);
    font_print(title);

    /* the panel */
    GXSetTevColor(GX_TEVREG0, fill_color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(x - 140.0f, y - 110.0f, z - 0.001f);
    GXPosition3f32(x + 140.0f, y - 110.0f, z - 0.001f);
    GXPosition3f32(x + 140.0f, y + 110.0f, z - 0.001f);
    GXPosition3f32(x - 140.0f, y + 110.0f, z - 0.001f);
    GXSetTevColor(GX_TEVREG0, line_color);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x - 140.0f, y - 110.0f, z);
    GXPosition3f32(x + 140.0f, y - 110.0f, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x + 140.0f, y - 110.0f, z);
    GXPosition3f32(x + 140.0f, y + 110.0f, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x + 140.0f, y + 110.0f, z);
    GXPosition3f32(x - 140.0f, y + 110.0f, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x - 140.0f, y + 110.0f, z);
    GXPosition3f32(x - 140.0f, y - 110.0f, z);
}

/* The 2D drawing state of the calibration diagrams: the 640x480 projection (widened by 4/3 on a wide
 * screen and centred), untextured vertex colours blended by alpha. */
static void option_calib_begin_2d(void) {
    OptionWork* work = &s_work;
    f32 width;

    gxutil_push_projection();
    screen2d_get_size(&work->screen_w, &work->screen_h);
    width = work->screen_w;
    if (prog_is_wide_screen()) {
        width *= 4.0f / 3.0f;
    }
    screen2d_set_size(width, work->screen_h);
    screen2d_set_projection();
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(0.5f * (width - work->screen_w), 0.0f, 0.0f);
    gxutil_load_mtxa();
    gxutil_set_num_chans(1);
    gxutil_set_num_tex_gens(0);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_REG, 0, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC, GX_CC_C0);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA, GX_CA_A0);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    gxutil_set_vtx_desc_direct(0x200);
}

/* Ends option_calib_begin_2d. */
static void option_calib_end_2d(void) {
    gxutil_set_line_width(6, GX_TO_ZERO);
    screen2d_set_size(s_work.screen_w, s_work.screen_h);
    gxutil_pop_projection();
}

/* The control stick calibration diagrams: the gate (green outline, red) and the dead zone (blue) on the
 * left ("Before correction") with the raw stick position, and the corrected stick position on the right
 * ("After correction"); the stick coordinates are printed in the panels' corners. */
/* @orig option 0x000018B8 */
void option_calib_draw_stick(void) {
    OptionWork* work = &s_work;
    GXColor color_gate = {0x00, 0xFF, 0x00, 0xFF};
    GXColor color_before = {0xFF, 0x00, 0x00, 0x80};
    GXColor color_after = {0x00, 0x00, 0xFF, 0x80};
    GXColor color_frame = {0x68, 0x7E, 0xA0, 0xFF};
    GXColor color_fill = {0x20, 0x20, 0x20, 0xA0};
    f32 gate_x[PAD_GATE_POINTS];
    f32 gate_y[PAD_GATE_POINTS];
    f32 dead_x[PAD_GATE_POINTS];
    f32 dead_y[PAD_GATE_POINTS];
    f32 deadzone_x;
    f32 deadzone_y;
    f32 x0;
    f32 y0;
    f32 x1;
    f32 y1;
    s8 point[2];
    s8 stick_x;
    s8 stick_y;
    s32 i;
    u32 n;
    FontSprite sprite;
    FontSprite sprite_gated;

    option_calib_begin_2d();

    deadzone_x = (f32)work->deadzone[0];
    deadzone_y = (f32)work->deadzone[1];
    if (!(deadzone_x >= 1.0f)) {
        deadzone_x = 1.0f;
    }
    if (!(deadzone_y >= 1.0f)) {
        deadzone_y = 1.0f;
    }
    for (n = 0; n < PAD_GATE_POINTS; n++) {
        x0 = (f32)work->gate[n][0];
        y0 = (f32)work->gate[n][1];
        x1 = (f32)work->gate[(n + 1) & 7][0];
        y1 = (f32)work->gate[(n + 1) & 7][1];
        point[1] = (s8)(s32)x0;
        point[0] = (s8)(s32)y0;
        x0 = (x0 < -125.0f) ? -125.0f : ((x0 > 125.0f) ? 125.0f : x0);
        y0 = (y0 < -125.0f) ? -125.0f : ((y0 > 125.0f) ? 125.0f : y0);
        x1 = (x1 < -125.0f) ? -125.0f : ((x1 > 125.0f) ? 125.0f : x1);
        y1 = (y1 < -125.0f) ? -125.0f : ((y1 > 125.0f) ? 125.0f : y1);
        /* (the corrected gate point is not used) */
        pad_apply_gate(&point[1], &point[0], work->gate, work->deadzone);
        x0 *= 0.8f;
        y0 *= 0.8f;
        x1 *= 0.8f;
        y1 *= 0.8f;
        GXSetTevColor(GX_TEVREG0, color_gate);
        gxutil_set_line_width(6, GX_TO_ZERO);
        GXBegin(GX_LINES, GX_VTXFMT7, 2);
        gate_x[n] = x0;
        gate_y[n] = y0;
        dead_x[n] = (x0 / 100.0f) * deadzone_x;
        dead_y[n] = (y0 / 100.0f) * deadzone_y;
        GXPosition3f32(160.0f + 1.4f * x0, 210.0f - 1.1f * y0, -0.04f);
        GXPosition3f32(160.0f + 1.4f * x1, 210.0f - 1.1f * y1, -0.04f);
    }

    /* the dead zone */
    GXSetTevColor(GX_TEVREG0, color_after);
    GXBegin(GX_TRIANGLEFAN, GX_VTXFMT7, 10);
    GXPosition3f32(160.0f, 210.0f, -0.04f);
    for (i = 0; i < 9; i++) {
        GXPosition3f32(160.0f + 1.4f * dead_x[i % 8], 210.0f - 1.1f * dead_y[i % 8], -0.04f);
    }
    /* the gate */
    GXSetTevColor(GX_TEVREG0, color_before);
    GXBegin(GX_TRIANGLEFAN, GX_VTXFMT7, 10);
    GXPosition3f32(160.0f, 210.0f, -0.049999997f);
    for (i = 0; i < 9; i++) {
        GXPosition3f32(160.0f + 1.4f * gate_x[i % 8], 210.0f - 1.1f * gate_y[i % 8], -0.049999997f);
    }

    option_calib_draw_panel(6, FALSE, color_frame, color_fill, s_txt_after_correction[g_language]);
    option_calib_draw_panel(6, TRUE, color_frame, color_fill, s_txt_before_correction[g_language]);

    /* the raw stick */
    stick_x = (work->stick_x < -125) ? -125 : ((work->stick_x > 125) ? 125 : work->stick_x);
    stick_y = (work->stick_y < -125) ? -125 : ((work->stick_y > 125) ? 125 : work->stick_y);
    sprite = g_font_sprite_default;
    sprite.x = 160.0f + (0.8f * (f32)stick_x) * 1.4f;
    sprite.y = 210.0f - (0.8f * (f32)stick_y) * 1.1f;
    sprite.z = 0.03f;
    sprite.flags = OPTION_CURSOR_FLAGS;
    sprite.id = 0;
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_scale(0.5625f, 0.75f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_pos(24.0f, 105.0f);
    font_printf("X:%4d\n", stick_x);
    font_printf("Y:%4d", stick_y);

    /* the corrected stick */
    pad_apply_gate(&stick_x, &stick_y, work->gate, work->deadzone);
    sprite_gated = g_font_sprite_default;
    sprite_gated.x = 480.0f + (f32)stick_x * 1.4f;
    sprite_gated.y = 210.0f - (f32)stick_y * 1.1f;
    sprite_gated.z = 0.03f;
    sprite_gated.flags = OPTION_CURSOR_FLAGS;
    sprite_gated.id = 0;
    sprite_put(&sprite_gated);
    font_print_reset();
    font_print_set_scale(0.5625f, 0.75f);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_pos(345.0f, 105.0f);
    font_printf("X:%4d\n", stick_x);
    font_printf("Y:%4d", stick_y);

    option_calib_end_2d();
}

/* A box of the steering wheel screen: `label` (Japanese: followed by `value`) in a 180 (Japanese) or
 * 270 pixel wide box above (top) or below the bar at y 300; latin languages print `value` at x 380. */
/* @orig option 0x00002394 */
void option_calib_draw_wheel_label(const char* label, BOOL top, u16 depth, GXColor line_color, GXColor fill_color,
                                   s32 value) {
    char text[0x40];
    f32 half_w;
    f32 y;
    f32 half_h;
    f32 z;
    f32 x0;
    f32 x1;
    f32 y0;
    f32 y1;

    font_print_reset();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(0.8f, 0.8f);
    if (g_language == OPTION_LANG_JAPANESE) {
        sprintf(text, s_fmt_label_value, label, value);
        half_w = 90.0f;
    } else {
        sprintf(text, s_fmt_label, label, value); /* (value is passed but not printed) */
        half_w = 135.0f;
    }
    y = 300.0f;
    half_h = 0.5f * (10.0f + font_get_text_height(text));
    z = -0.01f * (f32)depth;
    if (top) {
        y = y - (50.0f + half_h);
    } else {
        y = y + (50.0f + half_h);
    }
    GXSetTevColor(GX_TEVREG0, fill_color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    y0 = y - half_h;
    y1 = y + half_h;
    x0 = 320.0f - half_w;
    x1 = 320.0f + half_w;
    GXPosition3f32(x0, y0, z);
    GXPosition3f32(x1, y0, z);
    GXPosition3f32(x1, y1, z);
    GXPosition3f32(x0, y1, z);
    gxutil_set_line_width(10, GX_TO_ZERO);
    GXSetTevColor(GX_TEVREG0, line_color);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x0, y0, z);
    GXPosition3f32(x1, y0, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x1, y0, z);
    GXPosition3f32(x1, y1, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x1, y1, z);
    GXPosition3f32(x0, y1, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x0, y1, z);
    GXPosition3f32(x0, y0, z);
    if (g_language == OPTION_LANG_JAPANESE) {
        font_print_set_align(9);
        font_print_set_pos(320.0f, y);
        option_font_latin_style();
        font_print(text);
    } else {
        font_print_set_align(8);
        option_font_latin_style();
        font_print_set_pos(192.0f, y);
        font_print(text);
        font_print_set_pos(380.0f, y);
        font_printf("%4d", value);
    }
}

/* A bar of the steering wheel screen: from 320 - 2 * left to 320 + 2 * right, y 280..320. */
/* @orig option 0x00002700 */
void option_calib_draw_wheel_bar(u16 depth, GXColor line_color, GXColor fill_color, f32 left, f32 right) {
    f32 x0;
    f32 x1;
    f32 z;

    left *= 2.0f;
    right *= 2.0f;
    GXSetTevColor(GX_TEVREG0, fill_color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    x0 = 320.0f - left;
    x1 = 320.0f + right;
    z = -0.01f * (f32)depth;
    GXPosition3f32(x0, 280.0f, z - 0.001f);
    GXPosition3f32(x1, 280.0f, z - 0.001f);
    GXPosition3f32(x1, 320.0f, z - 0.001f);
    GXPosition3f32(x0, 320.0f, z - 0.001f);
    GXSetTevColor(GX_TEVREG0, line_color);
    gxutil_set_line_width(10, GX_TO_ZERO);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x0, 280.0f, z);
    GXPosition3f32(x1, 280.0f, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x1, 280.0f, z);
    GXPosition3f32(x1, 320.0f, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x1, 320.0f, z);
    GXPosition3f32(x0, 320.0f, z);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x0, 320.0f, z);
    GXPosition3f32(x0, 280.0f, z);
}

/* A triangle marker of the steering wheel screen at (x, y), pointing down (size > 0) or up (size < 0). */
static inline void option_calib_draw_marker(f32 x, f32 y, f32 size, GXColor fill_color, GXColor line_color) {
    GXSetTevColor(GX_TEVREG0, fill_color);
    GXBegin(GX_TRIANGLES, GX_VTXFMT7, 3);
    GXPosition3f32(x - size, y - size, -0.031f);
    GXPosition3f32(x + size, y - size, -0.031f);
    GXPosition3f32(x, y + size, -0.031f);
    GXSetTevColor(GX_TEVREG0, line_color);
    gxutil_set_line_width(10, GX_TO_ZERO);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x - size, y - size, -0.03f);
    GXPosition3f32(x + size, y - size, -0.03f);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x + size, y - size, -0.03f);
    GXPosition3f32(x, y + size, -0.03f);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(x, y + size, -0.03f);
    GXPosition3f32(x - size, y - size, -0.03f);
}

/* The steering wheel calibration diagram: the travel (red) and the dead zone (blue) as bars, the raw
 * wheel position above them ("Before correction") and the corrected one below ("After correction"). */
/* @orig option 0x000028FC */
void option_calib_draw_wheel(void) {
    OptionWork* work = &s_work;
    GXColor color_frame = {0x68, 0x7E, 0xA0, 0xFF};
    GXColor color_line = {0x00, 0xFF, 0x00, 0xFF};
    GXColor color_fill = {0x20, 0x20, 0x20, 0xA0};
    GXColor color_range = {0xFF, 0x00, 0x00, 0x80};
    GXColor color_deadzone = {0x00, 0x00, 0xFF, 0x80};
    GXColor color_marker = {0xFF, 0xFF, 0x00, 0xFF};
    f32 value;

    option_calib_begin_2d();

    GXSetTevColor(GX_TEVREG0, color_fill);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(64.0f, 280.0f, -0.06f);
    GXPosition3f32(576.0f, 280.0f, -0.06f);
    GXPosition3f32(576.0f, 320.0f, -0.06f);
    GXPosition3f32(64.0f, 320.0f, -0.06f);
    GXSetTevColor(GX_TEVREG0, color_frame);
    gxutil_set_line_width(10, GX_TO_ZERO);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(64.0f, 280.0f, -0.01f);
    GXPosition3f32(576.0f, 280.0f, -0.01f);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(576.0f, 280.0f, -0.01f);
    GXPosition3f32(576.0f, 320.0f, -0.01f);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(576.0f, 320.0f, -0.01f);
    GXPosition3f32(64.0f, 320.0f, -0.01f);
    GXBegin(GX_LINES, GX_VTXFMT7, 2);
    GXPosition3f32(64.0f, 320.0f, -0.01f);
    GXPosition3f32(64.0f, 280.0f, -0.01f);
    option_calib_draw_wheel_bar(4, color_line, color_deadzone, (f32)work->wheel_deadzone[1],
                                (f32)work->wheel_deadzone[0]);
    option_calib_draw_wheel_bar(5, color_line, color_range, (f32)work->wheel_range[1], (f32)work->wheel_range[0]);

    /* the raw wheel position */
    option_calib_draw_marker(320.0f + 2.0f * (f32)work->stick_x, 300.0f - 32.0f, 10.0f, color_marker, color_line);
    option_calib_draw_wheel_label(s_txt_before_correction[g_language], TRUE, 4, color_frame, color_fill, work->stick_x);

    /* the corrected wheel position */
    value = (f32)pad_wheel_axis(work->stick_x, work->wheel_range, work->wheel_deadzone);
    option_calib_draw_marker(320.0f + 2.0f * (1.28f * value), 300.0f + 32.0f, -10.0f, color_marker, color_line);
    option_calib_draw_wheel_label(s_txt_after_correction[g_language], FALSE, 4, color_frame, color_fill, (s32)value);

    option_calib_end_2d();
}

/* Display event of SMD_OPTION_CALIB (level OPTION_EVENT_LEVEL_CALIB): the texts and diagrams of the
 * calibration state. */
/* @orig option 0x00003128 */
void option_calib_disp(void* arg) {
    OptionWork* work = &s_work;
    const char* title = s_txt_wait[g_language];
    u32 help = SEL_HELP_RETURN;
    char text[0x200];

    (void)arg;
    font_print_reset();
    font_print_set_align(1);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    option_font_latin_style();
    switch (work->calib_state) {
        /* Waiting for A on any controller (B leaves): the intro text. */
        case OPTION_CALIB_SELECT:
            help = SEL_HELP_RETURN | SEL_HELP_ENTER;
            title = s_txt_calib_select[g_language];
            font_draw_title_window(NULL, s_txt_calib_intro[g_language], 320.0f, 240.0f, 0.05f, 48.0f, 1.0f);
            break;
        /* Leaving: "Save changes?" only if something was changed, else only the wait title. */
        case OPTION_CALIB_LEAVE:
            if (work->calib_changed == 0) {
                help = 0;
                title = s_txt_wait[g_language];
            } else {
                help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
                title = s_txt_menu_help[g_language];
                option_draw_choice(work->calib_choice & 1, s_txt_save_changes[g_language]);
            }
            break;
        /* The stick or wheel diagram (with its help text) for the controller's kind. */
        case OPTION_CALIB_ADJUST:
            switch (work->calib_kind) {
                case OPTION_CALIB_STICK:
                    help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
                    title = s_txt_rotate_stick[g_language];
                    font_draw_title_window(NULL, s_txt_stick_help[g_language], 320.0f, 368.8f, 0.05f, 38.4f, 0.7f);
                    option_calib_draw_stick();
                    break;
                case OPTION_CALIB_WHEEL:
                    help = SEL_HELP_RETURN | SEL_HELP_ENTER;
                    title = s_txt_adjust_wheel[g_language];
                    font_draw_title_window(NULL, s_txt_wheel_help[g_language], 320.0f, 136.7f, 0.05f, 38.4f, 0.8f);
                    option_calib_draw_wheel();
                    break;
            }
            break;
        case OPTION_CALIB_CONFIRM:
            help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
            title = s_txt_menu_help[g_language];
            option_draw_choice(work->calib_choice, s_txt_is_this_ok[g_language]);
            switch (work->calib_kind) {
                case OPTION_CALIB_STICK:
                    option_calib_draw_stick();
                    break;
                case OPTION_CALIB_WHEEL:
                    option_calib_draw_wheel();
                    break;
            }
            break;
        /* The controller was pulled out: only the message with its port number, no title or help. */
        case OPTION_CALIB_DISCONNECTED: {
            u8 chan = work->calib_chan;

            title = "";
            help = 0;
            font_print_reset();
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(5.0f);
            option_font_latin_style();
            sprintf(text, s_txt_disconnected[g_language], chan + 1);
            font_draw_title_window(NULL, text, 320.0f, 240.0f, 0.05f, 48.0f, 0.8f);
            break;
        }
        case OPTION_CALIB_DEFAULT:
            help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
            title = s_txt_menu_help[g_language];
            option_draw_choice(work->calib_choice, s_txt_return_default[g_language]);
            switch (work->calib_kind) {
                case OPTION_CALIB_STICK:
                    option_calib_draw_stick();
                    break;
                case OPTION_CALIB_WHEEL:
                    option_calib_draw_wheel();
                    break;
            }
            break;
    }
    sel_disp_title(title);
    sel_disp_help(help);
}

/* Scene SMD_OPTION_CALIB: start; keeps the settings it may change to restore them if they are not
 * saved. */
/* @orig option 0x0000347C */
void option_calib_init(void) {
    OptionWork* work = &s_work;

    event_set_list(s_events_disp);
    s_disp_event = event_add("option_calib_disp", option_calib_disp, NULL, OPTION_EVENT_LEVEL_CALIB);
    mem_copy_fast(work->gate_backup, g_pad_gate[0], sizeof(work->gate_backup));
    mem_copy_fast(work->deadzone_backup, g_pad_deadzone[0], sizeof(work->deadzone_backup));
    mem_copy_fast(work->wheel_range_backup, g_pad_wheel_range, sizeof(work->wheel_range_backup));
    mem_copy_fast(work->wheel_deadzone_backup, g_pad_wheel_deadzone, sizeof(work->wheel_deadzone_backup));
    work->calib_state = OPTION_CALIB_SELECT;
    work->calib_choice = 0;
    work->calib_changed = 0;
    work->next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
    work->stick_x = g_pad_status_raw[work->calib_chan].stickX;
    work->stick_y = g_pad_status_raw[work->calib_chan].stickY;
}

/* The kind of calibration for controller `chan` (a steering wheel or a pad). */
static inline void option_calib_set_kind(u8 chan) {
    switch (pad_get_kind(chan)) {
        case PAD_KIND_WHEEL:
        case PAD_KIND_WHEEL_PEDALS:
        case PAD_KIND_FIXED:
            s_work.calib_kind = OPTION_CALIB_WHEEL;
            break;
        case PAD_KIND_CONTROLLER:
        default:
            s_work.calib_kind = OPTION_CALIB_STICK;
            break;
    }
}

/* Starts the calibration of controller `chan`: a stick starts from a small gate with its current dead
 * zone, a wheel from its current settings. */
static inline void option_calib_load(u8 chan) {
    OptionWork* work = &s_work;

    switch (work->calib_kind) {
        case OPTION_CALIB_STICK:
            memcpy(work->gate, s_calib_gate_initial, sizeof(work->gate));
            work->deadzone[0] = g_pad_deadzone[0][chan][0];
            work->deadzone[1] = g_pad_deadzone[0][chan][1];
            mem_set_fast(work->stick_max, 0, sizeof(work->stick_max));
            mem_set_fast(work->stick_max_gated, 0, sizeof(work->stick_max_gated));
            break;
        case OPTION_CALIB_WHEEL:
            work->wheel_range[0] = g_pad_wheel_range[chan][0];
            work->wheel_range[1] = g_pad_wheel_range[chan][1];
            work->wheel_deadzone[0] = g_pad_wheel_deadzone[chan][0];
            work->wheel_deadzone[1] = g_pad_wheel_deadzone[chan][1];
            break;
    }
}

/* Scene SMD_OPTION_CALIB: the calibration states (OPTION_CALIB_*). */
/* @orig option 0x00003568 */
void option_calib_update(void) {
    OptionWork* work = &s_work;
    const PadButtons* pad;
    u16 pressed;
    u8 chan;
    s8 x;
    u8 deadzone;
    s32 i;

    if (work->next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = work->next_submode;
            work->next_submode = 0;
        }
        return;
    }
    if (work->calib_state != OPTION_CALIB_SELECT && work->calib_state != OPTION_CALIB_LEAVE &&
        work->calib_state != OPTION_CALIB_DISCONNECTED && (g_pad_type[work->calib_chan] & OPTION_PAD_ERROR)) {
        work->calib_state = OPTION_CALIB_DISCONNECTED;
    }

    switch (work->calib_state) {
        case OPTION_CALIB_SELECT:
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                work->calib_choice = 0;
                work->calib_state = OPTION_CALIB_LEAVE;
                break;
            }
            for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
                if (g_pad_buttons[i].pressed & PAD_BUTTON_A) {
                    sound_se_play(OPTION_SE_DECIDE);
                    chan = (u8)i;
                    work->calib_chan = (u8)i;
                    work->calib_state = OPTION_CALIB_ADJUST;
                    option_calib_set_kind(chan);
                    option_calib_load(chan);
                    break;
                }
            }
            break;

        case OPTION_CALIB_LEAVE:
            if (work->calib_changed == 0) {
                work->next_submode = SMD_OPTION_CTRL_MENU;
                fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
                break;
            }
            work->calib_choice = option_cursor_move(work->calib_choice, 0, 1, -1, TRUE);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                work->calib_state = OPTION_CALIB_SELECT;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                switch (work->calib_choice) {
                    case 0: /* save: into the game data */
                        s_settings_dirty = 1;
                        mem_copy_fast(g_save_data.pad_gate, g_pad_gate[0], sizeof(g_save_data.pad_gate));
                        mem_copy_fast(g_save_data.pad_deadzone, g_pad_deadzone[0], sizeof(g_save_data.pad_deadzone));
                        mem_copy_fast(g_save_data.wheel_range, g_pad_wheel_range, sizeof(g_save_data.wheel_range));
                        mem_copy_fast(g_save_data.wheel_deadzone, g_pad_wheel_deadzone,
                                      sizeof(g_save_data.wheel_deadzone));
                        break;
                    case 1: /* do not save: back to the settings of the start */
                        mem_copy_fast(g_pad_gate[0], work->gate_backup, sizeof(work->gate_backup));
                        mem_copy_fast(g_pad_deadzone[0], work->deadzone_backup, sizeof(work->deadzone_backup));
                        mem_copy_fast(g_pad_wheel_range, work->wheel_range_backup, sizeof(work->wheel_range_backup));
                        mem_copy_fast(g_pad_wheel_deadzone, work->wheel_deadzone_backup,
                                      sizeof(work->wheel_deadzone_backup));
                        break;
                }
                if (s_settings_dirty) {
                    work->save_next_submode = SMD_OPTION_CTRL_MENU;
                    work->next_submode = SMD_OPTION_SAVE_WAIT;
                } else {
                    work->next_submode = SMD_OPTION_CTRL_MENU;
                    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
                }
            }
            break;

        case OPTION_CALIB_ADJUST:
            chan = work->calib_chan;
            switch (work->calib_kind) {
                case OPTION_CALIB_STICK:
                    option_calib_track_stick(chan);
                    break;
                case OPTION_CALIB_WHEEL:
                    pad = &g_pad_buttons[chan];
                    x = g_pad_status_raw[chan].stickX;
                    if (pad->pressed & PAD_BUTTON_A) {
                        /* A sets the travel to the side the wheel is turned to */
                        if (abs(x) <= 20) {
                            sound_se_play(OPTION_SE_CANCEL);
                        } else {
                            sound_se_play(OPTION_SE_DECIDE);
                            if (x < 0) {
                                work->wheel_range[1] = (u8)-x;
                            } else {
                                work->wheel_range[0] = (u8)x;
                            }
                        }
                    }
                    /* R / L: the dead zone */
                    deadzone = work->wheel_deadzone[0];
                    if ((pad->stick_repeat & PAD_TRIGGER_R_ANALOG) && deadzone < 20) {
                        deadzone++;
                        sound_se_play(OPTION_SE_ADJUST);
                    } else if ((pad->stick_repeat & PAD_TRIGGER_L_ANALOG) && deadzone > 0) {
                        deadzone--;
                        sound_se_play(OPTION_SE_ADJUST);
                    }
                    work->wheel_deadzone[0] = deadzone;
                    work->wheel_deadzone[1] = deadzone;
                    break;
            }
            pressed = g_pad_buttons[work->calib_chan].pressed;
            if (pressed & PAD_BUTTON_X) {
                sound_se_play(OPTION_SE_DECIDE);
                work->calib_choice = 1;
                work->calib_state = OPTION_CALIB_DEFAULT;
                break;
            }
            if (work->calib_kind == OPTION_CALIB_STICK && (pressed & PAD_BUTTON_A)) {
                sound_se_play(OPTION_SE_DECIDE);
                work->calib_choice = 0;
                work->calib_state = OPTION_CALIB_CONFIRM;
            } else if (work->calib_kind == OPTION_CALIB_WHEEL &&
                       (g_pad_buttons[work->calib_chan].pressed & PAD_BUTTON_B)) {
                sound_se_play(OPTION_SE_DECIDE);
                chan = work->calib_chan;
                if (work->wheel_range[0] == g_pad_wheel_range[chan][0] &&
                    work->wheel_range[1] == g_pad_wheel_range[chan][1] &&
                    work->wheel_deadzone[0] == g_pad_wheel_deadzone[chan][0] &&
                    work->wheel_deadzone[1] == g_pad_wheel_deadzone[chan][1]) {
                    work->calib_state = OPTION_CALIB_SELECT;
                } else {
                    work->calib_choice = 0;
                    work->calib_state = OPTION_CALIB_CONFIRM;
                }
            } else if (work->calib_kind == OPTION_CALIB_STICK &&
                       (g_pad_buttons[work->calib_chan].pressed & PAD_BUTTON_B)) {
                sound_se_play(OPTION_SE_CANCEL);
                work->calib_state = OPTION_CALIB_SELECT;
            }
            work->stick_x = g_pad_status_raw[work->calib_chan].stickX;
            work->stick_y = g_pad_status_raw[work->calib_chan].stickY;
            break;

        case OPTION_CALIB_CONFIRM:
            work->calib_choice = option_cursor_move(work->calib_choice, 0, 1, work->calib_chan, TRUE);
            pressed = g_pad_buttons[work->calib_chan].pressed;
            if (pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                work->calib_state = OPTION_CALIB_ADJUST;
            } else if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                if (work->calib_choice == 0) {
                    chan = work->calib_chan;
                    switch (work->calib_kind) {
                        case OPTION_CALIB_STICK:
                            mem_copy_fast(g_pad_gate[0][chan], work->gate, sizeof(work->gate));
                            g_pad_deadzone[0][chan][0] = work->deadzone[0];
                            g_pad_deadzone[0][chan][1] = work->deadzone[1];
                            break;
                        case OPTION_CALIB_WHEEL:
                            g_pad_wheel_range[chan][0] = work->wheel_range[0];
                            g_pad_wheel_range[chan][1] = work->wheel_range[1];
                            g_pad_wheel_deadzone[chan][0] = work->wheel_deadzone[0];
                            g_pad_wheel_deadzone[chan][1] = work->wheel_deadzone[1];
                            break;
                    }
                    work->calib_changed = 1;
                }
                work->calib_state = OPTION_CALIB_SELECT;
            }
            break;

        case OPTION_CALIB_DISCONNECTED:
            if (g_pad_type[work->calib_chan] & OPTION_PAD_ERROR) {
                if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
                    sound_se_play(OPTION_SE_DECIDE);
                    work->calib_state = OPTION_CALIB_SELECT;
                }
            } else if (g_pad_type[work->calib_chan] == SI_GC_CONTROLLER ||
                       g_pad_type[work->calib_chan] == SI_GC_RECEIVER ||
                       g_pad_type[work->calib_chan] == SI_GC_WAVEBIRD ||
                       g_pad_type[work->calib_chan] == SI_GC_STEERING) {
                /* reconnected */
                sound_se_play(OPTION_SE_DECIDE);
                chan = work->calib_chan;
                work->calib_state = OPTION_CALIB_ADJUST;
                option_calib_set_kind(chan);
                option_calib_load(chan);
            }
            break;

        case OPTION_CALIB_DEFAULT:
            work->calib_choice = option_cursor_move(work->calib_choice, 0, 1, work->calib_chan, TRUE);
            pressed = g_pad_buttons[work->calib_chan].pressed;
            if (pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                work->calib_state = OPTION_CALIB_ADJUST;
            } else if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                if (work->calib_choice == 0) {
                    chan = work->calib_chan;
                    option_calib_set_kind(chan);
                    option_calib_load(chan);
                    option_calib_set_kind(work->calib_chan);
                    switch (work->calib_kind) {
                        case OPTION_CALIB_STICK:
                            work->deadzone[0] = s_calib_deadzone_default[0];
                            work->deadzone[1] = s_calib_deadzone_default[1];
                            break;
                        case OPTION_CALIB_WHEEL:
                            work->wheel_range[0] = s_calib_wheel_range_default[0];
                            work->wheel_range[1] = s_calib_wheel_range_default[1];
                            work->wheel_deadzone[0] = s_calib_wheel_deadzone_default[0];
                            work->wheel_deadzone[1] = s_calib_wheel_deadzone_default[1];
                            break;
                    }
                }
                work->calib_state = OPTION_CALIB_ADJUST;
            }
            break;
    }
}

/* Scene SMD_OPTION_CALIB: end. */
/* @orig option 0x0000406C */
void option_calib_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* The rumble screen: `text` in a window at the top, the four controller ports with ON / OFF in a window,
 * and the cursor (choosing a port: the pulsing bar on the port; switching: a steady bar on the port and
 * a pulsing red one on ON or OFF). */
/* @orig option 0x000040C4 */
void option_rumble_draw_list(u8 cursor, const char* text) {
    char line[0x100];
    f32 text_w;
    f32 width;
    f32 y;
    f32 size;
    const char* state;
    s32 i;
    FontSprite sprite;
    FontSprite sprite_state;
    FontSprite sprite_port;

    font_print_reset();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    font_print_set_align(9);
    option_font_latin_style();
    font_print_set_scale(0.8f, 0.8f);
    text_w = font_get_line_width(text);
    font_print_set_pos(320.0f, 110.0f);
    font_printf("%s", text);
    font_draw_window(NULL, 320.0f, 110.0f, 120.0 + (96.0 + text_w), 48.0 + 24.0f, 0.25f);

    /* Draw the four controller rows and measure the widest line. */
    width = 0.0f;
    font_print_reset();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    font_print_set_align(9);
    option_font_latin_style();
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        y = (f32)(i * 48 + 208);
        font_print_set_pos(320.0f, y);
        if ((s_work.rumble_mask >> i) & 1) {
            state = s_txt_rumble_on[g_language];
        } else {
            state = s_txt_rumble_off[g_language];
        }
        if (g_language != OPTION_LANG_JAPANESE) {
            font_print_set_z(0.205f);
            sprintf(line, s_fmt_port, s_txt_controller[g_language], i + 1, state);
            font_printf("%s", line);
            font_print_set_z(0.105f);
            font_print_set_pos(416.0f, y);
            font_printf("%s", state);
        } else {
            sprintf(line, s_fmt_port_value, s_txt_controller[g_language], i + 1, state);
            font_printf("%s", line);
        }
        text_w = font_get_line_width(line);
        if (text_w > width) {
            width = text_w;
        }
    }

    /* Restart the cursor pulse when the cursor or the rumble state changes. */
    if (s_rumble_last_cursor != cursor || s_rumble_last_state != s_work.rumble_state) {
        s_cursor_anim = 0;
        s_rumble_last_cursor = cursor;
        s_rumble_last_state = s_work.rumble_state;
    }
    /* Switching: the steady bar on the port and the pulsing red bar on ON or OFF. */
    if (s_work.rumble_state == OPTION_RUMBLE_CHANGE) {
        sprite = g_font_sprite_default;
        sprite.id = OPTION_CURSOR_BMP;
        sprite.x = 320.0f;
        sprite.y = (f32)(u32)((cursor * 2 - 3) * 24 + 280);
        sprite.z = 0.15f;
        sprite.scale_x = (width + 78.0) * 0.125;
        sprite.scale_y = 3.5f;
        sprite.flags = OPTION_CURSOR_FLAGS;
        sprite.alpha = 0.6f;
        sprite.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
        sprite_put(&sprite);
        size = ((s_work.rumble_mask >> cursor) & 1) ? 2.0f : 3.0f;
        sprite_state = g_font_sprite_default;
        sprite_state.id = OPTION_CURSOR_BMP;
        sprite_state.x = 320.0 + 24.0 * (5.5 - size);
        sprite_state.y = (f32)(u32)((cursor * 2 - 3) * 24 + 280);
        sprite_state.z = 0.1f;
        sprite_state.scale_x = (24.0f * size) * 0.125;
        sprite_state.scale_y = 3.5f;
        sprite_state.flags = OPTION_SPRITE_LEFT;
        sprite_state.alpha = option_cursor_alpha();
        sprite_state.color = (GXColor){0xFF, 0x00, 0x00, 0x00};
        sprite_put(&sprite_state);
    } else if (s_work.rumble_state == OPTION_RUMBLE_SELECT) {
        /* Choosing a port, only the pulsing bar on the chosen port. */
        sprite_port = g_font_sprite_default;
        sprite_port.id = OPTION_CURSOR_BMP;
        sprite_port.x = 320.0f;
        sprite_port.y = (f32)(u32)((cursor * 2 - 3) * 24 + 280);
        sprite_port.z = 0.15f;
        sprite_port.scale_x = (width + 78.0) * 0.125;
        sprite_port.scale_y = 3.5f;
        sprite_port.flags = OPTION_CURSOR_FLAGS;
        sprite_port.alpha = option_cursor_alpha();
        sprite_port.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
        sprite_put(&sprite_port);
    }
    /* The window around the four rows, sized to the widest line. */
    font_draw_window(NULL, 320.0f, 280.0f, 96.0 + width, 48.0 + 168.0f, 0.25f);
}

/* Display event of SMD_OPTION_RUMBLE. */
/* @orig option 0x0000467C */
void option_rumble_disp(void* arg) {
    const char* title;
    const char* text;
    u32 help;

    (void)arg;
    switch (s_work.rumble_state) {
        case OPTION_RUMBLE_CHANGE:
            title = s_txt_rumble_change[g_language];
            text = s_txt_rumble_change2[g_language];
            help = SEL_HELP_RETURN;
            break;
        case OPTION_RUMBLE_SAVE:
            title = s_txt_menu_help[g_language];
            option_draw_choice(s_work.rumble_choice, s_txt_save_changes[g_language]);
            text = s_txt_rumble_intro[g_language];
            help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
            break;
        default:
            title = s_txt_rumble_select[g_language];
            text = s_txt_rumble_intro[g_language];
            help = SEL_HELP_RETURN | SEL_HELP_ENTER;
            break;
    }
    option_rumble_draw_list(s_work.rumble_cursor, text);
    sel_disp_title(title);
    sel_disp_help(help);
}

/* Scene SMD_OPTION_RUMBLE: start; the rumble runs (main event list) so that switching a port on can
 * shake its controller. */
/* @orig option 0x00004784 */
void option_rumble_init(void) {
    u8 mask = rumble_get_port_mask();

    s_work.rumble_mask_prev = mask;
    s_work.rumble_mask = mask;
    s_work.rumble_cursor = 0;
    s_work.rumble_state = OPTION_RUMBLE_SELECT;
    event_set_list(s_events_main);
    rumble_init();
    s_work.rumble_event = event_add("RumbleMain", rumble_event, NULL, OPTION_EVENT_LEVEL_RUMBLE);
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_rumble_disp", option_rumble_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_RUMBLE: A chooses a port, left switches its rumble on (it shakes), right off; B goes
 * back, asking whether to save a changed mask. */
/* @orig option 0x00004834 */
void option_rumble_update(void) {
    const PadButtons* pad;
    BOOL turned_on = FALSE;

    /* A scene change is pending: switch to it once no fade is running. */
    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    switch (s_work.rumble_state) {
        /* Choose a port; B leaves, asking "Save changes?" if the mask differs from the game data's. */
        case OPTION_RUMBLE_SELECT:
            s_work.rumble_cursor = option_cursor_move(s_work.rumble_cursor, 0, 3, -1, FALSE);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                s_work.rumble_state = OPTION_RUMBLE_CHANGE;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                if (s_work.rumble_mask == g_save_data.rumble_mask) {
                    rumble_set_port_mask(s_work.rumble_mask_prev);
                    s_work.next_submode = SMD_OPTION_CTRL_MENU;
                    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
                } else {
                    s_work.rumble_state = OPTION_RUMBLE_SAVE;
                    s_work.rumble_choice = 0;
                }
            }
            break;

        /* Left switches the chosen port's rumble on (turning it on shakes the controller), right off;
         * B goes back to choosing a port. */
        case OPTION_RUMBLE_CHANGE:
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                s_work.rumble_state = OPTION_RUMBLE_SELECT;
                break;
            }
            pad = &g_pad_buttons[0];
            /* 0x80000000u >> (31 - cursor) is 1 << cursor: the bit of the chosen port. */
            if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
                s_work.rumble_mask &= ~(0x80000000u >> (31 - s_work.rumble_cursor));
                sound_se_play(OPTION_SE_CURSOR);
            } else if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
                sound_se_play(OPTION_SE_CURSOR);
                turned_on = ((s_work.rumble_mask >> s_work.rumble_cursor) & 1) == 0;
                s_work.rumble_mask |= 0x80000000u >> (31 - s_work.rumble_cursor);
            }
            rumble_set_port_mask(s_work.rumble_mask);
            if (turned_on) {
                rumble_request(s_work.rumble_cursor, 1, 18);
                wheel_ffb_shake(s_work.rumble_cursor);
            }
            break;

        /* "Save changes?": yes stores the mask in the game data and leaves through SMD_OPTION_SAVE_WAIT;
         * no puts the previous port mask back and leaves; B goes back to choosing a port. */
        case OPTION_RUMBLE_SAVE:
            s_work.rumble_choice = option_cursor_move(s_work.rumble_choice, 0, 1, -1, TRUE);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                s_work.rumble_state = OPTION_RUMBLE_SELECT;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                if (s_work.rumble_choice == 0) {
                    g_save_data.rumble_mask = s_work.rumble_mask;
                    s_settings_dirty = 1;
                    s_work.save_next_submode = SMD_OPTION_CTRL_MENU;
                    s_work.next_submode = SMD_OPTION_SAVE_WAIT;
                } else {
                    rumble_set_port_mask(s_work.rumble_mask_prev);
                    s_work.next_submode = SMD_OPTION_CTRL_MENU;
                    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
                }
            }
            break;
    }
}

/* Scene SMD_OPTION_RUMBLE: end. */
/* @orig option 0x00004B10 */
void option_rumble_exit(void) {
    rumble_disable();
    event_set_list(s_events_main);
    event_kill(s_work.rumble_event);
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* The assignment of a kind of controller (pad_get_kind) in a set: wheels have their own, everything
 * else uses the controller's. */
static inline PadConfig* option_pcust_kind_config(PadConfigSet* set, s32 kind) {
    switch (kind) {
        case PAD_KIND_WHEEL:
            return &set->wheel;
        case PAD_KIND_WHEEL_PEDALS:
            return &set->wheel_pedals;
        case PAD_KIND_CONTROLLER:
        default:
            return &set->pad;
    }
}

/* The same as an index (OPTION_PCUST_SET_*; the input masks). */
static inline s32 option_pcust_kind_index(s32 kind) {
    switch (kind) {
        case PAD_KIND_WHEEL:
            return OPTION_PCUST_SET_WHEEL;
        case PAD_KIND_WHEEL_PEDALS:
            return OPTION_PCUST_SET_WHEEL_PEDALS;
        case PAD_KIND_CONTROLLER:
        default:
            return OPTION_PCUST_SET_PAD;
    }
}

/* 1 << bit as the console's slw computes it (0 for shifts of 32..63, e.g. bit -1). */
static inline u32 option_pcust_bit_mask(s32 bit) { return (bit & 0x20) ? 0 : (1u << (bit & 0x1F)); }

/* Whether bit `bit` of mask is set (the rotate-and-mask the console uses, bit taken modulo 32). */
static inline BOOL option_pcust_bit_test(u32 mask, s32 bit) { return (mask >> (bit & 0x1F)) & 1; }

/* The input of `control` (0..8: steer .. action_y) in the edited assignment of controller kind `kind`:
 * the index of its highest bit (-1: none). */
/* @orig option 0x00004B74 */
s32 option_pcust_get_bit(s32 kind, s32 control) {
    const PadConfig* config = option_pcust_kind_config(&s_pcust.config, kind);
    /* port: the original leaves the control number in the value register for other controls */
    u32 value = (u32)control;

    switch (control) {
        case 0:
            value = config->steer;
            break;
        case 1:
            value = config->strafe;
            break;
        case 2:
            value = config->pitch;
            break;
        case 3:
            value = config->dir;
            break;
        case 4:
            value = config->accel;
            break;
        case 5:
            value = config->brake;
            break;
        case 6:
            value = config->action_x;
            break;
        case 7:
            value = config->action_z;
            break;
        case 8:
            value = config->action_y;
            break;
    }
    return 31 - ppc_cntlzw(value);
}

/* Assigns the input `bit` (1 << bit) to `control` in the edited assignment of controller kind `kind`. */
/* @orig option 0x00004CB8 */
void option_pcust_set_bit(s32 kind, s32 control, s32 bit) {
    u32 value = option_pcust_bit_mask(bit);
    PadConfig* config = option_pcust_kind_config(&s_pcust.config, kind);

    switch (control) {
        case 0:
            config->steer = (u16)value;
            break;
        case 1:
            config->strafe = (u16)value;
            break;
        case 2:
            config->pitch = (u16)value;
            break;
        case 3:
            config->dir = (u16)value;
            break;
        case 4:
            config->accel = value;
            break;
        case 5:
            config->brake = value;
            break;
        case 6:
            config->action_x = value;
            break;
        case 7:
            config->action_z = value;
            break;
        case 8:
            config->action_y = value;
            break;
    }
}

/* The sprite of a highlighted part placed on the controller picture (140, 144; scale 1.40625). */
static inline void option_pcust_place_pad(FontSprite* sprite) {
    sprite->x = 140.0 + 1.40625 * sprite->x;
    sprite->y = 144.0 + 1.40625 * sprite->y;
    sprite->scale_y = 1.40625 * sprite->scale_x;
    sprite->scale_x = sprite->scale_y;
}

/* The same on the steering wheel picture (alone at 192, 142; with pedals at 87.125, 173, scale 0.85). */
static inline void option_pcust_place_wheel(FontSprite* sprite, u8 kind) {
    if (kind == PAD_KIND_WHEEL) {
        sprite->x = 192.0 + sprite->x;
        sprite->y = 142.0 + sprite->y;
        sprite->scale_y = sprite->scale_x;
    } else {
        sprite->x = 87.125 + 0.85 * sprite->x;
        sprite->y = 173.0 + 0.85 * sprite->y;
        sprite->scale_y = 0.85 * sprite->scale_x;
        sprite->scale_x = sprite->scale_y;
    }
}

/* Sets the bitmap and position of a highlight sprite. */
static inline void option_pcust_part(FontSprite* sprite, u32 id, f32 x, f32 y) {
    sprite->id = id;
    sprite->x = x;
    sprite->y = y;
}

/* The customize screen: the controller port and kind, the nine controls with their inputs, the AX
 * controls switch (with its explanation when on) and "Default Settings", the cursor bar, and the picture
 * of the controller (or wheel) with the part of the chosen control's input highlighted. */
/* @orig option 0x00004DF8 */
void option_pcust_draw(void) {
    OptionPcustWork* pcust = &s_pcust;
    GXColor bg = {0xFF, 0xFF, 0xFF, 0xA0};
    char text[0x100];
    u8 kind;
    u32 i;
    s32 bit;
    s32 sel;
    u8 off;
    f32 y;
    BOOL shown;
    const char* name;
    FontSprite sprite;

    font_draw_window(&bg, 320.0f, 274.0f, 573.0f, 271.0f, 0.15f);
    kind = pad_get_kind(pcust->chan);
    font_print_reset();
    font_print_set_scale(0.833333313f, 0.833333313f);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    option_font_latin_style();
    sprintf(text, s_fmt_port_value, s_txt_controller_socket[g_language], pcust->chan + 1,
            s_txt_kind_names[kind][g_language]);
    font_draw_title_window(NULL, text, 320.0f, 100.0f, 0.05f, 48.0f, 0.833333313f);

    font_print_reset();
    if (g_language != OPTION_LANG_JAPANESE) {
        font_print_set_scale(0.7f, 0.833333313f);
    } else {
        font_print_set_scale(0.833333313f, 0.833333313f);
    }
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    if (pcust->anim_cursor != pcust->cursor) {
        pcust->anim_cursor = pcust->cursor;
        s_cursor_anim = 0;
    }

    /* the cursor bar */
    if ((u8)(pcust->state - OPTION_PCUST_MENU) <= OPTION_PCUST_AX - OPTION_PCUST_MENU ||
        pcust->state == OPTION_PCUST_DEFAULT) {
        if (pcust->cursor < OPTION_PCUST_CONTROL_NUM) {
            y = 160.0 + 20.0 * (0.5 + pcust->cursor);
        } else {
            y = 10.0 + (160.0 + 20.0 * (0.5 + pcust->cursor));
        }
        sprite = g_font_sprite_default;
        sprite.id = OPTION_CURSOR_BMP;
        sprite.x = 320.0f;
        sprite.y = y;
        sprite.z = 0.1f;
        sprite.scale_x = (500.0f + 64.999998450279236) * 0.125;
        sprite.scale_y = 2.91666651f;
        sprite.flags = OPTION_CURSOR_FLAGS;
        if (pcust->state == OPTION_PCUST_MENU) {
            sprite.alpha = option_cursor_alpha();
        } else {
            sprite.alpha = 0.6f;
        }
        sprite.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
        sprite_put(&sprite);
    }

    /* the rows */
    font_print_set_pos(62.0f, 160.0f);
    option_font_latin_style();
    for (i = 0; i < OPTION_PCUST_ROW_DEFAULT + 1; i++) {
        if (i < OPTION_PCUST_CONTROL_NUM) {
            bit = option_pcust_get_bit(kind, i);
            if (bit < 0) {
                name = ""; /* port: no input bit (never in valid assignments; the original reads before the table) */
            } else if (i < OPTION_PCUST_FIRST_BUTTON) {
                name = (kind == PAD_KIND_CONTROLLER) ? s_txt_axis_names_pad[bit][g_language]
                                                     : s_txt_axis_names_wheel[bit][g_language];
            } else {
                name = (kind == PAD_KIND_CONTROLLER) ? s_txt_button_names_pad[bit][g_language]
                                                     : s_txt_button_names_wheel[bit][g_language];
            }
            if (pcust->state == OPTION_PCUST_CHANGE && pcust->cursor == i) {
                font_print_set_vertex_param(3.0f);
                font_print_set_color((GXColor){0xD0, 0x80, 0x80, 0x00});
            }
            if (g_language == OPTION_LANG_JAPANESE) {
                font_printf("%s%s\n", s_txt_pcust_controls[i][g_language], name);
            } else {
                font_printf("%s", s_txt_pcust_controls[i][g_language], name);
                font_print_set_pos((f32)(s_pcust_rows[i].x - 43), (f32)s_pcust_rows[i].y);
                font_printf("%s", s_pcust_rows[i].dots);
                font_print_set_scale(0.7f, 0.833333313f);
                font_printf("%s\n", name);
                font_print_set_scale(0.7f, 0.833333313f);
                font_print_set_pos(62.0f, (f32)((i + 1) * 20 + 160));
                font_print_set_z(0.05f);
            }
            if (pcust->state == OPTION_PCUST_CHANGE && pcust->cursor == i) {
                font_print_set_vertex_param(5.0f);
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            }
        } else if (i == OPTION_PCUST_ROW_AX) {
            /* off: 0 shows ON, 1 OFF (always OFF for a controller) */
            if (kind == PAD_KIND_CONTROLLER) {
                off = 1;
            } else if (pcust->state == OPTION_PCUST_AX) {
                off = pcust->choice;
            } else {
                off = (u8)(1 - pcust->ax_controls);
            }
            font_print_set_pos(62.0f, 350.0f);
            option_font_latin_style();
            if (kind == PAD_KIND_CONTROLLER) {
                font_print_set_color((GXColor){0x80, 0x80, 0x80, 0x00});
            } else if (pcust->state == OPTION_PCUST_AX && pcust->cursor == i) {
                font_print_set_vertex_param(3.0f);
                font_print_set_color((GXColor){0xD0, 0x80, 0x80, 0x00});
            }
            font_printf(
                "%s\x81"
                "c%s",
                s_txt_ax_controls[g_language], s_txt_on_off[off][g_language]);
            if (kind == PAD_KIND_CONTROLLER || (pcust->state == OPTION_PCUST_AX && pcust->cursor == i)) {
                font_print_set_vertex_param(5.0f);
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            }
            if (off == 0) {
                font_print_save_state();
                font_print_set_pos(248.0f, 350.0f);
                if (g_language != OPTION_LANG_JAPANESE) {
                    font_print_set_scale(0.58f, 0.55f);
                } else {
                    font_print_set_scale(0.636666656f, 0.833333313f);
                }
                font_print_set_z(0.005f);
                font_print(s_txt_attack_help[g_language]);
                font_draw_window(NULL, 434.0f, 377.0f, 400.0f, 75.0f, 0.025f);
                font_print_restore_state();
            }
        } else if (i == OPTION_PCUST_ROW_DEFAULT) {
            font_print_set_pos(62.0f, 370.0f);
            if (pcust->state == OPTION_PCUST_DEFAULT && pcust->cursor == i) {
                font_print_set_vertex_param(3.0f);
                font_print_set_color((GXColor){0xD0, 0x80, 0x80, 0x00});
            }
            font_print(s_txt_default_settings[g_language]);
            if (pcust->state == OPTION_PCUST_DEFAULT && pcust->cursor == i) {
                font_print_set_vertex_param(5.0f);
                font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
            }
        }
    }

    /* the picture: sel = 31 - the input bit of the chosen control.
     * port: for the rows that are not controls the original reads an uninitialized register here; no
     * input (sel 32) highlights nothing. */
    sel = 31 - ((pcust->cursor < OPTION_PCUST_CONTROL_NUM) ? option_pcust_get_bit(kind, pcust->cursor) : -1);
    sprite = g_font_sprite_default;
    if (kind != PAD_KIND_WHEEL && kind != PAD_KIND_WHEEL_PEDALS) {
        GXColor pulse_a = {0x00, 0xFF, 0xFF, 0x00};
        GXColor pulse_b = {0x00, 0x80, 0x80, 0x00};

        sprite.id = OPTION_BMP_PAD;
        sprite.x = 140.0f;
        sprite.y = 144.0f;
        sprite.z = 0.35f;
        sprite.scale_y = 1.40625f;
        sprite.scale_x = 1.40625f;
        sprite_put(&sprite);
        sprite.flags = OPTION_CURSOR_FLAGS;
        sprite.scale_x = 1.0f;
        sprite.z = 0.3f;
        shown = TRUE;
        sprite.color = color_pulse(&pulse_a, &pulse_b, s_cursor_anim, 1.0f);
        if (pcust->cursor < OPTION_PCUST_FIRST_BUTTON) {
            /* axes: the part, then a second part for pairs and triggers */
            switch (sel) {
                case 28: /* Y / X */
                    option_pcust_part(&sprite, 0x9008, 231.0f, 67.0f);
                    break;
                case 29: /* B / A */
                    option_pcust_part(&sprite, 0x9005, 176.0f, 88.0f);
                    sprite.scale_x = 0.6f;
                    break;
                case 30: /* control pad */
                case 31:
                    option_pcust_part(&sprite, 0x9006, 89.0f, 127.0f);
                    break;
                case 26: /* control stick */
                case 27:
                    option_pcust_part(&sprite, 0x9005, 55.0f, 76.0f);
                    break;
                case 24: /* C stick */
                case 25:
                    option_pcust_part(&sprite, 0x9005, 168.0f, 126.0f);
                    break;
                case 23: /* L / R */
                    option_pcust_part(&sprite, 0x9007, 47.0f, 24.0f);
                    break;
                default:
                    shown = FALSE;
                    break;
            }
            if (shown) {
                option_pcust_place_pad(&sprite);
                sprite_put(&sprite);
            }
            sprite.scale_x = 1.0f;
            sprite.flags = OPTION_CURSOR_FLAGS;
            shown = TRUE;
            switch (sel) {
                case 28:
                    option_pcust_part(&sprite, 0x9009, 197.0f, 48.0f);
                    break;
                case 29:
                    option_pcust_part(&sprite, 0x9005, 204.0f, 74.0f);
                    break;
                case 23:
                    option_pcust_part(&sprite, 0x9007, 211.0f, 24.0f);
                    sprite.flags |= SPRITE_FLAG_FLIP_U;
                    break;
                default:
                    shown = FALSE;
                    break;
            }
            if (shown) {
                option_pcust_place_pad(&sprite);
                sprite_put(&sprite);
            }
            return;
        }
        /* buttons */
        switch (sel) {
            case 10: /* R (analog) */
                option_pcust_part(&sprite, 0x9007, 211.0f, 24.0f);
                sprite.flags |= SPRITE_FLAG_FLIP_U;
                break;
            case 11: /* L (analog) */
                option_pcust_part(&sprite, 0x9007, 47.0f, 24.0f);
                break;
            case 12: /* C stick directions */
            case 13:
            case 14:
            case 15:
                option_pcust_part(&sprite, 0x9005, 168.0f, 126.0f);
                break;
            case 16: /* control stick directions */
            case 17:
            case 18:
            case 19:
                option_pcust_part(&sprite, 0x9005, 55.0f, 76.0f);
                break;
            case 20: /* Y */
                option_pcust_part(&sprite, 0x9009, 197.0f, 48.0f);
                break;
            case 21: /* X */
                option_pcust_part(&sprite, 0x9008, 231.0f, 67.0f);
                break;
            case 22: /* B */
                option_pcust_part(&sprite, 0x9005, 176.0f, 88.0f);
                sprite.scale_x = 0.6f;
                break;
            case 23: /* A */
                option_pcust_part(&sprite, 0x9005, 204.0f, 74.0f);
                break;
            case 27: /* Z */
                option_pcust_part(&sprite, 0x900A, 211.0f, 26.0f);
                break;
            case 28: /* control pad */
            case 29:
            case 30:
            case 31:
                option_pcust_part(&sprite, 0x9006, 89.0f, 127.0f);
                break;
            default:
                shown = FALSE;
                break;
        }
        if (shown) {
            option_pcust_place_pad(&sprite);
            sprite_put(&sprite);
        }
        return;
    }

    /* steering wheel (and pedals) */
    {
        GXColor pulse_a = {0x00, 0xFF, 0xFF, 0x00};
        GXColor pulse_b = {0x00, 0x80, 0x80, 0x00};

        if (kind == PAD_KIND_WHEEL) {
            sprite.id = OPTION_BMP_WHEEL;
            sprite.x = 192.0f;
            sprite.y = 142.0f;
            sprite.z = 0.35f;
            sprite_put(&sprite);
        } else {
            sprite.id = OPTION_BMP_WHEEL;
            sprite.x = 87.125f;
            sprite.y = 173.0f;
            sprite.z = 0.35f;
            sprite.scale_y = 0.85f;
            sprite.scale_x = 0.85f;
            sprite_put(&sprite);
            sprite.id = OPTION_BMP_PEDALS;
            sprite.x = 328.515015f;
            sprite.y = 173.0f;
            sprite.z = 0.35f;
            sprite.scale_y = 0.85f;
            sprite.scale_x = 0.85f;
            sprite_put(&sprite);
        }
        sprite.scale_x = 1.0f;
        sprite.flags = OPTION_CURSOR_FLAGS;
        sprite.z = 0.3f;
        shown = TRUE;
        sprite.color = color_pulse(&pulse_a, &pulse_b, s_cursor_anim, 1.0f);
    }
    if (pcust->cursor < OPTION_PCUST_FIRST_BUTTON) {
        switch (sel) {
            case 28: /* Y / X */
                option_pcust_part(&sprite, 0x900F, 189.0f, 108.0f);
                break;
            case 30: /* control pad */
            case 31:
                option_pcust_part(&sprite, 0x900D, 59.0f, 134.0f);
                break;
            case 29: /* B / A */
                option_pcust_part(&sprite, 0x900B, 194.0f, 141.0f);
                sprite.scale_x = 0.6f;
                break;
            case 23: /* L / R */
                option_pcust_part(&sprite, 0x900E, 60.0f, 135.0f);
                break;
            case 27: /* the wheel */
                option_pcust_part(&sprite, 0x900C, 128.0f, 128.0f);
                sprite.flags = OPTION_SPRITE_RIGHT;
                break;
            default:
                shown = FALSE;
                break;
        }
        if (shown) {
            option_pcust_place_wheel(&sprite, kind);
            sprite_put(&sprite);
        }
        sprite.scale_x = 1.0f;
        sprite.flags = OPTION_CURSOR_FLAGS;
        shown = TRUE;
        switch (sel) {
            case 27:
                option_pcust_part(&sprite, 0x900C, 128.0f, 128.0f);
                sprite.flags = SPRITE_FLAG_FLIP_U | OPTION_SPRITE_LEFT;
                break;
            case 29:
                option_pcust_part(&sprite, 0x900B, 189.0f, 123.0f);
                break;
            case 28:
                option_pcust_part(&sprite, 0x900F, 174.0f, 128.0f);
                sprite.rot_z = -0x4000;
                break;
            case 23:
                option_pcust_part(&sprite, 0x900E, 196.0f, 135.0f);
                sprite.flags |= SPRITE_FLAG_FLIP_U;
                break;
            default:
                shown = FALSE;
                break;
        }
        if (shown) {
            option_pcust_place_wheel(&sprite, kind);
            sprite_put(&sprite);
        }
    } else {
        switch (sel) {
            case 10: /* R (analog) */
                option_pcust_part(&sprite, 0x900E, 196.0f, 135.0f);
                sprite.flags |= SPRITE_FLAG_FLIP_U;
                break;
            case 11: /* L (analog) */
                option_pcust_part(&sprite, 0x900E, 60.0f, 135.0f);
                break;
            case 18: /* wheel right */
                option_pcust_part(&sprite, 0x900C, 128.0f, 128.0f);
                sprite.flags = SPRITE_FLAG_FLIP_U | OPTION_SPRITE_LEFT;
                break;
            case 19: /* wheel left */
                option_pcust_part(&sprite, 0x900C, 128.0f, 128.0f);
                sprite.flags = OPTION_SPRITE_RIGHT;
                break;
            case 20: /* Y */
                option_pcust_part(&sprite, 0x900F, 174.0f, 128.0f);
                sprite.rot_z = -0x4000;
                break;
            case 21: /* X */
                option_pcust_part(&sprite, 0x900F, 189.0f, 108.0f);
                break;
            case 22: /* B */
                option_pcust_part(&sprite, 0x900B, 194.0f, 141.0f);
                sprite.scale_x = 0.6f;
                break;
            case 23: /* A */
                option_pcust_part(&sprite, 0x900B, 189.0f, 123.0f);
                break;
            case 27: /* Z */
                option_pcust_part(&sprite, 0x900B, 63.0f, 111.0f);
                sprite.scale_x = 0.55f;
                break;
            case 28: /* control pad */
            case 29:
            case 30:
            case 31:
                option_pcust_part(&sprite, 0x900D, 59.0f, 134.0f);
                break;
            default:
                shown = FALSE;
                break;
        }
        if (shown) {
            option_pcust_place_wheel(&sprite, kind);
            sprite_put(&sprite);
        }
    }
    if (kind != PAD_KIND_WHEEL) {
        /* the pedals */
        sprite.flags = OPTION_CURSOR_FLAGS;
        sprite.scale_y = 0.85f;
        sprite.scale_x = 0.85f;
        if (pcust->cursor < OPTION_PCUST_FIRST_BUTTON) {
            if (sel == 22) { /* both pedals as an axis */
                option_pcust_part(&sprite, 0x9011, 479.815002f, 233.350006f);
                sprite_put(&sprite);
                option_pcust_part(&sprite, 0x9010, 394.815002f, 226.550003f);
                sprite_put(&sprite);
            }
        } else if (sel == 9) { /* accelerator */
            option_pcust_part(&sprite, 0x9011, 479.815002f, 233.350006f);
            sprite_put(&sprite);
        } else if (sel == 8) { /* brake */
            option_pcust_part(&sprite, 0x9010, 394.815002f, 226.550003f);
            sprite_put(&sprite);
        }
    }
}

/* Display event of SMD_OPTION_PCUST. */
/* @orig option 0x000063D4 */
void option_pcust_disp(void* arg) {
    OptionPcustWork* pcust = &s_pcust;
    const char* title = s_txt_wait[g_language];
    u32 help = SEL_HELP_RETURN;
    char text[0x200];

    (void)arg;
    font_print_reset();
    font_print_set_align(1);
    option_font_latin_style();
    switch (pcust->state) {
        /* Waiting for A on any controller (B leaves): the intro text. */
        case OPTION_PCUST_SELECT:
            help = SEL_HELP_RETURN | SEL_HELP_ENTER;
            title = s_txt_calib_select[g_language];
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(5.0f);
            font_draw_title_window(NULL, s_txt_pcust_intro[g_language], 320.0f, 240.0f, 0.05f, 48.0f, 0.8f);
            break;
        /* Leaving: "Save changes?" only if something was changed, else only the wait title. */
        case OPTION_PCUST_LEAVE:
            if (pcust->changed == 0) {
                help = 0;
                title = s_txt_wait[g_language];
            } else {
                help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
                title = s_txt_menu_help[g_language];
                option_draw_choice(pcust->choice & 1, s_txt_save_changes[g_language]);
            }
            break;
        /* Choosing a row of the customize screen. */
        case OPTION_PCUST_MENU:
            help = SEL_HELP_RETURN | SEL_HELP_ENTER;
            title = s_txt_menu_help[g_language];
            option_pcust_draw();
            break;
        /* Left / right change the chosen control's input or switch the AX controls. */
        case OPTION_PCUST_CHANGE:
        case OPTION_PCUST_AX:
            help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
            title = s_txt_pcust_change[g_language];
            option_pcust_draw();
            break;
        case OPTION_PCUST_DEFAULT:
            help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
            title = s_txt_menu_help[g_language];
            option_draw_choice(pcust->choice, s_txt_return_default[g_language]);
            option_pcust_draw();
            break;
        case OPTION_PCUST_CONFIRM:
            help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
            title = s_txt_menu_help[g_language];
            option_draw_choice(pcust->choice, s_txt_is_this_ok[g_language]);
            option_pcust_draw();
            break;
        /* The controller was pulled out: only the message with its port number, no title or help. */
        case OPTION_PCUST_DISCONNECTED: {
            u8 chan = pcust->chan;

            title = "";
            help = 0;
            font_print_reset();
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(5.0f);
            option_font_latin_style();
            sprintf(text, s_txt_disconnected[g_language], chan + 1);
            font_draw_title_window(NULL, text, 320.0f, 240.0f, 0.05f, 48.0f, 0.8f);
            break;
        }
    }
    sel_disp_title(title);
    sel_disp_help(help);
}

/* Scene SMD_OPTION_PCUST: start; keeps the assignments to restore them if they are not saved. */
/* @orig option 0x00006678 */
void option_pcust_init(void) {
    OptionPcustWork* pcust = &s_pcust;

    event_set_list(s_events_disp);
    s_disp_event = event_add("option_pcust_disp", option_pcust_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    mem_copy_fast(pcust->config_backup, g_pad_config, sizeof(pcust->config_backup));
    memcpy(pcust->ax_controls_backup, g_pad_ax_controls, sizeof(pcust->ax_controls_backup));
    pcust->state = OPTION_PCUST_SELECT;
    pcust->next_state = OPTION_PCUST_NO_STATE;
    pcust->chan = 0;
    pcust->changed = 0;
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Left / right switch OptionPcustWork.choice between 0 (left: yes / ON) and 1 (the AX switch and the
 * default settings question). */
static inline void option_pcust_choose(OptionPcustWork* pcust) {
    const PadButtons* pad = &g_pad_buttons[pcust->chan];

    if (((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) && pcust->choice == 1) {
        pcust->choice = 0;
        sound_se_play(OPTION_SE_CURSOR);
    } else if (((g_pad_buttons[pcust->chan].repeat & PAD_BUTTON_RIGHT) ||
                (g_pad_buttons[pcust->chan].stick_repeat & PAD_STICK_RIGHT)) &&
               pcust->choice == 0) {
        pcust->choice = 1;
        sound_se_play(OPTION_SE_CURSOR);
    }
}

/* Scene SMD_OPTION_PCUST: the customize states (OPTION_PCUST_*); a state change takes effect at the start
 * of the next update (next_state). */
/* @orig option 0x00006720 */
void option_pcust_update(void) {
    OptionPcustWork* pcust = &s_pcust;
    const PadButtons* pad;
    u16 pressed;
    u8 prev_cursor;
    u8 chan;
    u8 kind;
    s32 index;
    s32 bit;
    s32 i;

    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    if (pcust->next_state != OPTION_PCUST_NO_STATE) {
        pcust->state = pcust->next_state;
        pcust->next_state = OPTION_PCUST_NO_STATE;
    }

    switch (pcust->state) {
        case OPTION_PCUST_SELECT:
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                pcust->choice = 0;
                pcust->next_state = OPTION_PCUST_LEAVE;
                break;
            }
            for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
                if (g_pad_buttons[i].pressed & PAD_BUTTON_A) {
                    sound_se_play(OPTION_SE_DECIDE);
                    chan = (u8)i;
                    pcust->cursor = 0;
                    pcust->chan = (u8)i;
                    pcust->next_state = OPTION_PCUST_MENU;
                    mem_copy_fast(&pcust->config, &g_pad_config[chan], sizeof(pcust->config));
                    pcust->ax_controls = g_pad_ax_controls[chan];
                    break;
                }
            }
            break;

        case OPTION_PCUST_LEAVE:
            if (pcust->changed == 0) {
                s_work.next_submode = SMD_OPTION_CTRL_MENU;
                fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
                break;
            }
            pcust->choice = option_cursor_move(pcust->choice, 0, 1, -1, TRUE);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                pcust->next_state = OPTION_PCUST_SELECT;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                switch (pcust->choice) {
                    case 0: /* save: into the game data */
                        s_settings_dirty = 1;
                        mem_copy_fast(g_save_data.pad_config, g_pad_config, sizeof(g_save_data.pad_config));
                        memcpy(g_save_data.ax_controls, g_pad_ax_controls, sizeof(g_save_data.ax_controls));
                        break;
                    case 1: /* do not save: back to the assignments of the start */
                        pcust->changed = 0;
                        mem_copy_fast(g_pad_config, pcust->config_backup, sizeof(pcust->config_backup));
                        memcpy(g_pad_ax_controls, pcust->ax_controls_backup, sizeof(pcust->ax_controls_backup));
                        break;
                }
                if (s_settings_dirty) {
                    s_work.save_next_submode = SMD_OPTION_CTRL_MENU;
                    s_work.next_submode = SMD_OPTION_SAVE_WAIT;
                } else {
                    s_work.next_submode = SMD_OPTION_CTRL_MENU;
                    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
                }
            }
            break;

        case OPTION_PCUST_MENU:
            chan = pcust->chan;
            if (g_pad_type[chan] & OPTION_PAD_ERROR) {
                pcust->next_state = OPTION_PCUST_DISCONNECTED;
                break;
            }
            prev_cursor = pcust->cursor;
            pcust->cursor = option_cursor_move(prev_cursor, 0, OPTION_PCUST_ROW_DEFAULT, chan, FALSE);
            if (pcust->cursor == OPTION_PCUST_ROW_AX && pad_get_kind(pcust->chan) == PAD_KIND_CONTROLLER) {
                /* the AX controls are not offered for a controller: skip the row */
                if (prev_cursor > pcust->cursor) {
                    pcust->cursor--;
                } else {
                    pcust->cursor++;
                }
            }
            pressed = g_pad_buttons[pcust->chan].pressed;
            if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                if (pcust->cursor == OPTION_PCUST_ROW_DEFAULT) {
                    pcust->choice = 1;
                    pcust->next_state = OPTION_PCUST_DEFAULT;
                } else if (pcust->cursor == OPTION_PCUST_ROW_AX) {
                    pcust->next_state = OPTION_PCUST_AX;
                    pcust->choice = (u8)(1 - pcust->ax_controls);
                } else {
                    kind = pad_get_kind(pcust->chan);
                    pcust->kind = kind;
                    bit = option_pcust_get_bit(kind, pcust->cursor);
                    pcust->next_state = OPTION_PCUST_CHANGE;
                    pcust->bit = bit;
                }
            } else if (pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                if (memcmp(&pcust->config, &g_pad_config[pcust->chan], sizeof(pcust->config)) == 0 &&
                    pcust->ax_controls == g_pad_ax_controls[pcust->chan]) {
                    pcust->next_state = OPTION_PCUST_SELECT;
                } else {
                    pcust->choice = 0;
                    pcust->next_state = OPTION_PCUST_CONFIRM;
                }
            }
            break;

        case OPTION_PCUST_CHANGE:
            if (g_pad_type[pcust->chan] & OPTION_PAD_ERROR) {
                /* disconnected: the control keeps its input */
                if (pcust->cursor != OPTION_PCUST_ROW_DEFAULT && pcust->cursor != OPTION_PCUST_ROW_AX) {
                    option_pcust_set_bit(pcust->kind, pcust->cursor, pcust->bit);
                }
                pcust->next_state = OPTION_PCUST_DISCONNECTED;
                break;
            }
            kind = pad_get_kind(pcust->chan);
            bit = option_pcust_get_bit(kind, pcust->cursor);
            pad = &g_pad_buttons[pcust->chan];
            if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
                /* the previous input the controller offers */
                index = option_pcust_kind_index(kind);
                sound_se_play(OPTION_SE_ADJUST);
                if (pcust->cursor < OPTION_PCUST_FIRST_BUTTON) {
                    u16 mask = s_pcust_axis_masks[index];

                    do {
                        bit = (bit == 0) ? 15 : bit - 1;
                    } while (!option_pcust_bit_test(mask, bit));
                    s_pcust_axis_masks[index] = mask;
                } else {
                    u32 mask = s_pcust_button_masks[index];

                    do {
                        bit = (bit == 0) ? 31 : bit - 1;
                    } while (!option_pcust_bit_test(mask, bit));
                    s_pcust_button_masks[index] = mask;
                }
                option_pcust_set_bit(kind, pcust->cursor, bit);
            } else if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
                /* the next one */
                index = option_pcust_kind_index(kind);
                sound_se_play(OPTION_SE_ADJUST);
                if (pcust->cursor < OPTION_PCUST_FIRST_BUTTON) {
                    u16 mask = s_pcust_axis_masks[index];

                    do {
                        bit = (bit == 15) ? 0 : bit + 1;
                    } while (!option_pcust_bit_test(mask, bit));
                    s_pcust_axis_masks[index] = mask;
                } else {
                    u32 mask = s_pcust_button_masks[index];

                    do {
                        bit = (bit == 31) ? 0 : bit + 1;
                    } while (!option_pcust_bit_test(mask, bit));
                    s_pcust_button_masks[index] = mask;
                }
                option_pcust_set_bit(kind, pcust->cursor, bit);
            }
            pressed = g_pad_buttons[pcust->chan].pressed;
            if (pressed & PAD_BUTTON_B) {
                /* back to the input it had */
                sound_se_play(OPTION_SE_CANCEL);
                option_pcust_set_bit(kind, pcust->cursor, pcust->bit);
                pcust->next_state = OPTION_PCUST_MENU;
            } else if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                pcust->next_state = OPTION_PCUST_MENU;
            }
            break;

        case OPTION_PCUST_AX:
            if (g_pad_type[pcust->chan] & OPTION_PAD_ERROR) {
                pcust->next_state = OPTION_PCUST_DISCONNECTED;
                break;
            }
            option_pcust_choose(pcust);
            pressed = g_pad_buttons[pcust->chan].pressed;
            if (pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                pcust->next_state = OPTION_PCUST_MENU;
            } else if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                pcust->next_state = OPTION_PCUST_MENU;
                pcust->ax_controls = (u8)(1 - pcust->choice);
            }
            break;

        case OPTION_PCUST_DEFAULT:
            if (g_pad_type[pcust->chan] & OPTION_PAD_ERROR) {
                pcust->next_state = OPTION_PCUST_DISCONNECTED;
                break;
            }
            option_pcust_choose(pcust);
            pressed = g_pad_buttons[pcust->chan].pressed;
            if (pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                pcust->next_state = OPTION_PCUST_MENU;
            } else if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                if (pcust->choice == 0) {
                    index = option_pcust_kind_index(pad_get_kind(pcust->chan));
                    switch (index) {
                        case OPTION_PCUST_SET_WHEEL:
                            mem_copy_fast(&pcust->config.wheel, &g_pad_config_default.wheel, sizeof(PadConfig));
                            break;
                        case OPTION_PCUST_SET_WHEEL_PEDALS:
                            mem_copy_fast(&pcust->config.wheel_pedals, &g_pad_config_default.wheel_pedals,
                                          sizeof(PadConfig));
                            break;
                        default:
                            mem_copy_fast(&pcust->config.pad, &g_pad_config_default.pad, sizeof(PadConfig));
                            break;
                    }
                    if (index == 1 || index == 2) {
                        pcust->ax_controls = 1;
                    }
                }
                pcust->next_state = OPTION_PCUST_MENU;
            }
            break;

        case OPTION_PCUST_CONFIRM:
            chan = pcust->chan;
            if (g_pad_type[chan] & OPTION_PAD_ERROR) {
                pcust->next_state = OPTION_PCUST_DISCONNECTED;
                break;
            }
            pcust->choice = option_cursor_move(pcust->choice, 0, 1, chan, TRUE);
            pressed = g_pad_buttons[pcust->chan].pressed;
            if (pressed & PAD_BUTTON_B) {
                sound_se_play(OPTION_SE_CANCEL);
                pcust->next_state = OPTION_PCUST_MENU;
            } else if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                if (pcust->choice == 0) {
                    chan = pcust->chan;
                    mem_copy_fast(&g_pad_config[chan], &pcust->config, sizeof(pcust->config));
                    g_pad_ax_controls[chan] = pcust->ax_controls;
                    pcust->changed = 1;
                }
                pcust->next_state = OPTION_PCUST_SELECT;
            }
            break;

        case OPTION_PCUST_DISCONNECTED:
            if (g_pad_type[pcust->chan] & OPTION_PAD_ERROR) {
                if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
                    sound_se_play(OPTION_SE_DECIDE);
                    pcust->state = OPTION_PCUST_SELECT;
                }
            } else if (g_pad_type[pcust->chan] == SI_GC_CONTROLLER || g_pad_type[pcust->chan] == SI_GC_RECEIVER ||
                       g_pad_type[pcust->chan] == SI_GC_WAVEBIRD || g_pad_type[pcust->chan] == SI_GC_STEERING) {
                /* reconnected */
                sound_se_play(OPTION_SE_DECIDE);
                pcust->state = OPTION_PCUST_MENU;
            }
            break;
    }
}

/* Scene SMD_OPTION_PCUST: end. */
/* @orig option 0x000078E0 */
void option_pcust_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* Display event of SMD_OPTION_CTRL_MENU. */
/* @orig option 0x00007938 */
void option_ctrl_menu_disp(void* arg) {
    (void)arg;
    option_menu_draw(s_txt_ctrl_title[g_language], s_ctrl_items, 3, s_ctrl_cursor);
}

/* Scene SMD_OPTION_CTRL_MENU: start. */
/* @orig option 0x00007C38 */
void option_ctrl_menu_init(void) {
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_ctrl_menu_disp", option_ctrl_menu_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_CTRL_MENU: A opens the chosen screen, B goes back to the top menu. */
/* @orig option 0x00007CA4 */
void option_ctrl_menu_update(void) {
    u16 pressed;

    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    s_ctrl_cursor = option_cursor_move(s_ctrl_cursor, 0, 2, -1, FALSE);
    pressed = g_pad_buttons[0].pressed;
    if (pressed & PAD_BUTTON_B) {
        sound_se_play(OPTION_SE_CANCEL);
        s_work.next_submode = SMD_OPTION_MENU;
    } else if (pressed & PAD_BUTTON_A) {
        sound_se_play(OPTION_SE_DECIDE);
        s_work.next_submode = s_ctrl_items[s_ctrl_cursor].submode;
    } else {
        return;
    }
    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_CTRL_MENU: end. */
/* @orig option 0x00007D94 */
void option_ctrl_menu_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* Display event of SMD_OPTION_CARD_MENU. */
/* @orig option 0x00007DEC */
void option_card_menu_disp(void* arg) {
    (void)arg;
    option_menu_draw(s_txt_card_title[g_language], s_card_items, 2, s_card_cursor);
}

/* Scene SMD_OPTION_CARD_MENU: start. */
/* @orig option 0x000080EC */
void option_card_menu_init(void) {
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_card_menu_disp", option_card_menu_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_CARD_MENU: A opens the chosen screen, B goes back to the top menu. */
/* @orig option 0x00008158 */
void option_card_menu_update(void) {
    u16 pressed;

    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    s_card_cursor = option_cursor_move(s_card_cursor, 0, 1, -1, FALSE);
    pressed = g_pad_buttons[0].pressed;
    if (pressed & PAD_BUTTON_B) {
        sound_se_play(OPTION_SE_CANCEL);
        s_work.next_submode = SMD_OPTION_MENU;
    } else if (pressed & PAD_BUTTON_A) {
        sound_se_play(OPTION_SE_DECIDE);
        s_work.next_submode = s_card_items[s_card_cursor].submode;
    } else {
        return;
    }
    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_CARD_MENU: end. */
/* @orig option 0x00008248 */
void option_card_menu_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* Display event of SMD_OPTION_WIDE: "Normal" and "Wide Screen" side by side under the help text with the
 * pulsing cursor bar on the chosen mode (the layout of option_draw_choice), or the question "Save
 * changes?". */
/* @orig option 0x000082A0 */
void option_wide_disp(void* arg) {
    f32 width;
    f32 normal_w;
    f32 answer_w;
    f32 spacing;
    f64 half;
    const char* title;
    u32 help;
    FontSprite sprite;

    (void)arg;
    font_print_reset();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(5.0f);
    option_font_latin_style();
    font_draw_title_window(NULL, s_txt_wide_title[g_language], 320.0f, 110.0f, 0.05f, 48.0f, 1.0f);
    title = s_txt_menu_help[g_language];
    if (s_wide.asking) {
        option_draw_choice(s_wide.choice, s_txt_save_changes[g_language]);
        help = SEL_HELP_CANCEL | SEL_HELP_ENTER;
    } else {
        font_print_reset();
        font_print_set_align(9);
        font_print_set_z(0.05f);
        font_print_set_vertex_func((void*)sprite_vtx_outline);
        font_print_set_vertex_param(5.0f);
        option_font_latin_style();
        font_print_set_pos(320.0f, 216.0f);
        font_printf("%s", s_txt_wide_help[g_language]);
        width = font_get_line_width(s_txt_wide_help[g_language]);
        normal_w = font_get_line_width(s_txt_wide_normal[g_language]);
        answer_w = font_get_line_width(s_txt_wide_wide[g_language]);
        if (normal_w > answer_w) {
            answer_w = normal_w;
        }
        /* the two modes are `spacing` apart */
        spacing = 90.0 + answer_w;
        half = 0.5 * spacing;
        font_print_set_pos(320.0 - half, 264.0f);
        font_printf("%s", s_txt_wide_normal[g_language]);
        font_print_set_pos(320.0 + half, 264.0f);
        font_printf("%s", s_txt_wide_wide[g_language]);
        if (spacing + answer_w > width) {
            width = spacing + answer_w;
        }

        if (s_wide_last_cursor != s_wide.cursor || s_wide_last_submode != g_game_submode) {
            s_cursor_anim = 0;
            s_wide_last_cursor = s_wide.cursor;
            s_wide_last_submode = g_game_submode;
        }
        sprite = g_font_sprite_default;
        sprite.id = OPTION_CURSOR_BMP;
        sprite.x = 320.0 + spacing * (s_wide.cursor == 0 ? -0.5 : 0.5);
        sprite.y = 264.0f;
        sprite.z = 0.060000002f; /* not 0.06f: the constant is 0x3D75C290 */
        sprite.scale_x = (answer_w + 78.0) * 0.125;
        sprite.scale_y = 3.5f;
        sprite.flags = OPTION_CURSOR_FLAGS;
        sprite.alpha = option_cursor_alpha();
        sprite.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
        sprite_put(&sprite);
        font_draw_window(NULL, 320.0f, 240.0f, 96.0 + width, 48.0 + 72.0f, 0.07f);
        help = SEL_HELP_RETURN | SEL_HELP_ENTER;
    }
    sel_disp_title(title);
    sel_disp_help(help);
}

/* Scene SMD_OPTION_WIDE: start with the screen mode of the game data. */
/* @orig option 0x0000869C */
void option_wide_init(void) {
    s_wide.applied = g_save_data.screen_mode;
    s_wide.cursor = g_save_data.screen_mode;
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_wide_disp", option_wide_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_wide.asking = 0;
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_WIDE: left / right choose a mode, A sets it at once, B goes back to the top menu (after
 * "Save changes?" if the mode set differs from the game data's; NO restores the game data's mode). */
/* @orig option 0x00008720 */
void option_wide_update(void) {
    const PadButtons* pad;
    u16 pressed;

    /* A scene change is pending: switch to it once no fade is running. */
    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    /* "Save changes?": YES stores the mode in the game data, NO sets the game data's mode again; then
     * leave (through SMD_OPTION_SAVE_WAIT when a setting is to be saved); B closes the question. */
    if (s_wide.asking) {
        s_wide.choice = option_cursor_move(s_wide.choice, 0, 1, -1, TRUE);
        pressed = g_pad_buttons[0].pressed;
        if (pressed & PAD_BUTTON_B) {
            sound_se_play(OPTION_SE_CANCEL);
            s_wide.asking = 0;
        } else if (pressed & PAD_BUTTON_A) {
            sound_se_play(OPTION_SE_DECIDE);
            if (s_wide.choice == 0) {
                g_save_data.screen_mode = s_wide.applied;
                s_settings_dirty = 1;
            } else if (g_save_data.screen_mode != s_wide.applied) {
                prog_set_screen_mode(g_save_data.screen_mode);
            }
            if (s_settings_dirty) {
                s_work.save_next_submode = SMD_OPTION_MENU;
                s_work.next_submode = SMD_OPTION_SAVE_WAIT;
            } else {
                s_work.next_submode = SMD_OPTION_MENU;
                fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
            }
        }
        return;
    }

    pad = &g_pad_buttons[0];
    if (((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) && s_wide.cursor == 1) {
        s_wide.cursor = 0;
        sound_se_play(OPTION_SE_CURSOR);
    } else if (((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) && s_wide.cursor == 0) {
        s_wide.cursor = 1;
        sound_se_play(OPTION_SE_CURSOR);
    }
    /* A sets the chosen mode at once (only when it differs from the mode set). */
    if ((pad->pressed & PAD_BUTTON_A) && s_wide.cursor != s_wide.applied) {
        sound_se_play(OPTION_SE_DECIDE);
        prog_set_screen_mode(s_wide.cursor);
        s_wide.applied = s_wide.cursor;
    }
    if (pad->pressed & PAD_BUTTON_B) {
        sound_se_play(OPTION_SE_CANCEL);
        if (s_wide.applied != g_save_data.screen_mode) {
            s_wide.asking = 1;
            s_wide.choice = 0;
        } else {
            s_work.next_submode = SMD_OPTION_MENU;
            fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
        }
    }
}

/* Scene SMD_OPTION_WIDE: end. */
/* @orig option 0x0000898C */
void option_wide_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* Scene SMD_OPTION_CARD_MANAGE: start (the memory card manager). */
/* @orig option 0x000089E4 */
void option_card_manage_init(void) {
    option_ghost_init();
    s_work.next_submode = 0;
    event_set_list(s_events_disp);
    s_disp_event = event_add("OptionGhostDisp", option_ghost_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_CARD_MANAGE: runs the memory card manager until it answers a submode to go to. */
/* @orig option 0x00008A54 */
void option_card_manage_update(void) {
    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }
    s_work.next_submode = (s16)option_ghost_update();
    if (s_work.next_submode != 0) {
        fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
    }
}

/* Scene SMD_OPTION_CARD_MANAGE: end. */
/* @orig option 0x00008AE0 */
void option_card_manage_exit(void) {
    option_ghost_exit();
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* Display event of SMD_OPTION_CARD_GDATA: the title in a frame and, in the menu, "Load Game Data" /
 * "Save Game Data" in a window with the pulsing cursor bar. Nothing while the name entry runs (it draws
 * itself). */
/* @orig option 0x00008B3C */
void option_card_gdata_disp(void* arg) {
    GXColor window_color = {0xFF, 0xFF, 0xFF, 0xFF};
    GXColor frame_color;
    FontSprite sprite;
    const char* title;
    u32 help = 0;

    (void)arg;
    title = s_txt_wait[g_language];
    if (s_work.next_submode == 0 && memcard_get_busy() == 0) {
        if (s_card.state == OPTION_GDATA_NAME_ENTRY) {
            return;
        }
        if (s_card.state != OPTION_GDATA_SAVE) {
            font_print_reset();
            font_print_set_align(9);
            font_print_set_vertex_func((void*)sprite_vtx_outline);
            font_print_set_vertex_param(5.0f);
            option_font_latin_style();
            font_frame_begin();
            font_print_set_pos(320.0f, 110.0f);
            font_print(s_txt_gdata_title[g_language]);
            frame_color = (GXColor){0xFF, 0xFF, 0xFF, 0xFF};
            font_frame_draw(&frame_color, 40.0f);
            if (s_card.state == OPTION_GDATA_MENU) {
                font_print_set_pos(320.0f, 220.0f);
                font_print(s_txt_gdata_load[g_language]);
                font_print_set_pos(320.0f, 260.0f);
                font_print(s_txt_gdata_save[g_language]);
                font_draw_window(&window_color, 320.0f, 240.0f, 350.0f, 100.0f, 0.1f);

                if (s_card.last_cursor != s_card.cursor) {
                    s_card.last_cursor = s_card.cursor;
                    s_cursor_anim = 0;
                }
                sprite = g_font_sprite_default;
                sprite.id = OPTION_CURSOR_BMP;
                sprite.x = 320.0f;
                sprite.y = (f32)(s32)(s_card.cursor * 40 + 220);
                sprite.z = 0.09f;
                sprite.scale_x = 41.5f;
                sprite.scale_y = 3.5f;
                sprite.flags = OPTION_CURSOR_FLAGS;
                sprite.alpha = option_cursor_alpha();
                sprite.color = (GXColor){0x00, 0xD0, 0xD0, 0x00};
                sprite_put(&sprite);
                title = s_txt_menu_help[g_language];
                help = SEL_HELP_RETURN | SEL_HELP_ENTER;
            }
        }
    }
    sel_disp_title(title);
    sel_disp_help(help);
}

/* Scene SMD_OPTION_CARD_GDATA: start in the menu on "Load Game Data". */
/* @orig option 0x00008DC0 */
void option_card_gdata_init(void) {
    s_card.cursor = 0;
    s_card.state = OPTION_GDATA_MENU;
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_card_gdata_disp", option_card_gdata_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_work.next_submode = 0;
    fade_start(1, OPTION_FADE_FRAMES, s_events_disp);
}

/* The z of the memory card messages and questions. */
#define OPTION_CARD_TEXT_Z 0.009999998f /* not 0.01f: the constant is 0x3C23D708 */

/* Left / right (with auto-repeat) move the cursor of a memory card question; B moves it to NO. */
static inline void option_card_choice_input(void) {
    const PadButtons* pad = &g_pad_buttons[0];

    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        s_card.choice = 0;
        sound_se_play(OPTION_SE_CARD_CURSOR);
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        s_card.choice = 1;
        sound_se_play(OPTION_SE_CARD_CURSOR);
    }
    if (pad->pressed & PAD_BUTTON_B) {
        s_card.choice = 1;
        sound_se_play(OPTION_SE_CARD_CURSOR);
    }
}

/* A or B answers a memory card question (with the cursor's choice). */
static inline BOOL option_card_choice_decided(void) {
    return (g_pad_buttons[0].pressed & PAD_BUTTON_A) || (g_pad_buttons[0].pressed & PAD_BUTTON_B);
}

/* The text of a memory card message, centred on y 220 (inside font_frame_begin .. option_card_frame). */
static inline void option_card_text(const char* text) {
    font_set_proportional(1);
    font_set_spacing(1.5f);
    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(OPTION_CARD_TEXT_Z);
    font_print_set_align(9);
    font_print_set_pos(320.0f, 220.0f);
    font_print_set_gap(-1.0f, 8.0f);
    option_font_latin_style();
    font_print(text);
    font_set_proportional(0);
    font_set_spacing(0.0f);
}

/* YES / NO side by side at y 320 below the text; the one under the cursor glows. */
static inline void option_card_yes_no(u8 choice) {
    GXColor pulse_a = {0xA0, 0x50, 0x50, 0x00};
    GXColor pulse_b = {0xA0, 0xA0, 0xA0, 0x00};
    GXColor pulse;

    pulse = color_pulse_now(&pulse_a, &pulse_b, 1.0f);
    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(OPTION_CARD_TEXT_Z);
    font_print_set_align(9);
    font_print_set_pos(288.0f, 320.0f);
    font_print_set_align(10);
    if (choice == 0) {
        font_glow_frame_begin();
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_printf("%s", s_txt_yes[g_language]);
        font_glow_frame_draw(pulse, OPTION_CARD_TEXT_Z, 10.0f);
    } else {
        font_print_set_color((GXColor){0x70, 0x70, 0x70, 0x00});
        font_print_set_color_add((GXColor){0x00, 0x00, 0x00, 0x00});
        font_printf("%s", s_txt_yes[g_language]);
    }
    font_print_set_pos(352.0f, 320.0f);
    font_print_set_align(8);
    if (choice == 0) {
        font_print_set_color((GXColor){0x70, 0x70, 0x70, 0x00});
        font_print_set_color_add((GXColor){0x00, 0x00, 0x00, 0x00});
        font_printf("%s", s_txt_no[g_language]);
    } else {
        font_glow_frame_begin();
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_printf("%s", s_txt_no[g_language]);
        font_glow_frame_draw(pulse, OPTION_CARD_TEXT_Z, 10.0f);
    }
}

/* The frame around a memory card message (everything drawn since font_frame_begin). */
static inline void option_card_frame(void) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};

    font_frame_draw_z(&color, 0.020000003f, 40.0f); /* not 0.02f: the constant is 0x3CA3D70C */
}

/* A memory card message in a frame. */
static void option_card_message(const char* text) {
    font_frame_begin();
    option_card_text(text);
    option_card_frame();
}

/* A memory card question in a frame: the text and YES / NO (cursor s_card.choice). */
static void option_card_question(const char* text) {
    font_frame_begin();
    option_card_text(text);
    option_card_yes_no(s_card.choice);
    option_card_frame();
}

/* Saves the game data on the card in slot A (MEMMODE_SAVE): g_game_progress goes into g_save_data first
 * (and into s_card.progress_backup, restored when the save fails). With register_name the name entered
 * (s_card.name, made ASCII) becomes the user name of the game data and part of the file's comment, the
 * card's serial number is written into the game data (MEMCARD_FILE_FLAG_SET_SERIAL), and game data that
 * belongs to another card is replaced by a new game progress first; without, the file gets `flags`.
 * (The game data scene and the settings save have this code inline.) */
static void option_card_save(BOOL register_name, u32 flags) {
    MemcardRequest req;
    char file_name[0x20];
    u32 serial[2];

    s_card.progress_backup = g_game_progress;
    progress_store_to_save();
    mem_set_fast(&req, 0, sizeof(req));
    mem_set_fast(file_name, 0, sizeof(file_name));
    req.type = MEMCARD_FILE_GAME;
    req.file_name = file_name;
    req.data = &g_save_data;
    if (register_name) {
        if (memcard_get_game_serial(serial) != 0) {
            progress_reset();
            progress_store_to_save();
        }
        option_name_to_ascii(s_card.name);
        memcard_make_comment(MEMCARD_FILE_GAME, file_name);
        file_name[8] = ' ';
        file_name[9] = '\0';
        strcat(file_name, s_card.name);
        strcpy(g_save_data.user_name, s_card.name);
        memcard_set_game_comment(file_name);
        *g_save_header = memcard_pack_time();
        req.flags = MEMCARD_FILE_FLAG_SET_SERIAL;
    } else {
        memcard_make_comment(MEMCARD_FILE_GAME, file_name);
        req.flags = flags;
    }
    memcard_request(MEMMODE_SAVE, 0, &req);
}

/* Scene SMD_OPTION_CARD_GDATA: load or save the game data on the card in slot A. Saving to a card without
 * game data first registers a user name (the name entry; with game data of another card loaded only after
 * "... will all be lost. Is that OK?"). B in the menu goes back to the memory card menu. */
/* @orig option 0x00008E38 */
void option_card_gdata_update(void) {
    MemcardRequest req;
    u32 serial[2];
    u16 pressed;

    /* Wait while a memory card operation runs. */
    if (memcard_get_busy() != 0) {
        return;
    }
    /* A scene change is pending: switch to it once no fade is running. */
    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }

    switch (s_card.state) {
        /* Menu: choose load or save; A starts it at once, B leaves. */
        case OPTION_GDATA_MENU:
            s_card.cursor = option_cursor_move(s_card.cursor, 0, 1, -1, FALSE);
            pressed = g_pad_buttons[0].pressed;
            if (pressed & PAD_BUTTON_A) {
                sound_se_play(OPTION_SE_DECIDE);
                s_card.state = OPTION_GDATA_START;
            } else {
                if (pressed & PAD_BUTTON_B) {
                    sound_se_play(OPTION_SE_CANCEL);
                    s_card.state = OPTION_GDATA_LEAVE;
                }
                break;
            }
            /* fall through: the operation starts at once */
        /* Start the chosen operation on slot A (no card: the no-card message). */
        case OPTION_GDATA_START:
            if (memcard_has_card(0) == 0) {
                s_card.timer = OPTION_CARD_MSG_SHORT;
                s_card.state = OPTION_GDATA_NO_CARD;
            } else if (s_card.cursor == 0) {
                /* Load: the game file into g_save_data. */
                mem_set_fast(&req, 0, sizeof(req));
                req.type = MEMCARD_FILE_GAME;
                req.flags = 0;
                req.data = &g_save_data;
                memcard_request(MEMMODE_LOAD, 0, &req);
                s_card.state = OPTION_GDATA_LOAD_WAIT;
            } else if (s_card.cursor == 1) {
                /* Save: a card that fails the mount check or has no game file gets a new file (the no-data
                 * message); else the save starts. */
                s_card.mount_result = memcard_mount_check(0);
                if (s_card.mount_result != 0) {
                    s_card.new_data = 1;
                    s_card.timer = OPTION_CARD_MSG_SHORT;
                    s_card.state = OPTION_GDATA_NO_DATA;
                } else if (memcard_find_game_files(0) & OPTION_GAME_FILE_BIT) {
                    s_card.new_data = 0;
                    s_card.state = OPTION_GDATA_SAVE;
                } else {
                    s_card.new_data = 1;
                    s_card.timer = OPTION_CARD_MSG_SHORT;
                    s_card.state = OPTION_GDATA_NO_DATA;
                }
                memcard_unmount(0);
            }
            break;

        /* Load ended: apply the loaded game data and leave; on a failure back to the menu. */
        case OPTION_GDATA_LOAD_WAIT:
            if (memcard_get_last_result() == CARD_RESULT_READY) {
                memcard_save_data_apply();
                s_card.state = OPTION_GDATA_LEAVE;
            } else {
                s_card.state = OPTION_GDATA_MENU;
            }
            break;

        /* Name entry, then "Register this name ...?": yes saves with that name, no returns to the name
         * entry; a card pulled out ends the entry with the no-card message. */
        case OPTION_GDATA_NAME_ENTRY:
            if (memcard_has_card(0) == 0) {
                option_name_entry_exit();
                s_card.timer = OPTION_CARD_MSG_LONG;
                s_card.state = OPTION_GDATA_NO_CARD;
                break;
            }
            if (option_name_entry_check_done() == 0) {
                break;
            }
            /* the name was entered: "Register this name on the Memory Card in Slot A?" */
            option_card_choice_input();
            if (option_card_choice_decided()) {
                if (s_card.choice == 0) {
                    sound_se_play(OPTION_SE_CARD_YES);
                    option_name_entry_get_name(s_card.name);
                    option_name_entry_exit();
                    s_card.state = OPTION_GDATA_SAVE;
                } else {
                    option_name_entry_resume();
                }
            }
            sprite_queue_draw();
            option_card_question(s_txt_register_name[g_language]);
            break;

        /* Start the save on slot A (a new file registers the entered name). */
        case OPTION_GDATA_SAVE:
            option_card_save(s_card.new_data != 0, 0);
            s_card.state = OPTION_GDATA_SAVE_WAIT;
            break;

        /* Save ended: apply the data and leave; on a failure restore the game progress and go back to the
         * menu. */
        case OPTION_GDATA_SAVE_WAIT:
            if (memcard_get_last_result() == CARD_RESULT_READY) {
                memcard_save_data_apply();
                s_card.state = OPTION_GDATA_LEAVE;
            } else {
                s_card.state = OPTION_GDATA_MENU;
                g_game_progress = s_card.progress_backup;
            }
            break;

        /* Start the name entry for a new file. */
        case OPTION_GDATA_NAME_ENTRY_START:
            option_name_entry_init(s_events_main, s_events_disp, g_race_setup.main_port);
            s_card.state = OPTION_GDATA_NAME_ENTRY;
            break;

        /* The mount check's error message until the timer runs out (no state leads here). */
        case OPTION_GDATA_MOUNT_ERROR:
            memcard_show_error(0, MEMMODE_SAVE, MEMCARD_FILE_GAME, s_card.mount_result);
            if (s_card.timer-- < 0) {
                s_card.state = OPTION_GDATA_MENU;
            }
            break;

        /* No game data on the card (or the mount check failed): ask first when game data of another card
         * is loaded, else show the new-data message; yes (or the timer) starts the name entry. */
        case OPTION_GDATA_NO_DATA:
            font_print_reset();
            if (s_card.new_data != 0 && memcard_get_game_serial(serial) != 0) {
                /* game data of another card is loaded: "... will all be lost. Is that OK?" */
                option_card_choice_input();
                if (option_card_choice_decided()) {
                    if (s_card.choice == 0) {
                        sound_se_play(OPTION_SE_CARD_YES);
                        s_card.choice = 1;
                        s_card.state = OPTION_GDATA_NAME_ENTRY_START;
                    } else {
                        s_card.state = OPTION_GDATA_MENU;
                    }
                }
                option_card_question(s_txt_gdata_lose[g_language]);
            } else {
                /* New file: the message, then the name entry when the timer runs out. */
                option_font_latin_style();
                font_draw_title_window(NULL, s_txt_gdata_new[g_language], 320.0f, 240.0f, 0.1f, 40.0f, 0.9f);
                if (s_card.timer-- < 0) {
                    s_card.choice = 1;
                    s_card.state = OPTION_GDATA_NAME_ENTRY_START;
                }
            }
            break;

        /* No card in slot A: the message, then back to the menu when the timer runs out. */
        case OPTION_GDATA_NO_CARD:
            font_print_reset();
            option_font_latin_style();
            font_draw_title_window(NULL, s_txt_gdata_no_card[g_language], 320.0f, 240.0f, 0.1f, 40.0f, 0.9f);
            if (s_card.timer-- < 0) {
                s_card.state = OPTION_GDATA_MENU;
            }
            break;
    }

    /* Leaving: back to the memory card menu with a fade. */
    if (s_card.state == OPTION_GDATA_LEAVE) {
        s_work.next_submode = SMD_OPTION_CARD_MENU;
        fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
    }
}

/* Scene SMD_OPTION_CARD_GDATA: end. */
/* @orig option 0x00009A78 */
void option_card_gdata_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* Display event of SMD_OPTION_SAVE_WAIT: the title bar ("Please wait"), unless the name entry is shown. */
/* @orig option 0x00009AD0 */
void option_save_wait_disp(void* arg) {
    (void)arg;
    if (s_save.show_title) {
        sel_disp_title(s_txt_wait[g_language]);
        sel_disp_help(0);
    }
}

/* Scene SMD_OPTION_SAVE_WAIT: start. Without a card in slot A only "There is no Memory Card in Slot A." is
 * shown; a card (that mounts) without game data gets the name entry before the save. */
/* @orig option 0x00009B20 */
void option_save_wait_init(void) {
    event_set_list(s_events_disp);
    s_disp_event = event_add("option_save_wait_disp", option_save_wait_disp, NULL, OPTION_EVENT_LEVEL_DISP);
    s_save.show_title = 1;
    s_save.start_name_entry = 0;
    s_save.asking = 0;
    s_save.name_entry = 0;
    s_card.name[0] = '\0';
    s_save.timer = 0;
    if (memcard_has_card(0) != 0) {
        if (memcard_mount_check(0) == 0 && !(memcard_find_game_files(0) & OPTION_GAME_FILE_BIT)) {
            s_save.name_entry = 1;
            s_save.timer = OPTION_CARD_MSG_LONG;
            s_save.start_name_entry = 1;
            s_card.choice = 1;
            s_save.asking = 1;
        }
        memcard_unmount(0);
        s_save.save = 1;
        s_save.card_present = 1;
        s_save.no_card_timer = 0;
    } else {
        s_save.save = 0;
        s_save.card_present = 0;
        s_save.no_card_timer = OPTION_CARD_MSG_LONG;
    }
}

/* Scene SMD_OPTION_SAVE_WAIT: saves the changed settings (g_save_data) on the card in slot A, then goes on
 * to OptionWork.save_next_submode. A card without game data first shows "There is no Game Data on this
 * Memory Card." (or, with game data of another card loaded, asks "... will all be lost. Is that OK?"; NO
 * saves nothing) and runs the name entry; pulling the card out during the name entry gives up. A failed
 * save restores the game progress. */
/* @orig option 0x00009C14 */
void option_save_wait_update(void) {
    u32 serial[2];

    s_save.show_title = 1;
    if (s_save.no_card_timer != 0) {
        option_card_message(s_txt_save_no_card[g_language]);
        s_save.no_card_timer--;
        return;
    }
    if (s_work.next_submode != 0) {
        if (fade_is_active() == 0) {
            mode_set_draw_early(1);
            g_game_next_submode = s_work.next_submode;
            s_work.next_submode = 0;
        }
        return;
    }

    if (s_save.name_entry) {
        if (memcard_get_game_serial(serial) != 0) {
            if (s_save.asking) {
                option_card_choice_input();
                if (option_card_choice_decided()) {
                    if (s_card.choice == 0) {
                        sound_se_play(OPTION_SE_CARD_YES);
                    } else {
                        /* NO: nothing is saved */
                        s_save.name_entry = 0;
                        s_save.save = 0;
                        s_card.name[0] = '\0';
                        s_save.start_name_entry = 0;
                    }
                    s_save.asking = 0;
                }
                option_card_question(s_txt_gdata_lose[g_language]);
                return;
            }
        } else if (s_save.timer != 0) {
            option_card_message(s_txt_gdata_new[g_language]);
            s_save.timer--;
            return;
        }
    }

    if (s_save.start_name_entry) {
        s_save.start_name_entry = 0;
        option_name_entry_init(s_events_main, s_events_disp, g_race_setup.main_port);
    }
    if (s_save.name_entry) {
        if (memcard_has_card(0) == 0) {
            /* the card was pulled out: nothing is saved */
            option_name_entry_exit();
            s_settings_dirty = 0;
            s_work.next_submode = s_work.save_next_submode;
            s_card.name[0] = '\0';
            s_save.save = 0;
            fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
            return;
        }
        if (option_name_entry_check_done() != 0) {
            /* the name was entered: "Register this name on the Memory Card in Slot A?" */
            option_card_choice_input();
            if (option_card_choice_decided()) {
                if (s_card.choice == 0) {
                    sound_se_play(OPTION_SE_CARD_YES);
                    option_name_entry_get_name(s_card.name);
                    option_name_entry_exit();
                    s_save.name_entry = 0;
                } else {
                    option_name_entry_resume();
                }
            }
            sprite_queue_draw();
            option_card_question(s_txt_register_name[g_language]);
        }
        s_save.show_title = 0;
        return;
    }

    if (s_save.save) {
        option_card_save(s_card.name[0] != '\0', MEMCARD_FILE_FLAG_AUTO);
        s_save.save = 0;
        s_work.next_submode = 0;
        return;
    }
    if (memcard_get_busy() != 0) {
        return;
    }
    if (s_save.card_present && memcard_is_done() == 0) {
        g_game_progress = s_card.progress_backup;
    }
    s_settings_dirty = 0;
    s_work.next_submode = s_work.save_next_submode;
    fade_start(0, OPTION_FADE_FRAMES, s_events_disp);
}

/* Scene SMD_OPTION_SAVE_WAIT: end. */
/* @orig option 0x0000A734 */
void option_save_wait_exit(void) {
    if (s_disp_event != 0) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = 0;
    }
}

/* The full-width (Shift-JIS) letters, digits and symbols of a name entered in a latin language become
 * their ASCII counterparts (others are dropped); Japanese names stay as they are. */
/* @orig option 0x0000A78C */
void option_name_to_ascii(char* name) {
    char buf[MEMCARD_USER_NAME_SIZE];
    const char* src;
    const char* ascii;

    if (g_language == OPTION_LANG_JAPANESE) {
        return;
    }
    strcpy(buf, name);
    src = buf;
    while (*src != '\0') {
        if ((u8)*src < 0x80) {
            *name = *src;
            src++;
            name++;
        } else {
            ascii = option_sjis_to_ascii(src);
            if (ascii != NULL) {
                *name = *ascii;
                name++;
            }
            src += 2;
        }
    }
    *name = '\0';
}

/* Half-width ASCII character for the full-width Shift-JIS character at `sjis` (two bytes), NULL when
 * the name entry has no such character. */
/* @orig option 0x0000A82C */
const char* option_sjis_to_ascii(const char* sjis) {
    s32 i;

    for (i = 0; i < (s32)sizeof(s_sjis_upper); i += 2) {
        if ((u8)sjis[0] == (u8)s_sjis_upper[i] && (u8)sjis[1] == (u8)s_sjis_upper[i + 1]) {
            return &s_ascii_upper[i / 2];
        }
    }
    for (i = 0; i < (s32)sizeof(s_sjis_lower); i += 2) {
        if ((u8)sjis[0] == (u8)s_sjis_lower[i] && (u8)sjis[1] == (u8)s_sjis_lower[i + 1]) {
            return &s_ascii_lower[i / 2];
        }
    }
    for (i = 0; i < (s32)sizeof(s_sjis_symbols); i += 2) {
        if ((u8)sjis[0] == (u8)s_sjis_symbols[i] && (u8)sjis[1] == (u8)s_sjis_symbols[i + 1]) {
            return &s_ascii_symbols[i / 2];
        }
    }
    for (i = 0; i < (s32)sizeof(s_sjis_digits); i += 2) {
        if ((u8)sjis[0] == (u8)s_sjis_digits[i] && (u8)sjis[1] == (u8)s_sjis_digits[i + 1]) {
            return &s_ascii_digits[i / 2];
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------------------------------------- */
/* The memory card manager (SMD_OPTION_CARD_MANAGE)                                               */
/* ---------------------------------------------------------------------------------------------- */

/* Start: the browser over ghosts, emblems and replays, with copy and erase; the browser state comes
 * with the first update. */
/* @orig option 0x0000AB30 */
void option_ghost_init(void) {
    memcard_lists_init();
    memcard_browser_init(&s_ghost_browser);
    s_ghost_browser.types = 1u << MEMCARD_FILE_GHOST;
    s_ghost_browser.types |= 1u << MEMCARD_FILE_EMBLEM;
    s_ghost_browser.types |= 1u << MEMCARD_FILE_REPLAY;
    s_ghost_browser.actions = MEMCARD_ACTION_COPY | MEMCARD_ACTION_ERASE;
    s_ghost_next_state = OPTION_GHOST_BROWSE;
}

/* End: frees the browser's lists. */
/* @orig option 0x0000AB90 */
void option_ghost_exit(void) { memcard_lists_free(); }

/* Every update: takes over a requested state, then runs the current one. Returns the submode to go to
 * (0: stay). */
/* @orig option 0x0000ABB0 */
s32 option_ghost_update(void) {
    s_ghost_result = 0;
    if (s_ghost_next_state >= 0 && s_ghost_wait == 0) {
        s_ghost_state = s_ghost_next_state;
        s_ghost_next_state = OPTION_GHOST_NONE;
        s_ghost_wait = s_ghost_next_wait;
        s_ghost_next_wait = 0;
    }
    if (s_ghost_state >= 0) {
        if (s_ghost_wait != 0) {
            s_ghost_wait--;
        }
        s_ghost_update_funcs[s_ghost_state]();
    }
    return s_ghost_result;
}

/* Display event of SMD_OPTION_CARD_MANAGE: the title and help bars, then the current state's drawing. */
/* @orig option 0x0000AC58 */
void option_ghost_disp(void* arg) {
    (void)arg;
    sel_disp_title(s_txt_ghost_help[g_language]);
    if (memcard_get_busy() != 0 || s_ghost_browser.state == MEMCARD_BROWSER_SPACE_WARNING) {
        sel_disp_help(0);
    } else {
        sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
    }
    if (s_ghost_state >= 0) {
        s_ghost_draw_funcs[s_ghost_state]();
    }
}

/* State OPTION_GHOST_BROWSE: the browser runs; a chosen action starts, cancelling goes back to the memory
 * card menu. */
/* @orig option 0x0000ACF0 */
void option_ghost_browse(void) {
    s8 result = (s8)memcard_browser_update(&s_ghost_browser);

    if (result == 0) {
        s_ghost_next_state = OPTION_GHOST_ACTION;
    } else if (result == 1) {
        s_ghost_result = SMD_OPTION_CARD_MENU;
    }
}

/* State OPTION_GHOST_BROWSE: draws the browser (not while a card operation runs). */
/* @orig option 0x0000AD44 */
void option_ghost_browse_draw(void) {
    if (memcard_get_busy() == 0) {
        memcard_browser_draw(&s_ghost_browser);
    }
}

/* State OPTION_GHOST_ACTION: starts the chosen action. */
/* @orig option 0x0000AD78 */
void option_ghost_action(void) {
    memcard_browser_action_start(&s_ghost_browser);
    s_ghost_next_state = OPTION_GHOST_ACTION_END;
}

/* State OPTION_GHOST_ACTION: draws nothing. */
/* @orig option 0x0000ADAC */
void option_ghost_action_draw(void) {}

/* State OPTION_GHOST_ACTION_END: once the card operation is over, ends the action and goes back to the
 * browser. */
/* @orig option 0x0000ADB0 */
void option_ghost_action_end(void) {
    if (memcard_get_busy() == 0) {
        s_ghost_next_state = OPTION_GHOST_BROWSE;
        memcard_browser_action_end(&s_ghost_browser);
    }
}

/* State OPTION_GHOST_ACTION_END: draws nothing. */
/* @orig option 0x0000ADF0 */
void option_ghost_action_end_draw(void) {}
