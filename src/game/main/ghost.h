/* ghost.h - ghost.c of main.rel: the ghosts of the time attack and of the story mode. ghost.c records
 * the player's race frame by frame, packs the recording into a ghost (at most 1000 key frames), keeps the
 * ghosts of the memory cards in a list (the sel module's course menu shows it; up to four of them and the
 * staff ghost can be chosen), replays the chosen ghosts in the race (machine models, burners, name plates,
 * the time gap to the leading ghost) and offers to save the new ghost after the race. Its work runs from two
 * events ("GhostCalc", "GhostDisp") through a state table (GHOST_STATE_*). */
/* Subsystem document: docs/game/race.md */
#ifndef FZGX_MAIN_GHOST_H
#define FZGX_MAIN_GHOST_H

#define UNIT_main_rel_ghost

#include "game.h"

struct Car;
struct EventList;
struct ARQRequest;

/* Ghosts raced against at once (the four card ghosts and the staff ghost, or the story ghost). */
#define GHOST_NUM 5
/* Ghosts listed from the memory cards (g_memcard_lists entries of slot A, the selection flags). */
#define GHOST_LIST_NUM 127
/* Selection flags of the course menu: bit 0 the staff ghost, bit n + 1 list entry n (128 bits). */
#define GHOST_SEL_FLAG_WORDS 4
/* Most ghosts that can be chosen from the cards on the course menu. */
#define GHOST_SEL_CARD_MAX 4

/* Entries of g_ghost_mtx (one per ghost). */
#define GHOST_MTX_NUM GHOST_NUM

/* States of the ghost work (index of the calc and disp function tables). */
#define GHOST_STATE_IDLE 0      /* nothing */
#define GHOST_STATE_REC_START 1 /* calc: start the recording (ghost_rec_start); disp: the story ghost */
#define GHOST_STATE_RECORD 2    /* calc: record a frame and replay the ghosts; disp: draw them */
#define GHOST_STATE_PLAY 3      /* calc: replay only (a replay is running); disp: draw them */
#define GHOST_STATE_GOAL 4      /* calc: the last frame at the goal, the result against the ghosts */
#define GHOST_STATE_SAVE_FIRST                                                                              \
    5                            /* 5..13: the save menu after the race (ghost_is_saving); 5: the new ghost \
                                    becomes entry 0 of the card list */
#define GHOST_STATE_SAVE_START 6 /* the ghost file goes to the card browser's save action */
#define GHOST_STATE_SAVE_WAIT 7  /* waits for the card */
#define GHOST_STATE_SAVE_EXIT 8  /* closes the card browser */
#define GHOST_STATE_SAVE_ERROR 9 /* the ghost cannot be saved (no card / too long): message until A */
#define GHOST_STATE_SAVE_ERROR_END 10
#define GHOST_STATE_SAVE_CHECK 11 /* disp: pack the recording, then open the card browser */
#define GHOST_STATE_BROWSER_OPEN 12
#define GHOST_STATE_BROWSER 13
#define GHOST_STATE_SAVE_LAST 13
#define GHOST_STATE_LOAD_CARDS 14 /* 14..16: the chosen ghosts are loaded (ghost_is_loading) */
#define GHOST_STATE_RESET 15
#define GHOST_STATE_LOAD 16
#define GHOST_STATE_NUM 17

/* The recording buffer: one GhostFrame per frame of the race (at most GHOST_REC_FRAMES_MAX, 8 minutes). */
#define GHOST_REC_FRAMES_MAX 0x7080
#define GHOST_REC_BUF_SIZE 0x119400 /* bytes of the GhostFrame buffer (s_rec_frames) */
#define GHOST_REC_KEEP_SIZE 0x1C200 /* bytes of the per-frame key flags (s_rec_keep) */
/* Bytes of a ghost's recorded stream (MemcardGhostData.stream: 1000 GhostFrames). */
#define GHOST_STREAM_SIZE 0x3E80
#define GHOST_STREAM_FRAMES 1000 /* GHOST_STREAM_SIZE / sizeof(GhostFrame) */
/* The fewest frames a ghost's replay tables can be made of (spline_make_table reads x[2] and d[2]). */
#define GHOST_MIN_FRAMES 3
/* The packing step (keep every n-th frame) is searched up to this; beyond it the ghost is too long. */
#define GHOST_PACK_STEP_MAX 40

/* Bits of a staff ghost's byte in GameProgress.staff_ghost_flags (spline.h; one byte per course of the cups 1..5,
 * index (cup - 1) * 6 + course of the cup). */
