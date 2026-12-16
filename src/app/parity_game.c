/* The game state of the state log (docs/TESTING.md "The state log"; parity.cpp writes it). The objects, their names
 * and their element types are the same as in tools/test/state_log.py's OBJECTS, and the recorded digests of the
 * original's state were made with the same list: keep them in step. Development only: nothing here
 * runs without --state-log. */
#include "game.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/enemy_ctrl.h"
#include "main/game_c.h"
#include "main/spline.h"

#include <stdlib.h>
#include <string.h>

#include "parity_game.h"

#define PARITY_ELEMS_MAX 64

/* The optional objects a race input switches on ("#object <name>", parity_game_enable_object), logged after the
 * standard ones: they are not in a state log without that line, so the digests recorded without them stay valid. */
static int s_parity_object_progress;
static int s_parity_object_ember;

/* One object: `count` elements of `elem_size` bytes (NULL: the element is missing, e.g. a player's machine has no
 * CarCpu). */
static void put(ParityObjectFn fn, void* ctx, const char* name, const char* type, u32 count, u32 elem_size,
                const void* const* elems) {
    fn(ctx, name, type, count, elem_size, elems);
}

static void put_one(ParityObjectFn fn, void* ctx, const char* name, const char* type, u32 size, const void* p) {
    const void* elems[1];
    elems[0] = p;
    put(fn, ctx, name, type, 1, size, elems);
}

static void put_array(ParityObjectFn fn, void* ctx, const char* name, const char* type, u32 count, u32 elem_size,
                      const void* base) {
    const void* elems[PARITY_ELEMS_MAX];
    u32 i;

    if (count > PARITY_ELEMS_MAX) {
        count = PARITY_ELEMS_MAX;
    }
    for (i = 0; i < count; i++) {
        elems[i] = base != NULL ? (const u8*)base + (size_t)i * elem_size : NULL;
    }
    put(fn, ctx, name, type, count, elem_size, elems);
}

void parity_game_objects(ParityObjectFn fn, void* ctx) {
    static u32 s_rand_seed;
    static u32 s_enemy_seed;
    static u32 s_effect_seed;
    static s16 s_countdown;
    const void* elems[PARITY_ELEMS_MAX];
    Car* cars;
    u32 num;
    u32 i;

    cars = car_get_cars();
    num = cars != NULL ? car_get_num() : 0;
    if (num > PARITY_ELEMS_MAX) {
        num = PARITY_ELEMS_MAX;
    }
    /* the frame's controls and the race state */
    put_array(fn, ctx, "pad_raw", "PADStatus", PAD_MAX_CONTROLLERS, sizeof(PADStatus), g_pad_status_raw);
    put_array(fn, ctx, "pad_control_f", "PadControlF", PAD_MAX_CONTROLLERS, sizeof(PadControlF), g_pad_control_f);
    s_rand_seed = g_rand_seed;
    put_one(fn, ctx, "rand_seed", "u32", sizeof(u32), &s_rand_seed);
    s_enemy_seed = enemy_get_rand_seed();
    put_one(fn, ctx, "enemy_rand_seed", "u32", sizeof(u32), &s_enemy_seed);
    s_effect_seed = effect_get_rand_seed();
    put_one(fn, ctx, "effect_rand_seed", "u32", sizeof(u32), &s_effect_seed);
    put_one(fn, ctx, "frame_counter", "s32", sizeof(s32), &g_frame_counter);
    put_one(fn, ctx, "submode", "s16", sizeof(s16), &g_game_submode);
    put_one(fn, ctx, "race_state", "s16", sizeof(s16), &g_game_race_state);
    s_countdown = (s16)game_get_countdown();
    put_one(fn, ctx, "countdown", "s16", sizeof(s16), &s_countdown);
    put_one(fn, ctx, "game_settings", "GameSettings", sizeof(GameSettings), &g_game_settings);
    /* the machines */
    put_array(fn, ctx, "cars", "Car", num, sizeof(Car), cars);
    for (i = 0; i < num; i++) {
        elems[i] = cars[i].course;
    }
    put(fn, ctx, "course", "CarCourse", num, sizeof(CarCourse), elems);
    for (i = 0; i < num; i++) {
        elems[i] = cars[i].cpu;
    }
    put(fn, ctx, "cpu", "CarCpu", num, sizeof(CarCpu), elems);
    /* the model detail level each machine is drawn with this frame (SelMachineModel.model_slot, car.c's
     * car_model_select_lod: effects, the pilots' animation and the effect seed depend on it) */
    for (i = 0; i < num; i++) {
        SelMachineModel* model = car_model_get((s8)i);

        elems[i] = model != NULL ? &model->model_slot : NULL;
    }
    put(fn, ctx, "car_lod", "s16", num, sizeof(s16), elems);
    /* the cameras */
    put_array(fn, ctx, "cameras", "Camera", CAMERA_GAME_NUM, sizeof(Camera), camera_get_game_cameras());
    /* optional: the game progress (unlocks, tickets, story clears and best times, records: the rewards of a story
     * mission, tests/parity/sweep.json's story scenarios) */
    if (s_parity_object_progress) {
        put_one(fn, ctx, "progress", "GameProgress", sizeof(GameProgress), &g_game_progress);
    }
    /* optional: the ember particles of the background types 11 and 12 (spline.c EmberWork, the background's work
     * block; only for a course with such a background) */
    if (s_parity_object_ember) {
        put_one(fn, ctx, "ember", "EmberWork", sizeof(EmberWork), g_bg_work.work);
    }
}

