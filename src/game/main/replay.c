/* replay.c - recording and playback of a race (main.rel). While a race is recorded, pad_update hands the
 * players' controls to replay_pad_update, which keeps them as a list of events (one per change, with a
 * repeat count); while a replay is played back the same function puts the recorded controls back. A
 * per-frame event (added by game.c) keeps the race's highlights ("racer" records: rank changes, contacts,
 * laps, goals) for the replay cameras. replay_save writes everything into a bit stream for the memory card
 * (rep_memcard.c); replay_read_summary reads the beginning of a saved one for the memory card menus. */
/* Subsystem document: docs/game/race.md */
/* clang-format off */
#include "game.h"
#include "main/replay.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/screen_effect.h"
#include "main/enemy_ctrl.h"
#include "main/rep_memcard.h"
/* clang-format on */

#include <stddef.h>

/* The replay stream holds custom machines byte by byte (0x81C0 bytes each, the console's layout:
 * replay_bits_write_custom_machine). */
_Static_assert(sizeof(CustomMachine) == 0x81C0, "CustomMachine");
/* replay_init allocates ReplayData with sizeof (0x1014C bytes on the console). */
_Static_assert(sizeof(ReplayData) == 0x1014C, "ReplayData");

/* s_replay_flags */
#define REPLAY_FLAG_ACTIVE 0x01      /* replay_init was called (the buffer exists) */
#define REPLAY_FLAG_RECORD 0x02      /* recording */
#define REPLAY_FLAG_PLAY 0x04        /* playing back */
#define REPLAY_FLAG_PAUSE 0x08       /* nothing is recorded or played back */
#define REPLAY_FLAG_END 0x10         /* recording: the event list is full; playback: all events were played */
#define REPLAY_FLAG_NOT_STARTED 0x20 /* set with the mode until replay_start; replay_resume does nothing */

/* Frames a racer record (highlight) is extended by the same highlight. */
#define REPLAY_RACER_EXTEND_FRAMES 60
/* game_get_race_state (game.c): the game state at which the leader's REPLAY_RACER_KIND_START record is made. */
#define REPLAY_GAME_STATE_START 0x29
/* ReplayEntry.slider of the machines that are not recorded. */
#define REPLAY_ENTRY_SLIDER_CPU 50

/* The replay stream: format version written by replay_save. */
#define REPLAY_STREAM_VERSION 5
/* Size of the buffer the stream is built in (main.dol .data 0x80095EC0-0x80121EC0 on the console). */
#define REPLAY_STREAM_SIZE 0x8C000

/* .bss 0x7EFD0 (2 bytes) is only the base address MWCC addresses this file's .bss from; nothing reads or
 * writes it, so it is not defined here. */

/* s_replay_flags: REPLAY_FLAG_*. */
static u8 s_replay_flags;

/* g_replay_pad_work */
ReplayPadWork g_replay_pad_work;

/* s_replay_event_end: the last event of the replay (recording: ReplayData.event_count
 * after the last frame; playback: set by the readers with replay_set_event_end). */
static u16 s_replay_event_end;

/* s_replay_tick (an 8-byte object of which only the first word is used): the OSGetTick
 * value replay_get_tick gave while recording (saved in the replay header, set back for playback). */
static u32 s_replay_tick;

/* port: on the console replay_save builds the stream in main.dol's scratch area at 0x80095EC0 (g_boot_logo_image: the
 * start-up logo, 0x25800 bytes, followed by 0x66800 zero bytes, 0x8C000 bytes in all, free after the start-up).
 * Other units borrow the same memory (the name entry lines, the replay module's copy of a picked replay, the
 * interview capture, the kind-25 warp copy, the screen effects of Sand Ocean and Casino Palace); the port gives each
 * of them a buffer of its own of the console's size. Its g_boot_logo_image is only the start-up logo read from
 * main.dol, and stays read-only. Nothing relies on two users sharing the memory: every user clears or fully writes
 * its part before reading it, replay_save turns the screen effects off first (screfc_disable) so that their copies
 * cannot overwrite the stream, and the GX copies of the other users stay on the GPU natively. rep_memcard.c copies
 * the stream (rep_memcard_set_replay receives the pointer). */
static _Alignas(32) u8 s_replay_stream[REPLAY_STREAM_SIZE];

/* Allocates the replay buffer and resets the state (active, paused, not started, no mode yet). Called by
 * game.c when a race is set up. */
/* @orig main_rel 0x000F2780 */
void replay_init(void) {
    s32 i;

    g_replay_pad_work.data = alloc_calloc(g_main_heap, sizeof(ReplayData), "replay.c", 117);
    s_replay_event_end = 0;
    g_replay_pad_work.data->event_count = 0;
    s_replay_flags = REPLAY_FLAG_ACTIVE | REPLAY_FLAG_PAUSE | REPLAY_FLAG_NOT_STARTED;
    g_replay_pad_work.redo_last_frame = 0;
    g_replay_pad_work.first_search = 1;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        g_replay_pad_work.repeat[i] = 0;
        g_replay_pad_work.control_flags[i] = 0;
    }
    g_replay_pad_work.extra_frames = 0;
    g_replay_pad_work.desync = 0;
}

/* Called by pad_update after the controls of the frame were made (control: g_pad_control). Recording:
 * adds the controls of every player's machine to the event list (or counts one more frame of the last
 * event of the player when they did not change). Playback: replaces the controls of the recorded players by
 * the events and makes control_pressed again from saved_flags (the flags of the previous frame). */
