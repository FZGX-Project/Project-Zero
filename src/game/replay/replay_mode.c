/* replay_mode.c - the replay read from the replay buffer (.text 0x0-0xA3F) and the "menu" and "wait" scenes
 * (.text 0xBCC-0xFAB) of the replay module (fze.replay.rel); see replay/replay_mode.h and replay/_prolog.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "replay/replay_mode.h"
#include "replay/_prolog.h"
#include "dol/main.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/ranking.h"
#include "main/replay.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/rep_memcard.h"
/* clang-format on */

/* Racers a replay header can describe (a 5-bit count). */
#define REPLAY_MODE_RACER_MAX 32
/* Constant arguments of the race set-up (game_setup_race: a2 goes to GameSettings 0x1404, a4 to
 * GameSettings.next_mode); the title module's replay races pass the same values. */
#define REPLAY_MODE_RACE_ARG2 1
#define REPLAY_MODE_RACE_ARG4 10
/* Kind of race given to game_set_race_kind (6: a replay, as the title module's replay races). */
#define REPLAY_MODE_RACE_KIND 6
/* GameSettings flags of the replay race (game_add_extra_flags sets, game_remove_extra_flags clears): the catch-up
 * (GAME_SETTINGS_FLAG_HANDICAP; the sel module sets it from RaceSetup.vs_handicap_on) follows a bit of the replay
 * header, GAME_SETTINGS_FLAG_REPLAY is always set for a replay. */
#define REPLAY_MODE_GAME_FLAG_CATCH_UP 0x20000
#define REPLAY_MODE_GAME_FLAG_REPLAY 0x800000

/* Events of the scene list (the console allocates 0x173C bytes, EVENT_LIST_SIZE(0x80) in its layout). */
#define REPLAY_MODE_EVENT_NUM 0x80
/* Frames of the fade-in when the menu starts and of the fade-out when it is left. */
#define REPLAY_MODE_FADE_IN_FRAMES 30
#define REPLAY_MODE_FADE_OUT_FRAMES 15
/* Frames of the "wait" scene before the next scene starts. */
#define REPLAY_MODE_WAIT_FRAMES 3
/* Languages of s_help_texts (g_language 0 English ... 5 Japanese). */
#define REPLAY_MODE_LANG_NUM 6
/* The menu's title image in BITMAP_CTGR_REP (bmp_rep.tpl). */
#define REPLAY_MODE_BMP_TITLE BITMAP_ID(BITMAP_CTGR_REP, 4)
/* Bitmap heap / pool the menu creates for its images (bitmap_heap_create, bitmap_pool_open). */
#define REPLAY_MODE_BITMAP_HEAP 2
#define REPLAY_MODE_BITMAP_POOL 2
/* Model archive of g_game_extra_gma the menu loads (game_load_extra_gma / game_free_extra_gma). */
#define REPLAY_MODE_EXTRA_GMA 1
/* Music of the menu (sound_bgm_play). */
#define REPLAY_MODE_BGM 0x2E
/* Bytes of the console's scratch area the picked replay is copied to (main.dol 0x80095EC0: the start-up logo
 * image and the data behind it; replay_save's limit REPLAY_STREAM_SIZE in main.rel replay.c). */
#define REPLAY_MODE_STREAM_SIZE 0x8C000

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* s_file_name: the file name of the allocations. */
static const char s_file_name[] = "replay_mode.c";

/* s_help_texts (s_help_texts; strings lbl_13_data_58, _74, _78): the help line of the menu per
 * g_language. "\x83\xAD" and "\x83\xB5" are button glyphs of the game's font; German, French, Spanish
 * and Italian share an empty string. */
static const char* s_help_texts[REPLAY_MODE_LANG_NUM] = {
    "Use \x83\xAD or \x83\xB5 to choose. ",
    "",
    "",
    "",
    "",
    /* "<button> or <button> to choose an item." */
    ("\x83\xAD\x82\xA9\x83\xB5\x82\xC5\x8D\x80\x96\xDA\x82\xF0\x91I\x82\xF1"
     "\x82\xC5\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81\x42"),
};

