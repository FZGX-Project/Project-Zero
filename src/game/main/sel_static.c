/* sel_static.c (part) - creating and freeing the players' pilot models of the machine set-up screen
 * (main.rel 0x12D354-0x12E0B8, funcdb unit "sel_static"; the rest of sel_static.c is in archive.c). */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "main/sel_static.h"
#include "main/archive.h"
#include "main/_prolog.h"
#include "main/rob.h"
/* clang-format on */

/* One entry of the "load_rob" table: a pilot model created from its archives (rob_create), which
 * sel_robs_free must free with rob_free. */
typedef struct SelsLoadRob {
    /* 0x0 */ SelCar* car; /* NULL: free entry */
    /* 0x4 */ s32 id;      /* 0 while registered (sels_rob_arc_alloc), -1 once freed (sels_rob_arc_free) */
} SelsLoadRob;             /* size = 0x8 (console) */

/* s_sels_load_rob (s_sels_load_rob): "load_rob", the registered pilot models. */
static SelsLoadRob s_sels_load_rob[SELS_LOAD_ROB_NUM];

/* sels_rob_arc_alloc: registers `car` (a pilot model about to be created with rob_create) in the
 * first free entry of the load_rob table. `model` and `gma_mask` are not used. */
/* @orig main_rel 0x0012D354 */
void sels_rob_arc_alloc(s32 model, u32 gma_mask, SelCar* car) {
    s32 i;

    (void)model;
    (void)gma_mask;
    if (car == NULL) {
        GAME_PANIC_AT("sel_static.c", 904, "sels_rob_arc_alloc: Pointer is NULL.\n");
    }
    for (i = 0; i < SELS_LOAD_ROB_NUM; i++) {
        if (s_sels_load_rob[i].car == NULL) {
            s_sels_load_rob[i].car = car;
            s_sels_load_rob[i].id = 0;
            return;
        }
    }
    GAME_PANIC_AT("sel_static.c", 916, "sels_rob_arc_alloc: load_rob is full.\n");
}

/* sels_rob_arc_get_id: the id of `car`'s load_rob entry (0), -1 if it is not registered. (Inlined
 * into sel_robs_free in the original.) */
static inline s32 sels_rob_arc_get_id(SelCar* car) {
    s32 i;

    if (car == NULL) {
        GAME_PANIC_AT("sel_static.c", 925, "sels_rob_arc_get_id: Pointer is NULL.\n");
    }
    for (i = 0; i < SELS_LOAD_ROB_NUM; i++) {
        if (s_sels_load_rob[i].car == car) {
            return s_sels_load_rob[i].id;
        }
    }
    return -1;
}

/* sels_rob_arc_free: clears `car`'s load_rob entry (if it has one). (Inlined into sel_robs_free in
 * the original.) */
static inline void sels_rob_arc_free(SelCar* car) {
    s32 i;

    if (car == NULL) {
        GAME_PANIC_AT("sel_static.c", 946, "sels_rob_arc_free: Pointer is NULL.\n");
    }
    for (i = 0; i < SELS_LOAD_ROB_NUM; i++) {
        if (s_sels_load_rob[i].car == car) {
            s_sels_load_rob[i].car = NULL;
            s_sels_load_rob[i].id = -1;
            return;
        }
    }
}

/* Creates the pilot model of every player that has a machine (g_race_setup.players[i].machine != -1)
 * in cars[i] and the extra models of the machine in robs[i] (sel_rob_init), starts a "RobExec" task
 * for each of them in the event list car_tasks (ids in car_task_ids[i] and
 * rob_task_ids[i * SEL_VARIANT_NUM + n]) and, unless g_race_setup.flags has RACE_SETUP_FLAG_NO_MODELS
 * (sel_play_wait_motion returns then), the idle motion names[0]. load != 0: the models come
 * from the pilot archives (rob_create; registered with sels_rob_arc_alloc), 0: from the disc
 * (rob_create_from_disc). The machines with extra models (SEL_MACHINE_VARIANT_A / _B) use the next
 * smaller model set (gma_mask >> 1) when gma_mask asks for one of the first three model sets, in a
 * race (MD_GAME) always, elsewhere unless gma_mask is just the full model set 0x80000000.
 * name_num is not used (the original passes 1 to sel_play_wait_motion). The original inlines
 * sels_rob_arc_alloc, sel_machine_get_model, sel_machine_get_kind and sel_machine_get_variant. */