/* @orig main_rel 0x000F2820 */
void replay_pad_update(PadControl* control, u8* control_pressed, const u8* saved_flags) {
    ReplayEvent* event = NULL;
    ReplayEvent* events;
    ReplayData* data;
    PadControl* pad;
    s32 index;
    u8 flags;
    u8 counted;
    u8 player;
    u8 key;
    u8 i;

    flags = s_replay_flags;
    data = g_replay_pad_work.data;
    events = data->events;
    /* Nothing to do unless a replay is active and not paused or finished. */
    if (!(flags & REPLAY_FLAG_ACTIVE) || (flags & REPLAY_FLAG_PAUSE) || (flags & REPLAY_FLAG_END)) {
        return;
    }

    /* Recording: add this frame's controls for each player's machine. */
    if (flags & REPLAY_FLAG_RECORD) {
        counted = 0;
        /* Walk the machines that have a player. */
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (i >= (s8)car_get_num()) {
                break;
            }
            player = car_get_player(i);
            if (player == 0xFF) {
                continue;
            }
            replay_find_prev_event(&events[data->event_count], &event, i);
            if (g_replay_pad_work.redo_last_frame != 0) {
                /* take the last frame back */
                if (event->hold_frames == 0) {
                    if (&events[data->event_count] == event) {
                        data->event_count--;
                    }
                    replay_find_prev_event(event - 1, &event, i);
                } else {
                    event->hold_frames--;
                }
            } else {
                counted = 1;
            }

            pad = &control[player];
            key = (u8)((pad->flags & REPLAY_EVENT_CONTROL_MASK) | (i & REPLAY_EVENT_PLAYER_MASK) | REPLAY_EVENT_USED);
            /* Extend the last event if the controls are unchanged. */
            if (g_replay_pad_work.first_search == 0 && event->key == key && event->steer == pad->steer &&
                event->pitch == pad->pitch && event->strafe == pad->strafe && event->accel == pad->accel &&
                event->brake == pad->brake && event->hold_frames < 0xFF) {
                event->hold_frames++;
            } else {
                /* Otherwise a new event; a full event buffer ends the recording. */
                replay_find_next_event(event, &event, i);
                index = (s32)(event - events);
                if ((u32)index >= g_replay_pad_work.event_capacity) {
                    s_replay_flags |= REPLAY_FLAG_END;
                } else {
                    event->hold_frames = 0;
                    event->key = key;
                    event->steer = pad->steer;
                    event->pitch = pad->pitch;
                    event->strafe = pad->strafe;
                    event->accel = pad->accel;
                    event->brake = pad->brake;
                    data->event_count = (u16)(event - events);
                }
            }
        }
        /* One more frame (unless it was taken back); the event list ends here. */
        if (counted) {
            g_replay_pad_work.frame_count++;
        }
        data->event_end = data->event_count;
        s_replay_event_end = data->event_count;
        return;
    }

    if (!(flags & REPLAY_FLAG_PLAY)) {
        return;
    }
    /* Play back the recorded players, skipping unrecorded and CPU machines. */
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_replay_pad_work.recorded[i] == 0) {
            continue;
        }
        if (car_get_flags(i) & CAR_FLAG_CPU) {
            continue;
        }
        replay_find_prev_event(&events[data->event_count], &event, i);
        if (g_replay_pad_work.redo_last_frame != 0) {
            /* play the last frame again */
            if (g_replay_pad_work.repeat[i] == 0) {
                if (&events[data->event_count] == event) {
                    data->event_count--;
                }
                replay_find_prev_event(event - 1, &event, i);
                g_replay_pad_work.repeat[i] = event->hold_frames;
            } else {
                g_replay_pad_work.repeat[i]--;
            }
        }

        /* Copy the current event into the machine's controls. */
        pad = &control[i];
        pad->flags = event->key & REPLAY_EVENT_CONTROL_MASK;
        pad->steer = event->steer;
        pad->pitch = event->pitch;
        pad->strafe = event->strafe;
        pad->accel = event->accel;
        pad->brake = event->brake;
        /* Advance to the next event once the hold count is reached. */
        if (g_replay_pad_work.repeat[i] >= event->hold_frames) {
            replay_find_next_event(&events[data->event_count], &event, i);
            index = (s32)(event - events);
            if (index <= s_replay_event_end) {
                data->event_count = (u16)index;
                g_replay_pad_work.repeat[i] = 0;
            }
        } else {
            g_replay_pad_work.repeat[i]++;
        }
        /* Buttons pressed now that were not set in the previous frame's flags. */
        control_pressed[i] = pad->flags & ~saved_flags[i];
    }
    /* End the replay once every event has been played. */
    if (data->event_count > s_replay_event_end) {
        s_replay_flags |= REPLAY_FLAG_END;
    }
}

/* Searches backwards from start (inclusive) for the last event of player; *out is start when there is
 * none. */
/* @orig main_rel 0x000F2CD8 */
void replay_find_prev_event(ReplayEvent* start, ReplayEvent** out, u8 player) {
    u8 key = (u8)(player | REPLAY_EVENT_USED);
    ReplayEvent* events = g_replay_pad_work.data->events;

    *out = start;
    while (*out >= events) {
        if (((*out)->key & REPLAY_EVENT_KEY_MASK) == key) {
            break;
        }
        (*out)--;
    }
    if (*out < events) {
        *out = start;
    }
}

/* Searches forwards from the event after start (from start itself the first time after replay_init /
 * replay_record_init) for the next event of player or the first unused event. Returns 0 when it ran to
 * ReplayPadWork.event_limit. */
/* @orig main_rel 0x000F2D30 */
s32 replay_find_next_event(ReplayEvent* start, ReplayEvent** out, u8 player) {
    u8 key = (u8)(player | REPLAY_EVENT_USED);
    ReplayEvent* events = g_replay_pad_work.data->events;
    s32 step;

    if (g_replay_pad_work.first_search != 0) {
        g_replay_pad_work.first_search = 0;
        step = 0;
    } else {
        step = 1;
    }
    *out = start + step;
    /* port: compared as event indexes (the console compares addresses with events + event_limit, which lies
     * far behind the buffer) */
    while (*out - events < g_replay_pad_work.event_limit) {
        if (!((*out)->key & REPLAY_EVENT_USED) || ((*out)->key & REPLAY_EVENT_KEY_MASK) == key) {
            break;
        }
        (*out)++;
    }
    return *out - events != g_replay_pad_work.event_limit;
}