/* port: the picked replay (replay_menu_exit copies it here). On the console it is copied to main.dol's scratch
 * area at the start-up logo image (g_boot_logo_image, free after the start-up); the port's g_boot_logo_image is
 * only the logo read from main.dol (0x25800 bytes, read-only), so the module has a buffer of the console's size. */
static _Alignas(32) u8 s_replay_stream[REPLAY_MODE_STREAM_SIZE];

/* s_replay_buf (.bss 0x0): the replay being read; replay_read_header points it at the picked replay
 * (s_replay_stream) and reads the header, replay_read_racers reads on from there. */
static const u8* s_replay_buf;
/* s_bit_pos (.bss 0x4): read position in s_replay_buf, in bits. The dtk object is 0x34 bytes:
 * s_machines follows it (addressed only from the module's .bss base). */
static u32 s_bit_pos;
/* s_machines (.bss 0x8): the machines of the recorded racers, for game_set_players_from_records.
 * port: 4 entries (PAD_MAX_CONTROLLERS) on the console, followed by _prolog.c's variables (.bss 0x38);
 * replay_read_header fills the 'A' names of the entry with the racer's number instead of the recorded racer's,
 * so the array holds every racer a header can describe to keep that write inside it. */
static GameRacerMachine s_machines[REPLAY_MODE_RACER_MAX];

/* s_events (.bss 0x44, behind g_replay_next_submode, see replay/_prolog.h): the event list of the "menu"
 * scene; allocated by replay_menu_init, freed by the "wait" scene that follows it. */
static EventList* s_events;
/* s_exit_timer (.bss 0x48): REPLAY_MODE_FADE_OUT_FRAMES while the menu runs; after a replay was picked it
 * counts the frames of the fade-out down to 0, then the replay is watched. */
static s8 s_exit_timer;
/* g_replay_copied: result of copying the picked replay into the replay buffer (rep_memcard_take_replay,
 * 1: copied); nothing reads it (declared in replay/replay_mode.h). */
s32 g_replay_copied;
/* s_wait_timer: frames left in the "wait" scene. */
static s32 s_wait_timer;

/* ---------------------------------------------------------------------------------------------- */
/* Reading the replay                                                                             */
/* ---------------------------------------------------------------------------------------------- */

/* A 32-bit value of the replay stream as the float it holds. */
static inline f32 replay_mode_bits_to_f32(u32 bits) {
    f32 value;

    mem_copy_fast(&value, &bits, sizeof(value));
    return value;
}

/* Reads the header of the replay copied into the replay buffer (version, course, random seed, laps,
 * racers with the custom machines it holds; newer versions add fields) and sets up the race that plays
 * it back. Called by the "wait" scene before the "watch" scene. */
