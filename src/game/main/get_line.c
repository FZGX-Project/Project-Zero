/* get_line.c - recording the driving lines of the computer machines (main.rel 0x106EB0-0x1078FF; .rodata
 * 0x7A48-0x7AB7, .data 0x3F428-0x3F50F, .bss 0x86EC0-0x86ECF). A development tool: get_line_record writes
 * the lateral position of the first machine into a driving line of enemy_ctrl.c ("il") at every course
 * point (1/512 of the course length) it reaches and prints the values it uses; a camera mode follows the
 * recorded line with get_line_get_frame. */
/* Subsystem document: docs/game/drivers.md */

#include "game.h"
#include "main/get_line.h"
#include "dol/mathutil.h"
#include "main/car.h"
#include "main/coli.h"
#include "main/driver.h"
#include "main/enemy_ctrl.h"
#include "main/stcoli.h"

/* State of the recording (.bss 0x86EC0; dtk splits it in four symbols because the functions address
 * some fields directly). */
typedef struct GetLineWork {
    /* 0x00 */ s8 (*lines)[ENEMY_LINE_POINT_NUM]; /* "il": the driving lines of enemy_ctrl.c (lateral positions
                                                     in 1/256 of the surface width, ENEMY_LINE_SKIP: none) */
    /* 0x04 */ u8 active;                         /* the lines are taken (get_line_record ran) */
    /* 0x05 */ u8 unk_05;                         /* cleared when the recording starts; never read */
    /* 0x06 */ u8 unk_06;                         /* cleared when the recording starts; never read */
    /* 0x07 */ u8 line;                           /* the driving line being recorded */
    /* 0x08 */ f32 point;                         /* the course point of the last recorded value (a whole number) */
    /* 0x0C */ u16 point_index;                   /* the same as an index into the line */
    /* 0x0E */ s8 value;                          /* the last recorded value */
} GetLineWork;                                    /* size = 0x10 */

/* .data 0x3F428: set to -1 when the recording starts; nothing reads it. */
static s16 s_get_line_unk_3F428 = -1;

static GetLineWork s_get_line;

/* Moves the translation of matrix A by `d` along its column `axis` (0: x, 1: y). The original writes this
 * out with fused multiply-adds (fmadds). */
static inline void get_line_mtxA_move(s32 axis, f32 d) {
    f32(*m)[4] = mathutil_scratch()->mtxa;

    m[0][3] = fmaf(m[0][axis], d, m[0][3]);
    m[1][3] = fmaf(m[1][axis], d, m[1][3]);
    m[2][3] = fmaf(m[2][axis], d, m[2][3]);
}

/* Called every frame with machine 0 while the debug keys are on (game.c, winning.c): the first call
 * takes the driving lines; then, except for computer machines, it prints the values and writes the
 * lateral value at each new course point. */
