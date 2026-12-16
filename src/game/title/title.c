/* title.c - the title module (fze.title.rel, source file "title.c", the file name of its allocations): the
 * start-up logos (SMD_TITLE_LOGO); at the first boot the progressive-scan prompt (SMD_TITLE_PROG) and the memory
 * card check with the user name entry of name_entry.c (SMD_TITLE_MEMCARD); the title screen (SMD_TITLE_MAIN);
 * the attract mode, in turn the demo race under the title logo (SMD_TITLE_DEMO) and the story movie
 * (SMD_TITLE_MOVIE, handed to the movie mode). START leaves for the mode select (MD_SEL). The information
 * screens of the arcade version (SMD_TITLE_OPERATION, _CARD, _RANKING) run operation.c; no scene leads to them
 * on the GameCube. Entry point: title_prolog (module table), which installs the driver hooks title_frame,
 * title_run_tasks and title_scene_start; the submodes are in s_scenes (menu, warning and rating are empty). The
 * memory card check works on s_card (TitleCardCheck) with the texts of s_card_messages; the declarations are in
 * title/title.h, and docs/ARCHITECTURE.md tells how main.rel loads the menu modules. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "title/title.h"
#include "dolphin/card.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/ghost.h"
#include "main/light.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/relocation.h"
#include "main/sound.h"
#include "title/operation.h"
#include "dol/screen2d.h"
#include "title/name_entry.h"
#include "dol/gxutil.h"
#include "main/spline.h"
#include "main/background.h"
#include "main/camera.h"
#include "main/enemy_ctrl.h"
#include "main/screen_effect.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sound effects (sound_se_play). */
#define TITLE_SE_WINDOW 0xA9010600u /* a message window opens */
#define TITLE_SE_DECIDE 0xA9011100u /* A / YES */
#define TITLE_SE_CANCEL 0xA9011000u /* B / NO */
#define TITLE_SE_CURSOR 0xA9011300u /* cursor moved */

/* Layers of the 2D drawing (sprite_set_wide_center). */
#define TITLE_LAYER_FOOTER 0x60
#define TITLE_LAYER_LOGO 0x140
#define TITLE_LAYER_BACK 0x220

/* Sprites (BITMAP_ID). */
#define TITLE_SPRITE_COPYRIGHT BITMAP_ID(BITMAP_CTGR_ADV, 0)
#define TITLE_SPRITE_PRESS_START BITMAP_ID(BITMAP_CTGR_ADV, 2)
#define TITLE_SPRITE_LOGO BITMAP_ID(BITMAP_CTGR_ADVGC, 0)
#define TITLE_SPRITE_LOGO_GLOW BITMAP_ID(BITMAP_CTGR_ADVGC, 2)

/* FontSprite.flags anchors (font.h SPRITE_ALIGN). */
/* centred on x, top edge at y */
#define TITLE_SPRITE_TOP_CENTER SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_START)
#define TITLE_SPRITE_CENTERED SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_CENTER)
#define TITLE_SPRITE_BOTTOM_LEFT SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_END) /* left edge at x, bottom at y */

/* s_logo_screens: id of an entry that draws nothing (a black screen), end of the list. */
#define TITLE_LOGO_BLANK (-2)
#define TITLE_LOGO_END (-1)
/* Frames a start-up logo screen is shown, and of its fade in / out. */
#define TITLE_LOGO_FRAMES 280
#define TITLE_LOGO_FADE_FRAMES 30

/* Frames of the title screen before the logos (and the attract mode) start again. */
#define TITLE_TITLE_FRAMES 600
/* Frames of a fade (fade_start). */
#define TITLE_FADE_FRAMES 15

/* The attract demo race: s_demo_timer counts down from s_demo_steps[0].frames; the title logo fades in
 * and out at the start and fades in again near the end. */
#define TITLE_DEMO_LOGO_IN_START 0x2B20  /* 11040 */
#define TITLE_DEMO_LOGO_IN_END 0x2AE4    /* 10980 */
#define TITLE_DEMO_LOGO_OUT_START 0x29B8 /* 10680 */
#define TITLE_DEMO_LOGO_OUT_END 0x297C   /* 10620 */
#define TITLE_DEMO_LOGO_FINAL 0x4B0      /* 1200 */
#define TITLE_DEMO_LOGO_FINAL_END 0x3FC  /* 1020 */

/* Rows of s_card_messages used here. */
#define TITLE_CARD_MSG_YES 39
#define TITLE_CARD_MSG_NO 40
#define TITLE_CARD_MSG_NUM 113

/* Memory card check states (s_card.state). */
enum {
    CARD_CHECK_START = 0,             /* count the attempt, clear the file info */
    CARD_CHECK_MOUNT = 1,             /* mount the card in slot A to read its state */
    CARD_CHECK_READ_SYS = 2,          /* (unused) read the system file */
    CARD_CHECK_READ_SYS_WAIT = 3,     /* (unused) */
    CARD_CHECK_MOUNTED = 4,           /* -> CARD_CHECK_INFO */
    CARD_CHECK_INFO = 5,              /* card present? game file? free space? */
    CARD_CHECK_WAIT_IDLE = 6,         /* (unused) waits for the card, -> CARD_CHECK_WAIT_FILE */
    CARD_CHECK_WAIT_FILE = 7,         /* (unused) waits, then load the game file or check the space */
    CARD_CHECK_NO_CARD = 8,           /* no card: ask */
    CARD_CHECK_NO_CARD_ASK = 9,       /* "not inserted ... continue without saving?" */
    CARD_CHECK_NO_SAVE = 10,          /* "can save later from Options" */
    CARD_CHECK_RETRY = 11,            /* -> CARD_CHECK_RETRY_ASK */
    CARD_CHECK_RETRY_ASK = 12,        /* "insert a card, A when ready, B to cancel" */
    CARD_CHECK_CANCELLED = 13,        /* "cancelled" for a while */
    CARD_CHECK_CANCELLED_INFO = 14,   /* "can save later from Options" */
    CARD_CHECK_LOAD = 15,             /* load the game file */
    CARD_CHECK_LOAD_WAIT = 16,        /* wait for the load */
    CARD_CHECK_WAIT_SPACE = 17,       /* (unused) waits for the card, -> CARD_CHECK_SPACE */
    CARD_CHECK_SPACE = 18,            /* enough space for a new file? */
    CARD_CHECK_CREATE = 19,           /* -> CARD_CHECK_CREATE_ASK */
    CARD_CHECK_CREATE_ASK = 20,       /* "no save file, create one?" */
    CARD_CHECK_NO_SPACE = 21,         /* -> CARD_CHECK_NO_SPACE_ASK */
    CARD_CHECK_NO_SPACE_ASK = 22,     /* "not enough space ... continue without saving?" */
    CARD_CHECK_NO_SPACE_INFO = 23,    /* "can save later from Options" */
    CARD_CHECK_SAVE = 24,             /* save the new game file with the name */
    CARD_CHECK_TO_NAME_ENTRY = 25,    /* "advancing to user name registration" */
    CARD_CHECK_NAME_ENTRY = 26,       /* start the name entry */
    CARD_CHECK_NAME_ENTRY_RUN = 27,   /* name entry, then "register this name?" */
    CARD_CHECK_REMOVED = 28,          /* "card removed, cancelled" for a while */
    CARD_CHECK_SAVE_WAIT = 29,        /* wait for the save */
    CARD_CHECK_SAVE_FAILED = 30,      /* -> CARD_CHECK_SAVE_FAILED_ASK */
    CARD_CHECK_SAVE_FAILED_ASK = 31,  /* "could not be saved ... continue without saving?" */
    CARD_CHECK_SAVE_FAILED_INFO = 32, /* "can save later from Options" */
    CARD_CHECK_BROKEN = 33,           /* -> CARD_CHECK_BROKEN_ASK */
    CARD_CHECK_BROKEN_ASK = 34,       /* "corrupted / damaged ... continue without saving?" */
    CARD_CHECK_WRONG_DEVICE = 35,     /* -> CARD_CHECK_WRONG_DEVICE_ASK */
    CARD_CHECK_WRONG_DEVICE_ASK = 36, /* "device not supported" A: continue, Y: try again */
    CARD_CHECK_FINISH = 37,           /* the check is over */
    CARD_CHECK_FINISH_WAIT = 38,      /* until memcard_space_dialog_draw has closed its dialog */
    CARD_CHECK_END_FRAME_1 = 39,      /* one frame, then CARD_CHECK_END_FRAME_2 */
    CARD_CHECK_END_FRAME_2 = 40,      /* one frame, then CARD_CHECK_NEXT_SCENE */
    CARD_CHECK_NEXT_SCENE = 41,       /* go on with the attract mode */
    CARD_CHECK_STATE_NUM
};

/* Memory card check work (s_demo_skipped + 0x244 .. 0x287: the offsets below plus 0x244 are those of the
 * title module's .bss block). */
typedef struct TitleCardCheck {
    /* 0x00 */ s32 frame;       /* frames in the current state */
    /* 0x04 */ u8 prev_state;   /* state of the previous frame */
    /* 0x08 */ u32 attempts;    /* CARD_CHECK_START count */
    /* 0x0C */ u8 state;        /* CARD_CHECK_* */
    /* 0x0D */ u8 unused_0D;    /* not used by the game */
    /* 0x0E */ u8 file_found;   /* the card holds a game file */
    /* 0x10 */ s32 free_blocks; /* free blocks on the card */
    /* 0x14 */ s32 free_files;  /* free directory entries on the card */
    /* 0x18 */ s32 result;      /* last result of a card operation (CARD_RESULT_*) */
    /* 0x1C */ u8 cursor;       /* 0: YES, 1: NO */
    /* 0x20 */ s32 timer;       /* frames a message stays */
    /* 0x24 */ char name[0x20]; /* user name from the name entry */
} TitleCardCheck;               /* console size = 0x44 */

/* One sprite of a start-up logo screen. */
typedef struct TitleLogoSprite {
    /* 0x00 */ s32 id;   /* BITMAP_ID, TITLE_LOGO_BLANK, TITLE_LOGO_END */
    /* 0x04 */ u8 flags; /* FontSprite.flags */
    /* 0x05 */ u8 pad_05;
    /* 0x06 */ u16 y;
} TitleLogoSprite; /* size = 0x8 */

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* port: lbl_8_data_0 .. lbl_8_data_1F8 and the table at lbl_8_data_0 + 0x200 hold the state names of
 * an arcade link mode ("NON", "MASTER RECV", "MASTER SEND", "SLAVE SEND", "SLAVE RECV", "INIT", "TEST",
 * "TESTEND", "SETUP", "SETUP_DONE", "SETUP_COUNTER", "SETUP_CNT_DONE", "UNLINK", "COIN", "ENTRY_WAIT",
 * "CHALLENGER", "CHALLENGER_OK", "ENTRY", "ENTRY_OK", "SINGLECHECK", "SINGLECHECK_OK", "COURSE",
 * "COURSE_OK", "COURSE_DATA", "COURSE_DATA_OK", "MACHINE", "MACHINE_OK", "CONFIG", "CONFIG_OK",
 * "COUNTERADJUST", "LINKWAIT", "LINKWAITOK", "LINKSEL", "LINKDELIVERYSTART", "LINKDELIVERY",
 * "LINKDELIVERYOK", "LINKSELOK", "COURSEVIEW", "COURSEVIEW_OK", "LINKREQ", "LINKSTANDBY", "LINKOK",
 * "LINK", "PAUSE", "ERROR"); nothing in the module references them. */

/* s_scenes (the names lbl_8_data_2B4 .. lbl_8_data_310): the scenes, indexed by
 * g_game_submode - SMD_TITLE_PROG. */
/* Number of submodes of the title module (SMD_TITLE_PROG .. SMD_TITLE_MOVIE). */
#define TITLE_SCENE_NUM (SMD_TITLE_BOTTOM - SMD_TITLE_PROG)

static const TitleScene s_scenes[TITLE_SCENE_NUM] = {
    {"prog", title_prog_init, title_prog_update, title_prog_exit},
    {"memcard", title_memcard_init, title_memcard_update, title_memcard_exit},
    {"title", title_title_init, title_title_update, title_title_exit},
    {"demo", title_demo_init, title_demo_update, title_demo_exit},
    {"menu", title_menu_init, title_menu_update, title_menu_exit},
    {"logo", title_logo_init, title_logo_update, title_logo_exit},
    {"warning", title_warning_init, title_warning_update, title_warning_exit},
    {"operation", title_operation_init, title_operation_update, title_operation_exit},
    {"rating", title_rating_init, title_rating_update, title_rating_exit},
    {"card", title_card_init, title_card_update, title_card_exit},
    {"ranking", title_ranking_init, title_ranking_update, title_ranking_exit},
    {"movie", title_movie_init, title_movie_update, title_movie_exit},
};

/* lbl_8_data_0 + 0x434: source file name passed to the heap functions. */
static const char s_file_name[] = "title.c";

/* lbl_8_rodata_0 + 0x48: the start-up logo screens, two sprites each (the second id TITLE_LOGO_END:
 * none); the list ends with TITLE_LOGO_END. Screen 0 (black) is shown only when START may skip the
 * logos. */
static const TitleLogoSprite s_logo_screens[][2] = {
    {{TITLE_LOGO_BLANK, 0, 0, 0}, {TITLE_LOGO_BLANK, 0, 0, 0}},
    {{BITMAP_ID(BITMAP_CTGR_LOGO, 0), TITLE_SPRITE_TOP_CENTER, 0, 99},
     {BITMAP_ID(BITMAP_CTGR_LOGO, 1), TITLE_SPRITE_TOP_CENTER, 0, 256}},
    {{BITMAP_ID(BITMAP_CTGR_LOGO, 3), TITLE_SPRITE_CENTERED, 0, 240}, {TITLE_LOGO_END, 0, 0, 0}},
    {{TITLE_LOGO_END, 0, 0, 0}, {TITLE_LOGO_END, 0, 0, 0}},
};

/* Texts of the steps of the demo race (title_demo_frame). */
enum {
    TITLE_DEMO_TEXT_NONE = 0,
    TITLE_DEMO_TEXT_NINTENDO = 1, /* "NINTENDO" */
    TITLE_DEMO_TEXT_AV = 2,       /* "AMUSEMENT VISION" */
    TITLE_DEMO_TEXT_FZERO = 3,    /* "F-ZERO for GC" */
    TITLE_DEMO_TEXT_ALL = 4,      /* the three */
    TITLE_DEMO_TEXT_WELCOME = 5,  /* "WELCOME TO" / "OVER 2000km/h WORLD!" */
    TITLE_DEMO_TEXT_END = 6       /* the demo race ends */
};

/* One step of the demo race. */
typedef struct TitleDemoStep {
    /* 0x00 */ s16 frames;
    /* 0x02 */ s16 text; /* TITLE_DEMO_TEXT_* */
} TitleDemoStep;         /* size = 0x4 */

/* lbl_8_data_0 + 0x3D8 (and the strings at + 0x3E0 .. 0x41C): the steps of the demo race; this
 * version shows no text (the race runs 11040 frames, then ends). */
static const TitleDemoStep s_demo_steps[] = {
    {11040, TITLE_DEMO_TEXT_NONE},
    {300, TITLE_DEMO_TEXT_END},
};

/* lbl_8_data_0 + 0x43C .. 0x478 (and s_vehicle_sel_path): files of the attract scenes. */
static const char s_vehicle_sel_path[] = "vehicle/vehicle_sel.arc.lz";

/* The texts of the memory card check per language (g_language); German, French, Spanish and Italian
 * are empty (one shared empty string, s_text_empty at .data 0x6DB8: the code compares the pointers of
 * s_msg_no_space with others). The Japanese texts are Shift-JIS; "[...]" after a kanji holds its kana reading
 * for the font code. */
static const char s_text_empty[] = "";

/* s_card_messages: the memory card messages of main.rel memcard.c, one row per message (title.c uses
 * only YES and NO); "GER" .. "ITA" entries are placeholders of the original. */