/* @orig replay 0x00000000 */
void replay_read_header(void) {
    /* port: 4 entries each on the console (indexed by the recorded racer's number); sized for every racer
     * a header can describe so that a replay with more recorded racers does not overrun the stack. */
    u8 colors[REPLAY_MODE_RACER_MAX];
    u8 machine_ids[REPLAY_MODE_RACER_MAX];
    CarRacerEntry* entry;
    u32 course;
    u32 count;
    u32 i;
    u8 version;
    u8 catch_up;
    u8 laps;
    u8 recorded;
    u8 k;
    s32 n;

    s_replay_buf = s_replay_stream; /* port: g_boot_logo_image on the console, see s_replay_stream */
    s_bit_pos = 0;
    replay_bits_read(s_replay_buf, &s_bit_pos, 8);
    version = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
    course = replay_bits_read(s_replay_buf, &s_bit_pos, 6);
    replay_set_tick(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
    g_rand_seed = replay_bits_read(s_replay_buf, &s_bit_pos, 32);
    count = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
    g_race_setup.race_class = (s16)replay_bits_read(s_replay_buf, &s_bit_pos, 3);
    replay_bits_read(s_replay_buf, &s_bit_pos, 2);
    catch_up = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 1);
    laps = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);

    entry = g_car_racer_entries;
    recorded = 0;
    for (i = 0; i < count; i++, entry++) {
        entry->recorded = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 1);
        entry->machine = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 6);
        if (version >= 3) {
            entry->grid_racer = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        }
        if (version >= 2) {
            entry->slider = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
        }
        if (entry->recorded != 0) {
            entry->color = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 2);
            if (version < 2) {
                entry->slider = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
            }
            k = recorded;
            machine_ids[k] = entry->machine;
            colors[k] = entry->color;
            if ((u8)replay_bits_read(s_replay_buf, &s_bit_pos, 1) != 0) {
                /* port: only players (racers 0..3) have custom machines; for a damaged replay that gives
                 * one to racer 4 or later the original writes past the four custom machines, natively it
                 * is read into a scratch machine */
                static CustomMachine s_scratch_custom;
                CustomMachine* custom =
                    i < GAME_CUSTOM_MACHINE_NUM ? &game_get_custom_machines()[i] : &s_scratch_custom;

                /* the replay holds the racer's custom machine: its bytes in the console's layout (port:
                 * converted into the native structure by replay_bits_read_custom_machine) */
                replay_bits_read_custom_machine(s_replay_buf, &s_bit_pos, custom);
                mem_copy_fast(&s_machines[k], &custom->racer, sizeof(GameRacerMachine));
                sel_set_custom_machines(game_get_custom_machines());
            } else {
                s_machines[k].machine = entry->machine;
                s_machines[k].color_bit = (u8)(1 << entry->color);
                s_machines[k].slider = entry->slider;
                s_machines[k].emblem_counts[1] = 0;
                s_machines[k].emblem_counts[0] = 0;
                s_machines[k].emblem_counts[2] = 0;
                s_machines[k].unk_0 = 0;
                /* the original indexes with the racer's number here (see s_machines) */
                mem_set_fast(s_machines[i].text, 'A', sizeof(s_machines[i].text));
            }
            recorded++;
        } else {
            entry->color = 0;
            entry->slider = 0;
        }
    }
    if (version >= 4) {
        for (n = 0; n < recorded; n++) {
            g_replay_pad_work.ax_controls[n] = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 1);
        }
    }
    for (n = 0; n < recorded; n++) {
        g_replay_pad_work.control_mode[n] = (u8)(replay_bits_read(s_replay_buf, &s_bit_pos, 2) + 1);
    }
    if (version >= 5) {
        g_replay_pad_work.frame_count = replay_bits_read(s_replay_buf, &s_bit_pos, 20);
    }
    game_set_race_kind(REPLAY_MODE_RACE_KIND);
    game_setup_race(NULL, laps, REPLAY_MODE_RACE_ARG2, (u8)course, REPLAY_MODE_RACE_ARG4, (u8)count, 0);
    game_set_players(recorded, machine_ids, colors, NULL);
    game_set_players_from_records(recorded, s_machines);
    game_sub_start(replay_race_setup, 1);
    if (catch_up != 0) {
        game_add_extra_flags(REPLAY_MODE_GAME_FLAG_CATCH_UP);
    } else {
        game_remove_extra_flags(REPLAY_MODE_GAME_FLAG_CATCH_UP);
    }
    game_add_extra_flags(REPLAY_MODE_GAME_FLAG_REPLAY);
}

/* g_game_replay_start_func of the "watch" scene (installed by replay_watch_init): reads the racer records
 * and the events of the replay, behind its header, into the replay buffer of main.rel's replay.c. */
