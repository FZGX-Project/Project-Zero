/* custom_memcard.c - the memory card tasks of the garage (main.rel 0x130EE8-0x131988; .data 0x40D50-0x40F57,
 * .bss 0x8CA40-0x8E3C7). The customize and sel modules start two tasks with custom_memcard_init, request a
 * garage save / load (or the automatic save of the game data) and wait until custom_memcard_is_busy is 0;
 * the task runs one state handler per frame. The emblem editor uses a separate quiet garage load
 * (custom_memcard_probe_*).
 *
 * After them follow the first functions of sel_static_disp.c (main_rel 0x13198C-0x1332FB), see
 * custom_memcard.h. */
/* Subsystem document: docs/game/saves.md */

#include "game.h"
#include "main/custom_memcard.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/memcard.h"
#include "main/bg_aur.h"
#include "main/bg_cas.h"
#include "main/bg_lig.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/sel_static_disp.h"
#include "main/spline.h"
#include "sel/sel.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"

/* The file name the asserts and allocations report. */
#define CUSTOM_MEMCARD_FILE "custom_memcard.c"

/* The task's state (.bss 0x8CA40; dtk splits it at 0x4 and 0x2C because single functions address those
 * fields directly). */
typedef struct CustomMemcardWork {
    /* 0x00 */ s32 state;      /* CUSTOM_MEMCARD_*, run every frame by custom_memcard_main */
    /* 0x04 */ s32 next_state; /* requested; becomes state at the next run (-1: none) */
    /* 0x08 */ s32 chan;       /* memory card slot of the request (-1: none) */
    /* 0x0C */ CustomMachine* save_src; /* SAVE: the caller's garage (CUSTOM_MEMCARD_MACHINE_NUM machines) */
    /* 0x10 */ CustomMachine* load_dst; /* LOAD: where the loaded garage is copied to */
    /* 0x14 */ void** list_dst;         /* LIST_LOAD: receives the data of the list entries (MEMCARD_LIST_SIZE
                                           pointers, NULL for an empty entry); nothing sets it */
    /* 0x18 */ CustomMachine* buffer;   /* the file payload while an operation runs (main heap) */
    /* 0x1C */ EventList* events_main;  /* the caller's event lists the two tasks run in */
    /* 0x20 */ EventList* events_disp;
    /* 0x24 */ s32 main_event; /* "CustomMemcardMain" */
    /* 0x28 */ s32 disp_event; /* "CustomMemcardDisp" */
    /* 0x2C */ s32 last_chan;  /* the slot of the last request (custom_memcard_get_chan) */
    /* 0x30 */ u8 unk_30;      /* cleared when the game data save starts; not read */
    /* 0x31 */ u8 pad_31[3];
    /* 0x34 */ char comment[0x20]; /* SAVE: the file's comment, the save time "yy/mm/dd hh:mm" */
    /* 0x54 */ u8 unused_54[0xEC];
    /* 0x140 */ MemcardListItem list[MEMCARD_LIST_SIZE]; /* LIST_LOAD: the list memcard.c fills */
} CustomMemcardWork;                                     /* size = 0x1940 (console) */

static void custom_memcard_game_init(void);
static void custom_memcard_game_process(void);
static void custom_memcard_save_init(void);
static void custom_memcard_save_process(void);
static void custom_memcard_load_init(void);
static void custom_memcard_load_process(void);
static void custom_memcard_list_load_init(void);
static void custom_memcard_list_load_process(void);

/* .data 0x40D50: the state handlers (CUSTOM_MEMCARD_*). */
static void (*s_custom_memcard_states[CUSTOM_MEMCARD_STATE_NUM])(void) = {
    custom_memcard_game_init, custom_memcard_game_process,      custom_memcard_save_init,
    custom_memcard_save_process, custom_memcard_load_init,      custom_memcard_load_process,
    custom_memcard_list_load_init, custom_memcard_list_load_process,
};

/* .data 0x40E5C (strings 0x40D70-0x40E58) */
const char* g_custom_memcard_state_names[CUSTOM_MEMCARD_STATE_NUM] = {
    "CUSTOM_MEMCARD_GAME_INIT",      "CUSTOM_MEMCARD_GAME_PROCESS", "CUSTOM_MEMCARD_SAVE_INIT",
    "CUSTOM_MEMCARD_SAVE_PROCESS",   "CUSTOM_MEMCARD_LOAD_INIT",    "CUSTOM_MEMCARD_LOAD_PROCESS",
    "CUSTOM_MEMCARD_LIST_LOAD_INIT", "CUSTOM_MEMCARD_LIST_LOAD_PROCESS",
};

static CustomMemcardWork s_custom_memcard;

/* .bss 0x8E380: custom_memcard_probe_start ran and custom_memcard_probe_update did not end it yet. */
static u8 s_custom_memcard_probe_running;
/* .bss 0x8E384: the buffer of that load (the 0x40 bytes after it are not accessed). */
static CustomMachine* s_custom_memcard_probe_buffer;

/* Clears the custom machine card work (state and next state CUSTOM_MEMCARD_NONE, channel -1, no source,
 * target or buffer) and adds the events "CustomMemcardMain" to events_main and "CustomMemcardDisp" to
 * events_disp. Called by customize_card_load_init, customize_card_save_init, emb_paste_step_save and
 * sel_cust_load_init. */
/* @orig main_rel 0x00130EE8 */
void custom_memcard_init(EventList* events_main, EventList* events_disp) {
    s_custom_memcard.save_src = NULL;
    s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    s_custom_memcard.next_state = CUSTOM_MEMCARD_NONE;
    s_custom_memcard.chan = -1;
    s_custom_memcard.load_dst = NULL;
    s_custom_memcard.list_dst = NULL;
    s_custom_memcard.buffer = NULL;
    s_custom_memcard.events_main = events_main;
    s_custom_memcard.events_disp = events_disp;
    event_set_list(events_main);
    s_custom_memcard.main_event = event_add("CustomMemcardMain", custom_memcard_main, NULL, 8);
    event_set_list(events_disp);
    s_custom_memcard.disp_event = event_add("CustomMemcardDisp", custom_memcard_disp, NULL, 8);
}

