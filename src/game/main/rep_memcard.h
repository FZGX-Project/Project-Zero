/* rep_memcard.h - rep_memcard.c of main.rel (0x154708-0x1554CF; .rodata 0xD598-0xD8C7, .data 0x49A18-0x49B07,
 * .bss 0x8ED90-0x8EF1F). Three unrelated parts share this source file:
 * - the replay memory card menu: the event "RepMemcardEvent" runs a five-state machine (REP_MEMCARD_*) around
 *   a memory card file browser for replays (MEMCARD_FILE_REPLAY). After a race replay_save hands over the
 *   replay (rep_memcard_set_replay) and the player can save it; in the replay mode (MD_REPLAY) the player loads
 *   one, which the replay module takes when it leaves the menu (rep_memcard_take_replay).
 * - the TV caption player of the interview module (tv_caption_*): plays a caption script (InterviewTalk.text)
 *   one character every few frames into a text buffer and prints the buffer with the font module. Control
 *   codes of a script: "\l" clear, "\s<scale>" text scale, "\w<seconds>" wait, "\t<frame>" wait until a frame
 *   of the talk, "\p<n>" (read and ignored); "[...]" (ruby text for font_printf_ruby) appears at once.
 * - the arcade course tables the sel module reads (g_ax_course_*: no code of this file uses them; they follow
 *   this file's float pool in .rodata, before ranking.c's, so they are placed here).
 * The state of each part is file-static. */
/* Subsystem document: docs/game/saves.md */
#ifndef FZGX_MAIN_REP_MEMCARD_H
#define FZGX_MAIN_REP_MEMCARD_H

#define UNIT_main_rel_rep_memcard

#include "game.h"
#include "main/ax_data.h" /* AX_COURSE_NUM */

struct EventList;     /* main/_prolog.h */
struct InterviewTalk; /* interview/interview.h */

/* ---- the replay memory card menu ------------------------------------------------------------ */

/* States of the replay memory card menu (rep_memcard_set_state; names in g_rep_memcard_state_names). */
enum RepMemcardState {
    REP_MEMCARD_NONE = -1,       /* not running */
    REP_MEMCARD_INIT = 0,        /* sets the browser up (replays; SAVE or, in the replay mode, LOAD; ERASE) */
    REP_MEMCARD_WAIT = 1,        /* the browser runs until the player chooses an entry or leaves */
    REP_MEMCARD_ACTION_INIT = 2, /* starts the chosen action */
    REP_MEMCARD_ACTION = 3,      /* waits for the action; a loaded replay is kept */
    REP_MEMCARD_FINISH = 4,      /* frees the lists and bitmaps; the menu is done */
    REP_MEMCARD_STATE_NUM = 5
};

/* Debug names of the states (.data 0x49A94, not used by the code). */
extern const char* const g_rep_memcard_state_names[REP_MEMCARD_STATE_NUM];
/* The previous state (.data 0x49AAC; the event writes it, nothing reads it). */
extern s32 g_rep_memcard_state_prev;

/* Adds the menu's event "RepMemcardEvent" to `list` and resets the state (no replay kept, not running). */
void rep_memcard_init(struct EventList* list);
/* Frees the lists and the kept replay and kills the event. */
void rep_memcard_exit(void);
/* 1 while the menu runs or a state change is pending (0 once it reached REP_MEMCARD_FINISH). */
s32 rep_memcard_is_busy(void);
/* Requests a state change, carried out at the next run of the event (REP_MEMCARD_INIT starts the menu). */
void rep_memcard_set_state(s32 state);
/* Keeps a copy of the replay stream `src` (`size` bytes) for saving (replay_save). */
void rep_memcard_set_replay(const void* src, u32 size);
/* Copies the kept (loaded) replay to `dst` and frees it: 1, or 0 if there is none or `dst` is NULL. */
s32 rep_memcard_take_replay(void* dst);
/* 1 if the player left the browser without choosing an entry. */
u8 rep_memcard_is_cancelled(void);
/* The kept replay and its size in bytes (memcard: the blocks needed to save it). */
void* rep_memcard_get_replay(s32* size);

/* ---- the TV caption player (interview) -------------------------------------------------------- */

/* Characters per caption line (the buffer position is line * TV_CAPTION_LINE_LEN + column; the line never
 * changes: "\n" goes into the buffer like a character). */