/* @orig main_rel 0x00106EB0 */
void get_line_record(Car* car) {
    CarCourse* course;
    ColiSegment seg;
    f32 aspect;
    f32 width;
    s8 value;
    f32 point;

    if (!s_get_line.active) {
        course = car->course;
        if (s_get_line.lines != NULL) {
            GAME_PANIC_AT("get_line.c", 59, "get_line.c: il is already used.");
        }
        s_get_line.lines = enemy_ctrl_get_lines();
        s_get_line.unk_05 = 0;
        s_get_line.unk_06 = 0;
        s_get_line.line = 0;
        /* port: the original converts with the FPSCR rounding mode set to round toward -infinity */
        s_get_line.point = (f32)(s32)floorf(course->lap_distance * g_course_units_per_length);
        s_get_line.point_index = 0;
        s_get_line_unk_3F428 = -1;
        (void)s_get_line_unk_3F428; /* port: never read by the game; silences -Wunused-but-set-global */
        s_get_line.active = TRUE;
    }
    if (car->flags & CAR_FLAG_CPU) {
        return;
    }

    course = car->course;
    /* CarCourse starts with a copy of the ColiSegment under the machine (same layout, asserted in car.c);
     * port: the original passes the CarCourse itself, a local copy avoids the pointer pun */
    memcpy(&seg, course, sizeof(seg));
    width = coli_seg_get_surface_width(&seg, &aspect);
    /* port: rounded toward -infinity as above; the original converts the integer to a float and back
     * (fctiwz) before it keeps the low byte */
    value = (s8)(s32)(f32)(s32)floorf((f32)(256.0 * (course->lateral / width)));

    print_locate(1, 30);
    print_printf("rel_xpos: %6.2f\n", course->lateral);
    print_printf("   scale: %6.2f\n", aspect);
    print_printf("   width: %6.2f\n", width);
    print_printf("    OUT?: %s\n", (course->seg_flags & COLI_SEG_FLAG_OUTSIDE) ? "TRUE " : "FALSE");
    if ((course->seg_flags & COLI_SEG_SHAPE_FLAT) || aspect == 0.0f) {
        print_puts("\n\n");
    } else if (course->seg_flags & COLI_SEG_SHAPE_ROUND) {
        print_printf("  hcylin: %6.2f\n\n", course->arc);
    } else if (course->seg_flags & COLI_SEG_FLAG_STADIUM) {
        print_printf("   scl_x: %6.2f\n", course->flat_width);
        print_printf("   scl_y: %6.2f\n", course->height);
    } else {
        GAME_PANIC_AT("get_line.c", 111, "???\n");
    }
    print_printf("     val: %4d\n", value);

    /* Store the value when the course point changes. */
    point = (f32)(s32)floorf(course->lap_distance * g_course_units_per_length);
    if (point != s_get_line.point) {
        s_get_line.point = point;
        s_get_line.point_index = (u16)(s32)point;
        s_get_line.lines[s_get_line.line][s_get_line.point_index] = value;
        s_get_line.value = value;
    }
}

/* Gives the driving lines back when a recording ran (car.c, when the machines are freed). */
/* @orig main_rel 0x001071C0 */
void get_line_release(void) {
    if (s_get_line.active) {
        s_get_line.active = FALSE;
        s_get_line.lines = NULL;
    }
}

/* Point `index` of the recorded line placed on the course: searches the track at that course point, takes
 * one of the found segments (the first one if it is alone, else one of the others chosen by the line
 * number), and moves the segment's frame to the lateral position recorded there (or at the last recorded
 * point before it if the point holds ENEMY_LINE_SKIP). Leaves that frame in matrix A and stores its
 * position in out_pos, the surface's up vector in out_up and the radius of the cross-section in
 * out_radius (both may be NULL). Returns the segment's COLI_SEG_FLAG_*. */
