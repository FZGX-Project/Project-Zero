/* memcard.h - memcard.c of main.rel: the memory card operations (mount, check, format, load, save,
 * list, delete) run as a state machine per card slot, and the save data.
 *
 * An operation (a "mode", MEMMODE_*) is started with memcard_request(); every frame the dispatcher
 * runs the mode's update function and the current step ("submode", MEMSUB_*): a submode has a start
 * function (called once when it becomes current) and a poll function (called every frame after it),
 * see g_memcard_sub_start / g_memcard_sub_poll. The names of the modes and submodes are the game's
 * own (debug strings). */
/* Subsystem document: docs/game/saves.md */
#ifndef FZGX_MAIN_MEMCARD_H
#define FZGX_MAIN_MEMCARD_H

#include "game.h"
#include "dolphin/card.h"
#include "main/font.h"
#include "main/_prolog.h"
#include "main/archive.h"

#define UNIT_main_rel_memcard

/* ---- requests ------------------------------------------------------------------------------- */

/* The file types (index of the file descriptions s_memcard_file_descs). */
enum MemcardFileType {
    MEMCARD_FILE_DEBUG = 0,  /* "f_zero_debug": the debug word (g_alloc_check), 4 bytes */
    MEMCARD_FILE_GAME = 1,   /* "f_zero": the game data (g_save_data), 0x59E0 bytes, always in slot A */
    MEMCARD_FILE_GHOST = 2,  /* "fzg" + suffix: a ghost, size given by the request */
    MEMCARD_FILE_GARAGE = 3, /* "fzc": the custom machines (garage), 0x20700 bytes */
    MEMCARD_FILE_EMBLEM = 4, /* "fze" + suffix: an emblem, size given by the request */
    MEMCARD_FILE_REPLAY = 5, /* "fzr" + suffix: a replay, size given by the request */
    MEMCARD_FILE_TYPE_NUM
};

/* The operations (MemcardSlot.mode; memcard_request's mode). */
enum MemcardMode {
    MEMMODE_SAVE = 0,
    MEMMODE_SAVE_SECTOR = 1, /* write only one part of a file (unused: no file description has a sector) */
    MEMMODE_LOAD = 2,
    MEMMODE_LIST = 3,          /* list the game's files on the card */
    MEMMODE_LIST_AND_LOAD = 4, /* list them and load each */
    MEMMODE_DELETE = 5,
    MEMMODE_CHECK = 6, /* check the files of a list (MemcardListEntry[CARD_MAX_FILE]) */
    MEMMODE_NUM
};

/* The steps of the operations (MemcardSlot.submode*). */
enum MemcardSubmode {
    MEMSUB_HALT = 0, /* reached only on a programming error: reports and stops */
    MEMSUB_ERROR = 1,
    MEMSUB_NOSAVE_EXIT = 2,
    MEMSUB_MOUNT = 3,
    MEMSUB_CHECK = 4,
    MEMSUB_FORMAT_QUERY = 5,
    MEMSUB_FORMAT = 6,
    MEMSUB_GET_SERIAL = 7,
    MEMSUB_DELETE_TMP = 8,
    MEMSUB_CHECK_FREE = 9,
    MEMSUB_CHECK_EXIST = 10,
    MEMSUB_OVERWRITE_QUERY = 11,
    MEMSUB_DELETE_FILE = 12,
    MEMSUB_CREATE_TMP = 13,
    MEMSUB_GET_STAT = 14,
    MEMSUB_SAVE_TMP = 15,
    MEMSUB_SET_STAT = 16,
    MEMSUB_DELETE_OLD = 17,
    MEMSUB_RENAME = 18,
    MEMSUB_CHECK_FREE_LAST = 19,
    MEMSUB_SAVE_END = 20,
    MEMSUB_NOLOAD_EXIT = 21,
    MEMSUB_FORMAT_END = 22,
    MEMSUB_LOAD_FILE = 23,
    MEMSUB_LOAD_END = 24,
    MEMSUB_GET_LIST = 25,
    MEMSUB_LIST_END = 26,
    MEMSUB_NOLIST_EXIT = 27,
    MEMSUB_DELETE_NAME = 28,
    MEMSUB_DELETE_END = 29,
    MEMSUB_NODEL_EXIT = 30,
    MEMSUB_NOFILE_CHECKFREE = 31,
    MEMSUB_NOLOAD_EXIT_NOMSG = 32,
    MEMSUB_GET_LIST_MIDDLE = 33,
    MEMSUB_CHECK_END = 34,
    MEMSUB_GET_LIST_NOBAR = 35,
    MEMSUB_SAVE_SECTOR_TMP = 36,
    MEMSUB_SAVE_HEADER_TMP = 37,
    MEMSUB_ENCODING = 38,
    MEMSUB_ATTRIBUTE = 39,
    MEMSUB_NUM
};

/* "None" for MemcardSlot.mode / submode* and the slot selection. */
#define MEMCARD_NONE 0xFF
/* MemcardSlot.mode: the operation is over; the dispatcher (memcard_update) ends it. */
#define MEMCARD_MODE_END 0xFE

/* Results of the game's own (MemcardFile.result) besides the CARD_RESULT_* codes; they are mapped to
 * messages by memcard_sub_error_start. */
#define MEMCARD_RESULT_OTHER_CARD (-0x77)          /* the game data belongs to another card (serial number) */
#define MEMCARD_RESULT_SELECT_CANCELED (-0x78)     /* the slot selection ended with "cancel" */
#define MEMCARD_RESULT_FORMATTED (-0x79)           /* the card was formatted instead: nothing loaded */
#define MEMCARD_RESULT_WRONG_FILE (-0x7A)          /* the file is too small or of another version */
#define MEMCARD_RESULT_CARD_REMOVED (-0x7B)        /* the card was pulled out during the operation */
#define MEMCARD_RESULT_BROKEN_DATA (-0x7C)         /* the checksum (or the card serial) does not match */
#define MEMCARD_RESULT_OVERWRITE_DECLINED (-0x7D)  /* "no" to the overwrite query */
#define MEMCARD_RESULT_FORMAT_DECLINED (-0x7E)     /* "no" to the format query */
#define MEMCARD_RESULT_WRONG_SECTOR (-0x7F)        /* the card's sector size is not 8 KB (card_state) */

