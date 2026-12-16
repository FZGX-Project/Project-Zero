/* movie.h - the movie module (fze.movie.rel, source file "movie.c"): the movie mode MD_MOVIE. The menu modules
 * write a script into g_movie_script (main/_prolog.h, one command per line, "end" last) and the movie parameters
 * into g_main_state, then switch to MD_MOVIE; SMD_MOVIE_MPEG plays the script: Sofdec movies (.sfd, with caption
 * files), images, the race captures, music commands and the staff roll. The script "TESTMODE" opens the debug
 * menu SMD_MOVIE_TEST instead (every story movie, the ending and the pilot endings, with the picture's scale,
 * position, language, furigana and background adjustable). The Sofdec player is the CRI library of
 * fze.movie_module.rel (cri/cri_mwsfd.h), which this module loads. See movie.c.
 * Declares MovieScene, the script commands (MovieCmd), the captions (MovieCaption) and movie.c's functions; used by
 * movie.c and the module table (dol/modules.c); how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu
 * modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_MOVIE_MOVIE_H
#define FZGX_MOVIE_MOVIE_H

#define UNIT_movie_movie

#include "game.h"

/* ---- tables ------------------------------------------------------------------------------------- */

/* One submode of the module (SMD_MOVIE_TOP .. SMD_MOVIE_BOTTOM; movie_scene_start). */
typedef struct MovieScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ void (*init)(void);
    /* 0x24 */ void (*update)(void);
    /* 0x28 */ void (*exit)(void);
} MovieScene; /* size = 0x2C (console) */

/* Ids of the entries of the debug menu (MovieTestEntry.id). */
#define MOVIE_TEST_ID_STORY00 3   /* "movie/story00" (the prologue) */
#define MOVIE_TEST_ID_STORY09B 21 /* ... "movie/story09B": 3 + 2 * chapter - 1 (A) / 3 + 2 * chapter (B) */
#define MOVIE_TEST_ID_ENDING 30   /* the story ending: the B movies of the chapters with the staff roll */
#define MOVIE_TEST_ID_CAPTURE 31  /* the six race captures */
#define MOVIE_TEST_ID_PILOT 40    /* + pilot (0..MAIN_PILOT_NUM - 1): the pilot's ending ("movie/ending/<code>") */
#define MOVIE_TEST_ID_END (-1)    /* end of the list */

/* Entries of the debug menu (without the terminator) and the entries per column (the cursor moves by a column
 * with left / right). */
#define MOVIE_TEST_ENTRY_NUM 62
#define MOVIE_TEST_COLUMN_ROWS 21

/* An entry of the debug menu (SMD_MOVIE_TEST). */
typedef struct MovieTestEntry {
    /* 0x00 */ u8 x;            /* position in 12-pixel steps from (50, 50) */
    /* 0x01 */ u8 y;
    /* 0x02 */ s16 id;          /* MOVIE_TEST_ID_* */
    /* 0x04 */ char name[0x40]; /* Shift-JIS */
} MovieTestEntry; /* size = 0x44 */

/* ---- the script ---------------------------------------------------------------------------------- */

/* Commands of a script (MovieCmd.kind), parsed from the lines of g_movie_script by movie_play_start. Numbers in
 * the lines are decimal digits at fixed places. */
enum {
    MOVIE_CMD_CUT,       /* 0 "CUTnnnn": nothing; the next movie fades out nnnn frames before its end and stops
                            (unknown lines that start with "BGM" are this command too) */
    MOVIE_CMD_WAIT,      /* 1 "WAIT_nnnn": wait nnnn frames */
    MOVIE_CMD_MOVIE,     /* 2 any other line: play "<line>.sfd" with the captions "<line><e|g|f|i>.txt" */
    MOVIE_CMD_BMP,       /* 3 "BMPii_nnnn": image ii + 1 of bitmap category 0x87 for nnnn frames */
    MOVIE_CMD_CAPTURE,   /* 4 "CAPii_nnnn": race capture ii (1..) for nnnn frames */
    MOVIE_CMD_BGM_END,   /* 5 "BGMED": the ending music (BGM 0x31) starts with the next movie */
    MOVIE_CMD_BGM_IN,    /* 6 "BGMIN?wwww_ffff": BGM 0x28 starts after wwww frames, fading in over ffff */
    MOVIE_CMD_BGM_IN_MOVIE, /* 7 "BGMINMwwww_ffff": BGM 0x28 starts wwww / 2 frames before the end of the movie,
                               fading in over ffff */
    MOVIE_CMD_BGM_OUT,   /* 8 "BGMOU_wwww_ffff": the music fades out over ffff frames after wwww frames */
    MOVIE_CMD_MAX,       /* 9 "MAXON": full-screen picture; "MAXOFF": the picture of g_main_state */
    MOVIE_CMD_STAFF_ROLL,      /* 10 "STRL": starts the staff roll */
    MOVIE_CMD_STAFF_ROLL_WAIT, /* 11 "STRLWAIT": waits for the end of the staff roll */
    MOVIE_CMD_END,       /* 12 "end" (also forced at MOVIE_CMD_MAX_NUM) */
};

