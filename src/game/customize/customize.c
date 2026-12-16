/* customize.c - the garage module (fze.customize.rel): the module glue, the memory card load / save of the garage
 * data, the top menu, the garage, the F-Zero machine choice and the menus of the module. See customize/customize.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "customize/customize.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/main.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bg_aur.h"
#include "main/bg_cas.h"
#include "main/bg_for.h"
#include "main/bitmap.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/mdlload.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/bg_win.h"
#include "main/screen_effect.h"
#include "customize/toolkit.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sound effects of the menus (sound_se_play). */
#define CUSTOMIZE_SE_CURSOR 0xA9010000u      /* cursor moved */
#define CUSTOMIZE_SE_DECIDE 0xA9010100u
#define CUSTOMIZE_SE_CANCEL 0xA9010200u
#define CUSTOMIZE_SE_MESSAGE 0xA9010600u     /* a memory card message appears */
#define CUSTOMIZE_SE_CARD_NO 0xA9011000u     /* NO / cancel of the memory card questions */
#define CUSTOMIZE_SE_CARD_YES 0xA9011100u    /* YES / A of the memory card questions */
#define CUSTOMIZE_SE_CARD_CURSOR 0xA9011300u /* the YES / NO (slot) cursor moved */
#define CUSTOMIZE_SE_CODE 0xA9000400u        /* a secret code of the shop top was entered */
#define CUSTOMIZE_SE_BUZZER 0xA9011400u      /* a shop item cannot be bought */
#define CUSTOMIZE_SE_TICK 0xA9010300u        /* a colour component passes a multiple of 10 */

/* The music fades of a module exit (g_sound_bgm_flags). */
#define CUSTOMIZE_BGM_FADE_OUT (SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT)

/* Music of the scenes (sound_bgm_change on stream 0). */
#define CUSTOMIZE_BGM_GARAGE 8
#define CUSTOMIZE_BGM_MENU 0x2E
#define CUSTOMIZE_BGM_SHOP 0xF

/* Events of each of the module's two event lists. */
#define CUSTOMIZE_EVENT_NUM 0x20
/* Priority levels of the module's events. */
#define CUSTOMIZE_EVENT_LEVEL_LIGHT 2
#define CUSTOMIZE_EVENT_LEVEL_DISP 8
#define CUSTOMIZE_EVENT_LEVEL_DRAW_ORDER 14

/* Frames of the fades between the scenes. */
#define CUSTOMIZE_FADE_FRAMES 15
/* Frames a memory card message stays. */
#define CUSTOMIZE_CARD_MSG_FRAMES 120
/* Room a garage file needs on a memory card. */
#define CUSTOMIZE_GARAGE_FILE_BLOCKS 18
/* The memory card slot custom_memcard_save_garage is given by the second save request (s_save_garage_request[1]):
 * memcard_request's slot 4, the slot used last, else the only slot that holds a card, else the player is asked. */
#define CUSTOMIZE_CARD_SLOT_AUTO 4

/* Results of customize_fzcar_input. */
#define CUSTOMIZE_FZCAR_CANCEL (-1)
#define CUSTOMIZE_FZCAR_SAVE_GARAGE 11 /* A: save, then back to the garage */
#define CUSTOMIZE_FZCAR_SAVE_STAY 12   /* START / Y: save, then back to the machine choice */

/* Results of customize_garage_input. */
#define CUSTOMIZE_GARAGE_CANCEL (-1)
#define CUSTOMIZE_GARAGE_NEW_PARTS 1   /* an empty slot: build a machine from parts */
#define CUSTOMIZE_GARAGE_NEW_FZCAR 2   /* an empty slot: take an F-Zero machine */
#define CUSTOMIZE_GARAGE_EDIT_PARTS 3  /* a machine built from parts: its parts */
#define CUSTOMIZE_GARAGE_EDIT_COLOR 4  /* ... its colours */
#define CUSTOMIZE_GARAGE_EDIT_EMBLEM 5 /* paste emblems */
#define CUSTOMIZE_GARAGE_CLEAR 6       /* clear the slot */

/* Results of customize_parts_cust_input and customize_colch_input, handled by the update of the scene. */
#define CUSTOMIZE_EDIT_SAVE_BACK 11 /* A / START: save, then back to the garage */
#define CUSTOMIZE_EDIT_SAVE_STAY 12 /* Y: save, then back to the scene */
#define CUSTOMIZE_EDIT_CANCEL 13    /* B */
/* More results customize_parts_cust_update handles (the input function returns none of them). */
#define CUSTOMIZE_EDIT_LEAVE (-1)   /* save (if changed), then the garage */
#define CUSTOMIZE_EDIT_SAVE 7       /* save (if changed), then back to the scene */
#define CUSTOMIZE_EDIT_TO_COLCH 8   /* to the colour change */
#define CUSTOMIZE_EDIT_TO_PARTS 9   /* to the machine customize */
#define CUSTOMIZE_EDIT_TO_PILOT 10  /* to the pilot choice (SMD_CUST_PILOT_SEL) */

/* The pilot the pilot list of the machine customize starts with (if unlocked). */
#define CUSTOMIZE_PILOT_FIRST 30

/* Machines of the F-Zero machine choice the cursor jumps to (machine ids, see customize_fzcar_input). */
#define CUSTOMIZE_FZCAR_DEFAULT 6
#define CUSTOMIZE_FZCAR_ROW_END_FIRST 24 /* 24..26 and 27: the end of a row without the extra machines */
#define CUSTOMIZE_FZCAR_ROW_END_LAST 27
#define CUSTOMIZE_FZCAR_JUMP_TARGET 30
#define CUSTOMIZE_FZCAR_EXTRA_FROM 34
#define CUSTOMIZE_FZCAR_EXTRA_TARGET 40
/* car_pilot_get_flags bit of a machine that only exists unlocked. */
#define CUSTOMIZE_PILOT_FLAG_EXTRA 0x10000000u

/* Machines of the car shop the cursor starts on / jumps to (machine ids, see customize_car_shop_input; its machine
 * map holds g_customize_machine_order[0]). */
#define CUSTOMIZE_CAR_SHOP_DEFAULT 1
#define CUSTOMIZE_CAR_SHOP_ROW_END 24         /* the end of a row without the extra machines (-> 30) */
#define CUSTOMIZE_CAR_SHOP_EXTRA_ROW_FIRST 34 /* 34..37 and 38: the end of a row with them (-> 40) */
#define CUSTOMIZE_CAR_SHOP_EXTRA_ROW_END 38

/* The choices of the shop top (g_customize_shop_cursor). */
#define CUSTOMIZE_SHOP_CAR 0   /* SMD_CUST_CAR_SHOP_MENU */
#define CUSTOMIZE_SHOP_PARTS 1 /* SMD_CUST_SHOP_MENU */
#define CUSTOMIZE_SHOP_ITEM 2  /* SMD_CUST_ITEM_SHOP */

/* Rows of the lists of the item shop and of the parts shop shown at a time (customize_get_visible_rows). */
#define CUSTOMIZE_ITEM_SHOP_ROWS 5
#define CUSTOMIZE_PARTS_SHOP_ROWS 6
/* Parts of each kind (s_part_infos_by_kind). */
#define CUSTOMIZE_PARTS_PER_KIND 25

/* The secret codes of the shop top (s_shop_code_lists, customize_shop_apply_code). They are code words of the code
 * detector of main.rel (code_input_init / code_input_update, main/bg_win.h: CODE_INPUT_WORD with CODE_KEY_* keys,
 * which are not the PAD_BUTTON_* bits; the pads mask names the controllers that must press the keys together). */
#define CUSTOMIZE_SHOP_CODE_NUM 10
#define CUSTOMIZE_CODE_PADS_FIRST 0x1u /* controller 1 */
#define CUSTOMIZE_CODE_PADS_ALL 0xFu   /* all four controllers together */

/* SelCustomView.flags bit the module sets once the view is set up (see sel_static_disp.h). */
#define CUSTOMIZE_VIEW_FLAG_SET_UP 0x20000000u

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0: two orders of the machines (ids, -1: empty). */
s16 g_customize_machine_order[2][CUSTOMIZE_MAP_LIST_NUM] = {
    {1,  0,  3,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
     25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, -1, -1, -1, -1, -1},
    {6,  2,  5,  4,  1,  0,  3,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
     21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, -1},
};

/* .data 0xA8: frames until a scene that fades out changes the submode (-1, 0: none). (The 0xC-byte object
 * continues with the halfwords 0, -1, -1, -1, -1, which nothing reads.) */
static s16 s_leave_timer = -1;
/* .data 0xB4: the submode the save scene goes on to (-1: the garage). */
static s32 s_saved_next_submode = -1;
/* .data 0xB8: the display event of the current scene (-1: none). */
static s32 s_disp_event = -1;
/* .data 0xBC: the display event of the memory card load ("CustomizeMemcardDisp"). (The next word, -1, is not
 * read.) */
static s32 s_card_disp_event = -1;
/* .data 0xC4 */
s16 g_customize_fzcar_machine = -1;

/* .data 0x1164.. strings */
static const char s_vehicle_sel_arc[] = "vehicle/vehicle_sel.arc.lz";
static const char s_parts_all_arc[] = "vehicle_parts/parts_all.arc.lz";
static const char s_file_name[] = "customize.c";
/* .data 0x15CC: the word the slot name replaces in the memory card texts. */
static const char s_slot_word[] = "SLOT";

/* .rodata 0xF8 (and its copy 0x1A4): the sprite category of each machine's sprites. */
static const s32 s_machine_ctgrs[CUSTOMIZE_MACHINE_CTGR_NUM] = {
    0x4A, 0x54, 0x38, 0x3E, 0x37, 0x55, 0x30, 0x35, 0x3A, 0x40, 0x44, 0x50, 0x33, 0x2E,
    0x31, 0x4F, 0x39, 0x3D, 0x4C, 0x3F, 0x48, 0x52, 0x45, 0x53, 0x3C, 0x56, 0x43, 0x42,
    0x32, 0x2F, 0x34, 0x36, 0x4D, 0x46, 0x41, 0x51, 0x4E, 0x47, 0x3B, 0x4B, 0x49,
};

/* (constants in the code of customize_load_pilot_ctgrs / customize_unload_pilot_ctgrs): the sprite category of each
 * pilot (bmp_cha_<name>; the same as the first 41 of main.rel's g_bitmap_cha_ctgrs). */
static const s32 s_pilot_ctgrs[SEL_MACHINE_NUM] = {
    0x65, 0x6D, 0x80, 0x58, 0x69, 0x75, 0x64, 0x74, 0x63, 0x6C, 0x5A, 0x6E, 0x82, 0x6B,
    0x79, 0x68, 0x6A, 0x59, 0x6F, 0x57, 0x72, 0x7E, 0x73, 0x71, 0x5B, 0x81, 0x62, 0x7A,
    0x5D, 0x7C, 0x5C, 0x61, 0x60, 0x5E, 0x7F, 0x5F, 0x77, 0x70, 0x76, 0x78, 0x7D,
};

/* .rodata 0x19C: the angle of each garage slot (in quarter turns). */
static const s16 s_garage_slot_angles[CUSTOMIZE_MACHINE_NUM] = {0, 1, 2, 3};

/* ---------------------------------------------------------------------------------------------- */
/* Texts (one string per language, g_language)                                                   */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x3EC */
static const char* const s_text_card_free_blocks[CUSTOMIZE_LANG_NUM] = {
    ("There are %d free blocks of space\n"
     "on the Memory Card in SLOT."),
    "",
    "",
    "",
    "",
    /* SLOTのメモリーカードは\n%dブロックの空[あ]きがあります */
    ("SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\n"
     "%d\x83u\x83\x8D\x83" "b\x83N\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82"
     "\xB7"),
};

/* .data 0x630 */
static const char* const s_text_card_no_space[CUSTOMIZE_LANG_NUM] = {
    ("There is not enough free space on the Memory Card in SLOT.\n"
     "To save F-ZERO GX Garage Data, you need at least 1 free file and\n"
     "18 free blocks. (To manage files on the Memory Card, please go to\n"
     "the Nintendo GameCube Memory Card management screen.)"),
    "",
    "",
    "",
    "",
    /* SLOTのメモリーカードには空き容量がないか、ファイル数の制限を\n越えてしまいます。セーブするには少なくともファイル1つと\n
     * 18ブロック必要です。(メモリーカードの内容を整理するには、\n本体のメモリーカード画面で行なってください) */
    ("SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\x8B\xF3\x82\xAB\x97" "e\x97"
     "\xCA\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81" "A\x83t\x83@\x83" "C\x83\x8B\x90\x94\x82\xCC\x90\xA7\x8C"
     "\xC0\x82\xF0\n"
     "\x89z\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81" "B\x83Z\x81[\x83u\x82\xB7\x82\xE9"
     "\x82\xC9\x82\xCD\x8F\xAD\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x83t\x83@\x83" "C\x83\x8B" "1\x82\xC2\x82"
     "\xC6\n"
     "18\x83u\x83\x8D\x83" "b\x83N\x95K\x97v\x82\xC5\x82\xB7\x81" "B(\x83\x81\x83\x82\x83\x8A\x81[\x83J"
     "\x81[\x83h\x82\xCC\x93\xE0\x97" "e\x82\xF0\x90\xAE\x97\x9D\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n"
     "\x96{\x91\xCC\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6\x96\xCA\x82\xC5\x8Ds\x82"
     "\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)"),
};

/* .data 0x6A0 */
static const char* const s_text_card_corrupted[CUSTOMIZE_LANG_NUM] = {
    ("The Memory Card in SLOT\n"
     "is corrupted and cannot be used."),
    "",
    "",
    "",
    "",
    /* エンコードがおかしいですよ */
    "\x83G\x83\x93\x83R\x81[\x83h\x82\xAA\x82\xA8\x82\xA9\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xE6",
};

/* .data 0x73C */
static const char* const s_text_card_damaged[CUSTOMIZE_LANG_NUM] = {
    ("The Memory Card in SLOT\n"
     "is damaged and cannot be used."),
    "",
    "",
    "",
    "",
    /* SLOTのメモリーカードは、データが\nこわれているので使[し]用[よう]できません。 */
    ("SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x81" "A\x83" "f\x81[\x83^\x82\xAA\n"
     "\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82"
     "\xA4]\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B"),
};

/* .data 0x7BC */
static const char* const s_text_card_insert[CUSTOMIZE_LANG_NUM] = {
    "Please insert a functional Memory Card in SLOT.",
    "",
    "",
    "",
    "",
    /* SLOTに使[し]用[よう]するメモリーカードをさしてください */
    ("SLOT\x82\xC9\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82\xA4]\x82\xB7\x82\xE9\x83\x81\x83\x82\x83\x8A\x81[\x83J"
     "\x81[\x83h\x82\xF0\x82\xB3\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2"),
};

/* .data 0x858 */
static const char* const s_text_card_wrong_device[CUSTOMIZE_LANG_NUM] = {
    ("The device in SLOT is not supported.\n"
     "Please insert a Memory Card."),
    "",
    "",
    "",
    "",
    /* SLOTにはメモリーカード以[い]外[がい]のものが\nささっています。 */
    ("SLOT\x82\xC9\x82\xCD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x88\xC8[\x82\xA2]\x8AO[\x82\xAA\x82"
     "\xA2]\x82\xCC\x82\xE0\x82\xCC\x82\xAA\n"
     "\x82\xB3\x82\xB3\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B"),
};

/* .data 0x8E0 */
static const char* const s_text_card_select_slot[CUSTOMIZE_LANG_NUM] = {
    "Please select the Memory Card Slot to be used.",
    "",
    "",
    "",
    "",
    /* 使[し]用[よう]するメモリーカードスロットを\n選[えら]んでください */
    ("\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82\xA4]\x82\xB7\x82\xE9\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h"
     "\x83X\x83\x8D\x83" "b\x83g\x82\xF0\n"
     "\x91I[\x82\xA6\x82\xE7]\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2"),
};

/* .data 0x924 */
static const char* const s_text_card_continue_or_retry[CUSTOMIZE_LANG_NUM] = {
    /* Α…Continue without saving\nΥ…Try again */
    ("\x83\x9F\x81" "cContinue without saving\n"
     "\x83\xB2\x81" "cTry again"),
    "",
    "",
    "",
    "",
    "",
};