/* Frees the replay buffer (game.c, when the race ends). */
/* @orig main_rel 0x000F2DDC */
void replay_exit(void) {
    if (s_replay_flags & REPLAY_FLAG_ACTIVE) {
        alloc_free(g_main_heap, g_replay_pad_work.data, "replay.c", 413);
        g_replay_pad_work.data = NULL;
        s_replay_event_end = 0;
        s_replay_flags = 0;
    }
}

/* Starts recording (REPLAY_MODE_RECORD) or playback (REPLAY_MODE_PLAY), paused until replay_start; any other
 * mode only clears the mode. */
/* @orig main_rel 0x000F2E50 */
void replay_set_mode(u32 mode) {
    if (!(s_replay_flags & REPLAY_FLAG_ACTIVE)) {
        return;
    }
    s_replay_flags = REPLAY_FLAG_ACTIVE;
    if (mode == REPLAY_MODE_RECORD) {
        s_replay_flags |= REPLAY_FLAG_RECORD | REPLAY_FLAG_PAUSE | REPLAY_FLAG_NOT_STARTED;
        g_replay_pad_work.data->event_count = 0;
        s_replay_event_end = 0;
    } else if (mode == REPLAY_MODE_PLAY) {
        s_replay_flags |= REPLAY_FLAG_PLAY | REPLAY_FLAG_PAUSE | REPLAY_FLAG_NOT_STARTED;
        g_replay_pad_work.data->event_count = 0;
    }
}

/* Lets the recording / playback run (clears the pause and the not-started state). */
/* @orig main_rel 0x000F2EB8 */
void replay_start(void) {
    if (s_replay_flags & REPLAY_FLAG_ACTIVE) {
        s_replay_flags &= ~(REPLAY_FLAG_PAUSE | REPLAY_FLAG_NOT_STARTED);
    }
}

/* Pauses the recording / playback. */
/* @orig main_rel 0x000F2EDC */
void replay_pause(void) {
    if (s_replay_flags & REPLAY_FLAG_ACTIVE) {
        s_replay_flags |= REPLAY_FLAG_PAUSE;
    }
}

/* Ends a pause of a started recording / playback; the next frame replaces (plays again) the last one. */
/* @orig main_rel 0x000F2EFC */
void replay_resume(void) {
    if (!(s_replay_flags & REPLAY_FLAG_ACTIVE)) {
        return;
    }
    if (s_replay_flags & REPLAY_FLAG_NOT_STARTED) {
        return;
    }
    s_replay_flags &= ~REPLAY_FLAG_PAUSE;
    g_replay_pad_work.redo_last_frame = 1;
}

/* 1 while a replay is played back. */
/* @orig main_rel 0x000F2F34 */
s32 replay_is_playing(void) {
    if (!(s_replay_flags & REPLAY_FLAG_ACTIVE)) {
        return 0;
    }
    return (s_replay_flags >> 2) & 1; /* REPLAY_FLAG_PLAY */
}

/* 1 while the replay state is active and not playing back (recording, or no mode yet). */
/* @orig main_rel 0x000F2F58 */
s32 replay_is_not_playing(void) {
    if (!(s_replay_flags & REPLAY_FLAG_ACTIVE)) {
        return 0;
    }
    return !(s_replay_flags & REPLAY_FLAG_PLAY);
}

/* Sets up a recording at the start of the race (game.c, after adding replay_record_update): the machines of
 * the race (ReplayData.entries), the start values of the racer records, an empty event list. */
/* @orig main_rel 0x000F2F84 */
void replay_record_init(void) {
    GameSettings settings;
    ReplayEvent* events;
    ReplayData* data;
    ReplayEntry* entry;
    s32 i;
    s32 bit;

    events = g_replay_pad_work.data->events;
    game_get_settings(&settings);
    g_replay_pad_work.data->racer_count = 0;
    for (i = 0; i < (s8)car_get_num(); i++) {
        g_replay_pad_work.data->entries[i].rank_racer = settings.rank_order[i];
        g_replay_pad_work.data->car_rank[i] = car_get_course_rank(i);
        g_replay_pad_work.data->car_racer[i] = 0xFFFF;
    }

    g_replay_pad_work.player_num = settings.players;
    g_replay_pad_work.event_capacity = REPLAY_EVENT_NUM;
    g_replay_pad_work.event_limit = REPLAY_EVENT_LIMIT;
    mem_set_fast(events, 0, REPLAY_EVENT_LIMIT);
    s_replay_event_end = 0;
    g_replay_pad_work.data->event_count = 0;
    g_replay_pad_work.frame_count = 0;
    g_replay_pad_work.frame = 0;
    g_replay_pad_work.redo_last_frame = 0;
    g_replay_pad_work.first_search = 1;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        g_replay_pad_work.repeat[i] = 0;
        g_replay_pad_work.control_flags[i] = 0;
        g_replay_pad_work.finished[i] = 0;
    }
    g_replay_pad_work.data->enemy_rand_seed = (u32)enemy_get_rand_seed();
    g_replay_pad_work.data->rand_seed = g_rand_seed;

    data = g_replay_pad_work.data;
    for (i = 0; i < settings.racers; i++) {
        entry = &data->entries[i];
        if (i < settings.players) {
            entry->recorded = 1;
        } else {
            entry->recorded = 0;
        }
        entry->machine = game_get_racer_machine((u8)i);
        if (entry->recorded != 0) {
            entry->color = game_get_racer_color_bit((u8)i);
            /* the colour bit -> its number */
            for (bit = 0; bit < 8; bit++) {
                if ((u8)(1 << bit) == entry->color) {
                    entry->color = (u8)bit;
                    break;
                }
            }
            entry->slider = game_get_racer_slider((u8)i);
        } else {
            entry->slider = REPLAY_ENTRY_SLIDER_CPU;
        }
    }
    g_replay_pad_work.desync = 0;
}

