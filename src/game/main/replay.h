/* replay.h - replay.c of main.rel: recording and playback of a race. The players' controls are kept as a
 * list of events (one per change of a player's controls, with a repeat count), the race's highlights
 * (rank changes, contacts, laps, goals; "racer" records) are kept for the replay cameras, and the whole
 * replay is written into a bit stream that rep_memcard.c saves. */
/* Subsystem document: docs/game/race.md */
#ifndef FZGX_MAIN_REPLAY_H
#define FZGX_MAIN_REPLAY_H

#define UNIT_main_rel_replay

#include "game.h"

struct PadControl;
struct CustomMachine;

/* replay_set_mode modes. */
#define REPLAY_MODE_RECORD 0
#define REPLAY_MODE_PLAY 1

/* ReplayEvent.key: the recorded player and the PadControl.flags bits 3..7 of the frame. */
#define REPLAY_EVENT_PLAYER_MASK 0x03  /* the player (index of the controls, 0..3) */
#define REPLAY_EVENT_USED 0x04         /* set in every event; a zero byte ends the list */
#define REPLAY_EVENT_KEY_MASK 0x07     /* player | REPLAY_EVENT_USED: the events of one player */
#define REPLAY_EVENT_CONTROL_MASK 0xF8 /* PadControl.flags (PAD_CONTROL_BRAKE_FULL .. PAD_CONTROL_ACTION_X) */

/* One event of a replay (ReplayData.events; 7 bytes, read field by field from the replay bit stream by
 * the title module's operation.c and the replay module's replay_mode.c): the controls of one player,
 * held for 1 + hold_frames frames. The events of the players are interleaved in the order of their changes. */
typedef struct ReplayEvent {
    /* 0x0 */ u8 key;         /* REPLAY_EVENT_*: the player and the PadControl.flags bits */
    /* 0x1 */ s8 steer;       /* PadControl.steer */
    /* 0x2 */ s8 pitch;       /* PadControl.pitch */
    /* 0x3 */ s8 strafe;      /* PadControl.strafe */
    /* 0x4 */ u8 accel;       /* PadControl.accel (7 bits in the stream) */
    /* 0x5 */ u8 brake;       /* PadControl.brake (7 bits in the stream) */
    /* 0x6 */ u8 hold_frames; /* frames the controls are held after the first one (at most 0xFF) */
} ReplayEvent;                /* size = 0x7 */

/* Capacity of ReplayData.events (ReplayPadWork.event_capacity). */
#define REPLAY_EVENT_NUM 9300
/* ReplayPadWork.event_limit: replay_find_next_event (main_rel 0xF2D30) stops at this event index, and
 * replay_record_init (0xF2F84) clears this many bytes of the events. It is REPLAY_EVENT_NUM * 6, more
 * events than the list holds (the search always ends at the first unused event before). */
#define REPLAY_EVENT_LIMIT 55800

/* Machines of a race described by a replay (ReplayData.entries, car index). */
#define REPLAY_ENTRY_NUM 30

/* One machine of the race (ReplayData.entries; filled by replay_record_init, written to the stream by
 * replay_save). */
typedef struct ReplayEntry {
    /* 0x0 */ u8 recorded;   /* 1: a player's machine (index < GameSettings.players): its controls are in the
                                events */
    /* 0x1 */ u8 machine;    /* game.c main_rel 0x3F23C (6 bits in the stream) */
    /* 0x2 */ u8 color;      /* the colour as a bit number (game.c 0x3F250 returns the bit); players only */
    /* 0x3 */ u8 slider;     /* players: the racer's slider setting (game_get_racer_slider, 7 bits); the other
                                machines: REPLAY_ENTRY_SLIDER_CPU */
    /* 0x4 */ u8 rank_racer; /* GameSettings.rank_order[n] when the recording starts: the racer on place n of that
                                list (5 bits) */
} ReplayEntry;               /* size = 0x5 */

/* ReplayRacer.kind: the kind of a racer record (a highlight of the race, set by replay.c main_rel
 * 0xF326C / 0xF37F4 for the leader and the players' machines). */
#define REPLAY_RACER_KIND_RANK                                                                              \
    0                               /* the machine's CarCourse.rank changed: other_car is the machine that had \
                                       the new rank (overtaken or overtaking) */
#define REPLAY_RACER_KIND_CONTACT 2 /* CAR_FLAG_CAR_HIT with another machine (other_car) closer than 5 */
/* CAR_FLAG_WALL_HIT: set when the machine hits a wall (stcoli.c coli_car_wall_response) and when it falls off the
 * course */
#define REPLAY_RACER_KIND_WALL_HIT 3
#define REPLAY_RACER_KIND_START 5   /* the machine with CarCourse.rank 0 at game state 0x29 (first record) */
#define REPLAY_RACER_KIND_FINISH 6  /* CAR_FLAG_FINISHED (recorded once per machine) */
#define REPLAY_RACER_KIND_NEW_LAP 7 /* CAR_FLAG_NEW_LAP (never extended) */