/* An optional object of the state log (race input line "#object <name>"); 0 for an unknown name. */
int parity_game_enable_object(const char* name) {
    if (strcmp(name, "progress") == 0) {
        s_parity_object_progress = 1;
        return 1;
    }
    if (strcmp(name, "ember") == 0) {
        s_parity_object_ember = 1;
        return 1;
    }
    return 0;
}

/* Machine `index` of the race (NULL: none). */
void* parity_game_car(int index) {
    Car* cars = car_get_cars();

    return cars != NULL && index >= 0 && index < car_get_num() ? &cars[index] : NULL;
}

/* The current submode (SMD_*; printed while the comparison waits for race frame 0). */
int parity_game_submode(void) { return g_game_submode; }

/* game.c's race state (SMD_GAME_*, -1 before the race). */
int parity_game_race_state(void) { return g_game_race_state; }

/* Race frame 0 (parity_game.h PARITY_ALIGN_*): the first frame of the start countdown (its counter at 419; the frames
 * between the race start and the countdown depend on how fast the countdown's movie loads), of the race start (game.c's
 * race state SMD_GAME_RACE_START; the submode stays SMD_GAME_TOP during the race), of the race (SMD_GAME_RACE), or of
 * the race start of the title's attract demo. */
int parity_game_aligned(int kind) {
    const int title = g_game_mode == MD_TITLE;

    switch (kind) {
        case PARITY_ALIGN_COUNTDOWN:
            return !title && g_game_race_state == SMD_GAME_RACE_START && game_get_countdown() == 419;
        case PARITY_ALIGN_RACE_START:
            return !title && g_game_race_state == SMD_GAME_RACE_START;
        case PARITY_ALIGN_RACE:
            return !title && g_game_race_state == SMD_GAME_RACE;
        case PARITY_ALIGN_TITLE:
            return title && g_game_race_state == SMD_GAME_RACE_START;
        default:
            return 0;
    }
}

/* The PADRead of the main loop (pad_read's buffer s_pad_status, a static of _prolog.c) and not the one of the retrace
 * callback (pad_poll_buttons, a buffer on its stack): the buffer's address itself, so that the check does not depend
 * on where the linker puts the statics (in the checking build, docs/OUT_OF_BOUNDS.md, they lie far apart). */
int parity_game_is_frame_read(const void* status) {
    return status == (const void*)pad_get_main_read_buffer();
}