/* @orig replay 0x000003FC */
void replay_read_racers(void) {
    GameSettings settings;
    ReplayEvent* event;
    s32 i;
    s32 j;

    game_get_settings(&settings);
    g_replay_pad_work.data->racer_count = (u16)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
    g_replay_pad_work.player_num = settings.players;
    for (i = 0; i < g_replay_pad_work.data->racer_count; i++) {
        g_replay_pad_work.data->racers[i].start_frame = replay_bits_read(s_replay_buf, &s_bit_pos, 14);
        g_replay_pad_work.data->racers[i].end_frame = replay_bits_read(s_replay_buf, &s_bit_pos, 14);
        g_replay_pad_work.data->racers[i].kind = replay_bits_read(s_replay_buf, &s_bit_pos, 4);
        g_replay_pad_work.data->racers[i].car = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].other_car = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].start_rank = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].rank = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        g_replay_pad_work.data->racers[i].pos_car = replay_bits_read(s_replay_buf, &s_bit_pos, 5);
        for (j = 0; j < g_replay_pad_work.player_num; j++) {
            g_replay_pad_work.data->racers[i].player_start_pos[j].x =
                replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_start_pos[j].y =
                replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_start_pos[j].z =
                replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_end_pos[j].x =
                replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_end_pos[j].y =
                replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
            g_replay_pad_work.data->racers[i].player_end_pos[j].z =
                replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        }
        g_replay_pad_work.data->racers[i].pos_car_start.x =
            replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_start.y =
            replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_start.z =
            replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_end.x =
            replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_end.y =
            replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
        g_replay_pad_work.data->racers[i].pos_car_end.z =
            replay_mode_bits_to_f32(replay_bits_read(s_replay_buf, &s_bit_pos, 32));
    }
    /* 14 bits here (the title module's demo replays have 13) */
    g_replay_pad_work.data->event_count = (u16)replay_bits_read(s_replay_buf, &s_bit_pos, 14);
    for (i = 0; i <= g_replay_pad_work.data->event_count; i++) {
        event = &g_replay_pad_work.data->events[i];
        event->key = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->strafe = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->accel = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
        event->brake = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 7);
        event->hold_frames = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->steer = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
        event->pitch = (u8)replay_bits_read(s_replay_buf, &s_bit_pos, 8);
    }
    replay_set_event_end(g_replay_pad_work.data->event_count);
    g_replay_pad_work.data->event_count = 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Scene "menu" (SMD_REPLAY_MENU)                                                                 */
/* ---------------------------------------------------------------------------------------------- */

/* Start of the "menu" scene: its event list, the fade-in (from white after a replay was watched, else
 * from black), the replay memory card menu (main.rel rep_memcard), the scene's bitmaps, models and
 * sounds, the music. */
/* @orig replay 0x00000BCC */
void replay_menu_init(void) {
    /* port: the console allocates 0x173C bytes (EVENT_LIST_SIZE(0x80) with the console layout). */
    s_events = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(REPLAY_MODE_EVENT_NUM), s_file_name, 580);
    event_init(s_events, REPLAY_MODE_EVENT_NUM);
    print_clear();
    if (g_replay_watch_done != 0) {
        GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};

        fade_set_color(&white);
    } else {
        GXColor black = {0x00, 0x00, 0x00, 0x00};

        fade_set_color(&black);
    }
    fade_start(1, REPLAY_MODE_FADE_IN_FRAMES, s_events);
    g_submode_timer = 1200;
    rep_memcard_init(s_events);
    rep_memcard_set_state(0);
    game_load_extra_gma(REPLAY_MODE_EXTRA_GMA);
    bitmap_load_scene(g_game_mode);
    sound_open();
    sound_bgm_play(g_sound_streams->adxt[0], REPLAY_MODE_BGM);
    s_exit_timer = REPLAY_MODE_FADE_OUT_FRAMES;
    bitmap_heap_create(REPLAY_MODE_BITMAP_HEAP);
    bitmap_pool_open(REPLAY_MODE_BITMAP_POOL, 0);
}

/* Every frame of the "menu" scene: the menu frame, title image and help line, the scene's events; while
 * the replay memory card menu (rep_memcard) is not busy: back to the main menu (MD_SEL) after a fade-out
 * when it was cancelled, else (a replay was picked) a fade-out of REPLAY_MODE_FADE_OUT_FRAMES frames,
 * then the "wait" scene, followed by "watch". */
