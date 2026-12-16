/* name_entry.h - name_entry.c of the title module (fze.title.rel): the user name registration that the
 * boot memory card check (title.c, CARD_CHECK_NAME_ENTRY*) runs before it saves a new game file.
 * The player picks 2-byte (Shift-JIS) characters from four pages (Japanese: alphanumeric, signs,
 * hiragana, katakana; other languages: capital letters, small letters, signs, numbers), each shown as
 * a scrolling line; up to NAME_ENTRY_NAME_LEN characters fly into the name slots below.
 * The same source file is compiled into the sel and option modules too (their own copies).
 * Declares the work records (NameEntryWork, NameEntryPage, NameEntryLetter, NameEntryLine), the flags and the entry
 * points; used by name_entry.c and title.c, and by the sel and option copies' headers (sel/name_entry.h,
 * option/name_entry.h). */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_TITLE_NAME_ENTRY_H
#define FZGX_TITLE_NAME_ENTRY_H

#define UNIT_title_name_entry

#include "game.h"

struct EventList;

/* Characters of a name (each 2 bytes). */
#define NAME_ENTRY_NAME_LEN 8
/* Pages of characters of a language. */
#define NAME_ENTRY_PAGE_NUM 4

/* NameEntryWork.flags */
#define NAME_ENTRY_FLAG_DONE 0x80000000u    /* the name is entered (title asks "register this name?") */
#define NAME_ENTRY_FLAG_REBUILD 0x40000000u /* re-create the letters from the name (it was changed) */
#define NAME_ENTRY_FLAG_END 0x20000000u     /* END was chosen */
/* Also ends the entry: set by the sel module's copy when the scene's time is up (sel_name_entry_time_up), never in
 * this module. */
#define NAME_ENTRY_FLAG_TIME_UP 0x10000000u

/* One page of characters (s_pages). */
typedef struct NameEntryPage {
    /* 0x00 */ u16 cursor;           /* selected character */
    /* 0x02 */ u16 count;            /* characters; the last two are SPACE (0x81E7) and END (0x81E8) */
    /* 0x04 */ const char* chars[3]; /* the characters (2 bytes each); [1] and [2] hold the variants
                                        Y cycles through (small kana, dakuten, ...; NULL: none, a
                                        full-width space: no variant of that character) */
    /* 0x10 */ const char* name;     /* page title */
} NameEntryPage;                     /* size = 0x14 (console) */

/* The work of the name entry (allocated by title_name_entry_init). */
typedef struct NameEntryWork {
    /* 0x00 */ u32 flags;                   /* NAME_ENTRY_FLAG_* */
    /* 0x04 */ struct EventList* list;      /* event list of name_entry_main */
    /* 0x08 */ struct EventList* disp_list; /* event list of the drawing (disp main, lines, letters) */
    /* 0x0C */ u8 pad;                      /* controller port */
    /* 0x0D */ u8 page;                     /* current page */
    /* 0x0E */ u8 pos;                      /* position in the name of the next character */
    /* 0x0F */ u8 variant;                  /* NameEntryPage.chars index of the selected character */
    /* 0x10 */ s8 ring_speed;               /* turn speed of the cursor ring (control stick x / 4) */
    /* 0x11 */ u8 ring_angle;               /* rotation of the cursor ring (0x100 = 360 degrees) */
    /* 0x12 */ u16 name_cursor_x;           /* x of the name cursor, moves towards pos */
    /* 0x14 */ u8 arrow_timer[4];           /* highlight of the up, down, left, right arrows */
    /* 0x18 */ s32 main_event;              /* event of name_entry_main */
    /* 0x1C */ s32 disp_event;              /* event of name_entry_disp_main */
    /* 0x20 */ u32 letter_leave;            /* bit (0x80000000 >> slot): the letter of that slot leaves */
    /* 0x24 */ u8 unused_24[4];             /* not used by the game */
    /* 0x28 */ char name[(NAME_ENTRY_NAME_LEN + 1) * 2]; /* the name, 0-terminated */
    /* 0x3A */ u8 blink;                                 /* frames the cursor pulses after a character was entered */
    /* 0x3B */ u8 page_count;
    /* 0x3C */ NameEntryPage* pages; /* s_pages of the language */
} NameEntryWork;                     /* size = 0x40 (console) */

/* A character of the name on screen (event "name_entry_fixed_letter"). */
typedef struct NameEntryLetter {
    /* 0x00 */ u8 state; /* NAME_ENTRY_LETTER_* */
    /* 0x01 */ u8 timer;
    /* 0x02 */ char ch[2];
    /* 0x04 */ u16 x;
    /* 0x06 */ u16 y;
    /* 0x08 */ u16 target_x;
    /* 0x0A */ u16 target_y;
    /* 0x0C */ u8 slot; /* position in the name */
    /* 0x0D */ GXColor color;
} NameEntryLetter; /* size = 0x12 */

/* NameEntryLetter.state */
#define NAME_ENTRY_LETTER_FLY 1   /* flies from the cursor to its slot */
#define NAME_ENTRY_LETTER_LAND 2  /* flashes in its slot */
#define NAME_ENTRY_LETTER_REST 3  /* stays */
#define NAME_ENTRY_LETTER_LEAVE 4 /* deleted: shrinks and fades out */

/* One line of characters (event "name_entry_line", one per page). */
typedef struct NameEntryLine {
    /* 0x00 */ u8 page;
    /* 0x01 */ s8 scroll;      /* horizontal offset while the line slides after a cursor move */
    /* 0x02 */ u8 prev_cursor; /* NameEntryPage.cursor of the previous frame */
    /* 0x03 */ u8 pad_03;
    /* 0x04 */ u16 y;
    /* 0x06 */ u8 pad_06[2];
    /* 0x08 */ f32 char_width; /* size of the characters (pixels, 24 = scale 1) */
} NameEntryLine;               /* size = 0xC */

/* Starts the name entry: name_entry_main in `list`, the drawing in `disp_list`, read from controller
 * port `pad`. */
void title_name_entry_init(struct EventList* list, struct EventList* disp_list, u8 pad);
/* Called once per frame while the entry runs: non-zero once the name is entered (END chosen). */
s32 title_name_entry_check_done(void);
/* Ends the name entry (the letters and lines free themselves at their next run). */
void title_name_entry_exit(void);
/* Copies the entered name (2-byte characters) to dst. */
void title_name_entry_get_name(char* dst);
/* Goes back to editing the name (the player answered NO). */
void title_name_entry_resume(void);

#endif