/* The main event added by custom_memcard_init (emb_paste_step_save also calls it directly): a pending
 * next_state becomes the state, then the state's function runs (none while the state is below 0). */
/* @orig main_rel 0x00130F98 */
void custom_memcard_main(void* arg) {
    s32 next = s_custom_memcard.next_state;

    (void)arg;
    if (next >= 0) {
        s_custom_memcard.next_state = CUSTOM_MEMCARD_NONE;
        s_custom_memcard.state = next;
    }
    if (s_custom_memcard.state >= 0) {
        s_custom_memcard_states[s_custom_memcard.state]();
    }
}

/* The display event added by custom_memcard_init; it draws nothing. */
/* @orig main_rel 0x00131000 */
void custom_memcard_disp(void* arg) {
    (void)arg;
}

/* Kills the two events custom_memcard_init added. Called by customize_card_load_exit,
 * customize_card_save_exit, emb_paste_step_save and sel_cust_load_exit. */
/* @orig main_rel 0x00131004 */
void custom_memcard_exit(void) {
    event_set_list(s_custom_memcard.events_main);
    event_kill(s_custom_memcard.main_event);
    event_set_list(s_custom_memcard.events_disp);
    event_kill(s_custom_memcard.disp_event);
}

/* Asks to save machines (the garage) to card chan: the source and channel are stored, the save
 * (CUSTOM_MEMCARD_SAVE_INIT) starts only when no card work runs; machines NULL does nothing. Called by
 * customize_card_load_update, customize_card_save_update and emb_paste_step_save. */
/* @orig main_rel 0x00131050 */
void custom_memcard_save_garage(CustomMachine* machines, s32 chan) {
    if (machines == NULL) {
        return;
    }
    s_custom_memcard.save_src = machines;
    s_custom_memcard.chan = chan;
    s_custom_memcard.last_chan = chan;
    if (s_custom_memcard.state == CUSTOM_MEMCARD_NONE) {
        s_custom_memcard.next_state = CUSTOM_MEMCARD_SAVE_INIT;
    }
}

/* Asks to load the garage from card chan into machines: the target and channel are stored, the load
 * (CUSTOM_MEMCARD_LOAD_INIT) starts only when no card work runs; machines NULL does nothing. Called by
 * customize_card_load_update and sel_cust_load_update. */
/* @orig main_rel 0x00131084 */
void custom_memcard_load_garage(CustomMachine* machines, s32 chan) {
    if (machines == NULL) {
        return;
    }
    s_custom_memcard.load_dst = machines;
    s_custom_memcard.chan = chan;
    s_custom_memcard.last_chan = chan;
    if (s_custom_memcard.state == CUSTOM_MEMCARD_NONE) {
        s_custom_memcard.next_state = CUSTOM_MEMCARD_LOAD_INIT;
    }
}

/* Asks for the game data save (CUSTOM_MEMCARD_GAME_INIT) on channel 0, only when no card work runs.
 * Called by customize_card_save_update. */
/* @orig main_rel 0x001310B8 */
void custom_memcard_save_game(void) {
    if (s_custom_memcard.state == CUSTOM_MEMCARD_NONE) {
        s_custom_memcard.next_state = CUSTOM_MEMCARD_GAME_INIT;
        s_custom_memcard.chan = 0;
        s_custom_memcard.last_chan = 0;
    }
}

/* 1 while card work runs (the state is not CUSTOM_MEMCARD_NONE), else 0. Called by
 * customize_card_save_update, emb_paste_step_save and sel_cust_load_update. */
/* @orig main_rel 0x001310E0 */
s32 custom_memcard_is_busy(void) {
    return s_custom_memcard.state != CUSTOM_MEMCARD_NONE;
}

/* CUSTOM_MEMCARD_GAME_INIT */
/* @orig main_rel 0x001310FC */
static void custom_memcard_game_init(void) {
    if (s_custom_memcard.chan == -1) {
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    } else {
        memcard_autosave_start();
        s_custom_memcard.next_state = CUSTOM_MEMCARD_GAME_PROCESS;
        s_custom_memcard.unk_30 = 0;
    }
}

/* CUSTOM_MEMCARD_GAME_PROCESS */
/* @orig main_rel 0x00131154 */
static void custom_memcard_game_process(void) {
    if (memcard_autosave_update() == 0 && memcard_get_busy() == 0) {
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    }
}

/* CUSTOM_MEMCARD_SAVE_INIT: copies the garage into a buffer and starts the save, with the save time as the
 * file's comment. */
/* @orig main_rel 0x00131194 */
static void custom_memcard_save_init(void) {
    OSCalendarTime td;
    MemcardRequest req;

    if (s_custom_memcard.save_src == NULL) {
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
        s_custom_memcard.chan = -1;
        s_custom_memcard.save_src = NULL;
        GAME_PANIC_AT(CUSTOM_MEMCARD_FILE, 245, "ERROR: save_data_pointer is NULL\n");
    } else if (s_custom_memcard.chan == -1) {
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    } else {
        s_custom_memcard.buffer = alloc_calloc(g_main_heap, CUSTOM_MEMCARD_GARAGE_SIZE, CUSTOM_MEMCARD_FILE, 255);
        mem_copy_fast(s_custom_memcard.buffer, s_custom_memcard.save_src, CUSTOM_MEMCARD_GARAGE_SIZE);
        OSTicksToCalendarTime(OSGetTime(), &td);
        mem_set_fast(&req, 0, sizeof(req));
        req.type = MEMCARD_FILE_GARAGE;
        req.flags = 0;
        req.file_name = s_custom_memcard.comment;
        req.data = s_custom_memcard.buffer;
        sprintf(s_custom_memcard.comment, "%02d/%02d/%02d %02d:%02d", td.year % 100, td.mon + 1, td.mday, td.hour,
                td.min);
        memcard_request(MEMMODE_SAVE, (u8)s_custom_memcard.chan, &req);
        s_custom_memcard.next_state = CUSTOM_MEMCARD_SAVE_PROCESS;
    }
}