/* .data 0x9B8 */
static const char* const s_text_card_continue_query[CUSTOMIZE_LANG_NUM] = {
    ("Garage Data cannot be saved.\n"
     "Continue without saving?"),
    "",
    "",
    "",
    "",
    /* このままでは、ガレージデータを\nセーブできませんがよろしいですか? */
    ("\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x81" "A\x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^"
     "\x82\xF0\n"
     "\x83Z\x81[\x83u\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x82\xAA\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82"
     "\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0xA60 */
static const char* const s_text_card_no_card[CUSTOMIZE_LANG_NUM] = {
    ("No Memory Card was detected.\n"
     "Garage Data could not be loaded."),
    "",
    "",
    "",
    "",
    /* メモリーカードが見[み]つかりません。\nガレージデータをロードできませんでした。 */
    ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8C\xA9[\x82\xDD]\x82\xC2\x82\xA9\x82\xE8\x82"
     "\xDC\x82\xB9\x82\xF1\x81" "B\n"
     "\x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^\x82\xF0\x83\x8D\x81[\x83h\x82\xC5\x82\xAB\x82\xDC\x82\xB9"
     "\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B"),
};

/* .data 0xAC0 */
static const char* const s_text_card_not_loaded[CUSTOMIZE_LANG_NUM] = {
    "Garage Data was not loaded.",
    "",
    "",
    "",
    "",
    /* ガレージデータはロードされませんでした。 */
    ("\x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^\x82\xCD\x83\x8D\x81[\x83h\x82\xB3\x82\xEA\x82\xDC\x82\xB9"
     "\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B"),
};

/* .data 0xB2C */
static const char* const s_text_card_not_created[CUSTOMIZE_LANG_NUM] = {
    "Garage Data was not created.",
    "",
    "",
    "",
    "",
    /* ガレージデータは作[さく]成[せい]されませんでした。 */
    ("\x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^\x82\xCD\x8D\xEC[\x82\xB3\x82\xAD]\x90\xAC[\x82\xB9\x82\xA2"
     "]\x82\xB3\x82\xEA\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B"),
};

/* .data 0xC8C */
static const char* const s_text_card_create_query[CUSTOMIZE_LANG_NUM] = {
    ("There is no Garage Data on the Memory\n"
     "Card in SLOT. Would you like to create\n"
     "Garage Data on the Memory Card in SLOT?\n"
     "(1 free file and 18 free blocks are required.)"),
    "",
    "",
    "",
    "",
    /* SLOTのメモリーカードにはガレージデータが\nありません。SLOTのメモリーカードに\nガレージデータを作[さく]成[せい]してもよろしいですか?\n(18ブロック使[し]用[よう]します) */
    ("SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\x83K\x83\x8C\x81[\x83W\x83"
     "f\x81[\x83^\x82\xAA\n"
     "\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "BSLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81["
     "\x83h\x82\xC9\n"
     "\x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^\x82\xF0\x8D\xEC[\x82\xB3\x82\xAD]\x90\xAC[\x82\xB9\x82\xA2"
     "]\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?\n"
     "(18\x83u\x83\x8D\x83" "b\x83N\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82\xA4]\x82\xB5\x82\xDC\x82\xB7)"),
};

/* .data 0xD38 */
static const char* const s_text_card_ready_query[CUSTOMIZE_LANG_NUM] = {
    /* Once you're ready, press the Α Button.\nPress the Β Button to cancel. */
    ("Once you're ready, press the \x83\x9F Button.\n"
     "Press the \x83\xA0 Button to cancel."),
    "",
    "",
    "",
    "",
    /* 準[じゅ]備[んび]ができたらΑを押[お]してください。\nΒでキャンセルします。 */
    ("\x8F\x80[\x82\xB6\x82\xE3]\x94\xF5[\x82\xF1\x82\xD1]\x82\xAA\x82\xC5\x82\xAB\x82\xBD\x82\xE7\x83\x9F"
     "\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n"
     "\x83\xA0\x82\xC5\x83L\x83\x83\x83\x93\x83Z\x83\x8B\x82\xB5\x82\xDC\x82\xB7\x81" "B"),
};

/* .data 0xDA8 */
static const char* const s_text_card_canceled[CUSTOMIZE_LANG_NUM] = {
    "Cancel Memory Card operations.",
    "",
    "",
    "",
    "",
    /* メモリーカードの作[さぎ]業[ょう]をキャンセルしました。 */
    ("\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x8D\xEC[\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82"
     "\xA4]\x82\xF0\x83L\x83\x83\x83\x93\x83Z\x83\x8B\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B"),
};

/* .data 0xDF8 */
static const char* const s_text_press_a[CUSTOMIZE_LANG_NUM] = {
    /* Please Press the Α Button. */
    "Please Press the \x83\x9F Button.",
    "",
    "",
    "",
    "",
    /* Αを押[お]してください。 */
    ("\x83\x9F\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B"),
};

/* .data 0xE1C */
static const char* const s_text_yes[CUSTOMIZE_LANG_NUM] = {
    "YES",
    "",
    "",
    "",
    "",
    /* はい */
    "\x82\xCD\x82\xA2",
};

/* .data 0xE40 */
static const char* const s_text_no[CUSTOMIZE_LANG_NUM] = {
    "NO",
    "",
    "",
    "",
    "",
    /* いいえ */
    "\x82\xA2\x82\xA2\x82\xA6",
};

/* .data 0xF00 */
static const char* const s_text_clear_query[CUSTOMIZE_LANG_NUM] = {
    "Clearing registration. OK?",
    "",
    "",
    "",
    "",
    /* 登[とう]録[ろく]をクリアします。\nよろしいですか? */
    ("\x93o[\x82\xC6\x82\xA4]\x98^[\x82\xEB\x82\xAD]\x82\xF0\x83N\x83\x8A\x83" "A\x82\xB5\x82\xDC\x82\xB7"
     "\x81" "B\n"
     "\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0x160 */
static const char* const s_text_discard_query[CUSTOMIZE_LANG_NUM] = {
    ("Return to previous screen\n"
     "without saving changes. OK?"),
    "",
    "",
    "",
    "",
    /* 現[げん]在[ざい]の変[へん]更[こう]をセーブせずに\n前の画面に戻[もど]ります。よろしいですか?\n */
    ("\x8C\xBB[\x82\xB0\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xCC\x95\xCF[\x82\xD6\x82\xF1]\x8DX[\x82\xB1\x82\xA4]"
     "\x82\xF0\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\n"
     "\x91O\x82\xCC\x89\xE6\x96\xCA\x82\xC9\x96\xDF[\x82\xE0\x82\xC7]\x82\xE8\x82\xDC\x82\xB7\x81" "B\x82\xE6\x82\xEB"
     "\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?\n"),
};

/* .data 0x228 */
static const char* const s_text_parts_save_query[CUSTOMIZE_LANG_NUM] = {
    ("Selected parts and pilot.\n"
     "Save and return to\n"
     "the previous screen. OK?"),
    "",
    "",
    "",
    "",
    /* 現[げん]在[ざい]のパーツ、パイロットに決定します。\nセーブして前の画面に戻[もど]ります。よろしいですか?\n */
    ("\x8C\xBB[\x82\xB0\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xCC\x83p\x81[\x83" "c\x81" "A\x83p\x83" "C\x83\x8D"
     "\x83" "b\x83g\x82\xC9\x8C\x88\x92\xE8\x82\xB5\x82\xDC\x82\xB7\x81" "B\n"
     "\x83Z\x81[\x83u\x82\xB5\x82\xC4\x91O\x82\xCC\x89\xE6\x96\xCA\x82\xC9\x96\xDF[\x82\xE0\x82\xC7]\x82\xE8\x82\xDC"
     "\x82\xB7\x81" "B\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?\n"),
};

/* .data 0x2E4 */
static const char* const s_text_colch_save_query[CUSTOMIZE_LANG_NUM] = {
    ("Select the current color.\n"
     "Save and return to\n"
     "the previous screen. OK?"),
    "",
    "",
    "",
    "",
    /* 現[げん]在[ざい]のカラーに決定します。\nセーブして前の画面に戻[もど]ります。よろしいですか?\n */
    ("\x8C\xBB[\x82\xB0\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xCC\x83J\x83\x89\x81[\x82\xC9\x8C\x88\x92\xE8\x82\xB5"
     "\x82\xDC\x82\xB7\x81" "B\n"
     "\x83Z\x81[\x83u\x82\xB5\x82\xC4\x91O\x82\xCC\x89\xE6\x96\xCA\x82\xC9\x96\xDF[\x82\xE0\x82\xC7]\x82\xE8\x82\xDC"
     "\x82\xB7\x81" "B\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?\n"),
};

/* .data 0x35C */
static const char* const s_text_save_query[CUSTOMIZE_LANG_NUM] = {
    "Save current changes. OK?",
    "",
    "",
    "",
    "",
    /* 現[げん]在[ざい]の変[へん]更[こう]をセーブします。\nよろしいですか? */
    ("\x8C\xBB[\x82\xB0\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xCC\x95\xCF[\x82\xD6\x82\xF1]\x8DX[\x82\xB1\x82\xA4]"
     "\x82\xF0\x83Z\x81[\x83u\x82\xB5\x82\xDC\x82\xB7\x81" "B\n"
     "\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0xE80: the name of each memory card slot (replaces "SLOT" in the texts above). */
static const char* const s_slot_names[CUSTOMIZE_CARD_SLOT_NUM][CUSTOMIZE_LANG_NUM] = {
    /* スロットA */
    {"Slot A", "", "", "", "", ("\x83X\x83\x8D\x83" "b\x83gA")},
    /* スロットB */
    {"Slot B", "", "", "", "", ("\x83X\x83\x8D\x83" "b\x83gB")},
};

/* .data 0x1230: the scenes of the module (indexed by g_game_submode - SMD_CUST_TOP). */
static const CustomizeScene s_scenes[CUSTOMIZE_SCENE_NUM] = {
    {"SMD_CUST_TOP", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_CUST_MENU", customize_menu_init, customize_menu_update, customize_menu_exit},
    {"SMD_CUST_MEMCARD_SAVE", customize_card_save_init, customize_card_save_update, customize_card_save_exit},
    {"SMD_CUST_MEMCARD_LOAD", customize_card_load_init, customize_card_load_update, customize_card_load_exit},
    {"SMD_CUST_GARAGE", customize_garage_init, customize_garage_update, customize_garage_exit},
    {"SMD_CUST_FZCAR_SEL", customize_fzcar_init, customize_fzcar_update, customize_fzcar_exit},
    {"SMD_CUST_GARAGE_MENU", customize_garage_menu_init, customize_garage_menu_update, customize_garage_menu_exit},
    {"SMD_CUST_EMB_TOPMENU", emblem_topmenu_init, emblem_topmenu_update, emblem_topmenu_exit},
    {"SMD_CUST_EMB_MENU", emblem_menu_init, emblem_menu_update, emblem_menu_exit},
    {"SMD_CUST_EMB_MAKER", emblem_maker_init, emblem_maker_update, emblem_maker_exit},
    {"SMD_CUST_EMB_PRO", emblem_pro_init, emblem_pro_update, emblem_pro_exit},
    {"SMD_CUST_EMB_MEM", emblem_mem_init, emblem_mem_update, emblem_mem_exit},
    {"SMD_CUST_SHOP_MENU", customize_parts_shop_init, customize_parts_shop_update, customize_parts_shop_exit},
    {"SMD_CUST_PASTE", emb_paste_init, emb_paste_update, emb_paste_exit},
    {"SMD_CUST_MACHINE_NAME", customize_machine_name_init, customize_machine_name_update, customize_machine_name_exit},
    {"SMD_CUST_PILOT_SEL", customize_pilot_sel_init, customize_pilot_sel_update, customize_pilot_sel_exit},
    {"SMD_CUST_PARTS_CUST", customize_parts_cust_init, customize_parts_cust_update, customize_parts_cust_exit},
    {"SMD_CUST_COLCH_MENU", customize_colch_init, customize_colch_update, customize_colch_exit},
    {"SMD_CUST_CAR_SHOP_MENU", customize_car_shop_init, customize_car_shop_update, customize_car_shop_exit},
    {"SMD_CUST_SHOP_TOP", customize_shop_top_init, customize_shop_top_update, customize_shop_top_exit},
    {"SMD_CUST_ITEM_SHOP", customize_item_shop_init, customize_item_shop_update, customize_item_shop_exit},
};

/* .data 0x1748: the debug menu of the four "edit cars" (エディットカー１..４); customize_debug_menu draws no list
 * for it. */
static const CustomizeDebugMenuItem s_debug_menu_edit_cars[] = {
    {2, 3, SMD_CUST_GARAGE_MENU, "\x83\x47\x83\x66\x83\x42\x83\x62\x83\x67\x83\x4A\x81\x5B\x82\x50"},
    {2, 4, SMD_CUST_GARAGE_MENU, "\x83\x47\x83\x66\x83\x42\x83\x62\x83\x67\x83\x4A\x81\x5B\x82\x51"},
    {2, 5, SMD_CUST_GARAGE_MENU, "\x83\x47\x83\x66\x83\x42\x83\x62\x83\x67\x83\x4A\x81\x5B\x82\x52"},
    {2, 6, SMD_CUST_GARAGE_MENU, "\x83\x47\x83\x66\x83\x42\x83\x62\x83\x67\x83\x4A\x81\x5B\x82\x53"},
    {0, 0, -1, ""},
};

/* .data 0x1814: the debug menu of an edit car (SMD_CUST_GARAGE_MENU). */
static const CustomizeDebugMenuItem s_debug_menu_garage[] = {
    /* カラーチェンジ */
    {2, 3, SMD_CUST_COLCH_MENU, "\x83\x4A\x83\x89\x81\x5B\x83\x60\x83\x46\x83\x93\x83\x57"},
    /* マシンカスタマイズ */
    {2, 4, SMD_CUST_PARTS_CUST, "\x83\x7D\x83\x56\x83\x93\x83\x4A\x83\x58\x83\x5E\x83\x7D\x83\x43\x83\x59"},
    /* エンブレムのはりつけ */
    {2, 5, SMD_CUST_PASTE, "\x83\x47\x83\x93\x83\x75\x83\x8C\x83\x80\x82\xCC\x82\xCD\x82\xE8\x82\xC2\x82\xAF"},
    {0, 0, -1, ""},
};

/* .data 0x18A4.. strings of the common machine texture load (customize_garage_load_model) */
static const char s_vehicle_dir[] = "vehicle/";
static const char s_car_common_tex[] = "carcmntex.tpl";
static const char s_parent_dir[] = "..";

/* The presses of the codes: C1_*: a key of the code detector (CODE_KEY_*) on controller 1, C4_*: on all four
 * controllers together. */
#define C1_Z CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_Z, CUSTOMIZE_CODE_PADS_FIRST)
#define C1_X CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_X, CUSTOMIZE_CODE_PADS_FIRST)
#define C1_Y CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_Y, CUSTOMIZE_CODE_PADS_FIRST)
#define C1_LEFT CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_LEFT, CUSTOMIZE_CODE_PADS_FIRST)
#define C1_RIGHT CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_RIGHT, CUSTOMIZE_CODE_PADS_FIRST)
#define C4_Z CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_Z, CUSTOMIZE_CODE_PADS_ALL)
#define C4_X CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_X, CUSTOMIZE_CODE_PADS_ALL)
#define C4_Y CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_Y, CUSTOMIZE_CODE_PADS_ALL)
#define C4_LEFT CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_LEFT, CUSTOMIZE_CODE_PADS_ALL)
#define C4_RIGHT CODE_INPUT_WORD(CODE_INPUT_KIND_PRESS, CODE_KEY_RIGHT, CUSTOMIZE_CODE_PADS_ALL)

/* .data 0xF18: code 0 (customize_shop_apply_code) */
static const u32 s_shop_code_0[] = {C1_X, C1_Y, C1_LEFT, C1_RIGHT, C1_Z, C1_Z, C1_RIGHT, C1_LEFT, C1_Y, C1_X, C1_Z,
                                    C1_Z, C1_Y, C1_Y, C1_RIGHT, C1_RIGHT, C1_RIGHT, CODE_INPUT_END};
/* .data 0xF60: code 1 */
static const u32 s_shop_code_1[] = {C1_Z, C1_Z, C1_Z, C1_X, C1_X, C1_X, C1_X, C1_Y, C1_Y, C1_LEFT, C1_LEFT, C1_RIGHT,
                                    C1_RIGHT, C1_RIGHT, C1_Y, C1_Y, CODE_INPUT_END};
/* .data 0xFA4: code 2 */
static const u32 s_shop_code_2[] = {C1_X, C1_X, C1_LEFT, C1_RIGHT, C1_Y, C1_Z, C1_Z, C1_Y, C1_LEFT, C1_RIGHT, C1_X,
                                    C1_LEFT, C1_RIGHT, C1_Z, C1_X, C1_RIGHT, C1_LEFT, C1_Y, C1_Y, CODE_INPUT_END};
/* .data 0xFF4: code 3 */
static const u32 s_shop_code_3[] = {C4_X, C4_Z, C4_Y, C4_Z, C4_X, C4_Z, C4_Y, C4_X, CODE_INPUT_END};
/* .data 0x1018: code 4 */
static const u32 s_shop_code_4[] = {C4_X, C4_RIGHT, C4_X, C4_Z, C4_Y, C4_LEFT, C4_LEFT, C4_Z, CODE_INPUT_END};
/* .data 0x103C: code 5 */
static const u32 s_shop_code_5[] = {C4_LEFT, C4_RIGHT, C4_Z, C4_RIGHT, C4_LEFT, C4_X, C4_RIGHT, C4_Z, CODE_INPUT_END};
/* .data 0x1060: code 6 */
static const u32 s_shop_code_6[] = {C4_Y, C4_Y, C4_Z, C4_RIGHT, C4_LEFT, C4_Z, C4_X, C4_Y, CODE_INPUT_END};
/* .data 0x1084: code 7 */
static const u32 s_shop_code_7[] = {C4_RIGHT, C4_Z, C4_X, C4_LEFT, C4_LEFT, C4_RIGHT, C4_Z, C4_X, CODE_INPUT_END};
/* .data 0x10A8: code 8 */
static const u32 s_shop_code_8[] = {C1_Z, C1_LEFT, C1_RIGHT, C1_LEFT, C1_Z, C1_Y, C1_X, C1_Z, C1_LEFT, C1_RIGHT,
                                    C1_LEFT, C1_RIGHT, C1_Z, C1_X, C1_Z, C1_X, C1_Z, CODE_INPUT_END};
/* .data 0x10F0: code 9 */
static const u32 s_shop_code_9[] = {C1_X, C1_X, C1_X, C1_Y, C1_X, C1_X, C1_X, C1_Y, C1_Z, C1_Z, C1_LEFT, C1_RIGHT,
                                    C1_LEFT, C1_RIGHT, C1_LEFT, C1_RIGHT, CODE_INPUT_END};

#undef C1_Z
#undef C1_X
#undef C1_Y
#undef C1_LEFT
#undef C1_RIGHT
#undef C4_Z
#undef C4_X
#undef C4_Y
#undef C4_LEFT
#undef C4_RIGHT

/* .data 0x1134: the secret codes of the shop top, in the order of their effects (customize_shop_apply_code). */
static const u32* const s_shop_code_lists[CUSTOMIZE_SHOP_CODE_NUM] = {
    s_shop_code_0, s_shop_code_1, s_shop_code_2, s_shop_code_3, s_shop_code_4,
    s_shop_code_5, s_shop_code_6, s_shop_code_7, s_shop_code_8, s_shop_code_9,
};
/* .data 0x115C: the code table handed to the code detector (code_input_init keeps the pointer). */
static CodeInputTable s_shop_codes = {CUSTOMIZE_SHOP_CODE_NUM, s_shop_code_lists};

/* .data 0x11D0: the model slot of the machines of the F-Zero machine choice (CarModelParams.gma_mask bit). */
static s16 s_fzcar_gma_slot = 1;
/* .data 0x11D4: the archive of the F-Zero machine choice's models (vehicle_sel.arc; -1: none). */
static s32 s_fzcar_archive = -1;
/* .data 0x11D8: the archive of the part models (parts_all.arc; -1: none). */
static s32 s_parts_archive = -1;

/* ---------------------------------------------------------------------------------------------- */
/* .bss                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .bss 0x0: requests the save scene carries out: [0] save the garage to the chosen slot, [1] save the garage
 * with slot CUSTOMIZE_CARD_SLOT_AUTO (nothing sets it). */
static s32 s_save_garage_request[2];
/* .bss 0x8: request to save the game data (the shop). */
static s32 s_save_game_request;
/* .bss 0xC: something was bought in a shop since the shop started (its "new" marks are cleared when the shop
 * ends and the game data is saved). */
static s32 s_shop_bought;
/* .bss 0x10 (in the 0xC-byte object 0xC): the work area of light.c. */
static void* s_light_buf;
/* .bss 0x18 */
CustomizeGarageState g_customize_garage_state;
/* .bss 0x20 */
CustomizeEdit g_customize_edit;
/* .bss 0xF0 */
CustomizeWork g_customize_work;
/* .bss 0x120: the submode a scene changes to once its fade-out has ended (-1: none). */
static s32 s_next_submode;
/* .bss 0x140 */
CustomizeGarage g_customize_garage;
/* .bss 0x20844: the cursor of the shop top (CUSTOMIZE_SHOP_*). */
s16 g_customize_shop_cursor;
/* .bss 0x20848: the colour variant of the part models (1). */
s32 g_customize_color_variant;
/* .bss 0x2084C, 0x20850: the event lists of the module (the scenes, the displays). */
static EventList* s_events_main;
static EventList* s_events_disp;
/* .bss 0x20854 */
SelMachineModel* g_customize_models;
/* .bss 0x20860 */
SelMachineModel g_customize_garage_models[CUSTOMIZE_MACHINE_NUM];
/* .bss 0x21960 */
SelMachineDisp g_customize_garage_disps[CUSTOMIZE_MACHINE_NUM];
/* .bss 0x241E0 */
CarView g_customize_views[CUSTOMIZE_MACHINE_NUM];
/* .bss 0x24370 */
u32 g_customize_tickets;
/* .bss 0x24374, 0x24378: the "saved" callback of the scene that asked for the save, and its argument. */
static CustomizeSavedFunc s_saved_func;
static const s16* s_saved_arg;
/* .bss 0x2437C: the memory card state. */
static CustomizeCard s_card;
/* .bss 0x243A8: cleared whenever a scene fades in or out (nothing in this file reads it). */
s32 g_customize_unk_243A8;
/* .bss 0x243C0: the garage machine as it was when a scene started editing it (restored on cancel). */
static CustomMachine s_machine_backup;
/* .bss 0x2C580: the submode chosen in a debug menu. */
static s16 s_debug_menu_next;
/* .bss 0x2C584 */
MachineMapCell g_customize_machine_map[CUSTOMIZE_MAP_ROWS][CUSTOMIZE_MAP_COLS];
/* .bss 0x2C70C: the sprite category of the machine (s_machine_ctgrs) is loaded. */
static s32 s_machine_ctgr_loaded[CUSTOMIZE_MACHINE_CTGR_NUM];
/* .bss 0x2C7C0 */
SelCustomView g_customize_emblem_views[CUSTOMIZE_MACHINE_NUM];
/* .bss 0x6D8C0 */
SelPartInfo g_customize_part_infos[CUSTOMIZE_PART_INFO_NUM];
/* .bss 0x6DD70: bit n: garage slot n is cleared when the garage scene ends. */
static u32 s_garage_clear_mask;
/* .bss 0x6DD74: the YES / NO cursor of the questions of the garage and of the edit scenes (0: YES). */
static u8 s_choice;
/* .bss 0x6DD78: the camera of the module (0xA8 bytes: a FixCamera and 8 bytes nothing uses). */
static FixCamera s_camera;
/* .bss 0x6DE20 (0xFD40 bytes on the console: the 25 SelMachineDisp and 0x20 bytes nothing uses) */
SelMachineDisp g_customize_part_disps[CUSTOMIZE_PART_DISP_NUM];
/* .bss 0x7DB60: the model parameters of the machines of the F-Zero machine choice. */
static CarModelParams s_fzcar_params[SEL_MACHINE_NUM];
/* .bss 0x7E080: a secret code of the shop top is still being reported (it takes effect once). */
static s32 s_code_held;
/* .bss 0x7E084 */
ShopItem g_customize_shop_items[SHOP_ITEM_NUM];
/* .bss 0x7E23C */
s16 g_customize_shop_item_count;
/* .bss 0x7E240: the part records sorted by kind (customize_sort_part_infos). */
static SelPartInfo s_part_infos_by_kind[SEL_PART_NUM][CUSTOMIZE_PARTS_PER_KIND];
/* .bss 0x7E6F0 */
SelPartInfo g_customize_shop_parts[CUSTOMIZE_PART_INFO_NUM];
/* .bss 0x7EBA0 */
s16 g_customize_shop_part_count;
/* .bss 0x7EBA4, 0x7EBA8: the model (and its part models) the colour change shows the machine with; the machine
 * customize's model to edit the emblems on (customize_edit_model_create). */
static SelMachineModel* s_edit_model;
static SelMachineDisp* s_edit_disp;
/* .bss 0x7EBAC */
s16 g_customize_pilot_unlocked_count;
/* .bss 0x7EBB0 */
s16 g_customize_pilots[SEL_MACHINE_NUM];
/* .bss 0x7EC02 */
s16 g_customize_pilot_count;
/* .bss 0x7EC04 */
s32 g_customize_query_shown;
/* .bss 0x7EC08 (the first halfword of a 0x150-byte object; nothing reads the rest): the colour component value
 * of the last frame of the colour change. */
static s16 s_colch_prev_value;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* port: main_rel 0x545B8 (sprite_order_draw) is declared without the event argument; called through this
 * wrapper ("DrawOrdSys"). */
static void customize_draw_order_event(void* arg) {
    (void)arg;
    sprite_order_draw();
}

/* The font settings of the latin languages: kerning, half-width spaces, tighter lines. */
static inline void customize_font_latin_style(void) {
    if (g_language != CUSTOMIZE_LANG_JAPANESE) {
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_space_scale(0.5f);
        font_print_set_gap(-1.0f, 4.0f);
    }
}

/* Puts the name of the current memory card slot for (up to three) "SLOT" in text. */
static inline void customize_replace_slot(char* buf, const char* text) {
    customize_str_replace(buf, text, s_slot_word, s_slot_names[s_card.slot][g_language]);
    customize_str_replace(buf, buf, s_slot_word, s_slot_names[s_card.slot][g_language]);
    customize_str_replace(buf, buf, s_slot_word, s_slot_names[s_card.slot][g_language]);
}

/* Left / right move the cursor of a two-way choice (YES / NO, slot A / B). */
static inline void customize_choice_input(u8* choice, s16 chan) {
    PadButtons* pad = &g_pad_buttons[chan];

    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        *choice = 0;
        sound_se_play(CUSTOMIZE_SE_CARD_CURSOR);
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        *choice = 1;
        sound_se_play(CUSTOMIZE_SE_CARD_CURSOR);
    }
}

/* Whether the scenes wait: for a transition that holds them, or for a fade. */
static inline BOOL customize_is_busy(void) {
    u32 trans = g_customize_work.trans.flags;

    if ((trans & CUSTOMIZE_TRANS_ACTIVE) && !(trans & CUSTOMIZE_TRANS_NO_BLOCK) &&
        !(g_customize_work.flags & CUSTOMIZE_FLAG_NO_BLOCK)) {
        return TRUE;
    }
    return fade_is_active() != 0 ? TRUE : FALSE;
}

/* The start of the scene updates: the original asks for the fade state here and ignores the answer. */
static inline void customize_poll_fade(void) {
    if (s_next_submode == -1) {
        (void)fade_is_active();
    }
}

/* The YES / NO input of a question (s_choice, 0: YES; B answers NO): whether A or B answered it. */
static inline BOOL customize_query_answered(s16 chan) {
    PadButtons* pad;

    customize_choice_input(&s_choice, chan);
    pad = &g_pad_buttons[chan];
    if (pad->pressed & PAD_BUTTON_B) {
        s_choice = 1;
    }
    return (pad->pressed & PAD_BUTTON_A) || (pad->pressed & PAD_BUTTON_B);
}

/* A part colour as the console reads it from memory as one big-endian word (0xRRGGBBnn), and back. */
static inline u32 customize_color_to_u32(GXColor color) {
    return ((u32)color.r << 24) | ((u32)color.g << 16) | ((u32)color.b << 8) | (u32)color.a;
}
/* Unpacks a part colour word (0xRRGGBBAA, as machine_color_get_default returns it) into a GXColor. */
static inline GXColor customize_color_from_u32(u32 value) {
    GXColor color;

    color.r = (u8)(value >> 24);
    color.g = (u8)(value >> 16);
    color.b = (u8)(value >> 8);
    color.a = (u8)value;
    return color;
}

/* The position of the edited machine's part of kind `kind` in the part list of the kind (count: not found). */
static inline s16 customize_part_list_find(s16 kind) {
    CustomizePartList* list = &g_customize_edit.part_lists[kind];
    s16 i;

    for (i = 0; i < list->count; i++) {
        if (list->ids[i] == g_customize_edit.parts[kind].part_id) {
            break;
        }
    }
    return i;
}

/* Removes the display event of the current scene. */
static inline void customize_kill_disp_event(void) {
    if (s_disp_event != -1) {
        event_set_list(s_events_disp);
        event_kill(s_disp_event);
        s_disp_event = -1;
    }
}

/* The parts of g_customize_edit set to the first unlocked part of each kind in its default colour, and the default
 * pilot. (Code customize_edit_load_machine repeats three times; the original has no such function.) */
static inline void customize_edit_set_default_parts(void) {
    s16 kind;
    s16 color;
    s32 next;

    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        g_customize_edit.part_index[kind] = 0;
        g_customize_edit.parts[kind].part_id = (u8)sel_get_part_of_kind(kind, g_customize_edit.part_index[kind]);
        while (progress_is_part_unlocked(g_customize_edit.parts[kind].part_id) == 0) {
            s32 last = sel_get_part_kind_num(kind) - 1;

            next = g_customize_edit.part_index[kind] + 1;
            if (next > last) {
                next = 0;
            } else if (next < 0) {
                next = sel_get_part_kind_num(kind) - 1;
            }
            g_customize_edit.part_index[kind] = (s16)next;
            g_customize_edit.parts[kind].part_id = (u8)sel_get_part_of_kind(kind, g_customize_edit.part_index[kind]);
        }
        for (color = 0; color < SEL_PART_COLOR_NUM; color++) {
            g_customize_edit.parts[kind].color[color] =
                customize_color_from_u32(machine_color_get_default(g_customize_edit.parts[kind].part_id, color));
        }
    }
    g_customize_edit.pilot = CUSTOMIZE_PILOT_DEFAULT;
}

/* ---------------------------------------------------------------------------------------------- */
/* The edited machine                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* Copies the parts of garage slot `machine` into g_customize_edit (see customize/customize.h). (The first function of
 * the module's text, before the prolog.) */
/* @orig customize 0x00000000 */
void customize_edit_load_machine(s16 machine, s32 check_unlocked) {
    CustomMachine* custom = &g_customize_garage.machines[machine];
    s32 reset;
    s16 kind;

    if (custom->flags & CUSTOM_MACHINE_FLAG_VALID) {
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            /* built from parts */
            reset = FALSE;
            mem_copy_fast(g_customize_edit.parts, custom->parts, sizeof(g_customize_edit.parts));
            for (kind = 0; kind < SEL_PART_NUM; kind++) {
                g_customize_edit.part_index[kind] =
                    sel_get_part_index_in_kind(g_customize_edit.parts[kind].part_id, kind);
                if (g_customize_edit.part_index[kind] == -1) {
                    reset = TRUE;
                }
                if (check_unlocked != 0 && progress_is_part_unlocked(g_customize_edit.parts[kind].part_id) == 0) {
                    reset = TRUE;
                }
                if (reset == TRUE) {
                    customize_edit_set_default_parts();
                    return;
                }
            }
            if (check_unlocked != 0 && car_pilot_is_selectable(custom->base_machine) == 0) {
                g_customize_edit.pilot = CUSTOMIZE_PILOT_DEFAULT;
                return;
            }
            g_customize_edit.pilot = custom->base_machine;
        } else {
            customize_edit_set_default_parts();
            g_customize_edit.pilot = custom->base_machine;
        }
    } else {
        customize_edit_set_default_parts();
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Module                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the event lists, the driver hooks, the machine models and views, the sprites, the light, the
 * camera, the tickets of the shop, and the machine and course archives the module needs. The module starts with
 * the top menu. */
/* @orig customize 0x0000042C */
void customize_prolog(void) {
    Vec eye = {0.0f, 10.0f, 10.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    ShopItem item;
    char tpl_path[0x20];
    char gma_path[0x20];
    u16 i;
    s16 j;
    u16 width;
    u16 height;
    s16 course;

    mem_set_fast(&g_customize_shop_cursor, 0, sizeof(g_customize_shop_cursor));
    g_customize_color_variant = 1;
    sound_open();
    /* port: the console allocates 0x9BC bytes (EVENT_LIST_SIZE with the console Event size) */
    s_events_main = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(CUSTOMIZE_EVENT_NUM), s_file_name, 954);
    s_events_disp = alloc_malloc(g_main_heap, EVENT_LIST_SIZE(CUSTOMIZE_EVENT_NUM), s_file_name, 955);
    event_init(s_events_main, CUSTOMIZE_EVENT_NUM);
    event_init(s_events_disp, CUSTOMIZE_EVENT_NUM);
    g_submode_timer = 0;
    g_submode_cursor = 0;
    event_set_list(s_events_main);
    event_set_list(s_events_disp);
    event_add("DrawOrdSys", customize_draw_order_event, NULL, CUSTOMIZE_EVENT_LEVEL_DRAW_ORDER);
    camera_create(s_events_main, s_events_disp);
    avdisp_set_ambient(0.25f, 0.25f, 0.25f);
    OSReport("Start Customize : %d\n", g_main_loop_count);
    g_game_next_submode = SMD_CUST_MENU;
    g_customize_work.flags |= CUSTOMIZE_FLAG_FIRST_LOAD;
    g_driver_module_frame = customize_frame;
    g_driver_module_tasks = customize_run_tasks;
    g_driver_scene_start = customize_scene_start;

    /* port: 0xAE40 bytes on the console (41 SelMachineModel of 0x440 bytes) */
    g_customize_models = alloc_malloc(g_main_heap, sizeof(SelMachineModel) * SEL_MACHINE_NUM, s_file_name, 1005);
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        memset(&g_customize_models[i], 0, sizeof(SelMachineModel));
        g_customize_models[i].archive = -1;
    }
    mem_set_fast(g_customize_garage_models, 0, sizeof(g_customize_garage_models));
    g_customize_garage_models[0].archive = -1;
    g_customize_garage_models[1].archive = -1;
    g_customize_garage_models[2].archive = -1;
    g_customize_garage_models[3].archive = -1;
    mem_set_fast(g_customize_garage_disps, 0, sizeof(g_customize_garage_disps));
    emblem_set_context(g_customize_garage.emblem_images, s_events_main, s_events_disp);
    emb_paste_set_events(s_events_main, s_events_disp);
    for (j = 0; j < CUSTOMIZE_MACHINE_NUM; j++) {
        height = video_get_xfb_height();
        width = video_get_fb_width();
        car_view_init(&g_customize_views[j], width, height);
        car_view_alloc_tex(&g_customize_views[j]);
    }
    bitmap_load_ctgr(BITMAP_CTGR_SEL);
    bitmap_load_ctgr(BITMAP_CTGR_SELFA);
    bitmap_load_ctgr(BITMAP_CTGR_GAR);
    game_load_extra_gma(1);
    game_load_extra_gma(3);
    s_light_buf = alloc_malloc(g_main_heap, light_set_limits(0x20, 0x20, 0x40), s_file_name, 1039);
    light_init(s_light_buf);
    event_set_list(s_events_disp);
    event_add("LightMain", light_reset, s_light_buf, CUSTOMIZE_EVENT_LEVEL_LIGHT);
    customize_camera_init(&eye, &at);

    g_customize_work.chan = 0;
    g_customize_work.machine = 0;
    g_customize_work.language = (s16)g_language;
    g_customize_tickets = g_game_progress.tickets > PROGRESS_TICKETS_MAX ? PROGRESS_TICKETS_MAX
                                                                          : g_game_progress.tickets;
    load_request_file(s_vehicle_sel_arc, 2);
    load_request_file(s_parts_all_arc, 2);
    /* the course previews of the courses the shop sells */
    for (j = 0; j < SHOP_ITEM_NUM; j++) {
        shop_item_get(j, &item);
        if (item.type == SHOP_ITEM_COURSE) {
            course = item.param;
            if (course >= 0) {
                sprintf(tpl_path, "%s/selst%02d.tpl.lz", "stage", course);
                sprintf(gma_path, "%s/selst%02d.gma.lz", "stage", course);
                load_request_file(tpl_path, 1);
                load_request_file(gma_path, 1);
            }
        }
    }
}

/* Driver hook, every frame: the transition counter; in the top menu B leaves the module (fade out, then back to
 * the mode menu after 16 frames). */
/* @orig customize 0x00000844 */
void customize_frame(void) {
    cdisp_frame_update();
    customize_trans_update();
    if (g_game_submode == SMD_CUST_MENU) {
        if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_submode_timer = 16;
            sound_se_play(CUSTOMIZE_SE_CANCEL);
            g_sound_bgm_flags |= CUSTOMIZE_BGM_FADE_OUT;
        }
        if (g_submode_timer > 0) {
            if (--g_submode_timer == 0) {
                g_game_next_mode = MD_SEL;
            }
        }
    }
}

/* Driver hook: runs the two event lists and the camera. */
/* @orig customize 0x000008F8 */
void customize_run_tasks(void) {
    event_set_list(s_events_main);
    event_run();
    debug_set_event_flag();
    camera_state_update();
    event_set_list(s_events_disp);
    event_run();
}

/* Module end: frees the events, the light, the models and views and the sprites, clears the garage data and
 * stops the sounds; the machine archives may be thrown away again. */
/* @orig customize 0x00000944 */
void customize_epilog(void) {
    u16 i;

    screen2d_set_fade_alpha(0.0f);
    debug_clear_frame_flag();
    event_set_list(s_events_main);
    event_kill_all();
    event_set_list(s_events_disp);
    event_kill_all();
    camera_destroy();
    alloc_free(g_main_heap, s_light_buf, s_file_name, 1118);
    s_light_buf = NULL;
    alloc_free(g_main_heap, s_events_main, s_file_name, 1121);
    alloc_free(g_main_heap, s_events_disp, s_file_name, 1122);
    OSReport("End   Customize : %d\n", g_main_loop_count);
    alloc_free(g_main_heap, g_customize_models, s_file_name, 1125);
    g_customize_models = NULL;
    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++) {
        car_view_free_tex(&g_customize_views[i]);
    }
    bitmap_unload_ctgr(BITMAP_CTGR_SEL);
    bitmap_unload_ctgr(BITMAP_CTGR_GAR);
    game_free_extra_gma(1);
    game_free_extra_gma(3);
    mem_set_fast(g_customize_garage.machines, 0, sizeof(g_customize_garage.machines));
    emb_paste_clear_events();
    emblem_clear_context();
    g_submode_cursor = 0;
    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    sound_close();
    load_make_temporary(s_vehicle_sel_arc);
    load_make_temporary(s_parts_all_arc);
}

/* "Saved" callback of the F-Zero machine choice: the slot holds a stock machine. */
/* @orig customize 0x00000AF8 */
s32 customize_machine_set_stock(const s16* machine) {
    CustomMachine* custom = &g_customize_garage.machines[*machine];

    custom->flags |= CUSTOM_MACHINE_FLAG_VALID;
    custom->flags &= ~CUSTOM_MACHINE_FLAG_PARTS;
    return 0;
}

/* "Saved" callback of the machine customize and the colour change: the slot holds a machine built from parts. */
/* @orig customize 0x00000B30 */
s32 customize_machine_set_parts(const s16* machine) {
    CustomMachine* custom = &g_customize_garage.machines[*machine];

    custom->flags |= CUSTOM_MACHINE_FLAG_VALID;
    custom->flags |= CUSTOM_MACHINE_FLAG_PARTS;
    return 0;
}

/* "Saved" callback of the garage's clear: the slot is empty. */
/* @orig customize 0x00000B68 */
s32 customize_machine_clear(const s16* machine) {
    CustomMachine* custom = &g_customize_garage.machines[*machine];

    custom->flags &= ~CUSTOM_MACHINE_FLAG_PARTS;
    custom->flags &= ~CUSTOM_MACHINE_FLAG_VALID;
    return 0;
}

/* Driver hook: starts the scene of g_game_submode (its update and exit functions go to the driver). */
/* @orig customize 0x00000BA0 */
void customize_scene_start(void) {
    const CustomizeScene* scene = &s_scenes[g_game_submode - SMD_CUST_TOP];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* dst = src with its first `find` replaced by `replace` (src may be dst; at most 0x3FF characters). The same
 * function as main.rel's memcard_str_replace. */
/* @orig customize 0x00000BFC */
void customize_str_replace(char* dst, const char* src, const char* find, const char* replace) {
    char buf[0x400];
    char* hit;
    size_t find_len;
    size_t head;

    strcpy(buf, src);
    hit = strstr(buf, find);
    if (hit == NULL) {
        strcpy(dst, buf);
        return;
    }
    find_len = strlen(find);
    if (hit != buf) {
        head = (size_t)(hit - buf);
        strncpy(dst, buf, head);
        dst[head] = '\0';
    } else {
        dst[0] = '\0';
    }
    strcat(dst, replace);
    strcat(dst, hit + find_len);
}

/* A memory card message (with the slot name for "SLOT") in a window at the top of the screen; the long "not
 * enough free space" text is drawn smaller. */
/* @orig customize 0x00000CB4 */
void customize_draw_card_message(const char* text) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};
    char buf[0x400];

    font_set_proportional(1);
    font_set_spacing(1.5f);
    font_print_reset();
    font_print_set_gap(-1.0f, 8.0f);
    customize_font_latin_style();
    customize_replace_slot(buf, text);
    if (text == s_text_card_no_space[g_language]) {
        font_draw_text_window(&color, buf, 320.0f, 150.0f, 0.09f, 30.0f, 0.55f);
    } else {
        font_draw_text_window(&color, buf, 320.0f, 150.0f, 0.09f, 30.0f, 0.75f);
    }
    font_set_proportional(0);
    font_set_spacing(0.0f);
}

/* YES / NO of a question, the chosen one (*choice: 0 YES, 1 NO) in a pulsing glow frame. */
/* @orig customize 0x00000E64 */
void customize_draw_yes_no(const u8* choice) {
    GXColor glow_a = {0xA0, 0x50, 0x50, 0x00};
    GXColor glow_b = {0xA0, 0xA0, 0xA0, 0x00};
    GXColor pulse = color_pulse_now(&glow_a, &glow_b, 1.0f);

    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    customize_font_latin_style();
    font_print_set_pos(288.0f, 320.0f);
    font_print_set_align(FONT_ALIGN_RIGHT | FONT_ALIGN_MIDDLE);
    if (*choice == 0) {
        font_glow_frame_begin();
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_z(0.08f);
        font_printf("%s", s_text_yes[g_language]);
        font_glow_frame_draw(pulse, 0.09f, 10.0f);
    } else {
        font_print_set_color((GXColor){0x70, 0x70, 0x70, 0x00});
        font_print_set_color_add((GXColor){0x00, 0x00, 0x00, 0x00});
        font_print_set_z(0.08f);
        font_printf("%s", s_text_yes[g_language]);
    }
    font_print_set_pos(352.0f, 320.0f);
    font_print_set_align(FONT_ALIGN_MIDDLE);
    if (*choice == 0) {
        font_print_set_color((GXColor){0x70, 0x70, 0x70, 0x00});
        font_print_set_color_add((GXColor){0x00, 0x00, 0x00, 0x00});
        font_print_set_z(0.08f);
        font_printf("%s", s_text_no[g_language]);
    } else {
        font_glow_frame_begin();
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_print_set_z(0.08f);
        font_printf("%s", s_text_no[g_language]);
        font_glow_frame_draw(pulse, 0.09f, 10.0f);
    }
}

/* Slot A / Slot B of the slot choice, the chosen one (*slot) in a pulsing glow frame. */
/* @orig customize 0x000010A4 */
void customize_draw_slot_choice(const u8* slot) {
    GXColor glow_a = {0xA0, 0x50, 0x50, 0x00};
    GXColor glow_b = {0xA0, 0xA0, 0xA0, 0x00};
    GXColor pulse = color_pulse_now(&glow_a, &glow_b, 1.0f);

    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(0.09f);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    customize_font_latin_style();
    font_print_set_pos(288.0f, 300.0f);
    font_print_set_align(FONT_ALIGN_RIGHT | FONT_ALIGN_MIDDLE);
    if (*slot == CUSTOMIZE_CARD_SLOT_A) {
        font_glow_frame_begin();
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_printf("%s", s_slot_names[CUSTOMIZE_CARD_SLOT_A][g_language]);
        font_glow_frame_draw(pulse, 0.09f, 10.0f);
    } else {
        font_print_set_color((GXColor){0x70, 0x70, 0x70, 0x00});
        font_print_set_color_add((GXColor){0x00, 0x00, 0x00, 0x00});
        font_printf("%s", s_slot_names[CUSTOMIZE_CARD_SLOT_A][g_language]);
    }
    font_print_set_pos(352.0f, 300.0f);
    font_print_set_align(FONT_ALIGN_MIDDLE);
    if (*slot == CUSTOMIZE_CARD_SLOT_A) {
        font_print_set_color((GXColor){0x70, 0x70, 0x70, 0x00});
        font_print_set_color_add((GXColor){0x00, 0x00, 0x00, 0x00});
        font_printf("%s", s_slot_names[CUSTOMIZE_CARD_SLOT_B][g_language]);
    } else {
        font_glow_frame_begin();
        font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        font_printf("%s", s_slot_names[CUSTOMIZE_CARD_SLOT_B][g_language]);
        font_glow_frame_draw(pulse, 0.09f, 10.0f);
    }
}

/* The window of the memory card messages and questions. */
/* @orig customize 0x000012D4 */
void customize_draw_message_window(void) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};

    font_draw_window(&color, 320.0f, 240.0f, 500.0f, 300.0f, 0.1f);
}