static const char* const s_card_messages[113][TITLE_LANG_NUM] = {
    /* 0 */ {
        "A Memory Card is not inserted in SLOT.\nPlease properly insert a Memory Card.",
        "NOCARD GER",
        "NOCARD FRA",
        "NOCARD SPA",
        "NOCARD ITA",
        "SLOT\x82\xC9\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xAA\x8C\xA9[\x82\xDD]"
        "\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83"
        "\x68\x82\xCC\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]\x82\xF0\x8A\x6D[\x82\xA9\x82\xAD]\x94\x46["
        "\x82\xC9\x82\xF1]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 1 */
    {
        "The device in SLOT is not supported.\nPlease insert a Memory Card.",
        "WRONGDEVICE GER",
        "WRONGDEVICE FRA",
        "WRONGDEVICE SPA",
        "WRONGDEVICE ITA",
        "SLOT\x82\xC9\x82\xCD\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x88\xC8[\x82\xA2]\x8A\x4F["
        "\x82\xAA\x82\xA2]"
        "\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x82\xB3\x82\xB3\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x81\x83"
        "\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\x82\xB3\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2"
        "\x81\x42",
    },
    /* 2 */
    {
        "A fatal error has occured.\nTurn the power off and refer to the Nintendo GameCube\nhardware manual for "
        "details. ",
        "FATAL GER",
        "FATAL FRA",
        "FATAL SPA",
        "FATAL ITA",
        "\x92\x76[\x82\xBF]\x96\xBD[\x82\xDF\x82\xA2]\x93\x49[\x82\xC4\x82\xAB]"
        "\x82\xC8\x83\x47\x83\x89\x81\x5B\x82\xAA\x8B\x4E[\x82\xA8]"
        "\x82\xB1\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81\x42\n\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x70\x83\x8F\x81\x5B\x83\x7B\x83\x5E\x83\x93\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\n\x93\x64["
        "\x82\xC5\x82\xF1]\x8C\xB9[\x82\xB0\x82\xF1]\x82\xF0\x82\x6E\x82\x65\x82\x65\x82\xC9\x82\xB5\x81\x41\n\x96\x7B["
        "\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x8E\xE6[\x82\xC6]\x82\xE8\x88\xB5["
        "\x82\xA0\x82\xC2\x82\xA9]\x82\xA2\x90\xE0[\x82\xB9\x82\xC2]\x96\xBE[\x82\xDF\x82\xA2]\x8F\x91["
        "\x82\xB5\x82\xE5]\x82\xCC\n\x8E\x77[\x82\xB5]\x8E\xA6[\x82\xB6]\x82\xC9\x8F\x5D[\x82\xB5\x82\xBD\x82\xAA]"
        "\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 3 */
    {
        "This data version is incorrect.\nSave game data again in the Game Data menu in Options. ",
        "VERSION GER",
        "VERSION FRA",
        "VERSION SPA",
        "VERSION ITA",
        "\x83\x66\x81\x5B\x83\x5E\x82\xCC\x83\x6F\x81\x5B\x83\x57\x83\x87\x83\x93\x82\xAA\x88\xE1[\x82\xBF\x82\xAA]"
        "\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x49\x83\x76\x83\x56\x83\x87\x83\x93\x82\xCC\x83\x51\x81\x5B\x83\x80\x83"
        "\x66\x81\x5B\x83\x5E\x82\xC5\n\x83\x66\x81\x5B\x83\x5E\x82\xF0\x83\x5A\x81\x5B\x83\x75\x82\xB5\x92\xBC["
        "\x82\xC8\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 4 */
    {
        "\x83\x9F \x81\x63 Continue without loading\n  \x83\xB2 \x81\x63 Try again ",
        "CAPTION_LOAD_RETRY GER",
        "CAPTION_LOAD_RETRY FRA",
        "CAPTION_LOAD_RETRY SPA",
        "CAPTION_LOAD_RETRY ITA",
        "\x83\x9F\x81\x63\x83\x8D\x81\x5B\x83\x68\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]\x82\xED\x82\xE9 "
        "\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 5 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB2 \x81\x63 Try again ",
        "CAPTION_SAVE_RETRY GER",
        "CAPTION_SAVE_RETRY FRA",
        "CAPTION_SAVE_RETRY SPA",
        "CAPTION_SAVE_RETRY ITA",
        "\x83\x9F\x81\x63\x83\x5A\x81\x5B\x83\x75\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]\x82\xED\x82\xE9 "
        "\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 6 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB2 \x81\x63 Try again",
        "CAPTION_LIST_RETRY GER",
        "CAPTION_LIST_RETRY FRA",
        "CAPTION_LIST_RETRY SPA",
        "CAPTION_LIST_RETRY ITA",
        "\x83\x9F\x81\x63\x83\x8A\x83\x58\x83\x67\x82\xF0\x8E\xE6[\x82\xC6]\x82\xE7\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9 \x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 7 */
    {
        "\x83\x9F \x81\x63 Continue without erasing\n\x83\xB2 \x81\x63 Try again ",
        "CAPTION_DELETE_RETRY GER",
        "CAPTION_DELETE_RETRY FRA",
        "CAPTION_DELETE_RETRY SPA",
        "CAPTION_DELETE_RETRY ITA",
        "\x83\x9F\x81\x63\x8F\xC1[\x82\xAF]\x82\xB3\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]\x82\xED\x82\xE9 "
        "\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 8 */
    {
        "\x83\x9F \x81\x63 Continue without checking\n\x83\xB2 \x81\x63 Try again ",
        "CAPTION_DELETE_RETRY GER",
        "CAPTION_DELETE_RETRY FRA",
        "CAPTION_DELETE_RETRY SPA",
        "CAPTION_DELETE_RETRY ITA",
        "\x83\x9F\x81\x63\x83\x60\x83\x46\x83\x62\x83\x4E\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]\x82\xED\x82\xE9 "
        "\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 9 */
    {
        "\x83\x9F \x81\x63 Continue without loading\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Choose Slot ",
        "CAPTION_LOAD_RETRY_CHOICE GER",
        "CAPTION_LOAD_RETRY_CHOICE FRA",
        "CAPTION_LOAD_RETRY_CHOICE SPA",
        "CAPTION_LOAD_RETRY_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x8D\x81\x5B\x83\x68\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 10 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Choose Slot ",
        "CAPTION_SAVE_RETRY_CHOICE GER",
        "CAPTION_SAVE_RETRY_CHOICE FRA",
        "CAPTION_SAVE_RETRY_CHOICE SPA",
        "CAPTION_SAVE_RETRY_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x5A\x81\x5B\x83\x75\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 11 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB2 \x81\x63 Try again ",
        "CAPTION_LIST_RETRY_CHOICE GER",
        "CAPTION_LIST_RETRY_CHOICE FRA",
        "CAPTION_LIST_RETRY_CHOICE SPA",
        "CAPTION_LIST_RETRY_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x8A\x83\x58\x83\x67\x82\xF0\x8E\xE6[\x82\xC6]\x82\xE7\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 12 */
    {
        "\x83\x9F \x81\x63 Continue without erasing\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Choose Slot ",
        "CAPTION_DELETE_RETRY_CHOICE GER",
        "CAPTION_DELETE_RETRY_CHOICE FRA",
        "CAPTION_DELETE_RETRY_CHOICE SPA",
        "CAPTION_DELETE_RETRY_CHOICE ITA",
        "\x83\x9F\x81\x63\x8F\xC1[\x82\xAF]\x82\xB3\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 13 */
    {
        "\x83\x9F \x81\x63 Continue without checking\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Choose Slot ",
        "CAPTION_DELETE_RETRY_CHOICE GER",
        "CAPTION_DELETE_RETRY_CHOICE FRA",
        "CAPTION_DELETE_RETRY_CHOICE SPA",
        "CAPTION_DELETE_RETRY_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x60\x83\x46\x83\x62\x83\x4E\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 14 */
    {
        "Please press the \x83\x9F Button. ",
        "CAPTION_A GER",
        "CAPTION_A FRA",
        "CAPTION_A SPA",
        "CAPTION_A ITA",
        "\x83\x9F\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 15 */
    {
        "\x83\x9F \x81\x63 Delete file",
        "CAPTION_A GER",
        "CAPTION_A FRA",
        "CAPTION_A SPA",
        "CAPTION_A ITA",
        "\x83\x9F\x81\x63\x8F\xC1[\x82\xAF]\x82\xB7",
    },
    /* 16 */
    {
        "\x83\x9F \x81\x63 Continue without loading\n\x83\xB4 \x81\x63 Choose a Slot ",
        "CAPTION_LOAD_CHOICE GER",
        "CAPTION_LOAD_CHOICE FRA",
        "CAPTION_LOAD_CHOICE SPA",
        "CAPTION_LOAD_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x8D\x81\x5B\x83\x68\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 17 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB4 \x81\x63 Choose a Slot ",
        "CAPTION_SAVE_CHOICE GER",
        "CAPTION_SAVE_CHOICE FRA",
        "CAPTION_SAVE_CHOICE SPA",
        "CAPTION_SAVE_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x5A\x81\x5B\x83\x75\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 18 */
    {
        "\x83\x9F \x81\x63 Continue without saving",
        "CAPTION_LIST_CHOICE GER",
        "CAPTION_LIST_CHOICE FRA",
        "CAPTION_LIST_CHOICE SPA",
        "CAPTION_LIST_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x8A\x83\x58\x83\x67\x82\xF0\x8E\xE6[\x82\xC6]\x82\xE7\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9",
    },
    /* 19 */
    {
        "\x83\x9F \x81\x63 Continue without erasing\n\x83\xB4 \x81\x63 Choose a Slot ",
        "CAPTION_DELETE_CHOICE GER",
        "CAPTION_DELETE_CHOICE FRA",
        "CAPTION_DELETE_CHOICE SPA",
        "CAPTION_DELETE_CHOICE ITA",
        "\x83\x9F\x81\x63\x82\xAF\x82\xB3\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 20 */
    {
        "\x83\x9F \x81\x63 Continue without checking\n\x83\xB4 \x81\x63 Choose a Slot ",
        "CAPTION_DELETE_CHOICE GER",
        "CAPTION_DELETE_CHOICE FRA",
        "CAPTION_DELETE_CHOICE SPA",
        "CAPTION_DELETE_CHOICE ITA",
        "\x83\x9F\x81\x63\x83\x60\x83\x46\x83\x62\x83\x4E\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB4\x81\x63\x83\x58\x83\x8D\x83\x62\x83\x67\x82\xF0\x91\x49[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 21 */
    {
        "\x83\x9F \x81\x63 Continue without loading\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Format ",
        "CAPTION_LOAD_RETRY_FORMAT GER",
        "CAPTION_LOAD_RETRY_FORMAT FRA",
        "CAPTION_LOAD_RETRY_FORMAT SPA",
        "CAPTION_LOAD_RETRY_FORMAT ITA",
        "\x83\x9F\x81\x63\x83\x8D\x81\x5B\x83\x68\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83\x67\x82\xB7\x82\xE9",
    },
    /* 22 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Format ",
        "CAPTION_SAVE_RETRY_FORMAT GER",
        "CAPTION_SAVE_RETRY_FORMAT FRA",
        "CAPTION_SAVE_RETRY_FORMAT SPA",
        "CAPTION_SAVE_RETRY_FORMAT ITA",
        "\x83\x9F\x81\x63\x83\x5A\x81\x5B\x83\x75\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83\x67\x82\xB7\x82\xE9",
    },
    /* 23 */
    {
        "\x83\x9F \x81\x63 Continue without saving\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Format ",
        "CAPTION_LIST_RETRY_FORMAT GER",
        "CAPTION_LIST_RETRY_FORMAT FRA",
        "CAPTION_LIST_RETRY_FORMAT SPA",
        "CAPTION_LIST_RETRY_FORMAT ITA",
        "\x83\x9F\x81\x63\x83\x8A\x83\x58\x83\x67\x82\xF0\x82\xC6\x82\xE7\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83\x67\x82\xB7\x82\xE9",
    },
    /* 24 */
    {
        "\x83\x9F \x81\x63 Continue without erasing\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Format ",
        "CAPTION_DELETE_RETRY_FORMAT GER",
        "CAPTION_DELETE_RETRY_FORMAT FRA",
        "CAPTION_DELETE_RETRY_FORMAT SPA",
        "CAPTION_DELETE_RETRY_FORMAT ITA",
        "\x83\x9F\x81\x63\x82\xAF\x82\xB3\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83\x67\x82\xB7\x82\xE9",
    },
    /* 25 */
    {
        "\x83\x9F \x81\x63 Continue without checking\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Format ",
        "CAPTION_DELETE_RETRY_FORMAT GER",
        "CAPTION_DELETE_RETRY_FORMAT FRA",
        "CAPTION_DELETE_RETRY_FORMAT SPA",
        "CAPTION_DELETE_RETRY_FORMAT ITA",
        "\x83\x9F\x81\x63\x83\x60\x83\x46\x83\x62\x83\x4E\x82\xB9\x82\xB8\x82\xC9\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE9\n\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43 "
        "\x83\xB4\x81\x63\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83\x67\x82\xB7\x82\xE9",
    },
    /* 26 */
    {
        "\x83\x9F \x81\x63 Begin without saveing\n\x83\xB2 \x81\x63 Try again",
        "CAPTION_SAVE_RETRY GER",
        "CAPTION_SAVE_RETRY FRA",
        "CAPTION_SAVE_RETRY SPA",
        "CAPTION_SAVE_RETRY ITA",
        "\x83\x9F\x81\x63\x83\x5A\x81\x5B\x83\x75\x82\xB9\x82\xB8\x82\xC9\x8E\x6E[\x82\xCD\x82\xB6]\x82\xDF\x82\xE9 "
        "\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43",
    },
    /* 27 */
    {
        "\x83\x9F \x81\x63 Begin without saving\n\x83\xB2 \x81\x63 Try again\n\x83\xB4 \x81\x63 Reset and access "
        "system Memory Card screen",
        "CAPTION_SAVE_RETRY GER",
        "CAPTION_SAVE_RETRY FRA",
        "CAPTION_SAVE_RETRY SPA",
        "CAPTION_SAVE_RETRY ITA",
        "\x83\x9F\x81\x63\x83\x5A\x81\x5B\x83\x75\x82\xB9\x82\xB8\x82\xC9\x8E\x6E[\x82\xCD\x82\xB6]\x82\xDF\x82\xE9 "
        "\x83\xB2\x81\x63\x83\x8A\x83\x67\x83\x89\x83\x43\n\x83\xB4\x81\x63\x83\x8A\x83\x5A\x83\x62\x83\x67\x82\xB5\x82"
        "\xC4\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xD6",
    },
    /* 28 */
    {
        "Choose the Slot with the Memory Card inserted. ",
        "CHOICE_SLOT GER",
        "CHOICE_SLOT FRA",
        "CHOICE_SLOT SPA",
        "CHOICE_SLOT ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\x82\xB3\x82\xB5\x82\xBD\x83\x58\x83\x8D\x83"
        "\x62\x83\x67\x82\xF0\n\x91\x49[\x82\xA6\x82\xE7]\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 29 */
    {
        "Use  \x83\xAD or \x83\xB5to select.\nPress the \x83\x9F Button to confirm and the \x83\xA0 Button cancel. ",
        "CAPTION_CHOICE GER",
        "CAPTION_CHOICE FRA",
        "CAPTION_CHOICE SPA",
        "CAPTION_CHOICE ITA",
        "\x83\xAD\x82\xA9\x83\xB5\x82\xC5\x91\x49[\x82\xA6\x82\xE7]\x82\xF1\x82\xC5\x81\x41\x83\x9F\x82\xC5\x8C\x88["
        "\x82\xAB]"
        "\x82\xDF\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n\x83\xA0\x82\xC5\x83\x4C\x83\x83\x83\x93\x83\x5A\x83"
        "\x8B\x82\xB5\x82\xDC\x82\xB7\x81\x42",
    },
    /* 30 */
    {
        "The FILE Data save to the Memory Card\nin SLOT has been cancelled.",
        "NOSAVE_EXIT GER",
        "NOSAVE_EXIT FRA",
        "NOSAVE_EXIT SPA",
        "NOSAVE_EXIT ITA",
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xCC\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xD6\x82\xCC"
        "\x83\x5A\x81\x5B\x83\x75\x82\xF0\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x8E\x7E[\x82\xB5]"
        "\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 31 */
    {
        "The Memory Card in SLOT\nis damaged and cannot be used.",
        "WRONG_SECTOR GER",
        "WRONG_SECTOR FRA",
        "WRONG_SECTOR SPA",
        "WRONG_SECTOR ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\n\x82\xB1\x82\xED\x82\xEA\x82\xC4"
        "\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8E\x67[\x82\xB5]\x97\x70[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 32 */
    {
        "The Memory Card in SLOT\nis damaged and cannot be used.",
        "WRONG_CARD GER",
        "WRONG_CARD FRA",
        "WRONG_CARD SPA",
        "WRONG_CARD ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\n\x82\xB1\x82\xED\x82\xEA\x82\xC4"
        "\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8E\x67[\x82\xB5]\x97\x70[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 33 */
    {
        "The Memory Card in SLOT\nis corrupted and must be formatted.\nOK to format the Memory Card now?",
        "ENCODING GER",
        "ENCODING FRA",
        "ENCODING SPA",
        "ENCODING ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\x8E\x67[\x82\xC2\x82\xA9]"
        "\x82\xA6\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\x93"
        "\xFC[\x82\xA2]\x82\xEA\x92\xBC[\x82\xC8\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 34 */
    {
        "The Memory Card in SLOT\nis corrupted and must be formatted.",
        "ENCODING GER",
        "ENCODING FRA",
        "ENCODING SPA",
        "ENCODING ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\x8E\x67[\x82\xC2\x82\xA9]"
        "\x82\xA6\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\x93"
        "\xFC[\x82\xA2]\x82\xEA\x92\xBC[\x82\xC8\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 35 */
    {
        "The Memory Card in SLOT\nis corrupted and must be formatted.\nOK to format the Memory Card now?",
        "FORMAT_QUERY GER",
        "FORMAT_QUERY FRA",
        "FORMAT_QUERY SPA",
        "FORMAT_QUERY ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\x83\x66\x81\x5B\x83\x5E\x82\xAA\n"
        "\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83"
        "\x67\x82\xAA\x95\x4B\x97\x76\x82\xC5\x82\xB7\x81\x42\n\x83\x74\x83\x48\x81\x5B\x83\x7D\x83\x62\x83\x67\x82\xB5"
        "\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81\x48",
    },
    /* 36 */
    {
        "OK to format the\nMemory Card in SLOT?",
        "FORMAT_QUERY2 GER",
        "FORMAT_QUERY2 FRA",
        "FORMAT_QUERY2 SPA",
        "FORMAT_QUERY2 ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\n\x83\x74\x83\x48\x81\x5B\x83\x7D"
        "\x83\x62\x83\x67\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81\x48",
    },
    /* 37 */
    {
        "Slot A",
        "SLOT_A GER",
        "SLOT_A FRA",
        "SLOT_A SPA",
        "SLOT_A ITA",
        "\x83\x58\x83\x8D\x83\x62\x83\x67\x82\x60",
    },
    /* 38 */
    {
        "Slot B",
        "SLOT_B GER",
        "SLOT_B FRA",
        "SLOT_B SPA",
        "SLOT_B ITA",
        "\x83\x58\x83\x8D\x83\x62\x83\x67\x82\x61",
    },
    /* 39 */
    {
        "YES",
        "HAI GER",
        "HAI FRA",
        "HAI SPA",
        "HAI ITA",
        "\x82\xCD\x82\xA2",
    },
    /* 40 */
    {
        "NO",
        "IIE GER",
        "IIE FRA",
        "IIE SPA",
        "IIE ITA",
        "\x82\xA2\x82\xA2\x82\xA6",
    },
    /* 41 */
    {
        "Formatting of the Memory Card in SLOT\nhas been cancelled.",
        "FORMAT_CANCEL GER",
        "FORMAT_CANCEL FRA",
        "FORMAT_CANCEL SPA",
        "FORMAT_CANCEL ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\n\x83\x74\x83\x48\x81\x5B\x83\x7D"
        "\x83\x62\x83\x67\x82\xF0\x92\x86[\x82\xBF\x82\xE3]\x8E\x7E[\x82\xA4\x82\xB5]"
        "\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 42 */
    {
        "The Memory Card in SLOT does not have\nenough free space. F-ZERO GX requires the\nfollowing to save its "
        "different types of data:\n(To manage files on the Memory Card,\nplease go to the Nintendo GameCube\nMemory "
        "Card management screen.)\nGame Data: 1 File and 4 Blocks\nGarage Data: 1 File and 18 Blocks\nGhost Data: 1 "
        "File and 3 Blocks\nEmblem Data: 1 File and 3 Blocks\nReplay Data: 1 File and 3\x81\x60"
        "13 Blocks",
        "NOENT GER",
        "NOENT FRA",
        "NOENT SPA",
        "NOENT ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x8B\xF3[\x82\xA0]"
        "\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]"
        "\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81\x41\n\x83\x74\x83\x40\x83\x43\x83\x8B\x90\x94[\x82\xB7\x82\xA4]"
        "\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89\x7A[\x82\xB1]"
        "\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81\x42\nF-ZERO "
        "GX\x82\xCC\x8A\x65[\x82\xA9\x82\xAD]"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\xF0\x83\x5A\x81\x5B\x83\x75\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD["
        "\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x88\xC8[\x82\xA2]\x89\xBA[\x82\xA9]\x82\xCC\x8B\xF3["
        "\x82\xA0]\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x95\x4B[\x82\xD0\x82\xC2]\x97\x76[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n(\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x93\xE0["
        "\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]"
        "\x82\xC5\x8D\x73[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n  "
        "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x53\x83\x75\x83\x8D\x83\x62\x83\x4E\n "
        "\x83\x4B\x83\x8C\x81\x5B\x83\x57\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x50\x82\x57\x83\x75\x83\x8D\x83\x62\x83\x4E\n "
        "\x83\x53\x81\x5B\x83\x58\x83\x67\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x52\x83\x75\x83\x8D\x83\x62\x83\x4E\n\x83\x47\x83"
        "\x93\x83\x75\x83\x8C\x83\x80\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x52\x83\x75\x83\x8D\x83\x62\x83\x4E\n  "
        "\x83\x8A\x83\x76\x83\x8C\x83\x43\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x52\x81\x60\x82\x50\x82\x52\x83\x75\x83\x8D\x83"
        "\x62\x83\x4E\n",
    },
    /* 43 */
    {
        "There is not enough free space on the\nMemory Card in SLOT. To save FILE Data,\nyou need at least 1 file and "
        "REQUIRED blocks.\n(To manage files on the Memory Card,\nplease go to the Nintendo GameCube\nMemory Card "
        "management screen.)",
        "NOENT GER",
        "NOENT FRA",
        "NOENT SPA",
        "NOENT ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x8B\xF3[\x82\xA0]"
        "\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]"
        "\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81\x41\n\x83\x74\x83\x40\x83\x43\x83\x8B\x90\x94[\x82\xB7\x82\xA4]"
        "\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89\x7A[\x82\xB1]"
        "\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81\x42\nFILE\x83\x66\x81\x5B\x83\x5E\x82\xF0\x83\x5A"
        "\x81\x5B\x83\x75\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD[\x82\xB7\x82\xAD]"
        "\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x83\x74\x83\x40\x83\x43\x83\x8B"
        "1\x82\xC2\x82\xC6REQUIRED\x83\x75\x83\x8D\x83\x62\x83\x4E\x95\x4B[\x82\xD0\x82\xC2]\x97\x76[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n(\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x93\xE0["
        "\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]"
        "\x82\xC5\x8D\x73[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n",
    },
    /* 44 */
    {
        "The Memory Card in SLOT does not have\nenough free space. F-ZERO GX requires the\nfollowing to save its "
        "different types of data:\n(To manage files on the Memory Card,\nplease go to the Nintendo GameCube\nMemory "
        "Card management screen.)\nGame Data: 1 File and 4 Blocks\nGarage Data: 1 File and 18 Blocks\nGhost Data: 1 "
        "File and 3 Blocks\nEmblem Data: 1 File and 3 Blocks\nReplay Data: 1 File and 3\x81\x60"
        "13 Blocks",
        "INSSPACE GER",
        "INSSPACE FRA",
        "INSSPACE SPA",
        "INSSPACE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x8B\xF3[\x82\xA0]"
        "\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]"
        "\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81\x41\n\x83\x74\x83\x40\x83\x43\x83\x8B\x90\x94[\x82\xB7\x82\xA4]"
        "\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89\x7A[\x82\xB1]"
        "\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81\x42\nF-ZERO "
        "GX\x82\xCC\x8A\x65[\x82\xA9\x82\xAD]"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\xF0\x83\x5A\x81\x5B\x83\x75\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD["
        "\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x88\xC8[\x82\xA2]\x89\xBA[\x82\xA9]\x82\xCC\x8B\xF3["
        "\x82\xA0]\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x95\x4B[\x82\xD0\x82\xC2]\x97\x76[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n(\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x93\xE0["
        "\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]"
        "\x82\xC5\x8D\x73[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n  "
        "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x53\x83\x75\x83\x8D\x83\x62\x83\x4E\n "
        "\x83\x4B\x83\x8C\x81\x5B\x83\x57\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x50\x82\x57\x83\x75\x83\x8D\x83\x62\x83\x4E\n "
        "\x83\x53\x81\x5B\x83\x58\x83\x67\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x52\x83\x75\x83\x8D\x83\x62\x83\x4E\n\x83\x47\x83"
        "\x93\x83\x75\x83\x8C\x83\x80\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x52\x83\x75\x83\x8D\x83\x62\x83\x4E\n  "
        "\x83\x8A\x83\x76\x83\x8C\x83\x43\x83\x66\x81\x5B\x83\x5E:"
        "\x83\x74\x83\x40\x83\x43\x83\x8B\x82\x50\x82\xC2\x82\xC6\x82\x52\x81\x60\x82\x50\x82\x52\x83\x75\x83\x8D\x83"
        "\x62\x83\x4E\n",
    },
    /* 45 */
    {
        "The Memory Card in SLOT does not\nhave enough free space. At least 1 file\nand REQUIRED blocks are needed to "
        "save\nFILE Data. (To manage files on the Memory\nCard, please go to the Nintendo GameCube\nMemory Card "
        "management screen.)",
        "INSSPACE_REPLAY GER",
        "INSSPACE_REPLAY FRA",
        "INSSPACE_REPLAY SPA",
        "INSSPACE_REPLAY ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x8B\xF3[\x82\xA0]"
        "\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]"
        "\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81\x41\n\x83\x74\x83\x40\x83\x43\x83\x8B\x90\x94[\x82\xB7\x82\xA4]"
        "\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89\x7A[\x82\xB1]"
        "\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81\x42\nFILE\x83\x66\x81\x5B\x83\x5E\x82\xF0\x83\x5A"
        "\x81\x5B\x83\x75\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD[\x82\xB7\x82\xAD]"
        "\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x83\x74\x83\x40\x83\x43\x83\x8B"
        "1\x82\xC2\x82\xC6REQUIRED\x83\x75\x83\x8D\x83\x62\x83\x4E\x95\x4B[\x82\xD0\x82\xC2]\x97\x76[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n(\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x93\xE0["
        "\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]"
        "\x82\xC5\x8D\x73[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n",
    },
    /* 46 */
    {
        "There is already FILE Data\non the Memory Card in SLOT.\nOK to save over this data?",
        "OVERWRITE_QUERY GER",
        "OVERWRITE_QUERY FRA",
        "OVERWRITE_QUERY SPA",
        "OVERWRITE_QUERY ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\n\x82\xB7\x82\xC5\x82\xC9"
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB7\x81\x42\n\x8F\xE3[\x82\xA4\x82\xED]"
        "\x8F\x91[\x82\xAA]"
        "\x82\xAB\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81\x48",
    },
    /* 47 */
    {
        "The FILE Data overwrite\nwas canceled.",
        "OVERWRITE_CANCEL GER",
        "OVERWRITE_CANCEL FRA",
        "OVERWRITE_CANCEL SPA",
        "OVERWRITE_CANCEL ITA",
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xCC\n\x8F\xE3[\x82\xA4\x82\xED]\x8F\x91[\x82\xAA]\x82\xAB\x82\xF0\x92\x86["
        "\x82\xBF\x82\xE3]\x8E\x7E[\x82\xA4\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 48 */
    {
        "FILE Data was saved to\nthe Memory Card in SLOT. ",
        "SAVE_END GER",
        "SAVE_END FRA",
        "SAVE_END SPA",
        "SAVE_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xD6\nFILE\x83\x66\x81\x5B\x83\x5E\x82"
        "\xCC\x83\x5A\x81\x5B\x83\x75\x82\xAA\x8F\x49[\x82\xA8]\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 49 */
    {
        "Free blocks in SLOT:",
        "REMAIN_BLOCKS GER",
        "REMAIN_BLOCKS FRA",
        "REMAIN_BLOCKS SPA",
        "REMAIN_BLOCKS ITA",
        "SLOT\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x83\x75\x83\x8D\x83\x62\x83\x4E\x81\x46",
    },
    /* 50 */
    {
        "Blocks:",
        "BLOCKS GER",
        "BLOCKS FRA",
        "BLOCKS SPA",
        "BLOCKS ITA",
        "\x83\x75\x83\x8D\x83\x62\x83\x4E\x81\x46",
    },
    /* 51 */
    {
        "Loading FILE Data from\nthe Memory Card was cancelled. ",
        "NOLOAD_EXIT GER",
        "NOLOAD_EXIT FRA",
        "NOLOAD_EXIT SPA",
        "NOLOAD_EXIT ITA",
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xCC\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xA9\x82\xE7"
        "\x82\xCC\x83\x8D\x81\x5B\x83\x68\x82\xF0\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x8E\x7E[\x82\xB5]"
        "\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 52 */
    {
        "The Memory Card in SLOT has been formatted.",
        "FORMAT_END GER",
        "FORMAT_END FRA",
        "FORMAT_END SPA",
        "FORMAT_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\n\x83\x74\x83\x48\x81\x5B\x83\x7D"
        "\x83\x62\x83\x67\x82\xAA\x8F\x49[\x82\xA8]\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 53 */
    {
        "The FILE Data has been loaded\nfrom the Memory Card in SLOT. ",
        "LOAD_END GER",
        "LOAD_END FRA",
        "LOAD_END SPA",
        "LOAD_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xA9\x82\xE7\x82\xCC\nFILE\x83\x66\x81"
        "\x5B\x83\x5E\x82\xCC\x83\x8D\x81\x5B\x83\x68\x82\xAA\x8F\x49[\x82\xA8]"
        "\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 54 */
    {
        "The F-ZERO GX FILE Data on\nthe Memory Card in SLOT\nis corrupted and must be deleted.",
        "DATA_BROKEN GER",
        "DATA_BROKEN FRA",
        "DATA_BROKEN SPA",
        "DATA_BROKEN ITA",
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xAA\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x74"
        "\x83\x40\x83\x43\x83\x8B\x82\xF0\x8F\xC1[\x82\xB5\x82\xE5\x82\xA4]\x8B\x8E[ "
        "\x82\xAB\x82\xE5]\x82\xB5\x82\xDC\x82\xB7\x81\x42",
    },
    /* 55 */
    {
        "The Memory Card in SLOT was removed.\nMemory Card access was stopped. ",
        "DETACH GER",
        "DETACH FRA",
        "DETACH SPA",
        "DETACH ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xAA\x94\xB2[\x82\xCA]"
        "\x82\xA9\x82\xEA\x82\xDC\x82\xB5\x82\xBD\x81\x42\n\x8D\xEC[\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82\xA4]"
        "\x82\xF0\x92\x86[\x82\xBF\x82\xE3]\x8E\x7E[\x82\xA4\x82\xB5]\x82\xB5\x82\xDC\x82\xB7\x81\x42",
    },
    /* 56 */
    {
        "There is no FILE Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\nFILE\x83\x66\x81\x5B\x83"
        "\x5E\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 57 */
    {
        "There is no Replay Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\nFILE\x83\x66\x81\x5B\x83"
        "\x5E\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 58 */
    {
        "There is no Ghost Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\nFILE\x83\x66\x81\x5B\x83"
        "\x5E\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 59 */
    {
        "There is no Emblem Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\nFILE\x83\x66\x81\x5B\x83"
        "\x5E\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 60 */
    {
        "Unable to get the data list\non the Memory Card in SLOT. ",
        "NOLIST_EXIT GER",
        "NOLIST_EXIT FRA",
        "NOLIST_EXIT SPA",
        "NOLIST_EXIT ITA",
        "SLOT\x82\xCC\x83\x66\x81\x5B\x83\x5E\x83\x8A\x83\x58\x83\x67\x82\xAA\n\x82\xC6\x82\xEA\x82\xDC\x82\xB9\x82\xF1"
        "\x82\xC5\x82\xB5\x82\xBD\x81\x42",
    },
    /* 61 */
    {
        "There is no data on\nthe Memory Card in SLOT. ",
        "LIST_NO_EXIST GER",
        "LIST_NO_EXIST FRA",
        "LIST_NO_EXIST SPA",
        "LIST_NO_EXIST ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\n\x83\x66\x81\x5B\x83\x5E"
        "\x82\xAA"
        "1\x82\xC2\x82\xE0\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81\x42",
    },
    /* 62 */
    {
        "The data list on the Memory Card\nin SLOT has been loaded.",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\n\x83\x66\x81\x5B\x83\x5E\x83\x8A"
        "\x83\x58\x83\x67\x82\xF0\x93\xC7[\x82\xE6]\x82\xDD\x82\xB1\x82\xDD\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 63 */
    {
        "Done checking the Memory Card in SLOT.",
        "CHECK_END GER",
        "CHECK_END FRA",
        "CHECK_END SPA",
        "CHECK_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\n\x83\x60\x83\x46\x83\x62\x83\x4E"
        "\x82\xAA[\x82\xB5]\x8F\x49[\x82\xE3\x82\xA4]\x97\xB9[\x82\xE8\x82\xE5]\x82\xB5[\x82\xA4]"
        "\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 64 */
    {
        "FILE Data deletion on the Memory Card\nin SLOT was cancelled.",
        "NODEL_EXIT GER",
        "NODEL_EXIT FRA",
        "NODEL_EXIT SPA",
        "NODEL_EXIT ITA",
        "SLOT\x82\xCC"
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xCC\x8D\xED[\x82\xB3\x82\xAD]\x8F\x9C[\x82\xB6\x82\xE5]\x82\xF0\x92\x86["
        "\x82\xBF\x82\xE3\x82\xA4]\x8E\x7E[\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 65 */
    {
        "1 FILE Data was erased from the Memory Card in SLOT.",
        "DELETE_END GER",
        "DELETE_END FRA",
        "DELETE_END SPA",
        "DELETE_END ITA",
        "SLOT\x82\xCC"
        "FILE\x83\x66\x81\x5B\x83\x5E\x82\xF0\x82\x50\x82\xC2\x8F\xC1[\x82\xAF]"
        "\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
    },
    /* 66 */
    {
        "NOW FORMATTING",
        "FORMAT_NOW GER",
        "FORMAT_NOW FRA",
        "FORMAT_NOW SPA",
        "FORMAT_NOW ITA",
        "NOW FORMATTING",
    },
    /* 67 */
    {
        "NOW SAVING",
        "SAVE_NOW GER",
        "SAVE_NOW FRA",
        "SAVE_NOW SPA",
        "SAVE_NOW ITA",
        "NOW SAVING",
    },
    /* 68 */
    {
        "NOW MAKING LIST",
        "LIST_NOW GER",
        "LIST_NOW FRA",
        "LIST_NOW SPA",
        "LIST_NOW ITA",
        "NOW MAKING LIST",
    },
    /* 69 */
    {
        "NOW CHECKING",
        "LIST_NOW GER",
        "LIST_NOW FRA",
        "LIST_NOW SPA",
        "LIST_NOW ITA",
        "NOW CHECKING",
    },
    /* 70 */
    {
        "Accessing the Memory Card in SLOT.\nDo not touch the Memory Card or POWER Button.",
        "ACCESS GER",
        "ACCESS FRA",
        "ACCESS SPA",
        "ACCESS ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x83\x41\x83\x4E\x83\x5A\x83\x58\x92\x86["
        "\x82\xBF\x82\xE3\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xE2\x93\x64["
        "\x82\xC5\x82\xF1]\x8C\xB9[\x82\xB0\x82\xF1]\x82\xC9\x90\x47[\x82\xB3\x82\xED]"
        "\x82\xE7\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n",
    },
    /* 71 */
    {
        "Accessing the Memory Card in SLOT.\nDo not touch the Memory Card or POWER Button.",
        "ACCESS GER",
        "ACCESS FRA",
        "ACCESS SPA",
        "ACCESS ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x83\x41\x83\x4E\x83\x5A\x83\x58\x92\x86["
        "\x82\xBF\x82\xE3\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xE2\x93\x64["
        "\x82\xC5\x82\xF1]\x8C\xB9[\x82\xB0\x82\xF1]\x82\xC9\x90\x47[\x82\xB3\x82\xED]"
        "\x82\xE7\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n",
    },
    /* 72 */
    {
        "OK to save FILE to the Memory Card in SLOT?",
        "SAVE_QUERY GER",
        "SAVE_QUERY FRA",
        "SAVE_QUERY SPA",
        "SAVE_QUERY ITA",
        "SLOT\x82\xC9"
        "FILE\x82\xF0\x83\x5A\x81\x5B\x83\x75\x82\xB5\x82\xC4\x82\xE0\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7"
        "\x82\xA9\x81\x48",
    },
    /* 73 */
    {
        "If you start now,\nyou will not be able to save.",
        "CANNOT_SAVE GER",
        "CANNOT_SAVE FRA",
        "CANNOT_SAVE SPA",
        "CANNOT_SAVE ITA",
        "\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x8E\x6E[\x82\xCD\x82\xB6]\x82\xDF\x82\xBD\x8F\xEA[\x82\xCE]\x8D\x87["
        "\x82\xA0\x82\xA2]\n\x83\x5A\x81\x5B\x83\x75\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1",
    },
    /* 74 */
    {
        "There are no Memory Cards inserted properly.\nPlease check connections or insert a Memory Card.\nIf you start "
        "now, you will not be able to save the game.",
        "CANNOT_SAVE_NOCARD GER",
        "CANNOT_SAVE_NOCARD FRA",
        "CANNOT_SAVE_NOCARD SPA",
        "CANNOT_SAVE_NOCARD ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xAA\x8C\xA9[\x82\xDD]"
        "\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]"
        "\x82\xF0\x8A\x6D[\x82\xA9\x82\xAD]\x94\x46[\x82\xC9\x82\xF1]"
        "\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x8E\x6E["
        "\x82\xCD\x82\xB6]\x82\xDF\x82\xBD\x8F\xEA[\x82\xCE]\x8D\x87[\x82\xA0\x82\xA2]"
        "\n\x83\x5A\x81\x5B\x83\x75\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1",
    },
    /* 75 */
    {
        "The device in SLOT is not supported.\nPlease insert a Memory Card.",
        "CANNOT_SAVE_NOCARD GER",
        "CANNOT_SAVE_NOCARD FRA",
        "CANNOT_SAVE_NOCARD SPA",
        "CANNOT_SAVE_NOCARD ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x88\xC8\x8A\x4F\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x8C"
        "\xA9[\x82\xDD]"
        "\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83"
        "\x68\x82\xF0\x82\xB3\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 76 */
    {
        "Either Game Data was not loaded\nor the original Memory Card,\nfrom which the Game data was loaded,\nhas been "
        "removed.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xAA\x83\x8D\x81\x5B\x83\x68\x82\xB3\x82\xEA\x82\xC4\x82"
        "\xA2\x82\xC8\x82\xA2\x82\xA9\n\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xF0\x83\x8D\x81\x5B\x83\x68"
        "\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\n\x82\xC5\x82\xCD\x82\xA0\x82\xE8\x82"
        "\xDC\x82\xB9\x82\xF1\x81\x42("
        "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xCC\x83\x5A\x81\x5B\x83\x75\x81\x41\n\x83\x8D\x81\x5B\x83"
        "\x68\x82\xCD\x81\x41\x83\x49\x83\x76\x83\x56\x83\x87\x83\x93\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A"
        "\x81\x5B\x83\x68\n\x83\x81\x83\x6A\x83\x85\x81\x5B\x82\xA9\x82\xE7\x89\xC2[\x82\xA9]\x94\x5C[\x82\xCC\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42)",
    },
    /* 77 */
    {
        "Either Game Data was not loaded\nor the original Memory Card,\nfrom which the Game data was loaded,\n has "
        "been removed.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xAA\x83\x8D\x81\x5B\x83\x68\x82\xB3\x82\xEA\x82\xC4\x82"
        "\xA2\x82\xC8\x82\xA2\x82\xA9\n\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xF0\x83\x8D\x81\x5B\x83\x68"
        "\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\n\x82\xC5\x82\xCD\x82\xA0\x82\xE8\x82"
        "\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 78 */
    {
        "Data",
        "File GER",
        "File FRA",
        "File SPA",
        "File ITA",
        "\x83\x66\x81\x5B\x83\x5E",
    },
    /* 79 */
    {
        "Game",
        "System GER",
        "System FRA",
        "System SPA",
        "System ITA",
        "\x83\x51\x81\x5B\x83\x80",
    },
    /* 80 */
    {
        "Debug",
        "Debug GER",
        "Debug FRA",
        "Debug SPA",
        "Debug ITA",
        "\x83\x66\x83\x6F\x83\x62\x83\x4F",
    },
    /* 81 */
    {
        "Replay",
        "Replay GER",
        "Replay FRA",
        "Replay SPA",
        "Replay ITA",
        "\x83\x8A\x83\x76\x83\x8C\x83\x43",
    },
    /* 82 */
    {
        "Emblem",
        "Emblem GER",
        "Emblem FRA",
        "Emblem SPA",
        "Emblem ITA",
        "\x83\x47\x83\x93\x83\x75\x83\x8C\x83\x80",
    },
    /* 83 */
    {
        "Ghost",
        "Ghost GER",
        "Ghost FRA",
        "Ghost SPA",
        "Ghost ITA",
        "\x83\x53\x81\x5B\x83\x58\x83\x67",
    },
    /* 84 */
    {
        "Garage",
        "Custom GER",
        "Custom FRA",
        "Custom SPA",
        "Custom ITA",
        "\x83\x4B\x83\x8C\x81\x5B\x83\x57",
    },
    /* 85 */
    {
        "Game",
        "Game GER",
        "Game FRA",
        "Game SPA",
        "Game ITA",
        "\x83\x51\x81\x5B\x83\x80",
    },
    /* 86 */
    {
        "There is not enough free space on the Memory Card\nin %s to save all types of new files.\nExisting F-ZERO GX "
        "files may be erased or overwritten.\n(To manage files on the Memory Card, please go to\nthe Memory Card "
        "management screen.) In order to save\na new file, the following number of free files\nand blocks must be "
        "available:",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x82\xA2\x82\xAD\x82\xC2\x82\xA9\x82\xCC\x83\x66\x81\x5B\x83\x5E\x82\xCD\x83\x5A\x81\x5B\x83\x75\x82\xC5\x82"
        "\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42\n%"
        "s\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x8B\xF3[\x82\xA0]"
        "\x82\xAB\x97\x65\x97\xCA\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81\x41\n\x83\x74\x83\x40\x83\x43\x83\x8B\x90\x94["
        "\x82\xB7\x82\xA4]\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89\x7A[\x82\xB1]"
        "\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x5A\x81\x5B\x83\x75\x82\xB7\x82\xE9\x82"
        "\xC9\x82\xCD\x8F\xAD[\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x88\xC8[\x82\xA2]\x89\xBA[\x82\xA9]"
        "\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x97\x65[\x82\xE6\x82\xA4 "
        "]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x95\x4B[\x82\xD0\x82\xC2]\x97\x76[\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xB7\x81\x42\n(\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x93\xE0["
        "\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]"
        "\x82\xC5\x8D\x73[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n",
    },
    /* 87 */
    {
        "/bcffa0a0/1/bcffffff/ File and /bcffa0a0/        /bcffffff/ Blocks",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x74\x83\x40\x83\x43\x83\x8B/bcffa0a0/1/bcffffff/\x82\xC2 "
        "\x82\xC6/bcffa0a0/%4d/bcffffff/\x83\x75\x83\x8D\x83\x62\x83\x4E",
    },
    /* 88 */
    {
        "/bcffa0a0/1/bcffffff/ File and /bcffa0a0/\x82\x52\x81\x60%2d/bcffffff/ Blocks",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x74\x83\x40\x83\x43\x83\x8B/bcffa0a0/1/bcffffff/\x82\xC2 "
        "\x82\xC6/bcffa0a0/\x82\x52\x81\x60%2d/bcffffff/\x83\x75\x83\x8D\x83\x62\x83\x4E",
    },
    /* 89 */
    {
        "No Memory Card in SLOT.\nPlease insert a Memory Card.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xAA\x8C\xA9[\x82\xDD]"
        "\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]"
        "\x82\xF0\x8A\x6D[\x82\xA9\x82\xAD]\x94\x46[\x82\xC9\x82\xF1]"
        "\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 90 */
    {
        "SAVE",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x5A\x81\x5B\x83\x75",
    },
    /* 91 */
    {
        "LOAD",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x8D\x81\x5B\x83\x68",
    },
    /* 92 */
    {
        "COPY",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x52\x83\x73\x81\x5B",
    },
    /* 93 */
    {
        "ERASE",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x82\xAF \x82\xB7",
    },
    /* 94 */
    {
        "This Memory Card cannot be used.\nPlease remove it. ",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\x8E\x67[\x82\xB5]\x97\x70["
        "\x82\xE6\x82\xA4]"
        "\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82"
        "\xF0\x94\xB2[\x82\xCA]\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 95 */
    {
        "Accessing the Memory Card in Slot A. Do not touch the Memory Card or POWER Button.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x83\x41\x83\x4E\x83\x5A\x83\x58\x92\x86\x82"
        "\xC5\x82\xB7\x81\x42\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xE2\x93\x64\x8C\xB9\x82\xC9"
        "\x90\x47\x82\xE7\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 96 */
    {
        "Saving",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x5A\x81\x5B\x83\x75\x92\x86",
    },
    /* 97 */
    {
        "Some F-ZERO GX files on\nthe Memory Card in SLOT are corrupted.\n",
        "LIST_NO_EXIST GER",
        "LIST_NO_EXIST FRA",
        "LIST_NO_EXIST SPA",
        "LIST_NO_EXIST ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD\n\x83\x66\x81\x5B\x83\x5E"
        "\x82\xAA"
        "1\x82\xC2\x82\xE0\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81\x42\n("
        "\x82\xB1\x82\xED\x82\xEA\x82\xBD\x83\x66\x81\x5B\x83\x5E\x82\xAA\x91\xB6[\x82\xBB\x82\xF1]\x8D\xDD["
        "\x82\xB4\x82\xA2]"
        "\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82"
        "\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6\x96\xCA\x82\xC5\x82\xA8\x82\xB1\x82"
        "\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)",
    },
    /* 98 */
    {
        "The data list on the Memory Card in SLOT\nhas been read. (Some F-ZERO GX files on\nthe Memory Card in SLOT "
        "are corrupted.)",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\n\x83\x66\x81\x5B\x83\x5E\x83\x8A"
        "\x83\x58\x83\x67\x82\xF0\x93\xC7[\x82\xE6]\x82\xDD\x82\xB1\x82\xDD\x82\xDC\x82\xB5\x82\xBD\x81\x42\n("
        "\x82\xB1\x82\xED\x82\xEA\x82\xBD\x83\x66\x81\x5B\x83\x5E\x82\xAA\x91\xB6[\x82\xBB\x82\xF1]\x8D\xDD["
        "\x82\xB4\x82\xA2]"
        "\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82"
        "\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97\x65[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]"
        "\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]"
        "\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x89\xE6\x96\xCA\x82\xC5\x82\xA8\x82\xB1\x82"
        "\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)",
    },
    /* 99 */
    {
        "Some F-ZERO GX files on\nthe Memory Card in SLOT are corrupted.\nPlease go to Options to manage the Memory "
        "Card.",
        "LIST_NO_EXIST GER",
        "LIST_NO_EXIST FRA",
        "LIST_NO_EXIST SPA",
        "LIST_NO_EXIST ITA",
        "",
    },
    /* 100 */
    {
        "The data list on the Memory Card in SLOT\nhas been read. (Some F-ZERO GX files on\nthe Memory Card in SLOT "
        "are corrupted.\nPlease go to Options manage the Memory Card.)",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "",
    },
    /* 101 */
    {
        "No Memory Card found in Slot A. Please re-insert the\noriginal Memory Card from which the Game data was "
        "loaded.\n\x83\x9F Button \x81\x63 Retry\n\x83\xA0 Button \x81\x63 Continue without saving",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x83\x58\x83\x8D\x83\x62\x83\x67\x82\x60\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82"
        "\xAA\x94\xB2[\x82\xCA]"
        "\x82\xA9\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42\n\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82"
        "\xF0\x83\x8D\x81\x5B\x83\x68\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\n"
        "\x83\x58\x83\x8D\x83\x62\x83\x67\x82\x60\x82\xC9\x82\xB3\x82\xB5\x82\xC4\x83\x9F\x83\x7B\x83\x5E\x83\x93\x82"
        "\xF0\x89\x9F[\x82\xA8]"
        "\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42\n\x83\x4C\x83\x83\x83\x93\x83\x5A\x83\x8B\x82\xB7\x82"
        "\xE9\x82\xC9\x82\xCD\x83\xA0\x82\xF0\x89\x9F[\x82\xA8]"
        "\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
    },
    /* 102 */
    {
        "Are you sure you\nwant to delete this?",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x96\x7B[\x82\xD9\x82\xF1]\x93\x96[\x82\xC6\x82\xA4]\x82\xC9\x8F\xC1[\x82\xAF]"
        "\x82\xB5\x82\xC4\x82\xE0\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?",
    },
    /* 103 */
    {
        "The device in SLOT is not a Memory Card.\nPlease insert a Memory Card.",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x88\xC8\x8A\x4F\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x8C"
        "\xA9[\x82\xDD]"
        "\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81\x42\n\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x8D"
        "\xEC[\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82\xA4]\x82\xAA\x95\xDB[\x82\xD9]\x91\xB6[\x82\xBC\x82\xF1]"
        "\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 104 */
    {
        "Created Emblems cannot be\nsaved to this Memory Card.",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x83\x47\x83\x93\x83\x75\x83\x8C\x83\x80\x82\xCC\x8D\xEC["
        "\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82\xA4]\x82\xAA\x95\xDB[\x82\xD9]\x91\xB6[\x82\xBC\x82\xF1]"
        "\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42",
    },
    /* 105 */
    {
        "The FILE Data exists in SLOT. \nOverwrite?",
        "OVERWRITE_QUERY GER",
        "OVERWRITE_QUERY FRA",
        "OVERWRITE_QUERY SPA",
        "OVERWRITE_QUERY ITA",
        "    "
        "\x8F\xE3[\x82\xA4\x82\xED]\x8F\x91[\x82\xAA]"
        "\x82\xAB\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81\x48    ",
    },
    /* 106 */
    {
        "Create a New File",
        "NEW_CREATE GER",
        "NEW_CREATE FRA",
        "NEW_CREATE SPA",
        "NEW_CREATE ITA",
        "\x90\x56\x8B\x4B\x8D\xEC\x90\xAC",
    },
    /* 107 */
    {
        "Create a new file.",
        "NEW_CREATE_DO GER",
        "NEW_CREATE_DO FRA",
        "NEW_CREATE_DO SPA",
        "NEW_CREATE_DO ITA",
        "\x90\x56\x8B\x4B\x82\xC9\x83\x74\x83\x40\x83\x43\x83\x8B\x82\xF0\x8D\xEC\x90\xAC\x82\xB5\x82\xDC\x82\xB7\x81"
        "\x42",
    },
    /* 108 */
    {
        "Cannot create a new file.",
        "NEW_CREATE_DONT GER",
        "NEW_CREATE_DONT FRA",
        "NEW_CREATE_DONT SPA",
        "NEW_CREATE_DONT ITA",
        "\x90\x56\x8B\x4B\x82\xC9\x83\x74\x83\x40\x83\x43\x83\x8B\x82\xF0\x8D\xEC\x90\xAC\x82\xC5\x82\xAB\x82\xDC\x82"
        "\xB9\x82\xF1\x81\x42",
    },
    /* 109 */
    {
        "%d block(s) of space available.",
        "FREE_SPACE GER",
        "FREE_SPACE FRA",
        "FREE_SPACE SPA",
        "FREE_SPACE ITA",
        "\x8B\xF3\x82\xAB\x97\x65\x97\xCA %d\x83\x75\x83\x8D\x83\x62\x83\x4E",
    },
    /* 110 */
    {
        "%d block(s) needed. (%d free block(s) available)",
        "FREE_NEED_SPACE GER",
        "FREE_NEED_SPACE FRA",
        "FREE_NEED_SPACE SPA",
        "FREE_NEED_SPACE ITA",
        "%d\x83\x75\x83\x8D\x83\x62\x83\x4E\x95\x4B\x97\x76(\x8B\xF3\x82\xAB\x97\x65\x97\xCA "
        "%d\x83\x75\x83\x8D\x83\x62\x83\x4E)",
    },
    /* 111 */
    {
        "Corrupt File",
        "BROKEN_FILE GER",
        "BROKEN_FILE FRA",
        "BROKEN_FILE SPA",
        "BROKEN_FILE ITA",
        "\x89\xF3\x82\xEA\x82\xBD\x83\x74\x83\x40\x83\x43\x83\x8B",
    },
    /* 112 */
    {
        "This file is corrupted and must be deleted.",
        "BROKEN_FILE_DEL GER",
        "BROKEN_FILE_DEL FRA",
        "BROKEN_FILE_DEL SPA",
        "BROKEN_FILE_DEL ITA",
        "\x82\xB1\x82\xCC\x83\x74\x83\x40\x83\x43\x83\x8B\x82\xCD\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82"
        "\xC5\x8F\xC1\x82\xB7\x95\x4B\x97\x76\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB7\x81\x42",
    },
};

/* lbl_8_data_0 + 0x6E30 */
static const char* const s_msg_no_card[TITLE_LANG_NUM] = {
    "A Memory Card is not inserted in Slot A.\nPlease properly insert a Memory Card.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xC9\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xAA\x8C\xA9[\x82\xDD]"
    "\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81\x42\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68"
    "\x82\xCC\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]\x82\xF0\x8A\x6D[\x82\xA9\x82\xAD]\x94\x46["
    "\x82\xC9\x82\xF1]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
};

/* lbl_8_data_0 + 0x6EC4 */
static const char* const s_msg_free_blocks[TITLE_LANG_NUM] = {
    "There are %d blocks of free space\non the Memory Card in Slot A.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\n%"
    "d\x83\x75\x83\x8D\x83\x62\x83\x4E\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB7",
};

/* lbl_8_data_0 + 0x6F24 */
static const char* const s_msg_not_saved[TITLE_LANG_NUM] = {
    "The game could not be saved.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xCD\x83\x5A\x81\x5B\x83\x75\x82\xB3\x82\xEA\x82\xDC\x82\xB9"
    "\x82\xF1\x82\xC5\x82\xB5\x82\xBD",
};

/* lbl_8_data_0 + 0x7200 */
static const char* const s_msg_no_space[TITLE_LANG_NUM] = {
    "There is not enough free space on the Memory Card\nin Slot A to save all types of new files .\nExisting F-ZERO GX "
    "files may be erased or overwritten.\n(To manage files on the Memory Card, please go to the\nNintendo GameCube "
    "Memory Card management screen.)\nIn order to save a new file, the following number of\nfree files and blocks must "
    "be available:\nGame 1 file and 4 blocks\nGarage 1 file and 18 blocks\nGhost 1 file and 3 blocks\nEmblem 1 file "
    "and 3 blocks\nReplay 1 file and 3\x81\x60"
    "13 blocks\n",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x8B\xF3\x82\xAB\x97\x65\x97\xCA\x82\xAA"
    "\x82\xC8\x82\xA2\x82\xA9\x81\x41\x83\x74\x83\x40\x83\x43\x83\x8B\x90\x94\x82\xCC\x90\xA7\x8C\xC0\x82\xF0\n\x89\x7A"
    "\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81\x42\x83\x5A\x81\x5B\x83\x75\x82\xB7\x82\xE9\x82\xC9"
    "\x82\xCD\x8F\xAD\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x83\x74\x83\x40\x83\x43\x83\x8B"
    "1\x82\xC2\x82\xC6\n4\x83\x75\x83\x8D\x83\x62\x83\x4E\x95\x4B\x97\x76\x82\xC5\x82\xB7\x81\x42("
    "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x93\xE0\x97\x65\x82\xF0\x90\xAE\x97\x9D\x82\xB7"
    "\x82\xE9\x82\xC9\x82\xCD\x81\x41\n\x96\x7B\x91\xCC\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68"
    "\x89\xE6\x96\xCA\x82\xC5\x8D\x73\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)",
};

/* lbl_8_data_0 + 0x7270 */
static const char* const s_msg_corrupted[TITLE_LANG_NUM] = {
    "The Memory Card in Slot A\nis corrupted and cannot be used.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x47\x83\x93\x83\x52\x81\x5B\x83\x68\x82\xAA\x82\xA8\x82\xA9\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xE6",
};

/* lbl_8_data_0 + 0x7318 */
static const char* const s_msg_damaged[TITLE_LANG_NUM] = {
    "The Memory Card in Slot A is damaged\nand cannot be used. ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCD\x81\x41\x83\x66\x81\x5B\x83\x5E\x82\xAA"
    "\n\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8E\x67[\x82\xB5]\x97\x70[\x82\xE6\x82\xA4]"
    "\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81\x42",
};

/* lbl_8_data_0 + 0x7398 */
static const char* const s_msg_insert_card[TITLE_LANG_NUM] = {
    "Please insert a Memory Card into Slot A. ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xC9\x8E\x67[\x82\xB5]\x97\x70[\x82\xE6\x82\xA4]"
    "\x82\xB7\x82\xE9\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xF0\x82\xB3\x82\xB5\x82\xC4\x82\xAD"
    "\x82\xBE\x82\xB3\x82\xA2",
};

/* lbl_8_data_0 + 0x7438 */
static const char* const s_msg_wrong_device[TITLE_LANG_NUM] = {
    "The device in Slot A is not supported.\nPlease insert a Memory Card.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xC9\x82\xCD\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x88\xC8[\x82\xA2]\x8A\x4F["
    "\x82\xAA\x82\xA2]\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x82\xB3\x82\xB3\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81\x42",
};

/* lbl_8_data_0 + 0x747C */
static const char* const s_msg_continue_or_retry[TITLE_LANG_NUM] = {
    "\x83\x9F\x81\x63"
    "Continue without saving\n\x83\xB2\x81\x63Try again",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
};

/* lbl_8_data_0 + 0x750C */
static const char* const s_msg_ask_continue_load[TITLE_LANG_NUM] = {
    "Game Data cannot be loaded.\nContinue without saving? ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x81\x41\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xF0\n"
    "\x83\x8D\x81\x5B\x83\x68\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x82\xAA\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5"
    "\x82\xB7\x82\xA9?",
};

/* lbl_8_data_0 + 0x759C */
static const char* const s_msg_ask_continue_save[TITLE_LANG_NUM] = {
    "Game Data cannot be saved.\n Continue without saving? ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x81\x41\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xF0\n"
    "\x83\x5A\x81\x5B\x83\x75\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x82\xAA\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5"
    "\x82\xB7\x82\xA9?",
};

/* lbl_8_data_0 + 0x76A0 */
static const char* const s_msg_save_from_options[TITLE_LANG_NUM] = {
    "Game Data could not be saved.\n You can save and load data from\n the Memory Card menu under Options. ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xCD\x83\x8D\x81\x5B\x83\x68\x82\xB3\x82\xEA\x82\xDC\x82\xB9"
    "\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81\x42\n\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xCC\x83\x5A\x81\x5B"
    "\x83\x75\x81\x41\x83\x8D\x81\x5B\x83\x68\x82\xCD\x81\x41\n\x83\x49\x83\x76\x83\x56\x83\x87\x83\x93\x82\xCC\x83\x81"
    "\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x83\x81\x83\x6A\x83\x85\x81\x5B\x82\xA9\x82\xE7\x89\xC2[\x82\xA9]"
    "\x94\x5C[\x82\xCC\x82\xA4]\x82\xC5\x82\xB7\x81\x42",
};

/* lbl_8_data_0 + 0x77A0 */
static const char* const s_msg_save_from_options_2[TITLE_LANG_NUM] = {
    "Game Data could not be saved.\nYou can save and load data from\nthe Memory Card menu under Options.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xCD\x83\x5A\x81\x5B\x83\x75\x82\xB3\x82\xEA\x82\xDC\x82\xB9"
    "\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81\x42\n\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xCC\x83\x5A\x81\x5B"
    "\x83\x75\x81\x41\x83\x8D\x81\x5B\x83\x68\x82\xCD\x81\x41\n\x83\x49\x83\x76\x83\x56\x83\x87\x83\x93\x82\xCC\x83\x81"
    "\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x83\x81\x83\x6A\x83\x85\x81\x5B\x82\xA9\x82\xE7\x89\xC2[\x82\xA9]"
    "\x94\x5C[\x82\xCC\x82\xA4]\x82\xC5\x82\xB7\x81\x42",
};

/* lbl_8_data_0 + 0x7900 */
static const char* const s_msg_ask_create[TITLE_LANG_NUM] = {
    "There is no F-ZERO GX save file\non the Memory Card in Slot A.\nWould you like to create a save file now? \n(1 "
    "save file uses 4 blocks of memory.)\n",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xCC\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x82\xCD"
    "F-ZERO "
    "GX\x82\xCC\n\x83\x51\x81\x5B\x83\x80\x83\x66\x81\x5B\x83\x5E\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81"
    "\x42\x83\x58\x83\x8D\x83\x62\x83\x67"
    "A\x82\xCC\n\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x83\x51\x81\x5B\x83\x80\x83\x66\x81"
    "\x5B\x83\x5E\x82\xF0\x8D\xEC[\x82\xB3\x82\xAD]\x90\xAC[\x82\xB9\x82\xA2]"
    "\x82\xB5\x82\xC4\x82\xE0\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?("
    "4\x83\x75\x83\x8D\x83\x62\x83\x4E\x8E\x67[\x82\xB5]\x97\x70[\x82\xE6\x82\xA4]\x82\xB5\x82\xDC\x82\xB7)",
};

/* lbl_8_data_0 + 0x7980 */
static const char* const s_msg_to_name_entry[TITLE_LANG_NUM] = {
    "Advancing to user name\nregistration screen.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\x83\x86\x81\x5B\x83\x55\x81\x5B\x96\xBC["
    "\x82\xDF\x82\xA2]\x82\xF0\x93\x6F[\x82\xC6\x82\xA4]\x98\x5E[\x82\xEB\x82\xAD]\x82\xB5\x82\xDC\x82\xB7\x81\x42",
};

/* lbl_8_data_0 + 0x7A18 */
static const char* const s_msg_card_removed[TITLE_LANG_NUM] = {
    "The Memory Card in Slot A was removed.\n The process has been cancelled.",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xAA\x94\xB2\x82\xA9\x82\xEA\x82\xDC\x82\xB5\x82\xBD"
    "\x81\x42\n\x8D\xEC\x8B\xC6\x82\xF0\x83\x4C\x83\x83\x83\x93\x83\x5A\x83\x8B\x82\xB5\x82\xDC\x82\xB7\x81\x42",
};

/* lbl_8_data_0 + 0x7AB0 */
static const char* const s_msg_ready_or_cancel[TITLE_LANG_NUM] = {
    "Press the \x83\x9F Button when ready.\n Press the \x83\xA0 Button to cancel. ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x8F\x80\x94\xF5\x82\xAA\x82\xC5\x82\xAB\x82\xBD\x82\xE7\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE"
    "\x82\xB3\x82\xA2\x81\x42\n\x83\xA0\x82\xC5\x83\x4C\x83\x83\x83\x93\x83\x5A\x83\x8B\x82\xB5\x82\xDC\x82\xB7\x81"
    "\x42",
};

/* lbl_8_data_0 + 0x7B28 */
static const char* const s_msg_cancelled[TITLE_LANG_NUM] = {
    "The Memory Card process was cancelled. ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xCC\x8D\xEC[\x82\xB3\x82\xAC]\x8B\xC6["
    "\x82\xE5\x82\xA4]\x82\xF0\x83\x4C\x83\x83\x83\x93\x83\x5A\x83\x8B\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81\x42",
};

/* lbl_8_data_0 + 0x7B78 */
static const char* const s_msg_press_a[TITLE_LANG_NUM] = {
    "Please press the \x83\x9F Button. ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x83\x9F\x82\xF0\x89\x9F\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42",
};

/* lbl_8_data_0 + 0x7BFC */
static const char* const s_msg_register_name[TITLE_LANG_NUM] = {
    "Register this name on the\nMemory Card in Slot A? ",
    s_text_empty,
    s_text_empty,
    s_text_empty,
    s_text_empty,
    "\x82\xB1\x82\xCC\x96\xBC\x91\x4F\x82\xC5\x83\x81\x83\x82\x83\x8A\x81\x5B\x83\x4A\x81\x5B\x83\x68\x82\xC9\n\x93\x6F"
    "\x98\x5E\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?",
};

/* lbl_8_data_7CDC + 0x20 .. + 0x150: the full-width (Shift-JIS) characters of the name entry and
 * their half-width ASCII counterparts (title_sjis_to_ascii), in four groups. title_sjis_to_ascii steps
 * two bytes at a time up to the size of the string literal, so its last step compares the terminating
 * NUL and the padding byte that follows it (and then answers the ASCII string's last character): the
 * sizes below include that padding byte (the original's sizes are 53, 53, 63 and 21). */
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

/* ---------------------------------------------------------------------------------------------- */
/* Variables (title.c's .bss is addressed from s_demo_skipped; the offsets are given)                 */
/* ---------------------------------------------------------------------------------------------- */

/* 0x000 s_demo_skipped: the attract demo race was left with START (title_demo_on_pause). */
static u8 s_demo_skipped;
/* 0x001: go to the main menu (START was pressed during the demo). */
static u8 s_goto_menu;
/* 0x002 s_start_enabled: START is accepted and "PRESS START" is shown. */
static u8 s_start_enabled;
/* 0x004 s_demo_preloaded: 0.0 until the demo scene queued the loads of the menu files (used as a flag). */
static f32 s_demo_preloaded;
/* 0x008 (in the dtk object s_demo_preloaded): work buffer of the light registry of the info scenes. */
static void* s_light_buf;
/* 0x00C s_flame_index: which of the two flame images is the current one. */
static u8 s_flame_index;
/* 0x020 s_flame_tex: the two 16x16 GX_TF_I8 flame images of the title logo (title_logo_vertices). */
static _Alignas(32) u8 s_flame_tex[2 * 0x100];
/* 0x220 (in the dtk object s_flame_tex): opacity of what is behind the title logo; written only. */
f32 g_title_logo_back_alpha;
/* 0x224 s_demo_course: course of the attract demo race. */
static s16 s_demo_course;
/* 0x228 s_demo_timer: frames left of the current step of the demo race (s_demo_steps). */
static s32 s_demo_timer;
/* 0x22C s_demo_step: current step of the demo race (s_demo_steps). */
static s32 s_demo_step;
/* 0x230 g_title_unk_230: cleared by title_demo_on_start; not read by the module. */
u8 g_title_unk_230;
/* 0x234 s_tasks, 0x238 s_tasks2: the module's two task lists. */
static EventList* s_tasks;
static EventList* s_tasks2;
/* 0x23C (in the dtk object s_tasks2): cleared at start, not read by the module. */
u8 g_title_unk_23C;
/* 0x23D s_leaving: START was pressed, the module fades out to the menu. */
static u8 s_leaving;
/* 0x23E: frames left of the current start-up logo screen. */
static u16 s_logo_timer;
/* 0x240: current start-up logo screen. */
static u8 s_logo_index;
/* 0x241 s_logo_done: the last logo screen is over, fading out. */
static u8 s_logo_done;
/* 0x242 s_scene_ending: the scene is about to end (the demo race nears its end). */
static u8 s_scene_ending;
/* 0x244 .. 0x287: the memory card check. */
static TitleCardCheck s_card;
/* 0x288: task of the light registry, 0x28C: task of the operation card display. */
static s32 s_light_task;
static s32 s_card_task;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers (inlined in the original)                                                              */
/* ---------------------------------------------------------------------------------------------- */

/* The game's random number generator (the seed is main.dol's g_rand_seed). */
static inline s32 title_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* START pressed on controller 1: player 1 then plays with that controller. */
static inline BOOL title_start_pressed(void) {
    if (g_pad_status_raw[0].err == PAD_ERR_NONE && (g_pad_buttons[0].pressed & PAD_BUTTON_START)) {
        g_race_setup.main_port = 0;
        return TRUE;
    }
    return FALSE;
}

/* The next attract-mode scene: the demo race and the story movie alternate. */
static inline void title_next_attract_scene(void) {
    s8 cycle = g_main_state.attract_cycle;

    switch (cycle) {
        case 1:
        case 3:
            g_game_next_submode = SMD_TITLE_MOVIE;
            break;
        case 0:
        case 2:
        default:
            g_game_next_submode = SMD_TITLE_DEMO;
            break;
    }
    g_main_state.attract_cycle = (cycle + 1) & 3;
    if (g_game_next_submode == SMD_TITLE_DEMO) {
        game_set_race_kind(GAME_RACE_KIND_PLAIN);
        game_setup_race(NULL, 3, 1, (u8)s_demo_course, 10, 30, 0);
        game_set_players(0, NULL, NULL, NULL);
        game_sub_start((void*)title_demo_setup, 1);
        screen2d_set_fade_alpha(1.0f);
        game_set_demo_player_models(1);
    }
}

/* The footer of the title screen: the copyright line, and "PRESS START" blinking while START is
 * accepted. */
static inline void title_draw_footer(void) {
    FontSprite copyright;
    FontSprite press_start;
    s16 height;
    s16 width;
    s16 v;

    sprite_set_wide_center(TITLE_LAYER_FOOTER);
    copyright = g_font_sprite_default;
    copyright.id = TITLE_SPRITE_COPYRIGHT;
    copyright.x = 16.0f;
    copyright.y = 464.0f;
    copyright.z = 0.01f;
    copyright.flags = TITLE_SPRITE_BOTTOM_LEFT;
    sprite_set_sub_image(&copyright, TITLE_SPRITE_COPYRIGHT, 0, 0, 250, 34);
    sprite_put(&copyright);
    sprite_clear_wide();

    sprite_set_wide_center(TITLE_LAYER_BACK);
    g_title_logo_back_alpha = 1.0f;
    sprite_clear_wide();

    sprite_set_wide_center(TITLE_LAYER_LOGO);
    if (s_start_enabled && (g_frame_counter & 0x18)) {
        /* the image holds four rows; the fourth is "PRESS START" */
        press_start = g_font_sprite_default;
        press_start.id = TITLE_SPRITE_PRESS_START;
        height = (s16)(bitmap_get_height(press_start.id) / 4);
        width = (s16)bitmap_get_width(press_start.id);
        v = (s16)(bitmap_get_height(press_start.id) / 4 * 3);
        sprite_set_sub_image(&press_start, press_start.id, 0, v, width, height);
        press_start.x = 320.0f;
        press_start.y = 362.0f;
        press_start.z = 1.0f;
        press_start.flags = TITLE_SPRITE_TOP_CENTER;
        sprite_put(&press_start);
    }
    sprite_clear_wide();
}

/* The title logo (with its flame effect, title_logo_vertices) and its glow, at opacity `alpha`. */
static inline void title_draw_logo(f32 alpha) {
    FontSprite logo;

    sprite_set_wide_center(TITLE_LAYER_LOGO);
    logo = g_font_sprite_default;
    logo.id = TITLE_SPRITE_LOGO;
    logo.x = 320.0f;
    logo.y = 120.0f;
    logo.z = 2.0f;
    logo.flags = TITLE_SPRITE_TOP_CENTER;
    logo.color.r = 0xFF;
    logo.color.g = 0xFF;
    logo.color.b = 0xFF;
    logo.alpha = alpha;
    logo.flags |= SPRITE_FLAG_VERTEX_FUNC;
    logo.vertex_func = title_logo_vertices;
    sprite_put(&logo);
    logo.id = TITLE_SPRITE_LOGO_GLOW;
    logo.flags &= ~SPRITE_FLAG_VERTEX_FUNC;
    logo.alpha = 0.75f * alpha;
    logo.z = 3.0f;
    sprite_put(&logo);
    g_title_logo_back_alpha = 1.0f - alpha;
    sprite_clear_wide();
}

/* The window of the memory card messages; its sound plays on the window's third frame. */
static inline void title_card_window(f32 height) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};

    font_draw_window(&color, 320.0f, 240.0f, 500.0f, height, 0.08f);
    if (s_card.frame == 3) {
        sound_se_play(TITLE_SE_WINDOW);
    }
}

/* Text settings of the memory card messages (Japanese uses another font mode and spacing). */
static inline void title_card_font_begin(void) {
    font_print_reset();
    if (g_language == TITLE_LANG_JAPANESE) {
        font_set_proportional(1);
        font_set_spacing(1.5f);
        font_print_set_gap(-1.0f, 8.0f);
    } else {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_gap(-1.0f, 4.0f);
    }
}

/* Ends the text settings of title_card_font_begin: for Japanese it switches the proportional font mode and
 * the extra spacing off again. Used by title_card_heading and title_card_text. */
static inline void title_card_font_end(void) {
    if (g_language == TITLE_LANG_JAPANESE) {
        font_set_proportional(0);
        font_set_spacing(0.0f);
    }
}

/* The heading of a memory card message (the long "not enough space" text sits lower and smaller). */
static inline void title_card_heading(const char* text) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0xFF};

    title_card_font_begin();
    if (text == s_msg_no_space[g_language]) {
        font_draw_text_window(&color, text, 320.0f, 190.0f, 0.07f, 30.0f, 0.55f);
    } else {
        font_draw_text_window(&color, text, 320.0f, 150.0f, 0.07f, 30.0f, 0.75f);
    }
    title_card_font_end();
}

/* A line of text of a memory card message, centred at height y. */
static inline void title_card_text(const char* text, f32 y) {
    title_card_font_begin();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(0.07f);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print_set_pos(320.0f, y);
    font_print(text);
    title_card_font_end();
}

/* Left / right (with auto-repeat) move the YES / NO cursor. */
static inline void title_card_move_cursor(void) {
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_BUTTON_LEFT)) {
        s_card.cursor = 0;
        sound_se_play(TITLE_SE_CURSOR);
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_BUTTON_RIGHT)) {
        s_card.cursor = 1;
        sound_se_play(TITLE_SE_CURSOR);
    }
}

/* Offset in s_flame_tex of texel (x, y) of a 16x16 GX_TF_I8 image (8x4 texel tiles of 32 bytes):
 * tile_row2 = (y / 4) * 2, row8 = (y % 4) * 8, buf_off = 0x100 * buffer. The original computes it in
 * 32-bit unsigned arithmetic (x may be -1) and uses offset 0 when the tile lies beyond the 256 bytes
 * of an image. */
static inline u32 title_flame_offset(u32 x, u32 tile_row2, u32 row8, u32 buf_off) {
    u32 tile = ((x >> 3) + tile_row2) << 5;

    return tile <= 0xFF ? tile + row8 + (x & 7) + buf_off : 0;
}

/* Vertex function of the title logo sprite (title_draw_logo): animates the flame texture (two
 * 16x16 I8 images used in turn: a row of sparks at the bottom, then every texel becomes a blurred
 * mix of its neighbours one row lower, so the flames rise) and sets up two more TEV stages that
 * cut the logo with it. */
/* @orig title 0x00000000 */
void title_logo_vertices(FontSprite* sprite, FontVertex* vertices) {
    GXTexObj tex_obj;
    u32 dst_off;
    u32 cur_off;
    u32 x;
    u32 y;
    u32 tile_row2;
    u32 tile_row2_down;
    u32 tile_row2_up;
    u32 row8;
    u32 row8_down;
    u32 row8_up;
    u32 sum;
    s32 v;
    u8 spark;
    u8* tex;

    (void)sprite;
    (void)vertices;
    gxutil_set_num_tex_gens(2);
    gxutil_set_num_tev_stages(3);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
    gxutil_set_tev_swap_mode_table(GX_TEV_SWAP1, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_BLUE);
    gxutil_set_tev_direct(GX_TEVSTAGE1);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP1);
    gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_TEXC, GX_CC_TEXA, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_COMP_R8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG2);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);

    /* sparks in row 14 of the current image (one of eight columns lights up), row 15 black */
    dst_off = (u32)(s_flame_index ^ 1) << 8;
    for (x = 0; x < 16; x++) {
        if ((x & 7) == (OSGetTick() & 7)) {
            spark = 0xFF;
        } else {
            spark = s_flame_tex[title_flame_offset(x, 6, 16, (u32)s_flame_index << 8)];
            if (spark > 40) {
                spark -= 40;
            } else {
                spark = 0;
            }
        }
        s_flame_tex[title_flame_offset(x, 6, 16, (u32)s_flame_index << 8)] = spark;
        s_flame_tex[title_flame_offset(x, 6, 24, (u32)s_flame_index << 8)] = 0;
    }

    /* the other image: each texel one row up gets the blur of the current one */
    cur_off = (u32)s_flame_index << 8;
    for (y = 1; y < 15; y++) {
        tile_row2 = (y >> 1) & ~1u;
        tile_row2_down = ((y + 1) >> 1) & ~1u;
        tile_row2_up = ((y - 1) >> 1) & ~1u;
        row8 = (y & 3) << 3;
        row8_down = ((y + 1) & 3) << 3;
        row8_up = ((y - 1) & 3) << 3;
        for (x = 0; x < 16; x++) {
            sum = (u32)s_flame_tex[title_flame_offset(x, tile_row2, row8, cur_off)] +
                  (u32)s_flame_tex[title_flame_offset(x + 1, tile_row2, row8, cur_off)] +
                  (u32)s_flame_tex[title_flame_offset(x - 1, tile_row2, row8, cur_off)];
            sum = (u32)s_flame_tex[title_flame_offset(x, tile_row2_up, row8_up, cur_off)] + (sum << 1);
            sum = (u32)s_flame_tex[title_flame_offset(x, tile_row2_down, row8_down, cur_off)] + sum;
            v = (s32)(sum * 9) / 64;
            if (v > 0xFF) {
                v = 0xFF;
            }
            s_flame_tex[title_flame_offset(x, tile_row2_up, row8_up, dst_off)] = (u8)v;
        }
    }

    tex = &s_flame_tex[dst_off];
    DCFlushRange(tex, 0x100);
    GXInitTexObj(&tex_obj, tex, 16, 16, GX_TF_I8, GX_MIRROR, GX_MIRROR, GX_FALSE);
    gxutil_load_tex_obj(&tex_obj, GX_TEXMAP1);
    s_flame_index ^= 1;

    /* port: the console loads the texture matrix through the pointer g_mtxa, which avsystem points at
     * matrix A (the start of the locked cache); natively that is mathutil_scratch()->mtxa. */
    mathutil_mtxA_push();
    mathutil_mtxA_from_translate_xyz(0.0f, 0.4f, 0.0f);
    mathutil_mtxA_scale_xyz(3.5f, 0.67f, 1.0f);
    GXLoadTexMtxImm(mathutil_scratch()->mtxa, GX_TEXMTX0, GX_MTX2x4);
    GXLoadTexMtxImm(mathutil_scratch()->mtxa, GX_PTTEXMTX0, GX_MTX3x4);
    mathutil_mtxA_pop();

    gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_direct(GX_TEVSTAGE2);
    gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD1, GX_TEXMAP1, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C2, GX_CC_CPREV);
    gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* Frame hook of the demo race: steps through s_demo_steps (the texts are never shown in this
 * version); START during the race goes to the menu (player 1 plays with controller 1). */
/* @orig title 0x000004D8 */
s32 title_demo_frame(GameSettings* settings) {
    s16 text;

    if (s_demo_timer != 0) {
        s_demo_timer--;
    } else {
        s_demo_step++;
        s_demo_timer = s_demo_steps[s_demo_step].frames;
    }
    text = s_demo_steps[s_demo_step].text;
    if (text == TITLE_DEMO_TEXT_END) {
        settings->flags &= ~GAME_SETTINGS_FLAG_NO_DRAW;
        return GAME_HOOK_END;
    }
    if (text == TITLE_DEMO_TEXT_NONE) {
        settings->flags &= ~GAME_SETTINGS_FLAG_NO_DRAW;
    } else {
        settings->flags |= GAME_SETTINGS_FLAG_NO_DRAW;
        font_print_reset();
        font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
        font_print_set_shadow();
        font_print_set_z(0.1f);
        switch (s_demo_steps[s_demo_step].text) {
            case TITLE_DEMO_TEXT_NINTENDO:
                font_print_set_pos(320.0f, 120.0f);
                font_print("NINTENDO");
                break;
            case TITLE_DEMO_TEXT_AV:
                font_print_set_pos(320.0f, 360.0f);
                font_print("AMUSEMENT VISION");
                break;
            case TITLE_DEMO_TEXT_FZERO:
                font_print_set_pos(320.0f, 240.0f);
                font_print("F-ZERO for GC");
                break;
            case TITLE_DEMO_TEXT_ALL:
                font_print_set_pos(320.0f, 120.0f);
                font_print("NINTENDO");
                font_print_set_pos(320.0f, 240.0f);
                font_print("F-ZERO for GC");
                font_print_set_pos(320.0f, 360.0f);
                font_print("AMUSEMENT VISION");
                break;
            case TITLE_DEMO_TEXT_WELCOME:
                font_print_set_pos(320.0f, 200.0f);
                font_print("WELCOME TO");
                font_print_set_pos(320.0f, 240.0f);
                font_print("OVER 2000km/h WORLD!");
                break;
        }
        font_print_clear_shadow();
    }
    title_start_pressed();
    return 0;
}

/* Race hook GameSettings.race_end_hook of the demo race: 0, the race never ends by itself (title_demo_frame
 * ends it after the last step). */
/* @orig title 0x000006FC */
s32 title_demo_check_end(GameSettings* settings) {
    (void)settings;
    return 0;
}

/* Pause hook of the demo race: the demo ends (GAME_HOOK_END | GAME_HOOK_STOP) and the module goes to the menu
 * afterwards. */
/* @orig title 0x00000704 */
s32 title_demo_on_pause(GameSettings* settings) {
    (void)settings;
    s_demo_skipped = 1;
    title_start_pressed();
    return GAME_HOOK_END | GAME_HOOK_STOP;
}

/* Race hook GameSettings.race_start_hook of the demo race: clears g_title_unk_230 and hides the race HUD. */
/* @orig title 0x00000754 */
s32 title_demo_on_start(GameSettings* settings) {
    (void)settings;
    g_title_unk_230 = 0;
    hud_hide_all();
    return 0;
}

/* Set-up of the attract demo race (installed with game_sub_start by title_next_attract_scene). */
/* @orig title 0x00000784 */
void title_demo_setup(GameSettings* settings) {
    settings->frame_hook = title_demo_frame;
    settings->pause_hook = title_demo_on_pause;
    settings->race_end_hook = title_demo_check_end;
    settings->race_start_hook = title_demo_on_start;
    s_demo_timer = 0;
    s_demo_step = -1;
    camera_set_type(CAMERA_TYPE_LIVE, 0);
    settings->flags |= GAME_SETTINGS_FLAG_NO_PAUSE | GAME_SETTINGS_FLAG_CAR_UPDATE | GAME_SETTINGS_FLAG_RESTORE |
                       GAME_SETTINGS_FLAG_ROLLING_START | GAME_SETTINGS_FLAG_NO_RESULTS |
                       GAME_SETTINGS_FLAG_NO_COUNTDOWN;
    sound_bgm_play(g_sound_streams->adxt[0], 1);
}

/* Module start: two task lists, the bitmaps of the mode, the driver hooks, then the first scene: the
 * start-up logos, or straight back to the menu after the mode 8 (when g_main_state.movie_skip_button is set). */
/* @orig title 0x0000082C */
void title_prolog(void) {
    /* port: the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(0x80), s_file_name, 753);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(0x80), s_file_name, 754);
    event_init(s_tasks, 0x80);
    event_init(s_tasks2, 0x80);
    bitmap_load_scene(g_game_mode);
    g_driver_module_frame = title_frame;
    g_driver_module_tasks = title_run_tasks;
    g_driver_scene_start = title_scene_start;
    g_title_unk_23C = 0;
    if (g_game_prev_mode == MD_MOVIE && g_main_state.movie_skip_button != 0) {
        g_race_setup.main_port = 0;
        g_game_next_mode = MD_SEL;
    } else {
        g_game_next_submode = SMD_TITLE_LOGO;
    }
    s_leaving = 0;
    print_clear();
}

/* Driver hook, every frame: START (while accepted) fades out and leaves the module for the menu; so
 * does the end of a demo race left with START. */
/* @orig title 0x00000954 */
void title_frame(void) {
    if (g_game_next_mode != -1) {
        return;
    }
    if (g_game_next_submode != -1) {
        return;
    }
    if (!s_start_enabled || !s_goto_menu) {
        if (s_leaving) {
            if (fade_is_active() != 0) {
                return;
            }
        } else {
            if (!s_start_enabled) {
                return;
            }
            if (!title_start_pressed()) {
                return;
            }
            if (fade_is_active() == 0 || fade_is_fade_in() != 0) {
                fade_start(0, TITLE_FADE_FRAMES, s_tasks2);
            }
            s_leaving = 1;
            return;
        }
    }
    if (!g_title_prog_done) {
        prog_reset_prompt();
        g_title_prog_done = 1;
    }
    g_race_setup.flags = 0;
    g_game_next_mode = MD_SEL;
    s_leaving = 0;
    s_goto_menu = 0;
    g_title_boot = 0;
}

/* Driver hook: runs the module's task lists. */
/* @orig title 0x00000AA8 */
void title_run_tasks(void) {
    event_set_list(s_tasks);
    event_run();
    debug_set_event_flag();
    event_set_list(s_tasks2);
    event_run();
}

/* Module end: the save data is initialised if no scene did it, a running race is ended, the tasks
 * are destroyed and the mode's bitmaps freed. */
/* @orig title 0x00000AF0 */
void title_epilog(void) {
    if (!g_title_save_ready) {
        debug_word_clear();
        memcard_save_data_reset();
        progress_reset();
        g_title_save_ready = 1;
    }
    if (game_is_race_active()) {
        game_exit();
    }
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    bitmap_free_scene(g_game_mode);
}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig title 0x00000B7C */
void title_scene_start(void) {
    const TitleScene* scene = &s_scenes[g_game_submode - SMD_TITLE_PROG];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* Init of the warning scene (SMD_TITLE_WARNING); empty. */
/* @orig title 0x00000BD8 */
void title_warning_init(void) {}

/* Update of the warning scene (SMD_TITLE_WARNING); empty. */
/* @orig title 0x00000BDC */
void title_warning_update(void) {}

/* Exit of the warning scene (SMD_TITLE_WARNING); empty. */
/* @orig title 0x00000BE0 */
void title_warning_exit(void) {}

/* The start-up logos. Also picks the course of the next demo race and queues the files of the next
 * attract scene (the demo race, or the story movie). */
/* @orig title 0x00000BE4 */
void title_logo_init(void) {
    char name[0x20];
    char path[0x20];
    s8 i;

    /* Load the boot logo bitmaps unless the previous submode was the rating screen (SMD_TITLE_RATING). */
    if (g_game_prev_submode != SMD_TITLE_RATING) {
        bitmap_load_ctgr(BITMAP_CTGR_LOGO);
    }
    /* The timer starts at the fade length: the first screen at once cross-fades into the next one. */
    s_logo_timer = TITLE_LOGO_FADE_FRAMES;
    /* Outside the boot START may skip the logos and the sequence starts with the black screen 0; at the boot
     * (g_title_boot) it starts with the first logo screen. */
    if (!g_title_boot) {
        s_start_enabled = 1;
        s_logo_index = 0;
    } else {
        s_logo_index = 1;
    }
    /* The course of the next demo race, at random from 14 courses (case 14 cannot happen). */
    switch ((title_rand() >> 8) % 14) {
        case 0:
            s_demo_course = 1;
            break;
        case 1:
            s_demo_course = 16;
            break;
        case 2:
            s_demo_course = 8;
            break;
        case 3:
            s_demo_course = 26;
            break;
        case 4:
            s_demo_course = 5;
            break;
        case 5:
            s_demo_course = 14;
            break;
        case 6:
            s_demo_course = 7;
            break;
        case 7:
            s_demo_course = 11;
            break;
        case 8:
            s_demo_course = 13;
            break;
        case 9:
            s_demo_course = 3;
            break;
        case 10:
            s_demo_course = 15;
            break;
        case 11:
            s_demo_course = 10;
            break;
        case 12:
            s_demo_course = 29;
            break;
        case 13:
            s_demo_course = 9;
            break;
        case 14: /* never: the value is below 14 */
            s_demo_course = 27;
            break;
        default:
            s_demo_course = 1;
            break;
    }
    /* Attract steps 0 and 2 are the demo race: queue its course, background, machine and effect files. */
    if (g_main_state.attract_cycle == 0 || g_main_state.attract_cycle == 2) {
        load_free_all();
        load_request_aram_reset();
        bitmap_prefetch_ctgr(1);
        bitmap_prefetch_ctgr(3);
        stage_request_files(s_demo_course, 0);
        bg_request_files(s_demo_course, 0);
        car_preload_common_tex();
        car_preload_crash_model();
        for (i = 0; i < 41; i++) {
            sprintf(path, "vehicle/%s_e.arc.lz", (const char*)car_get_file_name(i, name, 0));
            load_request_file(path, 1);
        }
        game_request_efcmdl();
        game_request_extra_gma(2);
    } else {
        /* Steps 1 and 3 are the story movie: queue its text files and the files of the menu START leads to. */
        load_free_all();
        bitmap_prefetch_ctgr(1);
        bitmap_prefetch_ctgr(0x87);
        load_request_file("movie/story00.txt", 1);
        load_request_file("movie/story01A.txt", 1);
        load_request_file(s_vehicle_sel_path, 1);
        game_request_extra_gma(1);
        bitmap_prefetch_ctgr(0x9A);
        bitmap_prefetch_ctgr(0x9B);
        bitmap_prefetch_ctgr(0x9D);
        bitmap_prefetch_ctgr(0xA1);
        bitmap_prefetch_ctgr(0x9C);
        bitmap_prefetch_ctgr(0xA2);
    }
    /* Take the fade cover off at once (alpha 0) and open the title sound. */
    screen2d_set_fade_alpha(0.0f);
    sound_title_open();
}

/* The start-up logo screens: each fades in over the previous one; after the last one the module
 * goes on with the progressive-scan prompt (first boot) or the attract mode. */
/* @orig title 0x00000EC4 */
void title_logo_update(void) {
    FontSprite logo;
    GXColor clear_color;
    const TitleLogoSprite* screen;

    sprite_set_wide_center(TITLE_LAYER_LOGO);
    boot_burn_time();
    boot_burn_time();
    if (s_logo_timer != 0) {
        s_logo_timer--;
    }
    sound_title_update();
    clear_color = (GXColor){0, 0, 0, 0};
    screen_set_clear_color(&clear_color);

    /* The current screen; in the last TITLE_LOGO_FADE_FRAMES frames of its timer it fades out. */
    if (s_logo_screens[s_logo_index][0].id != TITLE_LOGO_BLANK) {
        logo = g_font_sprite_default;
        logo.x = 320.0f;
        logo.z = 3.0f;
        if (s_logo_timer > TITLE_LOGO_FADE_FRAMES) {
            logo.alpha = 1.0f;
        } else {
            logo.alpha = (f32)s_logo_timer / 30.0f;
        }
        screen = s_logo_screens[s_logo_index];
        logo.id = (u32)screen[0].id;
        logo.flags = screen[0].flags;
        logo.y = (f32)screen[0].y;
        sprite_draw(&logo);
        screen = s_logo_screens[s_logo_index];
        if (screen[1].id != TITLE_LOGO_END) {
            logo.id = (u32)screen[1].id;
            logo.flags = screen[1].flags;
            logo.y = (f32)screen[1].y;
            sprite_draw(&logo);
        }
    }

    /* The fade-out after the last screen is over: the progressive-scan prompt at the boot, else the next
     * attract scene. */
    if (s_logo_done) {
        if (fade_is_active() != 0) {
            sprite_clear_wide();
            return;
        }
        if (g_title_boot) {
            g_title_boot = 0;
            g_game_next_submode = SMD_TITLE_PROG;
        } else {
            title_next_attract_scene();
        }
        sprite_clear_wide();
        return;
    }

    /* The current screen is still fully shown: nothing more to draw. */
    if (s_logo_timer > TITLE_LOGO_FADE_FRAMES) {
        sprite_clear_wide();
        return;
    }
    /* The current screen is the last one: fade the screen out instead of cross-fading. */
    if (s_logo_screens[s_logo_index + 1][0].id == TITLE_LOGO_END) {
        if (fade_is_active() != 0) {
            sprite_clear_wide();
            return;
        }
        fade_start(0, TITLE_FADE_FRAMES, s_tasks2);
        s_logo_done = 1;
        sprite_clear_wide();
        return;
    }
    /* the next screen fades in */
    logo = g_font_sprite_default;
    screen = s_logo_screens[s_logo_index + 1];
    logo.z = 2.0f;
    logo.x = 320.0f;
    logo.alpha = (f32)(TITLE_LOGO_FADE_FRAMES - s_logo_timer) / 30.0f;
    logo.id = (u32)screen[0].id;
    logo.flags = screen[0].flags;
    logo.y = (f32)screen[0].y;
    sprite_draw(&logo);
    screen = s_logo_screens[s_logo_index + 1];
    if (screen[1].id != TITLE_LOGO_END) {
        logo.id = (u32)screen[1].id;
        logo.flags = screen[1].flags;
        logo.y = (f32)screen[1].y;
        sprite_draw(&logo);
    }
    /* Timer run out: the next screen becomes the current one for TITLE_LOGO_FRAMES frames. */
    if (s_logo_timer == 0) {
        s_logo_timer = TITLE_LOGO_FRAMES;
        s_logo_index++;
    }
    sprite_clear_wide();
}

/* Exit of the start-up logos: START is no longer accepted, s_logo_done is reset, the text list is emptied
 * (print_clear), the boot logo bitmaps are freed and the title sound is closed. */
/* @orig title 0x00001304 */
void title_logo_exit(void) {
    s_start_enabled = 0;
    s_logo_done = 0;
    print_clear();
    bitmap_unload_ctgr(BITMAP_CTGR_LOGO);
    sound_title_close();
}

/* Start of the attract demo race scene: resets s_scene_ending and s_demo_preloaded and loads the bitmaps of
 * the copyright line and "PRESS START" (BITMAP_CTGR_ADV) and of the title logo (BITMAP_CTGR_ADVGC). */
/* @orig title 0x00001344 */
void title_demo_init(void) {
    s_scene_ending = 0;
    s_demo_preloaded = 0.0f;
    bitmap_load_ctgr(BITMAP_CTGR_ADV);
    bitmap_load_ctgr(BITMAP_CTGR_ADVGC);
}

/* The attract demo race (run by main.rel; installed by title_next_attract_scene): the title logo fades
 * in and out at its start and comes back near its end; "PRESS START" is shown in between. */
/* @orig title 0x00001394 */
void title_demo_update(void) {
    GameSettings setup;

    g_title_logo_back_alpha = 1.0f;
    if (s_demo_timer > TITLE_DEMO_LOGO_IN_END && s_demo_timer <= TITLE_DEMO_LOGO_IN_START) {
        title_draw_logo((f32)(TITLE_DEMO_LOGO_IN_START - s_demo_timer) / 60.0f);
    }
    if (s_demo_timer > TITLE_DEMO_LOGO_OUT_START && s_demo_timer <= TITLE_DEMO_LOGO_IN_END) {
        title_draw_logo(1.0f);
    }
    if (s_demo_timer > TITLE_DEMO_LOGO_OUT_END && s_demo_timer <= TITLE_DEMO_LOGO_OUT_START) {
        title_draw_logo(1.0f - (f32)(TITLE_DEMO_LOGO_OUT_START - s_demo_timer) / 60.0f);
    }
    if (game_is_race_active() != 0 && s_demo_timer == TITLE_DEMO_LOGO_FINAL) {
        camera_set_type(CAMERA_TYPE_LIVE_TABLE, 0);
        game_set_effects_enabled(0);
    }
    if (s_demo_timer > TITLE_DEMO_LOGO_FINAL_END && s_demo_timer <= TITLE_DEMO_LOGO_FINAL) {
        title_draw_logo((f32)(TITLE_DEMO_LOGO_FINAL - s_demo_timer) / 180.0f);
    }
    if (s_demo_timer <= TITLE_DEMO_LOGO_FINAL_END) {
        title_draw_logo(1.0f);
    }

    /* the flag in the copy is never used: the original changes its local copy only */
    game_get_settings(&setup);
    if ((f32)s_demo_timer >= 10860.0f || ((f32)s_demo_timer >= 1020.0f && s_demo_timer <= TITLE_DEMO_LOGO_FINAL)) {
        s_start_enabled = 0;
        setup.flags &= ~GAME_SETTINGS_FLAG_NO_DRAW;
    } else {
        s_start_enabled = 1;
        setup.flags |= GAME_SETTINGS_FLAG_NO_DRAW;
    }
    if (s_demo_timer == TITLE_FADE_FRAMES && fade_is_active() == 0) {
        s_scene_ending = 1;
    }

    if (s_scene_ending) {
        if (game_sub_update() != 0) {
            if (s_demo_skipped) {
                s_goto_menu = 1;
                s_demo_skipped = 0;
            } else {
                g_game_next_submode = SMD_TITLE_LOGO;
            }
        }
        sprite_clear_wide();
        return;
    }

    title_draw_footer();
    if (game_sub_update() != 0) {
        if (s_demo_skipped) {
            s_goto_menu = 1;
            s_demo_skipped = 0;
        } else {
            g_game_next_submode = SMD_TITLE_MAIN;
        }
    }
    sprite_clear_wide();
    if (s_demo_preloaded == 0.0f) {
        /* the files of the menu that START leads to */
        load_request_file(s_vehicle_sel_path, 1);
        game_request_extra_gma(1);
        bitmap_prefetch_ctgr(0x9A);
        bitmap_prefetch_ctgr(0x9B);
        bitmap_prefetch_ctgr(0x9D);
        bitmap_prefetch_ctgr(0xA1);
        bitmap_prefetch_ctgr(0x9C);
        bitmap_prefetch_ctgr(0xA2);
        s_demo_preloaded = 1.0f;
    }
}

/* Exit of the attract demo race scene (SMD_TITLE_DEMO); empty. */
/* @orig title 0x00001C08 */
void title_demo_exit(void) {}

/* Init of the menu scene (SMD_TITLE_MENU); empty. */
/* @orig title 0x00001C0C */
void title_menu_init(void) {}

/* Update of the menu scene (SMD_TITLE_MENU); empty. */
/* @orig title 0x00001C10 */
void title_menu_update(void) {}

/* Exit of the menu scene (SMD_TITLE_MENU); empty. */
/* @orig title 0x00001C14 */
void title_menu_exit(void) {}

/* The title screen over the demo course; START is accepted. */
/* @orig title 0x00001C18 */
void title_title_init(void) {
    screen2d_set_fade_alpha(0.0f);
    fade_start(1, TITLE_FADE_FRAMES, s_tasks2);
    g_submode_timer = TITLE_TITLE_FRAMES;
    load_free_all();
    stage_request_files(s_demo_course, 0);
    bg_request_files(s_demo_course, 0);
    s_start_enabled = 1;
}

/* Update of the title screen: draws the footer and the logo; when g_submode_timer (TITLE_TITLE_FRAMES, set by
 * title_title_init) runs out the screen fades out and the module goes back to the start-up logos. */
/* @orig title 0x00001C90 */
void title_title_update(void) {
    title_draw_footer();
    title_draw_logo(1.0f);
    if (g_submode_timer != 0) {
        /* TITLE_FADE_FRAMES before the end, fade the screen out (unless a fade is already running). */
        if (--g_submode_timer == TITLE_FADE_FRAMES && fade_is_active() == 0) {
            fade_start(0, TITLE_FADE_FRAMES, s_tasks2);
        }
    } else if (fade_is_active() == 0) {
        /* Countdown done and no fade running: switch to the logo submode. */
        g_game_next_submode = SMD_TITLE_LOGO;
    }
}

/* Exit of the title screen scene: START is no longer accepted and "PRESS START" is no longer drawn. */
/* @orig title 0x00001F64 */
void title_title_exit(void) { s_start_enabled = 0; }

/* The progressive-scan prompt (main.rel prog.c), once. */
/* @orig title 0x00001F74 */
void title_prog_init(void) {
    screen2d_set_fade_alpha(0.0f);
    if (!g_title_prog_done) {
        prog_reset_prompt();
    }
}

/* After the prompt: the memory card check, or (without a card check) the attract mode. */
/* @orig title 0x00001FB0 */
void title_prog_update(void) {
    if (!g_title_prog_done && prog_run_prompt(s_tasks2) == 0) {
        return;
    }
    if (g_memcard_boot_check == 0) {
        if (!g_title_save_ready) {
            debug_word_clear();
            memcard_save_data_reset();
            progress_reset();
            g_title_save_ready = 1;
        }
        title_next_attract_scene();
    } else {
        g_game_next_submode = SMD_TITLE_MEMCARD;
    }
    g_title_prog_done = 1;
}

/* Exit of the progressive-scan prompt scene (SMD_TITLE_PROG); empty. */
/* @orig title 0x00002120 */
void title_prog_exit(void) {}

/* YES / NO side by side at height y (the cursor's choice is highlighted and framed). */
/* @orig title 0x00002124 */
static void title_draw_yes_no_at(s32 y, u8* cursor, f32 z) {
    GXColor pulse_a = {0xA0, 0x50, 0x50, 0x00};
    GXColor pulse_b = {0xA0, 0xA0, 0xA0, 0x00};
    GXColor pulse;
    GXColor color;
    GXColor shadow;

    pulse = color_pulse_now(&pulse_a, &pulse_b, 1.0f);
    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(z);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    if (g_language != TITLE_LANG_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_gap(0.0f, 4.0f);
    }
    font_print_set_pos(288.0f, (f32)y);
    font_print_set_align(FONT_ALIGN_RIGHT | FONT_ALIGN_MIDDLE);
    if (*cursor == 0) {
        font_glow_frame_begin();
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        font_print_set_color(color);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_YES][g_language]);
        font_glow_frame_draw(pulse, z, 10.0f);
    } else {
        color = (GXColor){0x70, 0x70, 0x70, 0x00};
        font_print_set_color(color);
        shadow = (GXColor){0x00, 0x00, 0x00, 0x00};
        font_print_set_color_add(shadow);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_YES][g_language]);
    }
    font_print_set_pos(352.0f, (f32)y);
    font_print_set_align(FONT_ALIGN_MIDDLE);
    if (*cursor == 0) {
        color = (GXColor){0x70, 0x70, 0x70, 0x00};
        font_print_set_color(color);
        shadow = (GXColor){0x00, 0x00, 0x00, 0x00};
        font_print_set_color_add(shadow);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_NO][g_language]);
    } else {
        font_glow_frame_begin();
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        font_print_set_color(color);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_NO][g_language]);
        font_glow_frame_draw(pulse, z, 10.0f);
    }
}

/* YES / NO side by side at height 320. */
/* @orig title 0x000023AC */
static void title_draw_yes_no(u8* cursor, f32 z) {
    GXColor pulse_a = {0xA0, 0x50, 0x50, 0x00};
    GXColor pulse_b = {0xA0, 0xA0, 0xA0, 0x00};
    GXColor pulse;
    GXColor color;
    GXColor shadow;

    pulse = color_pulse_now(&pulse_a, &pulse_b, 1.0f);
    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(z);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    if (g_language != TITLE_LANG_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_gap(0.0f, 4.0f);
    }
    font_print_set_pos(288.0f, 320.0f);
    font_print_set_align(FONT_ALIGN_RIGHT | FONT_ALIGN_MIDDLE);
    if (*cursor == 0) {
        font_glow_frame_begin();
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        font_print_set_color(color);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_YES][g_language]);
        font_glow_frame_draw(pulse, z, 10.0f);
    } else {
        color = (GXColor){0x70, 0x70, 0x70, 0x00};
        font_print_set_color(color);
        shadow = (GXColor){0x00, 0x00, 0x00, 0x00};
        font_print_set_color_add(shadow);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_YES][g_language]);
    }
    font_print_set_pos(352.0f, 320.0f);
    font_print_set_align(FONT_ALIGN_MIDDLE);
    if (*cursor == 0) {
        color = (GXColor){0x70, 0x70, 0x70, 0x00};
        font_print_set_color(color);
        shadow = (GXColor){0x00, 0x00, 0x00, 0x00};
        font_print_set_color_add(shadow);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_NO][g_language]);
    } else {
        font_glow_frame_begin();
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        font_print_set_color(color);
        font_printf("%s", s_card_messages[TITLE_CARD_MSG_NO][g_language]);
        font_glow_frame_draw(pulse, z, 10.0f);
    }
}

/* The memory card check (first boot, after the progressive-scan prompt). */
/* @orig title 0x000025F8 */
void title_memcard_init(void) {
    if (!g_title_save_ready) {
        debug_word_clear();
        memcard_save_data_reset();
        progress_reset();
        g_title_save_ready = 1;
    }
    s_card.frame = 0;
    s_card.prev_state = 0xFF;
    s_card.attempts = 0;
}

/* The memory card check: the card in slot A is examined; an existing game file is loaded, otherwise
 * the player may create one (after entering a user name) or go on without saving. The window slides
 * in during the first 10 frames of every state. */
/* @orig title 0x00002660 */
void title_memcard_update(void) {
    MemcardRequest req;
    char text[0x400];
    char file_name[0x20];
    char name[0x20];
    const char* src;
    const char* ascii;
    char* dst;
    f32 t;
    GXColor color;

    s_card.frame++;
    if (s_card.state != s_card.prev_state) {
        s_card.prev_state = s_card.state;
        s_card.frame = 0;
    }
    if (s_card.frame < 10) {
        t = (f32)s_card.frame / 10.0f;
        sprite_set_global_offset((s32)(320.0f * (1.0f - t) * (1.0f - t)), 0);
        sprite_set_global_alpha(t * t);
    } else {
        sprite_set_global_offset(0, 0);
        sprite_set_global_alpha(1.0f);
    }
    memset(&req, 0, sizeof(req));

    switch (s_card.state) {
        case CARD_CHECK_START:
            s_card.file_found = 0;
            s_card.free_blocks = 0;
            s_card.free_files = 0;
            s_card.state = CARD_CHECK_MOUNT;
            s_card.attempts++;
            break;

        /* A broken or wrongly encoded card gets one more try (through the load) before the broken-card question;
         * a ready card and no card both go on to the info check. */
        case CARD_CHECK_MOUNT:
            s_card.result = memcard_mount_check(0);
            memcard_unmount(0);
            if (s_card.result == CARD_RESULT_BROKEN || s_card.result == CARD_RESULT_ENCODING) {
                if (s_card.attempts >= 2) {
                    s_card.state = CARD_CHECK_BROKEN;
                } else {
                    s_card.state = CARD_CHECK_LOAD;
                }
            } else if (s_card.result == CARD_RESULT_READY || s_card.result == CARD_RESULT_NOCARD) {
                s_card.state = CARD_CHECK_MOUNTED;
            } else if (s_card.result == CARD_RESULT_WRONGDEVICE) {
                s_card.state = CARD_CHECK_WRONG_DEVICE;
            } else {
                s_card.state = CARD_CHECK_BROKEN;
            }
            break;

        /* Never entered: no state leads to CARD_CHECK_READ_SYS (and so to _READ_SYS_WAIT). */
        case CARD_CHECK_READ_SYS:
            if (memcard_get_busy() != 0) {
                break;
            }
            req.type = 0;
            req.flags = MEMCARD_FILE_FLAG_CREATE | MEMCARD_FILE_FLAG_AUTO;
            req.data = g_alloc_check;
            memcard_request(2, 0, &req);
            s_card.state = CARD_CHECK_READ_SYS_WAIT;
            break;

        case CARD_CHECK_READ_SYS_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.result = memcard_get_last_result();
            if (s_card.result == CARD_RESULT_READY) {
                debug_word_load_apply();
                s_card.state = CARD_CHECK_INFO;
            } else if (s_card.result == CARD_RESULT_NOFILE || s_card.result == MEMCARD_RESULT_FORMATTED ||
                       s_card.result == MEMCARD_RESULT_WRONG_FILE) {
                req.type = 0;
                memcard_make_comment(0, file_name);
                req.file_name = file_name;
                debug_word_save_prepare();
                req.data = g_alloc_check;
                req.flags = MEMCARD_FILE_FLAG_SET_SERIAL | MEMCARD_FILE_FLAG_OVERWRITE;
                memcard_request(0, 0, &req);
            } else {
                s_card.state = CARD_CHECK_INFO;
            }
            break;

        case CARD_CHECK_MOUNTED:
            s_card.state = CARD_CHECK_INFO;
            break;

        /* No card: ask; a game file on the card: load it; else create one if there are 4 free blocks and a free
         * directory entry, otherwise the no-space question. */
        case CARD_CHECK_INFO:
            if (memcard_card_ready(0) == 0) {
                s_card.state = CARD_CHECK_NO_CARD;
            } else if (memcard_card_ready(0) != 0) {
                memcard_check_space(0);
                memcard_get_space_info(1, &s_card.file_found, &s_card.free_blocks, &s_card.free_files);
                if (s_card.file_found) {
                    s_card.state = CARD_CHECK_LOAD;
                } else if (s_card.free_blocks >= 4 && s_card.free_files > 0) {
                    s_card.state = CARD_CHECK_CREATE;
                } else {
                    s_card.state = CARD_CHECK_NO_SPACE;
                }
            }
            break;

        /* Never entered: nothing sets CARD_CHECK_WAIT_IDLE, and _WAIT_FILE, _WAIT_SPACE and _SPACE are only
         * reached from it. */
        case CARD_CHECK_WAIT_IDLE:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.state = CARD_CHECK_WAIT_FILE;
            break;

        case CARD_CHECK_WAIT_FILE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.file_found) {
                s_card.state = CARD_CHECK_LOAD;
            } else {
                s_card.state = CARD_CHECK_WAIT_SPACE;
            }
            break;

        /* No card: ask, with the cursor on NO. */
        case CARD_CHECK_NO_CARD:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.cursor = 1;
            s_card.state = CARD_CHECK_NO_CARD_ASK;
            break;

        /* YES: go on without saving (save data and progress reset); NO: the insert-card question. */
        case CARD_CHECK_NO_CARD_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_heading(s_msg_no_card[g_language]);
            title_card_text(s_msg_ask_continue_load[g_language], 240.0f);
            title_draw_yes_no(&s_card.cursor, 0.07f);
            title_card_move_cursor();
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                if (s_card.cursor == 0) {
                    sound_se_play(TITLE_SE_DECIDE);
                    s_card.state = CARD_CHECK_NO_SAVE;
                    memcard_save_data_reset();
                    progress_reset();
                } else {
                    sound_se_play(TITLE_SE_CANCEL);
                    s_card.state = CARD_CHECK_RETRY;
                }
            }
            break;

        /* Tell the player the save can happen later in Options. */
        case CARD_CHECK_NO_SAVE:
            title_card_window(300.0f);
            title_card_text(s_msg_save_from_options[g_language], 210.0f);
            title_card_text(s_msg_press_a[g_language], 320.0f);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(TITLE_SE_DECIDE);
                s_card.state = CARD_CHECK_FINISH;
            }
            break;

        case CARD_CHECK_RETRY:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.state = CARD_CHECK_RETRY_ASK;
            break;

        /* Ask to insert a card; A starts the check again, B cancels. */
        case CARD_CHECK_RETRY_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_heading(s_msg_insert_card[g_language]);
            title_card_text(s_msg_ready_or_cancel[g_language], 260.0f);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                s_card.state = CARD_CHECK_START;
                sound_se_play(TITLE_SE_DECIDE);
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                s_card.timer = 60;
                s_card.state = CARD_CHECK_CANCELLED;
                sound_se_play(TITLE_SE_CANCEL);
            }
            break;

        /* "Cancelled" until s_card.timer runs out, then the save data and progress are reset. */
        case CARD_CHECK_CANCELLED:
            title_card_window(300.0f);
            title_card_text(s_msg_cancelled[g_language], 240.0f);
            if (s_card.timer-- < 0) {
                s_card.state = CARD_CHECK_CANCELLED_INFO;
                memcard_save_data_reset();
                progress_reset();
            }
            break;

        /* Tell the player saving can happen later from Options. */
        case CARD_CHECK_CANCELLED_INFO:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_text(s_msg_save_from_options[g_language], 210.0f);
            title_card_text(s_msg_press_a[g_language], 320.0f);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                s_card.state = CARD_CHECK_FINISH;
                sound_se_play(TITLE_SE_DECIDE);
            }
            break;

        /* Start loading the game file into g_save_data. */
        case CARD_CHECK_LOAD:
            if (memcard_get_busy() != 0) {
                break;
            }
            req.type = 1;
            req.flags = MEMCARD_FILE_FLAG_CREATE | MEMCARD_FILE_FLAG_AUTO;
            req.data = &g_save_data;
            memcard_request(2, 0, &req);
            s_card.state = CARD_CHECK_LOAD_WAIT;
            break;

        /* Wait for the load; a failed load restarts the check. */
        case CARD_CHECK_LOAD_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.result = memcard_get_last_result();
            if (s_card.result != CARD_RESULT_READY) {
                s_card.state = CARD_CHECK_START;
            } else {
                /* the original also has an unreachable third branch (state CARD_CHECK_FINISH) */
                memcard_save_data_apply();
                s_card.state = CARD_CHECK_FINISH;
            }
            break;

        case CARD_CHECK_WAIT_SPACE:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.state = CARD_CHECK_SPACE;
            break;

        /* Never entered (see CARD_CHECK_WAIT_IDLE). */
        case CARD_CHECK_SPACE:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (s_card.free_blocks >= 4 && s_card.free_files > 0) {
                s_card.state = CARD_CHECK_CREATE;
            } else {
                s_card.state = CARD_CHECK_NO_SPACE;
            }
            break;

        /* Start the create-file question with the cursor on YES. */
        case CARD_CHECK_CREATE:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.cursor = 0;
            s_card.state = CARD_CHECK_CREATE_ASK;
            break;

        /* YES: on to the name entry; NO: the "could not be saved" question. A removed card goes back to the
         * insert-card question. */
        case CARD_CHECK_CREATE_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (memcard_has_card(0) == 0) {
                s_card.state = CARD_CHECK_RETRY;
                break;
            }
            title_card_window(300.0f);
            sprintf(text, s_msg_free_blocks[g_language], s_card.free_blocks);
            title_card_heading(text);
            title_card_text(s_msg_ask_create[g_language], 240.0f);
            title_draw_yes_no(&s_card.cursor, 0.07f);
            title_card_move_cursor();
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                if (s_card.cursor == 0) {
                    s_card.timer = 60;
                    s_card.state = CARD_CHECK_TO_NAME_ENTRY;
                    sound_se_play(TITLE_SE_DECIDE);
                } else {
                    s_card.state = CARD_CHECK_SAVE_FAILED;
                    sound_se_play(TITLE_SE_CANCEL);
                }
            }
            break;

        /* Start the no-space question with the cursor on NO. */
        case CARD_CHECK_NO_SPACE:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.cursor = 1;
            s_card.state = CARD_CHECK_NO_SPACE_ASK;
            break;

        /* Ask how to continue when the card has no room for a new file. */
        case CARD_CHECK_NO_SPACE_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(400.0f);
            title_card_heading(s_msg_no_space[g_language]);
            title_card_text(s_msg_ask_continue_save[g_language], 345.0f);
            title_draw_yes_no_at(400, &s_card.cursor, 0.07f);
            title_card_move_cursor();
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                /* YES: go on without saving (save data and progress reset); NO: the insert-card question. */
                if (s_card.cursor == 0) {
                    s_card.state = CARD_CHECK_NO_SPACE_INFO;
                    memcard_save_data_reset();
                    progress_reset();
                    sound_se_play(TITLE_SE_DECIDE);
                } else {
                    s_card.state = CARD_CHECK_RETRY;
                    sound_se_play(TITLE_SE_CANCEL);
                }
            }
            break;

        /* Show the save-later message and wait for A. */
        case CARD_CHECK_NO_SPACE_INFO:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_text(s_msg_save_from_options_2[g_language], 210.0f);
            title_card_text(s_msg_press_a[g_language], 320.0f);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                s_card.state = CARD_CHECK_FINISH;
                sound_se_play(TITLE_SE_DECIDE);
            }
            break;

        /* Save the new game file with the entered name. */
        case CARD_CHECK_SAVE:
            if (memcard_get_busy() != 0) {
                break;
            }
            OSReport("@#$@#$@$  %s\n", s_card.name);
            if (g_language != TITLE_LANG_JAPANESE) {
                /* full-width (Shift-JIS) characters of the name become ASCII */
                strcpy(name, s_card.name);
                src = name;
                dst = s_card.name;
                while (*src != '\0') {
                    if ((u8)*src < 0x80) {
                        *dst = *src;
                        src++;
                        dst++;
                    } else {
                        ascii = title_sjis_to_ascii(src);
                        if (ascii != NULL) {
                            *dst = *ascii;
                            dst++;
                        }
                        src += 2;
                    }
                }
                *dst = '\0';
            }
            OSReport("@#$@#$@$  %s\n", s_card.name);
            if (s_card.name[0] == '\0') {
                /* the default name: "efuzero" (F-Zero) in katakana */
                sprintf(s_card.name, "\x83\x47\x83\x74\x83\x5B\x83\x8D");
            }
            /* The name goes into the save data; the game comment is the date ("yy/mm/dd"), a space and the name; the
             * save header gets the save time. */
            strcpy(g_save_data.user_name, s_card.name);
            progress_store_to_save();
            memcard_make_comment(1, file_name);
            file_name[8] = ' ';
            file_name[9] = '\0';
            strcat(file_name, s_card.name);
            memcard_set_game_comment(file_name);
            *g_save_header = (u32)memcard_pack_time();
            req.type = 1;
            req.file_name = file_name;
            req.data = &g_save_data;
            req.flags = MEMCARD_FILE_FLAG_SET_SERIAL | MEMCARD_FILE_FLAG_OVERWRITE;
            /* Start the save of the game file to slot A. */
            memcard_request(0, 0, &req);
            s_card.state = CARD_CHECK_SAVE_WAIT;
            break;

        /* "Advancing to user name registration" until s_card.timer runs out. */
        case CARD_CHECK_TO_NAME_ENTRY:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_text(s_msg_to_name_entry[g_language], 240.0f);
            if (s_card.timer-- < 0) {
                s_card.state = CARD_CHECK_NAME_ENTRY;
            }
            break;

        /* Start the name entry and set the YES/NO cursor to NO. */
        case CARD_CHECK_NAME_ENTRY:
            title_name_entry_init(s_tasks, s_tasks2, g_race_setup.main_port);
            s_card.cursor = 1;
            s_card.state = CARD_CHECK_NAME_ENTRY_RUN;
            break;

        case CARD_CHECK_NAME_ENTRY_RUN:
            if (memcard_get_busy() != 0) {
                break;
            }
            /* Card taken out: close the name entry and show "card removed" (the check then starts again). */
            if (memcard_has_card(0) == 0) {
                title_name_entry_exit();
                s_card.timer = 120;
                s_card.state = CARD_CHECK_REMOVED;
                break;
            }
            /* Wait until the name entry is done. */
            if (title_name_entry_check_done() == 0) {
                break;
            }
            title_card_move_cursor();
            /* B selects NO and plays the cursor sound. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                s_card.cursor = 1;
                sound_se_play(TITLE_SE_CURSOR);
            }
            /* A on YES takes the name and saves it; A on NO, or B, goes back to editing the name. */
            if ((g_pad_buttons[0].pressed & PAD_BUTTON_A) || (g_pad_buttons[0].pressed & PAD_BUTTON_B)) {
                if (s_card.cursor == 0) {
                    title_name_entry_get_name(s_card.name);
                    title_name_entry_exit();
                    s_card.state = CARD_CHECK_SAVE;
                } else {
                    title_name_entry_resume();
                }
            }
            /* "Register this name on the Memory Card in Slot A?" YES / NO */
            sprite_queue_draw();
            font_frame_begin();
            font_set_proportional(1);
            font_set_spacing(1.5f);
            font_print_reset();
            font_print_set_scale(0.75f, 0.75f);
            font_print_set_z(0.020000003f); /* not 0.02f: the constant is 0x3CA3D70C */
            font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
            font_print_set_pos(320.0f, 220.0f);
            font_print_set_gap(-1.0f, 8.0f);
            /* Non-Japanese text uses kerning and tighter spacing. */
            if (g_language != TITLE_LANG_JAPANESE) {
                font_print_add_flags(FONT_PRINT_FLAG_KERN);
                font_print_set_space_scale(0.5f);
                font_print_set_gap(-1.0f, 4.0f);
            }
            font_print(s_msg_register_name[g_language]);
            font_set_proportional(0);
            font_set_spacing(0.0f);
            title_draw_yes_no(&s_card.cursor, 0.020000003f);
            color = (GXColor){0xFF, 0xFF, 0xFF, 0xFF};
            font_frame_draw_z(&color, 0.030000001f, 40.0f); /* 0x3CF5C290 */
            break;

        /* Card removed during name entry: show the message, then restart the check. */
        case CARD_CHECK_REMOVED:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_text(s_msg_card_removed[g_language], 240.0f);
            if (s_card.timer-- < 0) {
                s_card.state = CARD_CHECK_START;
            }
            break;

        /* Wait for the save; apply it on success, otherwise restart the check. */
        case CARD_CHECK_SAVE_WAIT:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (memcard_get_last_result() == CARD_RESULT_READY) {
                memcard_save_data_apply();
                s_card.state = CARD_CHECK_FINISH;
            } else {
                s_card.state = CARD_CHECK_START;
            }
            break;

        /* Reached when the player declines to create a file: the "could not be saved" question, cursor on NO. */
        case CARD_CHECK_SAVE_FAILED:
            if (memcard_get_busy() != 0) {
                break;
            }
            s_card.cursor = 1;
            s_card.state = CARD_CHECK_SAVE_FAILED_ASK;
            break;

        case CARD_CHECK_SAVE_FAILED_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_heading(s_msg_not_saved[g_language]);
            title_card_text(s_msg_ask_continue_save[g_language], 240.0f);
            title_draw_yes_no(&s_card.cursor, 0.07f);
            title_card_move_cursor();
            /* YES: go on without saving (save data and progress reset); NO: the insert-card question. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                if (s_card.cursor == 0) {
                    s_card.state = CARD_CHECK_SAVE_FAILED_INFO;
                    memcard_save_data_reset();
                    progress_reset();
                    sound_se_play(TITLE_SE_DECIDE);
                } else {
                    s_card.state = CARD_CHECK_RETRY;
                    sound_se_play(TITLE_SE_CANCEL);
                }
            }
            break;

        case CARD_CHECK_SAVE_FAILED_INFO:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_text(s_msg_save_from_options[g_language], 210.0f);
            title_card_text(s_msg_press_a[g_language], 320.0f);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                s_card.state = CARD_CHECK_FINISH;
                sound_se_play(TITLE_SE_DECIDE);
            }
            break;

        /* Broken card: reset the cursor and attempt count, then ask. */
        case CARD_CHECK_BROKEN:
            s_card.cursor = 1;
            s_card.attempts = 0;
            s_card.state = CARD_CHECK_BROKEN_ASK;
            break;

        /* A removed card goes back to the insert-card question. */
        case CARD_CHECK_BROKEN_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            if (memcard_has_card(0) == 0) {
                s_card.state = CARD_CHECK_RETRY;
                break;
            }
            title_card_window(300.0f);
            /* Choose the corrupted or damaged heading from the last result. */
            if (s_card.result == CARD_RESULT_ENCODING || s_card.result == CARD_RESULT_BROKEN) {
                title_card_heading(s_msg_corrupted[g_language]);
            } else {
                title_card_heading(s_msg_damaged[g_language]);
            }
            title_card_text(s_msg_ask_continue_load[g_language], 240.0f);
            title_draw_yes_no(&s_card.cursor, 0.07f);
            title_card_move_cursor();
            /* YES: go on without saving (save data and progress reset); NO: the insert-card question. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                if (s_card.cursor == 0) {
                    sound_se_play(TITLE_SE_DECIDE);
                    s_card.state = CARD_CHECK_NO_SAVE;
                    memcard_save_data_reset();
                    progress_reset();
                } else {
                    sound_se_play(TITLE_SE_CANCEL);
                    s_card.state = CARD_CHECK_RETRY;
                }
            }
            break;

        case CARD_CHECK_WRONG_DEVICE:
            s_card.cursor = 1;
            s_card.state = CARD_CHECK_WRONG_DEVICE_ASK;
            break;

        /* A: go on without saving (save data and progress reset); Y: the insert-card question. */
        case CARD_CHECK_WRONG_DEVICE_ASK:
            if (memcard_get_busy() != 0) {
                break;
            }
            title_card_window(300.0f);
            title_card_heading(s_msg_wrong_device[g_language]);
            title_card_text(s_msg_continue_or_retry[g_language], 280.0f);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play(TITLE_SE_DECIDE);
                s_card.state = CARD_CHECK_NO_SAVE;
                memcard_save_data_reset();
                progress_reset();
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_Y) {
                sound_se_play(TITLE_SE_CANCEL);
                s_card.state = CARD_CHECK_RETRY;
            }
            break;

        /* If the active card lacks the space for a game file, the free-space warning comes first. */
        case CARD_CHECK_FINISH:
            if (memcard_check_space_active() != 0) {
                s_card.state = CARD_CHECK_FINISH_WAIT;
            } else {
                s_card.state = CARD_CHECK_END_FRAME_1;
            }
            break;

        /* Draw the free-space warning until it is closed. */
        case CARD_CHECK_FINISH_WAIT:
            if (memcard_space_dialog_draw(0) != 0) {
                s_card.state = CARD_CHECK_END_FRAME_1;
            }
            break;

        case CARD_CHECK_END_FRAME_1:
            s_card.state = CARD_CHECK_END_FRAME_2;
            break;

        case CARD_CHECK_END_FRAME_2:
            s_card.state = CARD_CHECK_NEXT_SCENE;
            break;

        case CARD_CHECK_NEXT_SCENE:
            title_next_attract_scene();
            break;
    }

    sprite_set_global_offset(0, 0);
    sprite_set_global_alpha(1.0f);
}

/* Exit of the memory card check scene (SMD_TITLE_MEMCARD); empty. */
/* @orig title 0x00004E8C */
void title_memcard_exit(void) {}

/* The controls explanation (operation.c), with its own lights. */
/* @orig title 0x00004E90 */
void title_operation_init(void) {
    u32 size;

    if (s_leaving) {
        return;
    }
    s_scene_ending = 0;
    operation_init();
    if (s_light_buf != NULL) {
        alloc_free(g_main_heap, s_light_buf, s_file_name, 3359);
        s_light_buf = NULL;
    }
    size = light_set_limits(32, 32, 64);
    s_light_buf = alloc_malloc(g_main_heap, size, s_file_name, 3362);
    light_init(s_light_buf);
    event_set_list(s_tasks2);
    s_light_task = (s32)event_add("LightMain", (void*)light_reset, s_light_buf, 2);
}

/* Update of the controls explanation scene: draws the footer and runs operation_update. While the module
 * leaves (START) or the scene ends it only runs game_sub_update; at the end it goes on to the ranking screen,
 * or to the menu when the demo race had been left with START. */
/* @orig title 0x00004F64 */
void title_operation_update(void) {
    /* START was pressed and the module fades out to the menu (title_frame): only game_sub_update runs. */
    if (s_leaving) {
        game_sub_update();
        return;
    }
    /* When game_sub_update reports the end: the ranking screen, or the menu after a skipped demo race. */
    if (s_scene_ending) {
        if (game_sub_update() != 0) {
            if (s_demo_skipped) {
                s_goto_menu = 1;
                s_demo_skipped = 0;
            } else {
                g_game_next_submode = SMD_TITLE_RANKING;
            }
        }
        return;
    }
    title_draw_footer();
    operation_update();
}

/* Exit of the controls explanation scene: stops the light task and frees the light work buffer of
 * title_operation_init, counts the screen in g_info_screen_count and, unless START made the module leave,
 * ends operation.c's screen (operation_exit). */
/* @orig title 0x0000516C */
void title_operation_exit(void) {
    event_set_list(s_tasks2);
    if (s_light_task != 0) {
        event_kill((u32)s_light_task);
        s_light_task = 0;
    }
    if (s_light_buf != NULL) {
        alloc_free(g_main_heap, s_light_buf, s_file_name, 3405);
        s_light_buf = NULL;
    }
    g_info_screen_count++;
    if (!s_leaving) {
        operation_exit();
    }
}

/* Init of the rating scene (SMD_TITLE_RATING); empty. */
/* @orig title 0x0000520C */
void title_rating_init(void) {}

/* Update of the rating scene (SMD_TITLE_RATING); empty. */
/* @orig title 0x00005210 */
void title_rating_update(void) {}

/* Exit of the rating scene (SMD_TITLE_RATING); empty. */
/* @orig title 0x00005214 */
void title_rating_exit(void) {}

/* The operation card display (operation.c), with its own lights and drawing task. */
/* @orig title 0x00005218 */
void title_card_init(void) {
    u32 size;

    if (s_leaving) {
        return;
    }
    s_scene_ending = 0;
    operation_card_init();
    if (s_light_buf != NULL) {
        alloc_free(g_main_heap, s_light_buf, s_file_name, 3506);
        s_light_buf = NULL;
    }
    size = light_set_limits(32, 32, 64);
    s_light_buf = alloc_malloc(g_main_heap, size, s_file_name, 3509);
    light_init(s_light_buf);
    event_set_list(s_tasks2);
    s_light_task = (s32)event_add("LightMain", (void*)light_reset, s_light_buf, 2);
    s_card_task = (s32)event_add("OperationCardDisp", operation_card_disp, NULL, 28);
}

/* Update of the operation card scene: draws the footer and runs operation_card_update. While the module leaves
 * (START) or the scene ends it only runs game_sub_update; at the end it goes on to the ranking screen, or to the
 * menu when the demo race had been left with START. */
/* @orig title 0x0000530C */
void title_card_update(void) {
    /* START was pressed and the module fades out to the menu (title_frame): only game_sub_update runs. */
    if (s_leaving) {
        game_sub_update();
        return;
    }
    if (s_scene_ending) {
        /* When game_sub_update reports the end: the ranking screen, or the menu after a skipped demo race. */
        if (game_sub_update() != 0) {
            if (s_demo_skipped) {
                s_goto_menu = 1;
                s_demo_skipped = 0;
            } else {
                g_game_next_submode = SMD_TITLE_RANKING;
            }
        }
        return;
    }
    title_draw_footer();
    operation_card_update();
}

/* Exit of the operation card scene: kills the card drawing task and the light task of title_card_init, frees
 * the light work buffer, counts the screen in g_info_screen_count and, unless START made the module leave,
 * calls operation_card_exit. */
/* @orig title 0x00005514 */
void title_card_exit(void) {
    event_set_list(s_tasks2);
    if (s_card_task != 0) {
        event_kill((u32)s_card_task);
        s_card_task = 0;
    }
    if (s_light_task != 0) {
        event_kill((u32)s_light_task);
        s_light_task = 0;
    }
    if (s_light_buf != NULL) {
        alloc_free(g_main_heap, s_light_buf, s_file_name, 3560);
        s_light_buf = NULL;
    }
    g_info_screen_count++;
    if (!s_leaving) {
        operation_card_exit();
    }
}

/* Init of the ranking screen scene (operation.c): unless START made the module leave (s_leaving), resets
 * s_scene_ending and starts operation_ranking_init. */
/* @orig title 0x000055CC */
void title_ranking_init(void) {
    if (!s_leaving) {
        s_scene_ending = 0;
        operation_ranking_init();
    }
}

/* The ranking screen (operation.c); after it the start-up logos run again. */
/* @orig title 0x00005608 */
void title_ranking_update(void) {
    if (s_leaving) {
        game_sub_update();
        return;
    }
    if (s_scene_ending) {
        if (game_sub_update() != 0) {
            if (s_demo_skipped) {
                s_goto_menu = 1;
                s_demo_skipped = 0;
            } else {
                g_game_next_submode = SMD_TITLE_LOGO;
            }
        }
        return;
    }
    title_draw_footer();
    operation_ranking_update();
}

/* Exit of the ranking screen scene: ends operation.c's ranking screen (operation_ranking_exit) unless START
 * made the module leave (s_leaving). */
/* @orig title 0x00005810 */
void title_ranking_exit(void) {
    if (!s_leaving) {
        operation_ranking_exit();
    }
}

/* Half-width ASCII character for the full-width Shift-JIS character at `sjis` (two bytes), NULL when
 * the name entry has no such character. */
/* @orig title 0x00005840 */
const char* title_sjis_to_ascii(const char* sjis) {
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

/* The story movie of the attract mode: the parameters and the script of the movie mode, then the
 * switch to it (the title module starts again with title_scene_start afterwards). */
/* @orig title 0x00005B44 */
void title_movie_init(void) {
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
    /* the attract step was advanced when the movie was chosen: step 1 shows story00, step 3 story01A */
    if (g_main_state.attract_cycle == 2) {
        strcpy(g_movie_script[0], "movie/story00");
    } else {
        strcpy(g_movie_script[0], "movie/story01A");
    }
    strcpy(g_movie_script[1], "end");
    g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_START;
    g_main_state.movie_overlay = 1;
    g_main_state.movie_pad = 0;
    g_game_next_mode = MD_MOVIE;
}

/* Update of the story movie scene (SMD_TITLE_MOVIE); empty: title_movie_init already hands over to the movie
 * mode (g_game_next_mode = MD_MOVIE). */
/* @orig title 0x00005C4C */
void title_movie_update(void) {}

/* Exit of the story movie scene (SMD_TITLE_MOVIE); empty. */
/* @orig title 0x00005C50 */
void title_movie_exit(void) {}