/* Racer records a replay holds (ReplayData.racers). */
#define REPLAY_RACER_NUM 4
/* Frame numbers of racer records are 15 bits: nothing is recorded after this frame. */
#define REPLAY_FRAME_MAX 0x7FFF

/* One racer record of a replay (ReplayData.racers; 0x80 bytes): a highlight of the race for the replay
 * cameras, from frame start_frame to frame end_frame. The first two words are bit fields (in the order of
 * their bits in the console's big-endian word); operation.c and replay_mode.c fill them from the replay bit
 * stream (start_frame and end_frame with 14 bits). */
typedef struct ReplayRacer {
    /* 0x00 */ u32 start_frame : 15; /* first frame (ReplayPadWork.frame) */
    u32 kind : 3;                    /* REPLAY_RACER_KIND_* */
    u32 car : 5;                     /* the machine (car index) */
    u32 other_car : 5;               /* the other machine (the machine itself for most kinds) */
    u32 pad_00_28 : 4;
    /* 0x04 */ u32 end_frame : 15; /* last frame: extended while the same highlight repeats within 60 frames */
    u32 start_rank : 5;            /* CarCourse.rank of the machine when the record was made (minus 1 for
                                      REPLAY_RACER_KIND_RANK) */
    u32 rank : 5;                  /* CarCourse.rank of the machine (a rank record takes the new one when its
                                      other machine changes) */
    u32 pos_car : 5;               /* the machine whose positions pos_car_start / pos_car_end hold:
                                      car_get_grid_pos(0), the start grid position of machine 0, used as a car
                                      index */
    u32 pad_04_30 : 2;
    /* 0x08 */ Vec player_start_pos[4]; /* positions of the machines 0 .. ReplayPadWork.player_num - 1 (the players'
                                           machines) when the record was made */
    /* 0x38 */ Vec player_end_pos[4];   /* their positions at the last frame */
    /* 0x68 */ Vec pos_car_start;       /* position of machine pos_car when the record was made */
    /* 0x74 */ Vec pos_car_end;         /* its position at the last frame */
} ReplayRacer;                          /* size = 0x80 */

/* A racer record as replay_racer_find_at (main_rel 0xF45CC) returns it (plain fields). */
typedef struct ReplayRacerView {
    /* 0x00 */ u16 start;     /* ReplayRacer.start_frame */
    /* 0x02 */ u16 end;       /* ReplayRacer.end_frame */
    /* 0x04 */ u8 kind;       /* ReplayRacer.kind */
    /* 0x05 */ u8 car;        /* ReplayRacer.car */
    /* 0x06 */ u8 start_rank; /* ReplayRacer.start_rank */
    /* 0x07 */ u8 rank;       /* ReplayRacer.rank */
    /* 0x08 */ u8 pos_car;    /* ReplayRacer.pos_car */
    /* 0x09 */ u8 pad_09[3];
    /* 0x0C */ Vec player_start_pos[4]; /* ReplayRacer.player_start_pos */
    /* 0x3C */ Vec player_end_pos[4];   /* ReplayRacer.player_end_pos */
    /* 0x6C */ Vec pos_car_start;       /* ReplayRacer.pos_car_start */
    /* 0x78 */ Vec pos_car_end;         /* ReplayRacer.pos_car_end */
} ReplayRacerView;                      /* size = 0x84 */

/* Records replay_racer_find_at can return (the caller's array). */
#define REPLAY_RACER_VIEW_NUM 30

/* The replay buffer (ReplayPadWork.data; replay_init allocates it). */
typedef struct ReplayData {
    /* 0x0000 */ ReplayEntry entries[REPLAY_ENTRY_NUM];
    /* 0x0096 */ u8 pad_0096[2];
    /* 0x0098 */ u32 enemy_rand_seed; /* enemy_get_rand_seed (enemy_ctrl.c main_rel 0xC39FC) at the start of the
                                         recording */
    /* 0x009C */ u32 rand_seed;       /* g_rand_seed at the start of the recording */
    /* 0x00A0 */ u16 event_count;     /* recording: the last event written; playback: the event being played
                                         (the readers set the number of events read, then 0) */
    /* 0x00A2 */ u16 event_end;       /* recording: event_count after the last frame (replay_save writes it) */
    /* 0x00A4 */ ReplayEvent events[REPLAY_EVENT_NUM];
    /* 0xFEF0 */ u16 racer_count;                 /* racers[] used */
    /* 0xFEF2 */ u8 car_rank[REPLAY_ENTRY_NUM];   /* CarCourse.rank of each machine when last checked */
    /* 0xFF10 */ u16 car_racer[REPLAY_ENTRY_NUM]; /* per machine: its last racers[] record, 0xFFFF: none */
    /* 0xFF4C */ ReplayRacer racers[REPLAY_RACER_NUM];
} ReplayData; /* size = 0x1014C */

/* g_replay_pad_work: the replay state, shared with the controller code of main.rel
 * _prolog.c (pad_update), game.c and the title / replay modules' readers of saved replays. */