/* CUSTOM_MEMCARD_SAVE_PROCESS: waits for the save, then frees the buffer. */
/* @orig main_rel 0x001312F0 */
static void custom_memcard_save_process(void) {
    if (memcard_get_busy() != 0) {
        return;
    }
    if (memcard_is_done() == 0) {
        OSReport("result_code: %d\n", memcard_get_last_result());
    }
    s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    s_custom_memcard.chan = -1;
    s_custom_memcard.save_src = NULL;
    if (s_custom_memcard.buffer != NULL) {
        alloc_free(g_main_heap, s_custom_memcard.buffer, CUSTOM_MEMCARD_FILE, 310);
        s_custom_memcard.buffer = NULL;
    }
}

/* CUSTOM_MEMCARD_LOAD_INIT: starts loading the garage file into a cleared buffer. */
/* @orig main_rel 0x00131390 */
static void custom_memcard_load_init(void) {
    OSCalendarTime td;
    MemcardRequest req;

    if (s_custom_memcard.load_dst == NULL) {
        GAME_PANIC_AT(CUSTOM_MEMCARD_FILE, 327, "ERROR: load_data_pointer is NULL\n");
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
        s_custom_memcard.chan = -1;
        s_custom_memcard.load_dst = NULL;
    } else if (s_custom_memcard.chan == -1) {
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    } else {
        s_custom_memcard.buffer = alloc_calloc(g_main_heap, CUSTOM_MEMCARD_GARAGE_SIZE, CUSTOM_MEMCARD_FILE, 340);
        mem_set_fast(s_custom_memcard.buffer, 0, CUSTOM_MEMCARD_GARAGE_SIZE);
        OSTicksToCalendarTime(OSGetTime(), &td); /* (the result is not used) */
        mem_set_fast(&req, 0, sizeof(req));
        req.flags = MEMCARD_FILE_FLAG_AUTO | MEMCARD_FILE_FLAG_CREATE;
        req.type = MEMCARD_FILE_GARAGE;
        req.data = s_custom_memcard.buffer;
        req.file_name = NULL;
        memcard_request(MEMMODE_LOAD, (u8)s_custom_memcard.chan, &req);
        s_custom_memcard.next_state = CUSTOM_MEMCARD_LOAD_PROCESS;
    }
}

/* CUSTOM_MEMCARD_LOAD_PROCESS: waits for the load, copies the buffer to the caller (also after an error:
 * then it holds zeros) and frees it. */
/* @orig main_rel 0x001314A4 */
static void custom_memcard_load_process(void) {
    if (memcard_get_busy() != 0) {
        return;
    }
    if (memcard_is_done() == 0) {
        OSReport("result_code: %d\n", memcard_get_last_result());
    }
    mem_copy_fast(s_custom_memcard.load_dst, s_custom_memcard.buffer, CUSTOM_MEMCARD_GARAGE_SIZE);
    s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    s_custom_memcard.chan = -1;
    s_custom_memcard.load_dst = NULL;
    if (s_custom_memcard.buffer != NULL) {
        alloc_free(g_main_heap, s_custom_memcard.buffer, CUSTOM_MEMCARD_FILE, 392);
        s_custom_memcard.buffer = NULL;
    }
}

/* CUSTOM_MEMCARD_LIST_LOAD_INIT: lists and loads the garage files of the slot. */
/* @orig main_rel 0x00131558 */
static void custom_memcard_list_load_init(void) {
    MemcardRequest req;

    if (s_custom_memcard.list_dst == NULL) {
        GAME_PANIC_AT(CUSTOM_MEMCARD_FILE, 407, "ERROR: list_data_pointer is NULL\n");
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
        s_custom_memcard.chan = -1;
    } else if (s_custom_memcard.chan == -1) {
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    } else {
        mem_set_fast(s_custom_memcard.list, 0, sizeof(s_custom_memcard.list));
        mem_set_fast(&req, 0, sizeof(req));
        req.data = s_custom_memcard.list;
        req.type = MEMCARD_FILE_GARAGE;
        memcard_request(MEMMODE_LIST_AND_LOAD, (u8)s_custom_memcard.chan, &req);
        s_custom_memcard.next_state = CUSTOM_MEMCARD_LIST_LOAD_PROCESS;
    }
}

/* CUSTOM_MEMCARD_LIST_LOAD_PROCESS: hands the loaded files to the caller, or frees them after an error. */
/* @orig main_rel 0x00131620 */
static void custom_memcard_list_load_process(void) {
    u32 i;

    if (memcard_get_busy() != 0) {
        return;
    }
    if (memcard_is_done() == 0) {
        OSReport("result_code: %d\n", memcard_get_last_result());
        for (i = 0; i < MEMCARD_LIST_SIZE; i++) {
            if (s_custom_memcard.list[i].length != 0) {
                alloc_free(g_main_heap, s_custom_memcard.list[i].data, CUSTOM_MEMCARD_FILE, 457);
            }
        }
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
    } else {
        for (i = 0; i < MEMCARD_LIST_SIZE; i++) {
            if (s_custom_memcard.list[i].length != 0) {
                s_custom_memcard.list_dst[i] = s_custom_memcard.list[i].data;
            } else {
                s_custom_memcard.list_dst[i] = NULL;
            }
        }
        s_custom_memcard.state = CUSTOM_MEMCARD_NONE;
        s_custom_memcard.chan = -1;
    }
}

/* The channel of the last request of custom_memcard_save_garage, custom_memcard_load_garage or
 * custom_memcard_save_game. Called by sel_cust_load_exit. */
/* @orig main_rel 0x001317B4 */
s32 custom_memcard_get_chan(void) {
    return s_custom_memcard.last_chan;
}

/* Starts a load of the garage file into a new buffer (no end message: MEMCARD_FILE_FLAG_QUIET_END): from card 0,
 * or from card 1 when only card 1 is in (card 0 when neither is). Called by emblem_maker_init. */