#define GHOST_STAFF_FLAG_AVAILABLE 0x01 /* unlocked (time attack within 10 s of its time): sold in the shop */
#define GHOST_STAFF_FLAG_SEEN 0x02      /* seen in the shop (no longer shown as new) */
#define GHOST_STAFF_FLAG_BOUGHT 0x04    /* bought: it can be chosen on the course menu */
#define GHOST_STAFF_FLAG_BEATEN 0x08    /* its time was beaten (25 tickets once; a mark in the ghost list) */

/* The chosen card ghosts wait in ARAM after the cache region of load.c (LOAD_ARAM_END + 1), one
 * GHOST_ARAM_SLOT_SIZE slot (a MemcardGhostData rounded up to 32 bytes) per ghost. */
#define GHOST_ARAM_BASE 0xF24000u
#define GHOST_ARAM_SLOT_SIZE 0x3EC0

/* One recorded frame of a ghost (16 bytes; MemcardGhostData.stream holds GhostFrames). The position is
 * packed into 64 bits by ghost_pack_bits (21 bits per axis, ghost_pack_f32 / ghost_unpack_f32).
 * port: the recording buffer and the card ghost files (the port's own save format, host byte order) hold native
 * GhostFrames; the staff / story ghost files on the disc are big-endian and are parsed by ghost_load_file_data. */
typedef struct GhostFrame {
    /* 0x0 */ u8 frames;   /* frames since the previous frame (packed ghosts: the frames that were dropped) */
    /* 0x1 */ u8 lap;      /* lap counter of the frame */
    /* 0x2 */ u8 rot_x;    /* high byte of the machine's x rotation (mathutil_mtxA_to_euler_zyx) */
    /* 0x3 */ u8 rot_z;    /* high byte of the z rotation */
    /* 0x4 */ s16 rot_y;   /* the y rotation */
    /* 0x6 */ u16 lap_pos; /* position within the lap, 0..65535 */
    /* 0x8 */ u32 pos[2];  /* packed position */
} GhostFrame;              /* size = 0x10 */

/* g_info_screen_count (a 0xC-byte object of ghost.c's .bss): incremented by the title module
 * each time its operation or card information screen ends; ghost_init clears it. */
extern s32 g_info_screen_count;

/* g_ghost_event_names (.data 0x3E3A0): ghost.c's unused copy of the race event names ("OVERTAKE" .. "LAP"). */
extern const char* const g_ghost_event_names[8];

/* g_ghost_mtx: the view-space matrix of each ghost machine (index = ghost number; zero:
 * not shown); car_marker.c draws the ghosts' name plates with them. */
extern Mtx g_ghost_mtx[GHOST_MTX_NUM];

/* ---- decompiled ---------------------------------------------------------------------------------------- */
void ghost_init(void);
void ghost_race_init(struct EventList* calc_list, struct EventList* disp_list, u8 race_mode, u8 arg);
void ghost_race_exit(void);
void ghost_race_finish(s32 no_save);
void ghost_set_rec_invalid(s32 invalid);
void ghost_set_state(s32 state);
s32 ghost_get_count(void);
Vec* ghost_get_pos(u32 index);
s32 ghost_is_loading(void);
s32 ghost_is_saving(void);
void ghost_list_clear(void);
void ghost_list_load(void);
s32 ghost_list_update(void);
s32 ghost_list_count(void);
void ghost_list_draw(void);
s32 ghost_list_is_loaded(void);
void ghost_list_take_selection(void);
s32 ghost_get_visible(void);
void ghost_story_reset_frames(void);
/* game.c's "StoryGhostStartDisp" event (the race start) and ghost.c's own disp: the story ghost, fading in and rising
 * from 3 to 5 seconds after the start (nothing outside story mode or without a story ghost). */
void ghost_story_draw(void);
u32 ghost_get_staff_time(u32 cup, u32 course);
/* the ARQ callback of the ghost ARAM transfers (called through a pointer) */
void ghost_aram_dma_done(struct ARQRequest* request);

void ghost_set_story_ghost(s32 index);
u8 ghost_get_staff_result(void);
u8 ghost_get_result(void);
char* ghost_get_plate_text(s32 index);
/* The staff ghost of a course (GameProgress.staff_ghost_flags, GHOST_STAFF_FLAG_*); `course` is a course id. */
void ghost_staff_set_available(s16 course);
s32 ghost_staff_is_available(s16 course);
void ghost_staff_set_seen(s16 course);
s32 ghost_staff_is_seen(s16 course);
void ghost_staff_set_bought(s16 course);
s32 ghost_staff_is_bought(s16 course);
void ghost_staff_set_beaten(s16 course);
s32 ghost_staff_is_beaten(s16 course);
s32 ghost_is_rec_overflow(void);
s16 ghost_get_staff_machine(s16 course);
u8 ghost_is_near_staff_time(s16 course, u32 time);

#endif