/* The per-frame event of a recording (game.c adds it with arg = &g_replay_pad_work): counts the frame and
 * makes the racer records (highlights) of the leader and the players' machines. */
/* @orig main_rel 0x000F326C */
void replay_record_update(void* arg) {
    ReplayPadWork* work = arg;
    ReplayData* data = work->data;
    Vec pos;
    Vec other_pos;
    f32 dx;
    f32 dy;
    f32 dz;
    u32 car_flags;
    s32 num;
    s32 i;
    s32 j;
    u8 rank;
    u8 is_leader;
    u8 is_player;
    u8 tracked;

    if (replay_is_not_playing() == 0) { /* inlined in the original */
        return;
    }
    if (s_replay_flags & REPLAY_FLAG_PAUSE) {
        return;
    }
    work->frame++;
    if (data->racer_count >= REPLAY_RACER_NUM) {
        return;
    }

    num = (s8)car_get_num();
    for (i = 0; i < num; i++) {
        rank = car_get_course_rank(i);
        if (work->finished[i] != 0) { /* OOB-5 */
            continue;
        }
        car_flags = car_get_flags(i);
        is_leader = (rank == 0);
        is_player = ((s8)car_get_player(i) != -1);
        tracked = is_leader | is_player;
        if (is_leader && (s16)game_get_race_state() == REPLAY_GAME_STATE_START && data->racer_count == 0) {
            replay_racer_add(work, (u8)i, (u8)i, REPLAY_RACER_KIND_START, rank);
        } else if (tracked) {
            if (car_flags & CAR_FLAG_FINISHED) {
                work->finished[i] = 1;
                replay_racer_add(work, (u8)i, (u8)i, REPLAY_RACER_KIND_FINISH, rank);
            } else if (car_flags & CAR_FLAG_NEW_LAP) {
                replay_racer_add(work, (u8)i, (u8)i, REPLAY_RACER_KIND_NEW_LAP, rank);
            } else if (is_player) {
                if (car_flags & CAR_FLAG_CAR_HIT) {
                    /* a contact: the first machine behind it in the car list that is close */
                    car_get_pos(i, &pos);
                    for (j = i + 1; j < num; j++) {
                        car_get_pos(j, &other_pos);
                        dx = other_pos.x - pos.x;
                        dy = other_pos.y - pos.y;
                        dz = other_pos.z - pos.z;
                        if (ppc_len2(dx, dy, dz) < 25.0f && car_pair_get_distance(i, j) < 5.0f) {
                            replay_racer_add(work, (u8)i, (u8)j, REPLAY_RACER_KIND_CONTACT, rank);
                            break;
                        }
                    }
                } else if (car_flags & CAR_FLAG_WALL_HIT) {
                    replay_racer_add(work, (u8)i, (u8)i, REPLAY_RACER_KIND_WALL_HIT, rank);
                } else if (rank != data->car_rank[i]) {
                    /* the machine that had the new value */
                    for (j = 0; j < num; j++) {
                        if (data->car_rank[i] == car_get_course_rank(j)) {
                            break;
                        }
                    }
                    if (j != num && j != i) {
                        replay_racer_add(work, (u8)i, (u8)j, REPLAY_RACER_KIND_RANK, rank);
                    }
                    data->car_rank[i] = rank;
                }
            }
        }
    }
}

/* Adds a racer record (highlight) of kind for machine car (with machine other), or extends the machine's
 * last record when it is of the same kind and less than 60 frames old (a rank record takes the new other
 * machine). */
/* @orig main_rel 0x000F3574 */
void replay_racer_add(ReplayPadWork* work, u8 car, u8 other, u8 kind, u8 rank) {
    ReplayData* data = work->data;
    ReplayRacer* racer;
    s32 i;
    u16 index;
    s8 extend;

    /* Nothing when all racer records are used or after frame REPLAY_FRAME_MAX. */
    if (data->racer_count >= REPLAY_RACER_NUM) {
        return;
    }
    if (work->frame > REPLAY_FRAME_MAX) {
        return;
    }
    index = data->car_racer[car];
    /* Try to extend the machine's last record when it is the same kind and recent. */
    if (index != 0xFFFF) {
        racer = &data->racers[index];
        if (work->frame - racer->end_frame < REPLAY_RACER_EXTEND_FRAMES && racer->kind == kind) {
            extend = 0;
            /* NEW_LAP is never extended; RANK takes the new other machine and rank when the other machine changed. */
            switch (racer->kind) {
                case REPLAY_RACER_KIND_NEW_LAP:
                    break;
                case REPLAY_RACER_KIND_RANK:
                    if (racer->other_car == other) {
                        extend = 1;
                    } else {
                        racer->other_car = other;
                        extend = 1;
                        racer->rank = rank;
                    }
                    break;
                default:
                    extend = 1;
                    break;
            }
            /* Extend the record and refresh its end positions. */
            if (extend) {
                racer->end_frame = work->frame;
                car_get_pos(racer->pos_car, &racer->pos_car_end);
                for (i = 0; i < work->player_num; i++) {
                    car_get_pos(i, &racer->player_end_pos[i]);
                }
                return;
            }
        }
    }

    /* Otherwise start a new racer record. */
    data->car_racer[car] = data->racer_count;
    racer = &data->racers[data->racer_count];
    data->racer_count++;
    racer->end_frame = work->frame;
    racer->start_frame = racer->end_frame;
    racer->car = car;
    racer->other_car = other;
    racer->kind = kind;
    if (kind == REPLAY_RACER_KIND_RANK) {
        racer->start_rank = rank - 1;
    } else {
        racer->start_rank = rank;
    }
    racer->rank = rank;
    /* Start positions: machine car_get_grid_pos(0) (used as a machine index) and the players' machines. */
    racer->pos_car = car_get_grid_pos(0);
    car_get_pos(racer->pos_car, &racer->pos_car_start);
    racer->pos_car_end = racer->pos_car_start;
    for (i = 0; i < work->player_num; i++) {
        car_get_pos(i, &racer->player_start_pos[i]);
        racer->player_end_pos[i] = racer->player_start_pos[i];
    }
}

