/* sound.h - sound.c of main.rel: the game's sound front end. Starts and stops the audio libraries
 * (AI, AR/ARQ, AX, AXART, MIX), the Sega sound driver (sasnd, main.dol) and the CRI ADX middleware;
 * plays the music (.adx streams on two ADXT players, with fades and the final-lap switch), loads
 * the sound effect packs of each mode ("/snd/normal_se/PACKn.bin") and turns race events into
 * sasnd messages (machine noises, collisions, boost, brakes, ...).
 *
 * Messages to the driver (sasnd_queue_put): 0xA909xx00 race effects, 0xA8000000 |
 * sequence << 8 starts a sequence, 0xA0xxxxxx part commands (sound_driver_command), 0xA5xx/0xA6xx
 * SE slot commands (sound_se_send). */
/* Subsystem document: docs/game/sound.md */
#ifndef FZGX_MAIN_SOUND_H
#define FZGX_MAIN_SOUND_H

#include "game.h"
#include "cri/cri_adxt.h"
#include "main/car.h"

/* ---- music streams ---------------------------------------------------------------------------- */

/* Work area size of one ADXT player (stereo, as the game creates them). */
#define SOUND_ADXT_WORK_SIZE 0x4A248
/* The ADXT players: 0 plays the music, 1 a second stream (the final-lap music, which is prepared
 * paused and started at a sequence marker, and cross-fades). */
#define SOUND_STREAM_NUM 2

/* g_sound_streams points at this block (allocated by sound_init from the resident heap). */
typedef struct SoundStreams {
    /* 0x00000 */ ADXT adxt[SOUND_STREAM_NUM];
    /* 0x00008 */ u32 unk_08;
    /* 0x0000C */ u32 unk_0C;
    /* 0x00010 */ u8 work[SOUND_STREAM_NUM][SOUND_ADXT_WORK_SIZE]; /* ADXT_Create work areas */
    /* 0x944A0 */ u8 ahx_work[0x3000]; /* AHX work area of player 1 (ADXT_AttachAHX: the interview and winning
                                         modules play the pilots' voices on it) */
} SoundStreams; /* size = 0x974A0 (console) */

/* A handle value the music functions treat like NULL (never produced by ADXT_Create). */
#define SOUND_ADXT_INVALID ((ADXT)(uintptr_t)-1)

/* Entries of the music tables (s_sound_bgm_files, s_sound_bgm_volumes). */
#define SOUND_BGM_NUM 97
/* Music ids used directly by the code. */
#define SOUND_BGM_SECRET_BB 0x2B      /* "secret_bb.adx" (g_sel_bgm_alt_b) */
#define SOUND_BGM_SECRET_MC 0x2C      /* "secret_mc.adx" (g_sel_bgm_alt_a, g_sound_course_bgm_alt) */
#define SOUND_BGM_CAPTAIN_FALCON 0x42 /* "char_bgm/captainfalcon_t.adx": pilots without a theme */
#define SOUND_BGM_NONE 0xFF

/* s_sound_bgm_flags */
#define SOUND_BGM_FADE_IN_0 0x01  /* stream 0 fades up to s_sound_bgm_volume[0] */
#define SOUND_BGM_FADE_IN_1 0x02  /* stream 1 fades up to s_sound_bgm_volume[1] */
#define SOUND_BGM_FADE_OUT_0 0x04 /* stream 0 fades down to -40 dB, then stops */
#define SOUND_BGM_FADE_OUT_1 0x08 /* stream 1 fades down to -40 dB, then stops */
#define SOUND_SE_FADE_OUT 0x20    /* the driver parts / SE slots fade out (sound_fade_update) */
#define SOUND_SE_FADE_KEEP_0 0x80 /* ... except part 0 */

/* Music volumes are in 0.1 dB (ADXT_SetOutVol); a fade ends at this volume. */
#define SOUND_BGM_FADE_FLOOR (-400)