/* @orig main_rel 0x001317C4 */
void custom_memcard_probe_start(void) {
    MemcardRequest req;

    s_custom_memcard_probe_buffer = alloc_calloc(g_main_heap, CUSTOM_MEMCARD_GARAGE_SIZE, CUSTOM_MEMCARD_FILE, 499);
    mem_set_fast(&req, 0, sizeof(req));
    req.flags = MEMCARD_FILE_FLAG_AUTO | MEMCARD_FILE_FLAG_OVERWRITE | MEMCARD_FILE_FLAG_QUIET_END;
    req.type = MEMCARD_FILE_GARAGE;
    req.data = s_custom_memcard_probe_buffer;
    req.file_name = NULL;
    if (memcard_has_card(0) != 0) {
        memcard_request(MEMMODE_LOAD, 0, &req);
    } else if (memcard_has_card(1) != 0) {
        memcard_request(MEMMODE_LOAD, 1, &req);
    } else {
        memcard_request(MEMMODE_LOAD, 0, &req);
    }
    s_custom_memcard_probe_running = 1;
}

/* 1 from custom_memcard_probe_start until custom_memcard_probe_update ends that load, else 0. Called by
 * emblem_maker_calc. */
/* @orig main_rel 0x001318B8 */
s32 custom_memcard_probe_is_running(void) {
    return s_custom_memcard_probe_running != 0;
}

/* Finishes the load custom_memcard_probe_start began once the card is no longer busy (the result code goes to
 * OSReport when memcard_is_done() is 0) and frees its buffer. Returns 0 when no such load runs, else 1.
 * Called by emblem_maker_disp. */
/* @orig main_rel 0x001318D4 */
s32 custom_memcard_probe_update(void) {
    if (s_custom_memcard_probe_running == 0) {
        return 0;
    }
    if (memcard_get_busy() != 0) {
        return 1;
    }
    if (memcard_is_done() == 0) {
        OSReport("result_code: %d\n", memcard_get_last_result());
    }
    if (s_custom_memcard_probe_buffer != NULL) {
        alloc_free(g_main_heap, s_custom_memcard_probe_buffer, CUSTOM_MEMCARD_FILE, 555);
        s_custom_memcard_probe_buffer = NULL;
    }
    s_custom_memcard_probe_running = 0;
    return 1;
}

/* ================================================================================================
 * sel_static_disp.c (main_rel 0x13198C-0x1332FB): the machine set-up screen display. These are the first
 * functions of that file (see custom_memcard.h); they are kept here until the unit is split.
 * ============================================================================================== */

/* .bss 0x8E3C8: per player, the turn (y angle) of the machine shown in the player's view. It turns once per
 * 360 frames while the player chooses, and settles at -30 degrees once the player decided. */
static u16 s_sel_view_angle[PAD_MAX_CONTROLLERS];

/* .data 0x418D4 (strings 0x418A4, 0x418BC; the 0x54-byte object continues with the unused strings
 * "かそくじゅうし [ 0.0<->1.0 ] さいこうそくじゅうし\n", "*\n" and "%d") */
const char* g_custom_memcard_wait_msg[6] = {
    "Please wait a moment. ",
    "\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x89\xBA\x82\xB3\x82\xA2\x81"
    "B", /* しばらくお待ち下さい。 */
    "\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x89\xBA\x82\xB3\x82\xA2\x81"
    "B",
    "\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x89\xBA\x82\xB3\x82\xA2\x81"
    "B",
    "\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x89\xBA\x82\xB3\x82\xA2\x81"
    "B",
    "\x82\xB5\x82\xCE\x82\xE7\x82\xAD\x82\xA8\x91\xD2\x82\xBF\x89\xBA\x82\xB3\x82\xA2\x81"
    "B",
};

/* The spare matrix after matrix B in the mathutil block (the console's 0xE0000060). */
static inline MtxPtr sel_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* The waits of the players in the sel module's current scene (its scene work records are
 * g_race_setup.scene_work, see sel/sel.h). */
static inline SelWait* sel_scene_waits(void) {
    return ((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST].waits;
}

/* The machine of a player who is still choosing turns once per 360 frames (182.04445 = 0x10000 / 360). */
static inline void sel_view_angle_spin(s16 player) {
    s_sel_view_angle[player] = (u16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360u));
}

/* After the decision it eases to -30 degrees (from below 0x7555 towards -5461, from above towards 60074). */
static inline void sel_view_angle_settle(s16 player) {
    u16 angle = s_sel_view_angle[player];

    if (angle < 0x7555) {
        s_sel_view_angle[player] = (u16)(s32)((f64)angle + 0.07 * (f32)(-5461.0f - (f32)angle));
    } else {
        s_sel_view_angle[player] = (u16)(s32)((f64)angle + 0.07 * (f32)(60074.0f - (f32)angle));
    }
}

/* Draws the pilot (cars[player]) and the extra models (robs[player]) of a player's machine, seen from `eye`
 * looking at `at`, in the player's colour; dimmed while the machine is locked. */
/* @orig main_rel 0x0013198C */
void sel_disp_pilot_models(s16 player, Vec eye, Vec at, SelCar* cars, SelRob* robs, u32 locked) {
    s16 machine;
    SelCar* car;
    SelCar* variant;
    s16 color;
    s16 i;
    Vec pos;
    Mtx mtx;

    machine = g_race_setup.players[player].machine;
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return;
    }
    if (machine == -1) {
        return;
    }
    car = &cars[player];
    if (car == NULL) {
        OSReport("NULL\n");
        return;
    }
    mathutil_mtxA_from_lookat_roll(&eye, &at, 0);
    mathutil_mtxA_to_mtxB();
    light_load_single(&g_light_menu_desc);
    pos.x = 0.0f; /* .rodata 0x8610 */
    pos.y = 0.0f;
    pos.z = 0.0f;
    mathutil_mtxA_from_translate(&pos);
    mathutil_mtxA_to_mtx(mtx);
    for (color = 0; color < 8; color++) {
        if (g_race_setup.players[player].color_bit & (1 << color)) {
            break;
        }
    }
    color = (s16)(color % SEL_COLOR_NUM);
    mathutil_mtxA_from_mtxB_mult_mtx(mtx);
    car->pos.x = 0.0f;
    car->pos.y = 0.0f;
    car->pos.z = 0.0f;
    rob_set_color(car, (u8)color);
    if (locked == 1) {
        sel_model_color_dim();
    }
    rob_draw(car);
    if (locked == 1) {
        sel_model_color_reset();
    }
    variant = robs[player].variants;
    for (i = 0; i < (s16)sel_machine_get_kind(machine); i++) {
        if (variant != NULL) {
            variant->pos.x = 0.0f;
            variant->pos.y = 0.0f;
            variant->pos.z = 0.0f;
            if (variant->color != color) {
                rob_set_color(variant, (u8)color);
            }
            if (locked == 1) {
                sel_model_color_dim();
            }
            rob_draw(variant);
            if (locked == 1) {
                sel_model_color_reset();
            }
        }
        variant++;
    }
}