/* MemcardFile.flags (the request's flags plus state bits). */
/* nothing sets it; memcard_sub_error_start switches over it together with MEMCARD_FILE_FLAG_NO_RETRY and the offer
 * flags to pick the second message line: alone or with NO_RETRY it picks the line they pick without it, with an offer
 * flag the mode's plain line instead of the offer's */
#define MEMCARD_FILE_FLAG_00000001 0x0001
#define MEMCARD_FILE_FLAG_NO_RETRY 0x0002      /* no retry (Y) is offered: set after an I/O error of many
                                                  card steps (CARD_RESULT_IOERROR), for a broken file
                                                  (MEMCARD_RESULT_BROKEN_DATA: checksum or serial mismatch) and by
                                                  the emblem maker's garage load; cleared when an operation moves
                                                  from the pending slot, by A on a delete offer and for another
                                                  character set (CARD_RESULT_ENCODING) in the emblem maker */
#define MEMCARD_FILE_FLAG_AUTO 0x0004          /* automatic: an existing file is overwritten without a query and
                                                  the end message closes by itself after 45 frames; forced for
                                                  MEMCARD_FILE_DEBUG; cleared by an error */
#define MEMCARD_FILE_FLAG_WAIT 0x0008          /* the 45-frame wait of the end message runs */
#define MEMCARD_FILE_FLAG_CALLER_BUFFER 0x0020 /* data is the caller's buffer (not allocated here) */
#define MEMCARD_FILE_FLAG_FREE_VALID 0x0080    /* free_bytes / free_files are valid */
#define MEMCARD_FILE_FLAG_CREATE 0x0100        /* a missing file is not an error yet (MEMSUB_NOFILE_CHECKFREE) */
#define MEMCARD_FILE_FLAG_WRITING 0x0200       /* the card is being written (format, save): no reset (memcard_is_writing) */
#define MEMCARD_FILE_FLAG_FORMAT_OFFER 0x0400  /* the error message offers to format the card (X) */
#define MEMCARD_FILE_FLAG_DELETE_OFFER 0x0800  /* the error message offers to delete the broken file (A) */
#define MEMCARD_FILE_FLAG_NAME2 0x1000         /* a second file name (name2) is used */
#define MEMCARD_FILE_FLAG_QUIET_END 0x2000     /* MEMMODE_LOAD ends without the MEMSUB_LOAD_END message */
#define MEMCARD_FILE_FLAG_OVERWRITE 0x4000     /* an existing file is overwritten without a query */
#define MEMCARD_FILE_FLAG_SILENT 0x8000        /* errors end the operation without a message */
#define MEMCARD_FILE_FLAG_SET_SERIAL 0x10000   /* (game file) the card's serial number goes into the game data */

/* Payload size of a ghost file (MEMCARD_FILE_GHOST; the size is not part of its name). */
#define MEMCARD_GHOST_DATA_SIZE 0x3EA8

/* A memory card file operation, handed to memcard_request (cleared to 0 by the callers first). */
typedef struct MemcardRequest {
    /* 0x00 */ u8 type; /* MEMCARD_FILE_* */
    /* 0x01 */ u8 pad_01[3];
    /* A union of one member: accesses through a union may alias any type, so the compiler keeps the loads and
       stores of this field in the order of the console's code; a plain field would let it reorder them. */
    /* 0x04 */ union {
        u32 flags; /* MEMCARD_FILE_FLAG_* etc. (copied to MemcardFile.flags) */
    };
    /* 0x08 */ char* file_name;          /* text for the file (title: memcard_make_comment + user name); read later */
    /* 0x0C */ void* data;               /* the caller's buffer (variable-size files, lists) */
    /* 0x10 */ u32 data_size;            /* bytes, for the file types without a fixed size */
    /* 0x14 */ const char* name_suffix;  /* appended to the type's file name */
    /* 0x18 */ const char* name2_suffix; /* the same for the second name (MEMCARD_FILE_FLAG_NAME2) */
    /* 0x1C */ u32 unused_1C;  /* not used by the game */
    /* 0x20 */ u32 list_types; /* LIST modes: the file types to list (1 << MEMCARD_FILE_*), copied to
                                  MemcardFile.list_types */
} MemcardRequest;          /* size = 0x24 (console) */

/* Description of a file type (s_memcard_file_descs, .rodata 0x4AE0). */
typedef struct MemcardFileDesc {
    /* 0x00 */ char file_name[0x1F];   /* name on the card (variable-size types: + the request's suffix) */
    /* 0x1F */ u8 type;                /* MEMCARD_FILE_* (its own index) */
    /* 0x20 */ char banner_file[0x1C]; /* banner and icon file on the disc */
    /* 0x3C */ u8 unused_3C[2];       /* not used by the game (0 in every description) */
    /* 0x3E */ u8 version;        /* written to byte 3 of the file's data header */
    /* 0x3F */ u8 kind;           /* 'O'..'T' ('P': debug file); picks the "not enough space" messages */
    /* 0x40 */ u32 data_size;     /* bytes, 0: given by the request */
    /* 0x44 */ s32 sector_offset; /* MEMMODE_SAVE_SECTOR part (offset in data and file), -1: none */
    /* 0x48 */ u32 sector_size;
} MemcardFileDesc; /* size = 0x4C */

/* One entry of the list a MEMMODE_CHECK request passes as data (CARD_MAX_FILE entries). */
typedef struct MemcardListEntry {
    /* 0x00 */ u32 used; /* non-zero: the entry is valid */
    /* 0x04 */ u8 type;  /* MEMCARD_FILE_* */
    /* 0x05 */ u8 pad_05[3];
    /* 0x08 */ const MemcardFileDesc* desc; /* set by memcard_request */
    /* 0x0C */ char name_suffix[0x20];      /* the file name after the type's prefix; "": any file of the type */
    /* 0x2C */ u32 found;                   /* set when the file is on the card; cleared by memcard_request */
} MemcardListEntry;                         /* size = 0x30 (console) */

/* One entry of the list the LIST modes fill in (the caller's buffer, MemcardRequest.data): a file of
 * the game found on the card. */