/* The values a race input can set ("<frame> poke <name> <value>"); 0 for an unknown name. */
int parity_game_poke(const char* name, u32 value) {
    if (strcmp(name, "rand_seed") == 0) {
        g_rand_seed = value;
    } else if (strcmp(name, "enemy_rand_seed") == 0) {
        enemy_set_rand_seed(value);
    } else if (strcmp(name, "car_lod_cost") == 0) {
        car_set_lod_costs((u16)value);
    } else if (strcmp(name, "effect_rand_seed") == 0) {
        effect_set_rand_seed(value);
    } else if (strcmp(name, "frame_counter") == 0) {
        g_frame_counter = (s32)value;
    } else if (strcmp(name, "car_debug_keys") == 0) {
        car_set_debug_keys((u8)value);
    } else if (strcmp(name, "progress_diamond") == 0) {
        /* the Diamond cup and the Master class (GameProgressExtra, PROGRESS_UNLOCK_*) and the AX courses bought
         * (GameProgress.ax_courses): the menus of the parity sweep (tests/parity/sweep.json) */
        g_game_progress.extra.diamond_cup = (u8)value;
    } else if (strcmp(name, "progress_master") == 0) {
        g_game_progress.extra.master_class = (u8)value;
    } else if (strcmp(name, "progress_ax") == 0) {
        g_game_progress.ax_courses = value;
    } else if (strcmp(name, "progress_story_n") == 0) {
        /* the story chapters playable on Normal, Hard and Very Hard (GameProgress.story[0..2].chapters_unlocked, bit
         * 0x8000 >> chapter): the menus of the parity sweep's story scenarios (tests/parity/sweep.json) */
        g_game_progress.story[0].chapters_unlocked = (u16)value;
    } else if (strcmp(name, "progress_story_h") == 0) {
        g_game_progress.story[1].chapters_unlocked = (u16)value;
    } else if (strcmp(name, "progress_story_vh") == 0) {
        g_game_progress.story[2].chapters_unlocked = (u16)value;
    } else if (strncmp(name, "cpu_start_delay_", 16) == 0) {
        /* machine N's start delay (CarCpu.start_delay; 0xFF: not drawn yet, enemy_ctrl.c draws it with the course marks
         * at the start): in story missions the rivals draw it in the frame that seeds the computer drivers' random
         * numbers from the clock (game_start_race -> enemy_ctrl_reset), before race frame 0; held at 0xFF, they draw it
         * again from the pinned seed (tests/parity/race_story_*.txt). A machine without computer driver: nothing. */
        Car* car = (Car*)parity_game_car((int)strtol(name + 16, NULL, 10));

        if (car != NULL && car->cpu != NULL) {
            car->cpu->start_delay = (u8)value;
        }
    } else if (strncmp(name, "progress_", 9) == 0) {
        /* the unlocked pilots and custom parts (GameProgress.pilots_unlocked, parts_unlocked[0..1]), each u64 as the
         * console's two big-endian words: "progress_pilots_hi" / "_lo", "progress_parts0_hi" ... "progress_parts1_lo"
         * (the original's menus to a garage machine: the pins open them) */
        static const char* const kWords[] = {"pilots", "parts0", "parts1"};
        u64* fields[] = {&g_game_progress.pilots_unlocked, &g_game_progress.parts_unlocked[0],
                         &g_game_progress.parts_unlocked[1]};
        size_t i;
        for (i = 0; i < sizeof(kWords) / sizeof(kWords[0]); i++) {
            size_t n = strlen(kWords[i]);
            if (strncmp(name + 9, kWords[i], n) == 0 && name[9 + n] == '_') {
                const char* half = name + 10 + n;
                if (strcmp(half, "hi") == 0) {
                    *fields[i] = (*fields[i] & 0xFFFFFFFFu) | ((u64)value << 32);
                    return 1;
                }
                if (strcmp(half, "lo") == 0) {
                    *fields[i] = (*fields[i] & ~(u64)0xFFFFFFFFu) | value;
                    return 1;
                }
            }
        }
        return 0;
    } else {
        return 0;
    }
    return 1;
}