/* A memory card text (with the slot name for "SLOT"), centred on (320, y). */
/* @orig customize 0x0000131C */
void customize_print_card_text(s32 y, const char* text) {
    char buf[0x400];

    font_set_proportional(1);
    font_set_spacing(1.5f);
    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(0.09f);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_set_pos(320.0f, (f32)y);
    font_print_set_gap(-1.0f, 8.0f);
    customize_font_latin_style();
    customize_replace_slot(buf, text);
    font_print(buf);
    font_set_proportional(0);
    font_set_spacing(0.0f);
}

/* customize_draw_yes_no for the emblem paste editor. */
/* @orig customize 0x000014C4 */
void customize_paste_draw_yes_no(const u8* choice) {
    customize_draw_yes_no(choice);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_MEMCARD_LOAD: the garage load                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: fades in, the memory card display, the menu sprites, the garage music. */
/* @orig customize 0x000014E4 */
void customize_card_load_init(void) {
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    custom_memcard_init(s_events_main, s_events_disp);
    event_set_list(s_events_disp);
    s_card_disp_event = event_add("CustomizeMemcardDisp", cdisp_memcard_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    bitmap_load_ctgr(BITMAP_CTGR_CUS);
    bitmap_load_ctgr(BITMAP_CTGR_SELGF);
    s_card.state = CUSTOMIZE_CARD_START;
    s_card.prev_state = 0xFF;
    s_card.state_frames = 0;
    sound_bgm_change(g_sound_streams->adxt[0], CUSTOMIZE_BGM_GARAGE);
    s_card.attempts = 0;
}

/* The garage load: finds the memory card (asks for the slot if both hold one), loads the garage file or offers
 * to create it, and handles the errors; the garage (SMD_CUST_GARAGE) follows, with slot CUSTOMIZE_CARD_SLOT_NONE
 * if the garage data will not be saved. The messages slide in from the right during the first 10 frames of a
 * state. */
/* @orig customize 0x000015A0 */
void customize_card_load_update(void) {
    s16 chan = g_customize_work.chan;
    PadButtons* pad;
    f32 t;
    f32 inv;
    char text[0x400];

    if (memcard_get_busy() != 0) {
        return;
    }
    /* s_card.state_frames counts the frames since the last state change. */
    s_card.state_frames++;
    if (s_card.state != s_card.prev_state) {
        s_card.prev_state = s_card.state;
        s_card.state_frames = 0;
    }
    /* The first 10 frames of a state: the messages slide in from the right and fade in. */
    if (s_card.state_frames < 10) {
        t = (f32)s_card.state_frames / 10.0f;
        inv = 1.0f - t;
        sprite_set_global_offset((s32)(320.0f * inv * inv), 0);
        sprite_set_global_alpha(t * t);
    } else {
        sprite_set_global_offset(0, 0);
        sprite_set_global_alpha(1.0f);
    }

    switch (s_card.state) {
        /* A new load attempt: clears the space info and the garage machines, starts on slot A, counts the attempt. */
        case CUSTOMIZE_CARD_START:
            s_card.file_found = 0;
            s_card.free_blocks = 0;
            s_card.free_files = 0;
            s_card.slot = CUSTOMIZE_CARD_SLOT_A;
            s_card.state = CUSTOMIZE_CARD_SELECT_SLOT;
            mem_set_fast(g_customize_garage.machines, 0, sizeof(g_customize_garage.machines));
            s_card.attempts++;
            break;

        /* Chooses the card. A broken or wrongly encoded card still goes to the load on the first attempt, to the
         * broken-card message on a later one. */
        case CUSTOMIZE_CARD_SELECT_SLOT:
            /* Both slots are ready: the player picks one. */
            if (memcard_card_ready(CUSTOMIZE_CARD_SLOT_A) && memcard_card_ready(CUSTOMIZE_CARD_SLOT_B)) {
                if (s_card.state_frames == 0) {
                    sound_se_play(CUSTOMIZE_SE_MESSAGE);
                }
                customize_draw_message_window();
                customize_print_card_text(220, s_text_card_select_slot[g_language]);
                customize_draw_slot_choice(&s_card.slot);
                customize_choice_input(&s_card.slot, chan);
                pad = &g_pad_buttons[chan];
                /* A checks the chosen card; B goes back to the customize menu (SMD_CUST_MENU). */
                if (pad->pressed & PAD_BUTTON_A) {
                    sound_se_play(CUSTOMIZE_SE_CARD_YES);
                    s_card.result = memcard_mount_check(s_card.slot);
                    memcard_unmount(s_card.slot);
                    if (s_card.result == CARD_RESULT_BROKEN || s_card.result == CARD_RESULT_ENCODING) {
                        if (s_card.attempts > 1) {
                            s_card.state = CUSTOMIZE_CARD_BROKEN_START;
                        } else {
                            s_card.state = CUSTOMIZE_CARD_LOAD_START;
                        }
                    } else if (s_card.result == CARD_RESULT_READY || s_card.result == CARD_RESULT_NOCARD) {
                        s_card.state = CUSTOMIZE_CARD_CHECK;
                    } else if (s_card.result == CARD_RESULT_WRONGDEVICE) {
                        s_card.state = CUSTOMIZE_CARD_WRONG_DEVICE_START;
                    } else {
                        s_card.state = CUSTOMIZE_CARD_BROKEN_START;
                    }
                } else if (pad->pressed & PAD_BUTTON_B) {
                    g_game_next_submode = SMD_CUST_MENU;
                }
            /* Only slot A is ready: check it. */
            } else if (memcard_card_ready(CUSTOMIZE_CARD_SLOT_A)) {
                s_card.slot = CUSTOMIZE_CARD_SLOT_A;
                s_card.result = memcard_mount_check(CUSTOMIZE_CARD_SLOT_A);
                memcard_unmount(s_card.slot);
                if (s_card.result == CARD_RESULT_BROKEN || s_card.result == CARD_RESULT_ENCODING) {
                    if (s_card.attempts > 1) {
                        s_card.state = CUSTOMIZE_CARD_BROKEN_START;
                    } else {
                        s_card.state = CUSTOMIZE_CARD_LOAD_START;
                    }
                } else if (s_card.result == CARD_RESULT_READY) {
                    s_card.state = CUSTOMIZE_CARD_CHECK;
                } else if (s_card.result == CARD_RESULT_WRONGDEVICE) {
                    s_card.state = CUSTOMIZE_CARD_WRONG_DEVICE_START;
                } else {
                    s_card.state = CUSTOMIZE_CARD_BROKEN_START;
                }
            /* Only slot B is ready: check it. */
            } else if (memcard_card_ready(CUSTOMIZE_CARD_SLOT_B)) {
                s_card.slot = CUSTOMIZE_CARD_SLOT_B;
                s_card.result = memcard_mount_check(CUSTOMIZE_CARD_SLOT_B);
                memcard_unmount(s_card.slot);
                if (s_card.result == CARD_RESULT_BROKEN || s_card.result == CARD_RESULT_ENCODING) {
                    if (s_card.attempts > 1) {
                        s_card.state = CUSTOMIZE_CARD_BROKEN_START;
                    } else {
                        s_card.state = CUSTOMIZE_CARD_LOAD_START;
                    }
                } else if (s_card.result == CARD_RESULT_READY) {
                    s_card.state = CUSTOMIZE_CARD_CHECK;
                } else if (s_card.result == CARD_RESULT_WRONGDEVICE) {
                    s_card.state = CUSTOMIZE_CARD_WRONG_DEVICE_START;
                } else {
                    s_card.state = CUSTOMIZE_CARD_BROKEN_START;
                }
            /* Neither slot is ready: the no-card message. */
            } else {
                s_card.state = CUSTOMIZE_CARD_NO_CARD_START;
            }
            break;

        case CUSTOMIZE_CARD_CHECK:
            s_card.state = CUSTOMIZE_CARD_CHECK_SPACE;
            break;

        case CUSTOMIZE_CARD_CHECK_SPACE:
            if (memcard_card_ready(s_card.slot) == 0) {
                s_card.state = CUSTOMIZE_CARD_NO_CARD_START;
                break;
            }
            /* Card ready: load the garage file if it exists, else offer to create one if there is room for it, else the
             * no-space message. */
            if (memcard_get_card_state(s_card.slot) == CARD_RESULT_READY) {
                memcard_check_space(s_card.slot);
                memcard_get_space_info(MEMCARD_FILE_GARAGE, &s_card.file_found, &s_card.free_blocks,
                                       &s_card.free_files);
                if (s_card.file_found) {
                    s_card.state = CUSTOMIZE_CARD_LOAD_START;
                } else if (s_card.free_blocks >= CUSTOMIZE_GARAGE_FILE_BLOCKS && s_card.free_files > 0) {
                    s_card.state = CUSTOMIZE_CARD_CREATE_QUERY_START;
                } else {
                    s_card.state = CUSTOMIZE_CARD_NO_SPACE_START;
                }
            } else {
                s_card.state = CUSTOMIZE_CARD_NO_CARD_START;
            }
            break;

        /* Broken card: the attempt count starts again and the question starts on NO. */
        case CUSTOMIZE_CARD_BROKEN_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.attempts = 0;
            s_card.choice = 1;
            s_card.state = CUSTOMIZE_CARD_BROKEN;
            break;

        /* Corrupted (CARD_RESULT_BROKEN / CARD_RESULT_ENCODING) or damaged card: YES continues without saving, NO asks
         * for another card. */
        case CUSTOMIZE_CARD_BROKEN:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            if (s_card.result == CARD_RESULT_ENCODING || s_card.result == CARD_RESULT_BROKEN) {
                customize_draw_card_message(s_text_card_corrupted[g_language]);
            } else {
                customize_draw_card_message(s_text_card_damaged[g_language]);
            }
            customize_print_card_text(240, s_text_card_continue_query[g_language]);
            customize_draw_yes_no(&s_card.choice);
            customize_choice_input(&s_card.choice, chan);
            if (g_pad_buttons[chan].pressed & PAD_BUTTON_A) {
                if (s_card.choice == 0) {
                    sound_se_play(CUSTOMIZE_SE_CARD_YES);
                    s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
                    s_card.state = CUSTOMIZE_CARD_WITHOUT_SAVE;
                } else {
                    sound_se_play(CUSTOMIZE_SE_CARD_NO);
                    s_card.state = CUSTOMIZE_CARD_INSERT_START;
                }
            }
            break;

        case CUSTOMIZE_CARD_WRONG_DEVICE_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.choice = 1;
            s_card.state = CUSTOMIZE_CARD_WRONG_DEVICE;
            break;

        case CUSTOMIZE_CARD_WRONG_DEVICE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_draw_card_message(s_text_card_wrong_device[g_language]);
            customize_print_card_text(280, s_text_card_continue_or_retry[g_language]);
            /* A continues without saving, Y asks to insert a card. */
            /* the original reads the buttons of controller 0 here */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
                s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
                s_card.state = CUSTOMIZE_CARD_WITHOUT_SAVE;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_Y) {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
                s_card.state = CUSTOMIZE_CARD_INSERT_START;
            }
            break;

        case CUSTOMIZE_CARD_NO_CARD_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
            s_card.state = CUSTOMIZE_CARD_NO_CARD;
            break;

        /* The no-card message; when the timer runs out, the garage without a card (CUSTOMIZE_CARD_SLOT_NONE). */
        case CUSTOMIZE_CARD_NO_CARD:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_print_card_text(240, s_text_card_no_card[g_language]);
            if (s_card.timer-- < 0) {
                s_card.slot = CUSTOMIZE_CARD_SLOT_NONE;
                g_game_next_submode = SMD_CUST_GARAGE;
            }
            break;

        case CUSTOMIZE_CARD_CHECK_FILE_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.state = CUSTOMIZE_CARD_CHECK_FILE;
            break;

        case CUSTOMIZE_CARD_CHECK_FILE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.file_found) {
                s_card.state = CUSTOMIZE_CARD_LOAD_START;
            } else {
                s_card.state = CUSTOMIZE_CARD_NO_FILE_WAIT;
            }
            break;

        case CUSTOMIZE_CARD_LOAD_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            custom_memcard_load_garage(g_customize_garage.machines, s_card.slot);
            s_card.state = CUSTOMIZE_CARD_LOAD_WAIT;
            break;

        case CUSTOMIZE_CARD_LOAD_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.result = memcard_get_last_result();
            /* A failed load clears the machines again and starts a new attempt. */
            if (s_card.result != 0) {
                mem_set_fast(g_customize_garage.machines, 0, sizeof(g_customize_garage.machines));
                s_card.state = CUSTOMIZE_CARD_START;
            } else {
                s_card.state = CUSTOMIZE_CARD_LOAD_DONE;
            }
            break;

        case CUSTOMIZE_CARD_LOAD_DONE:
            g_game_next_submode = SMD_CUST_GARAGE;
            break;

        case CUSTOMIZE_CARD_NO_FILE_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.state = CUSTOMIZE_CARD_NO_FILE;
            break;

        case CUSTOMIZE_CARD_NO_FILE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.free_blocks >= CUSTOMIZE_GARAGE_FILE_BLOCKS && s_card.free_files > 0) {
                s_card.state = CUSTOMIZE_CARD_CREATE_QUERY_START;
            } else {
                s_card.state = CUSTOMIZE_CARD_NO_SPACE_START;
            }
            break;

        /* The create question starts on YES. */
        case CUSTOMIZE_CARD_CREATE_QUERY_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.choice = 0;
            s_card.state = CUSTOMIZE_CARD_CREATE_QUERY;
            break;

        case CUSTOMIZE_CARD_CREATE_QUERY:
            if (memcard_get_busy() != 0) {
                break;
            }
            /* The card was removed: ask to insert one. */
            if (memcard_has_card(s_card.slot) == 0) {
                s_card.state = CUSTOMIZE_CARD_INSERT_START;
                break;
            }
            /* Shows the free blocks and asks whether to create the garage file. */
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            sprintf(text, s_text_card_free_blocks[g_language], s_card.free_blocks);
            customize_draw_card_message(text);
            customize_print_card_text(240, s_text_card_create_query[g_language]);
            customize_draw_yes_no(&s_card.choice);
            customize_choice_input(&s_card.choice, chan);
            /* YES creates the file; NO shows the not-created message. */
            if (g_pad_buttons[chan].pressed & PAD_BUTTON_A) {
                if (s_card.choice == 0) {
                    sound_se_play(CUSTOMIZE_SE_CARD_YES);
                    s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
                    s_card.state = CUSTOMIZE_CARD_CREATE_START;
                } else {
                    sound_se_play(CUSTOMIZE_SE_CARD_NO);
                    s_card.state = CUSTOMIZE_CARD_CREATE_DECLINED_START;
                }
            }
            break;

        /* The no-space question starts on NO. */
        case CUSTOMIZE_CARD_NO_SPACE_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.choice = 1;
            s_card.state = CUSTOMIZE_CARD_NO_SPACE;
            break;

        /* Not enough room for the garage file: ask whether to continue without saving. */
        case CUSTOMIZE_CARD_NO_SPACE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_draw_card_message(s_text_card_no_space[g_language]);
            customize_print_card_text(240, s_text_card_continue_query[g_language]);
            customize_draw_yes_no(&s_card.choice);
            customize_choice_input(&s_card.choice, chan);
            /* YES continues without saving; NO asks to insert a card. */
            if (g_pad_buttons[chan].pressed & PAD_BUTTON_A) {
                if (s_card.choice == 0) {
                    sound_se_play(CUSTOMIZE_SE_CARD_YES);
                    s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
                    s_card.state = CUSTOMIZE_CARD_WITHOUT_SAVE;
                } else {
                    sound_se_play(CUSTOMIZE_SE_CARD_NO);
                    s_card.state = CUSTOMIZE_CARD_INSERT_START;
                }
            }
            break;

        /* Continue without saving (from the broken-card, wrong-device and no-space questions): the not-created message,
         * then the garage without a card. */
        case CUSTOMIZE_CARD_WITHOUT_SAVE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_print_card_text(240, s_text_card_not_created[g_language]);
            if (s_card.timer-- < 0) {
                s_card.slot = CUSTOMIZE_CARD_SLOT_NONE;
                g_game_next_submode = SMD_CUST_GARAGE;
            }
            break;

        /* Saves the garage to the card; this creates the garage file. */
        case CUSTOMIZE_CARD_CREATE_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            custom_memcard_save_garage(g_customize_garage.machines, s_card.slot);
            s_card.state = CUSTOMIZE_CARD_CREATE_WAIT;
            break;

        /* Saved: the garage; on an error a new attempt starts. */
        case CUSTOMIZE_CARD_CREATE_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (memcard_get_last_result() == 0) {
                g_game_next_submode = SMD_CUST_GARAGE;
            } else {
                s_card.state = CUSTOMIZE_CARD_START;
            }
            break;

        case CUSTOMIZE_CARD_CREATE_DECLINED_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
            s_card.state = CUSTOMIZE_CARD_CREATE_DECLINED;
            break;

        /* The player declined to create the file: the not-created message, then the garage; the slot stays set. */
        case CUSTOMIZE_CARD_CREATE_DECLINED:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_print_card_text(240, s_text_card_not_created[g_language]);
            if (s_card.timer-- < 0) {
                g_game_next_submode = SMD_CUST_GARAGE;
            }
            break;

        case CUSTOMIZE_CARD_INSERT_START:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.state = CUSTOMIZE_CARD_INSERT;
            break;

        /* Insert-card prompt: A starts a new attempt, B cancels. */
        case CUSTOMIZE_CARD_INSERT:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_draw_card_message(s_text_card_insert[g_language]);
            customize_print_card_text(260, s_text_card_ready_query[g_language]);
            pad = &g_pad_buttons[chan];
            if (pad->pressed & PAD_BUTTON_A) {
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
                s_card.state = CUSTOMIZE_CARD_START;
            } else if (pad->pressed & PAD_BUTTON_B) {
                s_card.timer = CUSTOMIZE_CARD_MSG_FRAMES;
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
                s_card.state = CUSTOMIZE_CARD_CANCELED;
            }
            break;

        /* The cancel message; when the timer runs out, the not-loaded message. */
        case CUSTOMIZE_CARD_CANCELED:
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_print_card_text(240, s_text_card_canceled[g_language]);
            if (s_card.timer-- < 0) {
                s_card.state = CUSTOMIZE_CARD_NOT_LOADED;
            }
            break;

        /* Not-loaded message: A goes to the garage without a card. */
        case CUSTOMIZE_CARD_NOT_LOADED:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.state_frames == 0) {
                sound_se_play(CUSTOMIZE_SE_MESSAGE);
            }
            customize_draw_message_window();
            customize_print_card_text(210, s_text_card_not_loaded[g_language]);
            customize_print_card_text(320, s_text_press_a[g_language]);
            if (g_pad_buttons[chan].pressed & PAD_BUTTON_A) {
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
                s_card.slot = CUSTOMIZE_CARD_SLOT_NONE;
                g_game_next_submode = SMD_CUST_GARAGE;
            }
            break;

        default:
            break;
    }
    sprite_set_global_offset(0, 0);
    sprite_set_global_alpha(1.0f);
}