typedef struct ReplayPadWork {
    /* 0x00 */ s32 event_id;       /* event_add id of the per-frame event replay_play_update / replay_record_update
                                      (game.c main_rel 0x395CC adds it with this block as argument) */
    /* 0x04 */ u32 frame;          /* frames played or recorded (counted by that event) */
    /* 0x08 */ u32 frame_count;    /* the length of the replay in frames (replay_get_frame_count): counted by
                                      replay_pad_update while recording; a 20-bit value of the replay header
                                      (version >= 5) */
    /* 0x0C */ u32 extra_frames;   /* frames game.c runs the race's event list once more within one frame of a
                                      replay race, counting it down; cleared by replay_init, nothing sets it */
    /* 0x10 */ u32 event_capacity; /* REPLAY_EVENT_NUM: a recording ends when it needs an event behind */
    /* 0x14 */ s32 event_limit;    /* REPLAY_EVENT_LIMIT */
    /* 0x18 */ u8 player_num;      /* the number of players (GameSettings.players): positions of ReplayRacer */
    /* 0x19 */ u8 redo_last_frame; /* non-zero: replay_pad_update replaces the controls of the last frame instead
                                      of adding a frame (recording) / plays the same frame again (playback);
                                      replay_resume sets it; while game_has_replay(), alloc.c debug_frame_update
                                      sets it to 1 / 0 by GAME_SETTINGS_FLAG_PAUSED of GameSettings.flags */
    /* 0x1A */ u8 first_search;    /* the next replay_find_next_event starts at its start event itself */
    /* 0x1B */ u8 desync;          /* playback: a player's machine was not at a racer record's start position */
    /* 0x1C */ u8 repeat[PAD_MAX_CONTROLLERS];        /* playback: frames of the current event played per player */
    /* 0x20 */ u8 control_flags[PAD_MAX_CONTROLLERS]; /* PadControl.flags of the previous frame, saved by
                                                          pad_update while a replay is recorded */
    /* 0x24 */ u8 finished[PAD_MAX_CONTROLLERS];      /* recording: REPLAY_RACER_KIND_FINISH recorded (car index) */
    /* 0x28 */ s32 recorded[PAD_MAX_CONTROLLERS];     /* playback: the player has events */
    /* 0x38 */ u8 control_mode[PAD_MAX_CONTROLLERS];  /* Car.control_mode of each player's machine (car index):
                                                         game.c saves it while recording and sets it back in a
                                                         playback; in the replay header as 2 bits (minus 1) per
                                                         recorded racer (operation.c, replay_mode.c) */
    /* 0x3C */ u8 ax_controls[PAD_MAX_CONTROLLERS];   /* g_pad_ax_controls of each player's machine (car index):
                                                         game.c saves it while recording and puts it into
                                                         g_car_strafe_ramp in a playback; 1 bit per recorded racer
                                                         of the replay header (version >= 4; replay_mode.c) */
    /* 0x40 */ ReplayData* data;                      /* the replay buffer */
} ReplayPadWork;                                      /* size = 0x44 (console) */

extern ReplayPadWork g_replay_pad_work;

void replay_init(void);
void replay_pad_update(struct PadControl* control, u8* control_pressed, const u8* saved_flags);
void replay_find_prev_event(ReplayEvent* start, ReplayEvent** out, u8 player);
s32 replay_find_next_event(ReplayEvent* start, ReplayEvent** out, u8 player);
void replay_exit(void);
void replay_set_mode(u32 mode);
void replay_start(void);
void replay_pause(void);
void replay_resume(void);
s32 replay_is_playing(void);
s32 replay_is_not_playing(void);
void replay_record_init(void);
void replay_record_update(void* arg);
void replay_racer_add(ReplayPadWork* work, u8 car, u8 other, u8 kind, u8 rank);
void replay_racer_add_finish(void);
void replay_play_init(void);
void replay_play_update(void* arg);
void replay_save(void);
void replay_bits_write(u8* buf, u32* bit_pos, u32 value, u32 bits, u32 limit);
void replay_bits_write_f32(u8* buf, u32* bit_pos, u32 limit, f32 value);
u32 replay_bits_read(const u8* buf, u32* bit_pos, u32 bits);
/* port: a custom machine in the bit stream, in the console's (big-endian) layout of CustomMachine, 0x81C0 bytes
 * of 8 bits (replay.c, the replay and title modules; see docs/INPUT_AND_SAVES.md) */
void replay_bits_write_custom_machine(u8* buf, u32* bit_pos, const struct CustomMachine* machine, u32 limit);
void replay_bits_read_custom_machine(const u8* buf, u32* bit_pos, struct CustomMachine* machine);
u32 replay_get_frame(void);
u32 replay_get_frame_count(void);
u8 replay_is_not_ended(void);
s32 replay_racer_find_at(u16 frame, ReplayRacerView* out);
void replay_set_event_end(u16 event_end);
void replay_set_tick(u32 tick);
u32 replay_get_tick(void);
void replay_read_summary(const void* data, u8* course, u8* machine, u8* recorded_num, u8* mode, u8* difficulty, u8* racer_num,
                u8* custom, u8* parts);

#endif