/* Adds the REPLAY_RACER_KIND_FINISH records of the players' machines that finished (game.c, at the end of a
 * recorded race); nothing when no racer record was made. */
/* @orig main_rel 0x000F37F4 */
void replay_racer_add_finish(void) {
    s32 i;

    if (g_replay_pad_work.data->racer_count == 0) {
        return;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (i >= g_game_settings.racers) {
            continue;
        }
        if ((s8)car_get_player(i) == -1) {
            continue;
        }
        if (g_replay_pad_work.finished[i] != 0) {
            continue;
        }
        if (!(car_get_flags(i) & CAR_FLAG_FINISHED)) {
            continue;
        }
        replay_racer_add(&g_replay_pad_work, (u8)i, (u8)i, REPLAY_RACER_KIND_FINISH, car_get_course_rank(i));
    }
}

/* Sets up the playback at the start of the race (game.c / the title module, after the replay was read):
 * the players that have events (the first event of each recorded player is at the start of the list) get
 * their player number in Car.player. */
/* @orig main_rel 0x000F38C0 */
void replay_play_init(void) {
    ReplayEvent* events = g_replay_pad_work.data->events;
    ReplayEvent* event;
    s32 num;
    s32 i;
    s8 player;

    g_replay_pad_work.event_capacity = REPLAY_EVENT_NUM;
    g_replay_pad_work.event_limit = REPLAY_EVENT_LIMIT;
    mem_set_fast(g_replay_pad_work.recorded, 0, sizeof(g_replay_pad_work.recorded));
    num = (s8)car_get_num();
    if ((s8)car_get_num() > PAD_MAX_CONTROLLERS) {
        num = PAD_MAX_CONTROLLERS;
    }
    for (event = events; event < events + num; event++) {
        g_replay_pad_work.recorded[event->key & REPLAY_EVENT_PLAYER_MASK] = 1;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (g_replay_pad_work.recorded[i] != 0) {
            player = (s8)g_replay_pad_work.data->event_count;
            car_get(i)->player = player;
            g_replay_pad_work.data->event_count++;
        }
        g_replay_pad_work.repeat[i] = 0;
        g_replay_pad_work.control_flags[i] = 0;
    }
    g_replay_pad_work.data->event_count--;
    g_replay_pad_work.first_search = 0;
    g_replay_pad_work.desync = 0;
}

/* The per-frame event of a playback (game.c adds it with arg = &g_replay_pad_work): counts the frame in arg and
 * sets g_replay_pad_work.desync (the global itself, not arg) when the first machine is not where a racer record
 * starting this frame says. */
/* @orig main_rel 0x000F3AB0 */
void replay_play_update(void* arg) {
    ReplayPadWork* work = arg;
    ReplayRacerView views[REPLAY_RACER_VIEW_NUM];
    Vec pos;
    s32 count;
    s32 i;

    if (!(s_replay_flags & REPLAY_FLAG_ACTIVE) || !(s_replay_flags & REPLAY_FLAG_PLAY) ||
        (s_replay_flags & REPLAY_FLAG_PAUSE)) {
        return;
    }
    work->frame++;
    count = replay_racer_find_at((u16)work->frame, views);
    if (count > 0) {
        car_get_pos(0, &pos);
        for (i = 0; i < count; i++) {
            if (work->frame == views[i].start &&
                (pos.x != views[i].player_start_pos[0].x || pos.y != views[i].player_start_pos[0].y ||
                 pos.z != views[i].player_start_pos[0].z)) {
                g_replay_pad_work.desync = 1;
            }
        }
    }
}

/* Writes the recorded replay into a bit stream (header, machines, racer records, events) and hands it to
 * rep_memcard.c (main_rel 0x154CD0), which keeps a copy for saving. */