typedef struct MemcardListItem {
    /* 0x00 */ u8 broken; /* MEMMODE_LIST_AND_LOAD: 1 = the loaded data failed the check (outside the
                             selection mode; there the entry is removed instead) */
    /* 0x01 */ u8 type;   /* MEMCARD_FILE_* */
    /* 0x02 */ char name_suffix[0x22]; /* the file name after the type's prefix, without ".dat" */
    /* 0x24 */ u32 length;             /* CARDStat.length */
    /* 0x28 */ u32 time;               /* CARDStat.time */
    /* 0x2C */ void* data;             /* MEMMODE_LIST_AND_LOAD: the loaded file (main heap); in a race
                                          (MD_GAME) ghosts and replays only as a MemcardGhostSummary /
                                          MemcardReplaySummary */
} MemcardListItem;                     /* size = 0x30 (console) */

/* Entries of a slot's list in g_memcard_lists (CARD_MAX_FILE are used). */
#define MEMCARD_LIST_SIZE 128

/* MEMMODE_LIST_AND_LOAD in a race: the parts of a ghost file the race needs (from its MemcardGhostRecord). */
typedef struct MemcardGhostSummary {
    /* 0x0 */ u8 machine;    /* MemcardGhostRecord.machine */
    /* 0x1 */ u8 course;     /* MemcardGhostRecord.course */
    /* 0x2 */ u8 time_min;   /* the ghost's race time */
    /* 0x3 */ u8 time_sec;
    /* 0x4 */ u16 time_msec;
    /* 0x6 */ u8 custom;     /* MemcardGhostRecord.custom and the custom machine's parts */
    /* 0x7 */ u8 body;
    /* 0x8 */ u8 cockpit;
    /* 0x9 */ u8 booster;
} MemcardGhostSummary; /* size = 0xA */

/* MEMMODE_LIST_AND_LOAD in a race: the parts of a replay file the race needs (read from its bit stream
 * by replay.c main_rel 0xF4810, whose outputs 1, 4, 5, 2, 7 and 8 they are). */
typedef struct MemcardReplaySummary {
    /* 0x0 */ u8 course;
    /* 0x1 */ u8 mode;       /* the race mode (memcard_draw_race_mode) */
    /* 0x2 */ u8 difficulty; /* Grand Prix difficulty */
    /* 0x3 */ u8 machine;    /* the machine (41.. with custom set: a custom machine) */
    /* 0x4 */ u8 custom;
    /* 0x5 */ u8 parts[3];   /* a custom machine's body, cockpit and booster */
} MemcardReplaySummary; /* size = 0x8 */

/* The start of every file of the game (MemcardFile.data); the payload follows. */
typedef struct MemcardFileHeader {
    /* 0x00 */ u16 checksum; /* main_rel 0x1563E8 over the rest of the file (from 0x02, file_size - 2 bytes) */
    /* 0x02 */ u8 type;      /* MEMCARD_FILE_* */
    /* 0x03 */ u8 version;   /* MemcardFileDesc.version */
    /* 0x04 */ char comment[0x20];  /* first comment line (CARDStat.commentAddr): "F-ZERO GX" */
    /* 0x24 */ char comment2[0x20]; /* second line: the request's file_name */
    /* 0x44 */ u8 unused_44[0x1C];    /* not used by the game (zero: the buffer is allocated cleared) */
    /* 0x60 */ u8 banner_icons[0x2000]; /* banner and icon images (CARDStat.iconAddr), from the disc */
} MemcardFileHeader;                    /* size = 0x2060 */

/* The start of the payload of a ghost file (MEMCARD_FILE_GHOST): the record of the ghost's race. ghost.c
 * (main_rel 0xEF768) writes it from its 0x28-byte record of the ghost, followed by the recorded data. */
typedef struct MemcardGhostRecord {
    /* 0x00 */ u8 machine;     /* machine id (41.. with custom set: a custom machine) */
    /* 0x01 */ u8 course;      /* course id */
    /* 0x02 */ u8 slider;      /* written from the slider of player 0 (g_race_setup.slider[0] << 8, which keeps
                                  only the low 8 bits: always 0); not read */
    /* 0x03 */ u8 is_valid;    /* 1 for a recorded ghost; ghost.c (main_rel 0xEB8F4) lists only records where it
                                  is nonzero */
    /* 0x04 */ u8 custom;      /* nonzero: a custom machine, built from the three parts below */
    /* 0x05 */ u8 body;
    /* 0x06 */ u8 cockpit;
    /* 0x07 */ u8 booster;
    /* 0x08 */ u8 name[0x10];  /* the ghost's name (written as "FZ"; printed as "name1" by the debug output) */
    /* 0x18 */ u16 frame_num;  /* GhostFrame records (16 bytes each) of the stream (ghost.c main_rel 0xEC910) */
    /* 0x1A */ u8 pad_1A[2];
    /* 0x1C */ u32 time_frames; /* 0x1C..0x27: the race time as a GameLapTime (game_c.h; ghost.c main_rel 0xEF5E0
                                   copies GamePlayerTimes.total here, the CarTime of the completed laps of
                                   CarCourse): the frames (CarTime.frames), the fraction of a frame, then min,
                                   sec, msec */
    /* 0x20 */ f32 time_frac;   /* the fraction of a frame (CarTime.frac) */
    /* 0x24 */ u8 time_min;     /* the race time, m'ss"mmm */
    /* 0x25 */ u8 time_sec;
    /* 0x26 */ u16 time_msec;
} MemcardGhostRecord;           /* size = 0x28 */

/* The payload of a ghost file (MEMCARD_GHOST_DATA_SIZE bytes; MemcardListItem.data outside a race). */
typedef struct MemcardGhostData {
    /* 0x00 */ MemcardGhostRecord record;
    /* 0x28 */ u8 stream[0x3E80]; /* the recorded race (ghost.c's format) */
} MemcardGhostData;               /* size = 0x3EA8 */

/* A whole ghost file as read from the card (MemcardFile.read_buf in MEMMODE_LIST_AND_LOAD). */
typedef struct MemcardGhostFile {
    /* 0x0000 */ MemcardFileHeader header;
    /* 0x2060 */ MemcardGhostData ghost;
} MemcardGhostFile; /* size = 0x5F08 */