/* Scene end: the memory card display goes; at the end of the first load of the module the menu sprites are
 * loaded once more. */
/* @orig customize 0x000033A0 */
void customize_card_load_exit(void) {
    custom_memcard_exit();
    if (s_card_disp_event != -1) {
        event_set_list(s_events_disp);
        event_kill(s_card_disp_event);
        s_card_disp_event = -1;
    }
    if (g_customize_work.flags & CUSTOMIZE_FLAG_FIRST_LOAD) {
        bitmap_load_ctgr(BITMAP_CTGR_CUS);
        bitmap_load_ctgr(BITMAP_CTGR_SELGF);
    }
    g_customize_work.flags &= CUSTOMIZE_FLAG_KEEP_MASK;
}

/* After a save: frees what the scene that asked for the save kept loaded (CUSTOMIZE_FLAG_SAVE_*) unless the next
 * submode returns to that scene, removes its display, and clears the flags. */
/* @orig customize 0x00003438 */
void customize_release_saved_scene(void) {
    u32 flags = g_customize_work.flags;

    if ((flags & CUSTOMIZE_FLAG_SAVE_PARTS) && g_game_next_submode != SMD_CUST_PARTS_CUST) {
        customize_parts_unload();
        customize_kill_disp_event();
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_COLCH) && g_game_next_submode != SMD_CUST_COLCH_MENU) {
        customize_colch_unload();
        customize_kill_disp_event();
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_FZCAR) && g_game_next_submode != SMD_CUST_FZCAR_SEL) {
        customize_fzcar_unload();
        customize_kill_disp_event();
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_PASTE) && g_game_next_submode != SMD_CUST_PASTE) {
        customize_kill_disp_event();
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_GARAGE) && g_game_next_submode != SMD_CUST_GARAGE) {
        customize_garage_free_models();
        customize_kill_disp_event();
    } else if (flags & CUSTOMIZE_FLAG_SAVE_SHOP) {
        bitmap_unload_ctgr(BITMAP_CTGR_SHOP);
        customize_kill_disp_event();
    }
    g_customize_work.flags &= CUSTOMIZE_FLAG_KEEP_MASK;
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_MEMCARD_SAVE: the save                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: the memory card display, and the display of the scene that asked for the save (loaded again if
 * it was freed). */
/* @orig customize 0x0000368C */
void customize_card_save_init(void) {
    u32 flags;

    s_card.save_game = 0;
    s_card.save_started = 0;
    custom_memcard_init(s_events_main, s_events_disp);
    flags = g_customize_work.flags;
    s_next_submode = -1;
    if ((flags & CUSTOMIZE_FLAG_SAVE_PARTS) && s_disp_event == -1) {
        customize_parts_load();
        s_disp_event = event_add("CD_PartsSelDisp", cdisp_parts_sel_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_COLCH) && s_disp_event == -1) {
        customize_colch_load();
        s_disp_event = event_add("CD_ColChgDisp", cdisp_colch_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_FZCAR) && s_disp_event == -1) {
        customize_fzcar_load();
        s_disp_event = event_add("CD_FZCarSelDisp", cdisp_fzcar_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_PASTE) && s_disp_event == -1) {
        /* the paste editor keeps nothing to show */
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_GARAGE) && s_disp_event == -1) {
        customize_garage_load_models();
        s_disp_event = event_add("CD_SaveNoSel", cdisp_garage_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    } else if ((flags & CUSTOMIZE_FLAG_SAVE_SHOP) && s_disp_event == -1) {
        bitmap_load_ctgr(BITMAP_CTGR_SHOP);
        s_disp_event = event_add("CD_ShopTopDisp", cdisp_shop_top_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    }
}

/* Starts the requested save (the garage to the chosen slot, or the game data), waits for it, then goes on to
 * s_saved_next_submode (the garage by default). */
/* @orig customize 0x0000381C */
void customize_card_save_update(void) {
    if (custom_memcard_is_busy() != 0) {
        return;
    }
    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    if (s_save_garage_request[0] != 0) {
        s_card.save_started = 1;
        s_save_garage_request[0] = 0;
        custom_memcard_save_garage(g_customize_garage.machines, s_card.slot);
    } else if (s_save_garage_request[1] != 0) {
        s_card.save_started = 1;
        s_save_garage_request[1] = 0;
        custom_memcard_save_garage(g_customize_garage.machines, CUSTOMIZE_CARD_SLOT_AUTO);
    } else if (s_save_game_request != 0) {
        s_card.save_game = 1;
        s_card.save_started = 1;
        s_save_game_request = 0;
        custom_memcard_save_game();
    } else if (custom_memcard_is_busy() == 0) {
        s_next_submode = SMD_CUST_GARAGE;
        if (s_saved_next_submode != -1) {
            s_next_submode = s_saved_next_submode;
            s_saved_next_submode = -1;
        }
        if ((s_next_submode == SMD_CUST_GARAGE && !(g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_GARAGE)) ||
            (g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_SHOP)) {
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
        } else if (s_next_submode == SMD_CUST_GARAGE && (g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_GARAGE)) {
            g_customize_work.flags |= CUSTOMIZE_FLAG_GARAGE_KEEP;
        }
    }
}

/* Scene end: a failed (or not started) garage save restores the machine as it was; a failed game data save
 * restores the progress; a save that worked calls the "saved" callback and keeps the machine. */
/* @orig customize 0x000039F0 */
void customize_card_save_exit(void) {
    if ((memcard_last_failed() == 1 && s_card.save_game == 0) || s_card.save_started == 0) {
        mem_copy_fast(&g_customize_garage.machines[g_customize_work.machine], &s_machine_backup, sizeof(CustomMachine));
    } else if (memcard_last_failed() != 0 && s_card.save_game != 0) {
        progress_store_to_save();
    } else {
        if (s_saved_func != NULL) {
            s_saved_func(s_saved_arg);
            s_saved_func = NULL;
        }
        mem_copy_fast(&s_machine_backup, &g_customize_garage.machines[g_customize_work.machine], sizeof(CustomMachine));
    }
    custom_memcard_exit();
    customize_release_saved_scene();
}

/* A debug menu (the list `items`, max: the last cursor position): the cursor in g_submode_cursor; A opens the
 * chosen submode, B (controller 0) cancel_submode, both after a 15 / 16 frame fade-out. The list is not drawn for
 * s_debug_menu_edit_cars. */
/* @orig customize 0x00003AE8 */
void customize_debug_menu(s16 max, const CustomizeDebugMenuItem* items, s16 cancel_submode) {
    s16 chan = g_customize_work.chan;
    u16 i = 0;
    PadButtons* pad;
    s16 move;
    s32 cursor;
    f32 x;
    f32 y;

    if (fade_is_active() == 0 && !(g_pad_buttons[chan].stick & PAD_TRIGGER_R_ANALOG)) {
        if (items != NULL) {
            move = 0;
            pad = &g_pad_buttons[g_customize_work.chan];
            if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT) ||
                (pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
                move = -1;
            }
            if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT) ||
                (pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
                move++;
            }
            cursor = g_submode_cursor + move;
            if (cursor > max) {
                cursor = 0;
            } else if (cursor < 0) {
                cursor = max;
            }
            g_submode_cursor = (u8)cursor;
        }
        if (g_pad_buttons[chan].pressed & PAD_BUTTON_A) {
            s_debug_menu_next = items[g_submode_cursor].submode;
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            s_leave_timer = 15;
            g_sound_bgm_flags |= CUSTOMIZE_BGM_FADE_OUT;
        }
    }
    if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_sound_bgm_flags |= CUSTOMIZE_BGM_FADE_OUT;
        s_leave_timer = 16;
        s_debug_menu_next = cancel_submode;
    }
    if (s_leave_timer > 0) {
        if (--s_leave_timer == 0) {
            g_game_next_submode = s_debug_menu_next;
            customize_edit_load_machine(g_customize_work.machine, 1);
            return;
        }
    }
    font_print_reset();
    font_print_set_shadow_params(2, 2, 1.0f);
    if (items == s_debug_menu_edit_cars) {
        return;
    }
    for (i = 0; items[i].submode != -1; i++) {
        x = (f32)(items[i].col * 24 + 50);
        y = (f32)(items[i].row * 24 + 50);
        font_print_set_pos(x, y);
        font_printf("%s", items[i].name);
        if (i == g_submode_cursor) {
            font_print_set_pos(x - 24.0f - 4.0f, y);
            font_print_set_color((GXColor){0xFF, 0x00, 0x00, 0x00});
            font_print("\x81\x84"); /* ＞ */
            font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
        }
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_MENU: the top menu                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: fades in, the menu display ("CustomizeTopDisp"), the menu music and sprites. */
/* @orig customize 0x00003E58 */
void customize_menu_init(void) {
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    g_customize_unk_243A8 = 0;
    g_customize_fzcar_machine = -1;
    event_set_list(s_events_disp);
    if (s_disp_event == -1) {
        s_disp_event = event_add("CustomizeTopDisp", cdisp_top_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    }
    sound_bgm_change(g_sound_streams->adxt[0], CUSTOMIZE_BGM_MENU);
    s_next_submode = -1;
    bitmap_load_ctgr(BITMAP_CTGR_CUS);
    bitmap_load_ctgr(BITMAP_CTGR_SELGF);
}

/* Left / right choose garage, emblem or shop; A opens it (the garage through its memory card load), B goes to
 * the memory card load too (customize_frame leaves the module on B meanwhile). */
/* @orig customize 0x00003F20 */
void customize_menu_update(void) {
    s16 decide;
    s16 move;
    s32 cursor;
    PadButtons* pad;

    customize_poll_fade();
    /* Waits while a holding transition or a fade runs. */
    if (customize_is_busy()) {
        return;
    }
    /* After the fade out, the chosen scene starts. */
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    decide = 0;
    move = 0;
    pad = &g_pad_buttons[g_customize_work.chan];
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        move = -1;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        move++;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    /* Three entries (garage, emblem, shop); the cursor wraps around. */
    cursor = g_customize_work.menu_cursor + move;
    if (cursor > 2) {
        cursor = 0;
    } else if (cursor < 0) {
        cursor = 2;
    }
    g_customize_work.menu_cursor = (s16)cursor;
    if (pad->pressed & PAD_BUTTON_A) {
        decide = 1;
        sound_se_play(CUSTOMIZE_SE_DECIDE);
    } else if (pad->pressed & PAD_BUTTON_B) {
        sound_se_play(CUSTOMIZE_SE_CANCEL);
        decide = -1;
    }
    if (decide != 0) {
        fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
    }
    /* B and the garage both go through the memory card load. */
    if (decide == -1) {
        s_next_submode = SMD_CUST_MEMCARD_LOAD;
    } else if (decide == 1) {
        switch (g_customize_work.menu_cursor) {
            case 0:
                s_next_submode = SMD_CUST_MEMCARD_LOAD;
                break;
            case 1:
                s_next_submode = SMD_CUST_EMB_MAKER;
                break;
            case 2:
                s_next_submode = SMD_CUST_SHOP_TOP;
                break;
            default:
                s_next_submode = SMD_CUST_MEMCARD_LOAD;
                break;
        }
    }
}

/* Scene end: the menu display and sprites go. */
/* @orig customize 0x000041B0 */
void customize_menu_exit(void) {
    customize_kill_disp_event();
    bitmap_unload_ctgr(BITMAP_CTGR_CUS);
    bitmap_unload_ctgr(BITMAP_CTGR_SELGF);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_FZCAR_SEL: the F-Zero machine choice                                                  */
/* ---------------------------------------------------------------------------------------------- */

/* Loads what the machine choice shows: the models and the sprites of every machine. */
/* @orig customize 0x00004218 */
void customize_fzcar_load(void) {
    s32 i;

    customize_fzcar_load_models();
    /* (unrolled in the original) */
    for (i = 0; i < CUSTOMIZE_MACHINE_CTGR_NUM; i++) {
        bitmap_load_ctgr(s_machine_ctgrs[i]);
    }
}

/* Scene start: fades in with the machine choice display (not when coming back from a save), makes the garage
 * slot a stock machine, fills the machine map with the unlocked machines and scrolls it to the cursor. */
/* @orig customize 0x00004380 */
void customize_fzcar_init(void) {
    s16 chan = g_customize_work.chan;
    s16 row;
    s16 col;
    s16 min_row;
    s16 max_row;

    if (g_game_prev_submode != SMD_CUST_MEMCARD_SAVE) {
        fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
        if (s_disp_event == -1) {
            av_wait_draw_done();
            s_disp_event = event_add("CD_FZCarSelDisp", cdisp_fzcar_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
        }
        customize_fzcar_load();
        g_customize_edit.map_scroll = 0;
    }
    customize_machine_set_stock(&g_customize_work.machine);
    machine_map_init_unlocked(g_customize_machine_order[1], CUSTOMIZE_MAP_LIST_NUM, g_customize_machine_map,
                              CUSTOMIZE_MAP_ROWS, CUSTOMIZE_MAP_COLS);
    g_race_setup.main_port = (u8)chan;
    if (g_customize_fzcar_machine == -1) {
        g_customize_fzcar_machine = CUSTOMIZE_FZCAR_DEFAULT;
    } else {
        do {
            machine_map_find(&row, &col, g_customize_fzcar_machine, 0, g_customize_machine_map, CUSTOMIZE_MAP_ROWS,
                             CUSTOMIZE_MAP_COLS);
            customize_get_visible_rows(&min_row, &max_row, CUSTOMIZE_MAP_VISIBLE_ROWS);
            if (row < min_row || row > max_row) {
                g_customize_edit.map_scroll--;
            }
        } while (row < min_row || row > max_row);
    }
    s_next_submode = -1;
}

/* The input of the machine choice: the cursor on the machine map (scrolling it), the garage slot takes the
 * machine under the cursor if it is unlocked. Returns CUSTOMIZE_FZCAR_* (0: nothing). */
/* @orig customize 0x00004538 */
s16 customize_fzcar_input(void) {
    /* The machine under the cursor before this frame's move (for the jump checks and the cursor sound). */
    s16 prev = g_customize_fzcar_machine;
    s16 chan = g_customize_work.chan;
    s16 result = 0;
    s16 slot = g_customize_work.machine;
    s16 drow = 0;
    s16 dcol = 0;
    s32 has_extra = 0;
    s16 i;
    s16 machine;
    s16 row;
    s16 col;
    s16 min_row;
    s16 max_row;
    PadButtons* pad;
    CustomMachine* custom;

    /* Whether an extra machine is unlocked: it changes where down jumps from the end of a row. */
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        if ((car_pilot_get_flags(i) & CUSTOMIZE_PILOT_FLAG_EXTRA) && progress_is_pilot_unlocked(i)) {
            has_extra = 1;
            break;
        }
    }
    pad = &g_pad_buttons[chan];
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        drow = -1;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        drow++;
    }
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        dcol = -1;
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        dcol++;
    }
    /* Move the cursor on the machine map, then the jumps down from the end of a row. */
    if (dcol != 0 || drow != 0) {
        machine = machine_map_move_clamp(g_customize_fzcar_machine, drow, dcol, g_customize_machine_map,
                                         CUSTOMIZE_MAP_ROWS, CUSTOMIZE_MAP_COLS);
        g_customize_fzcar_machine = machine;
        if (!has_extra) {
            /* down from the end of a row that did not move: to machine 30 */
            if (((u16)(machine - CUSTOMIZE_FZCAR_ROW_END_FIRST) <= 2 || machine == CUSTOMIZE_FZCAR_ROW_END_LAST) &&
                drow > 0 && prev == machine) {
                g_customize_fzcar_machine = CUSTOMIZE_FZCAR_JUMP_TARGET;
            }
        } else if (machine == CUSTOMIZE_FZCAR_EXTRA_FROM && drow > 0 && prev == machine) {
            g_customize_fzcar_machine = CUSTOMIZE_FZCAR_EXTRA_TARGET;
        }
    }
    if (prev != g_customize_fzcar_machine) {
        sound_se_play(CUSTOMIZE_SE_CURSOR);
    }
    /* Scroll the map when the cursor leaves the visible rows. */
    machine_map_find(&row, &col, g_customize_fzcar_machine, 0, g_customize_machine_map, CUSTOMIZE_MAP_ROWS,
                     CUSTOMIZE_MAP_COLS);
    customize_get_visible_rows(&min_row, &max_row, CUSTOMIZE_MAP_VISIBLE_ROWS);
    if (row < min_row || row > max_row) {
        customize_trans_start(drow, 0, (s16)(drow * 10), CUSTOMIZE_TRANS_MAP_SCROLL);
        g_customize_edit.map_scroll -= drow;
    }
    /* The garage slot takes the machine under the cursor if it is unlocked, else the backup's machine. */
    custom = &g_customize_garage.machines[slot];
    if (progress_is_pilot_unlocked(g_customize_fzcar_machine)) {
        custom->base_machine = (u8)g_customize_fzcar_machine;
        custom->id = (u8)g_customize_fzcar_machine;
    } else {
        custom->base_machine = s_machine_backup.base_machine;
        custom->id = s_machine_backup.base_machine;
    }
    /* Only an unlocked machine that differs from the backup can be saved: START / Y saves and stays, A saves and
     * goes back to the garage. */
    if (progress_is_pilot_unlocked(g_customize_fzcar_machine) && customize_machine_changed(g_customize_work.machine) == 1) {
        pad = &g_pad_buttons[chan];
        if ((pad->pressed & PAD_BUTTON_START) || (pad->pressed & PAD_BUTTON_Y)) {
            result = CUSTOMIZE_FZCAR_SAVE_STAY;
            sound_se_play(CUSTOMIZE_SE_DECIDE);
        } else if (pad->pressed & PAD_BUTTON_A) {
            result = CUSTOMIZE_FZCAR_SAVE_GARAGE;
            sound_se_play(CUSTOMIZE_SE_DECIDE);
        }
    }
    /* B cancels; it wins over a save press in the same frame. */
    if (g_pad_buttons[chan].pressed & PAD_BUTTON_B) {
        result = CUSTOMIZE_FZCAR_CANCEL;
        sound_se_play(CUSTOMIZE_SE_CANCEL);
    }
    return result;
}

/* B restores the garage slot and goes back to the garage; A / START / Y save the slot (then the garage, or back
 * here). */
/* @orig customize 0x000048E0 */
void customize_fzcar_update(void) {
    s16 result;

    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    result = customize_fzcar_input();
    if (result == CUSTOMIZE_FZCAR_CANCEL) {
        mem_copy_fast(&g_customize_garage.machines[g_customize_work.machine], &s_machine_backup, sizeof(CustomMachine));
        s_next_submode = SMD_CUST_GARAGE;
        return;
    }
    switch (result) {
        case CUSTOMIZE_FZCAR_SAVE_STAY:
            s_save_garage_request[0] = 1;
            s_next_submode = SMD_CUST_MEMCARD_SAVE;
            mode_set_draw_early(1);
            s_saved_func = customize_machine_set_stock;
            s_saved_next_submode = SMD_CUST_FZCAR_SEL;
            s_saved_arg = &g_customize_work.machine;
            g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_FZCAR;
            break;
        case CUSTOMIZE_FZCAR_SAVE_GARAGE:
            s_save_garage_request[0] = 1;
            s_next_submode = SMD_CUST_MEMCARD_SAVE;
            mode_set_draw_early(1);
            s_saved_func = customize_machine_set_stock;
            s_saved_next_submode = SMD_CUST_GARAGE;
            s_saved_arg = &g_customize_work.machine;
            g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_FZCAR;
            break;
    }
}

/* Frees what customize_fzcar_load loaded. */
/* @orig customize 0x00004A84 */
void customize_fzcar_unload(void) {
    s32 i;

    customize_fzcar_free_models();
    /* (unrolled in the original) */
    for (i = 0; i < CUSTOMIZE_MACHINE_CTGR_NUM; i++) {
        bitmap_unload_ctgr(s_machine_ctgrs[i]);
    }
}

/* Scene end: frees the machine choice unless a save shows it. */
/* @orig customize 0x00004BEC */
void customize_fzcar_exit(void) {
    if (!(g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_FZCAR)) {
        customize_fzcar_unload();
        customize_kill_disp_event();
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_GARAGE: the garage                                                                    */
/* ---------------------------------------------------------------------------------------------- */

/* Loads the models of the garage machines (customize_garage_load_model), the sprites of the stock machines' base
 * machines, and sets up the emblem views of the machines that carry emblems. */
/* @orig customize 0x00004C58 */
void customize_garage_load_models(void) {
    s16 i;
    u8 id;
    CustomMachine* custom;
    SelCustomView* view;
    SelMachineModel* model;
    SelMachineDisp* disp;

    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++) {
        customize_garage_load_model(i);
    }
    /* The sprite category of each valid stock machine's base machine, loaded once per base machine. */
    mem_set_fast(s_machine_ctgr_loaded, 0, sizeof(s_machine_ctgr_loaded));
    custom = g_customize_garage.machines;
    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++, custom++) {
        if ((custom->flags & CUSTOM_MACHINE_FLAG_VALID) && !(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            if (s_machine_ctgr_loaded[custom->base_machine] == 0) {
                bitmap_load_ctgr(s_machine_ctgrs[custom->base_machine]);
                s_machine_ctgr_loaded[custom->base_machine] = 1;
            }
        }
    }

    mem_set_fast(g_customize_emblem_views, 0, sizeof(g_customize_emblem_views));
    custom = g_customize_garage.machines;
    view = g_customize_emblem_views;
    model = g_customize_garage_models;
    disp = g_customize_garage_disps;
    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++, custom++, view++, model++, disp++) {
        id = custom->id;
        view->flags = SEL_CUSTOM_VIEW_FLAG_HIDDEN;
        if (custom->emblem_count == 0 || !(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
            continue;
        }
        /* Built from parts: the model is drawn from its parts; a stock machine takes its base machine's id for the
         * setup. */
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            model->flags = SEL_MACHINE_MODEL_FLAG_PARTS;
            custom->emblem_part_count = 3;
            model->custom = disp;
        } else {
            custom->id = custom->base_machine;
            if (custom->id == CAR_MACHINE_EMBLEM_3) {
                custom->emblem_part_count = 3;
            } else if (custom->id == CAR_MACHINE_EMBLEM_2) {
                custom->emblem_part_count = 2;
            } else {
                custom->emblem_part_count = 1;
            }
        }
        /* Loads the emblem models (once) and sets up the emblem view. */
        if (custom->emblem_count != 0 && custom->emblem_count <= 4) {
            if (model->emblem_set == NULL) {
                model->emblem_set = car_emblem_load(custom, 2);
            }
            view->proj_num = EMBLEM_PROJ_NUM;
            view->model = model;
            view->draw_depth = emblem_draw_depth_model;
            view->draw_part = emblem_draw_part;
            view->is_ready = emblem_view_is_ready;
            view->skip_draw = NULL;
            model->model_slot = 1;
            view->flags = CUSTOMIZE_VIEW_FLAG_SET_UP;
            emblem_view_setup(custom, view);
            /* Afterwards the model loses the parts flag and display again, or the stock machine gets its id back. */
            if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
                model->flags &= ~SEL_MACHINE_MODEL_FLAG_PARTS;
                model->custom = NULL;
            } else {
                custom->id = id;
            }
        }
    }
}