/* CarViewDrawFunc: the pilot models of arg->player, seen from arg->pos looking at arg->look_at. */
/* @orig main_rel 0x00131B90 */
s32 sel_pilot_view_draw(void* p) {
    SelMachineViewArg* arg = p;

    sel_disp_pilot_models(arg->player, arg->pos, arg->look_at, arg->cars, arg->robs, arg->locked[arg->player]);
    return 0;
}

/* CarViewDrawFunc: the machine of arg->player (in AX link mode the machine of the linked player
 * arg->link_player), turning while the player chooses; custom machines with their emblems. */
/* Passed to car_view_render_sprite by sel_disp_link_machine_views, sel_disp_machine_view, sel_disp_machine_views,
 * sel_disp_machine_views_multi, sel_machine_view_disp, sel_machine_view_ax_disp and sel_magcard_data_disp.
 * Always returns 0. */
/* @orig main_rel 0x00131C08 */
s32 sel_machine_view_draw(void* p) {
    SelMachineViewArg* arg = p;
    s16 player;
    s16 machine;
    s32 locked;
    u8 color;
    s16 view_player;
    s32 waiting;
    s16 state;
    s16 index;
    s16 submode;
    SelMachineModel* model;
    CustomMachine* machines;
    CustomMachine* custom;
    SelCustomView* view;
    u32 view_flags;
    u8 saved_slot;
    Mtx mtx;

    /* The player's machine; the colour is the lowest set bit of color_bit (8 when no bit is set). */
    player = arg->player;
    machine = g_race_setup.players[player].machine;
    locked = arg->locked[player];
    for (color = 0; color < 8; color++) {
        if (g_race_setup.players[player].color_bit & (1 << color)) {
            break;
        }
    }
    /* On a non-host AX link console another linked player's machine and colour come from the link,
     * unless the link has no machine for it (-1). */
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && ax_link_is_host() == 0 &&
        arg->link_player != ax_link_get_own_player()) {
        s8 link_machine;
        s8 link_color;

        ax_link_get_machine((u8)arg->link_player, &link_machine, &link_color);
        if (link_machine != -1) {
            color = (u8)link_color;
            machine = link_machine;
        }
    }
    /* Nothing is drawn with RACE_SETUP_FLAG_NO_MODELS or without a machine (-1). */
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return 0;
    }
    if (machine == -1) {
        return 0;
    }
    /* The camera from arg->pos to arg->look_at (roll 0), kept in matrix B, and the menu light. */
    mathutil_mtxA_from_lookat_roll(&arg->pos, &arg->look_at, 0);
    mathutil_mtxA_to_mtxB();
    light_load_single(&g_light_menu_desc);

    /* the turn of the view */
    /* The view spins while the wait state is 0 and settles otherwise. On a non-host AX link console only
     * the console's own player reads its wait state; the views of the other linked players always spin. */
    if ((g_race_setup.flags & RACE_SETUP_FLAG_AX) && ax_link_is_host() == 0) {
        view_player = arg->link_player;
        waiting = 0;
        if (view_player == ax_link_get_own_player()) {
            if (g_game_mode == MD_SEL) {
                state = sel_scene_waits()[0].state;
            } else {
                state = arg->waits[0].state;
            }
            if (state != 0) {
                waiting = 1;
            }
        }
        if (waiting == 0) {
            sel_view_angle_spin(view_player);
        } else {
            sel_view_angle_settle(view_player);
        }
    } else {
        view_player = player;
        if (g_game_mode == MD_SEL) {
            state = sel_scene_waits()[player].state;
        } else {
            state = arg->waits[player].state;
        }
        if (state == 0) {
            sel_view_angle_spin(view_player);
        } else {
            sel_view_angle_settle(view_player);
        }
    }
    /* The machine's matrix: rotate about x by -0x1556, about y by the view's angle, scale 2; kept in the
     * spare matrix and in mtx. */
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_x(-0x1556);
    mathutil_mtxA_rotate_y((s16)s_sel_view_angle[view_player]);
    mathutil_mtxA_scale_s(2.0f);
    mathutil_mtxA_to_mtx(sel_spare_mtx());
    mathutil_mtxA_to_mtx(mtx);

    /* the machine */
    if (machine < SEL_MACHINE_NUM) {
        model = &arg->models[machine];
        if (model == NULL) {
            return 0;
        }
        mathutil_mtxA_from_mtxB_mult_mtx(sel_spare_mtx());
        gxutil_load_mtxa();
        /* A locked machine (locked == 1) is drawn dimmed. */
        if (locked == 1) {
            sel_model_color_dim();
        }
        car_model_draw(model, (s8)arg->gma, model, 0, color, 1.0f);
        if (locked == 1) {
            sel_model_color_reset();
        }
        /* A custom machine (machine >= SEL_MACHINE_NUM), not while SMD_SEL_CUST_LOAD is the current or next
         * submode. In the game's own custom list the slot is the player's (on a non-host AX link console the
         * linked player's record from the link); in another list it is machine - SEL_MACHINE_NUM. */
    } else if (g_game_submode != SMD_SEL_CUST_LOAD && g_game_next_submode != SMD_SEL_CUST_LOAD) {
        index = (s16)(machine - SEL_MACHINE_NUM);
        machines = sel_get_custom_machines();
        if (machines == game_get_custom_machines()) {
            if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
                if (ax_link_is_host() != 0) {
                    index = player;
                } else {
                    index = ax_link_get_custom_record((u8)arg->link_player);
                }
            } else {
                index = player;
            }
        }
        custom = &machines[index];
        if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
            return 0;
        }
        mathutil_mtxA_from_mtxB_mult_mtx(sel_spare_mtx());
        gxutil_load_mtxa();
        /* With CUSTOM_MACHINE_FLAG_PARTS: the machine built from parts in its custom colours; else the model
         * of its base machine. */
        if (custom->flags & CUSTOM_MACHINE_FLAG_PARTS) {
            machine_color_set_custom(custom);
            sel_machine_disp_draw(&arg->custom_disp[index], arg->gma, 1.0f);
        } else {
            model = &arg->models[custom->base_machine];
            car_model_draw(model, (s8)arg->gma, model, 0, color, 1.0f);
        }
    }

    /* the emblems of a custom machine */
    if (g_game_submode != SMD_SEL_CUST_LOAD && g_game_next_submode != SMD_SEL_CUST_LOAD) {
        machines = sel_get_custom_machines();
        index = player;
        submode = g_game_submode;
        /* In SMD_SEL_MACHINE only custom machines get emblems, from slot machine - SEL_MACHINE_NUM. */
        if (submode == SMD_SEL_MACHINE) {
            if (machine < SEL_MACHINE_NUM) {
                return 0;
            }
            player = (s16)(machine - SEL_MACHINE_NUM);
            index = player;
        }
        if (machines == NULL) {
            return 0;
        }
        custom = &machines[player];
        if (!(custom->flags & CUSTOM_MACHINE_FLAG_VALID)) {
            return 0;
        }
        /* SMD_SEL_MACHINE and SMD_SEL_CONFIG: the selection's custom view of the slot, not in VS battle on
         * SMD_SEL_MACHINE, only for slots 0-7 and only with at least one emblem. */
        if (submode == SMD_SEL_MACHINE || submode == SMD_SEL_CONFIG) {
            if (submode == SMD_SEL_MACHINE && g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE) {
                return 0;
            }
            if (index >= 8) {
                return 0;
            }
            if (custom->emblem_count == 0) {
                return 0;
            }
            mathutil_mtxA_from_mtxB_mult_mtx(mtx);
            gxutil_load_mtxa();
            if (sel_custom_view_get((u8)index) != NULL) {
                emblem_draw_view(sel_custom_view_get((u8)index));
            }
        /* SMD_GAME_TOP: the racer's emblem view drawn once with emblem_draw_part (model slot 1 in VS battle,
         * else slot 0 with the wreck flag cleared); draw function, flags and slot are put back, the wreck flag
         * is not. */
        } else if (submode == SMD_GAME_TOP) {
            view = car_get_emblem_view((u8)index);
            if (view == NULL) {
                return 0;
            }
            model = view->model;
            if (index >= PAD_MAX_CONTROLLERS) {
                return 0;
            }
            if (custom->emblem_count == 0) {
                return 0;
            }
            if (model == NULL) {
                return 0;
            }
            if (view != NULL) {
                view_flags = view->flags;
                saved_slot = (u8)model->model_slot;
                mathutil_mtxA_from_mtxB_mult_mtx(mtx);
                gxutil_load_mtxa();
                if (g_race_setup.mode == RACE_SETUP_MODE_VS_BATTLE) {
                    model->model_slot = 1;
                } else {
                    model->flags &= ~SEL_MACHINE_MODEL_FLAG_WRECK;
                    model->model_slot = 0;
                }
                view->draw_part = emblem_draw_part;
                view->flags = 0x20000000u; /* (the bit car.c, customize and interview set) */
                emblem_draw_view(view);
                view->draw_part = emblem_draw_racer;
                view->flags = view_flags;
                model->model_slot = saved_slot;
            }
        }
    }
    return 0;
}