/* The state of the file operation of a slot (allocated by memcard_request, 0xF0 bytes). */
typedef struct MemcardFile {
    /* 0x00 */ u8 type;        /* MEMCARD_FILE_* */
    /* 0x01 */ u8 cursor;      /* yes / no queries: 0 = left choice, 1 = right choice (the default) */
    /* 0x02 */ u16 timeout;    /* 300 while a card call runs, 0 when it finished; counts down without progress */
    /* 0x04 */ s32 result;     /* CARD_RESULT_* or MEMCARD_RESULT_*; queries: 1 = answered */
    /* 0x08 */ u32 flags;      /* MEMCARD_FILE_FLAG_* */
    /* 0x0C */ u32 file_size;  /* bytes on the card: data_size + 0x2060 rounded up to 8 KB blocks */
    /* 0x10 */ s32 free_bytes; /* CARDFreeBlocks */
    /* 0x14 */ s32 free_files;
    /* 0x18 */ u64 serial; /* CARDGetSerialNo (MEMSUB_GET_SERIAL) */
    /* 0x20 */ CARDStat stat;
    /* 0x8C */ const MemcardFileDesc* desc;
    /* 0x90 */ void* dest; /* MEMMODE_LOAD: the caller's buffer the payload is copied to at the end */
    /* 0x94 */ void* data; /* the file data (MemcardFileHeader + payload) */
    /* 0x98 */ char name[0x20];
    /* 0xB8 */ u32 data_size;
    /* 0xBC */ char name2[0x20];
    /* 0xDC */ void* read_buf; /* MEMMODE_LIST_AND_LOAD: the buffer each listed file is read into (swapped with
                                  data while it loads, s_memcard_buffers_swapped) */
    /* 0xE0 */ s32 sector_offset;
    /* 0xE4 */ u32 write_size; /* file_size, or the description's sector_size */
    /* 0xE8 */ u32 list_types; /* LIST modes: the file types to list (1 << MEMCARD_FILE_*; the request's list_types) */
    /* 0xEC */ u32 unused_EC; /* not used by the game */
} MemcardFile; /* size = 0xF0 (console) */

/* MemcardSlot.flags. */
#define MEMCARD_SLOT_WAIT 0x01     /* a wait of `timer` frames runs (memcard_slot_wait); queries ignore input */
#define MEMCARD_SLOT_PROGRESS 0x02 /* a transfer with a progress bar runs */
#define MEMCARD_SLOT_MESSAGE 0x04  /* msg_id / msg_id2 are to be shown (end of an operation) */
#define MEMCARD_SLOT_LOAD_HIDDEN 0x08 /* a load shows no "accessing" line and does not count as busy (memcard_draw,
                                        memcard_autosave_update); nothing sets it */
#define MEMCARD_SLOT_FORMATTING 0x10  /* set when X chooses to format the card, cleared when the format finished;
                                         nothing tests it */

/* One memory card slot (A, B; plus the pending operation while the player chooses a slot). */
typedef struct MemcardSlot {
    /* 0x00 */ u8 chan;         /* CARD_SLOT_A / B (2: the pending slot) */
    /* 0x01 */ s8 card_state;   /* last card state (CARD_RESULT_NOCARD: no card) */
    /* 0x02 */ u8 mode;         /* MEMMODE_*, MEMCARD_NONE */
    /* 0x03 */ u8 submode_next; /* MEMSUB_* requested, MEMCARD_NONE */
    /* 0x04 */ u8 submode;      /* MEMSUB_* current */
    /* 0x05 */ u8 submode_prev; /* MEMSUB_* before the current one */
    /* 0x06 */ u8 retry_submode; /* MEMSUB_* a retry (Y on an error) goes on with, MEMCARD_NONE: submode_prev */
    /* 0x07 */ u8 detached;     /* set by the card's detach callback */
    /* 0x08 */ s16 msg_id;      /* message to show, -1: none */
    /* 0x0A */ s16 msg_id2;     /* second message line, -1: none */
    /* 0x0C */ void* work_area; /* CARDMountAsync work area (CARD_WORKAREA_SIZE) */
    /* 0x10 */ CARDFileInfo file_info;
    /* 0x24 */ MemcardFile* file;
    /* 0x28 */ s8 timer; /* frames left of a wait (MEMCARD_SLOT_WAIT) */
    /* 0x29 */ u8 unused_29; /* not used by the game */
    /* 0x2A */ u8 flags; /* MEMCARD_SLOT_* */
    /* 0x2B */ s8 card_state_prev;
    /* 0x2C */ u8 list_file_no; /* LIST modes: the directory entry (CARDGetStatus fileNo) read next, 0..127 */
    /* 0x2D */ u8 list_count;   /* LIST modes: the entries filled in the caller's list (MemcardListItem) */
    /* 0x2E */ u8 pad_2E[2];
    /* 0x30 */ s32 xfer_start;    /* CARDGetXferredBytes when the transfer started */
    /* 0x34 */ f32 progress_prev; /* progress of the previous frame (timeout check) */
    /* 0x38 */ f32 progress;      /* 0..1 */
    /* 0x3C */ s32 free_blocks;   /* -1: unknown */
    /* 0x40 */ s32 free_files;    /* -1: unknown */
    /* 0x44 */ u32 unused_44;     /* not used by the game */
    /* 0x48 */ u64 game_serial;       /* serial number of the card with the game data (found by a load / save) */
    /* 0x50 */ u32 game_serial_valid; /* game_serial is set */
    /* 0x54 */ char game_comment[0x20]; /* second comment line of the game file ("yy/mm/dd ...";
                                           memcard_set_game_comment) */
    /* 0x74 */ u8 unused_74[0x98 - 0x74]; /* not used by the game */
    /* 0x98 */ u64 serial; /* card serial number (0 if unknown) */
} MemcardSlot;             /* size = 0xA0 (console) */

/* ---- the file browser ------------------------------------------------------------------------ */

/* MemcardBrowser.state. */
enum MemcardBrowserState {
    MEMCARD_BROWSER_IDLE = 0,
    MEMCARD_BROWSER_CHECK_SPACE = 1,   /* a card was put in: check its free space (memcard_check_space_active) */
    MEMCARD_BROWSER_SPACE_WARNING = 2, /* the free-space warning is shown until closed */
    MEMCARD_BROWSER_PREPARE = 3,       /* the replay summaries of the lists are made */
    MEMCARD_BROWSER_LIST = 4,          /* the player chooses an entry (or the slot) */
    MEMCARD_BROWSER_DEST = 5,          /* the slot to copy to */
    MEMCARD_BROWSER_MENU = 6,          /* the action for the entry */
    MEMCARD_BROWSER_CONFIRM = 7,       /* "Are you sure you want to delete this?" */
    MEMCARD_BROWSER_CHOICE = 8         /* a two-line choice (set by the callers) */
};