/* Scene start: the part records, the garage models (kept when coming back from a save of the garage), fades in
 * with the garage display and music. */
/* @orig customize 0x00004F08 */
void customize_garage_init(void) {
    s16 i;
    SelPartInfo* info;

    g_customize_garage_state.frames = 10;
    customize_edit_load_machine(g_customize_work.machine, 1);
    info = g_customize_part_infos;
    for (i = 0; i < (s16)sel_get_part_num(); i++, info++) {
        sel_get_part_info(i, info);
    }
    customize_sort_part_infos();
    if (g_game_prev_submode == SMD_CUST_MEMCARD_SAVE && (g_customize_work.flags & CUSTOMIZE_FLAG_GARAGE_KEEP)) {
        customize_garage_free_models();
        customize_garage_load_models();
        g_customize_work.flags &= ~CUSTOMIZE_FLAG_GARAGE_KEEP;
    } else {
        customize_garage_load_models();
        fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
        if (s_disp_event == -1) {
            av_wait_draw_done();
            s_disp_event = event_add("CD_SaveNoSel", cdisp_garage_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
        }
        sound_bgm_change(g_sound_streams->adxt[0], CUSTOMIZE_BGM_GARAGE);
    }
    s_next_submode = -1;
    g_customize_work.garage_level = CUSTOMIZE_GARAGE_SLOTS;
    if (g_game_prev_submode != SMD_CUST_MEMCARD_SAVE || !(g_customize_work.flags & CUSTOMIZE_FLAG_GARAGE_KEEP)) {
        emblem_show();
        s_garage_clear_mask = 0;
    }
}

/* The input of the garage: on the slots, left / right turn the garage (customize_trans_start), A enters the slot's
 * menu, B leaves; in a slot's menu, left / right choose (an empty slot: build from parts / take an F-Zero machine; a
 * machine built from parts: parts / colours / emblems / clear; a stock machine: emblems / clear), A decides, B
 * goes back. Returns CUSTOMIZE_GARAGE_* (0: nothing). */
/* @orig customize 0x00005070 */
s16 customize_garage_input(void) {
    s16 result = 0;
    s16 prev_machine = -1;
    s16 chan;
    s16 move;
    s16 frames;
    s32 next;
    s16 from;
    s16 to;
    s16 lo;
    s16 hi;
    s16 prev;
    PadButtons* pad;
    CustomMachine* custom;

    chan = g_customize_work.chan;
    frames = g_customize_garage_state.frames + 1;
    g_customize_garage_state.frames = frames < 10 ? frames : 10;
    switch (g_customize_work.garage_level) {
        /* Slot level: left / right turn the garage to the next slot, A opens the slot's menu, B leaves. */
        case CUSTOMIZE_GARAGE_SLOTS:
            move = 0;
            pad = &g_pad_buttons[chan];
            if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
                move = -1;
            }
            if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
                move++;
            }
            if (move != 0) {
                sound_se_play(CUSTOMIZE_SE_CURSOR);
                prev_machine = g_customize_work.machine;
                /* Four slots (CUSTOMIZE_MACHINE_NUM); the slot index wraps around. */
                next = g_customize_work.machine + move;
                if (next > CUSTOMIZE_MACHINE_NUM - 1) {
                    next = 0;
                } else if (next < 0) {
                    next = CUSTOMIZE_MACHINE_NUM - 1;
                }
                g_customize_work.machine = (s16)next;
            }
            /* Loads the slot's machine into g_customize_edit every frame. */
            customize_edit_load_machine(g_customize_work.machine, 1);
            /* The slot changed: turn the garage and stop this frame. */
            if (prev_machine != -1) {
                /* turn the garage the short way round */
                to = (s16)(s_garage_slot_angles[g_customize_work.machine] * 90);
                from = (s16)(s_garage_slot_angles[prev_machine] * 90);
                if (move < 0 && from < to) {
                    from += 360;
                }
                if (move > 0 && from > to) {
                    to += 360;
                }
                customize_trans_start((s16)(move * 5), from, to, CUSTOMIZE_TRANS_GARAGE_TURN);
                return 0;
            }
            pad = &g_pad_buttons[chan];
            if (pad->pressed & PAD_BUTTON_A) {
                g_customize_work.garage_level++;
                sound_se_play(CUSTOMIZE_SE_DECIDE);
                customize_trans_start(1, 0, 16, CUSTOMIZE_TRANS_GARAGE_IN);
            } else if (pad->pressed & PAD_BUTTON_B) {
                sound_se_play(CUSTOMIZE_SE_CANCEL);
                result = CUSTOMIZE_GARAGE_CANCEL;
            }
            break;

        /* The menu of the chosen slot. */
        case CUSTOMIZE_GARAGE_MENU:
            custom = &g_customize_garage.machines[g_customize_work.machine];
            /* Options: empty slot 0..1, built from parts 0..3, stock machine 2..3 (emblems / clear). */
            if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
                lo = 0;
                hi = 1;
            } else if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
                lo = 0;
                hi = 3;
            } else {
                lo = 2;
                hi = 3;
            }
            if (g_customize_work.garage_cursor[g_customize_work.garage_level] < lo) {
                g_customize_work.garage_cursor[g_customize_work.garage_level] = lo;
            } else if (g_customize_work.garage_cursor[g_customize_work.garage_level] > hi) {
                g_customize_work.garage_cursor[g_customize_work.garage_level] = hi;
            }
            move = 0;
            pad = &g_pad_buttons[chan];
            prev = g_customize_work.garage_cursor[g_customize_work.garage_level];
            if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
                move = -1;
            }
            if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
                move++;
            }
            next = g_customize_work.garage_cursor[g_customize_work.garage_level] + move;
            if (next < lo) {
                next = lo;
            } else if (next > hi) {
                next = hi;
            }
            g_customize_work.garage_cursor[g_customize_work.garage_level] = (s16)next;
            if (prev != g_customize_work.garage_cursor[g_customize_work.garage_level]) {
                sound_se_play(CUSTOMIZE_SE_CURSOR);
            }
            pad = &g_pad_buttons[chan];
            if (pad->pressed & PAD_BUTTON_A) {
                /* Empty slot: build from parts or take an F-Zero machine. */
                if (!(g_customize_garage.machines[g_customize_work.machine].flags & CUSTOM_MACHINE_FLAG_VALID)) {
                    switch (g_customize_work.garage_cursor[g_customize_work.garage_level]) {
                        case 0:
                            result = CUSTOMIZE_GARAGE_NEW_PARTS;
                            break;
                        case 1:
                            result = CUSTOMIZE_GARAGE_NEW_FZCAR;
                            break;
                    }
                } else {
                    /* A machine: parts / colours / emblems / clear (the clear question starts on NO); the level goes
                     * back to the slots. */
                    switch (g_customize_work.garage_cursor[g_customize_work.garage_level]) {
                        case 0:
                            result = CUSTOMIZE_GARAGE_EDIT_PARTS;
                            break;
                        case 1:
                            result = CUSTOMIZE_GARAGE_EDIT_COLOR;
                            break;
                        case 2:
                            result = CUSTOMIZE_GARAGE_EDIT_EMBLEM;
                            break;
                        case 3:
                            g_customize_garage_state.clear_query = 0;
                            result = CUSTOMIZE_GARAGE_CLEAR;
                            s_choice = 1;
                            break;
                    }
                    g_customize_work.garage_level = CUSTOMIZE_GARAGE_SLOTS;
                }
                sound_se_play(CUSTOMIZE_SE_DECIDE);
            } else if (pad->pressed & PAD_BUTTON_B) {
                /* B goes back to the slot level. */
                g_customize_work.garage_level--;
                sound_se_play(CUSTOMIZE_SE_CANCEL);
                customize_trans_start(1, 0, 16, CUSTOMIZE_TRANS_GARAGE_OUT);
            }
            break;
    }
    return result;
}

/* The garage: the "Clearing registration. OK?" question, or the garage input; the chosen action backs the
 * machine up and fades out to its scene (a clear saves the garage first). B goes back to the top menu. */
/* @orig customize 0x00005500 */
void customize_garage_update(void) {
    s16 chan = g_customize_work.chan;
    s16 result;
    PadButtons* pad;

    customize_poll_fade();
    /* Waits while a holding transition or a fade runs. */
    if (customize_is_busy()) {
        return;
    }
    /* A next scene was chosen: unless the garage is being saved, the display event and the garage models go first. */
    if (s_next_submode != -1) {
        if (!(g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_GARAGE)) {
            customize_kill_disp_event();
            customize_garage_free_models();
        }
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    /* The "Clearing registration. OK?" question is up: draw it and wait for A or B. */
    if (g_customize_garage_state.clear_query) {
        customize_draw_message_window();
        customize_print_card_text(220, s_text_clear_query[g_language]);
        customize_draw_yes_no(&s_choice);
        customize_choice_input(&s_choice, chan);
        pad = &g_pad_buttons[chan];
        if (pad->pressed & PAD_BUTTON_B) {
            s_choice = 1;
        }
        if (!(pad->pressed & PAD_BUTTON_A) && !(pad->pressed & PAD_BUTTON_B)) {
            return;
        }
        g_customize_garage_state.clear_query = 0;
        /* NO (or B) restarts the garage scene. */
        if (s_choice != 0) {
            sound_se_play(CUSTOMIZE_SE_CANCEL);
            s_next_submode = SMD_CUST_GARAGE;
            return;
        }
        result = CUSTOMIZE_GARAGE_CLEAR;
        sound_se_play(CUSTOMIZE_SE_DECIDE);
    } else {
        /* Otherwise the garage input; a clear first opens the question. */
        result = customize_garage_input();
        if (result == CUSTOMIZE_GARAGE_CLEAR && g_customize_garage_state.clear_query == 0) {
            g_customize_garage_state.clear_query = 1;
            return;
        }
    }
    /* B on the slot level goes back to the top menu. */
    if (result == CUSTOMIZE_GARAGE_CANCEL) {
        s_next_submode = SMD_CUST_MENU;
        return;
    }
    /* The chosen action backs the machine up (s_machine_backup: a cancel or a failed save restores it). */
    if (result != 0) {
        mem_copy_fast(&s_machine_backup, &g_customize_garage.machines[g_customize_work.machine], sizeof(CustomMachine));
    }
    switch (result) {
        case CUSTOMIZE_GARAGE_NEW_PARTS:
            s_next_submode = SMD_CUST_PARTS_CUST;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_GARAGE_NEW_FZCAR:
            s_next_submode = SMD_CUST_FZCAR_SEL;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_GARAGE_EDIT_PARTS:
            s_next_submode = SMD_CUST_PARTS_CUST;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_GARAGE_EDIT_COLOR:
            s_next_submode = SMD_CUST_COLCH_MENU;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_GARAGE_EDIT_EMBLEM:
            s_next_submode = SMD_CUST_PASTE;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_GARAGE_CLEAR:
            /* Clear: marks the slot and goes to the save scene, which runs customize_machine_clear after a
             * successful save and comes back to the garage. */
            s_garage_clear_mask |= 1u << g_customize_work.machine;
            s_save_garage_request[0] = 1;
            s_next_submode = SMD_CUST_MEMCARD_SAVE;
            mode_set_draw_early(1);
            emblem_hide();
            s_saved_next_submode = SMD_CUST_GARAGE;
            g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_GARAGE;
            s_saved_func = customize_machine_clear;
            s_saved_arg = &g_customize_work.machine;
            break;
    }
}

/* Frees what customize_garage_load_models loaded (customize_garage_free_model, the base machines' sprites, the emblem
 * models). */
/* @orig customize 0x00005A50 */
void customize_garage_free_models(void) {
    s16 i;
    CustomMachine* custom;
    SelMachineModel* model;

    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++) {
        customize_garage_free_model(i);
    }
    for (i = 0; i < CUSTOMIZE_MACHINE_CTGR_NUM; i++) {
        if (s_machine_ctgr_loaded[i] != 0) {
            bitmap_unload_ctgr(s_machine_ctgrs[i]);
        }
    }
    custom = g_customize_garage.machines;
    model = g_customize_garage_models;
    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++, custom++, model++) {
        if (model->emblem_set == NULL) {
            continue;
        }
        if (custom->flags & CUSTOM_MACHINE_FLAG_VALID) {
            model->flags |= SEL_MACHINE_MODEL_FLAG_PARTS;
            car_emblem_free(model);
            model->flags &= ~SEL_MACHINE_MODEL_FLAG_PARTS;
        } else {
            car_emblem_free(model);
        }
        model->emblem_set = NULL;
    }
}

/* Scene end: the slots cleared during the scene are emptied; the emblem paste editor gets the slot and machine. */
/* @orig customize 0x00005B9C */
void customize_garage_exit(void) {
    s16 i;

    for (i = 0; i < CUSTOMIZE_MACHINE_NUM; i++) {
        if (s_garage_clear_mask & (1u << i)) {
            mem_set_fast(&g_customize_garage.machines[i], 0, sizeof(CustomMachine));
        }
    }
    emb_paste_set_machine(s_card.slot, (u8)g_customize_work.machine, g_customize_garage.machines);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_GARAGE_MENU: a debug menu of an edit car                                              */
/* ---------------------------------------------------------------------------------------------- */

/* Starts the debug menu of an edit car (SMD_CUST_GARAGE_MENU): the cursor on the first entry, a fade in over
 * CUSTOMIZE_FADE_FRAMES. */
/* @orig customize 0x00005C4C */
void customize_garage_menu_init(void) {
    g_submode_cursor = 0;
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
}

/* The per-frame update of the debug menu of an edit car (SMD_CUST_GARAGE_MENU). */
/* @orig customize 0x00005C8C */
void customize_garage_menu_update(void) {
    /* Three entries (colour change, machine customize, emblem paste); B goes to SMD_CUST_MEMCARD_SAVE. */
    customize_debug_menu(2, s_debug_menu_garage, SMD_CUST_MEMCARD_SAVE);
}

/* Scene end: the fade alpha goes back to 0. */
/* @orig customize 0x00005CBC */
void customize_garage_menu_exit(void) {
    screen2d_set_fade_alpha(0.0f);
}

/* ---------------------------------------------------------------------------------------------- */
/* The camera, the models of the garage and of the F-Zero machine choice                          */
/* ---------------------------------------------------------------------------------------------- */

/* Sets up the camera of the module (s_camera; the parts shop runs it). */
/* @orig customize 0x00005CE4 */
void customize_camera_init(Vec* eye, Vec* at) {
    Vec up = {0.0f, 1.0f, 0.0f};

    /* port: the original copies sizeof(Vec) bytes from the addresses of the pointer arguments themselves (not from
     * the vectors they point at); fix_camera_init sets eye, at and up to its defaults right after, so the copies
     * have no effect either way. */
    s_camera.eye = *eye;
    s_camera.at = *at;
    s_camera.up = up;
    fix_camera_init(&s_camera, prog_get_aspect());
}

/* Loads the model of garage slot `slot`: a stock machine from its archive, a machine built from parts with its
 * part models (and the common machine texture). */
/* @orig customize 0x00005D84 */
void customize_garage_load_model(s16 slot) {
    CustomMachine* custom = &g_customize_garage.machines[slot];
    SelMachineModel* model = &g_customize_garage_models[slot];

    model->archive = -1;
    if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
        return;
    }
    if (!(custom->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        model->archive = car_model_load_from_archive(custom->id, 1, 0, &g_customize_garage_models[slot]);
        return;
    }
    if (g_car_common_tpl == NULL) {
        archive_change_dir(s_vehicle_dir);
        g_car_common_tpl = mdlload_tpl(s_car_common_tex);
        archive_change_dir(s_parent_dir);
    }
    sel_machine_disp_load_custom(custom, &g_customize_garage_disps[slot], 1u << g_customize_color_variant);
}

/* Frees what customize_garage_load_model loaded for garage slot `slot` (and the common machine texture). */
/* @orig customize 0x00005E88 */
void customize_garage_free_model(s16 slot) {
    SelMachineModel* model = &g_customize_garage_models[slot];

    if (model->archive != -1) {
        car_model_free_archive((s16)model->archive, &g_customize_garage_models[slot]);
        model->archive = -1;
    }
    sel_machine_disp_unload(&g_customize_garage_disps[slot]);
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
}

/* Loads the models of all machines (model slot s_fzcar_gma_slot, colour 4) from vehicle_sel.arc for the F-Zero
 * machine choice. */
/* @orig customize 0x00005F28 */
void customize_fzcar_load_models(void) {
    CarModelParams* params = s_fzcar_params;
    s16 i;

    for (i = 0; i < SEL_MACHINE_NUM; i++, params++) {
        car_model_params_init((s8)i, params);
        params->player = i;
        params->color_mask = 0;
        params->color_mask |= 1 << 4;
        params->gma_mask = 1u << s_fzcar_gma_slot;
    }
    s_fzcar_archive = archive_alloc(s_vehicle_sel_arc);
    archive_set_enabled(1);
    car_models_load(g_customize_models, s_fzcar_params, SEL_MACHINE_NUM);
    archive_set_enabled(0);
    /* (unrolled in the original) */
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        g_customize_models[i].archive = s_fzcar_archive;
    }
}

