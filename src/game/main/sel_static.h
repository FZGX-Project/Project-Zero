/* sel_static.h - funcdb unit "sel_static" of main.rel (main_rel 0x12D354-0x12E0B8): the part of
 * sel_static.c (the machine set-up screen) that creates and frees the players' pilot models ("rob")
 * and their "RobExec" tasks. The rest of sel_static.c, with its types (SelCar, SelRob,
 * SelMachineSetup, RaceSetup), is decompiled in archive.c / main/archive.h until the units are split.
 *
 * Pilot models created from their archives (rob_create) are registered in a small table
 * ("load_rob", sels_rob_arc_*) so that only those are freed with rob_free on exit. */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_MAIN_SEL_STATIC_H
#define FZGX_MAIN_SEL_STATIC_H
#define UNIT_main_rel_sel_static

#include "game.h"
#include "main/_prolog.h" /* EventList */
#include "main/archive.h" /* SelCar, SelRob */

/* Entries of the "load_rob" table (sels_rob_arc_alloc). */
#define SELS_LOAD_ROB_NUM 12

void sels_rob_arc_alloc(s32 model, u32 gma_mask, SelCar* car);
void sel_robs_create(SelCar* cars, SelRob* robs, u32 gma_mask, EventList* car_tasks, s32* car_task_ids,
                     s32* rob_task_ids, s32 priority, u32 color_mask, s32 load, const char** names, s32 name_num);
void sel_robs_free(SelCar* cars, SelRob* robs, u32 gma_mask, EventList* car_tasks, s32* car_task_ids, s32* rob_task_ids,
                   s32 load);

#endif