/* @orig main_rel 0x000F3BC0 */
void replay_save(void) {
    GameSettings settings;
    ReplayData* data;
    ReplayEntry* entry;
    ReplayRacer* racer;
    ReplayEvent* event;
    u8* buf;
    u32 pos;
    u32 machine_flags;
    u32 has_machine;
    u32 recorded_num;
    u32 count;
    u32 i;
    u32 j;

    screfc_disable();
    buf = s_replay_stream; /* port: g_boot_logo_image on the console, see s_replay_stream */
    mem_set_fast(buf, 0, REPLAY_STREAM_SIZE);
    pos = 0;
    game_get_settings(&settings);

    /* header */
    replay_bits_write(buf, &pos, (u8)OSGetTick(), 8, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, REPLAY_STREAM_VERSION, 7, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, (s16)stage_get_course(), 6, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, g_replay_pad_work.data->enemy_rand_seed, 32, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, g_replay_pad_work.data->rand_seed, 32, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, settings.racers, 5, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, g_race_setup.race_class, 3, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, settings.race_kind, 2, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, (settings.flags >> 17) & 1, 1, REPLAY_STREAM_SIZE);
    replay_bits_write(buf, &pos, settings.laps, 7, REPLAY_STREAM_SIZE);

    /* the machines; the players' custom machines with all their bytes */
    recorded_num = 0;
    for (i = 0; i < settings.racers; i++) {
        entry = &g_replay_pad_work.data->entries[i];
        replay_bits_write(buf, &pos, entry->recorded, 1, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, entry->machine, 6, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, entry->rank_racer, 5, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, entry->slider, 7, REPLAY_STREAM_SIZE);
        if (entry->recorded != 0) {
            replay_bits_write(buf, &pos, entry->color, 2, REPLAY_STREAM_SIZE);
            machine_flags = game_get_custom_machines()[i].flags;
            OSReport("%x %x %d\n", game_get_custom_machines()[i].flags, CUSTOM_MACHINE_FLAG_VALID, (s32)machine_flags);
            has_machine = machine_flags >> 31; /* CUSTOM_MACHINE_FLAG_VALID */
            replay_bits_write(buf, &pos, has_machine, 1, REPLAY_STREAM_SIZE);
            if (has_machine != 0) {
                /* the machine's bytes in the console's layout (port: converted from the native structure) */
                replay_bits_write_custom_machine(buf, &pos, &game_get_custom_machines()[i], REPLAY_STREAM_SIZE);
            }
            recorded_num++;
        }
    }
    count = (u8)recorded_num;
    for (j = 0; j < count; j++) {
        replay_bits_write(buf, &pos, g_replay_pad_work.ax_controls[j], 1, REPLAY_STREAM_SIZE);
    }
    for (j = 0; j < count; j++) {
        replay_bits_write(buf, &pos, g_replay_pad_work.control_mode[j] - 1, 2, REPLAY_STREAM_SIZE);
    }
    replay_bits_write(buf, &pos, g_replay_pad_work.frame_count, 20, REPLAY_STREAM_SIZE);

    /* the racer records */
    replay_bits_write(buf, &pos, g_replay_pad_work.data->racer_count, 8, REPLAY_STREAM_SIZE);
    for (i = 0; i < g_replay_pad_work.data->racer_count; i++) {
        racer = &g_replay_pad_work.data->racers[i];
        replay_bits_write(buf, &pos, racer->start_frame, 14, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->end_frame, 14, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->kind, 4, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->car, 5, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->other_car, 5, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->start_rank, 5, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->rank, 5, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, racer->pos_car, 5, REPLAY_STREAM_SIZE);
        for (j = 0; j < g_replay_pad_work.player_num; j++) {
            replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->player_start_pos[j].x);
            replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->player_start_pos[j].y);
            replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->player_start_pos[j].z);
            replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->player_end_pos[j].x);
            replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->player_end_pos[j].y);
            replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->player_end_pos[j].z);
        }
        replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->pos_car_start.x);
        replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->pos_car_start.y);
        replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->pos_car_start.z);
        replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->pos_car_end.x);
        replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->pos_car_end.y);
        replay_bits_write_f32(buf, &pos, REPLAY_STREAM_SIZE, racer->pos_car_end.z);
    }

    /* the events (event_count is the last one) */
    data = g_replay_pad_work.data;
    data->event_count = data->event_end;
    replay_bits_write(buf, &pos, g_replay_pad_work.data->event_count, 14, REPLAY_STREAM_SIZE);
    for (i = 0; i <= g_replay_pad_work.data->event_count; i++) {
        event = &g_replay_pad_work.data->events[i];
        replay_bits_write(buf, &pos, event->key, 8, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, event->strafe, 8, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, event->accel, 7, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, event->brake, 7, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, event->hold_frames, 8, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, event->steer, 8, REPLAY_STREAM_SIZE);
        replay_bits_write(buf, &pos, event->pitch, 8, REPLAY_STREAM_SIZE);
    }

    /* the size in bytes, rounded up to 32 */
    rep_memcard_set_replay(buf, (((pos + 7) >> 3) + 0x1F) & ~0x1Fu);
    screfc_enable();
}

/* Appends the low `bits` bits of value to the bit stream buf (most significant first; bit n of the stream is
 * bit n % 8 of byte n / 8, the bytes start cleared); stops at byte limit. */
/* @orig main_rel 0x000F43F0 */
void replay_bits_write(u8* buf, u32* bit_pos, u32 value, u32 bits, u32 limit) {
    u32 n;

    for (n = bits; n != 0; n--) {
        if ((*bit_pos >> 3) >= limit) {
            return;
        }
        if (value & (1u << (n - 1))) {
            buf[*bit_pos >> 3] |= (u8)(1 << (*bit_pos & 7));
        }
        (*bit_pos)++;
    }
}

/* Appends the 32 bits of a float to the bit stream. */
/* @orig main_rel 0x000F444C */
void replay_bits_write_f32(u8* buf, u32* bit_pos, u32 limit, f32 value) {
    u32 bits;

    mem_copy_fast(&bits, &value, sizeof(bits));
    replay_bits_write(buf, bit_pos, bits, 32, limit); /* inlined in the original */
}

/* Reads `bits` bits of the bit stream buf (most significant first, see replay_bits_write). */
/* @orig main_rel 0x000F453C */
u32 replay_bits_read(const u8* buf, u32* bit_pos, u32 bits) {
    u32 value = 0;
    u32 n;

    for (n = bits; n != 0; n--) {
        if (buf[*bit_pos >> 3] & (1 << (*bit_pos & 7))) {
            value |= 1u << (n - 1);
        }
        (*bit_pos)++;
    }
    return value;
}

/* port: the custom machines in the replay stream.
 *
 * The console writes the 0x81C0 bytes of its CustomMachine into the stream, i.e. the structure in the
 * console's big-endian layout; everything else in the stream is byte-order independent (bit fields, floats as
 * their 32 bits). So that a replay is the same bytes on every host and the console's format, the port writes
 * and reads the machine in that layout too, converting the multi-byte fields (CustomMachine.flags, the
 * CustomEmblem fields part, flags, rot, fade_scale, fade_offset, eye, at, half_width, half_height). The other
 * bytes (u8 fields, the emblem images, which are big-endian GX texels in memory as on the console, the colours,
 * the unknown fields) are copied as they are. Native -> stream -> native is exact; of a console-made stream
 * only unknown multi-byte fields (none is read) would stay in the console's byte order. */