/* Frees what customize_fzcar_load_models loaded (and the common machine texture) and the archive. */
/* @orig customize 0x000060C8 */
void customize_fzcar_free_models(void) {
    s16 i;

    if (s_fzcar_archive != -1) {
        archive_set_enabled(1);
        ArchiveSetCurrent(s_fzcar_archive);
    } else {
        archive_set_enabled(0);
    }
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        car_model_unload(&g_customize_models[i]);
    }
    if (g_car_common_tpl != NULL) {
        avload_free_tpl(g_car_common_tpl);
        g_car_common_tpl = NULL;
    }
    if (s_fzcar_archive != -1) {
        ArchiveFreeARC(s_fzcar_archive);
    }
    s_fzcar_archive = -1;
    archive_set_enabled(0);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_SHOP_TOP: the shop top                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: the shop top display, fades in, the shop sprites and music; the secret codes are watched. */
/* @orig customize 0x000061B8 */
void customize_shop_top_init(void) {
    if (s_disp_event == -1) {
        av_wait_draw_done();
        s_disp_event = event_add("CD_ShopTopDisp", cdisp_shop_top_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    }
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    g_customize_unk_243A8 = 0;
    s_next_submode = -1;
    bitmap_load_ctgr(BITMAP_CTGR_SHOP);
    sound_bgm_change(g_sound_streams->adxt[0], CUSTOMIZE_BGM_SHOP);
    code_input_init(&s_shop_codes);
}

/* Up / down choose the car shop, the parts shop or the item shop, A opens it; B goes back to the top menu (through
 * a save of the game data if a secret code changed it). */
/* @orig customize 0x00006270 */
void customize_shop_top_update(void) {
    s16 decide;
    s16 move;
    s32 cursor;
    PadButtons* pad;

    customize_shop_check_codes();
    customize_poll_fade();
    /* Waits while a holding transition or a fade runs. */
    if (customize_is_busy()) {
        return;
    }
    /* After the fade out, the chosen scene starts. */
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    decide = 0;
    move = 0;
    pad = &g_pad_buttons[g_customize_work.chan];
    /* Up / down move the cursor (key repeat) and wrap around the three shops. */
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        move = -1;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        move++;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        g_frame_counter_c = 0;
    }
    cursor = g_customize_shop_cursor + move;
    if (cursor > CUSTOMIZE_SHOP_ITEM) {
        cursor = CUSTOMIZE_SHOP_CAR;
    } else if (cursor < 0) {
        cursor = CUSTOMIZE_SHOP_ITEM;
    }
    g_customize_shop_cursor = (s16)cursor;
    if (pad->pressed & PAD_BUTTON_B) {
        decide = -1;
        sound_se_play(CUSTOMIZE_SE_CANCEL);
    }
    if (pad->pressed & PAD_BUTTON_A) {
        decide = 1;
        sound_se_play(CUSTOMIZE_SE_DECIDE);
    }
    /* B: a pending game data save (a purchase or a secret code, s_save_game_request) goes through the save scene,
     * else a fade out to the top menu. */
    if (decide == -1) {
        if (s_save_game_request != 0) {
            s_next_submode = SMD_CUST_MEMCARD_SAVE;
            mode_set_draw_early(1);
            s_saved_next_submode = SMD_CUST_MENU;
            g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_SHOP;
        } else {
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            g_sound_bgm_flags |= CUSTOMIZE_BGM_FADE_OUT;
            s_next_submode = SMD_CUST_MENU;
        }
        return;
    }
    if (decide == 0) {
        return;
    }
    switch (g_customize_shop_cursor) {
        case CUSTOMIZE_SHOP_CAR:
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            s_next_submode = SMD_CUST_CAR_SHOP_MENU;
            break;
        case CUSTOMIZE_SHOP_PARTS:
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            s_next_submode = SMD_CUST_SHOP_MENU;
            break;
        case CUSTOMIZE_SHOP_ITEM:
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            s_next_submode = SMD_CUST_ITEM_SHOP;
            break;
    }
}

/* Scene end: the shop top display and sprites go (unless the game data is saved first). */
/* @orig customize 0x00006540 */
void customize_shop_top_exit(void) {
    if (g_game_next_submode != SMD_CUST_MEMCARD_SAVE) {
        customize_kill_disp_event();
        bitmap_unload_ctgr(BITMAP_CTGR_SHOP);
    }
}

/* The effect of secret code `code` of the shop top (s_shop_code_lists): 0 / 1 all pilots and parts (two groups),
 * 2 the AX courses, 3..7 a part set (body, cockpit, booster) each, 8 / 9 rewards. */
/* @orig customize 0x000065B0 */
void customize_shop_apply_code(u16 code) {
    u8 course;

    switch (code) {
        case 0:
            progress_add_ax_pilots();
            progress_add_ax_garage_parts();
            break;
        case 1:
            progress_add_non_ax_pilots();
            progress_add_non_ax_garage_parts();
            break;
        case 2:
            /* (unrolled in the original) */
            for (course = 0; course < 6; course++) {
                if (progress_is_ax_course_available(course) == 0) {
                    progress_set_ax_course_mark(course);
                }
                progress_make_ax_course_available(course);
            }
            break;
        case 3:
            progress_make_part_available(0x11);
            progress_make_part_available(0x26);
            progress_make_part_available(0x34);
            break;
        case 4:
            progress_make_part_available(0x16);
            progress_make_part_available(0x30);
            progress_make_part_available(0x3E);
            break;
        case 5:
            progress_make_part_available(0x08);
            progress_make_part_available(0x2C);
            progress_make_part_available(0x49);
            break;
        case 6:
            progress_make_part_available(0x0B);
            progress_make_part_available(0x2E);
            progress_make_part_available(0x39);
            break;
        case 7:
            progress_make_part_available(0x01);
            progress_make_part_available(0x1A);
            progress_make_part_available(0x46);
            break;
        case 8:
            if (progress_has_reward(1) == 0) {
                progress_set_reward_mark(1);
            }
            progress_set_reward(1);
            break;
        case 9:
            if (progress_has_reward(0) == 0) {
                progress_set_reward_mark(0);
            }
            progress_set_reward(0);
            break;
    }
}

/* Asks the code detector for an entered secret code; a new one takes effect (once while it is reported), and the
 * game data has to be saved when the shop is left. */
/* @orig customize 0x0000679C */
void customize_shop_check_codes(void) {
    u16 code = code_input_update();

    if (code == CODE_INPUT_NONE) {
        s_code_held = 0;
        return;
    }
    if (s_code_held == 0) {
        s_code_held = 1;
        customize_shop_apply_code(code);
        sound_se_play(CUSTOMIZE_SE_CODE);
        s_save_game_request = 1;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_ITEM_SHOP: the item shop                                                              */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: the machine models, the item shop display, fades in; the list of the items on sale, the cursor on
 * the first one (with the course preview if it is a course), the shop sprites. */
/* @orig customize 0x0000680C */
void customize_item_shop_init(void) {
    s16 i;
    s16 count;
    s16 row;
    s16 first_row;
    s16 last_row;

    customize_fzcar_load_models(); /* (inlined in the original) */
    if (s_disp_event == -1) {
        av_wait_draw_done();
        s_disp_event = event_add("CD_ItemShopDisp", cdisp_item_shop_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    }
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    g_customize_unk_243A8 = 0;
    s_next_submode = -1;
    count = 0;
    for (i = 0; i < SHOP_ITEM_NUM; i++) {
        if (shop_item_is_available(i) != 0) {
            shop_item_get(i, &g_customize_shop_items[count++]);
        }
    }
    g_customize_shop_item_count = count;
    g_customize_edit.cursor = 0;
    g_customize_edit.map_scroll = 0;
    for (row = 0; row < g_customize_edit.cursor; row++) {
        customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_ITEM_SHOP_ROWS);
        if (g_customize_edit.cursor > last_row) {
            g_customize_edit.map_scroll--;
        }
    }
    if (g_customize_shop_item_count > 0 && g_customize_shop_items[g_customize_edit.cursor].type == SHOP_ITEM_COURSE) {
        stage_load_sel(g_customize_shop_items[g_customize_edit.cursor].param);
    }
    bitmap_load_ctgr(BITMAP_CTGR_SHOP);
    s_shop_bought = 0;
}

/* The input of the item shop: up / down move the cursor (scrolling the list, showing the preview of a course), A
 * buys the item (if it is not bought yet and the tickets suffice), B (held) leaves. Returns -1 to leave, else 0. */
/* @orig customize 0x00006AC4 */
s16 customize_item_shop_input(void) {
    s16 chan = g_customize_work.chan;
    s16 move = 0;
    s16 prev;
    s32 cursor;
    s16 first_row;
    s16 last_row;
    s16 id;
    s16 price;
    PadButtons* pad;
    ShopItem* item;

    pad = &g_pad_buttons[chan];
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        move = -1;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        move++;
    }
    prev = g_customize_edit.cursor;
    cursor = prev + move;
    if (cursor < 0) {
        cursor = 0;
    } else if (cursor > g_customize_shop_item_count - 1) {
        cursor = g_customize_shop_item_count - 1;
    }
    g_customize_edit.cursor = (s16)cursor;
    /* Cursor moved: the old course preview is freed, a course item loads its preview, and the list scrolls if the
     * cursor left the visible rows. */
    if (prev != (s16)cursor && g_customize_shop_item_count > 0) {
        if (g_customize_shop_items[prev].type == SHOP_ITEM_COURSE) {
            stage_free_sel();
        }
        if (g_customize_shop_items[g_customize_edit.cursor].type == SHOP_ITEM_COURSE) {
            stage_load_sel(g_customize_shop_items[g_customize_edit.cursor].param);
        }
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        g_frame_counter_c = 0;
        customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_ITEM_SHOP_ROWS);
        if (g_customize_edit.cursor < first_row || g_customize_edit.cursor > last_row) {
            customize_trans_start(move, 0, (s16)(move * 10), CUSTOMIZE_TRANS_LIST_SCROLL | CUSTOMIZE_TRANS_NO_BLOCK);
            g_customize_edit.map_scroll -= move;
        }
    }
    /* A buys the item if it is not bought yet and the tickets cover it (then the game data must be saved). */
    if ((g_pad_buttons[chan].pressed & PAD_BUTTON_A) && g_customize_shop_item_count > 0) {
        item = &g_customize_shop_items[g_customize_edit.cursor];
        id = item->id;
        price = item->price;
        if (shop_item_is_unlocked(id) == 0 && g_game_progress.tickets >= (u32)price) {
            g_game_progress.tickets -= (u32)price;
            shop_item_unlock(id);
            shop_item_clear_new(id);
            s_save_game_request = 1;
            sound_se_play(CUSTOMIZE_SE_DECIDE);
            s_shop_bought = 1;
        } else {
            sound_se_play(CUSTOMIZE_SE_BUZZER);
        }
    }
    if (g_pad_buttons[chan].held & PAD_BUTTON_B) {
        sound_se_play(CUSTOMIZE_SE_CANCEL);
        return -1;
    }
    return 0;
}

/* The item shop; leaving it fades out to the shop top. */
/* @orig customize 0x00006D2C */
void customize_item_shop_update(void) {
    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    if (customize_item_shop_input() == -1) {
        fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
        s_next_submode = SMD_CUST_SHOP_TOP;
    }
}

/* Scene end: the course preview, the machine models, the "new" marks of the items (if something was bought and
 * the game data will be saved), the display and the sprites go. */
/* @orig customize 0x00006E14 */
void customize_item_shop_exit(void) {
    if (g_customize_shop_items[g_customize_edit.cursor].type == SHOP_ITEM_COURSE) {
        stage_free_sel();
    }
    customize_fzcar_free_models(); /* (inlined in the original) */
    if (s_save_game_request != 0 && s_shop_bought != 0) {
        shop_item_clear_all_new();
    }
    customize_kill_disp_event();
    bitmap_unload_ctgr(BITMAP_CTGR_SHOP);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_SHOP_MENU: the parts shop                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* Copies the part records (g_customize_part_infos) into s_part_infos_by_kind, by kind. */
/* @orig customize 0x00006F90 */
void customize_sort_part_infos(void) {
    s16 counts[SEL_PART_NUM];
    SelPartInfo* info = g_customize_part_infos;
    s16 i;
    s16 kind;

    mem_set_fast(counts, 0, sizeof(counts));
    for (i = 0; i < (s16)sel_get_part_num(); i++, info++) {
        kind = info->kind;
        mem_copy_fast(&s_part_infos_by_kind[kind][counts[kind]], info, sizeof(SelPartInfo));
        counts[kind]++;
    }
}

/* Scene start: fades in with the parts shop display; the part records and models, the list of the parts on sale
 * (shown on the machine: the first part of each kind), the shop sprites. */
/* @orig customize 0x00007038 */
void customize_parts_shop_init(void) {
    s16 i;
    s16 kind;
    s16 j;
    s16 total;
    s16 row;
    s16 first_row;
    s16 last_row;
    SelPartInfo* info;
    SelPartInfo* out;

    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    g_customize_unk_243A8 = 0;
    if (s_disp_event == -1) {
        av_wait_draw_done();
        s_disp_event = event_add("CD_PartsShopDisp", cdisp_parts_shop_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    }
    info = g_customize_part_infos;
    for (i = 0; i < (s16)sel_get_part_num(); i++, info++) {
        sel_get_part_info(i, info);
    }
    customize_sort_part_infos(); /* (inlined in the original) */
    if (g_car_common_tpl == NULL) {
        archive_change_dir(s_vehicle_dir);
        g_car_common_tpl = mdlload_tpl(s_car_common_tex);
        archive_change_dir(s_parent_dir);
    }
    s_parts_archive = archive_alloc(s_parts_all_arc);
    archive_set_enabled(1);
    archive_set_disc_fallback(1);
    sel_machine_disps_load_catalogue(g_customize_part_disps, 1u << g_customize_color_variant, 1);
    archive_set_enabled(0);
    archive_set_disc_fallback(0);
    customize_sort_part_infos(); /* (inlined in the original, a second time) */
    s_next_submode = -1;
    machine_color_set_custom(NULL);
    customize_build_part_lists(1);
    g_customize_edit.part_kind = 0;
    g_customize_edit.parts[0].part_id = (u8)g_customize_edit.part_lists[0].ids[0];
    g_customize_edit.parts[1].part_id = (u8)g_customize_edit.part_lists[1].ids[0];
    g_customize_edit.parts[2].part_id = (u8)g_customize_edit.part_lists[2].ids[0];
    total = 0;
    out = g_customize_shop_parts;
    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        for (j = 0; j < g_customize_edit.part_lists[kind].count; j++, out++) {
            sel_get_part_info(g_customize_edit.part_lists[kind].ids[j], out);
            total++;
        }
    }
    g_customize_shop_part_count = total;
    g_customize_edit.cursor = 0;
    g_customize_edit.map_scroll = 0;
    for (row = 0; row < g_customize_edit.cursor; row++) {
        customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_PARTS_SHOP_ROWS);
        if (g_customize_edit.cursor > last_row) {
            g_customize_edit.map_scroll--;
        }
    }
    bitmap_load_ctgr(BITMAP_CTGR_SHOP);
    s_shop_bought = 0;
}

/* The input of the parts shop: up / down move the cursor (scrolling the list; the garage frame counter restarts),
 * A buys the part (if it is not bought yet and the tickets suffice), B (held) leaves. Returns -1 to leave, else 0. */
/* @orig customize 0x00007360 */
s16 customize_parts_shop_input(void) {
    s16 chan = g_customize_work.chan;
    s16 move = 0;
    s16 prev;
    s32 cursor;
    s16 frames;
    s16 first_row;
    s16 last_row;
    s16 part;
    s16 price;
    PadButtons* pad;
    SelPartInfo* info;

    pad = &g_pad_buttons[chan];
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        move = -1;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        move++;
    }
    prev = g_customize_edit.cursor;
    cursor = prev + move;
    if (cursor < 0) {
        cursor = 0;
    } else if (cursor > g_customize_shop_part_count - 1) {
        cursor = g_customize_shop_part_count - 1;
    }
    g_customize_edit.cursor = (s16)cursor;
    /* g_customize_garage_state.frames counts up to 10; a cursor move restarts it. */
    frames = g_customize_garage_state.frames + 1;
    g_customize_garage_state.frames = frames < 10 ? frames : 10;
    if (prev != g_customize_edit.cursor) {
        g_customize_garage_state.frames = 0;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        g_frame_counter_c = 0;
        if (prev != g_customize_edit.cursor) {
            /* If the cursor left the visible rows, scroll the list. */
            customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_PARTS_SHOP_ROWS);
            if (g_customize_edit.cursor < first_row || g_customize_edit.cursor > last_row) {
                customize_trans_start(move, 0, (s16)(move * 10), CUSTOMIZE_TRANS_LIST_SCROLL | CUSTOMIZE_TRANS_NO_BLOCK);
                g_customize_edit.map_scroll -= move;
            }
        }
    }
    /* A buys the part if it is not unlocked yet and the tickets cover it (then the game data must be saved). */
    if (g_pad_buttons[chan].pressed & PAD_BUTTON_A) {
        info = &g_customize_shop_parts[g_customize_edit.cursor];
        part = info->id;
        price = info->price;
        if (progress_is_part_unlocked(part) == 0 && g_game_progress.tickets >= (u32)price) {
            g_game_progress.tickets -= (u32)price;
            progress_unlock_part(part);
            s_save_game_request = 1;
            sound_se_play(CUSTOMIZE_SE_DECIDE);
            s_shop_bought = 1;
        } else {
            sound_se_play(CUSTOMIZE_SE_BUZZER);
        }
    }
    if (g_pad_buttons[chan].held & PAD_BUTTON_B) {
        sound_se_play(CUSTOMIZE_SE_CANCEL);
        return -1;
    }
    return 0;
}

/* The parts shop (with the module's camera); leaving it fades out to the shop top. */
/* @orig customize 0x00007594 */
void customize_parts_shop_update(void) {
    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    fix_camera_exec(&s_camera);
    if (customize_parts_shop_input() == -1) {
        fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
        s_next_submode = SMD_CUST_SHOP_TOP;
    }
}

/* Scene end: the "new" marks of the parts (if something was bought and the game data will be saved), the part
 * models and their archive, the display and the sprites go. */
/* @orig customize 0x00007688 */
void customize_parts_shop_exit(void) {
    if (s_save_game_request != 0 && s_shop_bought != 0) {
        progress_clear_new_parts();
    }
    if (s_parts_archive != -1) {
        archive_set_enabled(1);
        ArchiveSetCurrent(s_parts_archive);
    }
    sel_machine_disps_unload(g_customize_part_disps, CUSTOMIZE_PART_DISP_NUM);
    archive_set_enabled(0);
    if (s_parts_archive != -1) {
        ArchiveFreeARC(s_parts_archive);
    }
    s_parts_archive = -1;
    customize_kill_disp_event();
    bitmap_unload_ctgr(BITMAP_CTGR_SHOP);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_MACHINE_NAME, SMD_CUST_PILOT_SEL: unfinished scenes                                   */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: fades in. */
/* @orig customize 0x00007770 */
void customize_machine_name_init(void) {
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    s_leave_timer = -1;
}

/* A placeholder: prints "なまえをきめてください" ("decide the name"); B (controller 0) fades out to the debug menu of
 * an edit car after 16 frames. */
/* @orig customize 0x000077B0 */
void customize_machine_name_update(void) {
    if ((g_pad_buttons[0].pressed & PAD_BUTTON_B) && fade_is_active() == 0) {
        fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        s_leave_timer = 16;
    }
    if (s_leave_timer > 0) {
        if (--s_leave_timer == 0) {
            g_game_next_submode = SMD_CUST_GARAGE_MENU;
            return;
        }
    }
    font_print_set_pos(100.0f, 100.0f);
    /* なまえをきめてください */
    font_printf("\x82\xC8\x82\xDC\x82\xA6\x82\xF0\x82\xAB\x82\xDF\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\n");
}

/* The end of the machine name entry scene (SMD_CUST_MACHINE_NAME); does nothing. */
/* @orig customize 0x00007864 */
void customize_machine_name_exit(void) {
}

/* The start of the pilot select scene (SMD_CUST_PILOT_SEL); does nothing. */
/* @orig customize 0x00007868 */
void customize_pilot_sel_init(void) {
}

/* The per-frame update of the pilot select scene (SMD_CUST_PILOT_SEL); does nothing. */
/* @orig customize 0x0000786C */
void customize_pilot_sel_update(void) {
}

/* Scene end: the display of the scene goes. */
/* @orig customize 0x00007870 */
void customize_pilot_sel_exit(void) {
    customize_kill_disp_event();
}

/* ---------------------------------------------------------------------------------------------- */
/* Part lists, list rows, pilot sprites, the part models                                          */
/* ---------------------------------------------------------------------------------------------- */

/* Fills g_customize_edit.part_lists, by kind: shop != 0: the parts the shop sells (available, and not unlocked
 * from the start); shop == 0: the unlocked parts. */
/* @orig customize 0x000078C8 */
void customize_build_part_lists(s32 shop) {
    s16 part;
    CustomizePartList* list;

    mem_set_fast(g_customize_edit.part_lists, 0, sizeof(g_customize_edit.part_lists));
    for (part = 0; part < PROGRESS_PART_NUM; part++) {
        if (shop != 0) {
            if (progress_is_part_available(part) == 0) {
                continue;
            }
            if (sel_get_part_flags(part) & SEL_PART_FLAG_UNLOCKED_AT_START) {
                continue;
            }
        } else if (progress_is_part_unlocked(part) == 0) {
            continue;
        }
        list = &g_customize_edit.part_lists[sel_get_part_kind(part)];
        list->ids[list->count++] = part;
    }
    g_customize_edit.part_lists[0].ids[g_customize_edit.part_lists[0].count] = -1;
    g_customize_edit.part_lists[1].ids[g_customize_edit.part_lists[1].count] = -1;
    g_customize_edit.part_lists[2].ids[g_customize_edit.part_lists[2].count] = -1;
}

/* The first and the last row of a list (or of the machine map) shown, with `rows` rows visible
 * (g_customize_edit.map_scroll). */
/* @orig customize 0x00007A08 */
void customize_get_visible_rows(s16* first_row, s16* last_row, s32 rows) {
    *first_row = -g_customize_edit.map_scroll;
    *last_row = *first_row + rows - 1;
}

/* Loads the sprite categories of the 41 pilots (bmp_cha_<name>, the first 41 of g_bitmap_cha_ctgrs). */
/* @orig customize 0x00007A30 */
void customize_load_pilot_ctgrs(void) {
    s32 i;

    /* (41 calls with constant categories in the original) */
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        bitmap_load_ctgr(s_pilot_ctgrs[i]);
    }
}