/* The machine set-up's display event (added by sel_machine_setup_init): the link version with
 * RACE_SETUP_FLAG_AX, else the local one. */
/* @orig main_rel 0x00132488 */
void sel_machine_config_disp(void* arg) {
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        sel_machine_config_disp_link(arg);
    } else {
        sel_machine_config_disp_local(arg);
    }
}

/* AX link mode: the views, the frame, the memory card slots, the header with the license (race kind 10: the
 * record panel instead), the title and the data of this cabinet's machine (g_race_setup.main_port). */
/* @orig main_rel 0x001324C4 */
void sel_machine_config_disp_link(SelMachineViewArg* arg) {
    s32 ax_time_attack;
    s16 player;
    s16 machine;
    s32 shift;

    ax_time_attack = g_race_setup.mode == RACE_SETUP_MODE_AX_TIME_ATTACK;
    sel_disp_timer();
    font_print_reset();
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        sel_disp_car_view(arg);
        sel_disp_machine_view(arg);
        if (ax_time_attack == 0) {
            sel_disp_link_machine_views(arg);
        }
    }
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_data_backdrop();
    sel_disp_memcard_slots();
    sel_disp_memcard_slot_lights();
    sel_disp_header_plate();
    if (ax_time_attack != 0) {
        sel_disp_ax_record_panel(0x18, 0xEC);
    } else {
        sel_disp_link_entries();
        sel_disp_license_header();
    }
    if (((SelSceneWork*)g_race_setup.scene_work)->waiting_opponent != 0) {
        sel_disp_title(g_custom_memcard_wait_msg[g_language]);
    } else {
        sel_disp_title(sel_get_label(SEL_LABEL_SET_UP_MACHINE, (s16)g_language));
    }
    sel_disp_help_icons(0x30800000, 0);
    player = (s16)car_get_main_player();
    machine = g_race_setup.players[g_race_setup.main_port].machine;
    sel_disp_machine_panel(0, 1, 0, 0.0f);
    if (g_language == LANGUAGE_JAPANESE) {
        shift = 0;
    } else if (machine <= 40) {
        shift = 7;
    } else {
        shift = 4;
    }
    sel_disp_machine_icon(0xD5, (s16)(0x16E - shift), 6, machine, 0, player, 0, 1.0f, 1.0f);
    sel_disp_machine_name(0xD5, 0x163, 1, machine, (s16)g_language, player, 0, 0.5f, 0.5f);
    sel_disp_machine_shape_of(0x1F9, 0x181, machine, player, 0);
    sel_disp_machine_weight(player, 0, 1);
    sel_disp_machine_grades(machine, player, 0, 373.0f, 354.0f, 68.0f, 1.0f, 1.0f);
    sel_disp_balance_slider_0(0x17, 0x42, machine, player);
    sel_disp_pilot_name(0x1BA, 0x114, 1, machine, 0, 0.64f, 0.66f);
    sel_disp_pilot_name_jp_nolimit(0x1BA, 0x128, 1, machine, (s16)g_language, 0, 0.5f, 0.5f);
}