/* ---- race sounds ------------------------------------------------------------------------------ */

/* Players with their own engine sound / SE slot. */
#define SOUND_PLAYER_NUM 4
/* Machines of a race (per-machine sound timers). */
#define SOUND_CAR_NUM 30

/* SoundPlayer.flags */
#define SOUND_PLAYER_PITCH_NOW 0x01 /* sound_car_doppler takes the new pitch also while the machine moves
                                       away from the camera (set by camera.c) */
#define SOUND_PLAYER_ENGINE_GLIDE 0x02 /* camera.c: engine follows the engine value by 4 per step (set when the
                                          player's machine changes) */
#define SOUND_PLAYER_SPEED_SE 0x04     /* camera.c: SE 0xA90A0700 of a fast machine was played (cleared again
                                          the next frame) */
#define SOUND_PLAYER_SLOT6_ON 0x08  /* SE slot 6 plays (sound_car_slot_update) */
#define SOUND_PLAYER_SLOT7_ON 0x10  /* SE slot 7 plays (sound_car_slot_update) */

/* The sound state of one player's machine (g_sound_players; camera.c and game.c also use it). */
typedef struct SoundPlayer {
    /* 0x00 */ u8 flags;  /* SOUND_PLAYER_* */
    /* 0x01 */ u8 car;    /* machine index of the player, 0xFF: none */
    /* 0x02 */ u8 volume; /* level of the player's SE slot (0..0x7F; 0: silent) */
    /* 0x03 */ u8 slot7_key; /* key of SE slot 7 (0xA600): follows 127 * g_sound_car_level[car] by 1 per frame
                             (0..0x7F, sound_car_slot_update) */
    /* 0x04 */ s8 pan;    /* stereo position of the machine (control 0xB02A, sound_player_se_play) */
    /* 0x05 */ u8 depth;  /* how far the machine is behind the camera (-0x40..0x3F, sound_car_position; written by
                             camera.c, not read) */
    /* 0x06 */ u8 engine; /* engine value of the machine (camera.c: throttle level scaled to 1..127), stepped by 4
                             towards the new value while SOUND_PLAYER_ENGINE_GLIDE is set */
    /* 0x07 */ u8 pad_07;
    /* 0x08 */ u16 sound_kind; /* engine sound kind: value of SE command 0xA500 (game.c: by the machine's mass for
                                  the players, from s_game_sound_kinds for the other controllers; camera.c: 1..3
                                  for other machines; in the cockpit view camera.c sends 8 instead, without
                                  storing it) */
    /* 0x0A */ u8 car_volume;  /* the volume sound_car_position gives the machine (camera.c; scaled for an extra
                                  slot); value of control 0xB007 while it is in a pit area (sound_race_input_update) */
    /* 0x0B */ u8 pad_0B;
    /* 0x0C */ f32 cam_dist_sq; /* squared distance of the machine from the camera eye (camera.c; not read) */
    /* 0x10 */ f32 pitch; /* Doppler pitch of the engine in semitones (-3..32, sound_car_doppler) */
} SoundPlayer; /* size = 0x14 */

/* Number of entries of g_sound_ahx_files. */
#define SOUND_AHX_FILE_NUM 947

/* ---- globals ---------------------------------------------------------------------------------- */

/* g_sound_bgm_flags (g_sound_bgm_flags): SOUND_BGM_* / SOUND_SE_* fades in progress. The modules set
 * the bits themselves and then call sound_fade_start for the speeds; sound_fade_update clears them
 * when a fade ends. */
extern u32 g_sound_bgm_flags;
/* g_sound_race_active (g_sound_race_active): 1 between sound_open and sound_close (the SE pack of the
 * mode is loaded); the driver part / SE slot commands are only sent while it is set. */
extern u8 g_sound_race_active;
/* g_sound_streams (g_sound_streams): the music players; NULL before sound_init / after
 * sound_quit. Many modules play music on g_sound_streams->adxt[0]. */