/* Frees what customize_load_pilot_ctgrs loaded. */
/* @orig customize 0x00007B94 */
void customize_unload_pilot_ctgrs(void) {
    s32 i;

    /* (41 calls with constant categories in the original) */
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        bitmap_unload_ctgr(s_pilot_ctgrs[i]);
    }
}

/* Loads what the machine customize shows: the part records (also sorted by kind), the part models (with the
 * common machine texture) and the pilot sprites. */
/* @orig customize 0x00007CF8 */
void customize_parts_load(void) {
    s16 i;
    SelPartInfo* info;

    info = g_customize_part_infos;
    for (i = 0; i < (s16)sel_get_part_num(); i++, info++) {
        sel_get_part_info(i, info);
    }
    customize_sort_part_infos(); /* (inlined in the original) */
    if (g_car_common_tpl == NULL) {
        archive_change_dir(s_vehicle_dir);
        g_car_common_tpl = mdlload_tpl(s_car_common_tex);
        archive_change_dir(s_parent_dir);
    }
    s_parts_archive = archive_alloc(s_parts_all_arc);
    archive_set_enabled(1);
    archive_set_disc_fallback(1);
    sel_machine_disps_load_catalogue(g_customize_part_disps, 1u << g_customize_color_variant, 1);
    archive_set_enabled(0);
    archive_set_disc_fallback(0);
    customize_load_pilot_ctgrs();
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_PARTS_CUST: the machine customize                                                     */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: backs the machine up; unless it comes back from a save: fades in with the machine customize
 * display, loads the parts, the machine gets the parts of the edit state (its parts keep their colours if it was
 * built from parts before, else get the default ones) and the list of the unlocked parts. The machine becomes a
 * machine built from parts, the cursor goes to its part of the current kind, the unlocked pilots are listed and the
 * emblems are edited on the part kind. */
/* @orig customize 0x00007E5C */
void customize_parts_cust_init(void) {
    s16 kind;
    s16 color;
    s16 row;
    s16 pilot;
    s16 count;
    s16 first_row;
    s16 last_row;
    CustomMachine* custom;

    g_customize_garage_state.discard_query = 0;
    g_customize_garage_state.save_back_query = 0;
    g_customize_garage_state.save_stay_query = 0;
    g_customize_pilot_unlocked_count = progress_count_unlocked_pilots();
    mem_copy_fast(&s_machine_backup, &g_customize_garage.machines[g_customize_work.machine], sizeof(CustomMachine));
    if (g_game_prev_submode != SMD_CUST_MEMCARD_SAVE) {
        fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
        if (s_disp_event == -1) {
            av_wait_draw_done();
            s_disp_event = event_add("CD_PartsSelDisp", cdisp_parts_sel_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
        }
        customize_parts_load(); /* (inlined in the original) */
        g_customize_edit.part_kind = 0;
        customize_edit_load_machine(g_customize_work.machine, 1);
        machine_color_set_custom(&g_customize_garage.machines[g_customize_work.machine]);
        customize_build_part_lists(0); /* (inlined in the original) */
        if (!(g_customize_garage.machines[g_customize_work.machine].flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            for (kind = 0; kind < SEL_PART_NUM; kind++) {
                for (color = 0; color < SEL_PART_COLOR_NUM; color++) {
                    g_customize_edit.parts[kind].color[color] =
                        customize_color_from_u32(machine_color_get_default(g_customize_edit.parts[kind].part_id, color));
                    g_customize_garage.machines[g_customize_work.machine].parts[kind].color[color] =
                        g_customize_edit.parts[kind].color[color];
                }
            }
        }
    }
    s_next_submode = -1;
    custom = &g_customize_garage.machines[g_customize_work.machine];
    custom->id = (u8)(g_customize_work.machine + SEL_MACHINE_NUM);
    custom->emblem_part_count = 3;
    g_customize_edit.cursor = customize_part_list_find(g_customize_edit.part_kind);
    g_customize_edit.map_scroll = 0;
    for (row = 0; row < g_customize_edit.cursor; row++) {
        customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_PARTS_SHOP_ROWS); /* (inlined in the original) */
        if (g_customize_edit.cursor > last_row) {
            g_customize_edit.map_scroll--;
        }
    }
    custom = &g_customize_garage.machines[g_customize_work.machine];
    custom->flags |= CUSTOM_MACHINE_FLAG_VALID;
    custom->flags |= CUSTOM_MACHINE_FLAG_PARTS;
    count = 0;
    if (progress_is_pilot_unlocked(CUSTOMIZE_PILOT_FIRST) != 0) {
        g_customize_pilots[count] = CUSTOMIZE_PILOT_FIRST;
        count = 1;
    }
    for (pilot = 0; pilot < SEL_MACHINE_NUM; pilot++) {
        if (pilot != CUSTOMIZE_PILOT_FIRST && progress_is_pilot_unlocked(pilot) != 0) {
            g_customize_pilots[count++] = pilot;
        }
    }
    g_customize_pilot_count = count;
    if (g_customize_garage.machines[g_customize_work.machine].emblem_count <= 4) {
        customize_edit_model_create();
        emblem_set_edit((u8)g_customize_edit.part_kind, g_customize_part_disps, g_customize_edit.parts, 0);
        emblem_show();
        g_customize_query_shown = 0;
    }
}

/* Whether garage slot `slot` differs from the backup made when the scene started (s_machine_backup). */
/* @orig customize 0x0000837C */
s32 customize_machine_changed(s16 slot) {
    return memcmp(&s_machine_backup, &g_customize_garage.machines[slot], sizeof(CustomMachine)) != 0;
}

/* The input of the machine customize: the L / R triggers choose the kind of part (or the pilot); up / down choose
 * the part of the kind (the parts get their default colours, the colours of the backup if it has the same part),
 * left / right the pilot. The machine takes the parts and the pilot. Y: save and stay, A / START: save and go
 * back, B: cancel (CUSTOMIZE_EDIT_*; 0: nothing). */
/* @orig customize 0x000083CC */
s16 customize_parts_cust_input(void) {
    s16 result = 0;
    s16 kind_move = 0;
    s16 machine = g_customize_work.machine;
    s16 move = 0;
    s16 chan = g_customize_work.chan;
    s16 kind;
    s16 index;
    s16 new_index;
    s16 color;
    s16 row;
    s16 first_row;
    s16 last_row;
    s16 frames;
    s32 next;
    PadButtons* pad = &g_pad_buttons[chan];
    CustomizePartList* list;
    CustomMachine* custom;

    if (pad->stick_repeat & PAD_TRIGGER_L_ANALOG) {
        kind_move = -1;
    }
    if (pad->stick_repeat & PAD_TRIGGER_R_ANALOG) {
        kind_move++;
    }
    if (kind_move != 0) {
        g_frame_counter_c = 0;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        next = g_customize_edit.part_kind + kind_move;
        if (next > CUSTOMIZE_PART_KIND_PILOT) {
            next = 0;
        } else if (next < 0) {
            next = CUSTOMIZE_PART_KIND_PILOT;
        }
        g_customize_edit.part_kind = (s16)next;
    }
    if (g_customize_edit.part_kind != CUSTOMIZE_PART_KIND_PILOT) {
        if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
            move = -1;
        }
        if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
            move++;
        }
        kind = g_customize_edit.part_kind;
        list = &g_customize_edit.part_lists[kind];
        index = customize_part_list_find(kind);
        next = index + move;
        if (next < 0) {
            next = 0;
        } else if (next > list->count - 1) {
            next = list->count - 1;
        }
        new_index = (s16)next;
        g_customize_edit.parts[kind].part_id = (u8)list->ids[new_index];
        g_customize_edit.part_index[g_customize_edit.part_kind] = sel_get_part_index_in_kind(
            g_customize_edit.parts[g_customize_edit.part_kind].part_id, g_customize_edit.part_kind);
        frames = g_customize_garage_state.frames + 1;
        g_customize_garage_state.frames = frames < 10 ? frames : 10;
        if (index != new_index || kind_move != 0) {
            g_customize_garage_state.frames = 0;
            sound_se_play(CUSTOMIZE_SE_CURSOR);
            g_frame_counter_c = 0;
            if (kind_move != 0) {
                /* another kind: the list starts at the top with the cursor on the machine's part */
                g_customize_edit.cursor = customize_part_list_find(g_customize_edit.part_kind);
                g_customize_edit.map_scroll = 0;
                for (row = 0; row < g_customize_edit.cursor; row++) {
                    customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_PARTS_SHOP_ROWS); /* (inlined) */
                    if (g_customize_edit.cursor > last_row) {
                        g_customize_edit.map_scroll--;
                    }
                }
            }
            if (index != new_index) {
                g_customize_edit.cursor = customize_part_list_find(g_customize_edit.part_kind);
                customize_get_visible_rows(&first_row, &last_row, CUSTOMIZE_PARTS_SHOP_ROWS); /* (inlined) */
                if (g_customize_edit.cursor < first_row || g_customize_edit.cursor > last_row) {
                    customize_trans_start(move, 0, (s16)(move * 10), CUSTOMIZE_TRANS_LIST_SCROLL | CUSTOMIZE_TRANS_NO_BLOCK);
                    g_customize_edit.map_scroll -= move;
                }
            }
        }
        for (kind = 0; kind < SEL_PART_NUM; kind++) {
            for (color = 0; color < SEL_PART_COLOR_NUM; color++) {
                g_customize_edit.parts[kind].color[color] =
                    customize_color_from_u32(machine_color_get_default(g_customize_edit.parts[kind].part_id, color));
            }
        }
        if ((s_machine_backup.flags & CUSTOM_MACHINE_FLAG_VALID) &&
            (s_machine_backup.flags & CUSTOM_MACHINE_FLAG_PARTS)) {
            for (kind = 0; kind < SEL_PART_NUM; kind++) {
                if (s_machine_backup.parts[kind].part_id == g_customize_edit.parts[kind].part_id) {
                    mem_copy_fast(g_customize_edit.parts[kind].color, s_machine_backup.parts[kind].color,
                                  sizeof(g_customize_edit.parts[kind].color));
                }
            }
        }
    } else {
        if (kind_move != 0) {
            customize_trans_start(1, 0, 10, CUSTOMIZE_TRANS_PILOT_IN);
            return 0;
        }
        if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
            move = -1;
        }
        if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
            move++;
        }
        if (move != 0) {
            sound_se_play(CUSTOMIZE_SE_CURSOR);
            if (move < 0) {
                customize_trans_start(move, 0, (s16)(move * 5), CUSTOMIZE_TRANS_PILOT_PREV | CUSTOMIZE_TRANS_NO_BLOCK);
            } else {
                customize_trans_start(move, 0, (s16)(move * 5), CUSTOMIZE_TRANS_PILOT_NEXT | CUSTOMIZE_TRANS_NO_BLOCK);
            }
        }
        /* port: the original leaves the index uninitialised when the pilot is not in the list (it always is) */
        index = 0;
        for (row = 0; row < SEL_MACHINE_NUM; row++) {
            if (g_customize_edit.pilot == g_customize_pilots[row]) {
                index = row;
                break;
            }
        }
        /* to the next unlocked pilot (wrapping) */
        do {
            next = index + move;
            if (next > g_customize_pilot_count - 1) {
                next = 0;
            } else if (next < 0) {
                next = g_customize_pilot_count - 1;
            }
            index = (s16)next;
        } while (progress_is_pilot_unlocked(g_customize_pilots[index]) == 0);
        g_customize_edit.pilot = g_customize_pilots[index];
    }
    custom = &g_customize_garage.machines[machine];
    mem_copy_fast(custom->parts, g_customize_edit.parts, sizeof(custom->parts));
    pad = &g_pad_buttons[chan];
    custom->base_machine = (u8)g_customize_edit.pilot;
    if (pad->pressed & PAD_BUTTON_Y) {
        result = CUSTOMIZE_EDIT_SAVE_STAY;
        if (customize_machine_changed(machine) == 1) { /* (inlined in the original) */
            sound_se_play(CUSTOMIZE_SE_DECIDE);
        }
        g_customize_garage_state.frames = 10;
    }
    if ((pad->pressed & PAD_BUTTON_START) || (pad->pressed & PAD_BUTTON_A)) {
        result = CUSTOMIZE_EDIT_SAVE_BACK;
        if (customize_machine_changed(machine) == 1) { /* (inlined in the original) */
            sound_se_play(CUSTOMIZE_SE_DECIDE);
        } else {
            sound_se_play(CUSTOMIZE_SE_CANCEL);
        }
        g_customize_garage_state.frames = 10;
    }
    if (pad->pressed & PAD_BUTTON_B) {
        result = CUSTOMIZE_EDIT_CANCEL;
        sound_se_play(CUSTOMIZE_SE_CANCEL);
        g_customize_garage_state.frames = 10;
    }
    return result;
}

/* The machine customize: its three questions (leave without saving, save and go back, save and stay), or the
 * input with the module's camera; X held edits the emblems of the part kind. A changed machine asks before it is
 * saved or thrown away; the save goes through SMD_CUST_MEMCARD_SAVE. */
/* @orig customize 0x00008A90 */
void customize_parts_cust_update(void) {
    s16 machine;
    s16 chan;
    s16 result;
    CustomMachine* custom;

    g_customize_query_shown = 1;
    machine = g_customize_work.machine;
    chan = g_customize_work.chan;
    if (g_customize_garage_state.discard_query) {
        if (customize_query_answered(chan)) {
            if (s_choice == 0) {
                /* the save scene runs without a request: it restores the backup */
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
                emblem_hide();
                s_next_submode = SMD_CUST_MEMCARD_SAVE;
                mode_set_draw_early(1);
                s_saved_next_submode = SMD_CUST_GARAGE;
                s_saved_func = customize_machine_set_parts;
                s_saved_arg = &g_customize_work.machine;
                g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_PARTS;
            } else {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
            }
            g_customize_garage_state.discard_query = 0;
        }
        customize_draw_message_window();                                  /* (inlined in the original) */
        customize_print_card_text(220, s_text_discard_query[g_language]); /* (inlined in the original) */
        customize_draw_yes_no(&s_choice);
        return;
    }
    if (g_customize_garage_state.save_back_query) {
        if (customize_query_answered(chan)) {
            if (s_choice == 0) {
                s_save_garage_request[0] = 1;
                s_next_submode = SMD_CUST_MEMCARD_SAVE;
                mode_set_draw_early(1);
                s_saved_next_submode = SMD_CUST_GARAGE;
                s_saved_func = customize_machine_set_parts;
                s_saved_arg = &g_customize_work.machine;
                g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_PARTS;
                emblem_hide();
                customize_drop_emblems_on_changed_parts(&g_customize_garage.machines[machine], &s_machine_backup);
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
            } else {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
            }
            g_customize_garage_state.save_back_query = 0;
        }
        customize_draw_message_window();                                     /* (inlined in the original) */
        customize_print_card_text(220, s_text_parts_save_query[g_language]); /* (inlined in the original) */
        customize_draw_yes_no(&s_choice);
        return;
    }
    if (g_customize_garage_state.save_stay_query) {
        if (customize_query_answered(chan)) {
            if (s_choice == 0) {
                s_save_garage_request[0] = 1;
                s_next_submode = SMD_CUST_MEMCARD_SAVE;
                mode_set_draw_early(1);
                s_saved_next_submode = SMD_CUST_PARTS_CUST;
                s_saved_func = customize_machine_set_parts;
                s_saved_arg = &g_customize_work.machine;
                g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_PARTS;
                emblem_hide();
                customize_drop_emblems_on_changed_parts(&g_customize_garage.machines[machine], &s_machine_backup);
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
            } else {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
            }
            g_customize_garage_state.save_stay_query = 0;
        }
        customize_draw_message_window();                               /* (inlined in the original) */
        customize_print_card_text(220, s_text_save_query[g_language]); /* (inlined in the original) */
        customize_draw_yes_no(&s_choice);
        return;
    }

    g_customize_query_shown = 0;
    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    fix_camera_exec(&s_camera);
    result = customize_parts_cust_input();
    if (result == CUSTOMIZE_EDIT_CANCEL) {
        if (customize_machine_changed(machine) == 1) { /* (inlined in the original) */
            s_choice = 1;
            g_customize_garage_state.discard_query = 1;
        } else {
            s_next_submode = SMD_CUST_GARAGE;
            mode_set_draw_early(1);
        }
        return;
    }
    if (result == CUSTOMIZE_EDIT_SAVE_STAY && customize_machine_changed(machine) == 1) {
        s_choice = 1;
        g_customize_garage_state.save_stay_query = 1;
        return;
    }
    if (result == CUSTOMIZE_EDIT_SAVE_BACK) {
        if (customize_machine_changed(machine) == 1) {
            s_choice = 1;
            g_customize_garage_state.save_back_query = 1;
        } else {
            s_next_submode = SMD_CUST_GARAGE;
            mode_set_draw_early(1);
        }
        return;
    }
    if (g_customize_edit.part_kind < CUSTOMIZE_PART_KIND_PILOT) {
        if (g_pad_buttons[g_customize_work.chan].held & PAD_BUTTON_X) {
            emblem_set_edit((u8)g_customize_edit.part_kind, g_customize_part_disps, g_customize_edit.parts, 1);
        } else {
            emblem_set_edit((u8)g_customize_edit.part_kind, g_customize_part_disps, g_customize_edit.parts, 0);
        }
    }
    /* (customize_parts_cust_input returns none of the following) */
    if (result == CUSTOMIZE_EDIT_LEAVE) {
        custom = &g_customize_garage.machines[machine];
        if (customize_machine_changed(machine) == 1) {
            customize_drop_emblems_on_changed_parts(custom, &s_machine_backup);
            s_save_garage_request[0] = 1;
        }
        emblem_hide();
        s_next_submode = SMD_CUST_MEMCARD_SAVE;
        mode_set_draw_early(1);
        s_saved_next_submode = SMD_CUST_GARAGE;
        s_saved_func = customize_machine_set_parts;
        s_saved_arg = &g_customize_work.machine;
        g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_PARTS;
        return;
    }
    switch (result) {
        case CUSTOMIZE_EDIT_SAVE:
            if (customize_machine_changed(machine) == 1) {
                s_save_garage_request[0] = 1;
            }
            s_next_submode = SMD_CUST_MEMCARD_SAVE;
            mode_set_draw_early(1);
            s_saved_next_submode = SMD_CUST_PARTS_CUST;
            s_saved_func = customize_machine_set_parts;
            s_saved_arg = &g_customize_work.machine;
            g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_PARTS;
            emblem_hide();
            break;
        case CUSTOMIZE_EDIT_TO_COLCH:
            s_next_submode = SMD_CUST_COLCH_MENU;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_EDIT_TO_PARTS:
            s_next_submode = SMD_CUST_PARTS_CUST;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_EDIT_TO_PILOT:
            s_next_submode = SMD_CUST_PILOT_SEL;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
    }
}

/* Frees what customize_parts_load loaded (the part models, their archive, the pilot sprites). */
/* @orig customize 0x0000968C */
void customize_parts_unload(void) {
    if (s_parts_archive != -1) {
        archive_set_enabled(1);
        ArchiveSetCurrent(s_parts_archive);
    }
    sel_machine_disps_unload(g_customize_part_disps, CUSTOMIZE_PART_DISP_NUM);
    archive_set_enabled(0);
    if (s_parts_archive != -1) {
        ArchiveFreeARC(s_parts_archive);
    }
    s_parts_archive = -1;
    customize_unload_pilot_ctgrs();
}

