/* get_line.h - get_line.c of main.rel (main_rel 0x106EB0-0x1078FF; .rodata 0x7A48-0x7AB7, .data
 * 0x3F428-0x3F50F, .bss 0x86EC0-0x86ECF): a development tool that records the driving lines of the
 * computer machines (enemy_ctrl.c) from the first machine's lateral position while it is driven, and
 * gives a camera mode the recorded line. */
/* Subsystem document: docs/game/drivers.md */
#ifndef FZGX_MAIN_GET_LINE_H
#define FZGX_MAIN_GET_LINE_H

#define UNIT_main_rel_get_line

#include "game.h"

typedef struct Car Car;

/* g_course_units_per_length (g_course_units_per_length): 512 divided by the length of the course, set when
 * the course collision is loaded (stcoli.c coli_course_load); used by get_line_record. Defined in
 * enemy_ctrl.c (its .bss 0x7AC9C; enemy_ctrl.h declares it too). */
extern f32 g_course_units_per_length;

/* Records the lateral position of `car` (1/256 of the course surface width, from the centre) in the
 * driving line being recorded, at the course point (1/512 of the course length) the machine is on, and
 * prints the values it uses. The first call takes the driving lines of enemy_ctrl.c. Machines driven by
 * the computer are not recorded. Called every frame by game_draw for the first machine while the
 * recording is switched on (and by the winning module). */
void get_line_record(Car* car);

/* Gives the driving lines back (cars_free). */
void get_line_release(void);

/* The point of the recorded line at the last recorded course point, placed on the course: its position
 * (out_pos), the up vector of the course surface there (out_up), the direction of the line (out_dir,
 * normalised; from the previous to the next point) and the radius of the cross-section there (out_radius:
 * 0 on flat segments, half the width of round ones, half the height of stadium ones). out_up and
 * out_radius may be NULL. Leaves the frame of that point in matrix A. Returns the COLI_SEG_FLAG_* of the
 * course segment. Used by a camera mode (camera.c main_rel 0xBD54). */
u32 get_line_get_frame(Vec* out_pos, Vec* out_up, Vec* out_dir, f32* out_radius);

#endif