#define TV_CAPTION_LINE_LEN 30
/* Bytes of the caption text buffer. */
#define TV_CAPTION_BUF_SIZE 0xFA

/* TvCaption.flags */
#define TV_CAPTION_FLAG_PAUSED 0x1u      /* the frame / wait counters stand still (nothing sets it) */
#define TV_CAPTION_FLAG_00000002 0x2u    /* cleared by tv_caption_init; nothing else uses it */
#define TV_CAPTION_FLAG_NOT_ENGLISH 0x4u /* set by tv_caption_init; the interview clears it for English
                                         and sets it for the other languages; nothing reads it */

/* The caption player (.bss 0x8EDF0). */
typedef struct TvCaption {
    /* 0x00 */ s32 frame;                   /* frames since the talk started */
    /* 0x04 */ s32 wait;                    /* frames before the next character ("\w", "\t") */
    /* 0x08 */ u32 flags;                   /* TV_CAPTION_FLAG_* */
    /* 0x0C */ struct InterviewTalk* talk;  /* the talk played */
    /* 0x10 */ const char* text;            /* the next character of the script */
    /* 0x14 */ s32 column;                  /* bytes in the current line */
    /* 0x18 */ s32 line;                    /* always 0 */
    /* 0x1C */ s32 pos;                     /* where the next character goes in buf */
    /* 0x20 */ s32 x;                       /* text position (font_print_set_pos) */
    /* 0x24 */ s32 y;
    /* 0x28 */ f32 scale;                   /* text scale ("\s") */
    /* 0x2C */ f32 line_gap;                /* line gap as a part of the line height */
    /* 0x30 */ s32 speed;                   /* frames per character */
    /* 0x34 */ char buf[TV_CAPTION_BUF_SIZE]; /* the text shown so far */
    /* 0x12E */ u8 pad_12E[2];
} TvCaption; /* size = 0x130 (console) */

/* Resets the player: position (80, 385), scale 1, line gap 0.5, a character every 2 frames. */
void tv_caption_init(void);
/* Starts the caption script of `talk` (clears the text). */
void tv_caption_start(struct InterviewTalk* talk);
/* Clears the text shown. */
void tv_caption_clear(void);
void tv_caption_set_pos(s32 x, s32 y);
void tv_caption_set_line_gap(f32 line_gap);
void tv_caption_set_speed(s32 frames_per_char);
void tv_caption_set_not_english(void);
void tv_caption_clear_not_english(void);
/* Once per frame: advances the script and prints the text (if captions are switched on). */
void tv_caption_update(void);

/* ---- arcade course tables (used by the sel module) --------------------------------------------- */

/* The arcade course tables have AX_COURSE_NUM rows (main/ax_data.h): one per course of the arcade course list
 * (accessory 0x128DD8 returns the row of a course id). */

/* A row of g_ax_course_times: 11 halfwords (only [0] and [6]..[10] of record 2 are read). */
typedef struct AxCourseTimes {
    /* 0x00 */ u16 v[11];
} AxCourseTimes; /* size = 0x16 */

/* Records of g_ax_course_times per course. */
#define AX_COURSE_TIMES_NUM 5

/* g_ax_course_laps (.rodata 0xD5B8): per arcade course 6 bytes; [0] is the laps of the arcade race (the sel
 * module passes it to game_setup_race twice and prints it on the course banner); the other five are not read. */
extern const u8 g_ax_course_laps[AX_COURSE_NUM][6];
/* g_ax_course_times (.rodata 0xD5DC): per arcade course 5 records; the sel module passes fields of
 * record 2 to game 0x3F4B8 (which multiplies them by 60: seconds). */
extern const AxCourseTimes g_ax_course_times[AX_COURSE_NUM][AX_COURSE_TIMES_NUM];
/* g_ax_course_target_times (.rodata 0xD870): per arcade course the target time (game_set_target_time;
 * minutes << 20 | seconds << 12 | milliseconds). */
extern const u32 g_ax_course_target_times[AX_COURSE_NUM];
/* g_ax_course_booster_points (.rodata 0xD888): per arcade course the two values of game_set_booster_points. */
extern const u32 g_ax_course_booster_points[AX_COURSE_NUM][2];
/* g_ax_course_top_speed_bases (.rodata 0xD8B8): per arcade course the base of the top speed
 * (game_set_top_speed_base); 8 entries,
 * the last two are 0. */
extern const u16 g_ax_course_top_speed_bases[8];

#endif