/* Scene end: unless a save shows the scene, its parts, display and machine colours go; the emblem editing ends. */
/* @orig customize 0x00009710 */
void customize_parts_cust_exit(void) {
    if (!(g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_PARTS)) {
        customize_parts_unload(); /* (inlined in the original) */
        customize_kill_disp_event();
        machine_color_set_custom(NULL);
    }
    customize_edit_model_free();
    emblem_set_edit(0, NULL, NULL, 0);
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_COLCH_MENU: the colour change                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Loads the model of the garage slot worked on (what the colour change shows). */
/* @orig customize 0x00009800 */
void customize_colch_load(void) {
    customize_garage_load_model(g_customize_work.machine); /* (inlined in the original) */
}

/* Scene start: the machine becomes a machine built from the parts and pilot of the edit state; unless it comes
 * back from a save: its model, the colour change display, fades in. The edit starts on the body's red; a model of
 * its own (with the emblems) shows the machine. */
/* @orig customize 0x0000990C */
void customize_colch_init(void) {
    s16 machine;
    u8 slot;
    CustomMachine* custom;
    SelCustomView* view;

    g_customize_garage_state.discard_query = 0;
    g_customize_garage_state.save_back_query = 0;
    g_customize_garage_state.save_stay_query = 0;
    custom = &g_customize_garage.machines[g_customize_work.machine];
    custom->flags |= CUSTOM_MACHINE_FLAG_VALID;
    custom->flags |= CUSTOM_MACHINE_FLAG_PARTS;
    customize_edit_load_machine(g_customize_work.machine, 0);
    mem_copy_fast(g_customize_garage.machines[g_customize_work.machine].parts, g_customize_edit.parts,
                  sizeof(g_customize_edit.parts));
    machine = g_customize_work.machine;
    g_customize_garage.machines[machine].base_machine = (u8)g_customize_edit.pilot;
    if (g_game_prev_submode != SMD_CUST_MEMCARD_SAVE) {
        customize_garage_load_model(machine); /* (inlined in the original) */
        if (s_disp_event == -1) {
            av_wait_draw_done();
            s_disp_event = event_add("CD_ColChgDisp", cdisp_colch_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
        }
        fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
    }
    s_leave_timer = -1;
    g_customize_edit.part_kind = 0;
    g_customize_edit.color_component = 0;
    g_customize_edit.color_index[0] = 0;
    g_customize_edit.color_index[1] = 0;
    g_customize_edit.color_index[2] = 0;
    machine_color_set_custom(&g_customize_garage.machines[g_customize_work.machine]);
    s_next_submode = -1;
    slot = (u8)g_customize_work.machine;
    /* port: 0x440 and 0xA20 bytes on the console */
    s_edit_model = alloc_malloc(g_main_heap, sizeof(SelMachineModel), s_file_name, 4239);
    s_edit_disp = alloc_malloc(g_main_heap, sizeof(SelMachineDisp), s_file_name, 4240);
    mem_set_fast(s_edit_model, 0, sizeof(SelMachineModel));
    mem_set_fast(s_edit_disp, 0, sizeof(SelMachineDisp));
    s_edit_model->custom = s_edit_disp;
    mem_copy_fast(s_edit_model->custom, &g_customize_garage_disps[slot], sizeof(SelMachineDisp));
    s_edit_model->flags = SEL_MACHINE_MODEL_FLAG_PARTS;
    custom = &g_customize_garage.machines[slot];
    s_edit_model->emblem_set = car_emblem_load(custom, 2);
    view = &g_customize_emblem_views[slot];
    view->proj_num = EMBLEM_PROJ_NUM;
    s_edit_model->model_slot = 1;
    view->model = s_edit_model;
    view->draw_depth = emblem_draw_depth_model;
    view->draw_part = emblem_draw_model;
    view->is_ready = emblem_view_is_ready;
    view->skip_draw = NULL;
    view->flags = CUSTOMIZE_VIEW_FLAG_SET_UP;
    emblem_view_setup(custom, view);
    emblem_show();
}

/* The input of the colour change: the L / R triggers choose the part, up / down the component (red, green, blue),
 * the stick (and left / right) changes it (a tick sound every 10 steps); the machine takes the colours. B: cancel,
 * Y: save and stay, A / START: save and go back (CUSTOMIZE_EDIT_*; 0: nothing). */
/* @orig customize 0x00009CA8 */
s16 customize_colch_input(void) {
    s16 result = 0;
    s16 part_move = 0;
    s16 machine = g_customize_work.machine;
    s16 comp_move = 0;
    s16 chan = g_customize_work.chan;
    s16 value_move = 0;
    s16 frames;
    s16 index;
    s16 value;
    s16 i;
    s32 speed;
    s32 next;
    u32 color;
    GXColor* part_color;
    PadButtons* pad;
    CustomMachine* custom;

    frames = g_customize_garage_state.frames + 1;
    g_customize_garage_state.frames = frames < 10 ? frames : 10;
    pad = &g_pad_buttons[chan];
    if (pad->stick_repeat & PAD_TRIGGER_L_ANALOG) {
        part_move = -1;
    }
    if (pad->stick_repeat & PAD_TRIGGER_R_ANALOG) {
        part_move++;
    }
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        comp_move = -1;
        g_frame_counter_c = 0;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        comp_move++;
        g_frame_counter_c = 0;
    }
    speed = (s32)(3.375 * g_pad_analog_f[chan].stick_x);
    if (pad->repeat & PAD_BUTTON_LEFT) {
        value_move = -1;
    }
    if (pad->repeat & PAD_BUTTON_RIGHT) {
        value_move++;
    }
    speed += value_move;
    if (part_move != 0) {
        g_frame_counter_c = 0;
        sound_se_play(CUSTOMIZE_SE_CURSOR);
        next = g_customize_edit.part_kind + part_move;
        if (next > SEL_PART_NUM - 1) {
            next = 0;
        } else if (next < 0) {
            next = SEL_PART_NUM - 1;
        }
        g_customize_edit.part_kind = (s16)next;
    }
    /* port: (as on the console) this loops for ever if the last byte of the colour is 0xFF */
    do {
        index = g_customize_edit.color_index[g_customize_edit.part_kind];
        if (index > SEL_PART_COLOR_NUM - 1) {
            index = SEL_PART_COLOR_NUM - 1;
        } else if (index < 0) {
            index = 0;
        }
        g_customize_edit.color_index[g_customize_edit.part_kind] = index;
    } while ((u32)machine_color_get_component(
                 customize_color_to_u32(g_customize_edit.parts[g_customize_edit.part_kind]
                                            .color[g_customize_edit.color_index[g_customize_edit.part_kind]]),
                 3) == 0xFF);
    next = g_customize_edit.color_component + comp_move;
    if (next > 2) {
        next = 0;
    } else if (next < 0) {
        next = 2;
    }
    g_customize_edit.color_component = (s16)next;
    part_color = &g_customize_edit.parts[g_customize_edit.part_kind]
                      .color[g_customize_edit.color_index[g_customize_edit.part_kind]];
    next = (s16)machine_color_get_component(customize_color_to_u32(*part_color), (s16)next) + (s16)speed;
    if (next < 0) {
        next = 0;
    } else if (next > 0xFF) {
        next = 0xFF;
    }
    value = (s16)next;
    /* port: the original changes the GXColor in place as one big-endian word */
    color = customize_color_to_u32(*part_color);
    machine_color_set_component(&color, g_customize_edit.color_component, (u32)value);
    *part_color = customize_color_from_u32(color);
    if (s_colch_prev_value > value) {
        for (i = 0; i < s_colch_prev_value - value; i++) {
            if ((value - i) % 10 == 0) {
                sound_se_play(CUSTOMIZE_SE_TICK);
            }
        }
    } else if (s_colch_prev_value < value) {
        for (i = 0; i < value - s_colch_prev_value; i++) {
            if ((value - i) % 10 == 0) {
                sound_se_play(CUSTOMIZE_SE_TICK);
            }
        }
    }
    s_colch_prev_value = value;
    custom = &g_customize_garage.machines[machine];
    mem_copy_fast(custom->parts, g_customize_edit.parts, sizeof(custom->parts));
    pad = &g_pad_buttons[chan];
    if (pad->pressed & PAD_BUTTON_B) {
        result = CUSTOMIZE_EDIT_CANCEL;
        sound_se_play(CUSTOMIZE_SE_CANCEL);
    }
    if (pad->pressed & PAD_BUTTON_Y) {
        result = CUSTOMIZE_EDIT_SAVE_STAY;
        if (customize_machine_changed(machine) == 1) { /* (inlined in the original) */
            sound_se_play(CUSTOMIZE_SE_DECIDE);
        }
    }
    if ((pad->pressed & PAD_BUTTON_START) || (pad->pressed & PAD_BUTTON_A)) {
        result = CUSTOMIZE_EDIT_SAVE_BACK;
        if (customize_machine_changed(machine) == 1) { /* (inlined in the original) */
            sound_se_play(CUSTOMIZE_SE_DECIDE);
        } else {
            sound_se_play(CUSTOMIZE_SE_CANCEL);
        }
    }
    return result;
}

/* The colour change: its three questions (leave without saving, save and go back, save and stay), or the input
 * with the module's camera. A changed machine asks before it is saved or thrown away; the save goes through
 * SMD_CUST_MEMCARD_SAVE. */
/* @orig customize 0x0000A12C */
void customize_colch_update(void) {
    s16 machine = g_customize_work.machine;
    s16 chan = g_customize_work.chan;
    s16 result;

    if (g_customize_garage_state.discard_query) {
        if (customize_query_answered(chan)) {
            if (s_choice == 0) {
                /* the save scene runs without a request: it restores the backup */
                s_next_submode = SMD_CUST_MEMCARD_SAVE;
                mode_set_draw_early(1);
                emblem_hide();
                s_saved_next_submode = SMD_CUST_GARAGE;
                s_saved_func = customize_machine_set_parts;
                s_saved_arg = &g_customize_work.machine;
                g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_COLCH;
                emblem_hide();
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
            } else {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
            }
            g_customize_garage_state.discard_query = 0;
        }
        customize_draw_message_window();                                  /* (inlined in the original) */
        customize_print_card_text(220, s_text_discard_query[g_language]); /* (inlined in the original) */
        customize_draw_yes_no(&s_choice);
        return;
    }
    if (g_customize_garage_state.save_back_query) {
        if (customize_query_answered(chan)) {
            if (s_choice == 0) {
                s_save_garage_request[0] = 1;
                s_next_submode = SMD_CUST_MEMCARD_SAVE;
                mode_set_draw_early(1);
                emblem_hide();
                s_saved_next_submode = SMD_CUST_GARAGE;
                s_saved_func = customize_machine_set_parts;
                s_saved_arg = &g_customize_work.machine;
                g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_COLCH;
                emblem_hide();
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
            } else {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
            }
            g_customize_garage_state.save_back_query = 0;
        }
        customize_draw_message_window();                                       /* (inlined in the original) */
        customize_print_card_text(220, s_text_colch_save_query[g_language]); /* (inlined in the original) */
        customize_draw_yes_no(&s_choice);
        return;
    }
    if (g_customize_garage_state.save_stay_query) {
        if (customize_query_answered(chan)) {
            if (s_choice == 0) {
                s_save_garage_request[0] = 1;
                s_next_submode = SMD_CUST_MEMCARD_SAVE;
                mode_set_draw_early(1);
                emblem_hide();
                s_saved_next_submode = SMD_CUST_COLCH_MENU;
                s_saved_func = customize_machine_set_parts;
                s_saved_arg = &g_customize_work.machine;
                g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_COLCH;
                sound_se_play(CUSTOMIZE_SE_CARD_YES);
            } else {
                sound_se_play(CUSTOMIZE_SE_CARD_NO);
            }
            g_customize_garage_state.save_stay_query = 0;
        }
        customize_draw_message_window();                               /* (inlined in the original) */
        customize_print_card_text(220, s_text_save_query[g_language]); /* (inlined in the original) */
        customize_draw_yes_no(&s_choice);
        return;
    }

    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    fix_camera_exec(&s_camera);
    result = customize_colch_input();
    if (result == CUSTOMIZE_EDIT_CANCEL) {
        if (customize_machine_changed(machine) == 1) { /* (inlined in the original) */
            s_choice = 1;
            g_customize_garage_state.discard_query = 1;
        } else {
            s_next_submode = SMD_CUST_GARAGE;
            mode_set_draw_early(1);
        }
        return;
    }
    if (result == CUSTOMIZE_EDIT_SAVE_STAY && customize_machine_changed(machine) == 1) {
        s_choice = 1;
        g_customize_garage_state.save_stay_query = 1;
        return;
    }
    if (result == CUSTOMIZE_EDIT_SAVE_BACK) {
        if (customize_machine_changed(machine) == 1) {
            s_choice = 1;
            g_customize_garage_state.save_back_query = 1;
        } else {
            s_next_submode = SMD_CUST_GARAGE;
            mode_set_draw_early(1);
        }
        return;
    }
    /* (customize_colch_input returns none of the following) */
    if (result == CUSTOMIZE_EDIT_LEAVE) {
        if (customize_machine_changed(machine) == 1) {
            s_save_garage_request[0] = 1;
        }
        emblem_hide();
        s_next_submode = SMD_CUST_MEMCARD_SAVE;
        mode_set_draw_early(1);
        s_saved_next_submode = SMD_CUST_GARAGE;
        s_saved_func = customize_machine_set_parts;
        s_saved_arg = &g_customize_work.machine;
        g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_COLCH;
        return;
    }
    switch (result) {
        case CUSTOMIZE_EDIT_SAVE:
            if (customize_machine_changed(machine) == 1) {
                s_save_garage_request[0] = 1;
            }
            s_next_submode = SMD_CUST_MEMCARD_SAVE;
            mode_set_draw_early(1);
            emblem_hide();
            s_saved_next_submode = SMD_CUST_COLCH_MENU;
            s_saved_func = customize_machine_set_parts;
            s_saved_arg = &g_customize_work.machine;
            g_customize_work.flags |= CUSTOMIZE_FLAG_SAVE_COLCH;
            break;
        case CUSTOMIZE_EDIT_TO_COLCH:
            s_next_submode = SMD_CUST_COLCH_MENU;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
        case CUSTOMIZE_EDIT_TO_PARTS:
            s_next_submode = SMD_CUST_PARTS_CUST;
            emblem_hide();
            fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
            g_customize_unk_243A8 = 0;
            break;
    }
}

/* Frees what customize_colch_load loaded (the model of the garage slot worked on). */
/* @orig customize 0x0000AC4C */
void customize_colch_unload(void) {
    customize_garage_free_model(g_customize_work.machine); /* (inlined in the original) */
}

/* Scene end: unless a save shows the scene, its model, the machine colours and the display go; the model of the
 * colour change (s_edit_model with its emblems) is freed. */
/* @orig customize 0x0000ACF4 */
void customize_colch_exit(void) {
    if (!(g_customize_work.flags & CUSTOMIZE_FLAG_SAVE_COLCH)) {
        customize_colch_unload(); /* (inlined in the original) */
        machine_color_set_custom(NULL);
        customize_kill_disp_event();
    }
    /* port: the original reads s_edit_model->emblem_set without checking s_edit_model (customize_colch_init always
     * allocates it) */
    if (s_edit_model != NULL && s_edit_model->emblem_set != NULL) {
        car_emblem_free(s_edit_model);
    }
    if (s_edit_model != NULL) {
        alloc_free(g_main_heap, s_edit_model, s_file_name, 4531);
    }
    if (s_edit_disp != NULL) {
        alloc_free(g_main_heap, s_edit_disp, s_file_name, 4533);
    }
    s_edit_model = NULL;
    s_edit_disp = NULL;
}

/* ---------------------------------------------------------------------------------------------- */
/* SMD_CUST_CAR_SHOP_MENU: the car shop                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* Scene start: the machine models, the car shop display, fades in; the machine map of the machines on sale, the
 * cursor on the machine of the last visit (scrolled to; the first machine on the first visit), the machine and
 * shop sprites. */
/* @orig customize 0x0000AE74 */
void customize_car_shop_init(void) {
    s16 chan = g_customize_work.chan;
    s16 row;
    s16 col;
    s16 min_row;
    s16 max_row;
    s32 i;

    customize_fzcar_load_models(); /* (inlined in the original) */
    if (s_disp_event == -1) {
        av_wait_draw_done();
        s_disp_event = event_add("CD_CarShopDisp", cdisp_car_shop_draw, NULL, CUSTOMIZE_EVENT_LEVEL_DISP);
    }
    fade_start(1, CUSTOMIZE_FADE_FRAMES, s_events_disp);
    g_customize_unk_243A8 = 0;
    machine_map_init_available(g_customize_machine_order[0], CUSTOMIZE_MAP_LIST_NUM, g_customize_machine_map,
                               CUSTOMIZE_MAP_ROWS, CUSTOMIZE_MAP_COLS);
    g_race_setup.main_port = (u8)chan;
    g_customize_edit.map_scroll = 0;
    if (g_customize_fzcar_machine == -1) {
        g_customize_fzcar_machine = CUSTOMIZE_CAR_SHOP_DEFAULT;
    } else {
        do {
            machine_map_find(&row, &col, g_customize_fzcar_machine, 0, g_customize_machine_map, CUSTOMIZE_MAP_ROWS,
                             CUSTOMIZE_MAP_COLS);
            customize_get_visible_rows(&min_row, &max_row, CUSTOMIZE_MAP_VISIBLE_ROWS); /* (inlined) */
            if (row < min_row || row > max_row) {
                g_customize_edit.map_scroll--;
            }
        } while (row < min_row || row > max_row);
    }
    s_next_submode = -1;
    /* (unrolled in the original) */
    for (i = 0; i < CUSTOMIZE_MACHINE_CTGR_NUM; i++) {
        bitmap_load_ctgr(s_machine_ctgrs[i]);
    }
    bitmap_load_ctgr(BITMAP_CTGR_SHOP);
    s_shop_bought = 0;
}

/* The input of the car shop: the cursor on the machine map (scrolling it); A buys the machine under the cursor
 * (its pilot: if it is on sale, not unlocked yet and the tickets suffice), B leaves. Returns -1 to leave, else 0. */
/* @orig customize 0x0000B270 */
s16 customize_car_shop_input(void) {
    s16 prev = g_customize_fzcar_machine;
    s16 chan = g_customize_work.chan;
    s16 drow = 0;
    s16 dcol = 0;
    s32 has_extra = 0;
    s16 i;
    s16 machine;
    s16 price;
    s16 row;
    s16 col;
    s16 min_row;
    s16 max_row;
    s16 cell_row;
    s16 cell_col;
    PadButtons* pad;

    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        if ((car_pilot_get_flags(i) & CUSTOMIZE_PILOT_FLAG_EXTRA) && progress_is_pilot_available(i) != 0) {
            has_extra = 1;
            break;
        }
    }
    pad = &g_pad_buttons[chan];
    if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
        drow = -1;
    }
    if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
        drow++;
    }
    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        dcol = -1;
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        dcol++;
    }
    if (dcol != 0 || drow != 0) {
        machine = machine_map_move_clamp(g_customize_fzcar_machine, drow, dcol, g_customize_machine_map,
                                         CUSTOMIZE_MAP_ROWS, CUSTOMIZE_MAP_COLS);
        g_customize_fzcar_machine = machine;
        if (!has_extra) {
            /* down from the end of a row that did not move: to machine 30 */
            if (machine == CUSTOMIZE_CAR_SHOP_ROW_END && drow > 0 && prev == machine) {
                g_customize_fzcar_machine = CUSTOMIZE_FZCAR_JUMP_TARGET;
            }
        } else if (((u16)(machine - CUSTOMIZE_CAR_SHOP_EXTRA_ROW_FIRST) <= 3 ||
                    machine == CUSTOMIZE_CAR_SHOP_EXTRA_ROW_END) &&
                   drow > 0 && prev == machine) {
            g_customize_fzcar_machine = CUSTOMIZE_FZCAR_EXTRA_TARGET;
        }
    }
    if (prev != g_customize_fzcar_machine) {
        sound_se_play(CUSTOMIZE_SE_CURSOR);
    }
    machine_map_find(&row, &col, g_customize_fzcar_machine, 0, g_customize_machine_map, CUSTOMIZE_MAP_ROWS,
                     CUSTOMIZE_MAP_COLS);
    customize_get_visible_rows(&min_row, &max_row, CUSTOMIZE_MAP_VISIBLE_ROWS); /* (inlined in the original) */
    if (row < min_row || row > max_row) {
        customize_trans_start(drow, 0, (s16)(drow * 10), CUSTOMIZE_TRANS_MAP_SCROLL);
        g_customize_edit.map_scroll -= drow;
    }
    pad = &g_pad_buttons[chan];
    if (pad->pressed & PAD_BUTTON_A) {
        machine = g_customize_fzcar_machine;
        price = car_pilot_get_price(machine);
        if (progress_is_pilot_available(machine) != 0 && progress_is_pilot_unlocked(machine) == 0 &&
            g_game_progress.tickets >= (u32)price) {
            g_game_progress.tickets -= (u32)price;
            progress_unlock_pilot(machine);
            s_save_game_request = 1;
            machine_map_find(&cell_row, &cell_col, machine, 0, g_customize_machine_map, CUSTOMIZE_MAP_ROWS,
                             CUSTOMIZE_MAP_COLS);
            g_customize_machine_map[cell_row][cell_col].flags |= MACHINE_MAP_UNLOCKED_PILOT;
            sound_se_play(CUSTOMIZE_SE_DECIDE);
            s_shop_bought = 1;
        } else {
            sound_se_play(CUSTOMIZE_SE_BUZZER);
        }
    }
    if (pad->pressed & PAD_BUTTON_B) {
        sound_se_play(CUSTOMIZE_SE_CANCEL);
        return -1;
    }
    return 0;
}

/* The car shop; leaving it fades out to the shop top. */
/* @orig customize 0x0000B5FC */
void customize_car_shop_update(void) {
    customize_poll_fade();
    if (customize_is_busy()) {
        return;
    }
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    if (customize_car_shop_input() == -1) {
        fade_start(0, CUSTOMIZE_FADE_FRAMES, s_events_disp);
        g_customize_unk_243A8 = 0;
        s_next_submode = SMD_CUST_SHOP_TOP;
    }
}

/* Scene end: the "new" marks of the pilots (if something was bought and the game data will be saved), the
 * machine models, the display, the machine and shop sprites go. */
/* @orig customize 0x0000B6E4 */
void customize_car_shop_exit(void) {
    s32 i;

    if (s_save_game_request != 0 && s_shop_bought != 0) {
        progress_clear_new_pilots();
    }
    customize_fzcar_free_models(); /* (inlined in the original) */
    customize_kill_disp_event();
    /* (unrolled in the original) */
    for (i = 0; i < CUSTOMIZE_MACHINE_CTGR_NUM; i++) {
        bitmap_unload_ctgr(s_machine_ctgrs[i]);
    }
    bitmap_unload_ctgr(BITMAP_CTGR_SHOP);
}

/* ---------------------------------------------------------------------------------------------- */
/* The emblems of the machine customize, the transition counter                                   */
/* ---------------------------------------------------------------------------------------------- */

/* The emblems of `machine` placed on a part that differs from that part in `backup` (the edit state has another
 * part of that kind) are cleared, and the emblem views of the garage slot are emptied. */
/* @orig customize 0x0000B984 */
void customize_drop_emblems_on_changed_parts(CustomMachine* machine, CustomMachine* backup) {
    u8 kind;
    u8 i;

    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        if (backup->parts[kind].part_id == g_customize_edit.parts[kind].part_id) {
            continue;
        }
        for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
            if ((machine->emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) && machine->emblems[i].part == kind) {
                mem_set_fast(&machine->emblems[i], 0, sizeof(CustomEmblem));
            }
        }
        emblem_hide();
        emblem_views_clear(&g_customize_emblem_views[g_customize_work.machine], 1);
    }
}

/* The machine customize's model of the garage slot worked on (s_edit_model with the part models of its parts in
 * s_edit_disp, and its emblems), set up in the slot's emblem view so that the emblems can be edited on it. */
/* @orig customize 0x0000BA74 */
void customize_edit_model_create(void) {
    u8 slot = (u8)g_customize_work.machine;
    u8 kind;
    CustomMachine* custom;
    SelCustomView* view;

    /* port: 0x440 and 0xA20 bytes on the console */
    s_edit_model = alloc_malloc(g_main_heap, sizeof(SelMachineModel), s_file_name, 4737);
    s_edit_disp = alloc_malloc(g_main_heap, sizeof(SelMachineDisp), s_file_name, 4738);
    mem_set_fast(s_edit_model, 0, sizeof(SelMachineModel));
    mem_set_fast(s_edit_disp, 0, sizeof(SelMachineDisp));
    custom = &g_customize_garage.machines[slot];
    s_edit_model->custom = s_edit_disp;
    /* g_customize_part_disps[n] holds body n, cockpit CUSTOMIZE_PART_DISP_NUM + n, booster 2 * ... + n */
    for (kind = 0; kind < SEL_PART_NUM; kind++) {
        mem_copy_fast(&s_edit_disp->records[kind], /* OOB-6: the index of the next line */
                      &g_customize_part_disps[custom->parts[kind].part_id - kind * CUSTOMIZE_PART_DISP_NUM].records[kind],
                      sizeof(SelMachineDispRecord));
    }
    s_edit_model->flags = SEL_MACHINE_MODEL_FLAG_PARTS;
    s_edit_model->emblem_set = car_emblem_load(custom, 2);
    view = &g_customize_emblem_views[slot];
    view->proj_num = EMBLEM_PROJ_NUM;
    s_edit_model->model_slot = 1;
    view->model = s_edit_model;
    view->draw_depth = emblem_draw_depth_model;
    view->draw_part = emblem_draw_edit;
    view->is_ready = emblem_view_is_ready;
    view->skip_draw = NULL;
    view->flags = CUSTOMIZE_VIEW_FLAG_SET_UP;
    emblem_view_setup(custom, view);
}

/* Frees what customize_edit_model_create allocated. */
/* @orig customize 0x0000BC60 */
void customize_edit_model_free(void) {
    if (s_edit_model != NULL) {
        car_emblem_free(s_edit_model);
    }
    if (s_edit_disp != NULL) {
        alloc_free(g_main_heap, s_edit_disp, s_file_name, 4781);
    }
    if (s_edit_model != NULL) {
        alloc_free(g_main_heap, s_edit_model, s_file_name, 4783);
    }
    s_edit_model = NULL;
    s_edit_disp = NULL;
}

/* Starts the transition counter of the module (g_customize_work.trans): pos runs from `pos` by `step` per frame
 * until it reaches `end` (customize_trans_update); flags: CUSTOMIZE_TRANS_*. */
/* @orig customize 0x0000BD00 */
void customize_trans_start(s16 step, s16 pos, s16 end, u32 flags) {
    g_customize_work.trans.flags = 0;
    g_customize_work.trans.flags |= CUSTOMIZE_TRANS_ACTIVE;
    g_customize_work.trans.flags |= flags;
    g_customize_work.trans.step = step;
    g_customize_work.trans.pos = pos;
    g_customize_work.trans.end = end;
}

/* Once per frame (customize_frame): advances a running transition; it ends when pos reaches end. */
/* @orig customize 0x0000BD30 */
void customize_trans_update(void) {
    RaceSetupTrans* trans = &g_customize_work.trans;

    if (!(trans->flags & CUSTOMIZE_TRANS_ACTIVE)) {
        return;
    }
    trans->pos += trans->step;
    if ((trans->step > 0 && trans->pos >= trans->end) || (trans->step < 0 && trans->pos <= trans->end)) {
        trans->flags = 0;
    }
}