/* MemcardBrowser.actions / action (by the texts of messages 90..93: SAVE, LOAD, COPY, ERASE). */
#define MEMCARD_ACTION_SAVE 0x01  /* also the only action of the "Create a new file" entry */
#define MEMCARD_ACTION_LOAD 0x02
#define MEMCARD_ACTION_COPY 0x04  /* then the destination slot is chosen */
#define MEMCARD_ACTION_ERASE 0x08 /* after a confirmation; the only action for a broken file */
#define MEMCARD_ACTION_DEST 0x10  /* (actions) a single action is followed by the destination choice */

/* MemcardBrowser.flags. */
#define MEMCARD_BROWSER_FLAG_LISTING 0x01 /* the list operation of the browser's slot runs */

/* A memory card file browser (the replay, ghost and emblem menus; the caller's, set up by
 * memcard_browser_init, run every frame by memcard_browser_update). */
typedef struct MemcardBrowser {
    /* 0x00 */ u32 types;  /* the file types listed (1 << MEMCARD_FILE_*) */
    /* 0x04 */ u8 actions; /* MEMCARD_ACTION_* offered for an entry */
    /* 0x05 */ u8 listed;  /* bit chan: the list of the slot was requested */
    /* 0x06 */ u8 pad_06[2];
    /* 0x08 */ void* data;    /* the file data of the action: SAVE the caller's data; LOAD a copy of the
                                 chosen entry's data (allocated by memcard_browser_load) */
    /* 0x0C */ u32 data_size; /* bytes of data */
    /* 0x10 */ s32 type;      /* SAVE: the MEMCARD_FILE_* of data */
    /* 0x14 */ s8 action;     /* the chosen MEMCARD_ACTION_* */
    /* 0x15 */ u8 pad_15;
    /* 0x16 */ s16 chan;       /* the slot shown */
    /* 0x18 */ s16 cursor;     /* the entry of its list (count - 1: "Create a new file") */
    /* 0x1A */ s16 sel_chan;   /* the entry the action is for (-1: none) */
    /* 0x1C */ s16 sel_cursor;
    /* 0x1E */ u8 present[CARD_NUM_CHANS];      /* a usable card is in the slot */
    /* 0x20 */ u8 present_prev[CARD_NUM_CHANS]; /* the same in the previous frame */
    /* 0x22 */ s8 state;                        /* MEMCARD_BROWSER_* */
    /* 0x23 */ u8 unused_23[0x2C - 0x23]; /* not used by the game */
    /* 0x2C */ s16 scroll[CARD_NUM_CHANS];      /* the first row shown of each slot's list */
    /* 0x30 */ s16 count[CARD_NUM_CHANS]; /* entries of each slot's list, + 1 ("Create a new file") */
    /* 0x34 */ s32 menu_cursor;           /* the action menu / choice */
    /* 0x38 */ u8 unused_38[4]; /* not used by the game */
    /* 0x3C */ u8 sort_mode; /* the order the lists were sorted in (0xFF: not sorted; memcard_browser_draw) */
    /* 0x3D */ u8 sort_req;  /* the order wanted: 1 all by time, else by type (memcard_lists_sort) */
    /* 0x3E */ u8 flags;  /* MEMCARD_BROWSER_FLAG_* */
    /* 0x3F */ u8 pad_3F;
    /* 0x40 */ s32 result[CARD_NUM_CHANS]; /* the result of each slot's list operation */
} MemcardBrowser;                          /* size = 0x48 */

/* ---- save data ------------------------------------------------------------------------------ */

/* Length of MemcardSaveData.user_name. */
#define MEMCARD_USER_NAME_SIZE 0x20

/* The block of the game data g_save_header points at (MemcardSaveData.header): the save time and the
 * parts of g_race_setup the menus restore after a reset (memcard_save_header_store). */
typedef struct MemcardSaveHeader {
    /* 0x00 */ u16 save_time[2];               /* one u32 (memcard_pack_time) written / read through g_save_header;
                                                  port: only 2-byte aligned, as on the console */
    /* 0x04 */ u8 slider[PAD_MAX_CONTROLLERS]; /* g_race_setup.slider (50 each at reset) */
    /* 0x08 */ s16 cup;                        /* g_race_setup.cup, cup_course, course (copied as one block) */
    /* 0x0A */ s16 cup_course;
    /* 0x0C */ s16 course;
    /* 0x0E */ RaceSetupPlayer players[PAD_MAX_CONTROLLERS]; /* g_race_setup.players (reset: machines
                                                                s_memcard_default_machines, colour 0) */
} MemcardSaveHeader;                                         /* size = 0x8E */

/* The game data saved on the memory card (g_save_data). Only the fields other units use are
 * named. The controller settings are copies of the _prolog.c globals (memcard_save_data_reset copies
 * them in, memcard_save_data_apply back out). */