/* The console game: the views (one: the player g_race_setup.main_port; two; or four), the frame, the title
 * and help, then the data of the one player, or the panels and sliders of every player; the race settings
 * window over it while the sel module's scene step is past 0 or its transition runs. With
 * RACE_SETUP_FLAG_NO_MODELS the views are replaced by a debug list of the players' colours. */
/* @orig main_rel 0x00132774 */
void sel_machine_config_disp_local(SelMachineViewArg* arg) {
    u32 flags;
    RaceSetupPlayer* setup_player;
    s16 i;
    s32 y;
    u8 color;
    u8 player;
    s16 machine;
    s32 shift;
    s16 count;
    u8 slot;
    u8 j;
    s16 kind;
    s16 step;
    s32 h;
    FontSprite sprite;

    sel_disp_timer();
    font_print_reset();
    flags = g_race_setup.flags;
    if (!(flags & RACE_SETUP_FLAG_NO_MODELS)) {
        if (flags & RACE_SETUP_FLAG_ONE_PLAYER) {
            arg->player = g_race_setup.main_port;
            sel_disp_car_view(arg);
            sel_disp_machine_view(arg);
        } else if (flags & RACE_SETUP_FLAG_TWO_PLAYERS) {
            sel_disp_car_views(arg);
            sel_disp_machine_views(arg);
        } else {
            sel_disp_car_views_multi(arg);
            sel_disp_machine_views_multi(arg);
        }
    } else {
        setup_player = g_race_setup.players;
        y = 100;
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if (setup_player->machine != -1) {
                for (color = 0; color < 8; color++) {
                    if (setup_player->color_bit & (1 << color)) {
                        break;
                    }
                }
                font_print_set_pos(320.0f, (f32)y);
                font_printf("%dP \x83J\x83\x89\x81[[%d]\n", i + 1, color); /* "%dP カラー[%d]\n" */
            }
            setup_player++;
            y += 0x18;
        }
    }
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_header_plate();
    sel_disp_title(sel_get_label(SEL_LABEL_STICK_SETTINGS, (s16)g_language));
    flags = g_race_setup.flags;
    if (flags & RACE_SETUP_FLAG_ONE_PLAYER) {
        if (g_game_mode == MD_GAME) {
            sel_disp_help(SEL_HELP_CHANGE_COLOR | SEL_HELP_ENTER);
        } else if (g_game_mode == MD_STORY) {
            sel_disp_help(SEL_HELP_ENTER);
        } else if (flags & RACE_SETUP_FLAG_STORY_SETUP) {
            sel_disp_help(SEL_HELP_RETURN | SEL_HELP_ENTER);
        } else {
            sel_disp_help(SEL_HELP_CHANGE_COLOR | SEL_HELP_RETURN | SEL_HELP_ENTER);
        }
    }

    if (g_race_setup.flags & RACE_SETUP_FLAG_ONE_PLAYER) {
        /* one player */
        player = g_race_setup.main_port;
        machine = g_race_setup.players[(s16)player].machine;
        sel_disp_machine_panel(0, 0, 0, 0.0f);
        if (g_language == LANGUAGE_JAPANESE) {
            shift = 0;
        } else if (machine <= 40) {
            shift = 7;
        } else {
            shift = 4;
        }
        sel_disp_machine_icon(0xE7, (s16)(0x16E - shift), 6, machine, 0, arg->player, 0, 1.0f, 1.0f);
        sel_disp_machine_name(0xE7, 0x163, 1, machine, (s16)g_language, arg->player, 0, 0.5f, 0.5f);
        sel_disp_machine_weight(player, 0, 0);
        sel_disp_machine_grades(machine, player, 0, 395.0f, 354.0f, 113.0f, 1.0f, 1.0f);
        sel_disp_balance_slider_0(0x12, 0x3A, machine, (s16)player);
        sel_disp_pilot_name(0x1C0, 0x114, 1, machine, 0, 0.64f, 0.66f);
        sel_disp_pilot_name_jp_nolimit(0x1C0, 0x128, 1, machine, (s16)g_language, 0, 0.6f, 0.6f);
    } else {
        /* several players: the edge pieces, the dark backdrop, the frame */
        sprite = g_font_sprite_default;
        sprite.id = 0x9D11;
        sprite.x = -2.0f;
        sprite.y = 424.0f;
        sprite.z = 260.0f;
        sprite_put(&sprite);
        sprite.flags = 7;
        sprite.x = 640.0f - sprite.x;
        sprite_put(&sprite);
        sprite = g_font_sprite_default;
        sprite.id = 0x12;
        sprite.x = 20.0f;
        sprite.y = 59.0f;
        sprite.scale_x *= 600.0f / (f32)bitmap_get_width(0x12);
        sprite.scale_y *= 396.0f / (f32)bitmap_get_height(sprite.id);
        sprite.z = 275.0f;
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF}; /* .rodata 0x8654 */
        sprite.alpha = 0.5f;
        sprite_put(&sprite);
        sels_disp_tatebou(0xF, 0x38, 0);
        sels_disp_tatebou(0x269, 0x38, 1);
        sel_disp_bar_horizontal(0x7E, 0xFD);
        sels_disp_tatebou_kagi(7, 0x42, 0);
        sels_disp_tatebou_kagi(0x279, 0x42, 1);
        sel_disp_bottom_marks();
        if (g_race_setup.flags & RACE_SETUP_FLAG_TWO_PLAYERS) {
            /* two views: the players in the order they appear, top and bottom */
            sel_disp_side_brackets();
            setup_player = g_race_setup.players;
            count = 0;
            for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
                machine = setup_player->machine;
                if (machine != -1) {
                    switch (count) {
                        case 0:
                            sel_disp_player_panel(0xE, 0x41, i);
                            sel_disp_balance_slider_1(0x26, 0x7B, machine, i);
                            break;
                        case 1:
                            sel_disp_player_panel(0xE, 0x10A, i);
                            sel_disp_balance_slider_1(0x26, 0x144, machine, i);
                            break;
                    }
                    count++;
                }
                setup_player++;
            }
        } else {
            /* four views: each player in the quarter of its slot, marks in the unused quarters */
            sels_disp_tatebou(0x13C, 0x38, 0);
            sel_disp_side_brackets_center();
            setup_player = g_race_setup.players;
            for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
                machine = setup_player->machine;
                slot = sel_get_player_slot((u8)i);
                if (machine != -1) {
                    switch (slot) {
                        case 0:
                            sel_disp_player_panel_multi(0xE, 0x41, i);
                            sel_disp_balance_slider_2(0x1E, 0x88, machine, i);
                            break;
                        case 1:
                            sel_disp_player_panel_multi(0x13A, 0x41, i);
                            sel_disp_balance_slider_2(0x14B, 0x88, machine, i);
                            break;
                        case 2:
                            sel_disp_player_panel_multi(0xE, 0x10A, i);
                            sel_disp_balance_slider_2(0x1E, 0x151, machine, i);
                            break;
                        case 3:
                            sel_disp_player_panel_multi(0x13A, 0x10A, i);
                            sel_disp_balance_slider_2(0x14B, 0x151, machine, i);
                            break;
                    }
                }
                setup_player++;
            }
            for (j = (u8)g_race_setup.player_count; j < PAD_MAX_CONTROLLERS; j++) {
                sel_disp_panel_mark((j % 2) * 0x12D + 0x1E, (j / 2) * 0xC9 + 0x88);
            }
        }
    }

    /* the race settings window */
    if (g_game_mode != MD_GAME && !(g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP)) {
        kind = g_race_setup.mode;
        step = ((SelSceneWork*)g_race_setup.scene_work)[g_game_submode - SEL_SCENE_FIRST].step;
        h = 0x9E;
        if (kind == RACE_SETUP_MODE_VS_BATTLE) {
            if (g_race_setup.player_count == 4) {
                h = 0x7E;
            } else {
                h = 0xAB;
            }
        }
        if (step > 0 || (g_race_setup.trans.flags & RACE_SETUP_TRANS_ACTIVE)) {
            sel_disp_race_settings(0x140, 0xF0, 0x16D, (s16)h, kind == RACE_SETUP_MODE_PRACTICE, 0.005f);
            sel_disp_window(0x140, 0xF0, 0x16D, (s16)h, 10, 0.01f, 1.0f);
        }
    }
}