/* @orig replay 0x00000CDC */
void replay_menu_update(void) {
    FontSprite sprite;

    sel_disp_bg(0);
    sel_disp_frame();
    sprite = g_font_sprite_default;
    sprite.id = REPLAY_MODE_BMP_TITLE;
    sprite.x = 167.0f;
    sprite.y = 38.0f;
    sprite.z = 90.0f;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT); /* 0xA */
    sprite_put(&sprite);
    sel_disp_title(s_help_texts[g_language]);
    sel_disp_help(0x28000000);
    event_set_list(s_events);
    event_run();
    if (rep_memcard_is_busy() != 0) {
        return;
    }
    if (rep_memcard_is_cancelled() != 0) {
        GXColor black = {0x00, 0x00, 0x00, 0x00};

        fade_set_color(&black);
        fade_start(0, REPLAY_MODE_FADE_OUT_FRAMES, s_events);
        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0 | SOUND_SE_FADE_OUT;
        if (fade_is_active() == 0) {
            g_game_next_mode = MD_SEL;
        }
    } else if (s_exit_timer == REPLAY_MODE_FADE_OUT_FRAMES) {
        GXColor black = {0x00, 0x00, 0x00, 0x00};

        fade_set_color(&black);
        fade_start(0, REPLAY_MODE_FADE_OUT_FRAMES, s_events);
        s_exit_timer--;
    } else if (s_exit_timer > 0) {
        s_exit_timer--;
        return;
    } else {
        g_replay_next_submode = SMD_REPLAY_WATCH;
        g_game_next_submode = SMD_REPLAY_WAIT;
    }
    debug_set_event_flag();
    event_set_list(s_events);
    event_run();
}

/* End of the "menu" scene: releases the bitmaps, sounds and models, copies the picked replay into the
 * replay buffer and ends the replay memory card menu. The event list stays until the "wait" scene. */
/* @orig replay 0x00000E8C */
void replay_menu_exit(void) {
    s32 size;

    bitmap_pool_close(REPLAY_MODE_BITMAP_POOL);
    bitmap_heap_destroy(REPLAY_MODE_BITMAP_HEAP);
    sound_close();
    bitmap_free_scene(g_game_mode);
    game_free_extra_gma(REPLAY_MODE_EXTRA_GMA);
    /* port: the console copies the replay to g_boot_logo_image (see s_replay_stream), the port to s_replay_stream.
     * The size of a replay comes from its memory card file name; one larger than the console's buffer (only a
     * damaged or foreign file; replay_save never writes more) is not copied instead of overrunning the buffer. */
    rep_memcard_get_replay(&size);
    if ((u32)size <= sizeof(s_replay_stream)) {
        g_replay_copied = rep_memcard_take_replay(s_replay_stream);
    } else {
        PORT_NOTE("a replay larger than the console's replay buffer is not copied");
        g_replay_copied = 0;
    }
    rep_memcard_exit();
}

/* ---------------------------------------------------------------------------------------------- */
/* Scene "wait" (SMD_REPLAY_WAIT)                                                                 */
/* ---------------------------------------------------------------------------------------------- */

/* Start of the "wait" scene. */
/* @orig replay 0x00000EF0 */
void replay_wait_init(void) { s_wait_timer = REPLAY_MODE_WAIT_FRAMES; }

/* Every frame of the "wait" scene: after REPLAY_MODE_WAIT_FRAMES frames sets up the replay race (replay_read_header)
 * unless the game leaves the module or goes back to the menu, frees the menu's event list and switches
 * to g_replay_next_submode. */
/* @orig replay 0x00000F00 */
void replay_wait_update(void) {
    if (s_wait_timer-- > 0) {
        return;
    }
    if (g_game_next_mode != MD_SEL && g_replay_next_submode != SMD_REPLAY_MENU) {
        replay_read_header();
    }
    if (s_events != NULL) {
        event_set_list(s_events);
        event_kill_all();
        alloc_free(g_main_heap, s_events, s_file_name, 713);
        s_events = NULL;
    }
    g_game_next_submode = (s16)g_replay_next_submode;
}

/* Exit of the "wait" scene: nothing to do. */
/* @orig replay 0x00000FA8 */
void replay_wait_exit(void) {}