/* The machine as it is in the stream (one machine at a time: the replay code runs on the game thread). */
static u8 s_replay_machine_bytes[sizeof(CustomMachine)];

/* Writes value at p as two big-endian bytes (the console's order of a replay's custom machine bytes). */
static inline void replay_put_be16(u8* p, u16 value) {
    p[0] = (u8)(value >> 8);
    p[1] = (u8)value;
}

/* Writes value at p as four big-endian bytes (the console's order of a replay's custom machine bytes). */
static inline void replay_put_be32(u8* p, u32 value) {
    p[0] = (u8)(value >> 24);
    p[1] = (u8)(value >> 16);
    p[2] = (u8)(value >> 8);
    p[3] = (u8)value;
}

/* Writes the float value at p as four big-endian bytes (replay_custom_emblem_to_stream). */
static inline void replay_put_be_f32(u8* p, f32 value) {
    u32 bits;

    /* Copy the float bits so they can be written as a u32. */
    memcpy(&bits, &value, sizeof(bits));
    replay_put_be32(p, bits);
}

/* The multi-byte fields of a CustomEmblem into its stream bytes p (at the console's offsets; the other bytes are
 * already there). */
static void replay_custom_emblem_to_stream(const CustomEmblem* emblem, u8* p) {
    replay_put_be16(&p[0x00], (u16)emblem->part);
    replay_put_be32(&p[0x04], emblem->flags);
    replay_put_be16(&p[0x08], (u16)emblem->rot.x);
    replay_put_be16(&p[0x0A], (u16)emblem->rot.y);
    replay_put_be16(&p[0x0C], (u16)emblem->rot.z);
    replay_put_be_f32(&p[0x10], emblem->fade_scale);
    replay_put_be_f32(&p[0x14], emblem->fade_offset);
    replay_put_be_f32(&p[0x28], emblem->eye.x);
    replay_put_be_f32(&p[0x2C], emblem->eye.y);
    replay_put_be_f32(&p[0x30], emblem->eye.z);
    replay_put_be_f32(&p[0x34], emblem->at.x);
    replay_put_be_f32(&p[0x38], emblem->at.y);
    replay_put_be_f32(&p[0x3C], emblem->at.z);
    replay_put_be_f32(&p[0x40], emblem->half_width);
    replay_put_be_f32(&p[0x44], emblem->half_height);
}

/* The multi-byte fields of a CustomEmblem from its stream bytes p (the other bytes are already copied). */
static void replay_custom_emblem_from_stream(CustomEmblem* emblem, const u8* p) {
    emblem->part = read_be_s16(&p[0x00]);
    emblem->flags = read_be_u32(&p[0x04]);
    emblem->rot.x = read_be_s16(&p[0x08]);
    emblem->rot.y = read_be_s16(&p[0x0A]);
    emblem->rot.z = read_be_s16(&p[0x0C]);
    emblem->fade_scale = read_be_f32(&p[0x10]);
    emblem->fade_offset = read_be_f32(&p[0x14]);
    emblem->eye.x = read_be_f32(&p[0x28]);
    emblem->eye.y = read_be_f32(&p[0x2C]);
    emblem->eye.z = read_be_f32(&p[0x30]);
    emblem->at.x = read_be_f32(&p[0x34]);
    emblem->at.y = read_be_f32(&p[0x38]);
    emblem->at.z = read_be_f32(&p[0x3C]);
    emblem->half_width = read_be_f32(&p[0x40]);
    emblem->half_height = read_be_f32(&p[0x44]);
}

_Static_assert(offsetof(CustomMachine, emblems) == 0x20, "CustomMachine.emblems");
_Static_assert(sizeof(CustomEmblem) == 0x2060, "CustomEmblem");
_Static_assert(offsetof(CustomEmblem, flags) == 0x04 && offsetof(CustomEmblem, rot) == 0x08 &&
                   offsetof(CustomEmblem, fade_scale) == 0x10 && offsetof(CustomEmblem, fade_offset) == 0x14 &&
                   offsetof(CustomEmblem, eye) == 0x28 && offsetof(CustomEmblem, at) == 0x34 &&
                   offsetof(CustomEmblem, half_width) == 0x40 && offsetof(CustomEmblem, half_height) == 0x44 &&
                   offsetof(CustomEmblem, image) == 0x60,
               "CustomEmblem layout");

/* Writes the custom machine `machine` into the bit stream buf as the console does (its bytes in the console's
 * layout, 8 bits each; see above). */
void replay_bits_write_custom_machine(u8* buf, u32* bit_pos, const CustomMachine* machine, u32 limit) {
    u8* emblems = &s_replay_machine_bytes[offsetof(CustomMachine, emblems)];
    u32 i;

    memcpy(s_replay_machine_bytes, machine, sizeof(CustomMachine));
    replay_put_be32(&s_replay_machine_bytes[0x00], machine->flags);
    for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
        replay_custom_emblem_to_stream(&machine->emblems[i], &emblems[i * sizeof(CustomEmblem)]);
    }
    for (i = 0; i < sizeof(CustomMachine); i++) {
        replay_bits_write(buf, bit_pos, s_replay_machine_bytes[i], 8, limit);
    }
}

/* Reads a custom machine written by replay_bits_write_custom_machine (or by the console) from the bit stream
 * buf into *machine. */
void replay_bits_read_custom_machine(const u8* buf, u32* bit_pos, CustomMachine* machine) {
    const u8* emblems = &s_replay_machine_bytes[offsetof(CustomMachine, emblems)];
    u32 i;

    for (i = 0; i < sizeof(CustomMachine); i++) {
        s_replay_machine_bytes[i] = (u8)replay_bits_read(buf, bit_pos, 8);
    }
    memcpy(machine, s_replay_machine_bytes, sizeof(CustomMachine));
    machine->flags = read_be_u32(&s_replay_machine_bytes[0x00]);
    for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
        replay_custom_emblem_from_stream(&machine->emblems[i], &emblems[i * sizeof(CustomEmblem)]);
    }
}