/* @orig main_rel 0x001071E8 */
static u32 get_line_calc_point(ColiWork* work, u32 index, Vec* out_pos, Vec* out_up, f32* out_radius) {
    f32(*mtxa)[4] = mathutil_scratch()->mtxa;
    f32 t;
    s32 node;
    s32 seg_index;
    ColiSegment* seg;
    f32 width;
    f32 aspect;
    f32 radius;
    s8 value;

    node = coli_track_find_node_at_dist(&t, 0, (f32)index * g_course_unit_length);
    coli_track_search_node(node, NULL, t);
    if (work->seg_count == 1) {
        seg_index = 0;
    } else {
        seg_index = s_get_line.line % (work->seg_count - 1) + 1;
    }
    seg = &work->segs[seg_index];
    width = coli_seg_get_surface_width(seg, &aspect);
    while (index != 0 && s_get_line.lines[s_get_line.line][index] == ENEMY_LINE_SKIP) {
        index--;
    }

    if (aspect == 0.0f) {
        mathutil_mtxA_sq_from_mtx(seg->mtx);
        mtxa[0][3] = seg->center.x;
        mtxa[1][3] = seg->center.y;
        mtxa[2][3] = seg->center.z;
    } else {
        mathutil_mtxA_from_mtx(seg->mtx);
    }
    if (seg->flags & COLI_SEG_FLAG_OUTSIDE) {
        aspect = -aspect;
    }

    value = s_get_line.lines[s_get_line.line][index];
    if (seg->flags & COLI_SEG_SHAPE_FLAT) {
        get_line_mtxA_move(0, (f32)(width * (value / 256.0)));
        radius = 0.0f;
    } else if (seg->flags & COLI_SEG_SHAPE_ROUND) {
        if (aspect != 1.0f) {
            mathutil_mtxA_scale_xyz(1.0f, aspect, 1.0f);
        }
        mathutil_mtxA_rotate_z((s16)(s32)(32768.0 * (seg->arc * (value / 128.0))));
        get_line_mtxA_move(1, (f32)(0.5 * -seg->width));
        radius = (f32)(0.5 * seg->width);
    } else {
        /* stadium: a flat bottom, a flat top and two half circles */
        f32 half_flat = (f32)(0.5 * (seg->flat_width / width)); /* half the flat part, in surface widths */
        f32 x = (f32)(value / 256.0);
        f32 side = (x > 0.0f) ? 1.0f : -1.0f;

        if (aspect != 1.0f) {
            mathutil_mtxA_scale_xyz(1.0f, aspect, 1.0f);
        }
        if (fabsf(x) < half_flat) {
            /* on the flat bottom */
            mathutil_mtxA_translate_xyz(x * width, (f32)(0.5 * -seg->height), 0.0f);
        } else if (fabsf(x) > 0.5 - half_flat) {
            /* on the flat top */
            mathutil_mtxA_translate_xyz((f32)(width * (0.5 * side - x)), (f32)(0.5 * seg->height), 0.0f);
        } else {
            /* on one of the half circles: from its centre, turned by the part of it that x covers */
            get_line_mtxA_move(0, (f32)(0.5 * (side * seg->flat_width)));
            mathutil_mtxA_rotate_z((s16)(s32)(32768.0f * (f32)((x - side * half_flat) / (0.5 - 2.0 * half_flat))));
            get_line_mtxA_move(1, (f32)(0.5 * -seg->height));
        }
        radius = (f32)(0.5 * seg->height);
    }

    if (out_radius != NULL) {
        *out_radius = radius;
    }
    if (out_up != NULL) {
        if ((seg->flags & (COLI_SEG_FLAG_ROUND_CLOSED | COLI_SEG_FLAG_STADIUM)) ||
            ((seg->flags & (COLI_SEG_FLAG_ROUND_OPEN | COLI_SEG_FLAG_OUTSIDE)) ==
                 (COLI_SEG_FLAG_ROUND_OPEN | COLI_SEG_FLAG_OUTSIDE) &&
             fabsf(aspect) > 0.5)) {
            /* the y axis of the frame, pointing away from the surface */
            f32 scale = (seg->flags & COLI_SEG_FLAG_OUTSIDE) ? -1.0f : 1.0f;

            out_up->x = mtxa[0][1] * scale;
            out_up->y = mtxa[1][1] * scale;
            out_up->z = mtxa[2][1] * scale;
        } else {
            *out_up = seg->up;
        }
    }
    out_pos->x = mtxa[0][3];
    out_pos->y = mtxa[1][3];
    out_pos->z = mtxa[2][3];
    return seg->flags;
}

/* The camera's frame on the recorded line (camera.c): the position, up and radius at the last recorded
 * point, the direction from the point before it to the point after it (wrapping around the line). */
/* @orig main_rel 0x0010780C */
u32 get_line_get_frame(Vec* out_pos, Vec* out_up, Vec* out_dir, f32* out_radius) {
    ColiWork* work = coli_get_work();
    s32 prev;
    s32 next;
    Vec prev_pos;
    Vec next_pos;

    prev = s_get_line.point_index - 1;
    if (prev < 0) {
        prev = ENEMY_LINE_POINT_NUM - 1;
    }
    get_line_calc_point(work, prev, &prev_pos, NULL, NULL);
    /* the original wraps this one without a branch (a mask from the carry of the comparison) */
    next = s_get_line.point_index + 1;
    if (next >= ENEMY_LINE_POINT_NUM) {
        next = 0;
    }
    get_line_calc_point(work, next, &next_pos, NULL, NULL);
    out_dir->x = next_pos.x - prev_pos.x;
    out_dir->y = next_pos.y - prev_pos.y;
    out_dir->z = next_pos.z - prev_pos.z;
    mathutil_vec_normalize_len(out_dir);
    return get_line_calc_point(work, s_get_line.point_index, out_pos, out_up, out_radius);
}