extern SoundStreams* g_sound_streams;
/* g_sound_players (g_sound_players, 0x50 bytes) */
extern SoundPlayer g_sound_players[SOUND_PLAYER_NUM];
/* g_sound_countdown_screen_se_played: the countdown's screens played their tilt sound (bg_compo_update plays it
 * only while this is 0, then sets it); cleared by sound_open / sound_race_reset. */
extern u8 g_sound_countdown_screen_se_played;
/* g_sound_race_flags (g_sound_race_flags): bit 0x20 while the final-lap music waits for its sequence
 * marker (sound_bgm_prepare_final_lap); game.c and the story module also use it. */
extern u32 g_sound_race_flags;
/* g_sound_pilot_seq_started (g_sound_pilot_seq_started): set by sound_pilot_seq_start, cleared by
 * live_camera.c. */
extern u8 g_sound_pilot_seq_started;
/* g_sound_race_se_on: the race effects play: set by sound_open / sound_race_reset / sound_race_se_resume, cleared
 * by sound_race_se_stop and the SE fade-out; camera.c's machine sounds wait while it is 0. */
extern u8 g_sound_race_se_on;
/* g_sound_player_count (g_sound_player_count): entries of g_sound_players in use (camera.c sets it). */
extern s8 g_sound_player_count;
/* g_sound_player_flags (g_sound_player_flags): per player, the flags (Car.flags, the CAR_FLAG bits) its
 * machine had the frame before (camera.c stores them); CAR_FLAG_NO_INPUT cleared by sound_race_se_resume,
 * CAR_FLAG_STARTED suppresses sound_car_flag_se. */
extern u32 g_sound_player_flags[SOUND_PLAYER_NUM];
/* g_sound_goal_bgm_pending, g_sound_retire_bgm_pending: set to 1 by sound_race_reset; game.c plays the goal music
 * once the followed player has finished (and clears the first), the retire music when the race is lost by a
 * retirement (and clears the second). */
extern u8 g_sound_goal_bgm_pending;
extern u8 g_sound_retire_bgm_pending;
/* g_sound_bgm_locked (g_sound_bgm_locked): while set the music functions do nothing (game.c reads it;
 * no code found so far sets it). */
extern u8 g_sound_bgm_locked;
/* Written by sound.c but never read by the code of the game (g_sound_countdown and g_sound_delayed_se_frames
 * are read by sound.c only); external so that they are kept like the original. */
extern u32 g_sound_unk_6EA98;
extern s16 g_sound_unk_6EAB8;
extern u8 g_sound_unk_6EAC5;
/* g_sound_countdown (0x6F238): the start countdown value sound_race_countdown announced last (cleared by
 * sound_open). */
extern u8 g_sound_countdown;
extern u8 g_sound_unk_6F314;
extern u8 g_sound_unk_6F315;
/* g_sound_delayed_se_frames: frames since bit 0x1 of g_sound_race_flags was set (sound_race_delayed_se_update). */
extern s16 g_sound_delayed_se_frames;
/* g_sound_car_level (g_sound_car_level): a level 0..1 per machine, written by effect_car.c (main_rel
 * 0x6AF70); sound_car_slot_update fades SE slot 7 of the player to 127 times it. */
extern f32 g_sound_car_level[SOUND_CAR_NUM];
/* g_sound_course_bgm_alt (g_sound_course_bgm_alt): set by the sel module; sound_bgm_play_course then
 * plays SOUND_BGM_SECRET_MC like g_sel_bgm_alt_a. */
extern u8 g_sound_course_bgm_alt;
/* g_sel_map_full (g_sel_map_full, after g_sound_course_bgm_alt; only the sel module uses it, the unit
 * the address belongs to is a guess): with RACE_SETUP_FLAG_AX the sel module's machine map shows all
 * machines (6 rows) when it is non-zero, else the 2-row map; the machine menu toggles it. */