typedef struct MemcardSaveData {
    /* 0x0000 */ u16 serial_32;  /* the serial number of the card the game data was first saved on, in four
                                    scattered parts: bits 32..47 */
    /* 0x0002 */ u8 rumble_mask; /* rumble_set_port_mask (0xF at reset: all ports) */
    /* 0x0003 */ u8 screen_mode; /* prog_get_screen_mode (applied clamped to 0..1) */
    /* 0x0004 */ u8 unused_0004[2]; /* not used by the game (saved with the rest of the block) */
    /* 0x0006 */ u16 serial_48;                                        /* bits 48..63 */
    /* 0x0008 */ s8 pad_gate[PAD_MAX_CONTROLLERS][PAD_GATE_POINTS][2]; /* g_pad_gate[0] (control stick) */
    /* 0x0048 */ u8 pad_deadzone[PAD_MAX_CONTROLLERS][2];              /* g_pad_deadzone[0] */
    /* 0x0050 */ PadConfigSet pad_config[PAD_MAX_CONTROLLERS];         /* g_pad_config */
    /* 0x01A0 */ u16 serial_0;                                         /* bits 0..15 */
    /* 0x01A2 */ u8 unused_01A2[0x1C0 - 0x1A2]; /* not used by the game (saved with the rest of the block) */
    /* 0x01C0 */ u8 progress[0x5360]; /* the game progress (GameProgress of spline.c, g_game_progress),
                                         encrypted by main_rel 0xF85A0 and decrypted by 0xF8918 */
    /* 0x5520 */ u16 serial_16;       /* bits 16..31 */
    /* 0x5522 */ char user_name[MEMCARD_USER_NAME_SIZE];    /* registered at the first save */
    /* 0x5542 */ u8 wheel_range[PAD_MAX_CONTROLLERS][2];    /* g_pad_wheel_range */
    /* 0x554A */ u8 wheel_deadzone[PAD_MAX_CONTROLLERS][2]; /* g_pad_wheel_deadzone */
    /* 0x5552 */ u8 unused_5552[4]; /* not used by the game (saved with the rest of the block) */
    /* 0x5556 */ u8 ax_controls[PAD_MAX_CONTROLLERS]; /* g_pad_ax_controls */
    /* 0x555A */ u8 unused_555A[0x55C2 - 0x555A]; /* not used by the game (saved with the rest of the block) */
    /* 0x55C2 */ MemcardSaveHeader header; /* g_save_header points here */
    /* 0x5650 */ u8 unused_5650[0x59E0 - 0x5650]; /* not used by the game (saved with the rest of the block) */
    /* 0x59E0 */ s32 msg_shown[CARD_NUM_CHANS]; /* not part of the file (MEMCARD_FILE_GAME has 0x59E0 bytes): the
                                                  message memcard_draw showed for each slot (-1: none; at init) */
} MemcardSaveData;                              /* size = 0x59E8 */

/* g_save_data. */
extern MemcardSaveData g_save_data;

/* g_save_header (first word of g_save_header, a 0x20-byte object): points at g_save_data.header (set by
 * memcard_init and memcard_save_data_reset); its first word is the save time (memcard_pack_time).
 * port: only 2-byte aligned (as on the console); typed accesses go through memcard_save_header(). */
extern u32* g_save_header;

/* g_save_header as the block it points at. */
static inline MemcardSaveHeader* memcard_save_header(void) { return (MemcardSaveHeader*)(void*)g_save_header; }

/* g_memcard_boot_check: the title module checks the memory card at start-up
 * (non-zero) or goes straight on with the attract mode. memcard_init sets it to 1. */
extern s32 g_memcard_boot_check;

/* ---- tables (memcard.c; used by the dispatcher) --------------------------------------------- */

typedef void (*MemcardModeStartFunc)(MemcardRequest* req, MemcardSlot* slot);
typedef void (*MemcardSlotFunc)(MemcardSlot* slot);

/* The mode names ("MEMMODE_SAVE", ...; NULL-terminated; not used by the code). */
extern const char* g_memcard_mode_names[MEMMODE_NUM + 1];
/* Update function per mode (called every frame; NULL-terminated). */
extern MemcardSlotFunc g_memcard_mode_update[MEMMODE_NUM + 1];
/* Start / poll function per submode (NULL-terminated). */
extern MemcardSlotFunc g_memcard_sub_start[MEMSUB_NUM + 1];
extern MemcardSlotFunc g_memcard_sub_poll[MEMSUB_NUM + 1];

/* ---- functions ------------------------------------------------------------------------------ */

void memcard_init(void);
/* The memory card update of every frame (main loop). */
void memcard_update(void);
/* The memory card dialogs, drawn every frame (main loop). */
void memcard_draw(void);
void memcard_draw_slot_select(void);
void memcard_draw_format_query(void);
void memcard_draw_overwrite_query(void);
void memcard_draw_progress(void);
/* FontSprite.vertex_func that slants the glyphs of the dialog texts (by FontSprite.vertex_param). */
void memcard_text_slant(FontSprite* sprite, FontVertex* vertices);
/* The free-space warning after memcard_check_space; returns 1 once closed. */
s32 memcard_space_dialog_draw(s32 chan);
/* Shows the error message of `result` for an operation (MEMMODE_*) on a file of `type` in `chan` at
 * once, without running it. */
void memcard_show_error(s32 chan, u8 mode, s32 type, s32 result);
/* Starts operation `mode` on slot `slot_no` (0 / 1: A / B, 2: let the player choose, 3: the active
 * slot or choose, 4: the active slot, the only slot with a card, or choose). The game file always
 * goes to slot A. */
void memcard_request(u8 mode, u8 slot_no, MemcardRequest* req);
void memcard_slot_select_update(void);
void memcard_detach_callback(s32 chan, s32 result);

/* mode start / update functions */
void memcard_mode_save_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_save_update(MemcardSlot* slot);
void memcard_mode_save_sector_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_save_sector_update(MemcardSlot* slot);
void memcard_mode_load_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_load_update(MemcardSlot* slot);
void memcard_mode_list_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_list_update(MemcardSlot* slot);
void memcard_mode_list_and_load_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_list_and_load_update(MemcardSlot* slot);
void memcard_mode_delete_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_delete_update(MemcardSlot* slot);
void memcard_mode_check_start(MemcardRequest* req, MemcardSlot* slot);
void memcard_mode_check_update(MemcardSlot* slot);

