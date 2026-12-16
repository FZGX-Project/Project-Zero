/* memcard.c - the memory card operations of main.rel (see memcard.h): the slots and their state
 * machines, the file descriptions, the save data, and the start / poll functions of the steps. */
/* Subsystem document: docs/game/saves.md */
/* clang-format off */
#include "game.h"
#include "main/memcard.h"
#include "main/_prolog.h"
#include "main/sound.h"
#include "main/ranking.h"
#include "main/font.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "main/load.h"
#include "main/bitmap.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/util.h"
#include "dol/main.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/spline.h"
#include "main/sel_static_disp.h"
#include "main/background.h"
#include "main/burner.h"
#include "main/replay.h"
#include "main/rep_memcard.h"
/* clang-format on */

_Static_assert(sizeof(MemcardGhostRecord) == 0x28, "MemcardGhostRecord");
_Static_assert(sizeof(MemcardGhostData) == MEMCARD_GHOST_DATA_SIZE, "MemcardGhostData");

/* Sound effects of the yes / no queries and the slot selection. */
#define MEMCARD_SE_CURSOR 0xA9011300u /* cursor moved */
#define MEMCARD_SE_DECIDE 0xA9011100u /* A pressed */
#define MEMCARD_SE_CANCEL 0xA9011000u /* B pressed (the file browser) */

/* MemcardFile.timeout while a card call runs (frames without progress before an I/O error). */
#define MEMCARD_TIMEOUT 300

/* A memory card block (8 KB; the unit of the free space and of the file sizes). */
#define MEMCARD_BLOCK_SIZE 0x2000

/* The images of MemcardFileHeader.banner_icons (GX RGB5A3, 4x4 tiles): the 96x32 banner, then one 32x32
 * icon. */
#define MEMCARD_BANNER_W 96
#define MEMCARD_BANNER_H 32
#define MEMCARD_BANNER_SIZE (MEMCARD_BANNER_W * MEMCARD_BANNER_H * 2)
#define MEMCARD_ICON_W 32
#define MEMCARD_ICON_H 32
#define MEMCARD_ICON_SIZE (MEMCARD_ICON_W * MEMCARD_ICON_H * 2)
#define MEMCARD_BANNER_ICONS_SIZE (MEMCARD_BANNER_SIZE + MEMCARD_ICON_SIZE)

/* s_memcard_select_cursor while no slot has been chosen. */
#define MEMCARD_SELECT_ASK 2

/* s_memcard_active_slot when no slot is active (no operation yet, or its card is gone). */
#define MEMCARD_ACTIVE_NONE 5

/* The texts of the memory card dialogs (s_memcard_messages): per message one text per language
 * (g_language; 5 Japanese). */
#define MEMCARD_LANG_NUM 6
#define MEMCARD_MSG_NUM 113
#define MEMCARD_MSG(id) (s_memcard_messages[(id)][g_language])
#define MEMCARD_MSG_CHOOSE_SLOT 28 /* "Choose the Slot with the Memory Card inserted." */
#define MEMCARD_MSG_SLOT_A 37
#define MEMCARD_MSG_SLOT_B 38
#define MEMCARD_MSG_DATA 78        /* "Data": second word of the file comments */

/* ---- .bss 0x716C0-0x77310 (the code addresses it as one block from 0x716C0) ------------------
 * The s_ variables without "static" are only written by the functions decompiled so far (clang
 * -Wunused-but-set-global); make them static once the functions reading them are in. */

/* 0x716C0 (8 bytes, the rest unused): the LIST_AND_LOAD buffers (MemcardFile.data / read_buf) are
 * swapped; cleared by memcard_request for the LIST modes. */
static u8 s_memcard_buffers_swapped;
/* 0x716C8: slots A and B. */
static MemcardSlot s_memcard_slots[CARD_NUM_CHANS];
/* 0x71808: frames memcard_draw ran (the blinking of the dialogs). */
static s32 s_memcard_frame;
/* 0x7180C */
s32 g_memcard_boot_check;
/* 0x71810: an operation waiting for the player to choose the slot (memcard_slot_select_update). */
static MemcardSlot s_memcard_pending_slot;
/* 0x718B0: the controller port that runs the memory card dialogs (MEMCARD_NONE: all of them). */
static u8 s_memcard_pad_port;
/* 0x718B1: the slot of the last operation (0 / 1; 5 at init: none). */
static u8 s_memcard_active_slot;
/* 0x718B2: the slot chosen by the player (MEMCARD_SELECT_ASK: none yet, MEMCARD_NONE: no selection). */
static u8 s_memcard_select_cursor;
/* 0x718B4: the result of the last operation (memcard_get_last_result). */
static s32 s_memcard_last_result;
/* 0x718B8: set when an operation ended (memcard_is_done); cleared by memcard_request. */
static u8 s_memcard_done;
/* 0x718B9: MEMMODE_LIST_AND_LOAD found a file whose data failed the check (memcard_list_had_broken reads it). */
static u8 s_memcard_list_broken;
/* 0x718BC: frames the file browser was drawn (its pulsing highlights). */
static s32 s_memcard_browser_frame;
/* 0x718C0 (0x20 bytes; only the first word is used so far) */
u32* g_save_header;
/* 0x718E0 */
MemcardSaveData g_save_data;
/* 0x772C8: the file name of the last MEMMODE_SAVE. */
static char s_memcard_save_name[0x40];
/* 0x77308: state of the slot selection (0: choosing, 1: chosen, 2: cancelled). */
static u8 s_memcard_select_state;
/* 0x77309: the buttons pressed this frame on the controller that runs the dialogs (memcard_update):
 * low nibble D-pad, high nibble A/B/X/Y (PAD_BUTTON_* >> 4); the error steps consume it. */
static u8 s_memcard_pad_pressed;
/* 0x7730A: the slot of the card with the game data (-1: unknown; memcard_forget_game_card). */
static s8 s_memcard_game_chan;
/* 0x7730C: MEMMODE_SAVE_SECTOR: the new payload, kept while the file on the card is loaded. */
static void* s_memcard_sector_backup;
/* 0x77310 (0x70 bytes; only the first word is used): MEMMODE_SAVE_SECTOR is in its load part. */
static s32 s_memcard_sector_loading;
/* 0x77314: the progress display's phases whose completion sound was played (bits 0..2). */
static u8 s_memcard_progress_se;
/* 0x77318: frames since the progress display reached "ACCESS COMPLETE". */
static s32 s_memcard_complete_timer;
/* 0x7731C..0x77328: frames the slot selection / format query / overwrite query / progress display have
 * been open (memcard_dialog_open; 0 while not shown). */
static s32 s_memcard_select_timer;
static s32 s_memcard_format_timer;
static s32 s_memcard_overwrite_timer;
static s32 s_memcard_progress_timer;
/* 0x77334: frames the free-space dialog (memcard_space_dialog_draw) has been shown; cleared by
 * memcard_check_space. */
static s32 s_memcard_space_timer;
/* 0x77338: the free-space dialog is to be shown from its start (set by memcard_check_space). */
static u8 s_memcard_space_start;
/* 0x77339: the slot memcard_check_space checked (memcard_get_space_info reports it). */
static u8 s_memcard_space_chan;
/* 0x7733C: per slot, the game's files found by memcard_find_game_files (1 << MEMCARD_FILE_*). */
static u32 s_memcard_found_files[CARD_NUM_CHANS];
/* 0x77344: per slot and file type, the blocks a new file needs; negative when the card does not
 * have them (or no free directory entry). Type 0 (debug) is not computed. */
static s32 s_memcard_blocks_needed[CARD_NUM_CHANS][MEMCARD_FILE_TYPE_NUM];
/* 0x77380: per slot, the list the file browser fills in (memcard_list_request). */
MemcardListItem g_memcard_lists[CARD_NUM_CHANS][MEMCARD_LIST_SIZE];
/* 0x7A380: a buffer of the file browser (allocated by its later steps; freed by memcard_browser_exit). */
static void* s_memcard_browser_buffer;
/* 0x7A388: the serial numbers of the cards the file browser listed (another card: list again). */
static u64 s_memcard_card_serials[CARD_NUM_CHANS];
/* 0x7A398: the free-space warning of the file browser was closed. */
static u8 s_memcard_space_closed;
/* 0x7A39C: per slot, the replay summaries of the browser's list entries. */
static MemcardReplaySummary s_memcard_replay_summaries[CARD_NUM_CHANS][CARD_MAX_FILE];
/* 0x7AB8C: the delete confirmation of the browser: 0 yes, 1 no. */
static u8 s_memcard_browser_confirm;
/* 0x7AB90..0x7ABBB: the file the last action of the file browser writes (memcard_browser_save_start /
 * memcard_browser_copy_start); a copy's new list entry is made from them when it ends (memcard_browser_copy_end). */
static u32 s_memcard_browser_time;        /* 0x7AB90: CARDStat.time of the action (seconds) */
static char s_memcard_browser_name[0x20]; /* 0x7AB94: the file name after the type's prefix */
static u32 s_memcard_browser_type;        /* 0x7ABB4: MEMCARD_FILE_* */
static u32 s_memcard_browser_length;      /* 0x7ABB8: bytes on the card */
/* 0x7ABBC..0x7ABCC: the automatic save (memcard_autosave_start starts it, memcard_autosave_update runs it). */
static u8 s_memcard_autosave_started; /* 0x7ABBC: the save request was made */
static u8 s_memcard_autosave_no_card; /* 0x7ABC4: the "no Memory Card in Slot A" question is shown */
static u32 s_memcard_autosave_delay;  /* 0x7ABC8: frames before the "Saving" indicator is drawn */
static u8 s_memcard_autosave_done;    /* 0x7ABCC: ended without saving (the player declined) */

/* ---- .data ------------------------------------------------------------------------------------ */

/* 0x3C1E4: frames the messages of the slots have been shown (memcard_dialog_open; restarts when
 * they change). */
static s32 s_memcard_msg_timer = 100;

/* 0x3C264 */
const char* g_memcard_mode_names[MEMMODE_NUM + 1] = {
    "MEMMODE_SAVE",          "MEMMODE_SAVE_SECTOR", "MEMMODE_LOAD",  "MEMMODE_LIST",
    "MEMMODE_LIST_AND_LOAD", "MEMMODE_DELETE",      "MEMMODE_CHECK", NULL,
};

/* 0x3C58C */
static const char* s_memcard_submode_names[MEMSUB_NUM + 1] = {
    "MEMSUB_HALT",
    "MEMSUB_ERROR",
    "MEMSUB_NOSAVE_EXIT",
    "MEMSUB_MOUNT",
    "MEMSUB_CHECK",
    "MEMSUB_FORMAT_QUERY",
    "MEMSUB_FORMAT",
    "MEMSUB_GET_SERIAL",
    "MEMSUB_DELETE_TMP",
    "MEMSUB_CHECK_FREE",
    "MEMSUB_CHECK_EXIST",
    "MEMSUB_OVERWRITE_QUERY",
    "MEMSUB_DELETE_FILE",
    "MEMSUB_CREATE_TMP",
    "MEMSUB_GET_STAT",
    "MEMSUB_SAVE_TMP",
    "MEMSUB_SET_STAT",
    "MEMSUB_DELETE_OLD",
    "MEMSUB_RENAME",
    "MEMSUB_CHECK_FREE_LAST",
    "MEMSUB_SAVE_END",
    "MEMSUB_NOLOAD_EXIT",
    "MEMSUB_FORMAT_END",
    "MEMSUB_LOAD_FILE",
    "MEMSUB_LOAD_END",
    "MEMSUB_GET_LIST",
    "MEMSUB_LIST_END",
    "MEMSUB_NOLIST_EXIT",
    "MEMSUB_DELETE_NAME",
    "MEMSUB_DELETE_END",
    "MEMSUB_NODEL_EXIT",
    "MEMSUB_NOFILE_CHECKFREE",
    "MEMSUB_NOLOAD_EXIT_NOMSG",
    "MEMSUB_GET_LIST_MIDDLE",
    "MEMSUB_CHECK_END",
    "MEMSUB_GET_LIST_NOBAR",
    "MEMSUB_SAVE_SECTOR_TMP",
    "MEMSUB_SAVE_HEADER_TMP",
    "MEMSUB_ENCODING",
    "MEMSUB_ATTRIBUTE",
    NULL,
};

/* 0x3C630 */
static MemcardModeStartFunc s_memcard_mode_start[MEMMODE_NUM + 1] = {
    memcard_mode_save_start,          memcard_mode_save_sector_start, memcard_mode_load_start,  memcard_mode_list_start,
    memcard_mode_list_and_load_start, memcard_mode_delete_start,      memcard_mode_check_start, NULL,
};

/* 0x3C650 */
MemcardSlotFunc g_memcard_mode_update[MEMMODE_NUM + 1] = {
    memcard_mode_save_update,          memcard_mode_save_sector_update,
    memcard_mode_load_update,          memcard_mode_list_update,
    memcard_mode_list_and_load_update, memcard_mode_delete_update,
    memcard_mode_check_update,         NULL,
};

/* 0x3C670 */
MemcardSlotFunc g_memcard_sub_start[MEMSUB_NUM + 1] = {
    memcard_sub_halt_start,
    memcard_sub_error_start,
    memcard_sub_nosave_exit_start,
    memcard_sub_mount_start,
    memcard_sub_check_start,
    memcard_sub_format_query_start,
    memcard_sub_format_start,
    memcard_sub_get_serial_start,
    memcard_sub_delete_tmp_start,
    memcard_sub_check_free_start,
    memcard_sub_check_exist_start,
    memcard_sub_overwrite_query_start,
    memcard_sub_delete_file_start,
    memcard_sub_create_tmp_start,
    memcard_sub_get_stat_start,
    memcard_sub_save_tmp_start,
    memcard_sub_set_stat_start,
    memcard_sub_delete_old_start,
    memcard_sub_rename_start,
    memcard_sub_check_free_last_start,
    memcard_sub_save_end_start,
    memcard_sub_noload_exit_start,
    memcard_sub_format_end_start,
    memcard_sub_load_file_start,
    memcard_sub_load_end_start,
    memcard_sub_get_list_start,
    memcard_sub_list_end_start,
    memcard_sub_nolist_exit_start,
    memcard_sub_delete_name_start,
    memcard_sub_delete_end_start,
    memcard_sub_nodel_exit_start,
    memcard_sub_nofile_checkfree_start,
    memcard_sub_noload_exit_nomsg_start,
    memcard_sub_get_list_middle_start,
    memcard_sub_check_end_start,
    memcard_sub_get_list_nobar_start,
    memcard_sub_save_sector_tmp_start,
    memcard_sub_save_header_tmp_start,
    memcard_sub_encoding_start,
    memcard_sub_attribute_start,
    NULL,
};

/* 0x3C714 */
MemcardSlotFunc g_memcard_sub_poll[MEMSUB_NUM + 1] = {
    memcard_sub_halt_poll,
    memcard_sub_error_poll,
    memcard_sub_nosave_exit_poll,
    memcard_sub_mount_poll,
    memcard_sub_check_poll,
    memcard_sub_format_query_poll,
    memcard_sub_format_poll,
    memcard_sub_get_serial_poll,
    memcard_sub_delete_tmp_poll,
    memcard_sub_check_free_poll,
    memcard_sub_check_exist_poll,
    memcard_sub_overwrite_query_poll,
    memcard_sub_delete_file_poll,
    memcard_sub_create_tmp_poll,
    memcard_sub_get_stat_poll,
    memcard_sub_save_tmp_poll,
    memcard_sub_set_stat_poll,
    memcard_sub_delete_old_poll,
    memcard_sub_rename_poll,
    memcard_sub_check_free_last_poll,
    memcard_sub_save_end_poll,
    memcard_sub_noload_exit_poll,
    memcard_sub_format_end_poll,
    memcard_sub_load_file_poll,
    memcard_sub_load_end_poll,
    memcard_sub_get_list_poll,
    memcard_sub_list_end_poll,
    memcard_sub_nolist_exit_poll,
    memcard_sub_delete_name_poll,
    memcard_sub_delete_end_poll,
    memcard_sub_nodel_exit_poll,
    memcard_sub_nofile_checkfree_poll,
    memcard_sub_noload_exit_nomsg_poll,
    memcard_sub_get_list_middle_poll,
    memcard_sub_check_end_poll,
    memcard_sub_get_list_nobar_poll,
    memcard_sub_save_sector_tmp_poll,
    memcard_sub_save_header_tmp_poll,
    memcard_sub_encoding_poll,
    memcard_sub_attribute_poll,
    NULL,
};

/* The string pool of the file (0x3C7B8 "memcard.c", 0x3C7C4 ".dat", 0x3C89C ".000", the debug
 * messages) is written as literals where it is used. */

/* 0x3B74C: the dialog texts, [message][language] (English, German, French, Spanish, Italian, Japanese;
 * the European ones other than English are placeholders in this version). Japanese is Shift-JIS with
 * the font's reading markup ("kanji[kana]"); 0x83 0x9F / 0xB2 / 0xB4 / 0xA0 are the A / Y / X / B
 * button glyphs. The strings themselves are 0x35BF4..0x3B74C. */
/* 0x35B5C, 0x35B9C, 0x35BDC: the icon files of the file browser, per language. */
static const char* const s_memcard_emblem_icons[MEMCARD_LANG_NUM] = {
    "./memcard/emb_e.bin", "./memcard/emb_e.bin", "./memcard/emb_e.bin",
    "./memcard/emb_e.bin", "./memcard/emb_e.bin", "./memcard/emb.bin",
};
static const char* const s_memcard_ghost_icons[MEMCARD_LANG_NUM] = {
    "./memcard/gho_e.bin", "./memcard/gho_e.bin", "./memcard/gho_e.bin",
    "./memcard/gho_e.bin", "./memcard/gho_e.bin", "./memcard/gho.bin",
};
static const char* const s_memcard_replay_icons[MEMCARD_LANG_NUM] = {
    "./memcard/rep_e.bin", "./memcard/rep_e.bin", "./memcard/rep_e.bin",
    "./memcard/rep_e.bin", "./memcard/rep_e.bin", "./memcard/rep.bin",
};

static const char* const s_memcard_messages[MEMCARD_MSG_NUM][MEMCARD_LANG_NUM] = {
    /* 0 */ {
        "A Memory Card is not inserted in SLOT.\nPlease properly insert a Memory Card.",
        "NOCARD GER",
        "NOCARD FRA",
        "NOCARD SPA",
        "NOCARD ITA",
        "SLOT\x82\xC9\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8C\xA9[\x82\xDD]\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]\x82\xF0\x8Am[\x82\xA9\x82\xAD]\x94" "F[\x82\xC9\x82\xF1]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 1 */ {
        "The device in SLOT is not supported.\nPlease insert a Memory Card.",
        "WRONGDEVICE GER",
        "WRONGDEVICE FRA",
        "WRONGDEVICE SPA",
        "WRONGDEVICE ITA",
        "SLOT\x82\xC9\x82\xCD\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x88\xC8[\x82\xA2]\x8AO[\x82\xAA\x82\xA2]\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x82\xB3\x82\xB3\x82\xC1\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x82\xB3\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 2 */ {
        "A fatal error has occured.\nTurn the power off and refer to the Nintendo GameCube\nhardware manual for details. ",
        "FATAL GER",
        "FATAL FRA",
        "FATAL SPA",
        "FATAL ITA",
        "\x92v[\x82\xBF]\x96\xBD[\x82\xDF\x82\xA2]\x93I[\x82\xC4\x82\xAB]\x82\xC8\x83G\x83\x89\x81[\x82\xAA\x8BN[\x82\xA8]\x82\xB1\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81" "B\n\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83p\x83\x8F\x81[\x83{\x83^\x83\x93\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\n\x93" "d[\x82\xC5\x82\xF1]\x8C\xB9[\x82\xB0\x82\xF1]\x82\xF0\x82n\x82" "e\x82" "e\x82\xC9\x82\xB5\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x8E\xE6[\x82\xC6]\x82\xE8\x88\xB5[\x82\xA0\x82\xC2\x82\xA9]\x82\xA2\x90\xE0[\x82\xB9\x82\xC2]\x96\xBE[\x82\xDF\x82\xA2]\x8F\x91[\x82\xB5\x82\xE5]\x82\xCC\n\x8Ew[\x82\xB5]\x8E\xA6[\x82\xB6]\x82\xC9\x8F][\x82\xB5\x82\xBD\x82\xAA]\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 3 */ {
        "This data version is incorrect.\nSave game data again in the Game Data menu in Options. ",
        "VERSION GER",
        "VERSION FRA",
        "VERSION SPA",
        "VERSION ITA",
        "\x83" "f\x81[\x83^\x82\xCC\x83o\x81[\x83W\x83\x87\x83\x93\x82\xAA\x88\xE1[\x82\xBF\x82\xAA]\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83I\x83v\x83V\x83\x87\x83\x93\x82\xCC\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xC5\n\x83" "f\x81[\x83^\x82\xF0\x83Z\x81[\x83u\x82\xB5\x92\xBC[\x82\xC8\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 4 */ {
        "\x83\x9F \x81" "c Continue without loading\n  \x83\xB2 \x81" "c Try again ",
        "CAPTION_LOAD_RETRY GER",
        "CAPTION_LOAD_RETRY FRA",
        "CAPTION_LOAD_RETRY SPA",
        "CAPTION_LOAD_RETRY ITA",
        "\x83\x9F\x81" "c\x83\x8D\x81[\x83h\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 5 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB2 \x81" "c Try again ",
        "CAPTION_SAVE_RETRY GER",
        "CAPTION_SAVE_RETRY FRA",
        "CAPTION_SAVE_RETRY SPA",
        "CAPTION_SAVE_RETRY ITA",
        "\x83\x9F\x81" "c\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 6 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB2 \x81" "c Try again",
        "CAPTION_LIST_RETRY GER",
        "CAPTION_LIST_RETRY FRA",
        "CAPTION_LIST_RETRY SPA",
        "CAPTION_LIST_RETRY ITA",
        "\x83\x9F\x81" "c\x83\x8A\x83X\x83g\x82\xF0\x8E\xE6[\x82\xC6]\x82\xE7\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 7 */ {
        "\x83\x9F \x81" "c Continue without erasing\n\x83\xB2 \x81" "c Try again ",
        "CAPTION_DELETE_RETRY GER",
        "CAPTION_DELETE_RETRY FRA",
        "CAPTION_DELETE_RETRY SPA",
        "CAPTION_DELETE_RETRY ITA",
        "\x83\x9F\x81" "c\x8F\xC1[\x82\xAF]\x82\xB3\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 8 */ {
        "\x83\x9F \x81" "c Continue without checking\n\x83\xB2 \x81" "c Try again ",
        "CAPTION_DELETE_RETRY GER",
        "CAPTION_DELETE_RETRY FRA",
        "CAPTION_DELETE_RETRY SPA",
        "CAPTION_DELETE_RETRY ITA",
        "\x83\x9F\x81" "c\x83`\x83" "F\x83" "b\x83N\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 9 */ {
        "\x83\x9F \x81" "c Continue without loading\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Choose Slot ",
        "CAPTION_LOAD_RETRY_CHOICE GER",
        "CAPTION_LOAD_RETRY_CHOICE FRA",
        "CAPTION_LOAD_RETRY_CHOICE SPA",
        "CAPTION_LOAD_RETRY_CHOICE ITA",
        "\x83\x9F\x81" "c\x83\x8D\x81[\x83h\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 10 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Choose Slot ",
        "CAPTION_SAVE_RETRY_CHOICE GER",
        "CAPTION_SAVE_RETRY_CHOICE FRA",
        "CAPTION_SAVE_RETRY_CHOICE SPA",
        "CAPTION_SAVE_RETRY_CHOICE ITA",
        "\x83\x9F\x81" "c\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 11 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB2 \x81" "c Try again ",
        "CAPTION_LIST_RETRY_CHOICE GER",
        "CAPTION_LIST_RETRY_CHOICE FRA",
        "CAPTION_LIST_RETRY_CHOICE SPA",
        "CAPTION_LIST_RETRY_CHOICE ITA",
        "\x83\x9F\x81" "c\x83\x8A\x83X\x83g\x82\xF0\x8E\xE6[\x82\xC6]\x82\xE7\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 12 */ {
        "\x83\x9F \x81" "c Continue without erasing\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Choose Slot ",
        "CAPTION_DELETE_RETRY_CHOICE GER",
        "CAPTION_DELETE_RETRY_CHOICE FRA",
        "CAPTION_DELETE_RETRY_CHOICE SPA",
        "CAPTION_DELETE_RETRY_CHOICE ITA",
        "\x83\x9F\x81" "c\x8F\xC1[\x82\xAF]\x82\xB3\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 13 */ {
        "\x83\x9F \x81" "c Continue without checking\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Choose Slot ",
        "CAPTION_DELETE_RETRY_CHOICE GER",
        "CAPTION_DELETE_RETRY_CHOICE FRA",
        "CAPTION_DELETE_RETRY_CHOICE SPA",
        "CAPTION_DELETE_RETRY_CHOICE ITA",
        "\x83\x9F\x81" "c\x83`\x83" "F\x83" "b\x83N\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 14 */ {
        "Please press the \x83\x9F Button. ",
        "CAPTION_A GER",
        "CAPTION_A FRA",
        "CAPTION_A SPA",
        "CAPTION_A ITA",
        "\x83\x9F\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 15 */ {
        "\x83\x9F \x81" "c Delete file",
        "CAPTION_A GER",
        "CAPTION_A FRA",
        "CAPTION_A SPA",
        "CAPTION_A ITA",
        "\x83\x9F\x81" "c\x8F\xC1[\x82\xAF]\x82\xB7",
    },
    /* 16 */ {
        "\x83\x9F \x81" "c Continue without loading\n\x83\xB4 \x81" "c Choose a Slot ",
        "CAPTION_LOAD_CHOICE GER",
        "CAPTION_LOAD_CHOICE FRA",
        "CAPTION_LOAD_CHOICE SPA",
        "CAPTION_LOAD_CHOICE ITA",
        "\x83\x9F\x81" "c\x83\x8D\x81[\x83h\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 17 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB4 \x81" "c Choose a Slot ",
        "CAPTION_SAVE_CHOICE GER",
        "CAPTION_SAVE_CHOICE FRA",
        "CAPTION_SAVE_CHOICE SPA",
        "CAPTION_SAVE_CHOICE ITA",
        "\x83\x9F\x81" "c\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 18 */ {
        "\x83\x9F \x81" "c Continue without saving",
        "CAPTION_LIST_CHOICE GER",
        "CAPTION_LIST_CHOICE FRA",
        "CAPTION_LIST_CHOICE SPA",
        "CAPTION_LIST_CHOICE ITA",
        "\x83\x9F\x81" "c\x83\x8A\x83X\x83g\x82\xF0\x8E\xE6[\x82\xC6]\x82\xE7\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9",
    },
    /* 19 */ {
        "\x83\x9F \x81" "c Continue without erasing\n\x83\xB4 \x81" "c Choose a Slot ",
        "CAPTION_DELETE_CHOICE GER",
        "CAPTION_DELETE_CHOICE FRA",
        "CAPTION_DELETE_CHOICE SPA",
        "CAPTION_DELETE_CHOICE ITA",
        "\x83\x9F\x81" "c\x82\xAF\x82\xB3\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 20 */ {
        "\x83\x9F \x81" "c Continue without checking\n\x83\xB4 \x81" "c Choose a Slot ",
        "CAPTION_DELETE_CHOICE GER",
        "CAPTION_DELETE_CHOICE FRA",
        "CAPTION_DELETE_CHOICE SPA",
        "CAPTION_DELETE_CHOICE ITA",
        "\x83\x9F\x81" "c\x83`\x83" "F\x83" "b\x83N\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB4\x81" "c\x83X\x83\x8D\x83" "b\x83g\x82\xF0\x91I[\x82\xA6\x82\xE7]\x82\xD4",
    },
    /* 21 */ {
        "\x83\x9F \x81" "c Continue without loading\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Format ",
        "CAPTION_LOAD_RETRY_FORMAT GER",
        "CAPTION_LOAD_RETRY_FORMAT FRA",
        "CAPTION_LOAD_RETRY_FORMAT SPA",
        "CAPTION_LOAD_RETRY_FORMAT ITA",
        "\x83\x9F\x81" "c\x83\x8D\x81[\x83h\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB7\x82\xE9",
    },
    /* 22 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Format ",
        "CAPTION_SAVE_RETRY_FORMAT GER",
        "CAPTION_SAVE_RETRY_FORMAT FRA",
        "CAPTION_SAVE_RETRY_FORMAT SPA",
        "CAPTION_SAVE_RETRY_FORMAT ITA",
        "\x83\x9F\x81" "c\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB7\x82\xE9",
    },
    /* 23 */ {
        "\x83\x9F \x81" "c Continue without saving\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Format ",
        "CAPTION_LIST_RETRY_FORMAT GER",
        "CAPTION_LIST_RETRY_FORMAT FRA",
        "CAPTION_LIST_RETRY_FORMAT SPA",
        "CAPTION_LIST_RETRY_FORMAT ITA",
        "\x83\x9F\x81" "c\x83\x8A\x83X\x83g\x82\xF0\x82\xC6\x82\xE7\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB7\x82\xE9",
    },
    /* 24 */ {
        "\x83\x9F \x81" "c Continue without erasing\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Format ",
        "CAPTION_DELETE_RETRY_FORMAT GER",
        "CAPTION_DELETE_RETRY_FORMAT FRA",
        "CAPTION_DELETE_RETRY_FORMAT SPA",
        "CAPTION_DELETE_RETRY_FORMAT ITA",
        "\x83\x9F\x81" "c\x82\xAF\x82\xB3\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB7\x82\xE9",
    },
    /* 25 */ {
        "\x83\x9F \x81" "c Continue without checking\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Format ",
        "CAPTION_DELETE_RETRY_FORMAT GER",
        "CAPTION_DELETE_RETRY_FORMAT FRA",
        "CAPTION_DELETE_RETRY_FORMAT SPA",
        "CAPTION_DELETE_RETRY_FORMAT ITA",
        "\x83\x9F\x81" "c\x83`\x83" "F\x83" "b\x83N\x82\xB9\x82\xB8\x82\xC9\x8FI[\x82\xA8]\x82\xED\x82\xE9\n\x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C \x83\xB4\x81" "c\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB7\x82\xE9",
    },
    /* 26 */ {
        "\x83\x9F \x81" "c Begin without saveing\n\x83\xB2 \x81" "c Try again",
        "CAPTION_SAVE_RETRY GER",
        "CAPTION_SAVE_RETRY FRA",
        "CAPTION_SAVE_RETRY SPA",
        "CAPTION_SAVE_RETRY ITA",
        "\x83\x9F\x81" "c\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x8En[\x82\xCD\x82\xB6]\x82\xDF\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C",
    },
    /* 27 */ {
        "\x83\x9F \x81" "c Begin without saving\n\x83\xB2 \x81" "c Try again\n\x83\xB4 \x81" "c Reset and access system Memory Card screen",
        "CAPTION_SAVE_RETRY GER",
        "CAPTION_SAVE_RETRY FRA",
        "CAPTION_SAVE_RETRY SPA",
        "CAPTION_SAVE_RETRY ITA",
        "\x83\x9F\x81" "c\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x8En[\x82\xCD\x82\xB6]\x82\xDF\x82\xE9 \x83\xB2\x81" "c\x83\x8A\x83g\x83\x89\x83" "C\n\x83\xB4\x81" "c\x83\x8A\x83Z\x83" "b\x83g\x82\xB5\x82\xC4\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xD6",
    },
    /* 28 */ {
        "Choose the Slot with the Memory Card inserted. ",
        "CHOICE_SLOT GER",
        "CHOICE_SLOT FRA",
        "CHOICE_SLOT SPA",
        "CHOICE_SLOT ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x82\xB3\x82\xB5\x82\xBD\x83X\x83\x8D\x83" "b\x83g\x82\xF0\n\x91I[\x82\xA6\x82\xE7]\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 29 */ {
        "Use  \x83\xAD or \x83\xB5to select.\nPress the \x83\x9F Button to confirm and the \x83\xA0 Button cancel. ",
        "CAPTION_CHOICE GER",
        "CAPTION_CHOICE FRA",
        "CAPTION_CHOICE SPA",
        "CAPTION_CHOICE ITA",
        "\x83\xAD\x82\xA9\x83\xB5\x82\xC5\x91I[\x82\xA6\x82\xE7]\x82\xF1\x82\xC5\x81" "A\x83\x9F\x82\xC5\x8C\x88[\x82\xAB]\x82\xDF\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n\x83\xA0\x82\xC5\x83L\x83\x83\x83\x93\x83Z\x83\x8B\x82\xB5\x82\xDC\x82\xB7\x81" "B",
    },
    /* 30 */ {
        "The FILE Data save to the Memory Card\nin SLOT has been cancelled.",
        "NOSAVE_EXIT GER",
        "NOSAVE_EXIT FRA",
        "NOSAVE_EXIT SPA",
        "NOSAVE_EXIT ITA",
        "FILE\x83" "f\x81[\x83^\x82\xCC\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xD6\x82\xCC\x83Z\x81[\x83u\x82\xF0\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x8E~[\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 31 */ {
        "The Memory Card in SLOT\nis damaged and cannot be used.",
        "WRONG_SECTOR GER",
        "WRONG_SECTOR FRA",
        "WRONG_SECTOR SPA",
        "WRONG_SECTOR ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\n\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82\xA4]\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 32 */ {
        "The Memory Card in SLOT\nis damaged and cannot be used.",
        "WRONG_CARD GER",
        "WRONG_CARD FRA",
        "WRONG_CARD SPA",
        "WRONG_CARD ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\n\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82\xA4]\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 33 */ {
        "The Memory Card in SLOT\nis corrupted and must be formatted.\nOK to format the Memory Card now?",
        "ENCODING GER",
        "ENCODING FRA",
        "ENCODING SPA",
        "ENCODING ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg[\x82\xC2\x82\xA9]\x82\xA6\x82\xDC\x82\xB9\x82\xF1\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x93\xFC[\x82\xA2]\x82\xEA\x92\xBC[\x82\xC8\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 34 */ {
        "The Memory Card in SLOT\nis corrupted and must be formatted.",
        "ENCODING GER",
        "ENCODING FRA",
        "ENCODING SPA",
        "ENCODING ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg[\x82\xC2\x82\xA9]\x82\xA6\x82\xDC\x82\xB9\x82\xF1\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x93\xFC[\x82\xA2]\x82\xEA\x92\xBC[\x82\xC8\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 35 */ {
        "The Memory Card in SLOT\nis corrupted and must be formatted.\nOK to format the Memory Card now?",
        "FORMAT_QUERY GER",
        "FORMAT_QUERY FRA",
        "FORMAT_QUERY SPA",
        "FORMAT_QUERY ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x83" "f\x81[\x83^\x82\xAA\n\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xAA\x95K\x97v\x82\xC5\x82\xB7\x81" "B\n\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H",
    },
    /* 36 */ {
        "OK to format the\nMemory Card in SLOT?",
        "FORMAT_QUERY2 GER",
        "FORMAT_QUERY2 FRA",
        "FORMAT_QUERY2 SPA",
        "FORMAT_QUERY2 ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\n\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H",
    },
    /* 37 */ {
        "Slot A",
        "SLOT_A GER",
        "SLOT_A FRA",
        "SLOT_A SPA",
        "SLOT_A ITA",
        "\x83X\x83\x8D\x83" "b\x83g\x82`",
    },
    /* 38 */ {
        "Slot B",
        "SLOT_B GER",
        "SLOT_B FRA",
        "SLOT_B SPA",
        "SLOT_B ITA",
        "\x83X\x83\x8D\x83" "b\x83g\x82" "a",
    },
    /* 39 */ {
        "YES",
        "HAI GER",
        "HAI FRA",
        "HAI SPA",
        "HAI ITA",
        "\x82\xCD\x82\xA2",
    },
    /* 40 */ {
        "NO",
        "IIE GER",
        "IIE FRA",
        "IIE SPA",
        "IIE ITA",
        "\x82\xA2\x82\xA2\x82\xA6",
    },
    /* 41 */ {
        "Formatting of the Memory Card in SLOT\nhas been cancelled.",
        "FORMAT_CANCEL GER",
        "FORMAT_CANCEL FRA",
        "FORMAT_CANCEL SPA",
        "FORMAT_CANCEL ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\n\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xF0\x92\x86[\x82\xBF\x82\xE3]\x8E~[\x82\xA4\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 42 */ {
        "The Memory Card in SLOT does not have\nenough free space. F-ZERO GX requires the\nfollowing to save its different types of data:\n(To manage files on the Memory Card,\nplease go to the Nintendo GameCube\nMemory Card management screen.)\nGame Data: 1 File and 4 Blocks\nGarage Data: 1 File and 18 Blocks\nGhost Data: 1 File and 3 Blocks\nEmblem Data: 1 File and 3 Blocks\nReplay Data: 1 File and 3\x81`13 Blocks",
        "NOENT GER",
        "NOENT FRA",
        "NOENT SPA",
        "NOENT ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81" "A\n\x83t\x83@\x83" "C\x83\x8B\x90\x94[\x82\xB7\x82\xA4]\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89z[\x82\xB1]\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81" "B\nF-ZERO GX\x82\xCC\x8A" "e[\x82\xA9\x82\xAD]\x83t\x83@\x83" "C\x83\x8B\x82\xF0\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD[\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x88\xC8[\x82\xA2]\x89\xBA[\x82\xA9]\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x95K[\x82\xD0\x82\xC2]\x97v[\x82\xE6\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n(\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xC5\x8Ds[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n  \x83Q\x81[\x83\x80\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82S\x83u\x83\x8D\x83" "b\x83N\n \x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82P\x82W\x83u\x83\x8D\x83" "b\x83N\n \x83S\x81[\x83X\x83g\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82R\x83u\x83\x8D\x83" "b\x83N\n\x83G\x83\x93\x83u\x83\x8C\x83\x80\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82R\x83u\x83\x8D\x83" "b\x83N\n  \x83\x8A\x83v\x83\x8C\x83" "C\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82R\x81`\x82P\x82R\x83u\x83\x8D\x83" "b\x83N\n",
    },
    /* 43 */ {
        "There is not enough free space on the\nMemory Card in SLOT. To save FILE Data,\nyou need at least 1 file and REQUIRED blocks.\n(To manage files on the Memory Card,\nplease go to the Nintendo GameCube\nMemory Card management screen.)",
        "NOENT GER",
        "NOENT FRA",
        "NOENT SPA",
        "NOENT ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81" "A\n\x83t\x83@\x83" "C\x83\x8B\x90\x94[\x82\xB7\x82\xA4]\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89z[\x82\xB1]\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81" "B\nFILE\x83" "f\x81[\x83^\x82\xF0\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD[\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x83t\x83@\x83" "C\x83\x8B" "1\x82\xC2\x82\xC6REQUIRED\x83u\x83\x8D\x83" "b\x83N\x95K[\x82\xD0\x82\xC2]\x97v[\x82\xE6\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n(\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xC5\x8Ds[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n",
    },
    /* 44 */ {
        "The Memory Card in SLOT does not have\nenough free space. F-ZERO GX requires the\nfollowing to save its different types of data:\n(To manage files on the Memory Card,\nplease go to the Nintendo GameCube\nMemory Card management screen.)\nGame Data: 1 File and 4 Blocks\nGarage Data: 1 File and 18 Blocks\nGhost Data: 1 File and 3 Blocks\nEmblem Data: 1 File and 3 Blocks\nReplay Data: 1 File and 3\x81`13 Blocks",
        "INSSPACE GER",
        "INSSPACE FRA",
        "INSSPACE SPA",
        "INSSPACE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81" "A\n\x83t\x83@\x83" "C\x83\x8B\x90\x94[\x82\xB7\x82\xA4]\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89z[\x82\xB1]\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81" "B\nF-ZERO GX\x82\xCC\x8A" "e[\x82\xA9\x82\xAD]\x83t\x83@\x83" "C\x83\x8B\x82\xF0\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD[\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x88\xC8[\x82\xA2]\x89\xBA[\x82\xA9]\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x95K[\x82\xD0\x82\xC2]\x97v[\x82\xE6\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n(\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xC5\x8Ds[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n  \x83Q\x81[\x83\x80\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82S\x83u\x83\x8D\x83" "b\x83N\n \x83K\x83\x8C\x81[\x83W\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82P\x82W\x83u\x83\x8D\x83" "b\x83N\n \x83S\x81[\x83X\x83g\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82R\x83u\x83\x8D\x83" "b\x83N\n\x83G\x83\x93\x83u\x83\x8C\x83\x80\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82R\x83u\x83\x8D\x83" "b\x83N\n  \x83\x8A\x83v\x83\x8C\x83" "C\x83" "f\x81[\x83^:\x83t\x83@\x83" "C\x83\x8B\x82P\x82\xC2\x82\xC6\x82R\x81`\x82P\x82R\x83u\x83\x8D\x83" "b\x83N\n",
    },
    /* 45 */ {
        "The Memory Card in SLOT does not\nhave enough free space. At least 1 file\nand REQUIRED blocks are needed to save\nFILE Data. (To manage files on the Memory\nCard, please go to the Nintendo GameCube\nMemory Card management screen.)",
        "INSSPACE_REPLAY GER",
        "INSSPACE_REPLAY FRA",
        "INSSPACE_REPLAY SPA",
        "INSSPACE_REPLAY ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81" "A\n\x83t\x83@\x83" "C\x83\x8B\x90\x94[\x82\xB7\x82\xA4]\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89z[\x82\xB1]\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81" "B\nFILE\x83" "f\x81[\x83^\x82\xF0\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xC9\x82\xCD\n\x8F\xAD[\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x83t\x83@\x83" "C\x83\x8B" "1\x82\xC2\x82\xC6REQUIRED\x83u\x83\x8D\x83" "b\x83N\x95K[\x82\xD0\x82\xC2]\x97v[\x82\xE6\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n(\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xC5\x8Ds[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n",
    },
    /* 46 */ {
        "There is already FILE Data\non the Memory Card in SLOT.\nOK to save over this data?",
        "OVERWRITE_QUERY GER",
        "OVERWRITE_QUERY FRA",
        "OVERWRITE_QUERY SPA",
        "OVERWRITE_QUERY ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\n\x82\xB7\x82\xC5\x82\xC9" "FILE\x83" "f\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB7\x81" "B\n\x8F\xE3[\x82\xA4\x82\xED]\x8F\x91[\x82\xAA]\x82\xAB\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H",
    },
    /* 47 */ {
        "The FILE Data overwrite\nwas canceled.",
        "OVERWRITE_CANCEL GER",
        "OVERWRITE_CANCEL FRA",
        "OVERWRITE_CANCEL SPA",
        "OVERWRITE_CANCEL ITA",
        "FILE\x83" "f\x81[\x83^\x82\xCC\n\x8F\xE3[\x82\xA4\x82\xED]\x8F\x91[\x82\xAA]\x82\xAB\x82\xF0\x92\x86[\x82\xBF\x82\xE3]\x8E~[\x82\xA4\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 48 */ {
        "FILE Data was saved to\nthe Memory Card in SLOT. ",
        "SAVE_END GER",
        "SAVE_END FRA",
        "SAVE_END SPA",
        "SAVE_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xD6\nFILE\x83" "f\x81[\x83^\x82\xCC\x83Z\x81[\x83u\x82\xAA\x8FI[\x82\xA8]\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 49 */ {
        "Free blocks in SLOT:",
        "REMAIN_BLOCKS GER",
        "REMAIN_BLOCKS FRA",
        "REMAIN_BLOCKS SPA",
        "REMAIN_BLOCKS ITA",
        "SLOT\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x83u\x83\x8D\x83" "b\x83N\x81" "F",
    },
    /* 50 */ {
        "Blocks:",
        "BLOCKS GER",
        "BLOCKS FRA",
        "BLOCKS SPA",
        "BLOCKS ITA",
        "\x83u\x83\x8D\x83" "b\x83N\x81" "F",
    },
    /* 51 */ {
        "Loading FILE Data from\nthe Memory Card was cancelled. ",
        "NOLOAD_EXIT GER",
        "NOLOAD_EXIT FRA",
        "NOLOAD_EXIT SPA",
        "NOLOAD_EXIT ITA",
        "FILE\x83" "f\x81[\x83^\x82\xCC\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xA9\x82\xE7\x82\xCC\x83\x8D\x81[\x83h\x82\xF0\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x8E~[\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 52 */ {
        "The Memory Card in SLOT has been formatted.",
        "FORMAT_END GER",
        "FORMAT_END FRA",
        "FORMAT_END SPA",
        "FORMAT_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\n\x83t\x83H\x81[\x83}\x83" "b\x83g\x82\xAA\x8FI[\x82\xA8]\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 53 */ {
        "The FILE Data has been loaded\nfrom the Memory Card in SLOT. ",
        "LOAD_END GER",
        "LOAD_END FRA",
        "LOAD_END SPA",
        "LOAD_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xA9\x82\xE7\x82\xCC\nFILE\x83" "f\x81[\x83^\x82\xCC\x83\x8D\x81[\x83h\x82\xAA\x8FI[\x82\xA8]\x82\xED\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 54 */ {
        "The F-ZERO GX FILE Data on\nthe Memory Card in SLOT\nis corrupted and must be deleted.",
        "DATA_BROKEN GER",
        "DATA_BROKEN FRA",
        "DATA_BROKEN SPA",
        "DATA_BROKEN ITA",
        "FILE\x83" "f\x81[\x83^\x82\xAA\x82\xB1\x82\xED\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83t\x83@\x83" "C\x83\x8B\x82\xF0\x8F\xC1[\x82\xB5\x82\xE5\x82\xA4]\x8B\x8E[ \x82\xAB\x82\xE5]\x82\xB5\x82\xDC\x82\xB7\x81" "B",
    },
    /* 55 */ {
        "The Memory Card in SLOT was removed.\nMemory Card access was stopped. ",
        "DETACH GER",
        "DETACH FRA",
        "DETACH SPA",
        "DETACH ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x94\xB2[\x82\xCA]\x82\xA9\x82\xEA\x82\xDC\x82\xB5\x82\xBD\x81" "B\n\x8D\xEC[\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82\xA4]\x82\xF0\x92\x86[\x82\xBF\x82\xE3]\x8E~[\x82\xA4\x82\xB5]\x82\xB5\x82\xDC\x82\xB7\x81" "B",
    },
    /* 56 */ {
        "There is no FILE Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\nFILE\x83" "f\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 57 */ {
        "There is no Replay Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\nFILE\x83" "f\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 58 */ {
        "There is no Ghost Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\nFILE\x83" "f\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 59 */ {
        "There is no Emblem Data on\nthe Memory Card in SLOT. ",
        "NOFILE GER",
        "NOFILE FRA",
        "NOFILE SPA",
        "NOFILE ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\nFILE\x83" "f\x81[\x83^\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 60 */ {
        "Unable to get the data list\non the Memory Card in SLOT. ",
        "NOLIST_EXIT GER",
        "NOLIST_EXIT FRA",
        "NOLIST_EXIT SPA",
        "NOLIST_EXIT ITA",
        "SLOT\x82\xCC\x83" "f\x81[\x83^\x83\x8A\x83X\x83g\x82\xAA\n\x82\xC6\x82\xEA\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B",
    },
    /* 61 */ {
        "There is no data on\nthe Memory Card in SLOT. ",
        "LIST_NO_EXIST GER",
        "LIST_NO_EXIST FRA",
        "LIST_NO_EXIST SPA",
        "LIST_NO_EXIST ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\n\x83" "f\x81[\x83^\x82\xAA" "1\x82\xC2\x82\xE0\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B",
    },
    /* 62 */ {
        "The data list on the Memory Card\nin SLOT has been loaded.",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\n\x83" "f\x81[\x83^\x83\x8A\x83X\x83g\x82\xF0\x93\xC7[\x82\xE6]\x82\xDD\x82\xB1\x82\xDD\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 63 */ {
        "Done checking the Memory Card in SLOT.",
        "CHECK_END GER",
        "CHECK_END FRA",
        "CHECK_END SPA",
        "CHECK_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\n\x83`\x83" "F\x83" "b\x83N\x82\xAA[\x82\xB5]\x8FI[\x82\xE3\x82\xA4]\x97\xB9[\x82\xE8\x82\xE5]\x82\xB5[\x82\xA4]\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 64 */ {
        "FILE Data deletion on the Memory Card\nin SLOT was cancelled.",
        "NODEL_EXIT GER",
        "NODEL_EXIT FRA",
        "NODEL_EXIT SPA",
        "NODEL_EXIT ITA",
        "SLOT\x82\xCC" "FILE\x83" "f\x81[\x83^\x82\xCC\x8D\xED[\x82\xB3\x82\xAD]\x8F\x9C[\x82\xB6\x82\xE5]\x82\xF0\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x8E~[\x82\xB5]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 65 */ {
        "1 FILE Data was erased from the Memory Card in SLOT.",
        "DELETE_END GER",
        "DELETE_END FRA",
        "DELETE_END SPA",
        "DELETE_END ITA",
        "SLOT\x82\xCC" "FILE\x83" "f\x81[\x83^\x82\xF0\x82P\x82\xC2\x8F\xC1[\x82\xAF]\x82\xB5\x82\xDC\x82\xB5\x82\xBD\x81" "B",
    },
    /* 66 */ {
        "NOW FORMATTING",
        "FORMAT_NOW GER",
        "FORMAT_NOW FRA",
        "FORMAT_NOW SPA",
        "FORMAT_NOW ITA",
        "NOW FORMATTING",
    },
    /* 67 */ {
        "NOW SAVING",
        "SAVE_NOW GER",
        "SAVE_NOW FRA",
        "SAVE_NOW SPA",
        "SAVE_NOW ITA",
        "NOW SAVING",
    },
    /* 68 */ {
        "NOW MAKING LIST",
        "LIST_NOW GER",
        "LIST_NOW FRA",
        "LIST_NOW SPA",
        "LIST_NOW ITA",
        "NOW MAKING LIST",
    },
    /* 69 */ {
        "NOW CHECKING",
        "LIST_NOW GER",
        "LIST_NOW FRA",
        "LIST_NOW SPA",
        "LIST_NOW ITA",
        "NOW CHECKING",
    },
    /* 70 */ {
        "Accessing the Memory Card in SLOT.\nDo not touch the Memory Card or POWER Button.",
        "ACCESS GER",
        "ACCESS FRA",
        "ACCESS SPA",
        "ACCESS ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83" "A\x83N\x83Z\x83X\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xE2\x93" "d[\x82\xC5\x82\xF1]\x8C\xB9[\x82\xB0\x82\xF1]\x82\xC9\x90G[\x82\xB3\x82\xED]\x82\xE7\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n",
    },
    /* 71 */ {
        "Accessing the Memory Card in SLOT.\nDo not touch the Memory Card or POWER Button.",
        "ACCESS GER",
        "ACCESS FRA",
        "ACCESS SPA",
        "ACCESS ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83" "A\x83N\x83Z\x83X\x92\x86[\x82\xBF\x82\xE3\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xE2\x93" "d[\x82\xC5\x82\xF1]\x8C\xB9[\x82\xB0\x82\xF1]\x82\xC9\x90G[\x82\xB3\x82\xED]\x82\xE7\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n",
    },
    /* 72 */ {
        "OK to save FILE to the Memory Card in SLOT?",
        "SAVE_QUERY GER",
        "SAVE_QUERY FRA",
        "SAVE_QUERY SPA",
        "SAVE_QUERY ITA",
        "SLOT\x82\xC9" "FILE\x82\xF0\x83Z\x81[\x83u\x82\xB5\x82\xC4\x82\xE0\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H",
    },
    /* 73 */ {
        "If you start now,\nyou will not be able to save.",
        "CANNOT_SAVE GER",
        "CANNOT_SAVE FRA",
        "CANNOT_SAVE SPA",
        "CANNOT_SAVE ITA",
        "\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x8En[\x82\xCD\x82\xB6]\x82\xDF\x82\xBD\x8F\xEA[\x82\xCE]\x8D\x87[\x82\xA0\x82\xA2]\n\x83Z\x81[\x83u\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1",
    },
    /* 74 */ {
        "There are no Memory Cards inserted properly.\nPlease check connections or insert a Memory Card.\nIf you start now, you will not be able to save the game.",
        "CANNOT_SAVE_NOCARD GER",
        "CANNOT_SAVE_NOCARD FRA",
        "CANNOT_SAVE_NOCARD SPA",
        "CANNOT_SAVE_NOCARD ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8C\xA9[\x82\xDD]\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B\n\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]\x82\xF0\x8Am[\x82\xA9\x82\xAD]\x94" "F[\x82\xC9\x82\xF1]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x8En[\x82\xCD\x82\xB6]\x82\xDF\x82\xBD\x8F\xEA[\x82\xCE]\x8D\x87[\x82\xA0\x82\xA2]\n\x83Z\x81[\x83u\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1",
    },
    /* 75 */ {
        "The device in SLOT is not supported.\nPlease insert a Memory Card.",
        "CANNOT_SAVE_NOCARD GER",
        "CANNOT_SAVE_NOCARD FRA",
        "CANNOT_SAVE_NOCARD SPA",
        "CANNOT_SAVE_NOCARD ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x88\xC8\x8AO\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x8C\xA9[\x82\xDD]\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x82\xB3\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 76 */ {
        "Either Game Data was not loaded\nor the original Memory Card,\nfrom which the Game data was loaded,\nhas been removed.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xAA\x83\x8D\x81[\x83h\x82\xB3\x82\xEA\x82\xC4\x82\xA2\x82\xC8\x82\xA2\x82\xA9\n\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xF0\x83\x8D\x81[\x83h\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\n\x82\xC5\x82\xCD\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B(\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xCC\x83Z\x81[\x83u\x81" "A\n\x83\x8D\x81[\x83h\x82\xCD\x81" "A\x83I\x83v\x83V\x83\x87\x83\x93\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\n\x83\x81\x83j\x83\x85\x81[\x82\xA9\x82\xE7\x89\xC2[\x82\xA9]\x94\\[\x82\xCC\x82\xA4]\x82\xC5\x82\xB7\x81" "B)",
    },
    /* 77 */ {
        "Either Game Data was not loaded\nor the original Memory Card,\nfrom which the Game data was loaded,\n has been removed.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xAA\x83\x8D\x81[\x83h\x82\xB3\x82\xEA\x82\xC4\x82\xA2\x82\xC8\x82\xA2\x82\xA9\n\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xF0\x83\x8D\x81[\x83h\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\n\x82\xC5\x82\xCD\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 78 */ {
        "Data",
        "File GER",
        "File FRA",
        "File SPA",
        "File ITA",
        "\x83" "f\x81[\x83^",
    },
    /* 79 */ {
        "Game",
        "System GER",
        "System FRA",
        "System SPA",
        "System ITA",
        "\x83Q\x81[\x83\x80",
    },
    /* 80 */ {
        "Debug",
        "Debug GER",
        "Debug FRA",
        "Debug SPA",
        "Debug ITA",
        "\x83" "f\x83o\x83" "b\x83O",
    },
    /* 81 */ {
        "Replay",
        "Replay GER",
        "Replay FRA",
        "Replay SPA",
        "Replay ITA",
        "\x83\x8A\x83v\x83\x8C\x83" "C",
    },
    /* 82 */ {
        "Emblem",
        "Emblem GER",
        "Emblem FRA",
        "Emblem SPA",
        "Emblem ITA",
        "\x83G\x83\x93\x83u\x83\x8C\x83\x80",
    },
    /* 83 */ {
        "Ghost",
        "Ghost GER",
        "Ghost FRA",
        "Ghost SPA",
        "Ghost ITA",
        "\x83S\x81[\x83X\x83g",
    },
    /* 84 */ {
        "Garage",
        "Custom GER",
        "Custom FRA",
        "Custom SPA",
        "Custom ITA",
        "\x83K\x83\x8C\x81[\x83W",
    },
    /* 85 */ {
        "Game",
        "Game GER",
        "Game FRA",
        "Game SPA",
        "Game ITA",
        "\x83Q\x81[\x83\x80",
    },
    /* 86 */ {
        "There is not enough free space on the Memory Card\nin %s to save all types of new files.\nExisting F-ZERO GX files may be erased or overwritten.\n(To manage files on the Memory Card, please go to\nthe Memory Card management screen.) In order to save\na new file, the following number of free files\nand blocks must be available:",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x82\xA2\x82\xAD\x82\xC2\x82\xA9\x82\xCC\x83" "f\x81[\x83^\x82\xCD\x83Z\x81[\x83u\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B\n%s\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e\x97\xCA\x82\xAA\x82\xC8\x82\xA2\x82\xA9\x81" "A\n\x83t\x83@\x83" "C\x83\x8B\x90\x94[\x82\xB7\x82\xA4]\x82\xCC\x90\xA7[\x82\xB9\x82\xA2]\x8C\xC0[\x82\xB0\x82\xF1]\x82\xF0\x89z[\x82\xB1]\x82\xA6\x82\xC4\x82\xB5\x82\xDC\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83Z\x81[\x83u\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x8F\xAD[\x82\xB7\x82\xAD]\x82\xC8\x82\xAD\x82\xC6\x82\xE0\x88\xC8[\x82\xA2]\x89\xBA[\x82\xA9]\x82\xCC\x8B\xF3[\x82\xA0]\x82\xAB\x97" "e[\x82\xE6\x82\xA4 ]\x97\xCA[\x82\xE8\x82\xE5\x82\xA4]\x82\xAA\x95K[\x82\xD0\x82\xC2]\x97v[\x82\xE6\x82\xA4]\x82\xC5\x82\xB7\x81" "B\n(\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82\xC5\x8Ds[\x82\xA8\x82\xB1]\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)\n",
    },
    /* 87 */ {
        "/bcffa0a0/1/bcffffff/ File and /bcffa0a0/        /bcffffff/ Blocks",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83t\x83@\x83" "C\x83\x8B/bcffa0a0/1/bcffffff/\x82\xC2 \x82\xC6/bcffa0a0/%4d/bcffffff/\x83u\x83\x8D\x83" "b\x83N",
    },
    /* 88 */ {
        "/bcffa0a0/1/bcffffff/ File and /bcffa0a0/\x82R\x81`%2d/bcffffff/ Blocks",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83t\x83@\x83" "C\x83\x8B/bcffa0a0/1/bcffffff/\x82\xC2 \x82\xC6/bcffa0a0/\x82R\x81`%2d/bcffffff/\x83u\x83\x8D\x83" "b\x83N",
    },
    /* 89 */ {
        "No Memory Card in SLOT.\nPlease insert a Memory Card.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x8C\xA9[\x82\xDD]\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x81" "B\n\x90\xDA[\x82\xB9\x82\xC2]\x91\xB1[\x82\xBC\x82\xAD]\x82\xF0\x8Am[\x82\xA9\x82\xAD]\x94" "F[\x82\xC9\x82\xF1]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 90 */ {
        "SAVE",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83Z\x81[\x83u",
    },
    /* 91 */ {
        "LOAD",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x8D\x81[\x83h",
    },
    /* 92 */ {
        "COPY",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83R\x83s\x81[",
    },
    /* 93 */ {
        "ERASE",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x82\xAF \x82\xB7",
    },
    /* 94 */ {
        "This Memory Card cannot be used.\nPlease remove it. ",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x82\xB1\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCD\x8Eg[\x82\xB5]\x97p[\x82\xE6\x82\xA4]\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\x94\xB2[\x82\xCA]\x82\xA2\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 95 */ {
        "Accessing the Memory Card in Slot A. Do not touch the Memory Card or POWER Button.",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x83" "A\x83N\x83Z\x83X\x92\x86\x82\xC5\x82\xB7\x81" "B\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xE2\x93" "d\x8C\xB9\x82\xC9\x90G\x82\xE7\x82\xC8\x82\xA2\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 96 */ {
        "Saving",
        "GER",
        "FRA",
        "SPA",
        "ITA",
        "\x83Z\x81[\x83u\x92\x86",
    },
    /* 97 */ {
        "Some F-ZERO GX files on\nthe Memory Card in SLOT are corrupted.\n",
        "LIST_NO_EXIST GER",
        "LIST_NO_EXIST FRA",
        "LIST_NO_EXIST SPA",
        "LIST_NO_EXIST ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xC9\x82\xCD\n\x83" "f\x81[\x83^\x82\xAA" "1\x82\xC2\x82\xE0\x82\xA0\x82\xE8\x82\xDC\x82\xB9\x82\xF1\x82\xC5\x82\xB5\x82\xBD\x81" "B\n(\x82\xB1\x82\xED\x82\xEA\x82\xBD\x83" "f\x81[\x83^\x82\xAA\x91\xB6[\x82\xBB\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6\x96\xCA\x82\xC5\x82\xA8\x82\xB1\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)",
    },
    /* 98 */ {
        "The data list on the Memory Card in SLOT\nhas been read. (Some F-ZERO GX files on\nthe Memory Card in SLOT are corrupted.)",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "SLOT\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\n\x83" "f\x81[\x83^\x83\x8A\x83X\x83g\x82\xF0\x93\xC7[\x82\xE6]\x82\xDD\x82\xB1\x82\xDD\x82\xDC\x82\xB5\x82\xBD\x81" "B\n(\x82\xB1\x82\xED\x82\xEA\x82\xBD\x83" "f\x81[\x83^\x82\xAA\x91\xB6[\x82\xBB\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xB5\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xCC\x93\xE0[\x82\xC8\x82\xA2]\x97" "e[\x82\xE6\x82\xA4]\x82\xF0\x90\xAE[\x82\xB9\x82\xA2]\x97\x9D[\x82\xE8]\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x81" "A\n\x96{[\x82\xD9\x82\xF1]\x91\xCC[\x82\xBD\x82\xA2]\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x89\xE6\x96\xCA\x82\xC5\x82\xA8\x82\xB1\x82\xC8\x82\xC1\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2)",
    },
    /* 99 */ {
        "Some F-ZERO GX files on\nthe Memory Card in SLOT are corrupted.\nPlease go to Options to manage the Memory Card.",
        "LIST_NO_EXIST GER",
        "LIST_NO_EXIST FRA",
        "LIST_NO_EXIST SPA",
        "LIST_NO_EXIST ITA",
        "",
    },
    /* 100 */ {
        "The data list on the Memory Card in SLOT\nhas been read. (Some F-ZERO GX files on\nthe Memory Card in SLOT are corrupted.\nPlease go to Options manage the Memory Card.)",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "",
    },
    /* 101 */ {
        "No Memory Card found in Slot A. Please re-insert the\noriginal Memory Card from which the Game data was loaded.\n\x83\x9F Button \x81" "c Retry\n\x83\xA0 Button \x81" "c Continue without saving",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x83X\x83\x8D\x83" "b\x83g\x82`\x82\xCC\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xAA\x94\xB2[\x82\xCA]\x82\xA9\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81" "B\n\x83Q\x81[\x83\x80\x83" "f\x81[\x83^\x82\xF0\x83\x8D\x81[\x83h\x82\xB5\x82\xBD\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x82\xF0\n\x83X\x83\x8D\x83" "b\x83g\x82`\x82\xC9\x82\xB3\x82\xB5\x82\xC4\x83\x9F\x83{\x83^\x83\x93\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B\n\x83L\x83\x83\x83\x93\x83Z\x83\x8B\x82\xB7\x82\xE9\x82\xC9\x82\xCD\x83\xA0\x82\xF0\x89\x9F[\x82\xA8]\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81" "B",
    },
    /* 102 */ {
        "Are you sure you\nwant to delete this?",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x96{[\x82\xD9\x82\xF1]\x93\x96[\x82\xC6\x82\xA4]\x82\xC9\x8F\xC1[\x82\xAF]\x82\xB5\x82\xC4\x82\xE0\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?",
    },
    /* 103 */ {
        "The device in SLOT is not a Memory Card.\nPlease insert a Memory Card.",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x83\x81\x83\x82\x83\x8A\x81[\x83J\x81[\x83h\x88\xC8\x8AO\x82\xCC\x82\xE0\x82\xCC\x82\xAA\x8C\xA9[\x82\xDD]\x82\xC2\x82\xA9\x82\xE8\x82\xDC\x82\xB5\x82\xBD\x81" "B\n\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x8D\xEC[\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82\xA4]\x82\xAA\x95\xDB[\x82\xD9]\x91\xB6[\x82\xBC\x82\xF1]\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 104 */ {
        "Created Emblems cannot be\nsaved to this Memory Card.",
        "LIST_END GER",
        "LIST_END FRA",
        "LIST_END SPA",
        "LIST_END ITA",
        "\x82\xB1\x82\xCC\x82\xDC\x82\xDC\x82\xC5\x82\xCD\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xCC\x8D\xEC[\x82\xB3\x82\xAC]\x8B\xC6[\x82\xE5\x82\xA4]\x82\xAA\x95\xDB[\x82\xD9]\x91\xB6[\x82\xBC\x82\xF1]\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 105 */ {
        "The FILE Data exists in SLOT. \nOverwrite?",
        "OVERWRITE_QUERY GER",
        "OVERWRITE_QUERY FRA",
        "OVERWRITE_QUERY SPA",
        "OVERWRITE_QUERY ITA",
        "    \x8F\xE3[\x82\xA4\x82\xED]\x8F\x91[\x82\xAA]\x82\xAB\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9\x81H    ",
    },
    /* 106 */ {
        "Create a New File",
        "NEW_CREATE GER",
        "NEW_CREATE FRA",
        "NEW_CREATE SPA",
        "NEW_CREATE ITA",
        "\x90V\x8BK\x8D\xEC\x90\xAC",
    },
    /* 107 */ {
        "Create a new file.",
        "NEW_CREATE_DO GER",
        "NEW_CREATE_DO FRA",
        "NEW_CREATE_DO SPA",
        "NEW_CREATE_DO ITA",
        "\x90V\x8BK\x82\xC9\x83t\x83@\x83" "C\x83\x8B\x82\xF0\x8D\xEC\x90\xAC\x82\xB5\x82\xDC\x82\xB7\x81" "B",
    },
    /* 108 */ {
        "Cannot create a new file.",
        "NEW_CREATE_DONT GER",
        "NEW_CREATE_DONT FRA",
        "NEW_CREATE_DONT SPA",
        "NEW_CREATE_DONT ITA",
        "\x90V\x8BK\x82\xC9\x83t\x83@\x83" "C\x83\x8B\x82\xF0\x8D\xEC\x90\xAC\x82\xC5\x82\xAB\x82\xDC\x82\xB9\x82\xF1\x81" "B",
    },
    /* 109 */ {
        "%d block(s) of space available.",
        "FREE_SPACE GER",
        "FREE_SPACE FRA",
        "FREE_SPACE SPA",
        "FREE_SPACE ITA",
        "\x8B\xF3\x82\xAB\x97" "e\x97\xCA %d\x83u\x83\x8D\x83" "b\x83N",
    },
    /* 110 */ {
        "%d block(s) needed. (%d free block(s) available)",
        "FREE_NEED_SPACE GER",
        "FREE_NEED_SPACE FRA",
        "FREE_NEED_SPACE SPA",
        "FREE_NEED_SPACE ITA",
        "%d\x83u\x83\x8D\x83" "b\x83N\x95K\x97v(\x8B\xF3\x82\xAB\x97" "e\x97\xCA %d\x83u\x83\x8D\x83" "b\x83N)",
    },
    /* 111 */ {
        "Corrupt File",
        "BROKEN_FILE GER",
        "BROKEN_FILE FRA",
        "BROKEN_FILE SPA",
        "BROKEN_FILE ITA",
        "\x89\xF3\x82\xEA\x82\xBD\x83t\x83@\x83" "C\x83\x8B",
    },
    /* 112 */ {
        "This file is corrupted and must be deleted.",
        "BROKEN_FILE_DEL GER",
        "BROKEN_FILE_DEL FRA",
        "BROKEN_FILE_DEL SPA",
        "BROKEN_FILE_DEL ITA",
        "\x82\xB1\x82\xCC\x83t\x83@\x83" "C\x83\x8B\x82\xCD\x89\xF3\x82\xEA\x82\xC4\x82\xA2\x82\xE9\x82\xCC\x82\xC5\x8F\xC1\x82\xB7\x95K\x97v\x82\xAA\x82\xA0\x82\xE8\x82\xDC\x82\xB7\x81" "B",
    },
};

/* ---- .rodata ---------------------------------------------------------------------------------- */

/* 0x4AE0: the file types (MEMCARD_FILE_*). */
static const MemcardFileDesc s_memcard_file_descs[MEMCARD_FILE_TYPE_NUM] = {
    {"f_zero_debug", MEMCARD_FILE_DEBUG, "sys_e.bin", {0, 0}, 0x03, 'P', 4, -1, 0xFFFFFFFFu},
    {"f_zero", MEMCARD_FILE_GAME, "sys_e.bin", {0, 0}, 0x0B, 'O', 0x59E0, -1, 0xFFFFFFFFu},
    {"fzg", MEMCARD_FILE_GHOST, "gho_e.bin", {0, 0}, 0x01, 'S', 0, -1, 0xFFFFFFFFu},
    {"fzc", MEMCARD_FILE_GARAGE, "gar_e.bin", {0, 0}, 0x01, 'T', 0x20700, -1, 0xFFFFFFFFu},
    {"fze", MEMCARD_FILE_EMBLEM, "emb_e.bin", {0, 0}, 0x01, 'R', 0, -1, 0xFFFFFFFFu},
    {"fzr", MEMCARD_FILE_REPLAY, "rep_e.bin", {0, 0}, 0x04, 'Q', 0, -1, 0xFFFFFFFFu},
};

/* ---- helpers (inlined in the original) ------------------------------------------------------- */

/* Starts a wait of `frames` frames on the first call, then counts it down; returns 1 when it is
 * over (MEMCARD_SLOT_WAIT stays set). */
static inline s32 memcard_slot_wait(MemcardSlot* slot, s8 frames) {
    if (!(slot->flags & MEMCARD_SLOT_WAIT)) {
        slot->timer = frames;
        slot->flags |= MEMCARD_SLOT_WAIT;
        return 0;
    }
    if (slot->timer > 0) {
        slot->timer--;
        return 0;
    }
    return 1;
}

/* Stores the result of a card call; once it finished (not CARD_RESULT_BUSY) the timeout stops. */
static inline void memcard_set_result(MemcardSlot* slot, s32 result) {
    slot->file->result = result;
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->file->timeout = 0;
    }
}

/* The yes / no query of MEMSUB_FORMAT_QUERY and MEMSUB_OVERWRITE_QUERY (the same code twice in the
 * original): left / right move the cursor, A answers (result 1). */
static inline void memcard_query_update(MemcardSlot* slot) {
    MemcardFile* file;
    s32 answered;

    if (slot->flags & MEMCARD_SLOT_WAIT) {
        return;
    }
    file = slot->file;
    if (((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT)) &&
        file->cursor == 1) {
        sound_se_play_unmuted(MEMCARD_SE_CURSOR);
        file->cursor = 0;
    } else if (((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) &&
               file->cursor == 0) {
        sound_se_play_unmuted(MEMCARD_SE_CURSOR);
        file->cursor = 1;
    }
    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        sound_se_play_unmuted(MEMCARD_SE_DECIDE);
        answered = 1;
    } else {
        answered = 0;
    }
    slot->file->result = answered;
    if (slot->file->result == 2) { /* (never true) */
        slot->file->cursor = 1;
    }
}

/* Unmounts the card and frees the mount work area. */
static inline void memcard_slot_unmount(MemcardSlot* slot, s32 line) {
    while (CARDUnmount(slot->chan) == CARD_RESULT_BUSY) {
        /* port: safe point - the running card call completes as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    alloc_free(g_main_heap, slot->work_area, "memcard.c", line);
    slot->detached = 0;
    slot->work_area = NULL;
    slot->file->serial = 0;
}

/* The end of an operation (MEMSUB_SAVE_END, LOAD_END, LIST_END, CHECK_END, DELETE_END; the same code
 * five times in the original): unmounts the card, keeps the free space for the menus and frees the
 * buffers of the operation. */
static inline void memcard_slot_end(MemcardSlot* slot) {
    if (slot->work_area != NULL) {
        memcard_slot_unmount(slot, 968);
    }
    if (slot->file->flags & MEMCARD_FILE_FLAG_FREE_VALID) {
        slot->free_blocks = slot->file->free_bytes / MEMCARD_BLOCK_SIZE;
        slot->free_files = slot->file->free_files;
    }
    if (!(slot->file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER)) {
        alloc_free(g_main_heap, slot->file->data, "memcard.c", 980);
    }
    if (slot->mode == MEMMODE_LIST_AND_LOAD) {
        if (s_memcard_buffers_swapped) {
            void* data = slot->file->data;

            slot->file->data = slot->file->read_buf;
            slot->file->read_buf = data;
            s_memcard_buffers_swapped = 0;
        }
        if (slot->file->read_buf != NULL) {
            alloc_free(g_main_heap, slot->file->read_buf, "memcard.c", 990);
            slot->file->read_buf = NULL;
        }
    }
}

/* The file buffer of an operation: the header (banner, icons, comment), then the payload. */
static inline MemcardFileHeader* memcard_file_header(MemcardFile* file) { return (MemcardFileHeader*)file->data; }
/* The payload starts right after the file header (sizeof(MemcardFileHeader) bytes into data). */
static inline void* memcard_file_payload(MemcardFile* file) { return (u8*)file->data + sizeof(MemcardFileHeader); }

/* Swaps name and name2 (MEMCARD_FILE_FLAG_NAME2: the steps between the free-space check and the
 * status write work on the second name). */
static inline void memcard_file_swap_names(MemcardFile* file) {
    char* tmp = alloc_malloc(g_main_heap, sizeof(file->name), "memcard.c", 499);

    strncpy(tmp, file->name, sizeof(file->name));
    strncpy(file->name, file->name2, sizeof(file->name));
    strncpy(file->name2, tmp, sizeof(file->name2));
    alloc_free(g_main_heap, tmp, "memcard.c", 503);
}

/* Fills in the file header (type, version, the comment "F-ZERO GX") and reads the banner and the icons
 * from the disc (./memcard/<banner_file>; a caller's buffer gets only the last 2 KB, the rest is the
 * caller's); from here on the card is written (MEMCARD_FILE_FLAG_WRITING). */
static inline void memcard_file_load_banner(MemcardSlot* slot) {
    char path[0x40];
    DVDFileInfo dvd_file;
    const MemcardFileDesc* desc = slot->file->desc;
    MemcardFileHeader* header;

    memcard_file_header(slot->file)->type = slot->file->type;
    memcard_file_header(slot->file)->version = desc->version;
    header = memcard_file_header(slot->file);
    strncpy(header->comment, "F-ZERO GX", sizeof(header->comment));
    strcpy(path, "./memcard/");
    if (g_language != LANGUAGE_JAPANESE && strcmp(desc->banner_file, "sys.bin") == 0) { /* 5: Japanese */
        strcat(path, "sys_e.bin");
    } else {
        strcat(path, desc->banner_file);
    }
    if (!DVDOpen(path, &dvd_file)) {
        GAME_PANIC_AT("memcard.c", 1290, "DVDOpen: cannot open.\n");
    }
    if (slot->file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER) {
        if (!dvderr_read(&dvd_file, memcard_file_header(slot->file)->banner_icons + 0x1800, 0x800, 0x1800)) {
            GAME_PANIC_AT("memcard.c", 1295, "avDVDRead: cannot read");
        }
    } else {
        if (!dvderr_read(&dvd_file, memcard_file_header(slot->file)->banner_icons, MEMCARD_BLOCK_SIZE, 0)) {
            GAME_PANIC_AT("memcard.c", 1299, "avDVDRead: cannot read");
        }
    }
    DVDClose(&dvd_file);
    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
}

/* Sets the directory entry fields (banner and one icon, RGB5A3, the comment) and the checksum of the
 * file before it is written. */
static inline void memcard_file_set_stat(MemcardSlot* slot) {
    u16 checksum;

    CARDSetCommentAddress(&slot->file->stat, offsetof(MemcardFileHeader, comment));
    CARDSetBannerFormat(&slot->file->stat, CARD_STAT_BANNER_RGB5A3);
    CARDSetIconAddress(&slot->file->stat, offsetof(MemcardFileHeader, banner_icons));
    CARDSetIconFormat(&slot->file->stat, 0, CARD_STAT_ICON_RGB5A3);
    CARDSetIconSpeed(&slot->file->stat, 0, CARD_STAT_SPEED_SLOW);
    CARDSetIconSpeed(&slot->file->stat, 1, CARD_STAT_SPEED_END);
    CARDSetIconAnim(&slot->file->stat, CARD_STAT_ANIM_LOOP);
    checksum = crc16_calc((u8*)slot->file->data + sizeof(u16), (s32)(slot->file->file_size - sizeof(u16)));
    memcard_file_header(slot->file)->checksum = checksum;
}

/* Frees the operation of a slot and makes the slot idle. */
static inline void memcard_slot_release(MemcardSlot* slot) {
    alloc_free(g_main_heap, slot->file, "memcard.c", 1004);
    slot->file = NULL;
    slot->mode = MEMCARD_NONE;
    slot->submode_next = MEMCARD_NONE;
    slot->submode = MEMCARD_NONE;
    slot->submode_prev = MEMCARD_NONE;
    slot->retry_submode = MEMCARD_NONE;
    slot->detached = 0;
    slot->msg_id = -1;
    slot->msg_id2 = -1;
    slot->xfer_start = 0;
    slot->progress_prev = 0.0f;
    slot->progress = 0.0f;
    slot->flags &= ~MEMCARD_SLOT_MESSAGE;
    s_memcard_save_name[0] = '\0';
}

/* MEMSUB_SAVE_END (LOAD_END, LIST_END, CHECK_END) in the mode updates: the message stays 45 frames
 * (MEMCARD_FILE_FLAG_AUTO) or until A is pressed, then the operation ends. */
static inline void memcard_end_update(MemcardSlot* slot) {
    s32 over;

    if (slot->file->flags & MEMCARD_FILE_FLAG_AUTO) {
        if (!(slot->file->flags & MEMCARD_FILE_FLAG_WAIT)) {
            slot->timer = 45;
            slot->file->flags |= MEMCARD_FILE_FLAG_WAIT;
            over = 0;
        } else if (slot->timer > 0) {
            slot->timer--;
            over = 0;
        } else {
            over = 1;
        }
        if (!over) {
            return;
        }
    } else if (!(g_pad_buttons[0].pressed & PAD_BUTTON_A)) {
        return;
    }
    s_memcard_last_result = slot->file->result;
    memcard_slot_release(slot);
    s_memcard_done = 1;
}

/* The mode updates' reaction to a submode they do not know. */
static inline void memcard_submode_error(MemcardSlot* slot, s32 line) {
    OSReport("submode    : %d\n", slot->submode);
    OSReport("submode req: %d\n", slot->submode_next);
    GAME_PANIC_AT("memcard.c", line, "submode error!!\n");
}

/* The card is formatted for another character set (CARD_RESULT_ENCODING). */
static inline void memcard_encoding_result(MemcardSlot* slot) {
    MemcardFile* file = slot->file;

    if (file->flags & MEMCARD_FILE_FLAG_SILENT) {
        slot->flags |= MEMCARD_SLOT_MESSAGE;
        slot->mode = MEMCARD_MODE_END;
    } else if (g_language == LANGUAGE_JAPANESE) { /* Japanese: offer the format at once */
        slot->submode_next = MEMSUB_FORMAT_QUERY;
    } else {
        file->flags |= MEMCARD_FILE_FLAG_FORMAT_OFFER;
        slot->submode_next = MEMSUB_ERROR;
    }
}

/* The card is broken (CARD_RESULT_BROKEN from CARDCheck): offer to format it. */
static inline void memcard_broken_result(MemcardSlot* slot) {
    if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
        slot->flags |= MEMCARD_SLOT_MESSAGE;
        slot->mode = MEMCARD_MODE_END;
    } else {
        slot->submode_next = MEMSUB_FORMAT_QUERY;
    }
}

/* MEMSUB_FORMAT_QUERY / MEMSUB_OVERWRITE_QUERY in the mode updates: once answered (and after a wait of
 * 12 frames) returns 1 for "yes", 2 for "no"; 0 while waiting. */
static inline s32 memcard_query_answer(MemcardSlot* slot) {
    if (slot->file->result == 0) {
        return 0;
    }
    if (!memcard_slot_wait(slot, 12)) {
        return 0;
    }
    if (slot->file->result == 2 || slot->file->cursor == 1) {
        return 2;
    }
    return 1;
}

/* MEMSUB_ERROR, A on a "delete the broken file?" message (MEMCARD_FILE_FLAG_DELETE_OFFER). */
static inline void memcard_error_delete(MemcardSlot* slot) {
    slot->submode_next = MEMSUB_DELETE_FILE;
    slot->file->flags &= ~MEMCARD_FILE_FLAG_DELETE_OFFER;
    slot->file->flags &= ~MEMCARD_FILE_FLAG_NO_RETRY;
    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
    slot->flags &= ~MEMCARD_SLOT_MESSAGE;
    slot->msg_id = -1;
    slot->msg_id2 = -1;
}

/* MEMSUB_ERROR, X on a message that offers to format the card (MEMCARD_FILE_FLAG_FORMAT_OFFER). */
static inline void memcard_error_format(MemcardSlot* slot) {
    slot->submode_next = MEMSUB_FORMAT_QUERY;
    slot->file->flags &= ~MEMCARD_FILE_FLAG_FORMAT_OFFER;
    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
    slot->flags &= ~MEMCARD_SLOT_MESSAGE;
    slot->flags |= MEMCARD_SLOT_FORMATTING;
}

/* MEMSUB_ERROR, Y (retry): repeats the step that failed (or retry_submode); a failed mount is
 * unmounted first. */
static inline void memcard_error_retry(MemcardSlot* slot, s32 line) {
    if (slot->submode_prev == MEMSUB_MOUNT && slot->work_area != NULL) {
        memcard_slot_unmount(slot, line);
    }
    if (slot->retry_submode != MEMCARD_NONE) {
        slot->submode_next = slot->retry_submode;
        slot->retry_submode = MEMCARD_NONE;
    } else {
        slot->submode_next = slot->submode_prev;
    }
    slot->msg_id = -1;
    slot->msg_id2 = -1;
    slot->flags &= ~MEMCARD_SLOT_MESSAGE;
}

/* MEMMODE_SAVE_SECTOR: the file on the card cannot take the sector (or the check is done): the mode
 * goes on with its second part, the save (s_memcard_sector_loading 0). */
static inline void memcard_sector_restart(MemcardSlot* slot) {
    s_memcard_last_result = slot->file->result;
    slot->detached = 0;
    slot->msg_id = -1;
    slot->msg_id2 = -1;
    slot->xfer_start = 0;
    slot->progress_prev = 0.0f;
    slot->progress = 0.0f;
    s_memcard_done = 1;
    slot->submode_next = MEMSUB_DELETE_TMP;
    s_memcard_sector_loading = 0;
}

/* After a retry: the slot of the operation becomes the active slot. */
static inline void memcard_set_active_slot(MemcardSlot* slot) {
    if (slot == &s_memcard_slots[0]) {
        s_memcard_active_slot = 0;
    } else if (slot == &s_memcard_slots[1]) {
        s_memcard_active_slot = 1;
    }
}

/* MEMMODE_LIST_AND_LOAD: the list (data) and the read buffer (read_buf) change places for the load. */
static inline void memcard_file_swap_buffers(MemcardFile* file) {
    void* data = file->data;

    file->data = file->read_buf;
    file->read_buf = data;
}

/* The value of an upper-case hexadecimal digit (file names carry sizes in hexadecimal). */
static inline u32 memcard_hex_digit(u8 c) {
    if (c >= 'A' && c <= 'F') {
        return c - ('A' - 10);
    }
    return c - '0';
}

/* MEMMODE_LIST, MEMSUB_GET_LIST: adds the directory entry just read (MemcardFile.stat) to the caller's
 * list if it is a file of this game ("8P" = SEGA) of the given type ("<prefix><suffix>.dat"). */
static inline void memcard_list_add(MemcardSlot* slot, u8 type) {
    DVDDiskID* disk_id = DVDGetCurrentDiskID();
    const char* prefix = s_memcard_file_descs[type].file_name;
    s32 prefix_len = (s32)strlen(prefix);
    char* dat = strstr(slot->file->stat.fileName, ".dat");
    MemcardListItem* item;
    s32 n;

    if (strncmp((const char*)slot->file->stat.gameName, disk_id->gameName, 4) == 0 &&
        strncmp((const char*)slot->file->stat.company, "8P", 2) == 0 &&
        strncmp(slot->file->stat.fileName, prefix, prefix_len) == 0 && dat != NULL) {
        item = &((MemcardListItem*)slot->file->data)[slot->list_count];
        n = (s32)(dat - (slot->file->stat.fileName + prefix_len));
        strncpy(item->name_suffix, slot->file->stat.fileName + prefix_len, n);
        item->name_suffix[n] = '\0';
        item->type = type;
        item->length = slot->file->stat.length;
        item->time = slot->file->stat.time;
        slot->list_count++;
    }
}

/* ---- functions -------------------------------------------------------------------------------- */

/* Sets up the memory card state (called by main_prolog): both card slots empty with no card and no
 * operation, the pending slot, the selection, the results and the save data (memcard_save_data_reset). */
/* @orig main_rel 0x000AA590 */
void memcard_init(void) {
    s32 i;
    MemcardSlot* slot;

    s_memcard_frame = 0;
    g_memcard_boot_check = 1;
    for (i = 0; i < CARD_NUM_CHANS; i++) {
        slot = &s_memcard_slots[i];
        slot->work_area = NULL;
        slot->file = NULL;
        slot->chan = (u8)i;
        slot->mode = MEMCARD_NONE;
        slot->submode_next = MEMCARD_NONE;
        slot->submode = MEMCARD_NONE;
        slot->submode_prev = MEMCARD_NONE;
        slot->retry_submode = MEMCARD_NONE;
        slot->detached = 0;
        slot->msg_id = -1;
        slot->msg_id2 = -1;
        slot->xfer_start = 0;
        slot->progress_prev = 0.0f;
        slot->progress = 0.0f;
        slot->flags = 0;
        slot->card_state = CARD_RESULT_NOCARD;
        slot->card_state_prev = CARD_RESULT_NOCARD;
        slot->free_blocks = -1;
        slot->free_files = -1;
        slot->game_serial = 0;
        slot->game_serial_valid = 0;
    }
    /* the pending slot starts as a copy of slot 0 with channel 2, past the two card channels */
    s_memcard_pending_slot = s_memcard_slots[0];
    s_memcard_pending_slot.chan = 2;
    s_memcard_pad_port = MEMCARD_NONE;
    /* 5 = MEMCARD_ACTIVE_NONE: no slot is active */
    s_memcard_active_slot = 5;
    s_memcard_select_cursor = MEMCARD_NONE;
    s_memcard_last_result = 0;
    s_memcard_done = 0;
    s_memcard_list_broken = 0;
    s_memcard_browser_frame = 0;
    memcard_save_data_reset();
    g_save_header = (u32*)(void*)&g_save_data.header; /* port: 2-byte aligned, as on the console */
    s_memcard_msg_timer = 100;
    g_save_data.msg_shown[0] = -1;
    g_save_data.msg_shown[1] = -1;
}

/* Starts a card operation (mode MEMMODE_*) for a request. slot_no: 0 / 1 = slot A / B, 2 = the player chooses,
 * 3 = the active slot (else the player chooses), 4 = the active slot, else the only slot with a card in it (else
 * the player chooses); the game file always goes to slot A. Allocates the operation (MemcardFile), fills it in for
 * the mode and calls the mode's start function. */
/* @orig main_rel 0x000AA6D8 */
void memcard_request(u8 mode, u8 slot_no, MemcardRequest* req) {
    MemcardSlot* slot = NULL; /* port: slot numbers >= 5 (never passed) left it unset on the console */
    MemcardListEntry* entry;
    s32 present0;
    s32 present1;
    s32 i;

    if (req->type == MEMCARD_FILE_GAME) {
        slot_no = 0;
    }
    /* "the player chooses": the operation waits in s_memcard_pending_slot for memcard_slot_select_update */
    switch (slot_no) {
        case 0:
        case 1:
            slot = &s_memcard_slots[slot_no];
            s_memcard_active_slot = slot_no;
            break;
        case 4:
            if (s_memcard_active_slot == 0 || s_memcard_active_slot == 1) {
                slot = &s_memcard_slots[s_memcard_active_slot];
                break;
            }
            present0 = s_memcard_slots[0].card_state != CARD_RESULT_NOCARD;
            present1 = s_memcard_slots[1].card_state != CARD_RESULT_NOCARD;
            if (present0 && !present1) {
                slot = &s_memcard_slots[0];
                s_memcard_active_slot = 0;
                break;
            }
            if (present1 && !present0) {
                s_memcard_active_slot = 1;
                slot = &s_memcard_slots[1];
                break;
            }
            s_memcard_active_slot = 0;
            /* fallthrough */
        case 2:
            s_memcard_select_cursor = MEMCARD_SELECT_ASK;
            slot = &s_memcard_pending_slot;
            break;
        case 3:
            if (s_memcard_active_slot == 0 || s_memcard_active_slot == 1) {
                slot = &s_memcard_slots[s_memcard_active_slot];
            } else {
                s_memcard_select_cursor = MEMCARD_SELECT_ASK;
                slot = &s_memcard_pending_slot;
            }
            break;
    }

    /* the operation: the request's flags, the file type, its description and its sector offset (0 when none) */
    slot->file = alloc_calloc(g_main_heap, sizeof(MemcardFile), "memcard.c", 828);
    /* a debug-word file gets MEMCARD_FILE_FLAG_AUTO and none of the request's other flags */
    if (req->type == MEMCARD_FILE_DEBUG) {
        req->flags = MEMCARD_FILE_FLAG_AUTO;
    }
    slot->file->flags = req->flags;
    slot->file->type = req->type;
    slot->file->desc = &s_memcard_file_descs[req->type];
    if (slot->file->desc->sector_offset == -1) {
        slot->file->sector_offset = 0;
    } else {
        slot->file->sector_offset = slot->file->desc->sector_offset;
    }
    slot->mode = mode;
    s_memcard_done = 0;
    s_memcard_list_broken = 0;
    s_memcard_save_name[0] = '\0';

    /* CHECK: the request's list (CARD_MAX_FILE entries); each used entry gets its description and found = 0 */
    if (mode == MEMMODE_CHECK) {
        slot->file->flags |= MEMCARD_FILE_FLAG_CALLER_BUFFER;
        slot->file->data = req->data;
        for (i = 0; i < CARD_MAX_FILE; i++) {
            entry = &((MemcardListEntry*)slot->file->data)[i];
            if (entry->used != 0) {
                entry->desc = &s_memcard_file_descs[entry->type];
                entry->found = 0;
            }
        }
        /* LIST / LIST_AND_LOAD: the list is written into the request's buffer */
    } else if (mode == MEMMODE_LIST || mode == MEMMODE_LIST_AND_LOAD) {
        slot->file->flags |= MEMCARD_FILE_FLAG_CALLER_BUFFER;
        slot->file->list_types = req->list_types;
        slot->file->data = req->data;
        s_memcard_buffers_swapped = 0;
        /* DELETE: the file name is the type's name, the request's suffix and ".dat" */
    } else if (mode == MEMMODE_DELETE) {
        slot->file->flags |= MEMCARD_FILE_FLAG_CALLER_BUFFER;
        strcpy(slot->file->name, slot->file->desc->file_name);
        strncat(slot->file->name, req->name_suffix, 0x1F - strlen(slot->file->name));
        strcat(slot->file->name, ".dat");
    } else if (slot->file->desc->data_size == 0) {
        /* a variable-size file: size, data and name suffix come with the request */
        slot->file->flags |= MEMCARD_FILE_FLAG_CALLER_BUFFER;
        slot->file->data_size = req->data_size;
        slot->file->file_size = (req->data_size + 0x405F) & ~0x1FFF; /* + 0x2060, whole 8 KB blocks */
        slot->file->write_size = slot->file->file_size;
        strcpy(slot->file->name, slot->file->desc->file_name);
        strncat(slot->file->name, req->name_suffix, 0x1F - strlen(slot->file->name));
        if (mode == MEMMODE_SAVE) {
            strcpy(s_memcard_save_name, slot->file->name);
        }
        if (slot->file->flags & MEMCARD_FILE_FLAG_NAME2) {
            strcpy(slot->file->name2, slot->file->desc->file_name);
            strncat(slot->file->name2, req->name2_suffix, 0x1F - strlen(slot->file->name2));
        }
        slot->file->data = req->data;
    } else {
        /* a fixed-size file: the data buffer is allocated here */
        slot->file->data_size = slot->file->desc->data_size;
        slot->file->file_size = (slot->file->desc->data_size + 0x405F) & ~0x1FFF;
        if (slot->file->desc->sector_offset != -1) {
            slot->file->write_size = slot->file->desc->sector_size;
        } else {
            slot->file->write_size = slot->file->file_size;
        }
        strcpy(slot->file->name, slot->file->desc->file_name);
        if (mode == MEMMODE_SAVE) {
            strcpy(s_memcard_save_name, slot->file->name);
        }
        slot->file->data = alloc_malloc(g_main_heap, slot->file->file_size, "memcard.c", 936);
        mem_set_fast(slot->file->data, 0, slot->file->file_size);
    }
    /* the mode's own start (s_memcard_mode_start) */
    s_memcard_mode_start[mode](req, slot);
}

/* The player chooses the slot of the pending operation (left / right, A); the game file is taken to
 * slot A at once. When chosen (after 12 frames) or cancelled (s_memcard_select_state 2), the
 * operation moves to the chosen slot. */
/* @orig main_rel 0x000AAB98 */
void memcard_slot_select_update(void) {
    MemcardSlot* pending;
    MemcardSlot* dst;
    u8 is_game_file;
    u8 cursor;

    /* while slot A is the active slot and runs a game-file operation, slot A is chosen without asking */
    is_game_file = 0;
    if (s_memcard_active_slot == 0 && s_memcard_slots[0].file != NULL) {
        is_game_file = (s_memcard_slots[0].file->type == MEMCARD_FILE_GAME) ? 1 : 0;
    }
    if (s_memcard_active_slot == 0 && is_game_file) {
        s_memcard_select_state = 1;
        s_memcard_select_cursor = 0;
    } else if (s_memcard_select_state == 0) {
        /* left / right move the cursor between slot A (0) and slot B (1); A chooses */
        if (((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT)) &&
            s_memcard_select_cursor == 1) {
            sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            s_memcard_select_cursor = 0;
        } else if (((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) ||
                    (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) &&
                   s_memcard_select_cursor == 0) {
            sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            s_memcard_select_cursor = 1;
        }
        if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
            sound_se_play_unmuted(MEMCARD_SE_DECIDE);
            s_memcard_select_state = 1;
        } else {
            s_memcard_select_state = 0;
        }
    }

    /* state 1: chosen; state 2: cancelled (no code sets s_memcard_select_state to 2: its writers set 0 or 1);
     * state 0: nothing chosen yet */
    switch (s_memcard_select_state) {
        case 1:
            break;
        case 2:
            /* a pending load / save / list / delete goes to its no-load / no-save / no-list / no-delete exit */
            switch (s_memcard_pending_slot.mode) {
                case MEMMODE_LOAD:
                    s_memcard_pending_slot.submode_next = MEMSUB_NOLOAD_EXIT_NOMSG;
                    break;
                case MEMMODE_SAVE:
                case MEMMODE_SAVE_SECTOR:
                    s_memcard_pending_slot.submode_next = MEMSUB_NOSAVE_EXIT;
                    break;
                case MEMMODE_LIST:
                case MEMMODE_LIST_AND_LOAD:
                    s_memcard_pending_slot.submode_next = MEMSUB_NOLIST_EXIT;
                    break;
                case MEMMODE_DELETE:
                    s_memcard_pending_slot.submode_next = MEMSUB_NODEL_EXIT;
                    break;
            }
            s_memcard_select_cursor = 0;
            break;
        default:
            return;
    }

    /* a choice takes effect only when the pending slot's wait of 12 frames is over (memcard_slot_wait) */
    if (s_memcard_select_state == 1) {
        if (!memcard_slot_wait(&s_memcard_pending_slot, 12)) {
            return;
        }
    }

    /* the pending operation moves to the chosen slot, which becomes the active slot */
    cursor = s_memcard_select_cursor;
    pending = &s_memcard_pending_slot;
    dst = &s_memcard_slots[cursor];
    dst->mode = pending->mode;
    dst->submode_next = pending->submode_next;
    dst->submode = MEMCARD_NONE;
    dst->submode_prev = MEMCARD_NONE;
    dst->retry_submode = MEMCARD_NONE;
    dst->detached = 0;
    s_memcard_active_slot = cursor;
    dst->file = pending->file;
    /* cancelled: the slot shows its message; its file gets MEMCARD_RESULT_SELECT_CANCELED */
    if (s_memcard_select_state == 2) {
        dst->flags |= MEMCARD_SLOT_MESSAGE;
        if (dst->file != NULL) {
            dst->file->flags &= ~MEMCARD_FILE_FLAG_AUTO;
            dst->file->result = MEMCARD_RESULT_SELECT_CANCELED;
        }
    }
    /* the pending slot is emptied */
    pending->file->flags &= ~MEMCARD_FILE_FLAG_NO_RETRY;
    pending->file = NULL;
    pending->mode = MEMCARD_NONE;
    pending->submode_next = MEMCARD_NONE;
    pending->submode = MEMCARD_NONE;
    pending->submode_prev = MEMCARD_NONE;
    pending->retry_submode = MEMCARD_NONE;
    pending->detached = 0;
    pending->msg_id = -1;
    pending->msg_id2 = -1;
    pending->xfer_start = 0;
    pending->progress_prev = 0.0f;
    pending->progress = 0.0f;
    pending->flags &= ~MEMCARD_SLOT_MESSAGE;
    pending->free_blocks = -1;
    pending->free_files = -1;
    s_memcard_select_cursor = MEMCARD_NONE;
}

/* MEMSUB_HALT: an unexpected state; reports the step that led here and stops. */
/* @orig main_rel 0x000AAEB0 */
void memcard_sub_halt_start(MemcardSlot* slot) {
    OSReport("%1d Wrong Submode.\nresult: %d\nsubmode:%s\n", slot->chan, slot->file->result,
             s_memcard_submode_names[slot->submode_prev]);
    GAME_PANIC_AT("memcard.c", 1322, "halt.\n");
}

/* Poll step of MEMSUB_HALT: nothing to poll (its start step reports the error and stops). */
/* @orig main_rel 0x000AAF18 */
void memcard_sub_halt_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_ERROR: picks the messages for the result of the failed call and the operation. */
/* @orig main_rel 0x000AAF1C */
void memcard_sub_error_start(MemcardSlot* slot) {
    MemcardFile* file = slot->file;

    /* the first message line: what went wrong */
    switch (file->result) {
        case CARD_RESULT_NOCARD:
            slot->msg_id = 0;
            break;
        case CARD_RESULT_WRONGDEVICE:
            slot->msg_id = 1;
            break;
        case CARD_RESULT_BROKEN:
        case CARD_RESULT_IOERROR:
            slot->msg_id = 0x20;
            break;
        case CARD_RESULT_ENCODING:
            slot->msg_id = 0x21;
            break;
        /* no directory entry or no space: kinds O, Q, R, S and T get the message with the space every data type
         * needs, other kinds the message with the blocks of this file */
        case CARD_RESULT_NOENT:
            switch (file->desc->kind) {
                case 'O':
                case 'Q':
                case 'R':
                case 'S':
                case 'T':
                    slot->msg_id = 0x2A;
                    break;
                default:
                    slot->msg_id = 0x2B;
                    break;
            }
            break;
        case CARD_RESULT_INSSPACE:
            switch (file->desc->kind) {
                case 'O':
                case 'Q':
                case 'R':
                case 'S':
                case 'T':
                    slot->msg_id = 0x2C;
                    break;
                default:
                    slot->msg_id = 0x2D;
                    break;
            }
            break;
        case CARD_RESULT_NOFILE:
            slot->msg_id = 0x38;
            break;
        /* the game's own results: MEMCARD_RESULT_CARD_REMOVED (-0x7B), BROKEN_DATA (-0x7C), OVERWRITE_DECLINED
         * (-0x7D), FORMAT_DECLINED (-0x7E), WRONG_SECTOR (-0x7F), OTHER_CARD (-0x77), WRONG_FILE (-0x7A) */
        case -0x7B:
            slot->msg_id = 0x37;
            break;
        case -0x7C:
            slot->msg_id = 0x36;
            break;
        case -0x7D:
            slot->msg_id = 0x2F;
            break;
        case -0x7E:
            slot->msg_id = 0x29;
            break;
        case -0x7F:
            slot->msg_id = 0x1F;
            break;
        case -0x77:
            if (g_game_mode == MD_OPTION) {
                slot->msg_id = 0x4D;
            } else {
                slot->msg_id = 0x4C;
            }
            break;
        case CARD_RESULT_FATAL_ERROR:
            slot->msg_id = 2;
            break;
        case -0x7A:
            slot->msg_id = 3;
            break;
        /* any other result is a program error */
        default:
            OSReport("result: %d\n", file->result);
            GAME_PANIC_AT("memcard.c", 1443, "Wrong error occured.\n");
            break;
    }

    /* the second message line: the buttons, by the mode and by the flags 0x0001, MEMCARD_FILE_FLAG_NO_RETRY
     * (0x0002), FORMAT_OFFER (0x0400) and, for a load, DELETE_OFFER (0x0800); the value must match exactly */
    switch (slot->mode) {
        case MEMMODE_LOAD:
            /* NO_RETRY (alone or with 0x0001): "press A" (message 0xE); NO_RETRY with DELETE_OFFER: delete the
             * file (A); FORMAT_OFFER alone: continue (A), try again (Y) or format (X); any other value: the
             * mode's continue (A) / try again (Y) line */
            switch (slot->file->flags & 0xC03) {
                case 0x802:
                    slot->msg_id2 = 0xF;
                    break;
                case 3:
                    slot->msg_id2 = 0xE;
                    break;
                case 1:
                    slot->msg_id2 = 4;
                    break;
                case 2:
                    slot->msg_id2 = 0xE;
                    break;
                case 0x400:
                    slot->msg_id2 = 0x15;
                    break;
                default:
                    slot->msg_id2 = 4;
                    break;
            }
            break;
        /* the other modes: the same choice without DELETE_OFFER (mask 0x403), each mode with its own message numbers */
        case MEMMODE_SAVE:
        case MEMMODE_SAVE_SECTOR:
            switch (slot->file->flags & 0x403) {
                case 3:
                    slot->msg_id2 = 0xE;
                    break;
                case 1:
                    slot->msg_id2 = 5;
                    break;
                case 2:
                    slot->msg_id2 = 0xE;
                    break;
                case 0x400:
                    slot->msg_id2 = 0x16;
                    break;
                default:
                    slot->msg_id2 = 5;
                    break;
            }
            break;
        case MEMMODE_LIST:
        case MEMMODE_LIST_AND_LOAD:
            switch (slot->file->flags & 0x403) {
                case 0x800: /* (cannot happen with this mask) */
                    slot->msg_id2 = 0xF;
                    break;
                case 3:
                    slot->msg_id2 = 0xE;
                    break;
                case 1:
                    slot->msg_id2 = 6;
                    break;
                case 2:
                    slot->msg_id2 = 0xE;
                    break;
                case 0x400:
                    slot->msg_id2 = 0x17;
                    break;
                default:
                    slot->msg_id2 = 6;
                    break;
            }
            break;
        case MEMMODE_DELETE:
            switch (slot->file->flags & 0x403) {
                case 3:
                    slot->msg_id2 = 0xE;
                    break;
                case 1:
                    slot->msg_id2 = 7;
                    break;
                case 2:
                    slot->msg_id2 = 0xE;
                    break;
                case 0x400:
                    slot->msg_id2 = 0x18;
                    break;
                default:
                    slot->msg_id2 = 7;
                    break;
            }
            break;
        case MEMMODE_CHECK:
            switch (slot->file->flags & 0x403) {
                case 3:
                    slot->msg_id2 = 0xE;
                    break;
                case 1:
                    slot->msg_id2 = 8;
                    break;
                case 2:
                    slot->msg_id2 = 0xE;
                    break;
                case 0x400:
                    slot->msg_id2 = 0x19;
                    break;
                default:
                    slot->msg_id2 = 8;
                    break;
            }
            break;
        default:
            GAME_PANIC_AT("memcard.c", 1575, "Please make caption list.\n");
            break;
    }
    /* the message is shown; an error clears MEMCARD_FILE_FLAG_AUTO and stops the call's timeout */
    slot->flags |= MEMCARD_SLOT_MESSAGE;
    slot->file->flags &= ~MEMCARD_FILE_FLAG_AUTO;
    slot->file->timeout = 0;
}

/* Poll step of MEMSUB_ERROR: nothing to poll (memcard_sub_error_start set up the message). */
/* @orig main_rel 0x000AB434 */
void memcard_sub_error_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_NOSAVE_EXIT: the save was not done. */
/* @orig main_rel 0x000AB438 */
void memcard_sub_nosave_exit_start(MemcardSlot* slot) {
    slot->msg_id = 0x1E;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_NOSAVE_EXIT: nothing to poll. */
/* @orig main_rel 0x000AB458 */
void memcard_sub_nosave_exit_poll(MemcardSlot* slot) { (void)slot; }

/* The card of a slot was removed (CARDMountAsync's detach callback). */
/* @orig main_rel 0x000AB45C */
void memcard_detach_callback(s32 chan, s32 result) {
    (void)result;
    s_memcard_slots[chan].detached = 1;
}

/* Start step of MEMSUB_MOUNT: allocates the card work area, starts the timeout and starts mounting the
 * card; memcard_detach_callback sets `detached` when the card is pulled out. */
/* @orig main_rel 0x000AB478 */
void memcard_sub_mount_start(MemcardSlot* slot) {
    slot->work_area = alloc_malloc(g_main_heap, CARD_WORKAREA_SIZE, "memcard.c", 1623);
    slot->file->timeout = MEMCARD_TIMEOUT;
    slot->detached = 0;
    CARDMountAsync(slot->chan, slot->work_area, memcard_detach_callback, NULL);
}

/* Poll step of MEMSUB_MOUNT: the mount's result (no card while the slot's card_state is
 * CARD_RESULT_WRONGDEVICE reports the wrong device). Once it is not busy, the card's serial number is read
 * (0 when that fails) and the timeout stops. */
/* @orig main_rel 0x000AB4F4 */
void memcard_sub_mount_poll(MemcardSlot* slot) {
    slot->file->result = CARDGetResultCode(slot->chan);
    if (slot->file->result == CARD_RESULT_NOCARD && slot->card_state == CARD_RESULT_WRONGDEVICE) {
        slot->file->result = slot->card_state;
    }
    if (slot->file->result != CARD_RESULT_BUSY) {
        if (CARDGetSerialNo(slot->chan, &slot->serial) != CARD_RESULT_READY) {
            slot->serial = 0;
        }
    }
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->file->timeout = 0;
    }
}

/* Start step of MEMSUB_CHECK: starts the timeout and the check of the card's file system (CARDCheckAsync). */
/* @orig main_rel 0x000AB598 */
void memcard_sub_check_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDCheckAsync(slot->chan, NULL);
}

/* Poll step of MEMSUB_CHECK: stores the result of the check (memcard_set_result). */
/* @orig main_rel 0x000AB5CC */
void memcard_sub_check_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Start step of MEMSUB_FORMAT_QUERY: the cursor starts on 1 and no message is set; the second store clears
 * every slot flag, not only MEMCARD_SLOT_WAIT. */
/* @orig main_rel 0x000AB61C */
void memcard_sub_format_query_start(MemcardSlot* slot) {
    slot->file->cursor = 1;
    slot->msg_id = -1;
    slot->msg_id2 = -1;
    slot->flags &= ~MEMCARD_SLOT_WAIT;
    slot->flags = 0; /* (both stores are in the original) */
}

/* Poll step of MEMSUB_FORMAT_QUERY: the yes / no query (memcard_query_update). */
/* @orig main_rel 0x000AB64C */
void memcard_sub_format_query_poll(MemcardSlot* slot) { memcard_query_update(slot); }

/* Start step of MEMSUB_FORMAT: starts the timeout, the progress bar (from the bytes transferred so far) and
 * the format of the card (CARDFormatAsync). */
/* @orig main_rel 0x000AB75C */
void memcard_sub_format_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    slot->xfer_start = CARDGetXferredBytes(slot->chan);
    slot->progress = 0.0f;
    slot->flags |= MEMCARD_SLOT_PROGRESS;
    CARDFormatAsync(slot->chan, NULL);
}

/* Poll step of MEMSUB_FORMAT: progress = bytes transferred since the start / 40960. When the format is no
 * longer busy, the progress bar, the timeout and MEMCARD_SLOT_FORMATTING end. */
/* @orig main_rel 0x000AB7C4 */
void memcard_sub_format_poll(MemcardSlot* slot) {
    slot->file->result = CARDGetResultCode(slot->chan);
    /* a format writes the 5 system blocks */
    slot->progress = (f32)(CARDGetXferredBytes(slot->chan) - slot->xfer_start) / 40960.0f;
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->flags &= ~MEMCARD_SLOT_PROGRESS;
        slot->file->timeout = 0;
        slot->flags &= ~MEMCARD_SLOT_FORMATTING;
    }
}

/* Start step of MEMSUB_GET_SERIAL: only starts the timeout (the poll step reads the serial number). */
/* @orig main_rel 0x000AB870 */
void memcard_sub_get_serial_start(MemcardSlot* slot) { slot->file->timeout = MEMCARD_TIMEOUT; }

/* Poll step of MEMSUB_GET_SERIAL: reads the card's serial number into file->serial and stores the result. */
/* @orig main_rel 0x000AB880 */
void memcard_sub_get_serial_poll(MemcardSlot* slot) {
    memcard_set_result(slot, CARDGetSerialNo(slot->chan, &slot->file->serial));
}

/* Deletes the temporary file "<name>.000" of an interrupted save. */
/* @orig main_rel 0x000AB8D8 */
void memcard_sub_delete_tmp_start(MemcardSlot* slot) {
    char name[0x40];

    strcpy(name, slot->file->name);
    strcat(name, ".000");
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDDeleteAsync(slot->chan, name, NULL);
}

/* Poll step of MEMSUB_DELETE_TMP: stores the result of the delete (memcard_set_result). */
/* @orig main_rel 0x000AB93C */
void memcard_sub_delete_tmp_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Start step of MEMSUB_CHECK_FREE: only starts the timeout (the poll step reads the free space). */
/* @orig main_rel 0x000AB98C */
void memcard_sub_check_free_start(MemcardSlot* slot) { slot->file->timeout = MEMCARD_TIMEOUT; }

/* Poll step of MEMSUB_CHECK_FREE: reads the free bytes and free directory entries; CARD_RESULT_READY marks
 * them valid (MEMCARD_FILE_FLAG_FREE_VALID), any result but busy stops the timeout. */
/* @orig main_rel 0x000AB99C */
void memcard_sub_check_free_poll(MemcardSlot* slot) {
    slot->file->result = CARDFreeBlocks(slot->chan, &slot->file->free_bytes, &slot->file->free_files);
    if (slot->file->result == CARD_RESULT_READY) {
        slot->file->flags |= MEMCARD_FILE_FLAG_FREE_VALID;
    }
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->file->timeout = 0;
    }
}

/* Start step of MEMSUB_NOFILE_CHECKFREE: only starts the timeout (the poll step reads the free space). */
/* @orig main_rel 0x000ABA14 */
void memcard_sub_nofile_checkfree_start(MemcardSlot* slot) { slot->file->timeout = MEMCARD_TIMEOUT; }

/* Poll step of MEMSUB_NOFILE_CHECKFREE: the same code as memcard_sub_check_free_poll (free bytes and free directory
 * entries, MEMCARD_FILE_FLAG_FREE_VALID on CARD_RESULT_READY, the timeout stops when not busy). */
/* @orig main_rel 0x000ABA24 */
void memcard_sub_nofile_checkfree_poll(MemcardSlot* slot) {
    slot->file->result = CARDFreeBlocks(slot->chan, &slot->file->free_bytes, &slot->file->free_files);
    if (slot->file->result == CARD_RESULT_READY) {
        slot->file->flags |= MEMCARD_FILE_FLAG_FREE_VALID;
    }
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->file->timeout = 0;
    }
}

/* Start step of MEMSUB_CHECK_EXIST: only starts the timeout (the poll step opens the file). */
/* @orig main_rel 0x000ABA9C */
void memcard_sub_check_exist_start(MemcardSlot* slot) { slot->file->timeout = MEMCARD_TIMEOUT; }

/* Opens "<name>.dat" (the result tells whether the file exists). */
/* @orig main_rel 0x000ABAAC */
void memcard_sub_check_exist_poll(MemcardSlot* slot) {
    char name[0x40];

    strcpy(name, slot->file->name);
    strcat(name, ".dat");
    memcard_set_result(slot, CARDOpen(slot->chan, name, &slot->file_info));
}

/* Start step of MEMSUB_OVERWRITE_QUERY: the cursor starts on 1, no message is set and MEMCARD_SLOT_WAIT is
 * cleared (the other slot flags stay). */
/* @orig main_rel 0x000ABB24 */
void memcard_sub_overwrite_query_start(MemcardSlot* slot) {
    slot->file->cursor = 1;
    slot->msg_id = -1;
    slot->msg_id2 = -1;
    slot->flags &= ~MEMCARD_SLOT_WAIT;
}

/* Poll step of MEMSUB_OVERWRITE_QUERY: the yes / no query (memcard_query_update). */
/* @orig main_rel 0x000ABB4C */
void memcard_sub_overwrite_query_poll(MemcardSlot* slot) { memcard_query_update(slot); }

/* Deletes the file opened by MEMSUB_CHECK_EXIST. */
/* @orig main_rel 0x000ABC5C */
void memcard_sub_delete_file_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDFastDeleteAsync(slot->chan, slot->file_info.fileNo, NULL);
}

/* Poll step of MEMSUB_DELETE_FILE: stores the result of the delete (memcard_set_result). */
/* @orig main_rel 0x000ABC98 */
void memcard_sub_delete_file_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Creates the temporary file "<name>.000" the data is written to first. */
/* @orig main_rel 0x000ABCE8 */
void memcard_sub_create_tmp_start(MemcardSlot* slot) {
    char name[0x40];

    strcpy(name, slot->file->name);
    strcat(name, ".000");
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDCreateAsync(slot->chan, name, slot->file->file_size, &slot->file_info, NULL);
}

/* Poll step of MEMSUB_CREATE_TMP: stores the result of the create (memcard_set_result). */
/* @orig main_rel 0x000ABD58 */
void memcard_sub_create_tmp_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Start step of MEMSUB_GET_STAT: only starts the timeout (the poll step reads the status). */
/* @orig main_rel 0x000ABDA8 */
void memcard_sub_get_stat_start(MemcardSlot* slot) { slot->file->timeout = MEMCARD_TIMEOUT; }

/* Poll step of MEMSUB_GET_STAT: reads the status of the file in file_info into file->stat and stores the result. */
/* @orig main_rel 0x000ABDB8 */
void memcard_sub_get_stat_poll(MemcardSlot* slot) {
    memcard_set_result(slot, CARDGetStatus(slot->chan, slot->file_info.fileNo, &slot->file->stat));
}

/* Writes the whole file (to the temporary file created before). */
/* @orig main_rel 0x000ABE14 */
void memcard_sub_save_tmp_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    slot->xfer_start = CARDGetXferredBytes(slot->chan);
    slot->progress = 0.0f;
    slot->flags |= MEMCARD_SLOT_PROGRESS;
    CARDWriteAsync(&slot->file_info, slot->file->data, slot->file->file_size, 0, NULL);
}

/* Poll step of MEMSUB_SAVE_TMP: progress = bytes transferred since the start / (file size + 0x2000). When
 * the write is no longer busy, the progress bar and the timeout end. */
/* @orig main_rel 0x000ABE88 */
void memcard_sub_save_tmp_poll(MemcardSlot* slot) {
    slot->file->result = CARDGetResultCode(slot->chan);
    /* the transfer also writes the directory block */
    slot->progress = (f32)(CARDGetXferredBytes(slot->chan) - slot->xfer_start) / (f32)(slot->file->file_size + 0x2000);
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->flags &= ~MEMCARD_SLOT_PROGRESS;
        slot->file->timeout = 0;
    }
}

/* Writes only the file's sector (MEMMODE_SAVE_SECTOR) into "<name>.dat". */
/* @orig main_rel 0x000ABF44 */
void memcard_sub_save_sector_tmp_start(MemcardSlot* slot) {
    char name[0x40];
    const MemcardFileDesc* desc;

    slot->file->timeout = MEMCARD_TIMEOUT;
    strcpy(name, slot->file->name);
    strcat(name, ".dat");
    slot->file->result = CARDOpen(slot->chan, name, &slot->file_info);
    slot->xfer_start = CARDGetXferredBytes(slot->chan);
    slot->progress = 0.0f;
    slot->flags |= MEMCARD_SLOT_PROGRESS;
    desc = slot->file->desc;
    CARDWriteAsync(&slot->file_info, (u8*)slot->file->data + desc->sector_offset,
                   (desc->sector_size + 0x1FFF) & ~0x1FFF, desc->sector_offset, NULL);
}

/* Poll step of MEMSUB_SAVE_SECTOR_TMP: the first part of the progress bar. Unlike the other write steps,
 * CARD_RESULT_READY keeps the bar and the timeout; only a result that is neither busy nor ready ends them. */
/* @orig main_rel 0x000AC000 */
void memcard_sub_save_sector_tmp_poll(MemcardSlot* slot) {
    f32 part;

    slot->file->result = CARDGetResultCode(slot->chan);
    /* the share of the sector in the transfer (sector + header and directory blocks) */
    part = (f32)((slot->file->desc->sector_size + 0x1FFF) & ~0x1FFF) /
           (f32)(((slot->file->desc->sector_size + 0x1FFF) & ~0x1FFF) + 0x4000);
    slot->progress = part * (f32)(CARDGetXferredBytes(slot->chan) - slot->xfer_start) /
                     (f32)(((slot->file->desc->sector_size + 0x1FFF) & ~0x1FFF) + 0x2000);
    if (slot->file->result != CARD_RESULT_BUSY && slot->file->result != CARD_RESULT_READY) {
        slot->flags &= ~MEMCARD_SLOT_PROGRESS;
        slot->file->timeout = 0;
    }
}

/* Writes the first 16 KB of the file (the data header with the banner and icon) to "<name>.dat". */
/* @orig main_rel 0x000AC12C */
void memcard_sub_save_header_tmp_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    slot->xfer_start = CARDGetXferredBytes(slot->chan);
    CARDWriteAsync(&slot->file_info, slot->file->data, 2 * MEMCARD_BLOCK_SIZE, 0, NULL);
}

/* Poll step of MEMSUB_SAVE_HEADER_TMP: the second part of the progress bar; when the write is no longer
 * busy, the bar and the timeout end. */
/* @orig main_rel 0x000AC188 */
void memcard_sub_save_header_tmp_poll(MemcardSlot* slot) {
    f32 part;

    /* the progress bar continues after the sector write (MEMSUB_SAVE_SECTOR_TMP had the share `part`) */
    part = (f32)((slot->file->desc->sector_size + 0x1FFF) & ~0x1FFF) /
           (f32)(((slot->file->desc->sector_size + 0x1FFF) & ~0x1FFF) + 0x4000);
    slot->file->result = CARDGetResultCode(slot->chan);
    /* the transfer writes the 16 KB header and the directory block */
    slot->progress = part + (1.0f - part) * (f32)(CARDGetXferredBytes(slot->chan) - slot->xfer_start) / 24576.0f;
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->flags &= ~MEMCARD_SLOT_PROGRESS;
        slot->file->timeout = 0;
    }
}

/* Writes the directory entry (CARDStat: banner, icons, comment) of the file. */
/* @orig main_rel 0x000AC294 */
void memcard_sub_set_stat_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDSetStatusAsync(slot->chan, slot->file_info.fileNo, &slot->file->stat, NULL);
}

/* Poll step of MEMSUB_SET_STAT: stores the result of the status write (memcard_set_result). */
/* @orig main_rel 0x000AC2D8 */
void memcard_sub_set_stat_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Deletes the old "<name>.dat" before the temporary file is renamed to it. */
/* @orig main_rel 0x000AC328 */
void memcard_sub_delete_old_start(MemcardSlot* slot) {
    char name[0x40];

    strcpy(name, slot->file->name);
    strcat(name, ".dat");
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDDeleteAsync(slot->chan, name, NULL);
}

/* Poll step of MEMSUB_DELETE_OLD: stores the result of the delete (memcard_set_result). */
/* @orig main_rel 0x000AC38C */
void memcard_sub_delete_old_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Renames the temporary file "<name>.000" to "<name>.dat". */
/* @orig main_rel 0x000AC3DC */
void memcard_sub_rename_start(MemcardSlot* slot) {
    char tmp_name[0x40];
    char name[0x40];

    strcpy(tmp_name, slot->file->name);
    strcpy(name, slot->file->name);
    strcat(tmp_name, ".000");
    strcat(name, ".dat");
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDRenameAsync(slot->chan, tmp_name, name, NULL);
}

/* Poll step of MEMSUB_RENAME: stores the result of the rename (memcard_set_result). */
/* @orig main_rel 0x000AC464 */
void memcard_sub_rename_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Start step of MEMSUB_CHECK_FREE_LAST: only starts the timeout (the poll step reads the free space). */
/* @orig main_rel 0x000AC4B4 */
void memcard_sub_check_free_last_start(MemcardSlot* slot) { slot->file->timeout = MEMCARD_TIMEOUT; }

/* The free space after the save (shown by the menus). */
/* @orig main_rel 0x000AC4C4 */
void memcard_sub_check_free_last_poll(MemcardSlot* slot) {
    slot->file->result = CARDFreeBlocks(slot->chan, &slot->file->free_bytes, &slot->file->free_files);
    if (slot->file->result == CARD_RESULT_READY) {
        slot->file->flags |= MEMCARD_FILE_FLAG_FREE_VALID;
    }
    if (slot->file->result != CARD_RESULT_BUSY) {
        slot->file->timeout = 0;
    }
}

/* Start step of MEMSUB_SAVE_END: ends the operation (memcard_slot_end) and sets message 48
 * ("FILE Data was saved ...") with message 14 ("Please press the A Button."). */
/* @orig main_rel 0x000AC53C */
void memcard_sub_save_end_start(MemcardSlot* slot) {
    memcard_slot_end(slot);
    slot->msg_id = 0x30;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_SAVE_END: nothing to poll. */
/* @orig main_rel 0x000AC6A4 */
void memcard_sub_save_end_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_NOLOAD_EXIT: the load was not done. */
/* @orig main_rel 0x000AC6A8 */
void memcard_sub_noload_exit_start(MemcardSlot* slot) {
    slot->msg_id = 0x33;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_NOLOAD_EXIT: nothing to poll. */
/* @orig main_rel 0x000AC6C8 */
void memcard_sub_noload_exit_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_NOLOAD_EXIT_NOMSG: the load was not done; no message (the messages stay as they are). */
/* @orig main_rel 0x000AC6CC */
void memcard_sub_noload_exit_nomsg_start(MemcardSlot* slot) { slot->flags |= MEMCARD_SLOT_MESSAGE; }

/* Poll step of MEMSUB_NOLOAD_EXIT_NOMSG: nothing to poll. */
/* @orig main_rel 0x000AC6DC */
void memcard_sub_noload_exit_nomsg_poll(MemcardSlot* slot) { (void)slot; }

/* Start step of MEMSUB_FORMAT_END: sets message 52 ("... has been formatted.") with message 14 ("Please
 * press the A Button."); unlike the other end steps it does not call memcard_slot_end. */
/* @orig main_rel 0x000AC6E0 */
void memcard_sub_format_end_start(MemcardSlot* slot) {
    slot->msg_id = 0x34;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_FORMAT_END: nothing to poll. */
/* @orig main_rel 0x000AC700 */
void memcard_sub_format_end_poll(MemcardSlot* slot) { (void)slot; }

/* Reads the whole file (opened by MEMSUB_CHECK_EXIST). */
/* @orig main_rel 0x000AC704 */
void memcard_sub_load_file_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDReadAsync(&slot->file_info, slot->file->data, (s32)slot->file->file_size, 0, NULL);
}

/* Poll step of MEMSUB_LOAD_FILE: stores the result of the read (memcard_set_result). */
/* @orig main_rel 0x000AC74C */
void memcard_sub_load_file_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* Start step of MEMSUB_LOAD_END: ends the operation (memcard_slot_end) and sets message 53
 * ("The FILE Data has been loaded ...") with message 14 ("Please press the A Button."). */
/* @orig main_rel 0x000AC79C */
void memcard_sub_load_end_start(MemcardSlot* slot) {
    memcard_slot_end(slot);
    slot->msg_id = 0x35;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_LOAD_END: nothing to poll. */
/* @orig main_rel 0x000AC904 */
void memcard_sub_load_end_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_NOLIST_EXIT: the list was not read. */
/* @orig main_rel 0x000AC908 */
void memcard_sub_nolist_exit_start(MemcardSlot* slot) {
    slot->msg_id = 0x3C;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_NOLIST_EXIT: nothing to poll. */
/* @orig main_rel 0x000AC928 */
void memcard_sub_nolist_exit_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_GET_LIST: reads the directory entries one per frame (the mode update advances
 * list_file_no and fills the list), with a progress bar. */
/* @orig main_rel 0x000AC92C */
void memcard_sub_get_list_start(MemcardSlot* slot) {
    slot->list_file_no = 0;
    slot->list_count = 0;
    slot->progress = 0.0f;
    slot->flags |= MEMCARD_SLOT_PROGRESS;
    slot->file->timeout = MEMCARD_TIMEOUT;
}

/* Poll step of MEMSUB_GET_LIST: reads the status of directory entry list_file_no; progress = list_file_no
 * / 126. At entry CARD_MAX_FILE - 1 (126) the progress bar and the timeout end. */
/* @orig main_rel 0x000AC960 */
void memcard_sub_get_list_poll(MemcardSlot* slot) {
    slot->file->result = CARDGetStatus(slot->chan, slot->list_file_no, &slot->file->stat);
    slot->progress = (f32)(slot->list_file_no / 126.0);
    if (slot->list_file_no == CARD_MAX_FILE - 1) {
        slot->flags &= ~MEMCARD_SLOT_PROGRESS;
        slot->file->timeout = 0;
    }
}

/* MEMSUB_GET_LIST_NOBAR: MEMSUB_GET_LIST without the progress bar. */
/* @orig main_rel 0x000ACA00 */
void memcard_sub_get_list_nobar_start(MemcardSlot* slot) {
    slot->list_file_no = 0;
    slot->list_count = 0;
    slot->file->timeout = MEMCARD_TIMEOUT;
}

/* Poll step of MEMSUB_GET_LIST_NOBAR: reads the status of directory entry list_file_no; at entry
 * CARD_MAX_FILE - 1 the timeout ends (no progress bar). */
/* @orig main_rel 0x000ACA1C */
void memcard_sub_get_list_nobar_poll(MemcardSlot* slot) {
    slot->file->result = CARDGetStatus(slot->chan, slot->list_file_no, &slot->file->stat);
    if (slot->list_file_no == CARD_MAX_FILE - 1) {
        slot->file->timeout = 0;
    }
}

/* MEMSUB_LIST_END: the messages tell whether usable files were found (and whether broken ones were). */
/* @orig main_rel 0x000ACA78 */
void memcard_sub_list_end_start(MemcardSlot* slot) {
    MemcardListItem* item;
    s32 usable;
    s32 i;

    memcard_slot_end(slot);
    usable = 0;
    item = (MemcardListItem*)slot->file->data;
    for (i = 0; i < slot->list_count; i++, item++) {
        if (item->broken == 0) {
            usable++;
        }
    }
    if (memcard_list_had_broken() != 0) {
        slot->file->flags &= ~MEMCARD_FILE_FLAG_AUTO;
        if (usable == 0) {
            if (g_game_mode == MD_SEL) {
                slot->msg_id = 0x63;
            } else {
                slot->msg_id = 0x61;
            }
        } else if (g_game_mode == MD_SEL) {
            slot->msg_id = 0x64;
        } else {
            slot->msg_id = 0x62;
        }
    } else {
        slot->file->flags |= MEMCARD_FILE_FLAG_AUTO;
        if (usable == 0) {
            slot->msg_id = 0x3D;
        } else {
            slot->msg_id = 0x3E;
        }
    }
    if (slot->msg_id == 0x3D) {
        /* no file: the message names the file type */
        if (slot->file->type == MEMCARD_FILE_REPLAY) {
            slot->msg_id = 0x39;
        } else if (slot->file->type == MEMCARD_FILE_GHOST) {
            slot->msg_id = 0x3A;
        } else if (slot->file->type == MEMCARD_FILE_EMBLEM) {
            slot->msg_id = 0x3B;
        }
    }
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_LIST_END: nothing to poll. */
/* @orig main_rel 0x000ACD00 */
void memcard_sub_list_end_poll(MemcardSlot* slot) { (void)slot; }

/* Start step of MEMSUB_CHECK_END: ends the operation (memcard_slot_end), sets message 63 ("Done checking
 * ...") with message 14 ("Please press the A Button.") and sets MEMCARD_FILE_FLAG_AUTO. */
/* @orig main_rel 0x000ACD04 */
void memcard_sub_check_end_start(MemcardSlot* slot) {
    memcard_slot_end(slot);
    slot->msg_id = 0x3F;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
    slot->file->flags |= MEMCARD_FILE_FLAG_AUTO;
}

/* Poll step of MEMSUB_CHECK_END: nothing to poll. */
/* @orig main_rel 0x000ACE7C */
void memcard_sub_check_end_poll(MemcardSlot* slot) { (void)slot; }

/* Deletes the file named by the request (MEMMODE_DELETE: name is the whole name with ".dat"). */
/* @orig main_rel 0x000ACE80 */
void memcard_sub_delete_name_start(MemcardSlot* slot) {
    slot->file->timeout = MEMCARD_TIMEOUT;
    CARDDeleteAsync(slot->chan, slot->file->name, NULL);
}

/* Poll step of MEMSUB_DELETE_NAME: stores the result of the delete (memcard_set_result). */
/* @orig main_rel 0x000ACEBC */
void memcard_sub_delete_name_poll(MemcardSlot* slot) { memcard_set_result(slot, CARDGetResultCode(slot->chan)); }

/* MEMSUB_NODEL_EXIT: the file was not deleted. */
/* @orig main_rel 0x000ACF0C */
void memcard_sub_nodel_exit_start(MemcardSlot* slot) {
    slot->msg_id = 0x40;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_NODEL_EXIT: nothing to poll. */
/* @orig main_rel 0x000ACF2C */
void memcard_sub_nodel_exit_poll(MemcardSlot* slot) { (void)slot; }

/* Start step of MEMSUB_DELETE_END: ends the operation (memcard_slot_end) and sets message 65
 * ("1 FILE Data was erased ...") with message 14 ("Please press the A Button."). */
/* @orig main_rel 0x000ACF30 */
void memcard_sub_delete_end_start(MemcardSlot* slot) {
    memcard_slot_end(slot);
    slot->msg_id = 0x41;
    slot->msg_id2 = 0xE;
    slot->flags |= MEMCARD_SLOT_MESSAGE;
}

/* Poll step of MEMSUB_DELETE_END: nothing to poll. */
/* @orig main_rel 0x000AD098 */
void memcard_sub_delete_end_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_GET_LIST_MIDDLE: continues reading the directory (list_file_no is kept). */
/* @orig main_rel 0x000AD09C */
void memcard_sub_get_list_middle_start(MemcardSlot* slot) { (void)slot; }

/* Poll step of MEMSUB_GET_LIST_MIDDLE: reads the status of directory entry list_file_no only while it is
 * below CARD_MAX_FILE; progress = list_file_no / 126; at entry CARD_MAX_FILE - 1 the bar and the timeout end. */
/* @orig main_rel 0x000AD0A0 */
void memcard_sub_get_list_middle_poll(MemcardSlot* slot) {
    if (slot->list_file_no < CARD_MAX_FILE) {
        slot->file->result = CARDGetStatus(slot->chan, slot->list_file_no, &slot->file->stat);
    }
    slot->progress = (f32)slot->list_file_no / 126.0f;
    if (slot->list_file_no == CARD_MAX_FILE - 1) {
        slot->flags &= ~MEMCARD_SLOT_PROGRESS;
        slot->file->timeout = 0;
    }
}

/* MEMSUB_ENCODING: the card was formatted for another character set; checks it again (the mode update
 * goes on with MEMSUB_MOUNT). */
/* @orig main_rel 0x000AD140 */
void memcard_sub_encoding_start(MemcardSlot* slot) { memcard_toggle_encoding(slot->chan); }

/* Poll step of MEMSUB_ENCODING: nothing to poll. */
/* @orig main_rel 0x000AD164 */
void memcard_sub_encoding_poll(MemcardSlot* slot) { (void)slot; }

/* MEMSUB_ATTRIBUTE: the game file may not be copied or moved to another card. */
/* @orig main_rel 0x000AD168 */
void memcard_sub_attribute_start(MemcardSlot* slot) {
    if (slot->file->type == MEMCARD_FILE_GAME) {
        CARDSetAttributesAsync(slot->chan, slot->file_info.fileNo,
                               CARD_ATTR_PUBLIC | CARD_ATTR_NO_COPY | CARD_ATTR_NO_MOVE, NULL);
    }
}

/* Poll step of MEMSUB_ATTRIBUTE: stores the card call's result (no timeout handling here). */
/* @orig main_rel 0x000AD1AC */
void memcard_sub_attribute_poll(MemcardSlot* slot) { slot->file->result = CARDGetResultCode(slot->chan); }

/* MEMMODE_SAVE: the file text (second comment line) and the payload are copied into the file buffer
 * (a caller's buffer already holds them). */
/* @orig main_rel 0x000AD1E4 */
void memcard_mode_save_start(MemcardRequest* req, MemcardSlot* slot) {
    if (!(slot->file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER)) {
        if (req->file_name != NULL) {
            strncpy(memcard_file_header(slot->file)->comment2, req->file_name, sizeof(((MemcardFileHeader*)0)->comment2));
        }
        mem_copy_fast(memcard_file_payload(slot->file), req->data, slot->file->data_size);
    }
    slot->submode_next = MEMSUB_MOUNT;
}

/* MEMMODE_SAVE: picks the next step from the result of the current one. */
/* @orig main_rel 0x000AD264 */
void memcard_mode_save_update(MemcardSlot* slot) {
    MemcardFile* file;

    if (slot->submode == MEMCARD_NONE) {
        return;
    }
    switch (slot->submode) {
        case MEMSUB_ERROR:
            slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->submode_next = MEMSUB_NOSAVE_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_A) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_DELETE_OFFER)) {
                memcard_error_delete(slot);
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NOSAVE_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                /* retry: the save starts again with the mount */
                if (slot->work_area != NULL) {
                    memcard_slot_unmount(slot, 2681);
                }
                slot->submode_next = MEMSUB_MOUNT;
                slot->msg_id = -1;
                slot->msg_id2 = -1;
                slot->flags &= ~MEMCARD_SLOT_MESSAGE;
                file = slot->file;
                if (file->type == MEMCARD_FILE_GAME) {
                    if (g_game_mode != MD_TITLE && g_game_mode != MD_OPTION && g_game_mode != MD_SEL) {
                        file->flags |= MEMCARD_FILE_FLAG_QUIET_END;
                        slot->file->flags |= MEMCARD_FILE_FLAG_AUTO;
                        s_memcard_active_slot = 0;
                    } else {
                        if (g_game_mode == MD_SEL) {
                            file->flags |= MEMCARD_FILE_FLAG_OVERWRITE;
                            slot->file->flags |= MEMCARD_FILE_FLAG_AUTO;
                        } else {
                            file->flags &= ~MEMCARD_FILE_FLAG_OVERWRITE;
                            slot->file->flags &= ~MEMCARD_FILE_FLAG_AUTO;
                        }
                        slot->file->flags &= ~MEMCARD_FILE_FLAG_QUIET_END;
                        s_memcard_active_slot = 0;
                    }
                } else if (slot == &s_memcard_slots[0]) {
                    s_memcard_active_slot = 0;
                } else if (slot == &s_memcard_slots[1]) {
                    s_memcard_active_slot = 1;
                }
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                memcard_error_format(slot);
            }
            s_memcard_pad_pressed = 0;
            break;
        case MEMSUB_NOSAVE_EXIT:
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->mode = MEMCARD_MODE_END;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->mode = MEMCARD_MODE_END;
            }
            break;
        case MEMSUB_MOUNT:
            if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                slot->file->result = slot->card_state;
                slot->submode_next = MEMSUB_ERROR;
                break;
            }
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_WRONGDEVICE:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    slot->retry_submode = MEMSUB_MOUNT;
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_ENCODING:
            slot->submode_next = MEMSUB_MOUNT;
            break;
        case MEMSUB_CHECK:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BROKEN:
                    memcard_broken_result(slot);
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_FORMAT_QUERY:
            switch (memcard_query_answer(slot)) {
                case 1:
                    slot->submode_next = MEMSUB_FORMAT;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                    break;
                case 2:
                    slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
            }
            break;
        case MEMSUB_FORMAT:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_IOERROR:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_GET_SERIAL:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    file = slot->file;
                    if (file->type != MEMCARD_FILE_GAME) {
                        slot->submode_next = MEMSUB_DELETE_TMP;
                        break;
                    }
                    if (file->flags & MEMCARD_FILE_FLAG_SET_SERIAL) {
                        /* the first save: the game data remembers the card (in four scattered parts) */
                        MemcardSaveData* save = memcard_file_payload(file);

                        save->serial_0 = (u16)file->serial;
                        save->serial_16 = (u16)(file->serial >> 16);
                        save->serial_32 = (u16)(file->serial >> 32);
                        save->serial_48 = (u16)(file->serial >> 48);
                        g_save_data.serial_0 = save->serial_0;
                        g_save_data.serial_16 = save->serial_16;
                        g_save_data.serial_32 = save->serial_32;
                        g_save_data.serial_48 = save->serial_48;
                        slot->game_serial_valid = 1;
                        slot->game_serial = slot->file->serial;
                        s_memcard_game_chan = (s8)slot->chan;
                    }
                    if (slot->game_serial_valid != 0) {
                        if (slot->game_serial == slot->file->serial) {
                            slot->submode_next = MEMSUB_DELETE_TMP;
                        } else {
                            slot->file->result = MEMCARD_RESULT_OTHER_CARD;
                            slot->submode_next = MEMSUB_ERROR;
                        }
                    } else {
                        slot->file->result = MEMCARD_RESULT_OTHER_CARD;
                        slot->submode_next = MEMSUB_ERROR;
                    }
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_DELETE_TMP:
            switch (slot->file->result) {
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_FREE;
                    break;
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_CHECK_FREE:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    if (slot->file->flags & MEMCARD_FILE_FLAG_NAME2) {
                        memcard_file_swap_names(slot->file);
                    }
                    slot->submode_next = MEMSUB_CHECK_EXIST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_CHECK_EXIST:
            file = slot->file;
            switch (file->result) {
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_NOFILE:
                    /* a new file */
                    if (file->free_files == 0) {
                        file->result = CARD_RESULT_NOENT;
                        slot->submode_next = MEMSUB_ERROR;
                    } else if ((u32)file->free_bytes < file->file_size) {
                        file->result = CARD_RESULT_INSSPACE;
                        slot->submode_next = MEMSUB_ERROR;
                    } else {
                        slot->submode_next = MEMSUB_CREATE_TMP;
                        memcard_file_load_banner(slot);
                    }
                    break;
                case CARD_RESULT_READY:
                    /* the file exists: overwrite at once, or ask first */
                    if ((file->flags & MEMCARD_FILE_FLAG_AUTO) || (file->flags & MEMCARD_FILE_FLAG_OVERWRITE)) {
                        if ((u32)file->free_bytes < file->file_size || file->free_files == 0) {
                            slot->submode_next = MEMSUB_DELETE_FILE;
                        } else {
                            slot->submode_next = MEMSUB_CREATE_TMP;
                            memcard_file_load_banner(slot);
                        }
                    } else {
                        slot->submode_next = MEMSUB_OVERWRITE_QUERY;
                    }
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_OVERWRITE_QUERY:
            if (slot->file->result == 0) {
                break;
            }
            if (!memcard_slot_wait(slot, 12)) {
                break;
            }
            file = slot->file;
            if (file->result == 2 || file->cursor == 1) {
                file->result = MEMCARD_RESULT_OVERWRITE_DECLINED;
                slot->submode_next = MEMSUB_ERROR;
            } else if ((u32)file->free_bytes < file->file_size || file->free_files == 0) {
                /* not enough space for the new file next to the old one: delete the old one first */
                slot->submode_next = MEMSUB_DELETE_FILE;
            } else {
                /* (the original has the same code for files with and without a second name) */
                slot->submode_next = MEMSUB_CREATE_TMP;
                memcard_file_load_banner(slot);
            }
            break;
        case MEMSUB_DELETE_FILE:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CREATE_TMP;
                    memcard_file_load_banner(slot);
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_CREATE_TMP:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                case CARD_RESULT_NAMETOOLONG:
                case CARD_RESULT_INSSPACE:
                case CARD_RESULT_NOENT:
                case CARD_RESULT_EXIST:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_ATTRIBUTE;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_ATTRIBUTE:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NAMETOOLONG:
                case CARD_RESULT_INSSPACE:
                case CARD_RESULT_NOENT:
                case CARD_RESULT_EXIST:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_STAT;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_GET_STAT:
            switch (slot->file->result) {
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    memcard_file_set_stat(slot);
                    slot->submode_next = MEMSUB_SAVE_TMP;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_SAVE_TMP:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_CANCELED:
                case CARD_RESULT_LIMIT:
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_SET_STAT;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_SET_STAT:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    if (slot->file->flags & MEMCARD_FILE_FLAG_NAME2) {
                        slot->submode_next = MEMSUB_DELETE_OLD;
                        memcard_file_swap_names(slot->file);
                    } else {
                        slot->submode_next = MEMSUB_DELETE_OLD;
                    }
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_DELETE_OLD:
            switch (slot->file->result) {
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_READY:
                    if (slot->file->flags & MEMCARD_FILE_FLAG_NAME2) {
                        memcard_file_swap_names(slot->file);
                        slot->submode_next = MEMSUB_RENAME;
                        slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    } else {
                        slot->submode_next = MEMSUB_RENAME;
                    }
                    break;
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_RENAME:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_EXIST:
                case CARD_RESULT_NAMETOOLONG:
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_FREE_LAST;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_CHECK_FREE_LAST:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_SAVE_END;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_SAVE_END:
            memcard_end_update(slot);
            break;
        default:
            memcard_submode_error(slot, 2653);
            break;
    }
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* MEMMODE_SAVE_SECTOR: like MEMMODE_SAVE, but the new payload (kept in s_memcard_sector_backup) is first
 * merged into the file on the card (a load phase, s_memcard_sector_loading), then only the sector and
 * the header are written. */
/* @orig main_rel 0x000AEC34 */
void memcard_mode_save_sector_start(MemcardRequest* req, MemcardSlot* slot) {
    if (!(slot->file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER)) {
        if (req->file_name != NULL) {
            strncpy(memcard_file_header(slot->file)->comment2, req->file_name,
                    sizeof(memcard_file_header(slot->file)->comment2));
        }
        mem_copy_fast(memcard_file_payload(slot->file), req->data, slot->file->write_size);
    }
    slot->submode_next = MEMSUB_MOUNT;
    s_memcard_sector_loading = 1;
    s_memcard_sector_backup = NULL;
}

/* MEMMODE_SAVE_SECTOR: picks the next step from the result of the current one (set by the step's poll). First part
 * (s_memcard_sector_loading != 0): the file on the card is read and, when it can be, the new sector is merged into
 * it; second part (after memcard_sector_restart): the sector and the header are written. Errors: A gives up, Y
 * tries again (unless MEMCARD_FILE_FLAG_NO_RETRY), X formats when offered. */
/* @orig main_rel 0x000AECCC */
void memcard_mode_save_sector_update(MemcardSlot* slot) {
    MemcardFile* file;

    if (slot->submode == MEMCARD_NONE) {
        return;
    }
    if (s_memcard_sector_loading != 0) {
        /* first part: read the file on the card */
        switch (slot->submode) {
                /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once); A on a delete
                 * offer deletes the broken file */
            case MEMSUB_ERROR:
                slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                    slot->submode_next = MEMSUB_NOLOAD_EXIT;
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_A) &&
                           (slot->file->flags & MEMCARD_FILE_FLAG_DELETE_OFFER)) {
                    memcard_error_delete(slot);
                } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    /* (the original tests A a second time here; MEMSUB_NOLOAD_EXIT_NOMSG is never chosen) */
                    slot->submode_next = MEMSUB_NOLOAD_EXIT;
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                    memcard_error_retry(slot, 3613);
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                           (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                    memcard_error_format(slot);
                }
                s_memcard_pad_pressed = 0;
                break;
                /* the operation ends without a save: at once when SILENT, else on A */
            case MEMSUB_NOLOAD_EXIT:
                if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                    slot->mode = MEMCARD_MODE_END;
                } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->mode = MEMCARD_MODE_END;
                }
                break;
                /* the operation ends at once */
            case MEMSUB_NOLOAD_EXIT_NOMSG:
                slot->mode = MEMCARD_MODE_END;
                break;
                /* mount: a card whose sector size is not 8 KB is an error; an I/O error offers no retry; a broken
                 * or ready card is checked next */
            case MEMSUB_MOUNT:
                if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                    slot->file->result = slot->card_state;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                }
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_WRONGDEVICE:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_ENCODING:
                        memcard_encoding_result(slot);
                        break;
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* after the switch of the character set (memcard_sub_encoding_start): mount again */
            case MEMSUB_ENCODING:
                slot->submode_next = MEMSUB_MOUNT;
                break;
                /* the card check: ready -> the serial number; broken -> the format query (SILENT: the operation
                 * ends) */
            case MEMSUB_CHECK:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_BROKEN:
                        memcard_broken_result(slot);
                        break;
                    case CARD_RESULT_ENCODING:
                        memcard_encoding_result(slot);
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_GET_SERIAL;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* "format?": yes formats the card, no is the error MEMCARD_RESULT_FORMAT_DECLINED */
            case MEMSUB_FORMAT_QUERY:
                switch (memcard_query_answer(slot)) {
                    case 1:
                        slot->submode_next = MEMSUB_FORMAT;
                        slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                        break;
                    case 2:
                        slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                }
                break;
                /* the format: when it is done, its end message */
            case MEMSUB_FORMAT:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_FATAL_ERROR:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_FORMAT_END;
                        slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* after the format message (A): the exit without a save, with MEMCARD_RESULT_FORMATTED */
            case MEMSUB_FORMAT_END:
                if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->submode_next = MEMSUB_NOLOAD_EXIT;
                    slot->file->result = MEMCARD_RESULT_FORMATTED;
                }
                break;
                /* the serial number is read: the file is opened next */
            case MEMSUB_GET_SERIAL:
                switch (slot->file->result) {
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK_EXIST;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            case MEMSUB_CHECK_EXIST:
                /* "<name>.dat" is open: its status is read next */
                switch (slot->file->result) {
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_NOFILE:
                        /* perhaps an interrupted save left the temporary file */
                        slot->submode_next = MEMSUB_RENAME;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_GET_STAT;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* renamed: open it again; no temporary file either: an error, or with MEMCARD_FILE_FLAG_CREATE the
                 * free space is read first */
            case MEMSUB_RENAME:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_EXIST:
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_NAMETOOLONG:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_NOFILE:
                        if (slot->file->flags & MEMCARD_FILE_FLAG_CREATE) {
                            slot->submode_next = MEMSUB_NOFILE_CHECKFREE;
                        } else {
                            slot->submode_next = MEMSUB_ERROR;
                        }
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK_EXIST;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            case MEMSUB_NOFILE_CHECKFREE:
                /* the free space picks the error: no free directory entry, not enough space, or no file */
                file = slot->file;
                switch (file->result) {
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_FATAL_ERROR:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        /* there is no file to merge the sector into: report why */
                        if (file->free_files == 0) {
                            file->result = CARD_RESULT_NOENT;
                            slot->submode_next = MEMSUB_ERROR;
                        } else if ((u32)file->free_bytes < file->file_size) {
                            file->result = CARD_RESULT_INSSPACE;
                            slot->submode_next = MEMSUB_ERROR;
                        } else {
                            file->result = CARD_RESULT_NOFILE;
                            slot->submode_next = MEMSUB_ERROR;
                        }
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            case MEMSUB_GET_STAT:
                /* the status: a file smaller than the file size skips the merge, else the file is read */
                file = slot->file;
                switch (file->result) {
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        if (s_memcard_sector_backup == NULL) {
                            /* keep the new data: the load overwrites the buffer */
                            s_memcard_sector_backup = alloc_malloc(g_main_heap, file->write_size, "memcard.c", 4000);
                            mem_copy_fast(s_memcard_sector_backup, memcard_file_payload(slot->file),
                                          slot->file->write_size);
                        }
                        if (slot->file->stat.length < slot->file->file_size) {
                            /* the file on the card is too small: no merge, the second part follows */
                            memcard_sector_restart(slot);
                        } else {
                            slot->submode_next = MEMSUB_LOAD_FILE;
                        }
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            case MEMSUB_LOAD_FILE:
                /* the read: a checksum mismatch is MEMCARD_RESULT_BROKEN_DATA (no retry, delete offered); another
                 * version skips the merge; else the kept new sector (if any, no CALLER_BUFFER) goes into the file */
                file = slot->file;
                switch (file->result) {
                    case CARD_RESULT_CANCELED:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_LIMIT:
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY: {
                        u16 checksum = crc16_calc((u8*)file->data + sizeof(u16), (s32)(file->file_size - sizeof(u16)));

                        file = slot->file;
                        if (memcard_file_header(file)->checksum != checksum) {
                            file->result = MEMCARD_RESULT_BROKEN_DATA;
                            slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                            slot->file->flags |= MEMCARD_FILE_FLAG_DELETE_OFFER;
                            slot->submode_next = MEMSUB_ERROR;
                        } else if (memcard_file_header(file)->version != file->desc->version) {
                            /* another version of the file: no merge, the second part follows */
                            memcard_sector_restart(slot);
                        } else {
                            /* put the new sector into the loaded file */
                            if (!(file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER) && s_memcard_sector_backup != NULL) {
                                mem_copy_fast((u8*)file->data + file->sector_offset, s_memcard_sector_backup,
                                              file->write_size);
                            }
                            slot->submode_next = MEMSUB_DELETE_TMP;
                        }
                        break;
                    }
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                /* once the read is over (any result but CARD_RESULT_BUSY) the kept copy of the new data is freed */
                if (slot->file->result != CARD_RESULT_BUSY && s_memcard_sector_backup != NULL) {
                    alloc_free(g_main_heap, s_memcard_sector_backup, "memcard.c", 4095);
                    s_memcard_sector_backup = NULL;
                }
                break;
                /* the temporary file is gone (deleted, or there was none): the free space next */
            case MEMSUB_DELETE_TMP:
                switch (slot->file->result) {
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK_FREE;
                        break;
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            case MEMSUB_DELETE_FILE:
                /* the broken file is deleted after A on the delete offer (memcard_error_delete) */
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        /* the broken file was deleted: there is no file now */
                        slot->file->result = CARD_RESULT_NOFILE;
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the free space: then the second part starts (memcard_sector_restart) */
            case MEMSUB_CHECK_FREE:
                switch (slot->file->result) {
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_FATAL_ERROR:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        memcard_sector_restart(slot);
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            default:
                memcard_submode_error(slot, 3575);
                break;
        }
    } else {
        /* second part: write the sector and the header */
        switch (slot->submode) {
                /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once) */
            case MEMSUB_ERROR:
                slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                    slot->submode_next = MEMSUB_NOSAVE_EXIT;
                } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->submode_next = MEMSUB_NOSAVE_EXIT;
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                    memcard_error_retry(slot, 4221);
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                           (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                    memcard_error_format(slot);
                }
                s_memcard_pad_pressed = 0;
                break;
                /* the operation ends without a save: at once when SILENT, else on A */
            case MEMSUB_NOSAVE_EXIT:
                if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                    slot->mode = MEMCARD_MODE_END;
                } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->mode = MEMCARD_MODE_END;
                }
                break;
                /* the temporary file is gone (deleted, or there was none): the free space next */
            case MEMSUB_DELETE_TMP:
                switch (slot->file->result) {
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK_FREE;
                        break;
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the free space; with MEMCARD_FILE_FLAG_AUTO or OVERWRITE the file header is filled in here
                 * (memcard_file_load_banner), else the overwrite query: its yes goes on without that call */
            case MEMSUB_CHECK_FREE:
                switch (slot->file->result) {
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_FATAL_ERROR:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        if ((slot->file->flags & MEMCARD_FILE_FLAG_AUTO) || (slot->file->flags & MEMCARD_FILE_FLAG_OVERWRITE)) {
                            slot->submode_next = MEMSUB_GET_STAT;
                            memcard_file_load_banner(slot);
                        } else {
                            slot->submode_next = MEMSUB_OVERWRITE_QUERY;
                        }
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* "overwrite?": yes goes on, no is the error MEMCARD_RESULT_OVERWRITE_DECLINED */
            case MEMSUB_OVERWRITE_QUERY:
                switch (memcard_query_answer(slot)) {
                    case 1:
                        slot->submode_next = MEMSUB_GET_STAT;
                        break;
                    case 2:
                        slot->file->result = MEMCARD_RESULT_OVERWRITE_DECLINED;
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                }
                break;
                /* the status: the directory entry and the checksum are prepared (memcard_file_set_stat), then the
                 * sector is written */
            case MEMSUB_GET_STAT:
                switch (slot->file->result) {
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        memcard_file_set_stat(slot);
                        slot->submode_next = MEMSUB_SAVE_SECTOR_TMP;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the sector is written into "<name>.dat" (memcard_sub_save_sector_tmp_start): then the header */
            case MEMSUB_SAVE_SECTOR_TMP:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_CANCELED:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_LIMIT:
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_SAVE_HEADER_TMP;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the header (the first 16 KB of the file) is written: then the directory entry */
            case MEMSUB_SAVE_HEADER_TMP:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_CANCELED:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_LIMIT:
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_SET_STAT;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the directory entry is written: the card is no longer being written, the free space next */
            case MEMSUB_SET_STAT:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_NOPERM:
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK_FREE_LAST;
                        slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the free space for the menus: then the end message */
            case MEMSUB_CHECK_FREE_LAST:
                switch (slot->file->result) {
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_FATAL_ERROR:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_SAVE_END;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
                /* the end message, then the operation ends (memcard_end_update) */
            case MEMSUB_SAVE_END:
                memcard_end_update(slot);
                break;
            default:
                memcard_submode_error(slot, 4203);
                break;
        }
    }
    /* the operation's result, for memcard_get_last_result */
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* MEMMODE_LOAD: the file goes to the caller's buffer (MemcardRequest.data) at the end. */
/* @orig main_rel 0x000B03A8 */
void memcard_mode_load_start(MemcardRequest* req, MemcardSlot* slot) {
    if (!(slot->file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER)) {
        slot->file->dest = req->data;
    }
    slot->submode_next = MEMSUB_MOUNT;
}

/* MEMMODE_LOAD: picks the next step from the result of the current one (set by the step's poll): mount, check,
 * serial number, open "<name>.dat" (or rename a temporary "<name>.000" to it), status, read and check, copy to
 * the request's buffer (unless read there), delete the temporary file, free space, end message. Errors: A gives
 * up, Y tries again (unless MEMCARD_FILE_FLAG_NO_RETRY), X formats when offered; the emblem maker's garage differs. */
/* @orig main_rel 0x000B03CC */
void memcard_mode_load_update(MemcardSlot* slot) {
    MemcardFile* file;

    if (slot->submode == MEMCARD_NONE) {
        return;
    }
    switch (slot->submode) {
        /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once); A on a delete offer
         * deletes the broken file */
        case MEMSUB_ERROR:
            slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
            /* the emblem maker's garage load offers no retry (its other-character-set branch below clears this) */
            if (g_game_submode == SMD_CUST_EMB_MAKER && slot->file->type == MEMCARD_FILE_GARAGE) {
                slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
            }
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->submode_next = MEMSUB_NOLOAD_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_A) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_DELETE_OFFER)) {
                memcard_error_delete(slot);
            } else if (g_game_submode == SMD_CUST_EMB_MAKER && slot->file->type == MEMCARD_FILE_GARAGE) {
                /* the emblem maker loads the garage file to check it */
                /* no garage file: the load ends without a message; another character set: continue (A), try
                 * again (Y) or format (X, when offered); any other error: A continues */
                if (slot->file->result == CARD_RESULT_NOFILE) {
                    slot->msg_id = -1;
                    slot->msg_id2 = -1;
                    slot->submode_next = MEMSUB_NOLOAD_EXIT_NOMSG;
                } else if (slot->file->result == CARD_RESULT_ENCODING) {
                    slot->msg_id2 = 0x16;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_NO_RETRY;
                    if (g_pad_buttons[0].pressed & PAD_BUTTON_Y) {
                        memcard_error_retry(slot, 4638);
                        memcard_set_active_slot(slot);
                    }
                    if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                        (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                        memcard_error_format(slot);
                    }
                    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                        slot->submode_next = MEMSUB_NOLOAD_EXIT;
                    }
                } else {
                    slot->msg_id2 = 0xE;
                    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                        slot->submode_next = MEMSUB_NOLOAD_EXIT;
                    }
                }
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                /* (the original tests A a second time here; MEMSUB_NOLOAD_EXIT_NOMSG is never chosen) */
                slot->submode_next = MEMSUB_NOLOAD_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                memcard_error_retry(slot, 4689);
                memcard_set_active_slot(slot);
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                memcard_error_format(slot);
            }
            s_memcard_pad_pressed = 0;
            break;
        /* the operation ends without a load: at once when SILENT, else on A; the emblem maker's garage load ends
         * at once after a format, else its message becomes 0x68 ("Created Emblems cannot be saved ...") first */
        case MEMSUB_NOLOAD_EXIT:
            if (g_game_submode == SMD_CUST_EMB_MAKER && slot->file->type == MEMCARD_FILE_GARAGE) {
                if (slot->file->result == MEMCARD_RESULT_FORMATTED) {
                    slot->mode = MEMCARD_MODE_END;
                } else {
                    slot->msg_id = 0x68;
                    slot->msg_id2 = 0xE;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_QUIET_END;
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                }
            }
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->mode = MEMCARD_MODE_END;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->mode = MEMCARD_MODE_END;
            }
            break;
        /* the operation ends at once */
        case MEMSUB_NOLOAD_EXIT_NOMSG:
            slot->mode = MEMCARD_MODE_END;
            break;
        /* mount: a card whose sector size is not 8 KB is an error; an I/O error offers no retry; a broken or
         * ready card is checked next */
        case MEMSUB_MOUNT:
            if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                slot->file->result = slot->card_state;
                slot->submode_next = MEMSUB_ERROR;
                break;
            }
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_WRONGDEVICE:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* after the switch of the character set (memcard_sub_encoding_start): mount again */
        case MEMSUB_ENCODING:
            slot->submode_next = MEMSUB_MOUNT;
            break;
        /* the card check: ready -> the serial number; broken -> the format query (SILENT: the operation ends) */
        case MEMSUB_CHECK:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BROKEN:
                    memcard_broken_result(slot);
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* "format?": yes formats the card, no is the error MEMCARD_RESULT_FORMAT_DECLINED */
        case MEMSUB_FORMAT_QUERY:
            switch (memcard_query_answer(slot)) {
                case 1:
                    slot->submode_next = MEMSUB_FORMAT;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                    if (g_game_submode == SMD_CUST_EMB_MAKER && slot->file->type == MEMCARD_FILE_GARAGE) {
                        slot->file->flags &= ~MEMCARD_FILE_FLAG_QUIET_END;
                    }
                    break;
                case 2:
                    slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
            }
            break;
        /* the format: when it is done, its end message */
        case MEMSUB_FORMAT:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_FORMAT_END;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_FORMAT_END:
            /* the card is empty now: nothing to load */
            /* MEMCARD_FILE_FLAG_AUTO: after its 45-frame wait the operation ends without another message; else
             * A leads to the no-load message */
            if (slot->file->flags & MEMCARD_FILE_FLAG_AUTO) {
                s32 over;

                if (!(slot->file->flags & MEMCARD_FILE_FLAG_WAIT)) {
                    slot->timer = 45;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WAIT;
                    over = 0;
                } else if (slot->timer > 0) {
                    slot->timer--;
                    over = 0;
                } else {
                    over = 1;
                }
                if (over) {
                    slot->submode_next = MEMSUB_NOLOAD_EXIT_NOMSG;
                }
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NOLOAD_EXIT;
            }
            slot->file->result = MEMCARD_RESULT_FORMATTED;
            break;
        /* the serial number is read: the file is opened next */
        case MEMSUB_GET_SERIAL:
            switch (slot->file->result) {
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_EXIST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_CHECK_EXIST:
            /* "<name>.dat" is open: its status is read next */
            switch (slot->file->result) {
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_NOFILE:
                    /* perhaps an interrupted save left the temporary file */
                    slot->submode_next = MEMSUB_RENAME;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_STAT;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* renamed: open it again; no temporary file either: an error, or with MEMCARD_FILE_FLAG_CREATE the free
         * space is read first */
        case MEMSUB_RENAME:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_EXIST:
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NAMETOOLONG:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_NOFILE:
                    if (slot->file->flags & MEMCARD_FILE_FLAG_CREATE) {
                        slot->submode_next = MEMSUB_NOFILE_CHECKFREE;
                    } else {
                        slot->submode_next = MEMSUB_ERROR;
                    }
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_EXIST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the free space is kept (MEMCARD_FILE_FLAG_FREE_VALID), then the error CARD_RESULT_NOFILE */
        case MEMSUB_NOFILE_CHECKFREE:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->file->result = CARD_RESULT_NOFILE;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_GET_STAT:
            /* the status: a file shorter than the expected file size is MEMCARD_RESULT_WRONG_FILE, else it is read */
            file = slot->file;
            switch (file->result) {
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    if (file->stat.length < file->file_size) {
                        /* the file on the card is too small */
                        file->result = MEMCARD_RESULT_WRONG_FILE;
                        s_memcard_last_result = MEMCARD_RESULT_WRONG_FILE;
                        slot->submode_next = MEMSUB_ERROR;
                    } else {
                        slot->submode_next = MEMSUB_LOAD_FILE;
                    }
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the file is read: a checksum mismatch is MEMCARD_RESULT_BROKEN_DATA (no retry, delete offered), another
         * version MEMCARD_RESULT_WRONG_FILE */
        case MEMSUB_LOAD_FILE:
            switch (slot->file->result) {
                case CARD_RESULT_CANCELED:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_LIMIT:
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY: {
                    MemcardFileHeader* header;
                    u16 checksum;

                    file = slot->file;
                    checksum = crc16_calc((u8*)file->data + sizeof(u16), (s32)(file->file_size - sizeof(u16)));
                    file = slot->file;
                    header = memcard_file_header(file);
                    if (header->checksum != checksum) {
                        file->result = MEMCARD_RESULT_BROKEN_DATA;
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        slot->file->flags |= MEMCARD_FILE_FLAG_DELETE_OFFER;
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    }
                    if (header->version != file->desc->version) {
                        file->result = MEMCARD_RESULT_WRONG_FILE;
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    }
                    /* not the request's buffer (MEMCARD_FILE_FLAG_CALLER_BUFFER clear): the payload (or the sector
                     * part) is copied to the request's buffer (dest), unless the game file's serial check fails */
                    if (!(file->flags & MEMCARD_FILE_FLAG_CALLER_BUFFER)) {
                        if (file->type == MEMCARD_FILE_GAME) {
                            /* the game data belongs to the card it was first saved on */
                            const MemcardSaveData* save = memcard_file_payload(file);
                            u64 serial = (u64)save->serial_0 + ((u64)save->serial_16 << 16) +
                                         ((u64)save->serial_32 << 32) + ((u64)save->serial_48 << 48);

                            if (serial != file->serial) {
                                file->result = MEMCARD_RESULT_BROKEN_DATA;
                                slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                                slot->file->flags |= MEMCARD_FILE_FLAG_DELETE_OFFER;
                                slot->submode_next = MEMSUB_ERROR;
                                break;
                            }
                        }
                        if (file->desc->sector_offset == -1) {
                            mem_copy_fast(file->dest, memcard_file_payload(file), file->data_size);
                        } else {
                            mem_copy_fast(file->dest, (u8*)file->data + file->sector_offset, file->write_size);
                        }
                        if (slot->file->type == MEMCARD_FILE_GAME) {
                            mem_copy_fast(slot->game_comment, memcard_file_header(slot->file)->comment2,
                                          sizeof(slot->game_comment));
                        }
                    }
                    /* then the temporary file "<name>.000" is deleted (if there is one) */
                    slot->submode_next = MEMSUB_DELETE_TMP;
                    break;
                }
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the temporary file is gone (deleted, or there was none): the free space next */
        case MEMSUB_DELETE_TMP:
            switch (slot->file->result) {
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_FREE;
                    break;
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_DELETE_FILE:
            /* the broken file is deleted after A on the delete offer (memcard_error_delete) */
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    /* the broken file was deleted: nothing to load */
                    slot->file->result = CARD_RESULT_NOFILE;
                    slot->submode_next = MEMSUB_NOLOAD_EXIT_NOMSG;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the free space; then the end message, or with MEMCARD_FILE_FLAG_QUIET_END the operation ends at once */
        case MEMSUB_CHECK_FREE:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    if (slot->file->type == MEMCARD_FILE_GAME) {
                        /* the card with the game data */
                        slot->game_serial_valid = 1;
                        slot->game_serial = slot->file->serial;
                        s_memcard_game_chan = (s8)slot->chan;
                    }
                    if (slot->file->flags & MEMCARD_FILE_FLAG_QUIET_END) {
                        /* end at once, without the LOAD_END message */
                        s_memcard_last_result = slot->file->result;
                        memcard_slot_end(slot);
                        memcard_slot_release(slot);
                        s_memcard_done = 1;
                    } else {
                        slot->submode_next = MEMSUB_LOAD_END;
                    }
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the end message, then the operation ends (memcard_end_update) */
        case MEMSUB_LOAD_END:
            memcard_end_update(slot);
            break;
        default:
            memcard_submode_error(slot, 4594);
            break;
    }
    /* the operation's result, for memcard_get_last_result */
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* MEMMODE_LIST: the caller's buffer (MemcardRequest.data) receives the game's files of the types in
 * MemcardFile.list_types, ended by an entry with length 0. */
/* @orig main_rel 0x000B1710 */
void memcard_mode_list_start(MemcardRequest* req, MemcardSlot* slot) {
    (void)req;
    slot->submode_next = MEMSUB_MOUNT;
}

/* MEMMODE_LIST: picks the next step from the result of the current one (set by the step's poll): mount, check,
 * serial number, then the directory one entry at a time (this game's files of the requested types go into the
 * request's buffer), then the end message. An error message gives up on A, tries again on Y (unless
 * MEMCARD_FILE_FLAG_NO_RETRY) and formats on X when offered. */
/* @orig main_rel 0x000B171C */
void memcard_mode_list_update(MemcardSlot* slot) {
    OSReport("sl->submode : %d\n", slot->submode);
    if (slot->submode == MEMCARD_NONE) {
        return;
    }
    switch (slot->submode) {
        /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once) */
        case MEMSUB_ERROR:
            slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->submode_next = MEMSUB_NOLIST_EXIT;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NOLIST_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                memcard_error_retry(slot, 5422);
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                memcard_error_format(slot);
            }
            s_memcard_pad_pressed = 0;
            break;
        /* the operation ends without a list: at once when SILENT, else when A is pressed */
        case MEMSUB_NOLIST_EXIT:
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->mode = MEMCARD_MODE_END;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->mode = MEMCARD_MODE_END;
            }
            break;
        /* mount: a card whose sector size is not 8 KB is an error; an I/O error offers no retry; a broken or
         * ready card is checked next */
        case MEMSUB_MOUNT:
            if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                slot->file->result = slot->card_state;
                slot->submode_next = MEMSUB_ERROR;
                break;
            }
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_WRONGDEVICE:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* after the switch of the character set (memcard_sub_encoding_start): mount again */
        case MEMSUB_ENCODING:
            slot->submode_next = MEMSUB_MOUNT;
            break;
        /* the card check: ready -> the serial number; broken -> the format query (SILENT: the operation ends) */
        case MEMSUB_CHECK:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BROKEN:
                    memcard_broken_result(slot);
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* "format?": yes formats the card, no is the error MEMCARD_RESULT_FORMAT_DECLINED */
        case MEMSUB_FORMAT_QUERY:
            switch (memcard_query_answer(slot)) {
                case 1:
                    slot->submode_next = MEMSUB_FORMAT;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                    break;
                case 2:
                    slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
            }
            break;
        /* the format: when it is done, its end message */
        case MEMSUB_FORMAT:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_FORMAT_END;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* after the format message (A): the no-list exit with MEMCARD_RESULT_FORMATTED */
        case MEMSUB_FORMAT_END:
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NOLIST_EXIT;
                slot->file->result = MEMCARD_RESULT_FORMATTED;
            }
            break;
        /* the serial number is read: the directory is read next */
        case MEMSUB_GET_SERIAL:
            switch (slot->file->result) {
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_LIST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_GET_LIST:
            /* one directory entry per frame (read by memcard_sub_get_list_poll) */
            switch (slot->file->result) {
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOPERM:
                    slot->list_file_no++;
                    break;
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    /* a file of this game of a requested type (ghost, emblem, replay) goes into the list */
                    if (slot->file->list_types & (1 << MEMCARD_FILE_GHOST)) {
                        memcard_list_add(slot, MEMCARD_FILE_GHOST);
                    }
                    if (slot->file->list_types & (1 << MEMCARD_FILE_EMBLEM)) {
                        memcard_list_add(slot, MEMCARD_FILE_EMBLEM);
                    }
                    if (slot->file->list_types & (1 << MEMCARD_FILE_REPLAY)) {
                        memcard_list_add(slot, MEMCARD_FILE_REPLAY);
                    }
                    slot->list_file_no++;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            if (slot->list_file_no == CARD_MAX_FILE || slot->submode_next != MEMCARD_NONE) {
                /* the end of the list */
                ((MemcardListItem*)slot->file->data)[slot->list_count].length = 0;
                if (slot->submode_next == MEMCARD_NONE) {
                    slot->submode_next = MEMSUB_LIST_END;
                }
            }
            break;
        /* the end message, then the operation ends (memcard_end_update) */
        case MEMSUB_LIST_END:
            memcard_end_update(slot);
            break;
        default:
            memcard_submode_error(slot, 5404);
            break;
    }
    /* the operation's result, for memcard_get_last_result */
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* MEMMODE_LIST_AND_LOAD, MEMSUB_GET_LIST: adds the directory entry just read to the caller's list if it
 * is a file of this game of the given type ("<prefix><suffix>.dat", or ".000" left by an interrupted
 * save) and prepares its load: the payload size (for emblems and replays it is part of the name, in
 * hexadecimal), the file name, the list entry's data buffer and the read buffer (read_buf). */
/* @orig main_rel 0x000B22AC */
void memcard_list_add_load(MemcardSlot* slot, u8 type) {
    DVDDiskID* disk_id = DVDGetCurrentDiskID();
    const MemcardFileDesc* desc = &s_memcard_file_descs[type];
    s32 prefix_len = (s32)strlen(desc->file_name);
    char* dat = strstr(slot->file->stat.fileName, ".dat");
    char* tmp = strstr(slot->file->stat.fileName, ".000");
    MemcardListItem* item;
    s32 n;
    s32 i;
    u32 size;

    if (strncmp((const char*)slot->file->stat.gameName, disk_id->gameName, 4) != 0) {
        return;
    }
    if (strncmp((const char*)slot->file->stat.company, "8P", 2) != 0) {
        return;
    }
    if (strncmp(slot->file->stat.fileName, desc->file_name, prefix_len) != 0) {
        return;
    }
    if (dat == NULL && tmp == NULL) {
        return;
    }
    item = &((MemcardListItem*)slot->file->data)[slot->list_count];
    if (dat != NULL) {
        n = (s32)(dat - (slot->file->stat.fileName + prefix_len));
        strncpy(item->name_suffix, slot->file->stat.fileName + prefix_len, n);
        item->name_suffix[n] = '\0';
    } else {
        n = (s32)(tmp - (slot->file->stat.fileName + prefix_len));
        strncpy(item->name_suffix, slot->file->stat.fileName + prefix_len, n);
        item->name_suffix[n] = '\0';
    }
    item->type = type;
    item->length = slot->file->stat.length;
    item->time = slot->file->stat.time;
    slot->list_count++;
    slot->file->flags |= MEMCARD_FILE_FLAG_CALLER_BUFFER;
    slot->file->flags |= MEMCARD_FILE_FLAG_AUTO;
    if (desc->data_size == 0 && type == MEMCARD_FILE_EMBLEM) {
        /* "fze" + 5 hex digits of the size + ... */
        size = 0;
        for (i = 0; i < 5; i++) {
            size += (u32)memcard_hex_digit((u8)item->name_suffix[i]) << ((4 - i) * 4);
        }
        slot->file->data_size = size;
    } else if (desc->data_size == 0 && type == MEMCARD_FILE_REPLAY) {
        /* "fzr" + 8 hex digits of the size + ... */
        size = 0;
        for (i = 0; i < 8; i++) {
            size += (u32)memcard_hex_digit((u8)item->name_suffix[i]) << ((7 - i) * 4);
        }
        slot->file->data_size = size;
    } else if (desc->data_size == 0 && type == MEMCARD_FILE_GHOST) {
        slot->file->data_size = MEMCARD_GHOST_DATA_SIZE;
    } else {
        slot->file->data_size = desc->data_size;
    }
    slot->file->file_size = item->length;
    sprintf(slot->file->name, "%s%s", desc->file_name, item->name_suffix);
    if (item->data != NULL) {
        alloc_free(g_main_heap, item->data, "memcard.c", 5876);
        item->data = NULL;
    }
    item->data = alloc_calloc(g_main_heap, slot->file->data_size, "memcard.c", 5879);
    if (slot->file->read_buf != NULL) {
        alloc_free(g_main_heap, slot->file->read_buf, "memcard.c", 5881);
        slot->file->read_buf = NULL;
    }
    slot->file->read_buf = alloc_calloc(g_main_heap, slot->file->file_size, "memcard.c", 5884);
}

/* MEMMODE_LIST_AND_LOAD: MEMMODE_LIST, and every file found is loaded at once (into its list entry's
 * data; ghosts and replays in a race only as a short summary). */
/* @orig main_rel 0x000B2770 */
void memcard_mode_list_and_load_start(MemcardRequest* req, MemcardSlot* slot) {
    (void)req;
    slot->submode_next = MEMSUB_MOUNT;
}

/* MEMMODE_LIST_AND_LOAD: picks the next step from the result of the current one (set by the step's poll): mount,
 * check, serial number, then the directory one entry at a time; a file of this game of a requested type is added
 * to the list and loaded (open, status, read, check) before the next entry; then free space and end message. Errors:
 * A gives up, Y tries again (unless MEMCARD_FILE_FLAG_NO_RETRY), X formats when offered. */
/* @orig main_rel 0x000B277C */
void memcard_mode_list_and_load_update(MemcardSlot* slot) {
    MemcardFile* file;
    MemcardListItem* item;

    if (slot->submode == MEMCARD_NONE) {
        return;
    }
    switch (slot->submode) {
        /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once) */
        case MEMSUB_ERROR:
            slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->submode_next = MEMSUB_NOLIST_EXIT;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NOLIST_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                memcard_error_retry(slot, 5942);
                memcard_set_active_slot(slot);
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                memcard_error_format(slot);
            }
            s_memcard_pad_pressed = 0;
            break;
        /* the operation ends at once, without waiting for A */
        case MEMSUB_NOLIST_EXIT:
            slot->mode = MEMCARD_MODE_END;
            break;
        /* mount: a card whose sector size is not 8 KB is an error; an I/O error offers no retry; a broken or
         * ready card is checked next */
        case MEMSUB_MOUNT:
            if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                slot->file->result = slot->card_state;
                slot->submode_next = MEMSUB_ERROR;
                break;
            }
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_WRONGDEVICE:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* after the switch of the character set (memcard_sub_encoding_start): mount again */
        case MEMSUB_ENCODING:
            slot->submode_next = MEMSUB_MOUNT;
            break;
        /* the card check: ready -> the serial number; broken -> the format query (SILENT: the operation ends) */
        case MEMSUB_CHECK:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BROKEN:
                    memcard_broken_result(slot);
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* "format?": yes formats the card, no is the error MEMCARD_RESULT_FORMAT_DECLINED */
        case MEMSUB_FORMAT_QUERY:
            switch (memcard_query_answer(slot)) {
                case 1:
                    slot->submode_next = MEMSUB_FORMAT;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                    break;
                case 2:
                    slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
            }
            break;
        /* the format: when it is done, its end message */
        case MEMSUB_FORMAT:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_FORMAT_END;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_FORMAT_END:
            /* the card is empty now: nothing to list */
            /* MEMCARD_FILE_FLAG_AUTO: after its 45-frame wait, else on A: the exit without a list */
            if (slot->file->flags & MEMCARD_FILE_FLAG_AUTO) {
                s32 over;

                if (!(slot->file->flags & MEMCARD_FILE_FLAG_WAIT)) {
                    slot->timer = 45;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WAIT;
                    over = 0;
                } else if (slot->timer > 0) {
                    slot->timer--;
                    over = 0;
                } else {
                    over = 1;
                }
                if (over) {
                    slot->submode_next = MEMSUB_NOLIST_EXIT;
                }
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NOLIST_EXIT;
            }
            slot->file->result = MEMCARD_RESULT_FORMATTED;
            break;
        /* the serial number is read: the directory is read next */
        case MEMSUB_GET_SERIAL:
            switch (slot->file->result) {
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_LIST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_GET_LIST:
        case MEMSUB_GET_LIST_MIDDLE:
            /* one directory entry per frame; a file found is loaded before the next entry */
            /* (u32)-1: no file added by this entry (memcard_list_add_load sets the size of a file it adds) */
            slot->file->data_size = (u32)-1;
            switch (slot->file->result) {
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOPERM:
                    slot->list_file_no++;
                    break;
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    /* a file of this game of a requested type (ghost, emblem, replay) is added and its load prepared */
                    if (slot->list_file_no < CARD_MAX_FILE) {
                        if (slot->file->list_types & (1 << MEMCARD_FILE_GHOST)) {
                            memcard_list_add_load(slot, MEMCARD_FILE_GHOST);
                        }
                        if (slot->file->list_types & (1 << MEMCARD_FILE_EMBLEM)) {
                            memcard_list_add_load(slot, MEMCARD_FILE_EMBLEM);
                        }
                        if (slot->file->list_types & (1 << MEMCARD_FILE_REPLAY)) {
                            memcard_list_add_load(slot, MEMCARD_FILE_REPLAY);
                        }
                        slot->list_file_no++;
                    }
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            if (slot->list_file_no >= CARD_MAX_FILE || slot->submode_next != MEMCARD_NONE) {
                /* the end of the list */
                ((MemcardListItem*)slot->file->data)[slot->list_count].length = 0;
                if (slot->submode_next == MEMCARD_NONE) {
                    slot->submode_next = MEMSUB_CHECK_FREE_LAST;
                }
            }
            if (slot->file->data_size != (u32)-1) {
                /* a file was added: load it */
                slot->submode_next = MEMSUB_CHECK_EXIST;
            }
            break;
        /* the added file's "<name>.dat" is open: its status next (a broken card also sets s_memcard_list_broken) */
        case MEMSUB_CHECK_EXIST:
            switch (slot->file->result) {
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    if (slot->file->result == CARD_RESULT_BROKEN) {
                        s_memcard_list_broken = 1;
                    }
                    break;
                case CARD_RESULT_NOFILE:
                    /* perhaps an interrupted save left the temporary file */
                    slot->submode_next = MEMSUB_RENAME;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_STAT;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* renamed: open it again; no temporary file either: an error, or with MEMCARD_FILE_FLAG_CREATE the free
         * space is read first */
        case MEMSUB_RENAME:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_EXIST:
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NAMETOOLONG:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_NOFILE:
                    if (slot->file->flags & MEMCARD_FILE_FLAG_CREATE) {
                        slot->submode_next = MEMSUB_NOFILE_CHECKFREE;
                    } else {
                        slot->submode_next = MEMSUB_ERROR;
                    }
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_EXIST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the free space is kept (MEMCARD_FILE_FLAG_FREE_VALID), then the error CARD_RESULT_NOFILE */
        case MEMSUB_NOFILE_CHECKFREE:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->file->result = CARD_RESULT_NOFILE;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_GET_STAT:
            /* the status of the open file: then it is read */
            switch (slot->file->result) {
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    /* the load goes to the read buffer: swap it in */
                    slot->submode_next = MEMSUB_LOAD_FILE;
                    memcard_file_swap_buffers(slot->file);
                    s_memcard_buffers_swapped = 1;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_LOAD_FILE:
            /* the read: an error swaps the list buffer back; a checksum mismatch (or a replay of another version)
             * is a broken file and the directory read goes on; a good file goes on with the temporary-file delete */
            switch (slot->file->result) {
                case CARD_RESULT_CANCELED:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_LIMIT:
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    memcard_file_swap_buffers(slot->file);
                    s_memcard_buffers_swapped = 0;
                    break;
                case CARD_RESULT_READY: {
                    MemcardFileHeader* header;
                    u16 checksum;

                    file = slot->file;
                    checksum = crc16_calc((u8*)file->data + sizeof(u16), (s32)(file->file_size - sizeof(u16)));
                    file = slot->file;
                    header = memcard_file_header(file);
                    /* (swapped: data is the read buffer here, read_buf holds the list) */
                    if (header->checksum != checksum ||
                        (header->type == MEMCARD_FILE_REPLAY &&
                         header->version != s_memcard_file_descs[MEMCARD_FILE_REPLAY].version)) {
                        /* a broken file: in the selection it leaves the list, elsewhere it is marked */
                        slot->submode_next = MEMSUB_GET_LIST_MIDDLE;
                        item = &((MemcardListItem*)file->read_buf)[slot->list_count - 1];
                        if (g_game_mode != MD_SEL) {
                            item->broken = 1;
                        } else {
                            alloc_free(g_main_heap, item->data, "memcard.c", 6451);
                            item->data = NULL;
                            if (slot->file->data != NULL) {
                                alloc_free(g_main_heap, slot->file->data, "memcard.c", 6454);
                                slot->file->data = NULL;
                            }
                            mem_set_fast(item, 0, sizeof(*item));
                            slot->list_count--;
                        }
                        s_memcard_list_broken = 1;
                    } else {
                        ((MemcardListItem*)file->read_buf)[slot->list_count - 1].broken = 0;
                        slot->submode_next = MEMSUB_DELETE_TMP;
                    }
                    memcard_file_swap_buffers(slot->file);
                    s_memcard_buffers_swapped = 0;
                    break;
                }
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the temporary file is gone (deleted, or there was none): the free space next */
        case MEMSUB_DELETE_TMP:
            switch (slot->file->result) {
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_FREE;
                    break;
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        case MEMSUB_CHECK_FREE:
            /* the free space; then the loaded file goes to its list entry and the directory read goes on */
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY: {
                    u8* buf;

                    /* the file is loaded (in read_buf): hand its payload to the list entry */
                    item = &((MemcardListItem*)slot->file->data)[slot->list_count - 1];
                    slot->submode_next = MEMSUB_GET_LIST_MIDDLE;
                    buf = slot->file->read_buf;
                    if (g_game_mode == MD_GAME) {
                        /* MD_GAME: a ghost or a replay keeps only its summary (MemcardGhostSummary /
                         * MemcardReplaySummary) in the list entry */
                        if (item->type == MEMCARD_FILE_GHOST) {
                            MemcardGhostSummary summary;
                            const MemcardGhostFile* ghost_file = slot->file->read_buf; /* = buf */
                            const MemcardGhostRecord* record = &ghost_file->ghost.record;

                            summary.machine = record->machine;
                            summary.course = record->course;
                            summary.time_min = record->time_min;
                            summary.time_sec = record->time_sec;
                            summary.time_msec = record->time_msec;
                            summary.custom = record->custom;
                            summary.body = record->body;
                            summary.cockpit = record->cockpit;
                            summary.booster = record->booster;
                            if (buf != NULL) {
                                alloc_free(g_main_heap, buf, "memcard.c", 6570);
                                slot->file->read_buf = NULL;
                            }
                            if (item->data != NULL) {
                                alloc_free(g_main_heap, item->data, "memcard.c", 6574);
                                item->data = NULL;
                            }
                            item->data = alloc_calloc(g_main_heap, sizeof(summary), "memcard.c", 6577);
                            mem_copy_fast(item->data, &summary, sizeof(summary));
                        } else if (item->type == MEMCARD_FILE_REPLAY) {
                            /* port: zeroed; the original copies whatever is on the stack when the entry has no
                             * data (never the case: memcard_list_add_load allocates it) */
                            MemcardReplaySummary summary = {0};

                            if (item->data != NULL) {
                                u8 v0, v1, v2, v3, v4, v5, v6;
                                u8 v7[3];

                                replay_read_summary(buf + sizeof(MemcardFileHeader), &v0, &v5, &v2, &v3, &v4, &v1, &v6, v7);
                                summary.course = v0;
                                summary.mode = v3;
                                summary.difficulty = v4;
                                summary.machine = v5;
                                summary.custom = v6;
                                summary.parts[0] = v7[0];
                                summary.parts[1] = v7[1];
                                summary.parts[2] = v7[2];
                                if (slot->file->read_buf != NULL) {
                                    alloc_free(g_main_heap, slot->file->read_buf, "memcard.c", 6603);
                                    slot->file->read_buf = NULL;
                                }
                                alloc_free(g_main_heap, item->data, "memcard.c", 6606);
                                item->data = NULL;
                            }
                            item->data = alloc_calloc(g_main_heap, sizeof(summary), "memcard.c", 6609);
                            mem_copy_fast(item->data, &summary, sizeof(summary));
                        }
                    } else {
                        /* other game modes: the payload is copied into the list entry's data */
                        mem_copy_fast(item->data, buf + sizeof(MemcardFileHeader), slot->file->data_size);
                        if (slot->file->read_buf != NULL) {
                            alloc_free(g_main_heap, slot->file->read_buf, "memcard.c", 6617);
                            slot->file->read_buf = NULL;
                        }
                    }
                    break;
                }
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the free space after the whole directory: then the end message */
        case MEMSUB_CHECK_FREE_LAST:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_LIST_END;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the end message, then the operation ends (memcard_end_update) */
        case MEMSUB_LIST_END:
            memcard_end_update(slot);
            break;
        default:
            memcard_submode_error(slot, 5924);
            break;
    }
    /* the operation's result, for memcard_get_last_result */
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* MEMMODE_DELETE's start: the request is not used; the operation begins by mounting the card (MEMSUB_MOUNT). */
/* @orig main_rel 0x000B38F4 */
void memcard_mode_delete_start(MemcardRequest* req, MemcardSlot* slot) {
    (void)req;
    slot->submode_next = MEMSUB_MOUNT;
}

/* MEMMODE_DELETE: picks the next step from the result of the current one (set by the step's poll): mount, check,
 * serial number, the delete of the named file, the free space, then the end message. An error message gives up
 * on A, tries again on Y (unless MEMCARD_FILE_FLAG_NO_RETRY; the slot becomes the active slot) and formats on X
 * when offered. */
/* @orig main_rel 0x000B3900 */
void memcard_mode_delete_update(MemcardSlot* slot) {
    if (slot->submode == MEMCARD_NONE) {
        return;
    }
    switch (slot->submode) {
        /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once) */
        case MEMSUB_ERROR:
            slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->submode_next = MEMSUB_NODEL_EXIT;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->submode_next = MEMSUB_NODEL_EXIT;
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                memcard_error_retry(slot, 6738);
                memcard_set_active_slot(slot);
            } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                       (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                memcard_error_format(slot);
            }
            s_memcard_pad_pressed = 0;
            break;
        /* the operation ends without a delete: at once when SILENT, else when A is pressed */
        case MEMSUB_NODEL_EXIT:
            if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                slot->mode = MEMCARD_MODE_END;
            } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                slot->mode = MEMCARD_MODE_END;
            }
            break;
        /* mount: a card whose sector size is not 8 KB is an error; an I/O error offers no retry; a broken or
         * ready card is checked next */
        case MEMSUB_MOUNT:
            if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                slot->file->result = slot->card_state;
                slot->submode_next = MEMSUB_ERROR;
                break;
            }
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_WRONGDEVICE:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* after the switch of the character set (memcard_sub_encoding_start): mount again */
        case MEMSUB_ENCODING:
            slot->submode_next = MEMSUB_MOUNT;
            break;
        /* the card check: ready -> the serial number; broken -> the format query (SILENT: the operation ends) */
        case MEMSUB_CHECK:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_BROKEN:
                    memcard_broken_result(slot);
                    break;
                case CARD_RESULT_ENCODING:
                    memcard_encoding_result(slot);
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* "format?": yes formats the card, no is the error MEMCARD_RESULT_FORMAT_DECLINED */
        case MEMSUB_FORMAT_QUERY:
            switch (memcard_query_answer(slot)) {
                case 1:
                    slot->submode_next = MEMSUB_FORMAT;
                    slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                    break;
                case 2:
                    slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
            }
            break;
        /* the format: when it is done, the delete goes on with the serial number */
        case MEMSUB_FORMAT:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_GET_SERIAL;
                    slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the serial number is read: the file is deleted next */
        case MEMSUB_GET_SERIAL:
            switch (slot->file->result) {
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_DELETE_NAME;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the delete: a missing file or one without permission is an error; done -> the free space */
        case MEMSUB_DELETE_NAME:
            switch (slot->file->result) {
                case CARD_RESULT_IOERROR:
                    slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                    /* fallthrough */
                case CARD_RESULT_NOPERM:
                case CARD_RESULT_FATAL_ERROR:
                case CARD_RESULT_NOFILE:
                case CARD_RESULT_NOCARD:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_CHECK_FREE_LAST;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the free space for the menus (MEMCARD_FILE_FLAG_FREE_VALID): then the end message */
        case MEMSUB_CHECK_FREE_LAST:
            switch (slot->file->result) {
                case CARD_RESULT_NOCARD:
                case CARD_RESULT_BROKEN:
                case CARD_RESULT_FATAL_ERROR:
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                case CARD_RESULT_READY:
                    slot->submode_next = MEMSUB_DELETE_END;
                    break;
                case CARD_RESULT_BUSY:
                    break;
                default:
                    slot->submode_next = MEMSUB_HALT;
                    break;
            }
            break;
        /* the end message: A ends the operation (s_memcard_done = 1) */
        case MEMSUB_DELETE_END:
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                s_memcard_last_result = slot->file->result;
                memcard_slot_release(slot);
                s_memcard_done = 1;
            }
            break;
        default:
            memcard_submode_error(slot, 6720);
            break;
    }
    /* the operation's result, for memcard_get_last_result */
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* MEMMODE_CHECK: marks (MemcardListEntry.found) which files of the caller's list are on the card. */
/* @orig main_rel 0x000B40B4 */
void memcard_mode_check_start(MemcardRequest* req, MemcardSlot* slot) {
    (void)req;
    slot->submode_next = MEMSUB_MOUNT;
}

/* MEMMODE_CHECK: picks the next step from the result of the current one (set by the step's poll): mount, check,
 * serial number, then the directory, marking (MemcardListEntry.found) each used entry of the request's list whose
 * file is on the card, then the end message; the read stops early once every used entry is found. An error
 * message gives up on A, tries again on Y (unless MEMCARD_FILE_FLAG_NO_RETRY) and formats on X when offered. */
/* @orig main_rel 0x000B40C0 */
void memcard_mode_check_update(MemcardSlot* slot) {
    for (;;) {
        if (slot->submode == MEMCARD_NONE) {
            return;
        }
        switch (slot->submode) {
            /* the error message (MEMCARD_FILE_FLAG_SILENT: the operation gives up at once) */
            case MEMSUB_ERROR:
                slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                    slot->submode_next = MEMSUB_NOLIST_EXIT;
                } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->submode_next = MEMSUB_NOLIST_EXIT;
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_Y) &&
                           !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY)) {
                    memcard_error_retry(slot, 7120);
                } else if ((g_pad_buttons[0].pressed & PAD_BUTTON_X) &&
                           (slot->file->flags & MEMCARD_FILE_FLAG_FORMAT_OFFER)) {
                    memcard_error_format(slot);
                }
                s_memcard_pad_pressed = 0;
                break;
            /* the operation ends without the check: at once when SILENT, else when A is pressed */
            case MEMSUB_NOLIST_EXIT:
                if (slot->file->flags & MEMCARD_FILE_FLAG_SILENT) {
                    slot->mode = MEMCARD_MODE_END;
                } else if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->mode = MEMCARD_MODE_END;
                }
                break;
            /* mount: a card whose sector size is not 8 KB is an error; an I/O error offers no retry; a broken
             * or ready card is checked next */
            case MEMSUB_MOUNT:
                if (slot->card_state == MEMCARD_RESULT_WRONG_SECTOR) {
                    slot->file->result = slot->card_state;
                    slot->submode_next = MEMSUB_ERROR;
                    break;
                }
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_WRONGDEVICE:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_ENCODING:
                        memcard_encoding_result(slot);
                        break;
                    case CARD_RESULT_BROKEN:
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_CHECK;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            /* after the switch of the character set (memcard_sub_encoding_start): mount again */
            case MEMSUB_ENCODING:
                slot->submode_next = MEMSUB_MOUNT;
                break;
            /* the card check: ready -> the serial number; broken -> the format query (SILENT: the operation
             * ends) */
            case MEMSUB_CHECK:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_BROKEN:
                        memcard_broken_result(slot);
                        break;
                    case CARD_RESULT_ENCODING:
                        memcard_encoding_result(slot);
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_GET_SERIAL;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            /* "format?": yes formats the card, no is the error MEMCARD_RESULT_FORMAT_DECLINED */
            case MEMSUB_FORMAT_QUERY:
                switch (memcard_query_answer(slot)) {
                    case 1:
                        slot->submode_next = MEMSUB_FORMAT;
                        slot->file->flags |= MEMCARD_FILE_FLAG_WRITING;
                        break;
                    case 2:
                        slot->file->result = MEMCARD_RESULT_FORMAT_DECLINED;
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                }
                break;
            /* the format: when it is done, its end message */
            case MEMSUB_FORMAT:
                switch (slot->file->result) {
                    case CARD_RESULT_IOERROR:
                        slot->file->flags |= MEMCARD_FILE_FLAG_NO_RETRY;
                        /* fallthrough */
                    case CARD_RESULT_NOCARD:
                    case CARD_RESULT_FATAL_ERROR:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_FORMAT_END;
                        slot->file->flags &= ~MEMCARD_FILE_FLAG_WRITING;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            /* after the format message (A): the no-list exit with MEMCARD_RESULT_FORMATTED */
            case MEMSUB_FORMAT_END:
                if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                    slot->submode_next = MEMSUB_NOLIST_EXIT;
                    slot->file->result = MEMCARD_RESULT_FORMATTED;
                }
                break;
            /* the serial number is read: the directory is read next (without the progress bar) */
            case MEMSUB_GET_SERIAL:
                switch (slot->file->result) {
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY:
                        slot->submode_next = MEMSUB_GET_LIST_NOBAR;
                        break;
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                break;
            /* one directory entry: a free entry or another game's file (CARD_RESULT_NOFILE / NOPERM) is
             * skipped */
            case MEMSUB_GET_LIST_NOBAR:
                switch (slot->file->result) {
                    case CARD_RESULT_NOFILE:
                    case CARD_RESULT_NOPERM:
                        slot->list_file_no++;
                        break;
                    case CARD_RESULT_FATAL_ERROR:
                    case CARD_RESULT_NOCARD:
                        slot->submode_next = MEMSUB_ERROR;
                        break;
                    case CARD_RESULT_READY: {
                        DVDDiskID* disk_id = DVDGetCurrentDiskID();
                        char* dat = strstr(slot->file->stat.fileName, ".dat");
                        MemcardListEntry* entry;
                        s32 all_found;
                        s32 i;

                        /* a file of this game: each used entry with the same type prefix is found when it has no
                         * suffix (any file of the type) or when the name between the prefix and ".dat" matches the
                         * start of its suffix */
                        if (strncmp((const char*)slot->file->stat.gameName, disk_id->gameName, 4) == 0 &&
                            strncmp((const char*)slot->file->stat.company, "8P", 2) == 0) {
                            for (i = 0; i < CARD_MAX_FILE; i++) {
                                s32 prefix_len;
                                s32 n;

                                entry = &((MemcardListEntry*)slot->file->data)[i];
                                if (entry == NULL || entry->used == 0) { /* (the original tests the pointer) */
                                    continue;
                                }
                                prefix_len = (s32)strlen(entry->desc->file_name);
                                n = (s32)(dat - (slot->file->stat.fileName + prefix_len));
                                if (strncmp(slot->file->stat.fileName, entry->desc->file_name, prefix_len) != 0) {
                                    continue;
                                }
                                if (entry->name_suffix[0] == '\0') {
                                    /* any file of the type */
                                    entry->found = 1;
                                } else if (strncmp(entry->name_suffix, slot->file->stat.fileName + prefix_len, n) == 0) {
                                    entry->found = 1;
                                }
                            }
                        }
                        /* once every used entry is found, the read stops (list_file_no = CARD_MAX_FILE) */
                        all_found = 1;
                        for (i = 0; i < CARD_MAX_FILE; i++) {
                            entry = &((MemcardListEntry*)slot->file->data)[i];
                            if (entry->used != 0 && entry->found == 0) {
                                all_found = 0;
                            }
                        }
                        slot->list_file_no++;
                        if (all_found) {
                            slot->list_file_no = CARD_MAX_FILE;
                            slot->submode_next = MEMCARD_NONE;
                        }
                        break;
                    }
                    case CARD_RESULT_BUSY:
                        break;
                    default:
                        slot->submode_next = MEMSUB_HALT;
                        break;
                }
                /* an error ends the read; after the last entry (or once all are found) the end message follows */
                if (slot->submode_next == MEMSUB_ERROR) {
                    break;
                }
                if (slot->list_file_no == CARD_MAX_FILE || slot->submode_next != MEMCARD_NONE) {
                    if (slot->submode_next == MEMCARD_NONE) {
                        slot->submode_next = MEMSUB_CHECK_END;
                    }
                    break;
                }
                if (slot->submode == MEMSUB_GET_LIST_NOBAR && slot->file->result == CARD_RESULT_READY) {
                    /* the next directory entry is read at once while each entry read is readable (CARD_RESULT_READY); a
                     * free entry or another game's file (NOFILE / NOPERM) leaves the next read to the step's poll */
                    slot->file->result = CARDGetStatus(slot->chan, slot->list_file_no, &slot->file->stat);
                    if (slot->list_file_no == CARD_MAX_FILE - 1) {
                        slot->file->timeout = 0;
                    }
                    continue;
                }
                break;
            /* the end message, then the operation ends (memcard_end_update) */
            case MEMSUB_CHECK_END:
                memcard_end_update(slot);
                break;
            default:
                memcard_submode_error(slot, 7102);
                break;
        }
        break;
    }
    /* the operation's result, for memcard_get_last_result */
    if (slot->file != NULL) {
        s_memcard_last_result = slot->file->result;
    }
}

/* ---- the per-frame update ------------------------------------------------------------------- */

/* The memory card update of every frame (the main loop, while g_memcard_boot_check): probes both
 * slots, reads the buttons of the dialogs, runs the slot selection and the operations of both slots
 * (mode update, then the requested submode's start and the current submode's poll) and ends the
 * operations that are over. */
/* @orig main_rel 0x000B4AC0 */
void memcard_update(void) {
    MemcardSlot* slot;
    const PadButtons* buttons;
    s32 sector_size;
    s32 a_usable;
    s32 b_usable;
    u32 stick;
    s32 i;
    u32 chan;

    for (i = 0, slot = s_memcard_slots; i < CARD_NUM_CHANS; i++, slot++) {
        slot->card_state = (s8)CARDProbeEx(i, NULL, &sector_size);
        if (slot->card_state == CARD_RESULT_READY && sector_size != MEMCARD_BLOCK_SIZE) {
            slot->card_state = MEMCARD_RESULT_WRONG_SECTOR;
        }
        if (slot->card_state_prev != slot->card_state) {
            if (slot->card_state_prev == CARD_RESULT_READY) {
                slot->free_blocks = -1;
                slot->free_files = -1;
            }
            slot->card_state_prev = slot->card_state;
        }
    }

    a_usable = s_memcard_slots[0].card_state == CARD_RESULT_READY || s_memcard_slots[0].card_state == CARD_RESULT_BUSY;
    b_usable = s_memcard_slots[1].card_state == CARD_RESULT_READY || s_memcard_slots[1].card_state == CARD_RESULT_BUSY;
    if (!a_usable && s_memcard_active_slot == 0) {
        s_memcard_active_slot = MEMCARD_ACTIVE_NONE;
    }
    if (!b_usable && s_memcard_active_slot == 1) {
        s_memcard_active_slot = MEMCARD_ACTIVE_NONE;
    }

    /* the buttons of the controller that runs the dialogs: D-pad (or stick) in the low nibble, A / B /
     * X / Y in the high nibble */
    s_memcard_pad_pressed = 0;
    if (s_memcard_pad_port == MEMCARD_NONE) {
        buttons = &g_pad_buttons_all;
    } else {
        buttons = &g_pad_buttons[s_memcard_pad_port];
    }
    s_memcard_pad_pressed = (u8)((s_memcard_pad_pressed & 0xF0) | (buttons->pressed & 0x0F));
    s_memcard_pad_pressed = (u8)((s_memcard_pad_pressed & 0x0F) | ((buttons->pressed >> 4) & 0xF0));
    stick = buttons->stick_pressed & 0x0F;
    if (stick != 0) {
        s_memcard_pad_pressed = (u8)((s_memcard_pad_pressed & 0xF0) | stick);
    }

    if (s_memcard_select_cursor != MEMCARD_NONE) {
        if (s_memcard_select_cursor == MEMCARD_SELECT_ASK) {
            if (s_memcard_active_slot == 0 || s_memcard_active_slot == 1) {
                s_memcard_select_cursor = s_memcard_active_slot;
            } else {
                s_memcard_select_cursor = 0;
            }
            s_memcard_select_state = 0;
            s_memcard_pending_slot.flags &= ~MEMCARD_SLOT_WAIT;
        }
        memcard_slot_select_update();
        if (s_memcard_select_cursor != MEMCARD_NONE) {
            return;
        }
    }

    for (chan = 0, slot = s_memcard_slots; chan < CARD_NUM_CHANS; chan++, slot++) {
        if (slot->mode == MEMCARD_NONE) {
            continue;
        }
        g_memcard_mode_update[slot->mode](slot);
        if (slot->mode == MEMCARD_MODE_END) {
            memcard_slot_end(slot);
            memcard_slot_release(slot);
            continue;
        }

        if (slot->detached) {
            /* the card was pulled out (memcard_detach_callback) */
            slot->detached = 0;
            if (slot->work_area != NULL) {
                while (CARDUnmount(slot->chan) == CARD_RESULT_BUSY) {
                    /* port: safe point - the running card call completes as a posted event */
                    OSRestoreInterrupts(OSDisableInterrupts());
                }
                alloc_free(g_main_heap, slot->work_area, "memcard.c", 7643);
                slot->work_area = NULL;
            }
            slot->flags &= ~MEMCARD_SLOT_PROGRESS;
            if (slot->submode == MEMSUB_ERROR && !(slot->file->flags & MEMCARD_FILE_FLAG_NO_RETRY) &&
                !(slot->file->flags & MEMCARD_FILE_FLAG_DELETE_OFFER)) {
                slot->retry_submode = MEMSUB_MOUNT;
            } else {
                slot->file->result = MEMCARD_RESULT_CARD_REMOVED;
                slot->submode_next = MEMSUB_ERROR;
                slot->retry_submode = MEMSUB_MOUNT;
            }
            slot->file->flags &= ~MEMCARD_FILE_FLAG_FORMAT_OFFER;
            slot->file->flags &= ~MEMCARD_FILE_FLAG_DELETE_OFFER;
            if (slot->mode == MEMMODE_LIST_AND_LOAD) {
                if (s_memcard_buffers_swapped) {
                    void* data = slot->file->data;

                    slot->file->data = slot->file->read_buf;
                    slot->file->read_buf = data;
                    s_memcard_buffers_swapped = 0;
                }
                if (slot->file->read_buf != NULL) {
                    alloc_free(g_main_heap, slot->file->read_buf, "memcard.c", 7670);
                    slot->file->read_buf = NULL;
                }
                memcard_list_clear((s32)chan);
            }
        }

        /* a card call that makes no progress for MEMCARD_TIMEOUT frames is an I/O error */
        if (slot->file != NULL && slot->file->timeout != 0) {
            if (slot->progress_prev == slot->progress) {
                slot->file->timeout--;
            }
            slot->progress_prev = slot->progress;
            if (slot->file->timeout == 0) {
                slot->file->result = CARD_RESULT_IOERROR;
                slot->submode_next = MEMSUB_ERROR;
                slot->flags &= ~MEMCARD_SLOT_PROGRESS;
            }
        }

        if (slot->submode_next != MEMCARD_NONE) {
            slot->submode_prev = slot->submode;
            slot->submode = slot->submode_next;
            slot->submode_next = MEMCARD_NONE;
            g_memcard_sub_start[slot->submode](slot);
        }
        if (slot->submode != MEMCARD_NONE) {
            g_memcard_sub_poll[slot->submode](slot);
        }
        if (slot->mode == MEMCARD_MODE_END) {
            memcard_slot_end(slot);
            memcard_slot_release(slot);
        }
    }
}

/* Copies src to dst with the first occurrence of `find` replaced by `repl` (e.g. "SLOT" in the
 * messages by the slot's name). */
/* @orig main_rel 0x000B5258 */
void memcard_str_replace(char* dst, const char* src, const char* find, const char* repl) {
    char buf[0x400];
    char* pos;
    size_t find_len;
    size_t n;

    strcpy(buf, src);
    pos = strstr(buf, find);
    if (pos == NULL) {
        strcpy(dst, buf);
        return;
    }
    find_len = strlen(find);
    if (pos != buf) {
        n = (size_t)(pos - buf);
        strncpy(dst, buf, n);
        dst[n] = '\0';
    } else {
        dst[0] = '\0';
    }
    strcat(dst, repl);
    strcat(dst, pos + find_len);
}

/* ---- the dialogs ------------------------------------------------------------------------------ */

#define MEMCARD_COLOR(r, g, b, a) ((GXColor){(r), (g), (b), (a)})

/* The second text colour (shadow) black. */
static inline void memcard_font_shadow_black(void) {
    GXColor black = {0x00, 0x00, 0x00, 0x00};

    font_print_set_color_add(black);
}

/* The choice of two (slot A / B, yes / no) of the dialogs: the selected one pulses (cur_color, with a
 * glow of `glow`), the other is grey; then the button glyph "A" line. The same code three times in the
 * original. */
static inline void memcard_draw_choice(s32 left_selected, const char* left, const char* right, f32 y, f32 glow,
                                       GXColor sel_color, GXColor cur_color) {
    font_print_set_pos(288.0f, y);
    font_print_set_align(10);
    if (left_selected) {
        font_glow_frame_begin();
        font_print_set_color(cur_color);
        font_printf("%s", left);
        font_glow_frame_draw(sel_color, glow, 10.0f);
    } else {
        font_print_set_color(MEMCARD_COLOR(0x70, 0x70, 0x70, 0x00));
        memcard_font_shadow_black();
        font_printf("%s", left);
    }
    font_print_set_pos(352.0f, y);
    font_print_set_align(8);
    if (left_selected) {
        font_print_set_color(MEMCARD_COLOR(0x70, 0x70, 0x70, 0x00));
        memcard_font_shadow_black();
        font_printf("%s", right);
    } else {
        font_glow_frame_begin();
        font_print_set_color(cur_color);
        font_printf("%s", right);
        font_glow_frame_draw(sel_color, glow, 10.0f);
    }
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
    memcard_font_shadow_black();
    font_print_set_align(9);
    font_print_set_shadow();
    font_print_set_pos(320.0f, 350.0f);
    font_print_set_alpha(0.01f);
    font_print("A");
    font_print_reset();
}

/* The text setup shared by the dialogs: font 0x2A centred, scale 0.8 (the European languages with a
 * narrower spacing). */
static inline void memcard_dialog_font(void) {
    font_print_set_scale(0.8f, 0.8f);
    font_print_set_gap(-1.0f, 8.0f);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_add_flags(0x80000000u);
        font_print_set_space_scale(0.5f);
        font_print_set_gap(-1.0f, 4.0f);
    }
}

/* The colour of the selected choice: pulses between dark red and grey. */
static inline GXColor memcard_select_glow(void) {
    GXColor a = {0xA0, 0x50, 0x50, 0x00};
    GXColor b = {0xA0, 0xA0, 0xA0, 0x00};

    return color_pulse(&a, &b, s_memcard_frame, 1.0f);
}

/* The slot selection: "Choose the Slot ...", Slot A / Slot B. */
/* @orig main_rel 0x000B5310 */
void memcard_draw_slot_select(void) {
    GXColor sel_color;
    GXColor cur_color;
    GXColor black = {0x00, 0x00, 0x00, 0x00};
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};

    sel_color = memcard_select_glow();
    font_print_reset();
    font_print_set_font(0x2A);
    font_print_set_align(9);
    font_print_set_z(0.001f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
    font_print_clear_shadow();
    memcard_dialog_font();
    font_print_set_pos(320.0f, 152.0f);
    font_print(MEMCARD_MSG(MEMCARD_MSG_CHOOSE_SLOT));
    if (s_memcard_pending_slot.flags & MEMCARD_SLOT_WAIT) {
        /* chosen: blinks fast */
        cur_color = color_pulse(&black, &white, s_memcard_frame, 10.0f);
    } else {
        cur_color = color_pulse(&black, &white, s_memcard_frame, 1.0f);
    }
    memcard_draw_choice(s_memcard_select_cursor == 0, MEMCARD_MSG(MEMCARD_MSG_SLOT_A), MEMCARD_MSG(MEMCARD_MSG_SLOT_B),
                        280.0f, 0.105000004f, sel_color, cur_color);
}

/* The name of a slot ("Slot A" / "Slot B") for the "SLOT" in the texts. */
static inline const char* memcard_slot_name(u8 chan) {
    return (chan == 0) ? MEMCARD_MSG(MEMCARD_MSG_SLOT_A) : MEMCARD_MSG(MEMCARD_MSG_SLOT_B);
}

/* The yes / no query of MEMSUB_FORMAT_QUERY: "... OK to format the Memory Card now?". */
/* @orig main_rel 0x000B5654 */
void memcard_draw_format_query(void) {
    char text[0x410];
    GXColor sel_color;
    GXColor cur_color;
    GXColor black = {0x00, 0x00, 0x00, 0x00};
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    MemcardSlot* slot;

    sel_color = memcard_select_glow();
    slot = &s_memcard_slots[1];
    if (s_memcard_slots[0].submode == MEMSUB_FORMAT_QUERY) {
        slot = &s_memcard_slots[0];
    }
    font_print_reset();
    font_print_set_font(0x2A);
    font_print_set_align(9);
    font_print_set_z(0.001f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
    font_print_clear_shadow();
    memcard_dialog_font();
    font_print_set_pos(320.0f, 198.0f);
    memcard_str_replace(text, MEMCARD_MSG(35), "SLOT", memcard_slot_name(slot->chan));
    memcard_str_replace(text, text, "SLOT", memcard_slot_name(slot->chan));
    font_print(text);
    if (slot->flags != 0) {
        cur_color = color_pulse(&black, &white, s_memcard_frame, 10.0f);
    } else {
        cur_color = color_pulse(&black, &white, s_memcard_frame, 1.0f);
    }
    memcard_draw_choice(slot->file->cursor == 0, MEMCARD_MSG(39), MEMCARD_MSG(40), 298.0f, 0.095f, sel_color, cur_color);
}

/* The yes / no query of MEMSUB_OVERWRITE_QUERY: "There is already FILE Data ... OK to save over this
 * data?" (emblems: "The FILE Data exists in SLOT. Overwrite?"). */
/* @orig main_rel 0x000B5A3C */
void memcard_draw_overwrite_query(void) {
    char text[0x410];
    GXColor sel_color;
    GXColor cur_color;
    GXColor black = {0x00, 0x00, 0x00, 0x00};
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    MemcardSlot* slot;

    sel_color = memcard_select_glow();
    slot = &s_memcard_slots[1];
    if (s_memcard_slots[0].submode == MEMSUB_OVERWRITE_QUERY) {
        slot = &s_memcard_slots[0];
    }
    font_print_reset();
    font_print_set_font(0x2A);
    font_print_set_align(9);
    font_print_set_z(0.001f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
    font_print_clear_shadow();
    memcard_dialog_font();
    font_print_set_pos(320.0f, 192.0f);
    if (slot->file->type == MEMCARD_FILE_EMBLEM) {
        memcard_str_replace(text, MEMCARD_MSG(105), "SLOT", memcard_slot_name(slot->chan));
        memcard_str_replace(text, text, "SLOT", memcard_slot_name(slot->chan));
    } else {
        memcard_str_replace(text, MEMCARD_MSG(46), "SLOT", memcard_slot_name(slot->chan));
        memcard_str_replace(text, text, "SLOT", memcard_slot_name(slot->chan));
    }
    memcard_str_replace(text, text, "FILE", MEMCARD_MSG(slot->file->desc->kind));
    font_print(text);
    if (slot->flags != 0) {
        cur_color = color_pulse(&black, &white, s_memcard_frame, 10.0f);
    } else {
        cur_color = color_pulse(&black, &white, s_memcard_frame, 1.0f);
    }
    memcard_draw_choice(slot->file->cursor == 0, MEMCARD_MSG(39), MEMCARD_MSG(40), 280.0f, 0.095f, sel_color, cur_color);
}

/* FontSprite.vertex_func of the dialog texts: slants the glyphs (moves the top corners right by
 * vertex_param). */
/* @orig main_rel 0x000B5F00 */
void memcard_text_slant(FontSprite* sprite, FontVertex* vertices) {
    f32 slant = sprite->vertex_param;

    vertices[0].x = vertices[0].x + slant;
    vertices[1].x = vertices[1].x + slant;
}

/* The slanted text setup of the progress display (font 5). */
static inline void memcard_slant_font(void) {
    font_print_reset();
    font_print_clear_shadow();
    font_print_set_font(5);
    font_print_add_flags(0x80000000u);
    font_print_set_vertex_func((void*)memcard_text_slant);
    font_print_set_vertex_param(4.0f);
    font_print_set_space_scale(0.5f);
    font_print_set_align(9);
}

/* clamps to 0..1 (in double, as the original) */
static inline f32 memcard_clamp01(f64 x) {
    f64 r;

    if (x < 0.0) {
        r = 0.0;
    } else if (x > 1.0) {
        r = 1.0;
    } else {
        r = x;
    }
    return (f32)r;
}

/* One line of the progress display: "PHASEn", the bar (bitmap 0x10 scaled by the phase's progress
 * in its frame, bitmap 0xB) and WAIT / NOW / OK. */
static inline void memcard_draw_phase(const char* label, f32 y, f32 phase, f64 bar_left, f64 label_x, f64 state_x,
                                      s32 state_color) {
    FontSprite sprite;

    memcard_slant_font();
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_z(0.09f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0x60, 0x00));
    font_print_set_pos((f32)label_x, y);
    font_printf(label);
    sprite = g_font_sprite_default;
    sprite.id = 0xB;
    sprite.x = 320.0f;
    sprite.y = y;
    sprite.flags = 0xA;
    sprite.z = 0.09f;
    sprite_put_frame(&sprite, 258.0f, 17.0f, 8.0f, 8.0f);
    sprite = g_font_sprite_default;
    sprite.id = 0x10;
    sprite.x = (f32)bar_left;
    sprite.y = y;
    sprite.flags = 9;
    sprite.scale_x = 15.625f * phase;
    sprite.scale_y = 0.5625f;
    sprite.z = 0.09f;
    sprite_put(&sprite);
    memcard_slant_font();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(0.09f);
    if (state_color) {
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0x60, 0x00));
    }
    font_print_set_pos((f32)state_x, y);
    if (0.0f == phase) {
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        font_printf("WAIT");
    } else if (phase < 1.0f) {
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        font_printf("NOW");
    } else {
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xA0, 0xA0, 0x00));
        font_printf("OK");
    }
}

/* The progress display of a card access ("NOW SAVING" etc., three phases with bars, then "ACCESS
 * COMPLETE"); the phases split the slot's progress (0..1). */
/* @orig main_rel 0x000B5F20 */
void memcard_draw_progress(void) {
    MemcardSlot* slot;
    s32 msg;
    f32 progress;
    f32 p;
    f32 phase1;
    f32 phase2;
    f32 phase3;
    f32 fade;
    f32 t;
    f64 bar_left;
    f64 label_x;
    f64 state_x;

    slot = &s_memcard_slots[1];
    if (s_memcard_slots[0].flags & MEMCARD_SLOT_PROGRESS) {
        slot = &s_memcard_slots[0];
    }
    if (slot->mode == MEMMODE_LIST_AND_LOAD) {
        msg = 68; /* "NOW MAKING LIST" */
    } else if (slot->mode == MEMMODE_CHECK) {
        msg = 69; /* "NOW CHECKING" */
    } else {
        switch (slot->submode) {
            case MEMSUB_FORMAT:
                msg = 66; /* "NOW FORMATTING" */
                break;
            case MEMSUB_SAVE_TMP:
            case MEMSUB_SAVE_SECTOR_TMP:
            case MEMSUB_SAVE_HEADER_TMP:
                msg = 67; /* "NOW SAVING" */
                break;
            case MEMSUB_GET_LIST:
                msg = 68;
                break;
            default:
                msg = 67;
                break;
        }
    }
    font_print_reset();
    font_print_set_font(0x2A);
    font_print_set_align(9);
    font_print_set_z(1e-7f);
    font_print_clear_shadow();
    memcard_dialog_font();

    progress = slot->progress;
    if (slot->mode == MEMMODE_SAVE || slot->mode == MEMMODE_SAVE_SECTOR) {
        p = 1.8 * progress;
        progress = memcard_clamp01(p);
    }
    if (slot->mode == MEMMODE_LIST_AND_LOAD) {
        p = 1.3 * progress;
        progress = memcard_clamp01(p);
    }
    phase1 = memcard_clamp01(progress / 0.5);
    phase2 = memcard_clamp01((progress - 0.5) / 0.2);
    phase3 = memcard_clamp01((progress - 0.7) / 0.3);

    /* a sound when a phase completes */
    if (phase1 < 0.5f) {
        s_memcard_progress_se = 0;
    }
    if (phase1 >= 1.0f && !(s_memcard_progress_se & 1)) {
        sound_se_play_unmuted(0xA9010300u);
        s_memcard_progress_se |= 1;
    }
    if (phase2 >= 1.0f && !(s_memcard_progress_se & 2)) {
        sound_se_play_unmuted(0xA9010300u);
        s_memcard_progress_se |= 2;
    }
    if (phase3 >= 1.0f && !(s_memcard_progress_se & 4)) {
        sound_se_play_unmuted(0xA9010300u);
        s_memcard_progress_se |= 4;
    }

    if (phase3 < 1.0f) {
        if ((g_main_loop_count & 0x3F) < 0x30) { /* blinking */
            memcard_slant_font();
            font_print_set_pos(320.0f, 225.0f);
            font_print_set_z(0.09f);
            font_print_set_color(MEMCARD_COLOR(0xF0, 0xF0, 0xF0, 0x00));
            font_printf(MEMCARD_MSG(msg));
        }
        s_memcard_complete_timer = 0;
    } else {
        if (++s_memcard_complete_timer == 10) {
            sound_se_play_unmuted(0xA9010B00u);
        }
        t = (f32)s_memcard_complete_timer / 10.0f;
        fade = 0.0f;
        if (!(t < fade)) {
            fade = 1.0f;
            if (!(t > fade)) {
                fade = t;
            }
        }
        memcard_slant_font();
        font_print_set_pos(320.0f, 225.0f);
        fade = fade * fade;
        font_print_set_alpha(fade);
        font_print_set_z(0.09f);
        font_print_set_color(MEMCARD_COLOR(0x90, 0x90, 0xFF, 0x00));
        font_print_set_scale(1.0f, fade);
        font_printf("ACCESS COMPLETE");
        font_print_set_scale(1.0f, 1.0f);
    }

    bar_left = 320.0f - 125.0;
    label_x = bar_left - 45.0;
    state_x = 40.0 + (125.0 + 320.0f);
    memcard_draw_phase("PHASE1", 310.0f, phase1, bar_left, label_x, state_x, 1);
    /* (the third line sets no colour before its state text) */
    memcard_draw_phase("PHASE2", 340.0f, phase2, bar_left, label_x, state_x, 1);
    memcard_draw_phase("PHASE3", 370.0f, phase3, bar_left, label_x, state_x, 0);

    /* the line under the display (the "A" glyph stretched) */
    font_print_set_scale(10.416667f, 1.0f);
    font_print_set_pos(320.0f, 380.0f);
    font_print_set_alpha(0.01f);
    font_printf("A");
}

/* The opening of a dialog: the first 10 frames (counted in *timer) it slides in from the right and
 * fades in, with a sound at the start. */
static inline void memcard_dialog_open(s32* timer) {
    f32 t;

    if (*timer <= 10) {
        if (*timer == 0) {
            sound_se_play_unmuted(0xA9010600u);
        }
        t = (f32)*timer / 10.0f;
        sprite_set_global_offset((s32)(320.0f * (1.0f - t) * (1.0f - t)), 0);
        sprite_set_global_alpha(t * t);
    } else {
        sprite_set_global_offset(0, 0);
        sprite_set_global_alpha(1.0f);
    }
    (*timer)++;
}

/* The end of a dialog: the window frame, then the 2D offset and fade are reset. */
static inline void memcard_dialog_frame(void) {
    GXColor color = {0xFF, 0xFF, 0xFF, 0x00};

    color.a = 0xFF;
    font_frame_draw(&color, 40.0f);
    sprite_set_global_offset(0, 0);
    sprite_set_global_alpha(1.0f);
}

/* Whether the "Accessing the Memory Card ..." line is shown: an operation runs on a slot that shows no
 * end message (in a load, also not MEMCARD_SLOT_LOAD_HIDDEN). Bit 0: slot A. */
static inline s32 memcard_access_text_shown(void) {
    s32 shown = 0;
    u8 busy = memcard_get_busy();

    if (busy & 1) {
        if (s_memcard_slots[0].mode == MEMMODE_LOAD) {
            if (!(s_memcard_slots[0].flags & MEMCARD_SLOT_LOAD_HIDDEN) && !(s_memcard_slots[0].flags & MEMCARD_SLOT_MESSAGE)) {
                shown |= 1;
            }
        } else if (!(s_memcard_slots[0].flags & MEMCARD_SLOT_MESSAGE)) {
            shown |= 1;
        }
    }
    if (busy & 2) {
        if (s_memcard_slots[1].mode == MEMMODE_LOAD) {
            if (!(s_memcard_slots[1].flags & MEMCARD_SLOT_LOAD_HIDDEN) && !(s_memcard_slots[1].flags & MEMCARD_SLOT_MESSAGE)) {
                shown |= 1;
            }
        } else if (!(s_memcard_slots[1].flags & MEMCARD_SLOT_MESSAGE)) {
            shown |= 1;
        }
    }
    return shown;
}

/* The steps of a load that are about formatting (their access line is message 71, not 70). */
static inline s32 memcard_submode_is_format(u8 submode) {
    return submode == MEMSUB_FORMAT_QUERY || submode == MEMSUB_FORMAT || submode == MEMSUB_FORMAT_END;
}

/* The memory card dialogs, drawn every frame after the game (main loop, while g_memcard_boot_check;
 * memcard_show_error): the slot selection, the queries, the progress display or the messages of the
 * slots, each in a window that slides in. Nothing while an operation runs without messages. */
/* @orig main_rel 0x000B6B28 */
void memcard_draw(void) {
    char text[0x400];
    char msg_text[0x400];
    char num[0x10];
    char num2[0x10];
    s32 msg[CARD_NUM_CHANS];
    s32 msg2[CARD_NUM_CHANS];
    s32 kind[CARD_NUM_CHANS];
    MemcardSlot* slot;
    u32 file_flags;
    u32 other_flags;
    u32 shown;
    s32 idx;
    s32 access_msg;
    s32 access_kind;
    u8 busy;

    text[0] = '\0'; /* port: only read when memcard_access_text_shown(), which also wrote it */
    if (g_game_mode == MD_STORY && memcard_get_busy() != 0) {
        sprite_queue_draw();
    }
    s_memcard_frame++;
    font_frame_begin();
    font_set_proportional(1);
    font_set_spacing(1.5f);

    if (s_memcard_active_slot != MEMCARD_ACTIVE_NONE) {
        slot = &s_memcard_slots[s_memcard_active_slot];
        if (slot->file != NULL) {
            if ((slot->file->flags & MEMCARD_FILE_FLAG_QUIET_END) && slot->submode != MEMSUB_ERROR &&
                slot->submode != MEMSUB_FORMAT_QUERY && slot->submode != MEMSUB_NOSAVE_EXIT) {
                sprite_set_global_offset(0, 0);
                sprite_set_global_alpha(1.0f);
                return;
            }
            if ((slot->file->flags & MEMCARD_FILE_FLAG_SILENT) && slot->submode == MEMSUB_ERROR) {
                sprite_set_global_offset(0, 0);
                sprite_set_global_alpha(1.0f);
                return;
            }
        }
    }

    if (s_memcard_select_cursor != MEMCARD_NONE && s_memcard_select_cursor != MEMCARD_SELECT_ASK) {
        memcard_dialog_open(&s_memcard_select_timer);
        memcard_draw_slot_select();
        memcard_dialog_frame();
        return;
    }
    s_memcard_select_timer = 0;

    /* the "Accessing the Memory Card in SLOT" line */
    if (memcard_access_text_shown()) {
        font_print_reset();
        font_print_set_font(0x2A);
        font_print_set_align(9);
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        font_print_set_z(1e-7f);
        font_print_clear_shadow();
        memcard_dialog_font();
        access_msg = 0;
        access_kind = 'O';
        busy = memcard_get_busy();
        if (busy & 1) {
            if (s_memcard_slots[0].mode == MEMMODE_LOAD && !memcard_submode_is_format(s_memcard_slots[0].submode)) {
                access_msg = 1;
            }
            if (s_memcard_slots[0].file != NULL) {
                access_kind = s_memcard_slots[0].file->desc->kind;
            }
        } else if (busy & 2) {
            /* (the original tests the step of slot A here too) */
            if (s_memcard_slots[1].mode == MEMMODE_LOAD && !memcard_submode_is_format(s_memcard_slots[0].submode)) {
                access_msg = 1;
            }
            if (s_memcard_slots[1].file != NULL) {
                access_kind = s_memcard_slots[1].file->desc->kind;
            }
        }
        access_msg = access_msg ? 70 : 71;
        busy = memcard_get_busy();
        if (busy & 1) {
            if (s_memcard_slots[0].file->type == MEMCARD_FILE_EMBLEM && s_memcard_slots[0].mode == MEMMODE_SAVE &&
                s_memcard_slots[0].submode == MEMSUB_OVERWRITE_QUERY) {
                access_msg = -1;
            }
        } else if (busy & 2) {
            if (s_memcard_slots[1].file->type == MEMCARD_FILE_EMBLEM && s_memcard_slots[1].mode == MEMMODE_SAVE &&
                s_memcard_slots[1].submode == MEMSUB_OVERWRITE_QUERY) {
                access_msg = -1;
            }
        }
        if (access_msg == -1) {
            text[0] = '\0';
        } else {
            memcard_str_replace(text, MEMCARD_MSG(access_msg), "FILE", MEMCARD_MSG(access_kind));
            if (busy & 1) {
                memcard_str_replace(text, text, "SLOT", MEMCARD_MSG(MEMCARD_MSG_SLOT_A));
            } else if (busy & 2) {
                memcard_str_replace(text, text, "SLOT", MEMCARD_MSG(MEMCARD_MSG_SLOT_B));
            }
        }
    }

    if (s_memcard_slots[0].submode == MEMSUB_FORMAT_QUERY || s_memcard_slots[1].submode == MEMSUB_FORMAT_QUERY) {
        memcard_dialog_open(&s_memcard_format_timer);
        if (memcard_access_text_shown()) {
            font_print_set_pos(320.0f, 120.0f);
            font_print(text);
        }
        memcard_draw_format_query();
        memcard_dialog_frame();
        return;
    }
    s_memcard_format_timer = 0;

    if (s_memcard_slots[0].submode == MEMSUB_OVERWRITE_QUERY || s_memcard_slots[1].submode == MEMSUB_OVERWRITE_QUERY) {
        memcard_dialog_open(&s_memcard_overwrite_timer);
        if (memcard_access_text_shown()) {
            slot = &s_memcard_slots[1];
            if (s_memcard_slots[0].submode == MEMSUB_OVERWRITE_QUERY) {
                slot = &s_memcard_slots[0];
            }
            if (slot->file->type == MEMCARD_FILE_EMBLEM) {
                font_print_set_pos(320.0f, 120.0f);
                font_print_set_alpha(0.0001f);
                font_print("A");
                font_print_set_alpha(1.0f);
                font_print_set_pos(320.0f, 180.0f);
                font_print(text);
            } else {
                font_print_set_pos(320.0f, 120.0f);
                font_print(text);
            }
        }
        memcard_draw_overwrite_query();
        memcard_dialog_frame();
        return;
    }
    s_memcard_overwrite_timer = 0;

    if ((s_memcard_slots[0].flags | s_memcard_slots[1].flags) & MEMCARD_SLOT_PROGRESS) {
        memcard_dialog_open(&s_memcard_progress_timer);
        if (memcard_access_text_shown()) {
            font_print_set_pos(320.0f, 120.0f);
            font_print(text);
        }
        memcard_draw_progress();
        memcard_dialog_frame();
        return;
    }
    s_memcard_progress_timer = 0;

    /* the messages of the slots (msg_id / msg_id2) */
    shown = 0;
    file_flags = 0;
    msg[0] = -1;
    msg[1] = -1;
    if (s_memcard_slots[0].msg_id != -1) {
        shown |= 1;
        msg2[0] = s_memcard_slots[0].msg_id2;
        file_flags = s_memcard_slots[0].file->flags;
        kind[0] = s_memcard_slots[0].file->desc->kind;
        msg[0] = s_memcard_slots[0].msg_id;
    }
    if (s_memcard_slots[1].msg_id != -1) {
        shown |= 2;
        msg[1] = s_memcard_slots[1].msg_id;
        file_flags |= s_memcard_slots[1].file->flags;
        msg2[1] = s_memcard_slots[1].msg_id2;
        kind[1] = s_memcard_slots[1].file->desc->kind;
    }
    if (g_save_data.msg_shown[0] != msg[0]) {
        s_memcard_msg_timer = 0;
    }
    if (g_save_data.msg_shown[1] != msg[1]) {
        s_memcard_msg_timer = 0;
    }
    g_save_data.msg_shown[0] = msg[0];
    g_save_data.msg_shown[1] = msg[1];
    memcard_dialog_open(&s_memcard_msg_timer);
    if (memcard_access_text_shown()) {
        font_print_set_pos(320.0f, 120.0f);
        font_print(text);
    }

    if (shown != 0) {
        font_print_reset();
        font_print_set_font(0x2A);
        font_print_set_align(9);
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        font_print_set_z(1e-7f);
        font_print_clear_shadow();
        memcard_dialog_font();
        if (shown < 3) {
            /* one slot */
            idx = (s32)shown - 1;
            if (msg[idx] == 42 || msg[idx] == 44) { /* the long "not enough free space" texts */
                font_print_set_scale(0.7f, 0.7f);
            }
            memcard_str_replace(msg_text, MEMCARD_MSG(msg[idx]), "SLOT",
                                (shown - 1 == 0) ? MEMCARD_MSG(MEMCARD_MSG_SLOT_A) : MEMCARD_MSG(MEMCARD_MSG_SLOT_B));
            memcard_str_replace(msg_text, msg_text, "SLOT",
                                (shown - 1 == 0) ? MEMCARD_MSG(MEMCARD_MSG_SLOT_A) : MEMCARD_MSG(MEMCARD_MSG_SLOT_B));
            memcard_str_replace(msg_text, msg_text, "FILE", MEMCARD_MSG(kind[idx]));
            slot = &s_memcard_slots[idx];
            if (slot->file != NULL) {
                sprintf(num, "%d", slot->file->free_bytes / MEMCARD_BLOCK_SIZE);
                memcard_str_replace(msg_text, msg_text, "FREE", num);
            } else {
                sprintf(num, "%d", slot->free_blocks);
                memcard_str_replace(msg_text, msg_text, "FREE", num);
            }
            if (slot->file != NULL) {
                sprintf(num2, "%d", (s32)(slot->file->file_size / MEMCARD_BLOCK_SIZE));
                memcard_str_replace(msg_text, msg_text, "REQUIRED", num2);
            }
            if (file_flags & MEMCARD_FILE_FLAG_AUTO) {
                font_print_set_pos(320.0f, 240.0f);
                font_print(msg_text);
            } else if (msg[idx] == 42 || msg[idx] == 44) {
                font_print_set_pos(320.0f, 220.0f);
                font_print(msg_text);
                font_print_set_pos(320.0f, 370.0f);
                if (msg2[idx] != -1) {
                    font_print(MEMCARD_MSG(msg2[idx]));
                }
            } else {
                font_get_line_count(msg_text);
                font_print_set_pos(320.0f, 190.0f);
                font_print(msg_text);
                font_print_set_pos(320.0f, 340.0f);
                if (msg2[idx] != -1) {
                    font_print(MEMCARD_MSG(msg2[idx]));
                }
            }
        } else {
            /* both slots */
            font_print_set_pos(320.0f, 120.0f);
            font_print(MEMCARD_MSG(msg[0]));
            /* port: the original takes the file flags of "slot shown - 1" here, i.e. a word of the
             * pending slot's file info used as a MemcardFile pointer (normally 0: the console then reads
             * low memory, which holds 0 there); natively: no flags */
            other_flags = 0;
            if (!(other_flags & MEMCARD_FILE_FLAG_AUTO)) {
                font_print_set_pos(320.0f, 200.0f);
                if (msg2[0] != -1) {
                    font_print(MEMCARD_MSG(msg2[0]));
                }
            }
            font_print_set_pos(320.0f, 280.0f);
            font_print(MEMCARD_MSG(msg[1]));
            if (!(other_flags & MEMCARD_FILE_FLAG_AUTO)) {
                font_print_set_pos(320.0f, 360.0f);
                if (msg2[1] != -1) {
                    font_print(MEMCARD_MSG(msg2[1]));
                }
            }
        }
        font_print_reset();
    }
    {
        GXColor color = {0xFF, 0xFF, 0xFF, 0x00};

        color.a = 0xFF;
        font_frame_draw(&color, 40.0f);
    }
    font_set_proportional(0);
    font_set_spacing(0.0f);
    sprite_set_global_offset(0, 0);
    sprite_set_global_alpha(1.0f);
}

/* ---- queries for the menus ------------------------------------------------------------------- */

/* Which slots run an operation (mode set): mask 1 = slot A (0), 2 = slot B (1), 4 = the pending slot;
 * 0 = all idle. */
/* @orig main_rel 0x000B7C00 */
u8 memcard_get_busy(void) {
    u8 busy = 0;

    if (s_memcard_slots[0].mode != MEMCARD_NONE) {
        busy |= 1;
    }
    if (s_memcard_slots[1].mode != MEMCARD_NONE) {
        busy |= 2;
    }
    if (s_memcard_pending_slot.mode != MEMCARD_NONE) {
        busy |= 4;
    }
    return busy;
}

/* The result stored at the end of the last operation (s_memcard_last_result; 0 = CARD_RESULT_READY). */
/* @orig main_rel 0x000B7C5C */
s32 memcard_get_last_result(void) { return s_memcard_last_result; }

/* The card state of slot 0 or 1; any other slot number gives the active slot's card state, or
 * CARD_RESULT_READY while no slot is active. */
/* @orig main_rel 0x000B7C6C */
s32 memcard_get_card_state(u8 slot_no) {
    switch (slot_no) {
        case 0:
        case 1:
            return s_memcard_slots[slot_no].card_state;
    }
    if (s_memcard_active_slot == MEMCARD_ACTIVE_NONE) {
        return CARD_RESULT_READY;
    }
    return s_memcard_slots[s_memcard_active_slot].card_state;
}

/* Returns s_memcard_done; memcard_request sets it to 0 when it sets up an operation. */
/* @orig main_rel 0x000B7CD4 */
u8 memcard_is_done(void) { return s_memcard_done; }

/* Makes the comment of a file of type `type`: other types get the type's name and "Data" from the
 * message table; the game file gets the game comment of the slot s_memcard_game_chan (empty before a
 * game file was found), with today's date in its first 8 characters. */
/* @orig main_rel 0x000B7CE4 */
void memcard_make_comment(s32 type, char* out) {
    char date[0x20];
    OSCalendarTime td;

    if (type != MEMCARD_FILE_GAME) {
        const MemcardFileDesc* desc = &s_memcard_file_descs[type];
        const char* space = (g_language == LANGUAGE_JAPANESE) ? "" : " ";

        sprintf(out, "%s%s%s", MEMCARD_MSG(desc->kind), space,
                MEMCARD_MSG(MEMCARD_MSG_DATA));
        return;
    }
    if (s_memcard_game_chan >= 0) {
        strncpy(out, s_memcard_slots[s_memcard_game_chan].game_comment, 0x20);
    } else {
        /* port: before a game file was found (slot -1) the console copied the bytes in front of the
         * slot array */
        strncpy(out, "", 0x20);
    }
    /* the date is yy/mm/dd (year % 100, month 1..12, day of the month) */
    OSTicksToCalendarTime(OSGetTime(), &td);
    sprintf(date, "%02d/%02d/%02d ", td.year % 100, td.mon + 1, td.mday);
    strncpy(out, date, 8);
}

/* Stores `text` as slot A's game comment (slot 0's game_comment). */
/* @orig main_rel 0x000B7E14 */
void memcard_set_game_comment(const char* text) {
    strncpy(s_memcard_slots[0].game_comment, text, sizeof(s_memcard_slots[0].game_comment));
}

/* 1 while the file of slot A or slot B is being written (MEMCARD_FILE_FLAG_WRITING); main_prolog passes
 * it to dvderr_set_skip_func and reset_perform asks it. */
/* @orig main_rel 0x000B7E48 */
s32 memcard_is_writing(void) {
    s32 writing = 0;

    if (s_memcard_slots[0].file != NULL && (s_memcard_slots[0].file->flags & MEMCARD_FILE_FLAG_WRITING)) {
        writing = 1;
    }
    if (s_memcard_slots[1].file != NULL && (s_memcard_slots[1].file->flags & MEMCARD_FILE_FLAG_WRITING)) {
        writing = 1;
    }
    return writing;
}

/* 1 while the slot's card_state is not CARD_RESULT_NOCARD (a card, or another device, is in the slot). */
/* @orig main_rel 0x000B7E98 */
s32 memcard_has_card(s32 slot_no) { return s_memcard_slots[slot_no].card_state != CARD_RESULT_NOCARD; }

/* A card is in the slot and no card call runs on it. */
static inline s32 memcard_slot_usable(s32 slot_no) {
    s32 usable = 0;
    s8 state = s_memcard_slots[slot_no].card_state;

    if (state != CARD_RESULT_BUSY && state != CARD_RESULT_NOCARD) {
        usable = 1;
    }
    return usable;
}

/* 1 when the slot's card state is neither busy nor no card (memcard_slot_usable). */
/* @orig main_rel 0x000B7EC4 */
s32 memcard_card_ready(s32 slot_no) { return memcard_slot_usable(slot_no); }

/* s_memcard_list_broken: memcard_mode_list_and_load_update sets it when it meets a broken file; read by
 * memcard_sub_list_end_start. */
/* @orig main_rel 0x000B7EF8 */
u8 memcard_list_had_broken(void) { return s_memcard_list_broken; }

/* 1 when the last operation's stored result is not 0 (CARD_RESULT_READY). */
/* @orig main_rel 0x000B7F08 */
s32 memcard_last_failed(void) { return s_memcard_last_result != 0; }

/* Forgets which card holds the game file: no game slot (-1), both slots' game serial numbers 0 and not valid. */
/* @orig main_rel 0x000B7F24 */
void memcard_forget_game_card(void) {
    s_memcard_game_chan = -1;
    s_memcard_slots[0].game_serial_valid = 0;
    s_memcard_slots[1].game_serial_valid = 0;
    s_memcard_slots[0].game_serial = 0;
    s_memcard_slots[1].game_serial = 0;
}

/* Copies the game card's serial number into serial[0] (upper 32 bits) and serial[1] (lower 32 bits) and
 * returns 1; without a game slot or a valid serial number both words are 0 and it returns 0. */
/* @orig main_rel 0x000B7F58 */
s32 memcard_get_game_serial(u32* serial) {
    const MemcardSlot* slot;

    if (s_memcard_game_chan == -1) {
        serial[1] = 0;
        serial[0] = 0;
        return 0;
    }
    slot = &s_memcard_slots[s_memcard_game_chan];
    if (slot->game_serial_valid == 0) {
        serial[1] = 0;
        serial[0] = 0;
        return 0;
    }
    serial[1] = (u32)slot->game_serial;
    serial[0] = (u32)(slot->game_serial >> 32);
    return 1;
}

/* The save time stored in the game data (first word of the block g_save_header points at). */
/* @orig main_rel 0x000B7FC8 */
u32 memcard_get_save_time(void) { return *g_save_header; }

/* MEMSUB_ENCODING: switches the card library between the ANSI and the Shift-JIS character set (the
 * card is formatted for the other one); chan is not used. */
/* @orig main_rel 0x000B7FDC */
void memcard_toggle_encoding(s32 chan) {
    (void)chan;
    __CARDSetFontEncode((u16)(__CARDGetFontEncode() ^ 1));
}

/* ---- synchronous card access (the title screen's check, the file browser) -------------------- */

/* Mounts the card of `chan` and checks it; returns the CARDMount result if that failed (the work
 * area is freed again), else the CARDCheck result. */
/* @orig main_rel 0x000B800C */
s32 memcard_mount_check(s32 chan) {
    MemcardSlot* slot = &s_memcard_slots[chan];
    s32 result;

    slot->work_area = alloc_malloc(g_main_heap, CARD_WORKAREA_SIZE, "memcard.c", 9581);
    while ((result = CARDMount(chan, slot->work_area, NULL)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (result != CARD_RESULT_READY && result != CARD_RESULT_BROKEN) {
        if (slot->work_area != NULL) {
            alloc_free(g_main_heap, slot->work_area, "memcard.c", 9587);
            slot->work_area = NULL;
        }
        return result;
    }
    while ((result = CARDCheck(chan)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    return result;
}

/* Unmounts the card of channel `chan` (repeats while CARDUnmount says busy) and frees the slot's mount
 * work area if it has one. */
/* @orig main_rel 0x000B80F0 */
void memcard_unmount(s32 chan) {
    MemcardSlot* slot = &s_memcard_slots[chan];

    while (CARDUnmount(chan) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (slot->work_area != NULL) {
        alloc_free(g_main_heap, slot->work_area, "memcard.c", 9612);
        slot->work_area = NULL;
    }
}

/* Opens <prefix><suffix> on the mounted card (the name is built in `name`); returns 1 if it
 * exists. */
static inline s32 memcard_file_exists(s32 chan, MemcardSlot* slot, char* name, const char* prefix, const char* suffix) {
    s32 result;

    strcpy(name, prefix);
    strcat(name, suffix);
    while ((result = CARDOpen(chan, name, &slot->file_info)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (result != CARD_RESULT_READY) {
        return 0;
    }
    while (CARDClose(&slot->file_info) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    return 1;
}

/* Which of the game file and the garage file are on the mounted card (also as an unfinished save,
 * ".000"): 1 << MEMCARD_FILE_GAME / MEMCARD_FILE_GARAGE. */
/* @orig main_rel 0x000B8170 */
u32 memcard_find_game_files(s32 chan) {
    char name[0x40];
    char name_tmp[0x40];
    MemcardSlot* slot = &s_memcard_slots[chan];
    const char* prefix;
    u32 found = 0;

    prefix = s_memcard_file_descs[MEMCARD_FILE_GAME].file_name;
    if (memcard_file_exists(chan, slot, name, prefix, ".dat")) {
        found |= 1 << MEMCARD_FILE_GAME;
    } else if (memcard_file_exists(chan, slot, name_tmp, prefix, ".000")) {
        found |= 1 << MEMCARD_FILE_GAME;
    } else {
        found &= ~(1u << MEMCARD_FILE_GAME);
    }
    prefix = s_memcard_file_descs[MEMCARD_FILE_GARAGE].file_name;
    if (memcard_file_exists(chan, slot, name, prefix, ".dat")) {
        found |= 1 << MEMCARD_FILE_GARAGE;
    } else if (memcard_file_exists(chan, slot, name_tmp, prefix, ".000")) {
        found |= 1 << MEMCARD_FILE_GARAGE;
    } else {
        found &= ~(1u << MEMCARD_FILE_GARAGE);
    }
    return found;
}

/* Reads the free space of the mounted card into the slot (blocks; -1 if unknown). */
static inline void memcard_slot_read_free(s32 chan, MemcardSlot* slot) {
    s32 result;

    while ((result = CARDFreeBlocks(chan, &slot->free_blocks, &slot->free_files)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (result != CARD_RESULT_READY) {
        slot->free_blocks = -1;
        slot->free_files = -1;
    } else {
        slot->free_blocks /= MEMCARD_BLOCK_SIZE;
    }
}

/* The blocks a new file of `type` needs (header included; for the variable-size types their usual
 * size), negative if the slot does not have them or no free directory entry. */
static inline s32 memcard_type_blocks(const MemcardSlot* slot, s32 type) {
    const MemcardFileDesc* desc = &s_memcard_file_descs[type];
    s32 blocks;

    blocks = (s32)((desc->data_size + sizeof(MemcardFileHeader) + MEMCARD_BLOCK_SIZE - 1) & ~(MEMCARD_BLOCK_SIZE - 1)) /
             MEMCARD_BLOCK_SIZE;
    if (desc->data_size == 0) {
        if (desc->type == MEMCARD_FILE_EMBLEM) {
            blocks = 3;
        } else if (desc->type == MEMCARD_FILE_REPLAY) {
            blocks = 13;
        } else if (desc->type == MEMCARD_FILE_GHOST) {
            blocks = 3;
        }
    }
    if (slot->free_files <= 0) {
        blocks = -blocks;
    } else if (slot->free_blocks - blocks < 0) {
        blocks = -blocks;
    }
    return blocks;
}

/* The end of memcard_check_space: non-zero if a file type the game still has to create (not on the
 * card yet) does not fit, or no directory entry is free. The emblem maker only needs the emblem
 * space. */
static inline s32 memcard_space_missing(s32 chan, const MemcardSlot* slot) {
    const s32* needed = s_memcard_blocks_needed[chan];
    u32 found = s_memcard_found_files[chan];

    if (g_game_submode == SMD_CUST_EMB_MAKER) {
        if (needed[MEMCARD_FILE_EMBLEM] < 0 && !(found & (1 << MEMCARD_FILE_EMBLEM))) {
            return 1;
        }
        return slot->free_files <= 0;
    }
    if (needed[MEMCARD_FILE_GAME] < 0 && !(found & (1 << MEMCARD_FILE_GAME))) {
        return 1;
    }
    if (needed[MEMCARD_FILE_GARAGE] < 0 && !(found & (1 << MEMCARD_FILE_GARAGE))) {
        return 1;
    }
    if (needed[MEMCARD_FILE_GHOST] < 0 && !(found & (1 << MEMCARD_FILE_GHOST))) {
        return 1;
    }
    if (needed[MEMCARD_FILE_EMBLEM] < 0 && !(found & (1 << MEMCARD_FILE_EMBLEM))) {
        return 1;
    }
    if (needed[MEMCARD_FILE_REPLAY] < 0 && !(found & (1 << MEMCARD_FILE_REPLAY))) {
        return 1;
    }
    return slot->free_files <= 0;
}

/* Mounts the card of the slot, reads its free space and which game files are on it, computes the
 * blocks each file type needs (memcard_get_space_info, the free-space dialog) and unmounts it. */
static inline s32 memcard_check_space_of(s32 chan) {
    MemcardSlot* slot = &s_memcard_slots[chan];
    s32* needed;

    if (memcard_mount_check(chan) != CARD_RESULT_READY) {
        memcard_unmount(chan);
        return 0;
    }
    memcard_slot_read_free(chan, slot);
    s_memcard_found_files[chan] = memcard_find_game_files(chan);
    needed = s_memcard_blocks_needed[chan];
    needed[MEMCARD_FILE_GAME] = memcard_type_blocks(slot, MEMCARD_FILE_GAME);
    needed[MEMCARD_FILE_GARAGE] = memcard_type_blocks(slot, MEMCARD_FILE_GARAGE);
    needed[MEMCARD_FILE_GHOST] = memcard_type_blocks(slot, MEMCARD_FILE_GHOST);
    needed[MEMCARD_FILE_EMBLEM] = memcard_type_blocks(slot, MEMCARD_FILE_EMBLEM);
    needed[MEMCARD_FILE_REPLAY] = memcard_type_blocks(slot, MEMCARD_FILE_REPLAY);
    memcard_unmount(chan);
    return memcard_space_missing(chan, slot);
}

/* Checks the card in slot `chan` for the space the game's files need; returns non-zero if
 * something does not fit (the caller then shows the free-space dialog, memcard_space_dialog_draw);
 * 0 also if there is no usable card. */
/* @orig main_rel 0x000B8338 */
s32 memcard_check_space(s32 chan) {
    s_memcard_space_timer = 0;
    s_memcard_space_start = 1;
    s_memcard_space_chan = (u8)chan;
    if (!memcard_slot_usable(chan)) {
        return 0;
    }
    return memcard_check_space_of(chan);
}

/* memcard_check_space for the active slot (0 if neither slot has a usable card or none is
 * active). */
/* @orig main_rel 0x000B88C4 */
s32 memcard_check_space_active(void) {
    u8 chan;

    s_memcard_space_timer = 0;
    s_memcard_space_start = 1;
    if (!memcard_slot_usable(0) && !memcard_slot_usable(1)) {
        return 0;
    }
    chan = s_memcard_active_slot;
    if (chan > 1) {
        return 0;
    }
    return memcard_check_space_of(chan);
}

/* After memcard_check_space: whether a file of `type` is on the checked card (non-zero) and the
 * card's free blocks and directory entries. */
/* @orig main_rel 0x000B8E84 */
void memcard_get_space_info(s32 type, u8* found, s32* free_blocks, s32* free_files) {
    *found = (u8)((1 << type) & s_memcard_found_files[s_memcard_space_chan]);
    *free_blocks = s_memcard_slots[s_memcard_space_chan].free_blocks;
    *free_files = s_memcard_slots[s_memcard_space_chan].free_files;
}

/* One line of the free-space dialog: the type's name, "1 File and ... Blocks" and the blocks it
 * needs. */
static inline void memcard_space_line(s32 x_off, s32 y, s32 name_msg, const char* blocks) {
    font_print_set_pos((f32)(x_off + 130), (f32)y);
    font_printf(MEMCARD_MSG(name_msg));
    font_print_set_pos((f32)(x_off + 255), (f32)y);
    font_printf(MEMCARD_MSG(87));
    font_print_set_pos((f32)(x_off + 360), (f32)y);
    font_printf(blocks);
}

/* A file type the game still has to create on the checked card (not there yet) but which does not
 * fit (memcard_check_space). */
static inline s32 memcard_type_missing(s32 chan, s32 type) {
    return s_memcard_blocks_needed[chan][type] < 0 && !(s_memcard_found_files[chan] & (1 << type));
}

/* The free-space warning after memcard_check_space found too little space on the card in `chan`
 * ("WARNING", the types that do not fit and the blocks they need); slides in, closes with A after
 * it is fully open and returns 1 once it has slid out again. */
/* @orig main_rel 0x000B8EDC */
s32 memcard_space_dialog_draw(s32 chan) {
    f32 t;
    s32 x_off;
    s32 y;
    s32 count;
    GXColor frame_color;

    t = (f32)s_memcard_space_timer / 15.0f;
    t = t * t;
    if (s_memcard_space_start) {
        x_off = (s32)(320.0f * (1.0f - t));
    } else {
        x_off = (s32)(320.0f * -(1.0f - t));
    }
    font_frame_begin();
    font_set_proportional(1);
    font_set_spacing(1.5f);

    /* "WARNING" (blinks) */
    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
    font_print_clear_shadow();
    font_print_set_font(5);
    font_print_add_flags(0x80000000u);
    font_print_set_vertex_func((void*)memcard_text_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_space_scale(0.5f);
    font_print_set_align(9);
    font_print_set_pos((f32)(x_off + 320), 100.0f);
    font_print_set_z(0.09f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0x40, 0x20, 0x00));
    font_print_set_scale(1.1111112f, 1.1111112f);
    if ((g_main_loop_count & 0x3F) < 0x30) {
        font_print_set_alpha(t);
    } else {
        font_print_set_alpha(0.01f * t);
    }
    font_printf("WARNING");

    /* "There is not enough free space on the Memory Card in %s ..." */
    font_print_reset();
    font_print_set_gap(0.0f, 8.0f);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
        font_print_set_gap(0.0f, 3.0f);
    }
    font_print_set_shadow();
    font_print_set_scale(0.7f, 0.7f);
    font_print_set_align(9);
    font_print_set_alpha(t);
    font_print_set_pos((f32)(x_off + 320), 185.0f);
    if (chan == 0) {
        font_printf(MEMCARD_MSG(86), MEMCARD_MSG(MEMCARD_MSG_SLOT_A));
    } else {
        font_printf(MEMCARD_MSG(86), MEMCARD_MSG(MEMCARD_MSG_SLOT_B));
    }

    /* the lines of the missing types, centred around y 330 */
    count = 0;
    if (memcard_type_missing(chan, MEMCARD_FILE_GAME)) {
        count = 1;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_GARAGE)) {
        count++;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_GHOST)) {
        count++;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_EMBLEM)) {
        count++;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_REPLAY)) {
        count++;
    }
    y = 330 - ((count - 1) * 25) / 2;
    font_print_set_align(8);
    font_print_set_scale(0.7f, 0.7f);
    if (memcard_type_missing(chan, MEMCARD_FILE_GAME) && g_game_submode != SMD_CUST_EMB_MAKER) {
        memcard_space_line(x_off, y, 85, "/bcffa0a0/      \x82S/bcffffff/"); /* 4 */
        y += 25;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_GARAGE) && g_game_submode != SMD_CUST_EMB_MAKER) {
        memcard_space_line(x_off, y, 84, "/bcffa0a0/    \x82P\x82W/bcffffff/"); /* 18 */
        y += 25;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_GHOST) && g_game_submode != SMD_CUST_EMB_MAKER) {
        memcard_space_line(x_off, y, 83, "/bcffa0a0/      \x82R/bcffffff/"); /* 3 */
        y += 25;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_EMBLEM)) {
        memcard_space_line(x_off, y, 82, "/bcffa0a0/      \x82R/bcffffff/"); /* 3 */
        y += 25;
    }
    if (memcard_type_missing(chan, MEMCARD_FILE_REPLAY) && g_game_submode != SMD_CUST_EMB_MAKER) {
        memcard_space_line(x_off, y, 81, "/bcffa0a0/\x82R\x81`\x82P\x82R/bcffffff/"); /* 3 - 13 */
    }

    frame_color = MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00);
    frame_color.a = (u8)(s32)(255.0f * t);
    font_frame_draw(&frame_color, 40.0f);
    font_set_proportional(0);
    font_set_spacing(0.0f);

    if (s_memcard_space_start) {
        if (s_memcard_space_timer++ >= 15) {
            s_memcard_space_timer = 15;
        }
        if ((g_pad_buttons[0].pressed & PAD_BUTTON_A) && s_memcard_space_timer >= 15) {
            s_memcard_space_start = 0;
        }
    } else if (s_memcard_space_timer-- < 0) {
        return 1;
    }
    return 0;
}

/* Shows the error message of `result` for an operation `mode` on a file of `type` in slot `chan`
 * at once, without running it (the option menu): one frame of memcard_draw with the message of
 * memcard_sub_error_start. */
/* @orig main_rel 0x000B9904 */
void memcard_show_error(s32 chan, u8 mode, s32 type, s32 result) {
    MemcardSlot* slot = &s_memcard_slots[chan];

    slot->file = alloc_calloc(g_main_heap, sizeof(MemcardFile), "memcard.c", 10052);
    slot->mode = mode;
    slot->file->result = result;
    slot->file->type = (u8)type;
    slot->file->desc = &s_memcard_file_descs[type];
    slot->file->data = alloc_calloc(g_main_heap, 0xF0, "memcard.c", 10057);
    slot->file->flags = MEMCARD_FILE_FLAG_AUTO;
    memcard_sub_error_start(slot);
    slot->msg_id2 = -1;
    memcard_draw();
    memcard_slot_end(slot);
    memcard_slot_release(slot);
    if (slot->file != NULL) {
        alloc_free(g_main_heap, slot->file, "memcard.c", 10064);
        slot->file = NULL;
    }
}

/* ---- the file browser's lists (g_memcard_lists) ----------------------------------------------- */

/* Clears the file lists of both slots. */
/* @orig main_rel 0x000B9BE0 */
void memcard_lists_init(void) {
    memcard_list_clear(0);
    memcard_list_clear(1);
}

/* (the same as memcard_lists_init; called when the lists are not needed any more) */
/* @orig main_rel 0x000B9C0C */
void memcard_lists_free(void) {
    memcard_list_clear(0);
    memcard_list_clear(1);
}

/* Empties the list of slot `chan`, freeing the loaded files. */
/* @orig main_rel 0x000B9C38 */
void memcard_list_clear(s32 chan) {
    MemcardListItem* item = g_memcard_lists[chan];
    s32 i;

    for (i = 0; i < CARD_MAX_FILE; i++, item++) {
        if (item->data != NULL) {
            alloc_free(g_main_heap, item->data, "memcard.c", 10102);
        }
        item->type = 0;
        item->name_suffix[0] = '\0';
        item->length = 0;
        item->time = 0;
        item->data = NULL;
    }
}

/* Starts listing (and loading) the files of the types `types` (1 << MEMCARD_FILE_*) on the card in
 * slot `chan` into g_memcard_lists[chan] (MEMMODE_LIST_AND_LOAD); nothing if the slot has no usable
 * card. With only one type the request names it. */
/* @orig main_rel 0x000B9CCC */
void memcard_list_request(s32 chan, u32 types) {
    MemcardRequest req;
    MemcardListItem* list;
    u32 emblem;
    u32 replay;
    u32 ghost;
    s32 count;

    if (!memcard_slot_usable(chan)) {
        return;
    }
    count = 0;
    emblem = types & (1 << MEMCARD_FILE_EMBLEM);
    if (emblem) {
        count = 1;
    }
    replay = types & (1 << MEMCARD_FILE_REPLAY);
    if (replay) {
        count++;
    }
    ghost = types & (1 << MEMCARD_FILE_GHOST);
    if (ghost) {
        count++;
    }
    mem_set_fast(&req, 0, sizeof(req));
    list = g_memcard_lists[chan];
    mem_set_fast(list, 0, sizeof(MemcardListItem));
    req.data = list;
    req.list_types = types;
    if (count == 1) {
        if (emblem) {
            req.type = MEMCARD_FILE_EMBLEM;
        } else if (ghost) {
            req.type = MEMCARD_FILE_GHOST;
        } else if (replay) {
            req.type = MEMCARD_FILE_REPLAY;
        }
    }
    memcard_request(MEMMODE_LIST_AND_LOAD, (u8)chan, &req);
}

/* ---- the file browser (replay, ghost and emblem menus) ------------------------------------------ */

/* Reads the serial number of the card in `chan` into s_memcard_card_serials (0 if the card cannot be
 * mounted or read). */
static inline void memcard_read_card_serial(s32 chan) {
    MemcardSlot* slot = &s_memcard_slots[chan];

    if (memcard_mount_check(chan) == CARD_RESULT_READY) {
        if (CARDGetSerialNo(chan, &slot->serial) != CARD_RESULT_READY) {
            slot->serial = 0;
        }
        s_memcard_card_serials[chan] = slot->serial;
    } else {
        s_memcard_card_serials[chan] = 0;
    }
    memcard_unmount(chan);
}

/* Starts a file browser: requests the icon files and notes the serial numbers of the cards in both
 * slots (a different card later makes memcard_browser_update read the list again). */
/* @orig main_rel 0x000B9DE8 */
void memcard_browser_init(MemcardBrowser* br) {
    mem_set_fast(br, 0, sizeof(MemcardBrowser));
    br->state = MEMCARD_BROWSER_PREPARE;
    br->sel_chan = -1;
    s_memcard_browser_buffer = NULL;
    br->sel_cursor = -1;
    load_request_file(s_memcard_emblem_icons[g_language], 1);
    load_request_file(s_memcard_ghost_icons[g_language], 1);
    load_request_file(s_memcard_replay_icons[g_language], 1);
    br->sort_mode = 0xFF;
    br->sort_req = 0;
    memcard_read_card_serial(0);
    memcard_read_card_serial(1);
}

/* The browser lost the list of `chan` (card removed, other card, list operation failed). */
static inline void memcard_browser_forget(MemcardBrowser* br, s32 chan) {
    memcard_list_clear(chan);
    br->listed &= ~(1 << chan);
}

/* Slot A or B of the browser: a card was put in (read its list), taken out, or a card that was in
 * is gone while the free-space check runs. Returns 1 if the update ends here (with 2). */
static inline s32 memcard_browser_watch_slot(MemcardBrowser* br, s32 chan) {
    if (br->state != MEMCARD_BROWSER_CHECK_SPACE && br->state != MEMCARD_BROWSER_SPACE_WARNING) {
        br->present_prev[chan] = br->present[chan];
        if (memcard_slot_usable(chan)) {
            br->present[chan] = 1;
        } else {
            br->present[chan] = 0;
        }
        if (br->present_prev[chan] == 0 && br->present[chan] == 0) {
            return 0;
        }
        if (br->present_prev[chan] == 0 && br->present[chan] == 1) {
            /* a card was put in: list it */
            memcard_list_clear(chan);
            memcard_read_card_serial(chan);
            memcard_list_request(chan, br->types);
            br->listed |= 1 << chan;
            br->chan = (s16)chan;
            br->sort_mode = 0xFF;
            br->sort_req = 0;
            br->state = MEMCARD_BROWSER_CHECK_SPACE;
            br->flags |= MEMCARD_BROWSER_FLAG_LISTING;
            return 1;
        }
        if (br->present_prev[chan] == 1 && br->present[chan] == 0) {
            /* the card was taken out */
            memcard_browser_forget(br, chan);
            br->result[chan] = 0;
            br->present_prev[chan] = 0;
            if (br->chan == chan) {
                br->state = MEMCARD_BROWSER_LIST;
            }
            return 1;
        }
        if (br->present_prev[chan] == 1 && br->present[chan] == 1) {
            br->flags &= ~MEMCARD_BROWSER_FLAG_LISTING;
        }
    } else if (br->present[chan] == 1 && s_memcard_slots[chan].card_state == CARD_RESULT_NOCARD) {
        memcard_browser_forget(br, chan);
        br->result[chan] = 0;
        br->present[chan] = 0;
        br->present_prev[chan] = 0;
        br->state = MEMCARD_BROWSER_PREPARE;
        br->flags &= ~MEMCARD_BROWSER_FLAG_LISTING;
        return 1;
    }
    return 0;
}

/* The replay summaries of a list (s_memcard_replay_summaries): in a race the loaded data already is
 * one, else it is read from the replay file. */
static inline void memcard_browser_summaries(s32 chan) {
    MemcardListItem* item = g_memcard_lists[chan];
    MemcardReplaySummary* summary = s_memcard_replay_summaries[chan];
    s32 i;

    for (i = 0; i < CARD_MAX_FILE; i++, item++, summary++) {
        u8 v0;
        u8 v1;
        u8 v2;
        u8 v3;
        u8 v4;
        u8 v5;
        u8 v6;
        u8 v7[3];

        if (item->type != MEMCARD_FILE_REPLAY) {
            continue;
        }
        if (g_game_mode == MD_GAME) {
            mem_copy_fast(summary, item->data, sizeof(MemcardReplaySummary));
        } else {
            replay_read_summary(item->data, &v0, &v3, &v6, &v1, &v2, &v5, &v4, v7);
            summary->course = v0;
            summary->mode = v1;
            summary->difficulty = v2;
            summary->machine = v3;
            summary->custom = v4;
            summary->parts[0] = v7[0];
            summary->parts[1] = v7[1];
            summary->parts[2] = v7[2];
        }
    }
}

/* The browser's directional input: up / down (with repeat, D-pad or stick). */
#define MEMCARD_REPEAT(btn, stick) ((g_pad_buttons[0].repeat & (btn)) || (g_pad_buttons[0].stick_repeat & (stick)))

/* Runs a file browser for a frame: follows the cards going in and out (lists them, checks their
 * free space), then the list / action menu / slot choice / delete confirmation. Returns 2 while it
 * runs, 1 when cancelled (B in the list), 0 when the player chose: the action (br->action) for the
 * entry br->sel_chan / br->sel_cursor (and the destination br->chan / br->cursor for a copy). */
/* @orig main_rel 0x000BA144 */
s32 memcard_browser_update(MemcardBrowser* br) {
    s32 n;
    s32 i;

    if (memcard_get_busy() != 0 && s_memcard_slots[br->chan].card_state == CARD_RESULT_NOCARD) {
        if (br->chan == 0) {
            br->present[0] = 0;
        } else {
            br->present[1] = 0;
        }
    }
    if (memcard_get_busy() != 0) {
        return 2;
    }

    /* another card in a slot: forget its list */
    if (memcard_slot_usable(0) && s_memcard_slots[0].serial != s_memcard_card_serials[0]) {
        s_memcard_card_serials[0] = s_memcard_slots[0].serial;
        memcard_list_clear(0);
        br->listed &= ~1;
        br->result[0] = 0;
        br->present[0] = 0;
        br->present_prev[0] = 0;
        br->state = MEMCARD_BROWSER_PREPARE;
        br->flags &= ~MEMCARD_BROWSER_FLAG_LISTING;
        return 2;
    }
    if (memcard_slot_usable(1) && s_memcard_slots[1].serial != s_memcard_card_serials[1]) {
        s_memcard_card_serials[1] = s_memcard_slots[1].serial;
        memcard_list_clear(1);
        br->listed &= ~2;
        br->result[1] = 0;
        br->present[1] = 0;
        br->present_prev[1] = 0;
        br->state = MEMCARD_BROWSER_PREPARE;
        br->flags &= ~MEMCARD_BROWSER_FLAG_LISTING;
        return 2;
    }

    /* the free space of the browser's card is not known yet */
    if (memcard_slot_usable(br->chan) && s_memcard_slots[br->chan].free_blocks == -1 &&
        s_memcard_slots[br->chan].free_files == -1) {
        memcard_check_space(br->chan);
    }

    /* the list operation of the browser's slot ended */
    if (br->flags & MEMCARD_BROWSER_FLAG_LISTING) {
        if (s_memcard_done != 0 && (br->flags & MEMCARD_BROWSER_FLAG_LISTING)) {
            if (br->chan == 0) {
                br->present[0] = 1;
            } else {
                br->present[1] = 1;
            }
        }
        br->result[br->chan] = s_memcard_last_result;
        if (s_memcard_last_result == MEMCARD_RESULT_CARD_REMOVED) {
            memcard_browser_forget(br, br->chan);
            if (br->chan == 0) {
                br->present[0] = 0;
            }
            if (br->chan == 1) {
                br->present[1] = 0;
            }
            br->flags &= ~MEMCARD_BROWSER_FLAG_LISTING;
            return 2;
        }
    }
    if (s_memcard_done == 0 && (br->flags & MEMCARD_BROWSER_FLAG_LISTING) && (br->listed & (1 << br->chan))) {
        memcard_browser_forget(br, br->chan);
        br->flags &= ~MEMCARD_BROWSER_FLAG_LISTING;
        if (s_memcard_last_result == MEMCARD_RESULT_FORMATTED) {
            if (br->chan == 0) {
                br->present_prev[0] = 0;
                br->present[0] = 0;
            } else {
                br->present_prev[1] = 0;
                br->present[1] = 0;
            }
        }
        return 2;
    }

    if (memcard_browser_watch_slot(br, 0)) {
        return 2;
    }
    if (memcard_browser_watch_slot(br, 1)) {
        return 2;
    }

    switch (br->state) {
        case MEMCARD_BROWSER_CHECK_SPACE:
            if (memcard_check_space_active() != 0 && g_game_mode != MD_REPLAY &&
                !(g_game_mode == MD_CUSTOMIZE && (br->actions & MEMCARD_ACTION_LOAD))) {
                s_memcard_space_closed = 0;
                br->state = MEMCARD_BROWSER_SPACE_WARNING;
            } else {
                br->state = MEMCARD_BROWSER_PREPARE;
            }
            break;
        case MEMCARD_BROWSER_SPACE_WARNING:
            if (s_memcard_space_closed != 0) {
                br->state = MEMCARD_BROWSER_PREPARE;
            }
            break;
        case MEMCARD_BROWSER_PREPARE:
            memcard_browser_summaries(0);
            memcard_browser_summaries(1);
            br->state = MEMCARD_BROWSER_LIST;
            break;
        case MEMCARD_BROWSER_LIST:
            br->count[0] = 0;
            br->count[1] = 0;
            for (i = 0; i < CARD_MAX_FILE; i++) {
                if (g_memcard_lists[0][i].length != 0) {
                    br->count[0]++;
                }
                if (g_memcard_lists[1][i].length != 0) {
                    br->count[1]++;
                }
            }
            /* + the "Create a new file" entry */
            br->count[0]++;
            br->count[1]++;
            if (MEMCARD_REPEAT(PAD_BUTTON_UP, PAD_STICK_UP)) {
                br->cursor--;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_DOWN, PAD_STICK_DOWN)) {
                br->cursor++;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_LEFT, PAD_STICK_LEFT)) {
                br->chan = 0;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_RIGHT, PAD_STICK_RIGHT)) {
                br->chan = 1;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            br->cursor = (s16)((br->cursor + br->count[br->chan]) % br->count[br->chan]);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play_unmuted(MEMCARD_SE_CANCEL);
                return 1;
            }
            if (!(br->listed & (1 << br->chan))) {
                break;
            }
            if (!(g_pad_buttons[0].pressed & PAD_BUTTON_A)) {
                break;
            }
            if (br->count[br->chan] - 1 == br->cursor && !(br->actions & MEMCARD_ACTION_SAVE)) {
                break;
            }
            sound_se_play_unmuted(MEMCARD_SE_DECIDE);
            br->state = MEMCARD_BROWSER_MENU;
            break;
        case MEMCARD_BROWSER_MENU:
            n = 0;
            if (br->actions & (1 << 0)) {
                n = 1;
            }
            if (br->actions & (1 << 1)) {
                n++;
            }
            if (br->actions & (1 << 2)) {
                n++;
            }
            if (br->actions & (1 << 3)) {
                n++;
            }
            if (n == 1) {
                br->sel_chan = br->chan;
                br->sel_cursor = br->cursor;
                br->action = (s8)br->actions;
                if (br->actions & MEMCARD_ACTION_DEST) {
                    br->state = MEMCARD_BROWSER_DEST;
                    break;
                }
                return 0;
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_UP, PAD_STICK_UP)) {
                br->menu_cursor--;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_DOWN, PAD_STICK_DOWN)) {
                br->menu_cursor++;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (br->menu_cursor < 0) {
                br->menu_cursor = 0;
            }
            if ((u32)br->menu_cursor > (u32)(n - 1)) {
                br->menu_cursor = n - 1;
            }
            i = 0;
            if (br->actions & (1 << 0)) {
                if (i == br->menu_cursor) {
                    br->action = 1 << 0;
                }
                i = 1;
            }
            if (br->actions & (1 << 1)) {
                if (i == br->menu_cursor) {
                    br->action = 1 << 1;
                }
                i++;
            }
            if (br->actions & (1 << 2)) {
                if (i == br->menu_cursor) {
                    br->action = 1 << 2;
                }
                i++;
            }
            if (br->actions & (1 << 3)) {
                if (i == br->menu_cursor) {
                    br->action = 1 << 3;
                }
            }
            /* a replay saved over an existing one in a race: erase it; the new-file entry: save; a
             * broken file: erase */
            if (g_game_mode == MD_GAME && (br->types & (1 << MEMCARD_FILE_REPLAY)) && br->action == MEMCARD_ACTION_SAVE &&
                br->count[br->chan] - 1 != br->cursor) {
                br->action = MEMCARD_ACTION_ERASE;
            }
            if (br->count[br->chan] - 1 == br->cursor) {
                br->action = MEMCARD_ACTION_SAVE;
            }
            if (g_memcard_lists[br->chan][br->cursor].broken != 0 && br->cursor < br->count[br->chan] - 1) {
                br->action = MEMCARD_ACTION_ERASE;
            }
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                sound_se_play_unmuted(MEMCARD_SE_DECIDE);
                br->sel_chan = br->chan;
                br->sel_cursor = br->cursor;
                if (br->action == MEMCARD_ACTION_COPY) {
                    br->state = MEMCARD_BROWSER_DEST;
                    break;
                }
                if (br->action == MEMCARD_ACTION_ERASE) {
                    br->state = MEMCARD_BROWSER_CONFIRM;
                    s_memcard_browser_confirm = 1;
                    break;
                }
                return 0;
            }
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play_unmuted(MEMCARD_SE_CANCEL);
                br->state = MEMCARD_BROWSER_LIST;
            }
            break;
        case MEMCARD_BROWSER_CONFIRM:
            /* "Are you sure you want to delete this?" yes (0) / no (1) */
            if (MEMCARD_REPEAT(PAD_BUTTON_LEFT, PAD_STICK_LEFT)) {
                s_memcard_browser_confirm = 0;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_RIGHT, PAD_STICK_RIGHT)) {
                s_memcard_browser_confirm = 1;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                s_memcard_browser_confirm = 1;
            }
            if (!(g_pad_buttons[0].pressed & PAD_BUTTON_A) && !(g_pad_buttons[0].pressed & PAD_BUTTON_B)) {
                break;
            }
            if (s_memcard_browser_confirm == 0) {
                sound_se_play_unmuted(MEMCARD_SE_DECIDE);
                return 0;
            }
            sound_se_play_unmuted(MEMCARD_SE_CANCEL);
            br->state = MEMCARD_BROWSER_MENU;
            break;
        case MEMCARD_BROWSER_DEST:
            /* the slot to copy to (its new-file entry) */
            if (MEMCARD_REPEAT(PAD_BUTTON_LEFT, PAD_STICK_LEFT)) {
                br->chan = 0;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_RIGHT, PAD_STICK_RIGHT)) {
                br->chan = 1;
                sound_se_play_unmuted(MEMCARD_SE_CURSOR);
            }
            br->cursor = (s16)(br->count[br->chan] - 1);
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                if (br->chan == br->sel_chan && br->cursor == br->sel_cursor) {
                    break;
                }
                sound_se_play_unmuted(MEMCARD_SE_DECIDE);
                return 0;
            }
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                sound_se_play_unmuted(MEMCARD_SE_CANCEL);
                br->chan = br->sel_chan;
                br->cursor = br->sel_cursor;
                br->sel_chan = -1;
                br->sel_cursor = -1;
                br->state = MEMCARD_BROWSER_LIST;
            }
            break;
        case MEMCARD_BROWSER_CHOICE:
            if (MEMCARD_REPEAT(PAD_BUTTON_UP, PAD_STICK_UP)) {
                br->menu_cursor--;
            }
            if (MEMCARD_REPEAT(PAD_BUTTON_DOWN, PAD_STICK_DOWN)) {
                br->menu_cursor++;
            }
            if (br->menu_cursor < 0) {
                br->menu_cursor = 0;
            }
            if (br->menu_cursor > 1) {
                br->menu_cursor = 1;
            }
            break;
    }
    return 2;
}

/* Exchanges two entries of a list (and their replay summaries). */
static inline void memcard_list_swap(MemcardListItem* items, MemcardReplaySummary* summaries, s32 i, s32 j) {
    MemcardListItem item = items[i];
    MemcardReplaySummary summary = summaries[i];

    items[i] = items[j];
    summaries[i] = summaries[j];
    summaries[j] = summary;
    items[j] = item;
}

/* The entries of a list with the given type. */
static inline s32 memcard_list_count_type(const MemcardListItem* items, u8 type) {
    s32 count = 0;
    s32 i;

    for (i = 0; i < CARD_MAX_FILE; i++) {
        if (items[i].type == type) {
            count++;
        }
    }
    return count;
}

/* Sorts the entries first..end-1 of a list by their time (oldest first). */
static inline void memcard_list_sort_time(MemcardListItem* items, MemcardReplaySummary* summaries, s32 first, s32 end) {
    s32 i;
    s32 j;

    for (i = first; i < end - 1; i++) {
        for (j = i + 1; j < end; j++) {
            if (items[i].time > items[j].time) {
                memcard_list_swap(items, summaries, i, j);
            }
        }
    }
}

/* Sorts both lists: ghosts, then emblems, then the rest (replays), each group by time (br is not
 * used). */
/* @orig main_rel 0x000BB974 */
void memcard_lists_sort(MemcardBrowser* br) {
    s32 chan;

    (void)br;
    for (chan = 0; chan < CARD_NUM_CHANS; chan++) {
        MemcardListItem* items = g_memcard_lists[chan];
        MemcardReplaySummary* summaries = s_memcard_replay_summaries[chan];
        s32 n = 0;
        s32 ghosts;
        s32 emblems;
        s32 replays;
        s32 i;
        s32 j;

        for (i = 0; i < CARD_MAX_FILE; i++) {
            if (items[i].length != 0) {
                n++;
            }
        }
        for (i = 0; i < n - 1; i++) {
            for (j = i + 1; j < n; j++) {
                if (items[i].type != MEMCARD_FILE_GHOST && items[j].type == MEMCARD_FILE_GHOST) {
                    memcard_list_swap(items, summaries, i, j);
                }
            }
        }
        ghosts = memcard_list_count_type(items, MEMCARD_FILE_GHOST);
        for (i = ghosts; i < n - 1; i++) {
            for (j = i + 1; j < n; j++) {
                if (items[i].type != MEMCARD_FILE_EMBLEM && items[j].type == MEMCARD_FILE_EMBLEM) {
                    memcard_list_swap(items, summaries, i, j);
                }
            }
        }
        ghosts = memcard_list_count_type(items, MEMCARD_FILE_GHOST);
        memcard_list_sort_time(items, summaries, 0, ghosts);
        emblems = memcard_list_count_type(items, MEMCARD_FILE_EMBLEM);
        memcard_list_sort_time(items, summaries, ghosts, ghosts + emblems);
        replays = memcard_list_count_type(items, MEMCARD_FILE_REPLAY);
        memcard_list_sort_time(items, summaries, ghosts + emblems, ghosts + emblems + replays);
    }
}

/* Ends a file browser: frees its buffer and, outside a race, the menu bitmaps (heap 2). */
/* @orig main_rel 0x000BC29C */
void memcard_browser_exit(void) {
    if (s_memcard_browser_buffer != NULL) {
        alloc_free(g_main_heap, s_memcard_browser_buffer, "memcard.c", 10964);
        s_memcard_browser_buffer = NULL;
    }
    if (g_game_mode != MD_GAME) {
        bitmap_pool_close(2);
        bitmap_heap_destroy(2);
    }
}

/* A colour channel of the browser's highlights: base + amp * |sin| of the frame counter (shifted by
 * `shift`). */
static inline f64 memcard_browser_wave(s32 shift) {
    return fabs(mathutil_sin((s16)((u32)s_memcard_browser_frame << shift)));
}

/* The pulsing grey of the selected row / action (r, g, b; alpha 0). */
static inline GXColor memcard_browser_pulse(void) {
    GXColor color;

    color.r = (u8)(s32)(112.0 + 64.0 * memcard_browser_wave(9));
    color.g = (u8)(s32)(112.0 + 64.0 * memcard_browser_wave(9));
    color.a = 0;
    color.b = (u8)(s32)(112.0 + 64.0 * memcard_browser_wave(9));
    return color;
}

/* The text setup of the browser's captions (font scale 0.75, the European languages narrower). */
static inline void memcard_browser_caption_font(void) {
    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
}

/* The number of blocks of a list entry, drawn in the block icon ("\x81\xA0") at the row's left. */
static inline void memcard_browser_draw_blocks(const MemcardListItem* item, s32 y_text) {
    f64 y;

    font_print_set_align(9);
    y = 0x1.0CCCCCCCCCCCCp+3 + (f64)y_text; /* 8.4 - 1 ulp, as in the original's constant pool */
    font_print_set_pos(73.0f, (f32)y);
    font_print_set_scale(0.99f, 0.9f);
    font_printf("\x81\xA0");
    font_print_set_pos(73.0f, (f32)y);
    font_print_set_scale(0.54f, 0.54f);
    font_print_set_gap(-4.0f, 0.0f);
    font_printf_fit_width("%d", 16.0f, (s32)((item->length + MEMCARD_BLOCK_SIZE - 1) >> 13));
    font_print_set_gap(-2.0f, 0.0f);
    font_print_set_align(0);
    font_print_set_scale(0.7f, 0.7f);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_gap(-1.0f, 0.0f);
    }
}

/* The machine / course / race time details of a ghost (from its race summary, or from the ghost file's
 * MemcardGhostRecord), in the browser's detail box. */
static inline void memcard_browser_ghost_details(u8 machine, u8 course, u8 time_min, u8 time_sec, u16 time_msec,
                                                 u8 custom, u8 body, u8 cockpit, u8 booster) {
    memcard_draw_machine_picture(machine, 0, 1, 0x166, 0x14A, 1.2f, 1.2f, 0.0600000024f);
    memcard_draw_course_title(course, 0xFD, 0x15E, 0.75f, 0.0600000024f);
    memcard_draw_race_time(time_min, time_sec, time_msec, 0x214, 0x176, 1.0f, 0.0600000024f);
    if (g_game_mode == MD_GAME) {
        memcard_draw_machine_name_slanted(0x214, 0x160, machine, custom, body, cockpit, booster, 0.6f, 0.0600000024f);
    } else if (machine >= 0x29 && custom != 0) {
        sel_disp_parts_icon(0x214, 0x160, 10, machine, (s16)g_language, body, cockpit, booster, 0.65f, 0.65f, 0.0600000024f);
    } else {
        sel_disp_machine_icon_ex(0x214, 0x160, 10, machine, (s16)g_language, 0, 0, 0.65f, 0.65f, 0.0600000024f);
    }
}

/* Draws a file browser (memcard_browser_update): the free-space warning, the delete confirmation,
 * the slot tabs with the free blocks, the list of the shown slot (10 rows, scrolled to the cursor),
 * the action menu and the details of the entry at the cursor. Nothing while a card operation runs or
 * a list is read. */
/* @orig main_rel 0x000BC310 */
void memcard_browser_draw(MemcardBrowser* br) {
    GXColor tab_a = {0x32, 0x00, 0x00, 0x00};
    GXColor tab_b = {0x00, 0x32, 0x00, 0x00};
    GXColor frame = {0x00, 0x00, 0x00, 0x00};
    GXColor color;
    GXColor* tab;
    char text[0x104];
    OSCalendarTime td;
    FontSprite sprite;
    MemcardListItem* list;
    MemcardListItem* item;
    const MemcardGhostSummary* ghost_summary;
    const MemcardGhostData* ghost_data;
    const MemcardReplaySummary* summary;
    s16* scroll;
    s32 blocks;
    s32 first;
    s32 idx;
    s32 n;
    s32 i;
    s32 y_box;
    s32 y_text;
    s32 y_icon;
    s32 y_name;
    s32 y_course;
    s32 y_date;
    s32 y;
    s32 save_mode;
    const char* question;
    f32 x;

    if (memcard_get_busy() != 0) {
        return;
    }
    if (br->state == MEMCARD_BROWSER_SPACE_WARNING) {
        s_memcard_space_closed = (u8)memcard_space_dialog_draw(br->chan);
        return;
    }
    if (br->flags & MEMCARD_BROWSER_FLAG_LISTING) {
        return;
    }
    if (br->state == MEMCARD_BROWSER_PREPARE) {
        return;
    }

    if (br->state == MEMCARD_BROWSER_CONFIRM) {
        /* "Are you sure you want to delete this?" yes / no */
        GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};
        GXColor glow_a = {0xA0, 0x50, 0x50, 0x00};
        GXColor glow_b = {0xA0, 0xA0, 0xA0, 0x00};
        GXColor sel_color;

        font_draw_window(&white, 320.0f, 240.0f, 300.0f, 200.0f, 0.021f);
        sel_color = color_pulse_now(&glow_a, &glow_b, 1.0f);
        font_print_reset();
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_z(0.0204999987f);
        font_print_set_align(9);
        font_print_set_pos(288.0f, 270.0f);
        font_print_set_align(10);
        if (s_memcard_browser_confirm == 0) {
            font_glow_frame_begin();
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
            font_printf("%s", MEMCARD_MSG(39));
            font_glow_frame_draw(sel_color, 0.02055f, 10.0f);
        } else {
            font_print_set_color(MEMCARD_COLOR(0x70, 0x70, 0x70, 0x00));
            memcard_font_shadow_black();
            font_printf("%s", MEMCARD_MSG(39));
        }
        font_print_set_pos(352.0f, 270.0f);
        font_print_set_align(8);
        if (s_memcard_browser_confirm == 0) {
            font_print_set_color(MEMCARD_COLOR(0x70, 0x70, 0x70, 0x00));
            memcard_font_shadow_black();
            font_printf("%s", MEMCARD_MSG(40));
        } else {
            font_glow_frame_begin();
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
            font_printf("%s", MEMCARD_MSG(40));
            font_glow_frame_draw(sel_color, 0.02055f, 10.0f);
        }
        question = MEMCARD_MSG(102);
        font_set_proportional(1);
        font_set_spacing(1.5f);
        memcard_browser_caption_font();
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_z(0.02f);
        font_print_set_align(9);
        font_print_set_pos(320.0f, 220.0f);
        font_print_set_gap(-1.0f, 8.0f);
        font_print(question);
        font_set_proportional(0);
        font_set_spacing(0.0f);
    }

    /* sort the lists when the requested order changed: by type (memcard_lists_sort) or, order 1, all
     * by time */
    if (br->sort_mode != br->sort_req) {
        br->sort_mode = br->sort_req;
        if (br->sort_mode != 1) {
            memcard_lists_sort(br);
        } else {
            s32 chan;

            for (chan = 0; chan < CARD_NUM_CHANS; chan++) {
                MemcardListItem* items = g_memcard_lists[chan];
                s32 count = 0;

                for (i = 0; i < CARD_MAX_FILE; i++) {
                    if (items[i].length != 0) {
                        count++;
                    }
                }
                memcard_list_sort_time(items, s_memcard_replay_summaries[chan], 0, count);
            }
        }
    }

    list = g_memcard_lists[br->chan];
    scroll = (br->chan == 0) ? &br->scroll[0] : &br->scroll[1];

    /* the slot tabs */
    font_print_reset();
    font_print_set_shadow();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_align(0);
    font_print_set_gap(-2.0f, 0.0f);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
        font_print_set_align(1);
        font_print_set_gap(-1.0f, 0.0f);
    }
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_pos(95.0f, 80.0f);
    } else {
        font_print_set_pos(54.0f, 80.0f);
    }
    if (br->chan == 0) {
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0x00));
    } else {
        font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0x00));
    }
    font_printf_fit_width(MEMCARD_MSG(MEMCARD_MSG_SLOT_A), 73.0f);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_pos(203.0f, 80.0f);
    } else {
        font_print_set_pos(164.0f, 80.0f);
    }
    if (br->chan == 1) {
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0x00));
    } else {
        font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0x00));
    }
    font_printf_fit_width(MEMCARD_MSG(MEMCARD_MSG_SLOT_B), 73.0f);
    font_print_set_align(0);
    font_print_set_scale(0.7f, 0.7f);

    /* the free (and needed) blocks */
    if (s_memcard_slots[br->chan].card_state == CARD_RESULT_READY) {
        if (br->actions & MEMCARD_ACTION_SAVE) {
            blocks = 0; /* port: the console prints an uninitialised value if no listed type matches */
            if (br->types & (1 << MEMCARD_FILE_GHOST)) {
                blocks = 3;
            } else if (br->types & (1 << MEMCARD_FILE_EMBLEM)) {
                blocks = 3;
            } else if (br->types & (1 << MEMCARD_FILE_REPLAY)) {
                rep_memcard_get_replay(&blocks); /* the size of the replay to save */
                blocks = (s32)(((u32)blocks + sizeof(MemcardFileHeader) + MEMCARD_BLOCK_SIZE - 1) & ~(MEMCARD_BLOCK_SIZE - 1));
                blocks = blocks / MEMCARD_BLOCK_SIZE;
                if (blocks < 3) {
                    blocks = 3;
                }
            }
            font_print_set_pos(280.0f, 80.0f);
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
            if (s_memcard_slots[br->chan].free_blocks >= 0) {
                font_printf_fit_width(MEMCARD_MSG(110), 300.0f, blocks, s_memcard_slots[br->chan].free_blocks);
            }
        } else {
            font_print_set_pos(300.0f, 80.0f);
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
            if (s_memcard_slots[br->chan].free_blocks >= 0) {
                font_printf_fit_width(MEMCARD_MSG(109), 300.0f, s_memcard_slots[br->chan].free_blocks);
            }
        }
    }

    /* the window */
    memcard_browser_draw_tab(0x25, 0x46, 0x70, 0x23, &tab_a);
    memcard_browser_draw_tab(0x93, 0x46, 0x70, 0x23, &tab_b);
    tab = &tab_b;
    if (br->chan == 0) {
        tab = &tab_a;
    }
    memcard_browser_draw_list_frame(0x25, 0x69, 0xDC, 0xD9, tab, br->chan);
    memcard_browser_draw_info_frame(0x101, 0x69, 0x174, 0xD9, tab);

    /* the list operation failed: its message */
    if (br->result[br->chan] != 0 && memcard_slot_usable(br->chan)) {
        s32 msg;

        memcard_browser_caption_font();
        font_print_set_shadow();
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0x00));
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_pos(333.0f, 215.0f);
        font_print_set_align(9);
        font_print_set_gap(0.0f, 8.0f);
        font_set_proportional(1);
        font_set_spacing(1.5f);
        if (br->result[br->chan] == CARD_RESULT_WRONGDEVICE) {
            msg = 75; /* "The device in SLOT is not supported." */
        } else if (br->result[br->chan] == CARD_RESULT_ENCODING || br->result[br->chan] == MEMCARD_RESULT_FORMAT_DECLINED) {
            msg = 34; /* "... is corrupted and must be formatted." */
        } else if (br->result[br->chan] == CARD_RESULT_BROKEN) {
            msg = 54; /* "The F-ZERO GX FILE Data ... must be deleted." */
        } else {
            msg = 31; /* "... is damaged and cannot be used." */
        }
        if (br->chan == 0) {
            memcard_str_replace(text, MEMCARD_MSG(msg), "SLOT", MEMCARD_MSG(MEMCARD_MSG_SLOT_A));
        } else if (br->chan == 1) {
            memcard_str_replace(text, MEMCARD_MSG(msg), "SLOT", MEMCARD_MSG(MEMCARD_MSG_SLOT_B));
        }
        font_printf(text);
        font_set_proportional(0);
        font_set_spacing(0.0f);
        return;
    }

    /* no card in the slot */
    if ((br->chan == 0 && br->present_prev[0] == 0 && br->present[0] == 0) ||
        (br->chan == 1 && br->present_prev[1] == 0 && br->present[1] == 0)) {
        memcard_browser_caption_font();
        font_print_set_shadow();
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0x00));
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_pos(333.0f, 215.0f);
        font_print_set_align(9);
        font_print_set_gap(0.0f, 8.0f);
        font_set_proportional(1);
        font_set_spacing(1.5f);
        memcard_str_replace(text, MEMCARD_MSG(89), "SLOT", memcard_slot_name((u8)br->chan));
        font_printf(text);
        font_set_proportional(0);
        font_set_spacing(0.0f);
        return;
    }

    /* the list: 10 rows from the scroll position */
    if (*scroll > br->cursor) {
        *scroll = br->cursor;
    } else if (*scroll + 10 <= br->cursor) {
        *scroll = (s16)(br->cursor - 9);
    }
    first = *scroll;
    font_print_clear_shadow();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    item = &list[first];
    y_box = 117;
    y_text = 120;
    y_icon = 119;
    y_name = 123;
    y_course = 129;
    y_date = 122;
    for (i = 0; i < 10; i++, y_box += 19, y_text += 19, y_icon += 19, y_name += 19, y_course += 19, y_date += 19, item++) {
        idx = i + first;
        if (idx >= br->count[br->chan]) {
            continue;
        }
        if (item->broken != 0 && idx < br->count[br->chan] - 1) {
            /* a broken file */
            if (br->cursor == idx) {
                if (br->state != MEMCARD_BROWSER_MENU) {
                    color = memcard_browser_pulse();
                } else {
                    color = MEMCARD_COLOR(0x70, 0x70, 0x70, 0x00);
                }
                memcard_draw_highlight(0x3C, y_box, 0x222, 0x18, &color, 0.09f);
            }
            font_print_set_color(MEMCARD_COLOR(0xA0, 0x80, 0x80, 0x00));
            font_print_set_pos(86.0f, (f32)y_text);
            font_printf_fit_width(MEMCARD_MSG(111), 100.0f); /* "Corrupt File" */
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
            if (item->type != 0) {
                memcard_browser_draw_blocks(item, y_text);
            }
            continue;
        }

        if (br->state != MEMCARD_BROWSER_MENU) {
            color = memcard_browser_pulse();
        } else {
            color = MEMCARD_COLOR(0x70, 0x70, 0x70, 0x00);
        }
        if (br->state == MEMCARD_BROWSER_DEST) {
            if (br->count[br->chan] - 1 == idx) {
                memcard_draw_highlight(0x40, y_box, 0x222, 0x18, &color, 0.09f);
                font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0x40, 0x00));
            } else if (br->sel_cursor == idx && br->chan == br->sel_chan) {
                font_print_set_color(MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00));
            } else {
                font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0x00));
            }
        } else if (br->cursor == idx) {
            memcard_draw_highlight(0x3C, y_box, 0x222, 0x18, &color, 0.09f);
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0x40, 0x00));
        } else {
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        }
        OSTicksToCalendarTime((OSTime)item->time * OS_TIMER_CLOCK, &td);
        font_print_set_pos(86.0f, (f32)y_text);
        if (item->type == MEMCARD_FILE_GHOST) {
            font_print_set_scale(0.7f, 0.7f);
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0xFF));
            font_printf_fit_width(MEMCARD_MSG(83), 55.0f);
            if (g_game_mode == MD_GAME) {
                ghost_summary = item->data;
                ghost_data = NULL;
            } else {
                ghost_summary = NULL;
                ghost_data = item->data;
            }
            if (ghost_summary != NULL) {
                memcard_draw_machine_picture(ghost_summary->machine, 0, 1, 0xBE, y_icon, 0.3f, 0.3f, 0.08f);
                memcard_draw_course_name(ghost_summary->course, 0x152, y_name, 0.8f, 0.08f);
                memcard_draw_machine_name(0xD5, y_course, ghost_summary->machine, ghost_summary->custom, ghost_summary->body,
                                          ghost_summary->cockpit, ghost_summary->booster, 0.55f, 0.0600000024f);
            }
            if (ghost_data != NULL) {
                const MemcardGhostRecord* record = &ghost_data->record;

                memcard_draw_machine_picture(record->machine, 0, 1, 0xBE, y_icon, 0.3f, 0.3f, 0.08f);
                memcard_draw_course_name(record->course, 0x152, y_name, 0.8f, 0.08f);
                memcard_draw_machine_name(0xD5, y_course, record->machine, record->custom, record->body, record->cockpit,
                                          record->booster, 0.55f, 0.0600000024f);
            }
        } else if (item->type == MEMCARD_FILE_EMBLEM) {
            font_print_set_color(MEMCARD_COLOR(0xA0, 0xA0, 0xFF, 0xFF));
            font_print_set_scale(0.7f, 0.7f);
            font_printf_fit_width(MEMCARD_MSG(82), 55.0f);
            if (item->data != NULL) {
                sprite = g_font_sprite_default;
                sprite.x = 190.0f;
                sprite.y = (f32)y_icon;
                sprite.z = 0.08f;
                sprite.scale_x = 0.3f;
                sprite.scale_y = 0.3f;
                sprite_put_pixels(&sprite, 5, 0x40, 0x40, item->data);
            }
        } else if (item->type == MEMCARD_FILE_REPLAY) {
            font_print_set_scale(0.7f, 0.7f);
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xA0, 0xA0, 0xFF));
            font_printf_fit_width(MEMCARD_MSG(81), 55.0f);
            summary = &s_memcard_replay_summaries[br->chan][idx];
            memcard_draw_race_mode(summary->mode, summary->difficulty, 0xBE, y_date, 0.55f);
            memcard_draw_course_name(summary->course, 0x152, y_name, 0.8f, 0.08f);
        } else {
            /* "Create a New File" */
            font_print_set_scale(0.7f, 0.7f);
            font_print_set_pos(64.0f, (f32)y_text);
            if (br->actions & MEMCARD_ACTION_SAVE) {
                font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
            } else if ((br->actions & MEMCARD_ACTION_COPY) && br->state == MEMCARD_BROWSER_DEST) {
                font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
            } else {
                font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0xFF));
            }
            font_printf(MEMCARD_MSG(106));
        }
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
        if (item->type != 0) {
            memcard_browser_draw_blocks(item, y_text);
        }
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
        font_print_set_pos(460.0f, (f32)y_date);
        font_print_set_scale(1.0f, 0.65f);
        if (item->type != 0) {
            font_printf_fit_width("%04d/%02d/%02d %02d:%02d", 130.0f, td.year, td.mon + 1, td.mday, td.hour, td.min);
        }
    }

    /* the scroll arrows */
    memcard_browser_caption_font();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_align(0);
    font_print_clear_shadow();
    if (br->count[br->chan] > 10) {
        if (*scroll != 0) {
            f32 arrow_y = (f32)(110.0 - 10.0 * memcard_browser_wave(10));

            x = (f32)(60.0 - 6.0 * memcard_browser_wave(9));
            font_print_set_pos(x, arrow_y);
            color = MEMCARD_COLOR(0x00, 0x00, 0x00, 0x00);
            color.r = (u8)(s32)(255.0 * memcard_browser_wave(9));
            color.g = (u8)(s32)(255.0 * memcard_browser_wave(9));
            font_print_set_color(color);
            font_print_set_scale((f32)(0.5 * memcard_browser_wave(9)), 0.5f);
            font_print("\x81\xA3");
        }
        if (*scroll != br->count[br->chan] - 10) {
            f32 arrow_y = (f32)(320.0 + 10.0 * memcard_browser_wave(10));

            x = (f32)(60.0 + 6.0 * memcard_browser_wave(9));
            font_print_set_pos(x, arrow_y);
            color = MEMCARD_COLOR(0x00, 0x00, 0x00, 0x00);
            color.r = (u8)(s32)(255.0 * memcard_browser_wave(9));
            color.g = (u8)(s32)(255.0 * memcard_browser_wave(9));
            font_print_set_color(color);
            font_print_set_scale((f32)(0.5 * memcard_browser_wave(9)), 0.5f);
            font_print_set_rot_z(-0x8000); /* upside down */
            font_print("\x81\xA3");
        }
    }

    /* the action menu */
    memcard_browser_caption_font();
    font_print_set_shadow();
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0x00));
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_align(0);
    if (br->state == MEMCARD_BROWSER_MENU) {
        n = 0;
        i = 0;
        if (br->actions & (1 << i)) {
            n = 1;
        }
        i = 1;
        if (br->actions & (1 << i)) {
            n++;
        }
        i = 2;
        if (br->actions & (1 << i)) {
            n++;
        }
        i = 3;
        if (br->actions & (1 << i)) {
            n++;
        }
        i = 4;
        if ((u32)n > 1) {
            y = (br->cursor - *scroll) * 19 + 120;
            font_print_set_pos(380.0f, (f32)y);
            if (g_game_mode == MD_GAME &&
                ((br->types & (1 << MEMCARD_FILE_REPLAY)) || (br->types & (1 << MEMCARD_FILE_GHOST)))) {
                save_mode = 1;
            } else {
                save_mode = 0;
            }
            {
                s32 line_y = y;

                for (i = 0; i < 4; i++) {
                    color = memcard_browser_pulse();
                    if (save_mode) {
                        if (br->count[br->chan] - 1 != br->cursor) {
                            if (br->action & (1 << i)) {
                                memcard_draw_highlight(0x17A, line_y, 0x38, 0x12, &color, 0.065f);
                                font_print_set_color(MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00));
                            } else if (list[br->cursor].broken != 0 && br->cursor < br->count[br->chan] - 1) {
                                font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0x00));
                            } else if (g_game_mode == MD_GAME && (br->types & (1 << MEMCARD_FILE_REPLAY))) {
                                font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0x00));
                            } else {
                                font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
                            }
                        } else if (br->action & (1 << i)) {
                            memcard_draw_highlight(0x17A, line_y, 0x38, 0x12, &color, 0.065f);
                            font_print_set_color(MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00));
                        } else {
                            font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0x00));
                        }
                    } else if (br->action & (1 << i)) {
                        memcard_draw_highlight(0x17A, line_y, 0x38, 0x12, &color, 0.065f);
                        font_print_set_color(MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00));
                    } else {
                        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
                    }
                    if (br->actions & (1 << i)) {
                        u32 bit = 1u << i;

                        if (bit & MEMCARD_ACTION_SAVE) {
                            font_printf("%s\n", MEMCARD_MSG(90));
                        } else if (bit & MEMCARD_ACTION_LOAD) {
                            font_printf("%s\n", MEMCARD_MSG(91));
                        } else if (bit & MEMCARD_ACTION_COPY) {
                            font_printf("%s\n", MEMCARD_MSG(92));
                        } else if (bit & MEMCARD_ACTION_ERASE) {
                            font_printf_fit_width("%s\n", 53.0f, MEMCARD_MSG(93));
                        }
                        line_y += 18;
                    }
                }
            }
            memcard_draw_frame(0x174, y - 6, 0x44, n * 18 + 12, &frame);
        }
    }

    /* the scroll bar */
    memcard_draw_scroll_bar(0x268, 0x70, 0.07f, 16.0f, 204.0f, (f32)*scroll / (f32)br->count[br->chan],
               10.0f / (f32)br->count[br->chan]);

    /* the details of the entry at the cursor */
    item = &g_memcard_lists[br->chan][br->cursor];
    if (item->broken != 0 && br->cursor < br->count[br->chan] - 1) {
        memcard_draw_frame(0x26, 0x14A, 0x24E, 0x50, &frame);
        memcard_browser_caption_font();
        font_print_set_shadow();
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_align(0);
        font_print_set_pos(64.0f, 340.0f);
        font_printf("%s\n", MEMCARD_MSG(112));
    } else {
        memcard_draw_frame(0x26, 0x14A, 0x24E, 0x50, &frame);
        memcard_browser_caption_font();
        font_print_set_shadow();
        font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0x00));
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_align(0);
        font_print_set_pos(64.0f, 340.0f);
        item = &g_memcard_lists[br->chan][br->cursor];
        if (item->type == MEMCARD_FILE_GHOST) {
            if (g_game_mode == MD_GAME) {
                ghost_summary = item->data;
                ghost_data = NULL;
            } else {
                ghost_summary = NULL;
                ghost_data = item->data;
            }
            font_printf("%s\n", MEMCARD_MSG(83));
            if (ghost_summary != NULL) {
                memcard_browser_ghost_details(ghost_summary->machine, ghost_summary->course, ghost_summary->time_min,
                                              ghost_summary->time_sec, ghost_summary->time_msec, ghost_summary->custom,
                                              ghost_summary->body, ghost_summary->cockpit, ghost_summary->booster);
            }
            if (ghost_data != NULL) {
                const MemcardGhostRecord* record = &ghost_data->record;

                memcard_browser_ghost_details(record->machine, record->course, record->time_min, record->time_sec,
                                              record->time_msec, record->custom, record->body, record->cockpit,
                                              record->booster);
            }
        } else if (item->type == MEMCARD_FILE_EMBLEM) {
            if (item->data != NULL) {
                sprite = g_font_sprite_default;
                sprite.x = 308.0f;
                sprite.y = 337.0f;
                sprite.z = 0.0600000024f;
                sprite.scale_x = 1.0714285f;
                sprite.scale_y = 1.0714285f;
                sprite_put_pixels(&sprite, 5, 0x40, 0x40, item->data);
                font_printf(MEMCARD_MSG(82));
            }
        } else if (item->type == MEMCARD_FILE_REPLAY) {
            font_printf(MEMCARD_MSG(81));
            summary = &s_memcard_replay_summaries[br->chan][br->cursor];
            memcard_draw_course_title(summary->course, 0xFD, 0x15E, 0.75f, 0.0600000024f);
            /* (the original passes the counter of the loops above here: 10, or 4 after the action menu) */
            memcard_draw_machine_picture(summary->machine, i, 1, 0x16A, 0x14A, 1.2f, 1.2f, 0.0600000024f);
            if (g_game_mode == MD_GAME) {
                memcard_draw_machine_name_slanted(0x214, 0x172, summary->machine, summary->custom, summary->parts[0],
                                                  summary->parts[1], summary->parts[2], 0.6f, 0.0600000024f);
            } else if (summary->machine >= 0x29 && summary->custom != 0) {
                sel_disp_parts_icon(0x214, 0x172, 10, summary->machine, (s16)g_language, summary->parts[0], summary->parts[1],
                            summary->parts[2], 0.65f, 0.65f, 0.0600000024f);
            } else {
                sel_disp_machine_icon_ex(0x214, 0x172, 10, summary->machine, (s16)g_language, 0, 0, 0.65f, 0.65f,
                                         0.0600000024f);
            }
        } else if (br->actions & MEMCARD_ACTION_SAVE) {
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
            font_printf(MEMCARD_MSG(107)); /* "Create a new file." */
        } else if ((br->actions & MEMCARD_ACTION_COPY) && br->state == MEMCARD_BROWSER_DEST) {
            font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xFF, 0xFF));
            font_printf(MEMCARD_MSG(107));
        } else {
            font_print_set_color(MEMCARD_COLOR(0x80, 0x80, 0x80, 0xFF));
            font_printf(MEMCARD_MSG(108)); /* "Cannot create a new file." */
        }
    }
    s_memcard_browser_frame++;
}

/* ---- drawing helpers of the file browser ----------------------------------------------------------- */

/* The window frame image (bitmap 12): 3 x 3 cells of 8 x 8 pixels (corners, edges, middle). */
#define MEMCARD_BMP_FRAME 12
#define MEMCARD_THIRD 0.33333334f /* one cell (texture coordinates and scale) */
#define MEMCARD_TWO_THIRDS 0.6666667f

/* 0x3CF9C: the race modes of a replay ("%s(%s)" with the difficulty for the Grand Prix), per language. */
static const char* const s_memcard_race_modes[MEMCARD_LANG_NUM][3] = {
    {"VS BATTLE", "GRAND PRIX", "TIME ATTACK"},
    {"", "", ""},
    {"", "", ""},
    {"", "", ""},
    {"", "", ""},
    {"VS\x83o\x83g\x83\x8B", "\x83O\x83\x89\x83\x93\x83v\x83\x8A",
     "\x83^\x83"
     "C\x83\x80\x83"
     "A\x83^\x83"
     "b\x83N"},
};

/* 0x3D040: the difficulties of the Grand Prix, per language. */
static const char* const s_memcard_difficulties[MEMCARD_LANG_NUM][4] = {
    {"Novice", "Standard", "Expert", "Master"},
    {"", "", "", ""},
    {"", "", "", ""},
    {"", "", "", ""},
    {"", "", "", ""},
    {"\x83m\x81[\x83r\x83X", "\x83X\x83^\x83\x93\x83_\x81[\x83h", "\x83G\x83L\x83X\x83p\x81[\x83g",
     "\x83}\x83X\x83^\x81["},
};

/* Sets the cell (texture coordinates) of the frame image a sprite shows. */
static inline void memcard_frame_cell(FontSprite* sprite, f32 u0, f32 u1, f32 v0, f32 v1) {
    sprite->u0 = u0;
    sprite->u1 = u1;
    sprite->v0 = v0;
    sprite->v1 = v1;
}

/* A slot tab of the file browser (the frame without its bottom row), tinted by adding *color. */
/* @orig main_rel 0x000BE978 */
void memcard_browser_draw_tab(s32 x, s32 y, s32 w, s32 h, GXColor* color) {
    FontSprite sprite;
    s32 inner_w;
    s32 inner_h;
    s32 right;
    f32 stretch_x;
    f32 stretch_y;

    inner_w = w - 16;
    if (inner_w < 0) {
        inner_w = 0;
    }
    inner_h = h - 8;
    if (inner_h < 0) {
        inner_h = 0;
    }
    sprite = g_font_sprite_default;
    /* top left corner */
    sprite.id = MEMCARD_BMP_FRAME;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 0.11f;
    memcard_frame_cell(&sprite, 0.0f, MEMCARD_THIRD, 0.0f, MEMCARD_THIRD);
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.color_add = *color;
    sprite_put(&sprite);
    /* top edge */
    stretch_x = (f32)inner_w * 0.125f;
    sprite.x = (f32)(x + 8);
    sprite.y = (f32)y;
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, 0.0f, MEMCARD_THIRD);
    sprite.scale_y = MEMCARD_THIRD;
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite_put(&sprite);
    /* top right corner */
    right = x + inner_w + 8;
    sprite.x = (f32)right;
    sprite.y = (f32)y;
    memcard_frame_cell(&sprite, MEMCARD_TWO_THIRDS, 1.0f, 0.0f, MEMCARD_THIRD);
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD;
    sprite_put(&sprite);
    /* left edge */
    stretch_y = (f32)inner_h * 0.125f;
    sprite.x = (f32)x;
    sprite.y = (f32)(y + 8);
    memcard_frame_cell(&sprite, 0.0f, MEMCARD_THIRD, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD * stretch_y;
    sprite_put(&sprite);
    /* middle */
    sprite.x = (f32)(x + 8);
    sprite.y = (f32)(y + 8);
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite.scale_y = MEMCARD_THIRD * stretch_y;
    sprite_put(&sprite);
    /* right edge */
    sprite.x = (f32)right;
    sprite.y = (f32)(y + 8);
    memcard_frame_cell(&sprite, MEMCARD_TWO_THIRDS, 1.0f, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD * stretch_y;
    sprite_put(&sprite);
}

/* The left part of the file browser's window (the list): left edge, bottom, and the top edge open under
 * the tab of the shown slot (`chan`); the right part is memcard_browser_draw_info_frame. */
/* @orig main_rel 0x000BED04 */
void memcard_browser_draw_list_frame(s32 x, s32 y, s32 w, s32 h, GXColor* color, s32 chan) {
    FontSprite sprite;
    s32 inner_w;
    s32 inner_h;
    s32 bottom;
    f32 stretch_x;
    f32 half;

    inner_w = w - 8;
    if (inner_w < 0) {
        inner_w = 0;
    }
    inner_h = h - 8;
    if (inner_h < 0) {
        inner_h = 0;
    }
    sprite = g_font_sprite_default;
    /* left edge */
    sprite.id = MEMCARD_BMP_FRAME;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.z = 0.11f;
    memcard_frame_cell(&sprite, 0.0f, MEMCARD_THIRD, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD * ((f32)inner_h * 0.125f);
    sprite.color_add = *color;
    sprite_put(&sprite);
    /* bottom left corner */
    bottom = y + inner_h;
    memcard_frame_cell(&sprite, 0.0f, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, 1.0f);
    sprite.x = (f32)x;
    sprite.y = (f32)bottom;
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD;
    sprite_put(&sprite);
    /* bottom edge */
    stretch_x = (f32)inner_w * 0.125f;
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_TWO_THIRDS, 1.0f);
    sprite.x = (f32)(x + 8);
    sprite.y = (f32)bottom;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite_put(&sprite);
    /* the top edge in two halves: the edge away from the tab, ... */
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, 0.0f, MEMCARD_THIRD);
    if (chan == 0) {
        sprite.x = (f32)(x + ((inner_w + 8) / 2 + 1));
    } else {
        sprite.x = (f32)(x + 2);
    }
    half = ((f32)(inner_w + 8) * 0.125f) * 0.5f;
    sprite.y = (f32)y;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.z -= 0.01f;
    sprite.scale_x = MEMCARD_THIRD * half;
    sprite_put(&sprite);
    /* ... and the middle of the frame under the tab (open) */
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    if (chan == 0) {
        sprite.x = (f32)(x + 2);
    } else {
        sprite.x = (f32)(x + ((inner_w + 8) / 2 + 1));
    }
    sprite.y = (f32)y;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.scale_x = MEMCARD_THIRD * half;
    sprite_put(&sprite);
    /* middle */
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.x = (f32)(x + 8);
    sprite.y = (f32)(y + 8);
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite.scale_y = MEMCARD_THIRD * ((f32)(inner_h - 8) * 0.125f);
    sprite.z = 0.11f;
    sprite_put(&sprite);
}

/* The right part of the file browser's window: top edge, right edge, bottom, middle. */
/* @orig main_rel 0x000BF198 */
void memcard_browser_draw_info_frame(s32 x, s32 y, s32 w, s32 h, GXColor* color) {
    FontSprite sprite;
    s32 inner_w;
    s32 inner_h;
    s32 right;
    s32 bottom;
    f32 stretch_x;
    f32 stretch_y;

    inner_w = w - 8;
    if (inner_w < 0) {
        inner_w = 0;
    }
    inner_h = h - 16;
    if (inner_h < 0) {
        inner_h = 0;
    }
    sprite = g_font_sprite_default;
    /* top edge */
    stretch_x = (f32)inner_w * 0.125f;
    sprite.id = MEMCARD_BMP_FRAME;
    sprite.z = 0.11f;
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, 0.0f, MEMCARD_THIRD);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite.color_add = *color;
    sprite_put(&sprite);
    /* top right corner */
    right = x + inner_w;
    memcard_frame_cell(&sprite, MEMCARD_TWO_THIRDS, 1.0f, 0.0f, MEMCARD_THIRD);
    sprite.x = (f32)right;
    sprite.y = (f32)y;
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD;
    sprite_put(&sprite);
    /* right edge */
    stretch_y = (f32)inner_h * 0.125f;
    memcard_frame_cell(&sprite, MEMCARD_TWO_THIRDS, 1.0f, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.x = (f32)right;
    sprite.y = (f32)(y + 8);
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD * stretch_y;
    sprite_put(&sprite);
    /* bottom right corner */
    bottom = y + inner_h + 8;
    memcard_frame_cell(&sprite, MEMCARD_TWO_THIRDS, 1.0f, MEMCARD_TWO_THIRDS, 1.0f);
    sprite.x = (f32)right;
    sprite.y = (f32)bottom;
    sprite.scale_x = MEMCARD_THIRD;
    sprite.scale_y = MEMCARD_THIRD;
    sprite_put(&sprite);
    /* bottom edge */
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_TWO_THIRDS, 1.0f);
    sprite.x = (f32)x;
    sprite.y = (f32)bottom;
    sprite.scale_y = MEMCARD_THIRD;
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite_put(&sprite);
    /* middle */
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.x = (f32)x;
    sprite.y = (f32)(y + 8);
    sprite.scale_x = MEMCARD_THIRD * stretch_x;
    sprite.scale_y = MEMCARD_THIRD * stretch_y;
    sprite_put(&sprite);
}

/* A plain frame of w x h (the whole frame image stretched with 8-pixel borders), tinted by *color. */
/* @orig main_rel 0x000BF520 */
void memcard_draw_frame(s32 x, s32 y, s32 w, s32 h, GXColor* color) {
    FontSprite sprite = g_font_sprite_default;

    sprite.id = MEMCARD_BMP_FRAME;
    sprite.color_add = *color;
    sprite.z = 0.07f;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite_put_frame(&sprite, (f32)w, (f32)h, 8.0f, 8.0f);
}

/* A highlight box of w x h (the middle of the frame image) at depth z, tinted by *color. */
/* @orig main_rel 0x000BF600 */
void memcard_draw_highlight(s32 x, s32 y, s32 w, s32 h, GXColor* color, f32 z) {
    FontSprite sprite = g_font_sprite_default;

    sprite.id = MEMCARD_BMP_FRAME;
    sprite.color_add = *color;
    sprite.z = z;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    memcard_frame_cell(&sprite, MEMCARD_THIRD, MEMCARD_TWO_THIRDS, MEMCARD_THIRD, MEMCARD_TWO_THIRDS);
    sprite.scale_x = (MEMCARD_THIRD * (f32)w) * 0.125f;
    sprite.scale_y = (MEMCARD_THIRD * (f32)h) * 0.125f;
    sprite_put(&sprite);
}

/* The picture of a machine from the 6 x 7 machine picture sheet (ids 41 and above, the custom machines, show
 * picture 41); `count` > 1: one of a 2 x 2 grid at half size (`index` 0..3; index 1 of 2 is drawn at 3).
 * Only in a race, the option and the replay modes (in a race once the picture sheet, bitmap 0x97, is
 * loaded). */
/* @orig main_rel 0x000BF700 */
void memcard_draw_machine_picture(s32 machine, s32 index, s32 count, s32 x, s32 y, f32 scale_x, f32 scale_y, f32 z) {
    FontSprite sprite;
    s32 pic;
    s32 row;
    s32 col;

    if (g_game_mode != MD_REPLAY && (u16)(g_game_mode - MD_GAME) > 1) {
        return;
    }
    if (g_game_mode == MD_GAME && !bitmap_is_loaded(0x97)) {
        return;
    }
    pic = 41;
    if (machine < 41) {
        pic = machine;
    }
    sprite = g_font_sprite_default;
    if (g_game_mode == MD_OPTION || g_game_mode == MD_REPLAY) {
        sprite.id = 0x9012;
    } else {
        sprite.id = 0x973A;
    }
    row = pic / 6;
    col = pic - row * 6;
    sprite.u0 = (1.0f / 6.0f) * (f32)col;
    sprite.u1 = (1.0f / 6.0f) * (f32)(col + 1);
    sprite.v0 = (1.0f / 7.0f) * (f32)row;
    sprite.v1 = (1.0f / 7.0f) * (f32)(row + 1);
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.scale_x = (1.0f / 6.0f) * scale_x;
    sprite.scale_y = (1.0f / 7.0f) * scale_y;
    sprite.z = z;
    if (count == 2 && index == 1) {
        index = 3;
    }
    if (count >= 2) {
        sprite.scale_x = sprite.scale_x * 0.5f;
        sprite.scale_y = sprite.scale_y * 0.5f;
        sprite.x = sprite.x + (f32)((index % 2) * 38);
        sprite.y = sprite.y + (f32)((index / 2) * 38);
    }
    sprite_put(&sprite);
}

/* The venue and, below it, the name of a course. */
/* @orig main_rel 0x000BF9C4 */
void memcard_draw_course_title(s32 course, s32 x, s32 y, f32 scale, f32 z) {
    f32 size = 22.0f * scale;

    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
    font_print_set_font(8);
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(0.0f);
    font_print_add_flags(0x80000000u);
    font_print_set_align(1);
    font_print_set_scale(size / 24.0f, size / 24.0f);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_z(z);
    font_print(g_bg_venue_names[g_course_venue[course]]);

    size = 16.0f * scale;
    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_add_flags(0x80000000u);
    font_print_set_align(1);
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_scale(size / 24.0f, size / 24.0f);
    font_print_set_pos((f32)x, (f32)y + 38.0f * scale);
    font_print_set_z(z);
    font_print(g_course_names[course][g_language]);
}

/* The name of a course (green, at most 100 pixels wide). */
/* @orig main_rel 0x000BFBF4 */
void memcard_draw_course_name(s32 course, s32 x, s32 y, f32 scale, f32 z) {
    font_print_set_color(MEMCARD_COLOR(0xB0, 0xFF, 0xB0, 0x00));
    font_print_set_scale((16.0f * scale) / 24.0f, (16.0f * scale) / 24.0f);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_z(z);
    font_print_fit_width(g_course_names[course][g_language], 100.0f);
}

/* A race time as m'ss"mmm. */
/* @orig main_rel 0x000BFCF8 */
void memcard_draw_race_time(s32 min, s32 sec, s32 msec, s32 x, s32 y, f32 scale, f32 z) {
    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
    font_print_set_font(6);
    font_print_add_flags(0x80000000u);
    font_print_set_align(1);
    font_print_set_scale(0.9f * scale, (f32)(1.2 * scale));
    font_print_set_gap(2.0f, 0.0f);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_z(z);
    font_printf("%02d'%02d\"%03d", min, sec, msec);
}

/* `v` limited to 0..1 (NaN: 0). */
static inline f32 memcard_unit_clamp(f32 v) {
    if (v >= 0.0f) {
        if (v <= 1.0f) {
            return v;
        }
        return 1.0f;
    }
    return 0.0f;
}

/* A vertical scroll bar of w x h at depth z: its frame and a thumb at `pos` (0..1, the first row shown /
 * the rows) of length `size` (the rows shown / the rows). */
/* @orig main_rel 0x000BFE20 */
void memcard_draw_scroll_bar(s16 x, s16 y, f32 z, f32 w, f32 h, f32 pos, f32 size) {
    FontSprite sprite;
    f32 end = h - 4.0f;
    f32 track = end - 4.0f;
    f32 len;
    f32 top;
    f32 thumb_y;

    sprite = g_font_sprite_default;
    sprite.id = MEMCARD_BMP_FRAME;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = z;
    sprite.flags = 6;
    sprite_put_frame_ex(&sprite, w, h, 7.0f, 7.0f, 7.0f, 7.0f);
    len = track * memcard_unit_clamp(size);
    sprite = g_font_sprite_default;
    sprite.x = (f32)x;
    sprite.id = 0;
    top = 4.0f + track * memcard_unit_clamp(pos);
    if (top >= 4.0f) {
        thumb_y = end - len;
        if (top <= thumb_y) {
            thumb_y = 4.0f + track * memcard_unit_clamp(pos);
        }
    } else {
        thumb_y = 4.0f;
    }
    sprite.z = z - 0.01f;
    sprite.flags = 6;
    sprite.y = (f32)y + thumb_y;
    sprite_put_frame(&sprite, 12.0f, len, 5.0f, 5.0f);
}

/* The race mode of a replay (mode 0..2: VS battle, Grand Prix "(difficulty 0..3)", time attack). */
/* @orig main_rel 0x000C00EC */
void memcard_draw_race_mode(u8 mode, u8 difficulty, s32 x, s32 y, f32 scale) {
    if (mode > 2 || difficulty > 3) {
        return;
    }
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xB0, 0xB0, 0xFF));
    font_print_set_scale(scale, scale);
    if (mode == 1) {
        font_printf_fit_width("%s(%s)", 117.0f, s_memcard_race_modes[g_language][mode],
                   s_memcard_difficulties[g_language][difficulty]);
    } else {
        font_printf_fit_width(s_memcard_race_modes[g_language][mode], 117.0f);
    }
}

/* The name of a machine (a custom machine, id 41.. with `custom` set: the name of its parts), at most 100
 * pixels wide. `unused` is not read. */
/* @orig main_rel 0x000C023C */
void memcard_draw_machine_name(s32 x, s32 y, u8 machine, u8 custom, u8 body, u8 cockpit, u8 booster, f32 scale, f32 unused) {
    char name[0x44];

    (void)unused;
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0xFF));
    font_print_set_align(8);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_scale(scale, scale);
    font_print_set_z(0.06f);
    if (machine >= 41 && custom != 0) {
        sel_get_parts_machine_name(body, cockpit, booster, name, (s16)g_language);
        font_printf_fit_width(name, 100.0f);
    } else {
        car_get_display_name(machine, (s16)g_language, name);
        font_printf_fit_width(name, 100.0f);
    }
}

/* The same in the slanted dialog font, at most 120 pixels wide. */
/* @orig main_rel 0x000C0374 */
void memcard_draw_machine_name_slanted(s32 x, s32 y, u8 machine, u8 custom, u8 body, u8 cockpit, u8 booster, f32 scale, f32 unused) {
    char name[0x44];

    (void)unused;
    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
    font_print_clear_shadow();
    font_print_set_vertex_func((void*)sprite_vtx_outline);
    font_print_set_vertex_param(1.0f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0xA0, 0xFF));
    font_print_set_align(9);
    font_print_set_pos((f32)x, (f32)y);
    font_print_set_scale(scale, scale);
    font_print_set_gap(-2.0f, 0.0f);
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_gap(-1.0f, 0.0f);
    }
    font_print_set_z(0.06f);
    if (machine >= 41 && custom != 0) {
        sel_get_parts_machine_name(body, cockpit, booster, name, (s16)g_language);
        font_printf_fit_width(name, 120.0f);
    } else {
        car_get_display_name(machine, (s16)g_language, name);
        font_printf_fit_width(name, 120.0f);
    }
}

/* ---- the file browser's actions ------------------------------------------------------------------ */

/* The size a file name carries in its first `digits` hexadecimal digits (emblems 5, replays 8). */
static inline u32 memcard_name_size(const char* name, s32 digits) {
    u32 size = 0;
    s32 i;

    for (i = 0; i < digits; i++) {
        size += memcard_hex_digit((u8)name[i]) << ((digits - 1 - i) * 4);
    }
    return size;
}

/* The second comment line of a file the browser writes: the date "yy/mm/dd hh:mm". */
static inline void memcard_browser_date(char* out, const OSCalendarTime* td) {
    sprintf(out, "%02d/%02d/%02d %02d:%02d", td->year % 100, td->mon + 1, td->mday, td->hour, td->min);
}

/* Loads the banner and icon images of a file type (per language, from the disc) into a file header. */
static inline void memcard_browser_load_icons(const char* path, MemcardFileHeader* header) {
    LoadFile file;

    if (load_open(path, &file)) {
        load_read(&file, header->banner_icons, MEMCARD_BANNER_ICONS_SIZE, 0);
        load_close(&file);
    }
}

/* Draws an emblem (64x64 RGB5A3) at half size into the banner (at x 64) and as the icon of a file. */
static inline void memcard_browser_emblem_icons(MemcardFileHeader* header, const void* emblem, s32 line) {
    void* image = memcard_image_scale(emblem, 64, 64, 0.5f);

    memcard_image_blit(header->banner_icons, MEMCARD_BANNER_W, MEMCARD_BANNER_H, image, MEMCARD_ICON_W, MEMCARD_ICON_H, 64, 0);
    mem_copy_fast(header->banner_icons + MEMCARD_BANNER_SIZE, image, MEMCARD_ICON_SIZE);
    alloc_free(g_main_heap, image, "memcard.c", line);
}

/* Starts the chosen action of a file browser (br->action) on its entries: saves br->data (SAVE), copies
 * the entry's file to a buffer (LOAD), copies a file to the other card (COPY) or deletes it (ERASE). */
/* @orig main_rel 0x000C0510 */
void memcard_browser_action_start(MemcardBrowser* br) {
    MemcardListItem* item;
    MemcardListItem* sel;

    s_memcard_browser_time = (u32)(OSGetTime() / OS_TIMER_CLOCK);
    if (br->chan != -1 && br->cursor != -1) {
        item = &g_memcard_lists[br->chan][br->cursor];
    } else {
        item = NULL;
    }
    if (br->sel_chan != -1 && br->sel_cursor != -1) {
        sel = &g_memcard_lists[br->sel_chan][br->sel_cursor];
    } else {
        sel = NULL;
    }
    switch (br->action) {
        case MEMCARD_ACTION_SAVE:
            memcard_browser_save_start(br, item, sel);
            break;
        case MEMCARD_ACTION_LOAD:
            memcard_browser_load(br);
            break;
        case MEMCARD_ACTION_COPY:
            memcard_browser_copy_start(br, item, sel);
            break;
        case MEMCARD_ACTION_ERASE:
            memcard_browser_erase_start(br, item);
            break;
    }
}

/* SAVE: writes br->data as a file of type br->type to the browser's slot (over the chosen entry, or a new
 * file named from the time), with the type's banner and icons. */
/* @orig main_rel 0x000C062C */
void memcard_browser_save_start(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel) {
    char name[0x20];
    OSCalendarTime td;
    MemcardRequest req;
    char comment[0x100];
    MemcardFileHeader* header;
    s32 file_size;
    u8 small;
    u32 size;
    u32 time_lo;
    u32 time_hi;
    u32 tick;

    (void)item;
    /* port: the console leaves these unset for the types the browser never saves (only ghosts, emblems
     * and replays reach here) */
    size = 0;
    name[0] = '\0';
    comment[0] = '\0';

    file_size = (s32)((br->data_size + sizeof(MemcardFileHeader) + MEMCARD_BLOCK_SIZE - 1) & ~(MEMCARD_BLOCK_SIZE - 1));
    if (file_size >= 3 * MEMCARD_BLOCK_SIZE) {
        small = 0;
        s_memcard_browser_buffer = alloc_calloc(g_main_heap, (u32)file_size, "memcard.c", 12655);
    } else {
        small = 1;
        s_memcard_browser_buffer = alloc_calloc(g_main_heap, 3 * MEMCARD_BLOCK_SIZE, "memcard.c", 12658);
    }
    header = s_memcard_browser_buffer;
    OSTicksToCalendarTime(OSGetTime(), &td);
    switch (br->type) {
        case MEMCARD_FILE_GHOST:
            memcard_browser_date(comment, &td);
            if (br->count[br->sel_chan] - 1 != br->sel_cursor) {
                /* over an existing file: its name */
                strcpy(name, g_memcard_lists[br->sel_chan][br->sel_cursor].name_suffix);
            } else {
                time_lo = (u32)OSGetTime();
                time_hi = (u32)(OSGetTime() >> 32);
                sprintf(name, "%08x%08x", time_hi, time_lo);
            }
            size = MEMCARD_GHOST_DATA_SIZE;
            memcard_browser_load_icons(s_memcard_ghost_icons[g_language], header);
            break;
        case MEMCARD_FILE_EMBLEM:
            memcard_browser_date(comment, &td);
            size = br->data_size;
            if (br->count[br->sel_chan] - 1 != br->sel_cursor) {
                strcpy(name, g_memcard_lists[br->sel_chan][br->sel_cursor].name_suffix);
            } else {
                tick = OSGetTick();
                time_hi = (u32)(OSGetTime() >> 32);
                sprintf(name, "%05X%05X%06X%08X", size, size, time_hi, tick);
            }
            memcard_browser_load_icons(s_memcard_emblem_icons[g_language], header);
            memcard_browser_emblem_icons(header, br->data, 12707);
            break;
        case MEMCARD_FILE_REPLAY: {
            char prefix[0x20];

            memcard_browser_date(comment, &td);
            sprintf(name, "%08X", br->data_size);
            if (small) {
                size = 0x3F80; /* the payload of the 3 blocks every replay file takes at least */
            } else {
                size = br->data_size;
            }
            tick = OSGetTick();
            time_hi = (u32)(OSGetTime() >> 32);
            /* port: the console formats name into itself */
            strcpy(prefix, name);
            sprintf(name, "%s%05X%08X", prefix, time_hi, tick);
            memcard_browser_load_icons(s_memcard_replay_icons[g_language], header);
            break;
        }
        default:
            break;
    }
    strncpy(header->comment2, comment, sizeof(header->comment2));
    sprintf(s_memcard_browser_name, "%s", name);
    s_memcard_browser_type = sel->type;
    s_memcard_browser_length = (size + sizeof(MemcardFileHeader) + MEMCARD_BLOCK_SIZE - 1) & ~(MEMCARD_BLOCK_SIZE - 1);
    mem_copy_fast(header + 1, br->data, br->data_size);
    mem_set_fast(&req, 0, sizeof(req));
    req.type = (u8)br->type;
    req.data_size = size;
    req.data = s_memcard_browser_buffer;
    req.name_suffix = s_memcard_browser_name;
    req.file_name = comment;
    memcard_request(MEMMODE_SAVE, (u8)br->chan, &req);
}

/* LOAD: copies the chosen entry's loaded file (the payload) to br->data (allocated here; NULL if the entry
 * has no data) and its size to br->data_size. */
/* @orig main_rel 0x000C0B0C */
void memcard_browser_load(MemcardBrowser* br) {
    MemcardListItem* sel = &g_memcard_lists[br->sel_chan][br->sel_cursor];

    if (sel->type == MEMCARD_FILE_GHOST) {
        br->data_size = MEMCARD_GHOST_DATA_SIZE;
    } else if (sel->type == MEMCARD_FILE_EMBLEM) {
        br->data_size = memcard_name_size(sel->name_suffix, 5);
    } else if (sel->type == MEMCARD_FILE_REPLAY) {
        br->data_size = memcard_name_size(sel->name_suffix, 8);
    }
    if (br->data != NULL) {
        alloc_free(g_main_heap, br->data, "memcard.c", 12778);
        br->data = NULL;
    }
    if (sel->data != NULL) {
        br->data = alloc_calloc(g_main_heap, br->data_size, "memcard.c", 12783);
        mem_copy_fast(br->data, sel->data, br->data_size);
    } else {
        br->data = NULL;
    }
}

/* COPY: writes the chosen entry's file (sel) as a new file to the browser's slot (the other card). */
/* @orig main_rel 0x000C0E00 */
void memcard_browser_copy_start(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel) {
    OSCalendarTime td;
    MemcardRequest req;
    char comment[0x100];
    char name[0x100];
    MemcardFileHeader* header;
    u32 size;
    u32 time_lo;
    u32 time_hi;
    u32 tick;

    (void)item;
    size = 3 * MEMCARD_BLOCK_SIZE;
    if (sel->length >= 3 * MEMCARD_BLOCK_SIZE) {
        size = sel->length;
    }
    header = alloc_calloc(g_main_heap, size, "memcard.c", 12812);
    s_memcard_browser_buffer = header;
    OSTicksToCalendarTime(OSGetTime(), &td);
    if (sel->type == MEMCARD_FILE_GHOST) {
        memcard_browser_date(comment, &td);
        time_lo = (u32)OSGetTime();
        time_hi = (u32)(OSGetTime() >> 32);
        sprintf(name, "%08x%08x", time_hi, time_lo);
        size = MEMCARD_GHOST_DATA_SIZE;
        memcard_browser_load_icons(s_memcard_ghost_icons[g_language], header);
    } else if (sel->type == MEMCARD_FILE_EMBLEM) {
        memcard_browser_date(comment, &td);
        size = memcard_name_size(sel->name_suffix, 5);
        tick = OSGetTick();
        time_hi = (u32)(OSGetTime() >> 32);
        sprintf(name, "%05X%05X%06X%08X", size, size, time_hi, tick);
        memcard_browser_load_icons(s_memcard_emblem_icons[g_language], header);
        memcard_browser_emblem_icons(header, sel->data, 12846);
    } else {
        char prefix[0x20];

        memcard_browser_date(comment, &td);
        strncpy(name, sel->name_suffix, 8); /* the replay's size */
        name[8] = '\0';
        size -= sizeof(MemcardFileHeader);
        tick = OSGetTick();
        time_hi = (u32)(OSGetTime() >> 32);
        /* port: the console formats name into itself */
        strcpy(prefix, name);
        sprintf(name, "%s%05X%08X", prefix, time_hi, tick);
        memcard_browser_load_icons(s_memcard_replay_icons[g_language], header);
    }
    strncpy(header->comment2, comment, sizeof(header->comment2));
    sprintf(s_memcard_browser_name, "%s", name);
    s_memcard_browser_type = sel->type;
    s_memcard_browser_length = (size + sizeof(MemcardFileHeader) + MEMCARD_BLOCK_SIZE - 1) & ~(MEMCARD_BLOCK_SIZE - 1);
    if (sel->data != NULL) {
        OSReport("mem_size: %d\n", size);
        mem_copy_fast(header + 1, sel->data, size);
    }
    mem_set_fast(&req, 0, sizeof(req));
    req.type = sel->type;
    req.data_size = size;
    req.data = s_memcard_browser_buffer;
    req.name_suffix = name;
    req.file_name = comment;
    memcard_request(MEMMODE_SAVE, (u8)br->chan, &req);
}

/* ERASE: deletes the file of the entry at the cursor. */
/* @orig main_rel 0x000C132C */
void memcard_browser_erase_start(MemcardBrowser* br, MemcardListItem* item) {
    MemcardRequest req;

    mem_set_fast(&req, 0, sizeof(req));
    req.type = item->type;
    req.name_suffix = item->name_suffix;
    memcard_request(MEMMODE_DELETE, (u8)br->chan, &req);
}

/* Ends the action of a file browser once its card operation is over: shows the slot of the chosen entry
 * again (state PREPARE), frees the file buffer, updates the lists (a card that was pulled out: its list is
 * cleared and read again) and sorts them. */
/* @orig main_rel 0x000C1394 */
void memcard_browser_action_end(MemcardBrowser* br) {
    MemcardListItem* item;
    MemcardListItem* sel;
    s32 chan;

    /* the entry under the cursor and the chosen entry of the action (NULL when there is none) */
    if (br->chan != -1 && br->cursor != -1) {
        item = &g_memcard_lists[br->chan][br->cursor];
    } else {
        item = NULL;
    }
    if (br->sel_chan != -1 && br->sel_cursor != -1) {
        sel = &g_memcard_lists[br->sel_chan][br->sel_cursor];
    } else {
        sel = NULL;
    }
    br->chan = br->sel_chan;
    br->cursor = 0;
    br->sel_chan = -1;
    br->sel_cursor = -1;
    br->state = MEMCARD_BROWSER_PREPARE;
    if (s_memcard_browser_buffer != NULL) {
        alloc_free(g_main_heap, s_memcard_browser_buffer, "memcard.c", 12945);
        s_memcard_browser_buffer = NULL;
    }
    /* s_memcard_done is still 0: the operation did not complete; only a pulled-out card changes the lists */
    if (s_memcard_done == 0) {
        OSReport("result_code: %d\n", s_memcard_last_result);
        if (s_memcard_last_result == MEMCARD_RESULT_CARD_REMOVED) {
            memcard_list_clear(br->chan);
            br->listed &= ~(1 << br->chan);
            if (br->chan == 0) {
                br->present[0] = 0;
            }
            if (br->chan == 1) {
                br->present[1] = 0;
            }
        }
        return;
    }
    /* the action's own end: the lists after a save, a copy or an erase */
    switch (br->action) {
        case MEMCARD_ACTION_SAVE:
            memcard_browser_save_end(br, item, sel);
            break;
        case MEMCARD_ACTION_COPY:
            memcard_browser_copy_end(br, item, sel);
            break;
        case MEMCARD_ACTION_ERASE:
            memcard_browser_erase_end(br, item);
            break;
    }
    /* sort_mode is set to 0 here, so memcard_lists_sort runs; the sort by time below is not reached */
    br->sort_mode = 0;
    br->sort_req = 0;
    if (br->sort_mode != 1) {
        memcard_lists_sort(br);
    } else {
        for (chan = 0; chan < CARD_NUM_CHANS; chan++) {
            MemcardListItem* items = g_memcard_lists[chan];
            s32 count = 0;
            s32 i;

            for (i = 0; i < CARD_MAX_FILE; i++) {
                if (items[i].length != 0) {
                    count++;
                }
            }
            memcard_list_sort_time(items, s_memcard_replay_summaries[chan], 0, count);
        }
    }
}

/* SAVE ended (nothing to update: the list is read again). */
/* @orig main_rel 0x000C17CC */
void memcard_browser_save_end(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel) {
    (void)br;
    (void)item;
    (void)sel;
}

/* COPY ended: the destination entry becomes the written file (name, type, size, time) with a copy of the
 * source entry's data. */
/* @orig main_rel 0x000C17D0 */
void memcard_browser_copy_end(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel) {
    u32 size;

    (void)br;
    item->type = (u8)s_memcard_browser_type;
    item->length = s_memcard_browser_length;
    item->time = s_memcard_browser_time;
    strncpy(item->name_suffix, s_memcard_browser_name, sizeof(s_memcard_browser_name));
    size = 0; /* port: left unset on the console for other types (the browser lists no others) */
    if (item->type == MEMCARD_FILE_GHOST) {
        size = MEMCARD_GHOST_DATA_SIZE;
    } else if (item->type == MEMCARD_FILE_EMBLEM) {
        size = memcard_name_size(item->name_suffix, 5);
    } else if (item->type == MEMCARD_FILE_REPLAY) {
        size = memcard_name_size(item->name_suffix, 8);
    }
    if (item->data != NULL) {
        alloc_free(g_main_heap, item->data, "memcard.c", 13029);
        item->data = NULL;
    }
    item->data = alloc_calloc(g_main_heap, size, "memcard.c", 13032);
    if (sel->data != NULL) {
        mem_copy_fast(item->data, sel->data, size);
    }
}

/* ERASE ended: removes the entry from its list (the following entries move up). */
/* @orig main_rel 0x000C1ACC */
void memcard_browser_erase_end(MemcardBrowser* br, MemcardListItem* item) {
    s32 idx;
    s32 chan;
    s32 i;

    (void)br;
    if (item->data != NULL) {
        alloc_free(g_main_heap, item->data, "memcard.c", 13048);
        item->data = NULL;
    }
    for (i = 0; i < CARD_MAX_FILE; i++) {
        if (&g_memcard_lists[0][i] == item) {
            idx = i;
            chan = 0;
            break;
        }
        if (&g_memcard_lists[1][i] == item) {
            idx = i;
            chan = 1;
            break;
        }
    }
    if (i == CARD_MAX_FILE) {
        return; /* port: the console goes on with unset values (the entry is always found) */
    }
    for (i = idx; i < CARD_MAX_FILE - 1; i++) {
        g_memcard_lists[chan][i] = g_memcard_lists[chan][i + 1];
    }
    mem_set_fast(&g_memcard_lists[chan][CARD_MAX_FILE - 1], 0, sizeof(MemcardListItem));
}

/* Scales a GX RGB5A3 image (height x width texels, 4x4 tiles, big-endian) by `scale` (<= 1: each output
 * texel is the average of a 1/scale square) and returns the result as a new image of the same format
 * (alloc_malloc on the main heap; the caller frees it). */
/* @orig main_rel 0x000C1CFC */
void* memcard_image_scale(const void* src, u32 height, u32 width, f32 scale) {
    const u8* in;
    u8* out;
    u8* dst;
    u8* linear;
    u8* row;
    u32* red;
    u32* green;
    u32* blue;
    u32* alpha;
    u32 count;
    u32 out_bytes;
    u32 ty;
    u32 tx;
    u32 i;
    u32 x;
    u32 y;
    u32 j;
    u32 k;
    u32 idx;
    u32 sum_r;
    u32 sum_g;
    u32 sum_b;
    u32 sum_a;
    u32 r;
    u32 g;
    u32 b;
    u32 a;
    u16 texel;
    f32 area;
    f32 step;
    f32 out_w;
    f32 out_h;
    u32 new_w;
    u32 new_h;

    count = height * width;
    out_bytes = (u32)(scale * (scale * (f32)count)) * 2;
    out = alloc_malloc(g_main_heap, out_bytes, "memcard.c", 13096);
    linear = alloc_malloc(g_main_heap, out_bytes, "memcard.c", 13097);
    red = alloc_malloc(g_main_heap, count * sizeof(u32), "memcard.c", 13099);
    green = alloc_malloc(g_main_heap, count * sizeof(u32), "memcard.c", 13100);
    blue = alloc_malloc(g_main_heap, count * sizeof(u32), "memcard.c", 13101);
    alpha = alloc_malloc(g_main_heap, count * sizeof(u32), "memcard.c", 13102);

    /* decode the tiles into 8-bit channels */
    in = src;
    row = linear;
    for (ty = 0; ty < height / 4; ty++) {
        for (tx = 0; tx < width / 4; tx++) {
            for (i = 0; i < 16; i++) {
                texel = read_be_u16(in);
                in += 2;
                idx = (i & 3) + tx * 4 + ((i >> 2) + ty * 4) * width;
                if (texel & 0x8000) {
                    /* RGB555 */
                    alpha[idx] = 0xFF;
                    red[idx] = ((texel >> 10) & 0x1F) * 0xFF / 31;
                    green[idx] = ((texel >> 5) & 0x1F) * 0xFF / 31;
                    blue[idx] = (texel & 0x1F) * 0xFF / 31;
                } else {
                    /* RGB4A3 */
                    alpha[idx] = ((texel >> 12) & 7) * 0xFF / 7;
                    red[idx] = ((texel >> 8) & 0xF) * 0xFF / 15;
                    green[idx] = ((texel >> 4) & 0xF) * 0xFF / 15;
                    blue[idx] = (texel & 0xF) * 0xFF / 15;
                }
            }
        }
    }

    /* average 1/scale x 1/scale squares into a linear image */
    area = scale * scale;
    step = 1.0f / scale;
    out_w = (f32)width * scale;
    out_h = (f32)height * scale;
    for (y = 0; (f32)y < out_h; y++) {
        for (x = 0; (f32)x < out_w; x++) {
            sum_a = 0;
            sum_b = 0;
            sum_g = 0;
            sum_r = 0;
            for (j = 0; (f32)j < step; j++) {
                for (k = 0; (f32)k < step; k++) {
                    idx = k + ((u32)((f32)x / scale) + width * (j + (u32)((f32)y / scale)));
                    sum_r += red[idx];
                    sum_g += green[idx];
                    sum_b += blue[idx];
                    sum_a += alpha[idx];
                }
            }
            r = (u32)((f32)sum_r * area);
            g = (u32)((f32)sum_g * area);
            b = (u32)((f32)sum_b * area);
            a = (u32)((f32)sum_a * area);
            if (a < 0xE0) {
                /* RGB4A3 */
                texel = (u16)((g & 0xF0) | ((r << 4) & 0xF00) | ((b >> 4) & 0xF) | ((a << 7) & 0x7000));
            } else {
                /* RGB555 */
                texel = (u16)(((g << 2) & 0x3E0) | ((r << 7) & 0x7C00) | ((b >> 3) & 0x1F) | 0x8000);
            }
            /* port: stored big-endian, as the console does */
            row[0] = (u8)(texel >> 8);
            row[1] = (u8)texel;
            row += 2;
        }
    }

    /* the linear image into 4x4 tiles */
    new_w = (u32)out_w;
    new_h = (u32)out_h;
    dst = out;
    for (y = 0; y < new_h; y += 4) {
        for (x = 0; x < new_w; x += 4) {
            memcpy(dst, linear + (y * new_w + x) * 2, 8);
            memcpy(dst + 8, linear + ((y + 1) * new_w + x) * 2, 8);
            memcpy(dst + 0x10, linear + ((y + 2) * new_w + x) * 2, 8);
            memcpy(dst + 0x18, linear + ((y + 3) * new_w + x) * 2, 8);
            dst += 0x20;
        }
    }
    alloc_free(g_main_heap, alpha, "memcard.c", 13184);
    alloc_free(g_main_heap, blue, "memcard.c", 13185);
    alloc_free(g_main_heap, green, "memcard.c", 13186);
    alloc_free(g_main_heap, red, "memcard.c", 13187);
    alloc_free(g_main_heap, linear, "memcard.c", 13189);
    return out;
}

/* Copies a GX image with 4x4 tiles of 2-byte texels (src_w x src_h) into a bigger one (dst_w wide) at
 * texel (x, y); x and y are multiples of 4. */
/* @orig main_rel 0x000C23CC */
void memcard_image_blit(void* dst, u32 dst_w, u32 dst_h, const void* src, u32 src_w, u32 src_h, u32 x, u32 y) {
    u32 row = y / 4;
    u32 end = y + src_h;

    (void)dst_h;
    for (; y < end; y += 4, row++) {
        /* one row of tiles: 4 lines of 2-byte texels = 8 bytes per texel column */
        mem_copy_fast((u8*)dst + (x + row * dst_w) * 8, (const u8*)src + row * src_w * 8, src_w * 8);
    }
}

/* ---- the automatic save of the game data (after races, in the menus) ------------------------------- */

/* Starts an automatic save: keeps the race set-up in the game data's header and resets the state of
 * memcard_autosave_update (the "Saving" indicator appears after 3 frames). */
/* @orig main_rel 0x000C2454 */
void memcard_autosave_start(void) {
    s_memcard_autosave_started = 0;
    s_memcard_autosave_no_card = 0;
    memcard_save_header_store();
    s_memcard_autosave_delay = 3;
    s_memcard_autosave_done = 0;
}

/* One "saving" arrow of the indicator (bitmap `id`), its colour pulsing with `phase` (0..1). */
static inline void memcard_autosave_arrow(u32 id, f32 x, f32 y, f32 scale_x, f32 alpha, f32 phase, GXColor color,
                                          GXColor color_add, s32 set_alpha) {
    FontSprite sprite = g_font_sprite_default;
    s32 v = (s32)(127.0f * phase);

    color_add.r = (u8)v;
    color.r = (u8)v;
    color.g = (u8)v;
    sprite.id = id;
    sprite.x = x;
    sprite.y = y;
    sprite.scale_x = scale_x;
    sprite.scale_y = 0.5f;
    sprite.color = color;
    sprite.color_add = color_add;
    sprite.vertex_func = (FontSpriteVertexFunc)(void*)sprite_vtx_color_lerp;
    if (set_alpha) {
        sprite.alpha = alpha;
    }
    sprite.z = 0.05f;
    sprite_put(&sprite);
}

/* One end of the indicator's bar (the arrow bitmap 5 scaled to 24x50; the right one turned around). */
static inline void memcard_autosave_bar_end(f32 x, f32 y, u32 flags, s32 flip) {
    FontSprite sprite = g_font_sprite_default;
    u16 w;
    u16 h;

    sprite.id = 5;
    sprite.x = x;
    sprite.y = y;
    sprite.flags = flags;
    if (flip) {
        sprite.rot_z = -0x8000;
    }
    sprite.color = MEMCARD_COLOR(0x00, 0x00, 0x00, 0xFF);
    w = bitmap_get_width(5);
    sprite.scale_x *= 24.0f / (f32)w;
    h = bitmap_get_height(sprite.id);
    sprite.alpha = 0.5f;
    sprite.scale_y *= 50.0f / (f32)h;
    sprite_put(&sprite);
}

/* A black bar (bitmap 18) of w x h behind the indicator. */
static inline void memcard_autosave_bar(f32 x, f32 y, f32 alpha, f32 w, f32 h) {
    FontSprite sprite = g_font_sprite_default;

    sprite.id = 0x12;
    sprite.x = x;
    sprite.y = y;
    sprite.flags = 10;
    sprite.color = MEMCARD_COLOR(0x00, 0x00, 0x00, 0xFF);
    sprite.alpha = alpha;
    sprite_put_frame(&sprite, w, h, 2.0f, 2.0f);
}

/* The text settings of the indicator's lines. */
static inline void memcard_autosave_font(void) {
    font_print_reset();
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_space_scale(0.5f);
        font_print_add_flags(0x80000000u);
    }
}

/* Runs the automatic save of the game data started by memcard_autosave_start, once per frame: without a card in slot
 * A asks to put the original card back (A: retry, B: go on without saving); else saves the game data
 * (if the progress changed) and, while the card is written, draws the "Saving" indicator in the lower
 * right corner and the scrolling "do not touch" line. Returns 1 while the caller has to wait. */
/* @orig main_rel 0x000C24A4 */
s32 memcard_autosave_update(void) {
    char date[0x20];
    OSCalendarTime td;
    MemcardRequest req;
    FontSprite sprite;
    char name[0x20];
    MemcardSlot* slot;
    u8 busy;
    s32 active;
    s32 y;
    f32 phase;
    f32 step;
    f32 x;
    u32 offset;

    if (s_memcard_autosave_done != 0) {
        return 0;
    }

    if (s_memcard_autosave_no_card != 0) {
        /* "No Memory Card found in Slot A. Please re-insert the original Memory Card ..." */
        GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};

        font_set_proportional(1);
        font_set_spacing(1.5f);
        font_frame_begin();
        memcard_autosave_font();
        font_print_set_shadow();
        font_print_set_gap(0.0f, 8.0f);
        font_print_set_scale(0.7f, 0.7f);
        font_print_set_z(0.02f);
        font_print_set_align(9);
        font_print_set_pos(320.0f, 240.0f);
        font_printf(MEMCARD_MSG(101));
        font_frame_draw_z(&white, 0.0201f, 40.0f);
        font_set_proportional(0);
        font_set_spacing(0.0f);
        if (s_memcard_slots[0].card_state != CARD_RESULT_NOCARD && (g_pad_buttons[0].pressed & PAD_BUTTON_A)) {
            s_memcard_autosave_no_card = 0; /* retry */
        } else if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
            /* go on without saving */
            s_memcard_autosave_no_card = 0;
            s_memcard_last_result = MEMCARD_RESULT_OVERWRITE_DECLINED;
            s_memcard_autosave_done = 1;
            return 0;
        }
        return 1;
    }

    if (s_memcard_slots[0].card_state == CARD_RESULT_NOCARD) {
        s32 known;

        if (progress_differs_from_save() == 0) {
            return 0; /* nothing to save */
        }
        if (s_memcard_game_chan == -1) {
            known = 0;
        } else if (s_memcard_slots[s_memcard_game_chan].game_serial_valid == 0) {
            known = 0;
        } else {
            known = 1;
        }
        if (known == 0) {
            return 0;
        }
        if (s_memcard_last_result == MEMCARD_RESULT_CARD_REMOVED) {
            s_memcard_autosave_no_card = 0;
            return 0;
        }
        s_memcard_autosave_no_card = 1;
        return 1;
    }

    if (s_memcard_autosave_started == 0) {
        if (progress_store_to_save() != 0) {
            u8* dst = (u8*)g_save_header + sizeof(u32);

            /* the race set-up after the save time (port: host byte order, the port's own format) */
            mem_copy_fast(dst, g_race_setup.slider, sizeof(g_race_setup.slider));
            mem_copy_fast(dst + sizeof(g_race_setup.slider), &g_race_setup.cup, 3 * sizeof(s16));
            mem_copy_fast(dst + sizeof(g_race_setup.slider) + 3 * sizeof(s16), g_race_setup.players,
                          sizeof(g_race_setup.players));
            /* the comment: today's date over the first 8 characters of the game comment */
            if (s_memcard_game_chan >= 0) {
                strncpy(name, s_memcard_slots[s_memcard_game_chan].game_comment, sizeof(name));
            } else {
                /* port: the console reads the memory before the slots here (the game card is known by now) */
                memset(name, 0, sizeof(name));
            }
            OSTicksToCalendarTime(OSGetTime(), &td);
            sprintf(date, "%02d/%02d/%02d ", td.year % 100, td.mon + 1, td.mday);
            strncpy(name, date, 8);
            memset(&req, 0, sizeof(req));
            req.type = MEMCARD_FILE_GAME;
            req.flags = MEMCARD_FILE_FLAG_AUTO;
            req.flags |= MEMCARD_FILE_FLAG_QUIET_END;
            req.data = &g_save_data;
            req.file_name = name;
            memcard_request(MEMMODE_SAVE, 0, &req);
        }
        s_memcard_autosave_started = 1;
        return 1;
    }

    /* the save runs: is a card operation still busy (not showing its end message)? */
    busy = memcard_get_busy();
    active = 0;
    if (busy & 1) {
        slot = &s_memcard_slots[0];
        if (slot->mode == MEMMODE_LOAD) {
            if (!(slot->flags & MEMCARD_SLOT_LOAD_HIDDEN) && !(slot->flags & MEMCARD_SLOT_MESSAGE)) {
                active |= 1;
            }
        } else if (!(slot->flags & MEMCARD_SLOT_MESSAGE)) {
            active |= 1;
        }
    }
    if (busy & 2) {
        slot = &s_memcard_slots[1];
        if (slot->mode == MEMMODE_LOAD) {
            if (!(slot->flags & MEMCARD_SLOT_LOAD_HIDDEN) && !(slot->flags & MEMCARD_SLOT_MESSAGE)) {
                active |= 1;
            }
        } else if (!(slot->flags & MEMCARD_SLOT_MESSAGE)) {
            active |= 1;
        }
    }
    if (active == 0) {
        s_memcard_autosave_delay = 3;
        return 0;
    }
    if (s_memcard_slots[0].submode == MEMSUB_FORMAT_QUERY || s_memcard_slots[1].submode == MEMSUB_FORMAT_QUERY) {
        s_memcard_autosave_delay = 3;
        return 0;
    }
    if (s_memcard_autosave_delay != 0) {
        s_memcard_autosave_delay--;
        return 0;
    }

    /* the "Saving" indicator */
    if (g_game_mode == MD_STORY) {
        y = 360;
    } else if (g_game_mode == MD_CUSTOMIZE) {
        y = 380;
    } else {
        y = 420;
    }
    sprite_push_wide();
    sprite_set_wide_center(0x230);
    phase = (f32)(g_main_loop_count % 40) / 40.0f;
    sprite = g_font_sprite_default;
    sprite.id = 1;
    sprite.x = 580.0f;
    sprite.y = (f32)y;
    sprite.scale_x = 1.0f;
    sprite.scale_y = 1.0f;
    sprite.z = 0.05f;
    sprite_put(&sprite);
    memcard_autosave_arrow(10, 565.0f, (f32)(y + 20), 0.7f, 0.0f, phase, MEMCARD_COLOR(0x00, 0x00, 0xFF, 0x00),
                           MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00), 0);
    phase = (f32)(phase + 0.2);
    if (phase > 1.0f) {
        phase -= 1.0f;
    }
    memcard_autosave_arrow(9, 555.0f, (f32)(y + 20), 0.4f, 0.8f, phase, MEMCARD_COLOR(0x00, 0x00, 0xFF, 0x00),
                           MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00), 1);
    phase = (f32)(phase + 0.2);
    if (phase > 1.0f) {
        phase -= 1.0f;
    }
    memcard_autosave_arrow(9, 545.0f, (f32)(y + 20), 0.4f, 0.5f, phase, MEMCARD_COLOR(0x00, 0x00, 0xFF, 0x00),
                           MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00), 1);
    phase = (f32)(phase + 0.2);
    if (phase > 1.0f) {
        phase -= 1.0f;
    }
    memcard_autosave_arrow(9, 535.0f, (f32)(y + 20), 0.4f, 0.2f, phase, MEMCARD_COLOR(0x00, 0x00, 0xFF, 0x00),
                           MEMCARD_COLOR(0x00, 0xFF, 0xFF, 0x00), 1);

    /* "Saving", blinking */
    if ((g_main_loop_count & 0x3F) < 0x30) {
        memcard_autosave_font();
        font_print_set_align(0x12);
        font_print_set_pos(577.0f, (f32)(y + 18));
        font_print_set_scale(0.7f, 0.7f);
        font_print_set_vertex_func((void*)sprite_vtx_outline);
        font_print_set_vertex_param(5.0f);
        font_print_set_gap(-2.0f, 0.0f);
        if (g_language != LANGUAGE_JAPANESE) {
            font_print_set_gap(-1.0f, 0.0f);
        }
        font_print_set_z(0.05f);
        font_printf(MEMCARD_MSG(96));
    }
    memcard_autosave_bar(570.0f, (f32)(y + 18), 0.5f, 120.0f, 50.0f);
    memcard_autosave_bar_end(510.0f, (f32)(y + 18), 11, 0);
    memcard_autosave_bar_end(654.0f, (f32)(y + 18), 9, 1);
    sprite_pop_wide();

    /* the scrolling line "Accessing the Memory Card in Slot A. Do not touch ..." */
    sprite_push_wide();
    sprite_set_wide_center(0x140);
    memcard_autosave_bar(320.0f, (f32)(y + 18), 0.3f, 1000.0f, 50.0f);
    memcard_autosave_font();
    font_print_set_align(8);
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(0.11f);
    font_print_set_color(MEMCARD_COLOR(0xFF, 0xFF, 0x00, 0xFF));
    step = font_get_text_width(MEMCARD_MSG(95)) + 30.0f;
    offset = (u32)g_frame_counter % (u32)step;
    x = -step + (step - (f32)offset);
    while (x < 640.0f) {
        font_print_set_pos(x, (f32)(y + 18));
        font_printf(MEMCARD_MSG(95));
        x += step;
    }
    sprite_pop_wide();
    return 0;
}

/* ---- the game data ------------------------------------------------------------------------------ */

/* 0x3D11C: the machines of the four players in the reset game data. */
static const s16 s_memcard_default_machines[PAD_MAX_CONTROLLERS] = {6, 2, 5, 4};

/* Resets the game data: clears it (without the slots' message state behind the file part), takes the
 * current controller calibration, screen mode and the default button assignment, and sets up the race
 * set-up block (sliders 50, the default machines in colour 0). */
/* @orig main_rel 0x000C3378 */
void memcard_save_data_reset(void) {
    MemcardSaveHeader* header;
    s32 i;

    mem_set_fast(&g_save_data, 0, offsetof(MemcardSaveData, msg_shown));
    g_save_data.serial_0 = 0;
    g_save_header = (u32*)(void*)&g_save_data.header; /* port: 2-byte aligned, as on the console */
    g_save_data.serial_16 = 0;
    g_save_data.serial_32 = 0;
    g_save_data.serial_48 = 0;
    g_save_data.rumble_mask = 0xF;
    mem_copy_fast(g_save_data.pad_gate, g_pad_gate[0], sizeof(g_save_data.pad_gate));
    mem_copy_fast(g_save_data.pad_deadzone, g_pad_deadzone[0], sizeof(g_save_data.pad_deadzone));
    mem_copy_fast(g_save_data.wheel_range, g_pad_wheel_range, sizeof(g_save_data.wheel_range));
    mem_copy_fast(g_save_data.wheel_deadzone, g_pad_wheel_deadzone, sizeof(g_save_data.wheel_deadzone));
    g_save_data.screen_mode = (u8)prog_get_screen_mode();
    pad_reset_config();
    mem_copy_fast(g_save_data.pad_config, g_pad_config, sizeof(g_save_data.pad_config));
    mem_copy_fast(g_save_data.ax_controls, g_pad_ax_controls, sizeof(g_save_data.ax_controls));
    header = memcard_save_header();
    header->slider[0] = 50;
    header->slider[1] = 50;
    header->slider[2] = 50;
    header->slider[3] = 50;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        header->players[i].machine = s_memcard_default_machines[i];
        header->players[i].color_bit = 1;
    }
}

/* Applies loaded game data: rumble ports, controller calibration and button assignment, the screen mode
 * (only 0 or 1), the race set-up block and the game progress. */
/* @orig main_rel 0x000C34F0 */
void memcard_save_data_apply(void) {
    const u8* src;
    u8 screen_mode;

    rumble_set_port_mask(g_save_data.rumble_mask);
    mem_copy_fast(g_pad_gate[0], g_save_data.pad_gate, sizeof(g_save_data.pad_gate));
    mem_copy_fast(g_pad_deadzone[0], g_save_data.pad_deadzone, sizeof(g_save_data.pad_deadzone));
    mem_copy_fast(g_pad_wheel_range, g_save_data.wheel_range, sizeof(g_save_data.wheel_range));
    mem_copy_fast(g_pad_wheel_deadzone, g_save_data.wheel_deadzone, sizeof(g_save_data.wheel_deadzone));
    mem_copy_fast(g_pad_config, g_save_data.pad_config, sizeof(g_save_data.pad_config));
    mem_copy_fast(g_pad_ax_controls, g_save_data.ax_controls, sizeof(g_save_data.ax_controls));
    screen_mode = 1;
    if (g_save_data.screen_mode <= 1) {
        screen_mode = g_save_data.screen_mode;
    }
    prog_set_screen_mode(screen_mode);
    /* after the save time: the parts of g_race_setup (port: host byte order, the port's own format) */
    src = (const u8*)g_save_header + sizeof(u32);
    mem_copy_fast(g_race_setup.slider, src, sizeof(g_race_setup.slider));
    src += sizeof(g_race_setup.slider);
    mem_copy_fast(&g_race_setup.cup, src, 3 * sizeof(s16)); /* cup, cup_course, course */
    src += 3 * sizeof(s16);
    mem_copy_fast(g_race_setup.players, src, sizeof(g_race_setup.players));
    src += sizeof(g_race_setup.players);
    if ((u32)(src - ((const u8*)g_save_header + sizeof(u32))) != sizeof(MemcardSaveHeader) - sizeof(u32)) {
        GAME_PANIC_AT("memcard.c", 13618, "OKASII by tokieda\n");
    }
    progress_load_from_save();
}

/* The current date packed into a word (the save time of the game data): bits 0..5 minute, 6..10 hour,
 * 11..15 day, 16..19 month (0..11), 20..25 year - 2003. */
/* @orig main_rel 0x000C3688 */
u32 memcard_pack_time(void) {
    OSCalendarTime td;

    OSTicksToCalendarTime(OSGetTime(), &td);
    return (u32)(td.min & 0x3F) + ((u32)(td.hour & 0x1F) << 6) + ((u32)(td.mday & 0x1F) << 11) +
           ((u32)(td.mon & 0xF) << 16) + ((u32)((td.year - 2003) & 0x3F) << 20);
}

/* Copies the parts of g_race_setup the menus restore after a reset into the block after the save time. */
/* @orig main_rel 0x000C36EC */
void memcard_save_header_store(void) {
    u8* dst;

    /* port: host byte order (the save data is the port's own format) */
    dst = (u8*)g_save_header + sizeof(u32);
    mem_copy_fast(dst, g_race_setup.slider, sizeof(g_race_setup.slider));
    dst += sizeof(g_race_setup.slider);
    mem_copy_fast(dst, &g_race_setup.cup, 3 * sizeof(s16)); /* cup, cup_course, course */
    dst += 3 * sizeof(s16);
    mem_copy_fast(dst, g_race_setup.players, sizeof(g_race_setup.players));
    dst += sizeof(g_race_setup.players);
    if ((u32)(dst - ((u8*)g_save_header + sizeof(u32))) != sizeof(MemcardSaveHeader) - sizeof(u32)) {
        GAME_PANIC_AT("memcard.c", 13688, "OKASII by tokieda\n");
    }
}

/* After a reset during a save (s_memcard_save_name is still set): mounts the card of the last operation
 * and finishes the interrupted save by hand: if the temporary file "<name>.000" exists it is deleted
 * when "<name>.dat" exists, else renamed to it. Synchronous. */
/* @orig main_rel 0x000C37A0 */
void memcard_reset_recover(void) {
    char tmp_name[0x20];
    char name[0x20];
    CARDFileInfo info;
    void* work_area;
    s32 chan;
    s32 result;

    if (s_memcard_save_name[0] == '\0') {
        return;
    }
    chan = s_memcard_active_slot;
    work_area = alloc_calloc(g_main_heap, CARD_WORKAREA_SIZE, "memcard.c", 13716);
    while (CARDGetResultCode(chan) == CARD_RESULT_BUSY) {
        /* port: safe point - the running card call completes as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    while (CARDUnmount(chan) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    while ((result = CARDMount(chan, work_area, NULL)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (result != CARD_RESULT_READY) {
        if (work_area != NULL) {
            alloc_free(g_main_heap, work_area, "memcard.c", 13739);
        }
        s_memcard_save_name[0] = '\0';
        return;
    }
    strcpy(name, s_memcard_save_name);
    strcat(name, ".000");
    while ((result = CARDOpen(chan, name, &info)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (result != CARD_RESULT_READY) {
        /* no temporary file: nothing to do */
        while (CARDUnmount(chan) == CARD_RESULT_BUSY) {
            /* port: safe point */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
        if (work_area != NULL) {
            alloc_free(g_main_heap, work_area, "memcard.c", 13762);
        }
        s_memcard_save_name[0] = '\0';
        return;
    }
    strcpy(name, s_memcard_save_name);
    strcat(name, ".dat");
    while ((result = CARDOpen(chan, name, &info)) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (result == CARD_RESULT_READY) {
        strcpy(name, s_memcard_save_name);
        strcat(name, ".000");
        while (CARDDelete(chan, name) == CARD_RESULT_BUSY) {
            /* port: safe point */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
    } else if (result == CARD_RESULT_NOFILE) {
        strcpy(tmp_name, s_memcard_save_name);
        strcat(tmp_name, ".000");
        while (CARDRename(chan, tmp_name, name) == CARD_RESULT_BUSY) {
            /* port: safe point */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
    }
    while (CARDUnmount(chan) == CARD_RESULT_BUSY) {
        /* port: safe point */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (work_area != NULL) {
        alloc_free(g_main_heap, work_area, "memcard.c", 13807);
    }
    s_memcard_save_name[0] = '\0';
}