/* AX link mode: for every linked player other than this cabinet's, side by side: its player mark, a name
 * plate with a (placeholder) name and its license class. The names and classes are fixed per cabinet. */
/* @orig main_rel 0x00132FB4 */
void sel_disp_link_entries(void) {
    /* .rodata 0x8694 (strings .data 0x41940-0x41967, 0x41968-0x4198F) */
    const char* names[PAD_MAX_CONTROLLERS] = {
        "\x82\xA4\x82\xB5\x82\xEB\x82\xE4\x82\xD1\x82\xB3\x82\xB3\x82\xEA", /* うしろゆびさされ */
        "\x82\xA4\x82\xB5\x82\xEB\x82\xAA\x82\xDD\x82\xD0\x82\xA9\x82\xEA", /* うしろがみひかれ */
        "\x81\xF4\x82\xC9\x82\xE1\x82\xF1\x82\xAC\x82\xE7\x82\xB7\x81\xF4", /* ♪にゃんぎらす♪ */
        "\x83X\x81[\x83U\x83\x93\x81\x9A\x82\xAD\x82\xDD\x82\xB1",           /* スーザン★くみこ */
    };
    /* .rodata 0x86A4 (strings .data 0x41990-0x419DF) */
    const char* licenses[PAD_MAX_CONTROLLERS] = {
        "\x82r\x82r\x8B\x89\x83\x89\x83"
        "C\x83Z\x83\x93\x83X", /* ＳＳ級ライセンス */
        "\x83}\x83X\x83^\x81[\x83\x89\x83"
        "C\x83Z\x83\x93\x83X", /* マスターライセンス */
        "\x83p\x83"
        "C\x83\x8D\x83"
        "b\x83g\x8C\xF3\x95\xE2\x90\xB6", /* パイロット候補生 */
        "\x82R\x82Q\x8B\x89\x83\x89\x83"
        "C\x83Z\x83\x93\x83X", /* ３２級ライセンス */
    };
    char name[0x11];
    FontSprite sprite;
    s32 i;
    s32 entry;
    s32 index;
    s32 mark_x;
    s32 text_x;

    entry = 0;
    index = 0;
    mark_x = 0x18;
    text_x = 0x43;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (i == ax_link_get_own_player()) {
            entry++;
            index++;
            continue;
        }
        if (ax_link_player_present((u8)i) == 0) {
            continue;
        }
        mem_set_fast(name, 0, sizeof(name));
        sprite = g_font_sprite_default;
        sprite.id = 0x9E14;
        sprite_grid_set(0, 0, 0x18, 0x14, 2, 2);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)(entry % 2), (s16)(entry / 2));
        sprite.x = (f32)mark_x;
        sprite.y = 258.0f;
        sprite_put(&sprite);
        strncpy(name, names[index], 0x10);
        sprite = g_font_sprite_default;
        sprite.id = 0xC;
        sprite.flags = 5;
        sprite.x = (f32)mark_x;
        sprite.y = 304.0f;
        sprite_put_frame(&sprite, 85.0f, 31.0f, 8.0f, 8.0f);
        font_print_reset();
        font_print_set_pos((f32)text_x, 309.0f);
        font_print_set_align(1);
        font_print_set_scale(0.41666666f, 0.41666666f);
        font_print_set_space_scale(0.5f);
        font_print_set_style(2);
        font_print_add_flags(0xC0000000);
        font_print_fit_width(name, 80.0f);
        font_print_reset();
        font_print_set_pos((f32)text_x, 320.0f);
        font_print_set_align(1);
        font_print_set_scale(0.375f, 0.375f);
        font_print_set_space_scale(0.5f);
        font_print_set_style(2);
        font_print_add_flags(0xC0000000);
        font_print_fit_width(licenses[index], 80.0f);
        mark_x += 0x57;
        text_x += 0x57;
        entry++;
        index++;
    }
}