extern s16 g_sel_map_full;
/* g_sound_ahx_files (.data 0x32FD0): the voice files "snd/ahx/<pilot>_<n>.ahx". No code of the
 * game references the table. */
extern const char* g_sound_ahx_files[SOUND_AHX_FILE_NUM];

/* port: transitional alias for code written before sound.c was decompiled (the title module reads
 * `*g_sound_music.current`, the music player); new code uses g_sound_streams->adxt[0]. */
typedef struct SoundMusicAlias {
    ADXT* current;
} SoundMusicAlias;
#define g_sound_music ((SoundMusicAlias){g_sound_streams->adxt})

/* ---- functions (part 1: main_rel 0x9FE74-0xA3650) ------------------------------------------- */

void* sound_fx_alloc(u32 size);
void sound_fx_free(void* ptr);
void sound_adx_error(void* obj, char* msg);
void sound_sasnd_error(s32 error, u32 info);
void sound_ax_frame(void);
void sound_aram_init(void);
void sound_init(void);
void sound_update(void);
void sound_quit(void);
void sound_sasnd_command(s32 part, s32 value);
void sound_restart(void);
void sound_open(void);
void sound_race_update(void);
void sound_close(void);
void sound_race_se_stop(void);
void sound_race_se_resume(void);
void sound_se_pack_load(void);
void sound_se_pack_unload(void);
void sound_race_reset(void);
void sound_title_open(void);
void sound_title_update(void);
void sound_title_close(void);
void sound_bgm_play(ADXT adxt, u8 bgm);
void sound_bgm_change(ADXT adxt, u8 bgm);
void sound_bgm_play_pilot(u8 machine);
void sound_pilot_seq_start(u8 machine);
void sound_bgm_play_course(u8 course);
void sound_bgm_prepare_final_lap(u8 course);
void sound_bgm_final_lap_update(void);
void sound_fade_update(void);
void sound_fade_start(u32 mask, s32 frames);
void sound_se_play(u32 msg);
void sound_se_play_unmuted(u32 msg);
void sound_se_send(u32 slot, u32 command, u32 value);
void sound_driver_command(s32 part, u32 command, s32 value);
void sound_car_machine_se(s32 car, s32 alt);
void sound_car_hit(s32 car, f32 force);
void sound_race_input_update(void);
void sound_car_scrape(s32 car, f32 force);
void sound_car_flag_se(s32 car);

/* ---- functions (part 2: main_rel 0xA3654-0xA5A9C) ------------------------------------------- */

void sound_car_state_se(s32 car, s32 player);
void sound_race_landing_update(void);
void sound_player_se_play(s32 player, u32 msg);
void sound_car_event_se(s32 car, s32 kind);
u8 sound_car_position(s32 car, s8* pan, s8* depth, u8* level);
void sound_car_slot_update(s32 car, u32 car_flags, u32 player, u8 level);
void sound_car_doppler(s32 player, u8 engine, u8 camera, s8* coarse, s8* fine);
void sound_car_course_se(s32 car, s32 player, CarCourse* course);
void sound_car_goal_state(s32 car, u8 state);
void sound_race_se_stop_loops(void);
void sound_race_countdown(u8 count);
void sound_pilot_voice_select(s32 machine);
void sound_pilot_voice_point(s32 machine);
void sound_sel_voice(s16 index);
void sound_rank_voice(u8 rank);
void sound_number_voice(u8 number);
void sound_slider_set(u8 value, s16 player);
void sound_slider_update(u8 value, s16 player);
/* port: byte `index` of the slider table (tests). */
u8 sound_slider_get(s16 index);
void sound_machine_cheer(s32 car);
void sound_race_delayed_se_update(void);
void sound_race_update_empty(void);
void sound_se_play_at(u32 msg, const Vec* pos);
u8 sound_get_seq_marker(void);
void sound_set_seq_marker(u8 value);
void sound_dvd_error_pause(void);
void sound_dvd_error_resume(void);

#endif
