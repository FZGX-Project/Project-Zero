/* car_marker.h - a source file of main.rel between ax_data.c and archive.c (main_rel
 * 0x128F10-0x12A28F; no file name string in the game, the name is ours): the markers of the race
 * screens. For each screen the nearest machine behind its machine is tracked (the "chaser"); an
 * arrow sprite at the edge of the screen points at it. Over the machines of the other players
 * (and in the story mode over the first three) float plates with the player icon or rank (efcmdl
 * models), and over the ghosts their names; the winning module uses the plates too. */
/* Subsystem document: docs/game/machines.md */
#ifndef FZGX_MAIN_CAR_MARKER_H
#define FZGX_MAIN_CAR_MARKER_H

#define UNIT_main_rel_car_marker

#include "game.h"
#include "dol/avload.h"
#include "main/font.h"

/* Screens (split-screen players) whose chaser is tracked. */
#define CAR_MARKER_SCREEN_NUM 4

/* A name plate text queued into font.c's ordering table (allocated there with sprite_work_alloc) and drawn
 * by car_marker_name_draw when the table is drawn. */
typedef struct CarMarkerName {
    /* 0x00 */ FontOrderNode node; /* link of the ordering table; draw = car_marker_name_draw */
    /* 0x08 */ Mtx mtx;            /* matrix A of the plate */
    /* 0x38 */ f32 scale;          /* 1 / the size correction of the plate */
    /* 0x3C */ char name[0x14];    /* at most 16 characters */
} CarMarkerName;                   /* size = 0x50 (console) */

/* Clears the chasers (race start). */
void car_marker_init(void);
/* Once per frame: the chaser of every screen (of the machines at least 4.8 behind the screen's
 * machine (main_rel 0x8CAF4) the nearest one), or none. */
void car_marker_update(void);
/* Draws the markers of the current screen: the plates (car_marker_draw_plates), then the arrow that
 * points at the screen's chaser. */
void car_marker_draw(void);
/* Draws the plates over the other players' machines (story mode: over the first three), the own
 * machine's marker and the ghosts' names. */
void car_marker_draw_plates(void);
/* Draws one plate 1.5 above the matrix `mtx`: `mtx` in world space (view = matrix B), or with
 * `mtx_in_view` already in view space; `up` (changed: turned into view space and normalised in the
 * screen plane) turns the plate upright. The plate's on-screen size is kept between 32 and 128
 * pixels (tan_half_fovy of the projection). Shows efcmdl model 7, with `own` also model 9 and then
 * (when `model` is set) the content: `name` (queued as text) or `model`. `small` uses the smaller
 * size of the name plates and moves the plate down. */
void car_marker_draw_plate(Mtx mtx, Vec* up, char* name, f32 tan_half_fovy, GmaModel* model, u8 mtx_in_view, u8 own,
                           u8 small);
/* `racer` when the racer is driven by a player (main_rel 0x86678 gives its player), else -1. */
s8 car_marker_player_racer(s8 racer);

#endif