/* @orig main_rel 0x0012D404 */
void sel_robs_create(SelCar* cars, SelRob* robs, u32 gma_mask, EventList* car_tasks, s32* car_task_ids,
                     s32* rob_task_ids, s32 priority, u32 color_mask, s32 load, const char** names, s32 name_num) {
    s16 i;
    s16 j;
    s16 machine;
    s16 model;
    u32 mask;

    (void)name_num;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = g_race_setup.players[i].machine;
        mask = gma_mask;
        if (machine == -1) {
            continue;
        }
        if (machine == SEL_MACHINE_VARIANT_B && mask > 0x10000000u && (g_game_mode == MD_GAME || mask != 0x80000000u)) {
            mask >>= 1;
        }
        if (machine == SEL_MACHINE_VARIANT_A && mask > 0x10000000u && (g_game_mode == MD_GAME || mask != 0x80000000u)) {
            mask >>= 1;
        }
        model = sel_machine_get_model(machine);
        if (load != 0) {
            sels_rob_arc_alloc(model, mask, &cars[i]);
            rob_create(&cars[i], model, mask, color_mask);
        } else {
            rob_create_from_disc(&cars[i], model, mask, color_mask);
        }
        event_set_list(car_tasks);
        car_task_ids[i] = event_add("RobExec", rob_update, &cars[i], priority);
        sel_rob_init(machine, &robs[i], mask, color_mask, load);
        for (j = 0; j < sel_machine_get_kind(machine); j++) {
            if ((s16)sel_machine_get_variant(machine, j) != -1) {
                event_set_list(car_tasks);
                rob_task_ids[i * SEL_VARIANT_NUM + j] =
                    event_add("RobExec", rob_update, &robs[i].variants[j], priority);
            }
        }
        sel_play_wait_motion(i, machine, &cars[i], &robs[i], 0, names, 1);
    }
}

/* Ends what sel_robs_create started: for every player that has a machine, kills the "RobExec" tasks
 * of its pilot model cars[i] and of the extra models robs[i] (event list car_tasks; the ids become
 * -1) and frees the models (load != 0: only those registered in the load_rob table, which are then
 * unregistered). gma_mask is not used. The original inlines sel_machine_get_kind,
 * sels_rob_arc_get_id and sels_rob_arc_free. */
/* @orig main_rel 0x0012DAEC */
void sel_robs_free(SelCar* cars, SelRob* robs, u32 gma_mask, EventList* car_tasks, s32* car_task_ids, s32* rob_task_ids,
                   s32 load) {
    s16 i;
    s16 j;
    s16 machine;
    s16 kind;

    (void)gma_mask;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        machine = g_race_setup.players[i].machine;
        if (machine == -1) {
            continue;
        }
        if (car_task_ids[i] != -1) {
            event_set_list(car_tasks);
            event_kill(car_task_ids[i]);
            car_task_ids[i] = -1;
        }
        if (load != 0) {
            if (sels_rob_arc_get_id(&cars[i]) != -1) {
                rob_free(&cars[i]);
                sels_rob_arc_free(&cars[i]);
            }
        } else {
            rob_free(&cars[i]);
        }
        kind = (s16)sel_machine_get_kind(machine);
        for (j = 0; j < kind; j++) {
            if (rob_task_ids[i * SEL_VARIANT_NUM + j] != -1) {
                event_set_list(car_tasks);
                event_kill(rob_task_ids[i * SEL_VARIANT_NUM + j]);
                rob_task_ids[i * SEL_VARIANT_NUM + j] = -1;
            }
        }
        kind = (s16)sel_machine_get_kind(machine);
        for (j = 0; j < kind; j++) {
            if (load != 0) {
                if (sels_rob_arc_get_id(&robs[i].variants[j]) != -1) {
                    rob_free(&robs[i].variants[j]);
                    sels_rob_arc_free(&robs[i].variants[j]);
                }
            } else {
                rob_free(&robs[i].variants[j]);
            }
        }
    }
}