/* submode start / poll functions */
void memcard_sub_halt_start(MemcardSlot* slot);
void memcard_sub_halt_poll(MemcardSlot* slot);
void memcard_sub_error_start(MemcardSlot* slot);
void memcard_sub_error_poll(MemcardSlot* slot);
void memcard_sub_nosave_exit_start(MemcardSlot* slot);
void memcard_sub_nosave_exit_poll(MemcardSlot* slot);
void memcard_sub_mount_start(MemcardSlot* slot);
void memcard_sub_mount_poll(MemcardSlot* slot);
void memcard_sub_check_start(MemcardSlot* slot);
void memcard_sub_check_poll(MemcardSlot* slot);
void memcard_sub_format_query_start(MemcardSlot* slot);
void memcard_sub_format_query_poll(MemcardSlot* slot);
void memcard_sub_format_start(MemcardSlot* slot);
void memcard_sub_format_poll(MemcardSlot* slot);
void memcard_sub_get_serial_start(MemcardSlot* slot);
void memcard_sub_get_serial_poll(MemcardSlot* slot);
void memcard_sub_delete_tmp_start(MemcardSlot* slot);
void memcard_sub_delete_tmp_poll(MemcardSlot* slot);
void memcard_sub_check_free_start(MemcardSlot* slot);
void memcard_sub_check_free_poll(MemcardSlot* slot);
void memcard_sub_check_exist_start(MemcardSlot* slot);
void memcard_sub_check_exist_poll(MemcardSlot* slot);
void memcard_sub_overwrite_query_start(MemcardSlot* slot);
void memcard_sub_overwrite_query_poll(MemcardSlot* slot);
void memcard_sub_delete_file_start(MemcardSlot* slot);
void memcard_sub_delete_file_poll(MemcardSlot* slot);
void memcard_sub_create_tmp_start(MemcardSlot* slot);
void memcard_sub_create_tmp_poll(MemcardSlot* slot);
void memcard_sub_get_stat_start(MemcardSlot* slot);
void memcard_sub_get_stat_poll(MemcardSlot* slot);
void memcard_sub_save_tmp_start(MemcardSlot* slot);
void memcard_sub_save_tmp_poll(MemcardSlot* slot);
void memcard_sub_set_stat_start(MemcardSlot* slot);
void memcard_sub_set_stat_poll(MemcardSlot* slot);
void memcard_sub_delete_old_start(MemcardSlot* slot);
void memcard_sub_delete_old_poll(MemcardSlot* slot);
void memcard_sub_rename_start(MemcardSlot* slot);
void memcard_sub_rename_poll(MemcardSlot* slot);
void memcard_sub_check_free_last_start(MemcardSlot* slot);
void memcard_sub_check_free_last_poll(MemcardSlot* slot);
void memcard_sub_save_end_start(MemcardSlot* slot);
void memcard_sub_save_end_poll(MemcardSlot* slot);
void memcard_sub_noload_exit_start(MemcardSlot* slot);
void memcard_sub_noload_exit_poll(MemcardSlot* slot);
void memcard_sub_format_end_start(MemcardSlot* slot);
void memcard_sub_format_end_poll(MemcardSlot* slot);
void memcard_sub_load_file_start(MemcardSlot* slot);
void memcard_sub_load_file_poll(MemcardSlot* slot);
void memcard_sub_load_end_start(MemcardSlot* slot);
void memcard_sub_load_end_poll(MemcardSlot* slot);
void memcard_sub_get_list_start(MemcardSlot* slot);
void memcard_sub_get_list_poll(MemcardSlot* slot);
void memcard_sub_list_end_start(MemcardSlot* slot);
void memcard_sub_list_end_poll(MemcardSlot* slot);
void memcard_sub_nolist_exit_start(MemcardSlot* slot);
void memcard_sub_nolist_exit_poll(MemcardSlot* slot);
void memcard_sub_delete_name_start(MemcardSlot* slot);
void memcard_sub_delete_name_poll(MemcardSlot* slot);
void memcard_sub_delete_end_start(MemcardSlot* slot);
void memcard_sub_delete_end_poll(MemcardSlot* slot);
void memcard_sub_nodel_exit_start(MemcardSlot* slot);
void memcard_sub_nodel_exit_poll(MemcardSlot* slot);
void memcard_sub_nofile_checkfree_start(MemcardSlot* slot);
void memcard_sub_nofile_checkfree_poll(MemcardSlot* slot);
void memcard_sub_noload_exit_nomsg_start(MemcardSlot* slot);
void memcard_sub_noload_exit_nomsg_poll(MemcardSlot* slot);
void memcard_sub_get_list_middle_start(MemcardSlot* slot);
void memcard_sub_get_list_middle_poll(MemcardSlot* slot);
void memcard_sub_check_end_start(MemcardSlot* slot);
void memcard_sub_check_end_poll(MemcardSlot* slot);
void memcard_sub_get_list_nobar_start(MemcardSlot* slot);
void memcard_sub_get_list_nobar_poll(MemcardSlot* slot);
void memcard_sub_save_sector_tmp_start(MemcardSlot* slot);
void memcard_sub_save_sector_tmp_poll(MemcardSlot* slot);
void memcard_sub_save_header_tmp_start(MemcardSlot* slot);
void memcard_sub_save_header_tmp_poll(MemcardSlot* slot);
void memcard_sub_encoding_start(MemcardSlot* slot);
void memcard_sub_encoding_poll(MemcardSlot* slot);
void memcard_sub_attribute_start(MemcardSlot* slot);
void memcard_sub_attribute_poll(MemcardSlot* slot);

/* queries and helpers for the menus */
void memcard_list_add_load(MemcardSlot* slot, u8 type);
void memcard_str_replace(char* dst, const char* src, const char* find, const char* repl);
/* Bit 0 / 1 / 2: an operation runs on slot A / B / waits for the slot selection. */
u8 memcard_get_busy(void);
/* The result of the last operation (CARD_RESULT_* or MEMCARD_RESULT_*). */
s32 memcard_get_last_result(void);
/* The card state of slot `slot_no` (0 / 1), else of the active slot (CARD_RESULT_READY if none). */
s32 memcard_get_card_state(u8 slot_no);
/* Non-zero once the last operation finished. */
u8 memcard_is_done(void);
/* The second comment line of a file: the game file "yy/mm/dd" + its game comment; the others the
 * type's name and "F-ZERO GX" (texts of the message table, per language). */
void memcard_make_comment(s32 type, char* out);
void memcard_set_game_comment(const char* text);
/* Non-zero while a card is written (the reset must wait). */
s32 memcard_is_writing(void);
s32 memcard_has_card(s32 slot_no);
s32 memcard_card_ready(s32 slot_no);
u8 memcard_list_had_broken(void);
s32 memcard_last_failed(void);
void memcard_forget_game_card(void);
/* The serial number of the card with the game data (serial[0]: high word, serial[1]: low word);
 * returns 0 (serial 0) if unknown. */
s32 memcard_get_game_serial(u32* serial);
/* The save time of the game data (first word of *g_save_header). */
u32 memcard_get_save_time(void);
void memcard_toggle_encoding(s32 chan);

/* synchronous card access (title screen, file browser) */
s32 memcard_mount_check(s32 chan);
void memcard_unmount(s32 chan);
u32 memcard_find_game_files(s32 chan);
/* Non-zero if the card in `chan` (memcard_check_space_active: the active slot) lacks the space for
 * a game file it does not have yet; the result details via memcard_get_space_info. */