/* Commands of a script: the parse has room for 100, the player runs 30 at most (the 30th is always END). */
#define MOVIE_CMD_BUF_NUM 100
#define MOVIE_CMD_MAX_NUM 30
/* Movie files and caption files (one per script line). */
#define MOVIE_FILE_NUM 30

/* One command of the script. arg1 and arg2 mean a different thing per command (so they keep these names). */
typedef struct MovieCmd {
    /* 0x0 */ s16 kind; /* MOVIE_CMD_* */
    /* MOVIE_CMD_MAX: 1 for MAXON, else 0; MOVIE_CMD_BMP: the picture (BITMAP_ID(BITMAP_CTGR_END, 0x01) + arg1);
     * MOVIE_CMD_CAPTURE: the capture (from 0); MOVIE_CMD_BGM_IN / _BGM_IN_MOVIE / _BGM_OUT: the frames before the
     * music command acts (s_bgm_wait); 0 for the other commands */
    /* 0x2 */ s16 arg1;
    /* frames: MOVIE_CMD_WAIT the wait, MOVIE_CMD_BMP / MOVIE_CMD_CAPTURE how long the picture stays,
     * MOVIE_CMD_BGM_IN / _BGM_IN_MOVIE / _BGM_OUT the music fade (s_bgm_fade_frames), MOVIE_CMD_MOVIE the frames of the
     * CUT command before it (the fade out starts that many frames earlier); 0 for the other commands */
    /* 0x4 */ s16 arg2;
} MovieCmd; /* size = 0x6 */

/* Bytes of the text of a caption (the format reads 255 characters). */
#define MOVIE_CAPTION_TEXT_SIZE 0x100

/* One caption, a line "start,length,size,line,text*" of a caption file. */
typedef struct MovieCaption {
    /* 0x000 */ s32 start;  /* first frame shown (1/30 s); -1 ends the file */
    /* 0x004 */ s32 length; /* frames shown */
    /* 0x008 */ s32 size;   /* text size (scale size / 32 x size / 24, line height size + 14) */
    /* 0x00C */ s32 line;   /* text line from the bottom area (y = 334 or 360 + line * (size + 14)) */
    /* 0x010 */ char text[MOVIE_CAPTION_TEXT_SIZE]; /* up to the '*' that ends it; furigana in [ ] */
} MovieCaption; /* size = 0x110 */

/* ---- state --------------------------------------------------------------------------------------- */

/* The player (s_state). */
#define MOVIE_STATE_CLOSED (-2) /* no player: the debug menu runs, or the mode ends (movie_mpeg_update) */
#define MOVIE_STATE_END (-1)    /* the script ended */
#define MOVIE_STATE_READY 0     /* the player exists, no movie plays */
#define MOVIE_STATE_PLAYING 1   /* a movie plays */
#define MOVIE_STATE_CLOSING 2   /* the closing fade back to the profile module */

/* The fade of the picture (s_fade). */
#define MOVIE_FADE_NONE 0
#define MOVIE_FADE_IN 1
#define MOVIE_FADE_OUT 2

/* The music command waiting to be carried out (s_bgm_cmd). */
#define MOVIE_BGM_NONE 0
#define MOVIE_BGM_PLAY 1        /* "BGMIN": play after the wait */
#define MOVIE_BGM_PLAY_AT_END 2 /* "BGMINM": play near the end of the movie */
#define MOVIE_BGM_FADE_OUT 3    /* "BGMOU": fade out after the wait */
#define MOVIE_BGM_UNPAUSE 4     /* "BGMED": continue the paused music */

/* ---- data ---------------------------------------------------------------------------------------- */

/* g_movie_unused_0 (.data 0x0): ten numbers no code reads. */
extern const s16 g_movie_unused_0[10];

/* ---- functions ----------------------------------------------------------------------------------- */

/* Module entry points (called through the module table, see dol/modules.c). */
void movie_prolog(void);
void movie_epilog(void);

/* Driver hooks (g_driver_module_frame, g_driver_module_tasks, g_driver_scene_start). */
void movie_frame(void);
void movie_run_tasks(void);
void movie_scene_start(void);

/* SMD_MOVIE_MPEG: plays the script of g_movie_script with the parameters of g_main_state. */
void movie_mpeg_init(void);
void movie_mpeg_update(void);
void movie_mpeg_exit(void);

/* SMD_MOVIE_TEST: the debug menu. */
void movie_test_init(void);
void movie_test_update(void);
void movie_test_exit(void);
void movie_test_draw_menu(const MovieTestEntry* entry);

/* The player: movie_play_start creates it, parses the script and adds the two events; movie_play_end destroys
 * it and frees everything. */
void movie_play_start(void);
void movie_mpeg_play_main(void* arg);
s16 movie_parse_number(const char* str, s8 start, s8 len);
void movie_mpeg_play_disp(void* arg);
void movie_stop(void);
void movie_play_end(void);

/* The captions of the movie of a script line (its caption file). */
void movie_caption_rewind(s8 index);
s32 movie_caption_parse(MovieCaption* caption);

/* The DVD error screen pauses the movie (dvderr_set_begin_func / dvderr_set_end_func). */
void movie_dvderr_begin(void);
void movie_dvderr_end(void);

#endif