/* The frame of the recording / playback (ReplayPadWork.frame). */
/* @orig main_rel 0x000F4594 */
u32 replay_get_frame(void) { return g_replay_pad_work.frame; }

/* The length of the replay in frames (ReplayPadWork.frame_count). */
/* @orig main_rel 0x000F45A4 */
u32 replay_get_frame_count(void) { return g_replay_pad_work.frame_count; }

/* 1 until the recording filled the event list / the playback played all events. */
/* @orig main_rel 0x000F45B4 */
u8 replay_is_not_ended(void) { return !(s_replay_flags & REPLAY_FLAG_END); }

/* Copies the racer records that span frame into out (at most REPLAY_RACER_VIEW_NUM; later ones overwrite the
 * last entry) and returns their number. */
/* @orig main_rel 0x000F45CC */
s32 replay_racer_find_at(u16 frame, ReplayRacerView* out) {
    ReplayRacerView* view;
    ReplayRacer* racer;
    s32 count;
    s32 i;
    s32 k;

    if (frame > REPLAY_FRAME_MAX) {
        return 0;
    }
    count = 0;
    racer = g_replay_pad_work.data->racers;
    for (i = 0; i < g_replay_pad_work.data->racer_count; i++, racer++) {
        if (frame < racer->start_frame || frame > racer->end_frame) {
            continue;
        }
        if (count >= REPLAY_RACER_VIEW_NUM) {
            count = REPLAY_RACER_VIEW_NUM - 1;
        }
        view = &out[count];
        count++;
        view->start = racer->start_frame;
        view->end = racer->end_frame;
        view->kind = racer->kind;
        view->car = racer->car;
        view->start_rank = racer->start_rank;
        view->rank = racer->rank;
        view->pos_car = racer->pos_car;
        for (k = 0; k < 4; k++) {
            view->player_start_pos[k] = racer->player_start_pos[k];
            view->player_end_pos[k] = racer->player_end_pos[k];
        }
        view->pos_car_start = racer->pos_car_start;
        view->pos_car_end = racer->pos_car_end;
    }
    return count;
}

/* Sets the last event of a replay that was read (operation.c, replay_mode.c). */
/* @orig main_rel 0x000F4794 */
void replay_set_event_end(u16 event_end) { s_replay_event_end = event_end; }

/* Sets the tick replay_get_tick returns during the playback (from the replay header). */
/* @orig main_rel 0x000F47A0 */
void replay_set_tick(u32 tick) { s_replay_tick = tick; }

/* OSGetTick for random seeds that a replay must reproduce: while recording the value is kept (and saved in
 * the replay header), during the playback the kept value is returned. */
/* @orig main_rel 0x000F47AC */
u32 replay_get_tick(void) {
    u32 tick = OSGetTick();

    if (s_replay_flags & REPLAY_FLAG_ACTIVE) {
        if (s_replay_flags & REPLAY_FLAG_RECORD) {
            s_replay_tick = tick;
        } else if (s_replay_flags & REPLAY_FLAG_PLAY) {
            tick = s_replay_tick;
        }
    }
    return tick;
}

/* Reads the summary of a saved replay for the memory card menus: the course, the number of machines and of
 * recorded players, the mode (2 bits) and difficulty (3 bits) of the header, and per recorded player its
 * machine, whether it holds a custom machine and then the first three part ids of that machine (3 bytes per
 * player in parts). The replay's tick, version and other fields are skipped. */
/* @orig main_rel 0x000F4810 */
void replay_read_summary(const void* data, u8* course, u8* machine, u8* recorded_num, u8* mode, u8* difficulty,
                         u8* racer_num, u8* custom, u8* parts) {
    CustomMachine custom_machine;
    const u8* buf = data;
    u32 pos;
    s32 i;
    u8 version;
    u8 recorded;
    u8 machine_id;
    u8 count;

    /* the original inlines replay_bits_read; the skipped fields are not read at all */
    pos = 0;
    replay_bits_read(buf, &pos, 8); /* tick */
    version = (u8)replay_bits_read(buf, &pos, 7);
    *course = (u8)replay_bits_read(buf, &pos, 6);
    replay_bits_read(buf, &pos, 32); /* ReplayData.enemy_rand_seed */
    replay_bits_read(buf, &pos, 32); /* random seed */
    *racer_num = (u8)replay_bits_read(buf, &pos, 5);
    *difficulty = (u8)replay_bits_read(buf, &pos, 3);
    *mode = (u8)replay_bits_read(buf, &pos, 2);
    replay_bits_read(buf, &pos, 1);
    replay_bits_read(buf, &pos, 7);

    count = 0;
    for (i = 0; i < *racer_num; i++) {
        recorded = (u8)replay_bits_read(buf, &pos, 1);
        machine_id = (u8)replay_bits_read(buf, &pos, 6);
        if (version >= 3) {
            replay_bits_read(buf, &pos, 5);
        }
        if (version >= 2) {
            replay_bits_read(buf, &pos, 7);
        }
        if (recorded == 0) {
            continue;
        }
        *machine = machine_id;
        replay_bits_read(buf, &pos, 2); /* colour */
        if (version < 2) {
            replay_bits_read(buf, &pos, 7);
        }
        *custom = (u8)replay_bits_read(buf, &pos, 1);
        if (*custom != 0) {
            replay_bits_read_custom_machine(buf, &pos, &custom_machine);
            parts[0] = custom_machine.parts[0].part_id;
            parts[1] = custom_machine.parts[1].part_id;
            parts[2] = custom_machine.parts[2].part_id;
        }
        parts += 3;
        count++;
        custom++;
        machine++;
    }
    *recorded_num = count;
}