s32 memcard_check_space(s32 chan);
s32 memcard_check_space_active(void);
void memcard_get_space_info(s32 type, u8* found, s32* free_blocks, s32* free_files);

/* the file browser's lists */
void memcard_lists_init(void);
void memcard_lists_free(void);
void memcard_list_clear(s32 chan);
/* Lists (and loads) the files of the types `types` (1 << MEMCARD_FILE_*) of slot `chan` into
 * g_memcard_lists[chan]. */
void memcard_list_request(s32 chan, u32 types);

/* the file browser */
void memcard_browser_init(MemcardBrowser* br);
/* 2 while it runs, 1 cancelled, 0 chosen (br->action for br->sel_chan / br->sel_cursor). */
s32 memcard_browser_update(MemcardBrowser* br);
/* Sorts both lists: ghosts, emblems, replays, each by time (br is not used). */
void memcard_lists_sort(MemcardBrowser* br);
void memcard_browser_draw(MemcardBrowser* br);
void memcard_browser_exit(void);

/* g_memcard_lists (0x77380): per slot, the files the browser lists (MEMMODE_LIST_AND_LOAD). */
extern MemcardListItem g_memcard_lists[CARD_NUM_CHANS][MEMCARD_LIST_SIZE];

/* ---- the game data ------------------------------------------------------------------------------ */

/* ---- drawing helpers of the file browser ---------------------------------------------------------- */

/* memcard_browser_draw_tab: a slot tab, tinted by adding *color. */
void memcard_browser_draw_tab(s32 x, s32 y, s32 w, s32 h, GXColor* color);
/* memcard_browser_draw_list_frame: the left part of the window, open under the tab of `chan`. */
void memcard_browser_draw_list_frame(s32 x, s32 y, s32 w, s32 h, GXColor* color, s32 chan);
/* memcard_browser_draw_info_frame: the right part of the window. */
void memcard_browser_draw_info_frame(s32 x, s32 y, s32 w, s32 h, GXColor* color);
/* memcard_draw_frame: a plain frame. */
void memcard_draw_frame(s32 x, s32 y, s32 w, s32 h, GXColor* color);
/* memcard_draw_highlight: a highlight box at depth z. */
void memcard_draw_highlight(s32 x, s32 y, s32 w, s32 h, GXColor* color, f32 z);
/* memcard_draw_machine_picture: the picture of a machine (custom machines: one common picture). */
void memcard_draw_machine_picture(s32 machine, s32 index, s32 count, s32 x, s32 y, f32 scale_x, f32 scale_y, f32 z);
/* memcard_draw_course_title: the venue and the course name. */
void memcard_draw_course_title(s32 course, s32 x, s32 y, f32 scale, f32 z);
/* memcard_draw_course_name */
void memcard_draw_course_name(s32 course, s32 x, s32 y, f32 scale, f32 z);
/* memcard_draw_race_time: m'ss"mmm. */
void memcard_draw_race_time(s32 min, s32 sec, s32 msec, s32 x, s32 y, f32 scale, f32 z);
/* memcard_draw_scroll_bar (also used by ghost.c) */
void memcard_draw_scroll_bar(s16 x, s16 y, f32 z, f32 w, f32 h, f32 pos, f32 size);
/* memcard_draw_race_mode: the race mode (and difficulty) of a replay. */
void memcard_draw_race_mode(u8 mode, u8 difficulty, s32 x, s32 y, f32 scale);
/* memcard_draw_machine_name (`unused` is not read) */
void memcard_draw_machine_name(s32 x, s32 y, u8 machine, u8 custom, u8 body, u8 cockpit, u8 booster, f32 scale, f32 unused);
/* memcard_draw_machine_name_slanted */
void memcard_draw_machine_name_slanted(s32 x, s32 y, u8 machine, u8 custom, u8 body, u8 cockpit, u8 booster, f32 scale, f32 unused);

/* ---- the file browser's actions (memcard_browser_*) ---------------------------------------------- */

/* memcard_browser_action_start */
void memcard_browser_action_start(MemcardBrowser* br);
/* memcard_browser_save_start */
void memcard_browser_save_start(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel);
/* memcard_browser_load */
void memcard_browser_load(MemcardBrowser* br);
/* memcard_browser_copy_start */
void memcard_browser_copy_start(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel);
/* memcard_browser_erase_start */
void memcard_browser_erase_start(MemcardBrowser* br, MemcardListItem* item);
/* memcard_browser_action_end */
void memcard_browser_action_end(MemcardBrowser* br);
/* memcard_browser_save_end */
void memcard_browser_save_end(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel);
/* memcard_browser_copy_end */
void memcard_browser_copy_end(MemcardBrowser* br, MemcardListItem* item, MemcardListItem* sel);
/* memcard_browser_erase_end */
void memcard_browser_erase_end(MemcardBrowser* br, MemcardListItem* item);
/* memcard_image_scale: a scaled copy of a GX RGB5A3 image (alloc_malloc; the caller frees it). */
void* memcard_image_scale(const void* src, u32 height, u32 width, f32 scale);
/* memcard_image_blit: copies a tiled 2-byte-texel image into a bigger one at (x, y). */
void memcard_image_blit(void* dst, u32 dst_w, u32 dst_h, const void* src, u32 src_w, u32 src_h, u32 x, u32 y);

/* ---- the automatic save of the game data -------------------------------------------------------- */

/* memcard_autosave_start */
void memcard_autosave_start(void);
/* memcard_autosave_update: once per frame; 1 while the caller has to wait. */
s32 memcard_autosave_update(void);

/* memcard_save_data_reset: the default game data (pad settings, screen mode, race set-up header); the
 * game progress part is cleared. */
void memcard_save_data_reset(void);
/* memcard_save_data_apply: applies loaded game data (pad settings, screen mode, race set-up, progress). */
void memcard_save_data_apply(void);
/* memcard_pack_time: the current date packed into bit fields: (year - 2003) << 20, month (0..11) << 16,
 * day << 11, hour << 6, minute. */
u32 memcard_pack_time(void);
/* memcard_save_header_store: copies the race set-up parts into g_save_header's block. */
void memcard_save_header_store(void);
/* memcard_reset_recover: finishes a save a reset interrupted (synchronous card calls). */
void memcard_reset_recover(void);

#endif
