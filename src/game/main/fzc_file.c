/* fzc_file.c - port: converter of the machine state files of the arcade controls explanation
 * (operation/op_fzc_<name>.bin) into native Car records; the file layout and the handling of pointers are described
 * in fzc_file.h. Every field is read big-endian at its console offset (the offset comments of car.h and
 * stcoli_types.h). */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/fzc_file.h"
/* clang-format on */

#include <string.h>

/* ------------------------------------------------------------------------------------------------
 * Typed big-endian reads at a console offset
 * --------------------------------------------------------------------------------------------- */

/* The byte at console offset `off`. */
static u8 fzc_u8(const u8* src, u32 off) { return src[off]; }
/* The signed byte at console offset `off`. */
static s8 fzc_s8(const u8* src, u32 off) { return (s8)src[off]; }
/* The big-endian u16 at console offset `off`. */
static u16 fzc_u16(const u8* src, u32 off) { return read_be_u16(src + off); }
/* The big-endian s16 at console offset `off`. */
static s16 fzc_s16(const u8* src, u32 off) { return read_be_s16(src + off); }
/* The big-endian u32 at console offset `off`. */
static u32 fzc_u32(const u8* src, u32 off) { return read_be_u32(src + off); }
/* The big-endian s32 at console offset `off`. */
static s32 fzc_s32(const u8* src, u32 off) { return read_be_s32(src + off); }
/* The big-endian f32 at console offset `off`. */
static f32 fzc_f32(const u8* src, u32 off) { return read_be_f32(src + off); }

/* The Vec (three f32) at console offset `off`. */
static void fzc_vec(Vec* dst, const u8* src, u32 off) {
    dst->x = fzc_f32(src, off);
    dst->y = fzc_f32(src, off + 4);
    dst->z = fzc_f32(src, off + 8);
}

/* `count` floats of a matrix in row order (a whole Mtx: 12). */
static void fzc_mtx(Mtx dst, const u8* src, u32 off, s32 count) {
    s32 i;

    for (i = 0; i < count; i++) {
        dst[i / 4][i % 4] = fzc_f32(src, off + (u32)i * 4);
    }
}

/* `count` big-endian s32 from console offset `off` on. */
static void fzc_s32s(s32* dst, const u8* src, u32 off, s32 count) {
    s32 i;

    for (i = 0; i < count; i++) {
        dst[i] = fzc_s32(src, off + (u32)i * 4);
    }
}

/* `count` big-endian u32 from console offset `off` on. */
static void fzc_u32s(u32* dst, const u8* src, u32 off, s32 count) {
    s32 i;

    for (i = 0; i < count; i++) {
        dst[i] = fzc_u32(src, off + (u32)i * 4);
    }
}

/* `count` big-endian f32 from console offset `off` on. */
static void fzc_f32s(f32* dst, const u8* src, u32 off, s32 count) {
    s32 i;

    for (i = 0; i < count; i++) {
        dst[i] = fzc_f32(src, off + (u32)i * 4);
    }
}

/* ------------------------------------------------------------------------------------------------
 * Car (console 0x620 bytes; the file has the first 0x5A0)
 * --------------------------------------------------------------------------------------------- */

/* CarContactPoint (0x5C bytes) */
static void fzc_read_contact_point(CarContactPoint* dst, const u8* src, u32 off) {
    dst->flags = fzc_u32(src, off + 0x00);
    dst->unk_04 = fzc_f32(src, off + 0x04);
    fzc_vec(&dst->local_pos, src, off + 0x08);
    fzc_vec(&dst->prev_pos, src, off + 0x14);
    fzc_vec(&dst->pos, src, off + 0x20);
    fzc_vec(&dst->spring_dir, src, off + 0x2C);
    fzc_vec(&dst->normal, src, off + 0x38);
    dst->spring_depth = fzc_f32(src, off + 0x44);
    dst->spring_len = fzc_f32(src, off + 0x48);
    fzc_vec(&dst->force, src, off + 0x4C);
    dst->spring_force = fzc_f32(src, off + 0x58);
}

/* CarWallCorner (0x30 bytes) */
static void fzc_read_wall_corner(CarWallCorner* dst, const u8* src, u32 off) {
    fzc_vec(&dst->local_pos, src, off + 0x00);
    fzc_vec(&dst->sweep_start, src, off + 0x0C);
    fzc_vec(&dst->pos, src, off + 0x18);
    fzc_vec(&dst->impulse, src, off + 0x24);
}

/* See fzc_file.h. Callers: operation_menu_init (title/operation.c), tests/game/test_fzc_file.c. */
void fzc_file_read_car(Car* car, const u8* src) {
    s32 i;

    car->flags = fzc_u32(src, 0x000);
    car->index = fzc_s16(src, 0x004);
    car->machine = fzc_s16(src, 0x006);
    car->mass = fzc_f32(src, 0x008);
    car->grip_limit = fzc_f32(src, 0x00C);
    car->side_grip_strength = fzc_f32(src, 0x010);
    car->turn_torque = fzc_f32(src, 0x014);
    car->strafe_turn_torque = fzc_f32(src, 0x018);
    car->strafe_thrust_angle = fzc_f32(src, 0x01C);
    car->steer_thrust_angle = fzc_f32(src, 0x020);
    car->slide_spin_damping = fzc_f32(src, 0x024);
    car->slide_grip_limit = fzc_f32(src, 0x028);
    car->drift_factor = fzc_f32(src, 0x02C);
    car->damage_factor = fzc_f32(src, 0x030);
    car->camera_turn_follow = fzc_f32(src, 0x034);
    car->camera_up_follow = fzc_f32(src, 0x038);
    memcpy(car->name, src + 0x03C, sizeof(car->name));
    memcpy(car->unused_05C, src + 0x05C, sizeof(car->unused_05C));
    fzc_vec(&car->pos, src, 0x07C);
    fzc_vec(&car->prev_pos, src, 0x088);
    fzc_vec(&car->momentum, src, 0x094);
    /* 0x0A0: angular_momentum_x_bytes[4] / angular_momentum_y / angular_momentum_z are one Vec (stcoli.c writes it as
     * floats, face.c reads the first word) */
    fzc_vec(&car->angular_momentum, src, 0x0A0);
    fzc_vec(&car->inertia, src, 0x0AC);
    fzc_vec(&car->local_momentum, src, 0x0B8);
    car->local_push_x = fzc_f32(src, 0x0C4);
    car->local_push_z = fzc_f32(src, 0x0C8);
    fzc_vec(&car->steer_frame_momentum, src, 0x0CC);
    car->max_speed = fzc_f32(src, 0x0D8);
    car->start_boost_charge = fzc_f32(src, 0x0DC);
    fzc_vec(&car->unk_0E0, src, 0x0E0);
    fzc_mtx(car->orientation, src, 0x0EC, 12);
    fzc_mtx(car->prev_orientation, src, 0x11C, 12);
    fzc_mtx(car->body_mtx, src, 0x14C, 12);
    car->speed = fzc_f32(src, 0x17C);
    car->air_pitch = fzc_f32(src, 0x180);
    car->energy = fzc_f32(src, 0x184);
    car->camera_course_lock = fzc_s16(src, 0x188);
    car->boost_timer = fzc_u8(src, 0x18A);
    car->boost_burn_timer[0] = fzc_u8(src, 0x18B);
    car->boost_lift = fzc_f32(src, 0x18C);
    car->spin_attack_turn = fzc_s32(src, 0x190);
    car->spin_attack_step = fzc_s16(src, 0x194);
    car->spin_attack_dir = fzc_u8(src, 0x196);
    car->brake_frames = fzc_u8(src, 0x197);
    fzc_vec(&car->wall_push_max, src, 0x198);
    fzc_vec(&car->wall_push_min, src, 0x1A4);
    fzc_vec(&car->wall_push, src, 0x1B0);
    fzc_vec(&car->ground_up, src, 0x1BC);
    car->ground_proximity = fzc_f32(src, 0x1C8);
    car->ground_node = fzc_s32(src, 0x1CC);
    car->ground_node_t = fzc_f32(src, 0x1D0);
    fzc_vec(&car->ground_point, src, 0x1D4);
    fzc_vec(&car->frame_start_pos, src, 0x1E0);
    car->strafe_bank_sum = fzc_f32(src, 0x1EC);
    car->strafe_bank = fzc_f32(src, 0x1F0);
    car->input_pitch = fzc_f32(src, 0x1F4);
    car->input_strafe = fzc_f32(src, 0x1F8);
    car->input_steer = fzc_f32(src, 0x1FC);
    car->input_accel = fzc_f32(src, 0x200);
    car->input_brake = fzc_f32(src, 0x204);
    car->unk_208 = fzc_f32(src, 0x208);
    car->prev_input_steer = fzc_f32(src, 0x20C);
    car->race_score = fzc_u16(src, 0x210);
    car->attack_kos = fzc_u8(src, 0x212);
    car->wall_hits = fzc_u8(src, 0x213);
    car->respawn_timer = fzc_u16(src, 0x214);
    car->wall_bounce_timer = fzc_u8(src, 0x216);
    car->boost_count = fzc_u8(src, 0x217);
    car->flags3 = fzc_u32(src, 0x218);
    car->ground_seg_flags = fzc_u32(src, 0x21C);
    car->acceleration = fzc_f32(src, 0x220);
    car->throttle_level = fzc_f32(src, 0x224);
    car->boost_level = fzc_f32(src, 0x228);
    car->top_speed = fzc_f32(src, 0x22C);
    car->boost_strength = fzc_f32(src, 0x230);
    car->boost_duration = fzc_f32(src, 0x234);
    car->side_drag = fzc_f32(src, 0x238);
    car->throttle_decay = fzc_f32(src, 0x23C);
    car->throttle_fade_frame = fzc_u8(src, 0x240);
    car->throttle_fade_len = fzc_u8(src, 0x241);
    memcpy(car->pad_242, src + 0x242, sizeof(car->pad_242));
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        fzc_read_contact_point(&car->contact_points[i], src, 0x244 + (u32)i * 0x5C);
    }
    for (i = 0; i < (s32)ARRAY_COUNT(car->wall_corners); i++) {
        fzc_read_wall_corner(&car->wall_corners[i], src, 0x3B4 + (u32)i * 0x30);
    }
    car->player = fzc_s8(src, 0x474);
    car->camera_index = fzc_s8(src, 0x475);
    car->grip_hold_timer = fzc_u8(src, 0x476);
    car->grip_hold_len = fzc_u8(src, 0x477);
    car->drag = fzc_f32(src, 0x478);
    car->frames_since_reset = fzc_u32(src, 0x47C);
    car->side_attack_timer = fzc_u8(src, 0x480);
    car->drive_frames = fzc_u8(src, 0x481);
    car->ko_count = fzc_u8(src, 0x482);
    car->air_frames = fzc_u8(src, 0x483);
    /* 0x484 cpu, 0x488 track_queries[4], 0x498 curve_cache, 0x49C course: the recording's pointers, not read */
    fzc_vec(&car->effect_point, src, 0x4A0);
    car->last_damage = fzc_f32(src, 0x4AC);
    car->strafe_roll = fzc_s16(src, 0x4B0);
    car->dash_boost_count = fzc_u8(src, 0x4B2);
    car->retire_noted = fzc_u8(src, 0x4B3);
    fzc_vec(&car->ahead_dir, src, 0x4B4);
    car->ahead_lock_timer = fzc_u8(src, 0x4C0);
    car->ahead_index = fzc_u8(src, 0x4C1);
    car->respawn_count = fzc_u8(src, 0x4C2);
    car->strafe_tap = fzc_u8(src, 0x4C3);
    car->unk_4C4 = fzc_u8(src, 0x4C4);
    car->car_hit_grace_timer = fzc_u8(src, 0x4C5);
    car->boost_lock_timer = fzc_u16(src, 0x4C6);
    fzc_vec(&car->car_hit_sweep_start, src, 0x4C8);
    car->body_yaw_target = fzc_f32(src, 0x4D4);
    car->body_yaw = fzc_f32(src, 0x4D8);
    car->boost_burn_factor = fzc_f32(src, 0x4DC);
    car->wreck_kick_frames = fzc_u16(src, 0x4E0);
    memcpy(car->pad_4E2, src + 0x4E2, sizeof(car->pad_4E2));
    fzc_vec(&car->wreck_turn, src, 0x4E4);
    fzc_vec(&car->wreck_spin, src, 0x4F0);
    car->ground_zone_flags = fzc_u32(src, 0x4FC);
    fzc_vec(&car->last_hit_push, src, 0x500);
    car->ground_branch = fzc_u8(src, 0x50C);
    car->wreck_frames = fzc_u8(src, 0x50D);
    car->cpu_takeover = fzc_u8(src, 0x50E);
    car->no_probe_hold = fzc_u8(src, 0x50F);
    car->car_hit_radius = fzc_f32(src, 0x510);
    car->car_hit_skip_mask = fzc_u32(src, 0x514);
    car->respawn_t = fzc_f32(src, 0x518);
    car->respawn_t_step = fzc_f32(src, 0x51C);
    fzc_mtx(car->respawn_from_mtx, src, 0x520, 12);
    fzc_mtx(car->respawn_from_body_mtx, src, 0x550, 12);
    car->side_grip_force = fzc_f32(src, 0x580);
    car->coli_radius = fzc_f32(src, 0x584);
    car->half_width = fzc_f32(src, 0x588);
    car->flags2 = fzc_u32(src, 0x58C);
    car->control_mode = fzc_u8(src, 0x590);
    car->unk_591 = fzc_u8(src, 0x591);
    car->ko_frames = fzc_u8(src, 0x592);
    car->no_damage_timer = fzc_u8(src, 0x593);
    /* 0x594: the file ends after the first row's first three floats of respawn_to_mtx */
    fzc_mtx(car->respawn_to_mtx, src, 0x594, 3);
}

/* ------------------------------------------------------------------------------------------------
 * CarCourse (0x1FC bytes)
 * --------------------------------------------------------------------------------------------- */

/* CarTime (0xC bytes) */
static void fzc_read_time(CarTime* dst, const u8* src, u32 off) {
    dst->frames = fzc_u32(src, off + 0x0);
    dst->frac = fzc_f32(src, off + 0x4);
    dst->min = fzc_u8(src, off + 0x8);
    dst->sec = fzc_u8(src, off + 0x9);
    dst->msec = fzc_u16(src, off + 0xA);
}

/* See fzc_file.h. Callers: operation_menu_init (title/operation.c), tests/game/test_fzc_file.c. */
void fzc_file_read_course(CarCourse* course, const u8* src) {
    s32 i;

    fzc_mtx(course->mtx, src, 0x000, 12);
    fzc_vec(&course->scale, src, 0x030);
    course->flat_width = fzc_f32(src, 0x03C);
    course->height = fzc_f32(src, 0x040);
    fzc_vec(&course->origin, src, 0x044);
    fzc_vec(&course->forward, src, 0x050);
    fzc_vec(&course->up, src, 0x05C);
    course->half_width = fzc_f32(src, 0x068);
    course->arc = fzc_f32(src, 0x06C);
    fzc_vec(&course->center, src, 0x070);
    course->seg_flags = fzc_u32(src, 0x07C);
    course->research = fzc_s32(src, 0x080);
    course->surface_width = fzc_f32(src, 0x084);
    course->seg_count = fzc_s32(src, 0x088);
    course->seg_index = fzc_s32(src, 0x08C);
    /* 0x090 track_node, 0x094 track_t: set below */
    course->branch_count = fzc_s32(src, 0x098);
    fzc_s32s(course->containing_nodes, src, 0x09C, CAR_COURSE_SEG_NUM);
    fzc_vec(&course->search_pos, src, 0x0AC);
    fzc_s32s(course->nodes, src, 0x0B8, CAR_COURSE_SEG_NUM);
    fzc_f32s(course->node_t, src, 0x0C8, CAR_COURSE_SEG_NUM);
    fzc_s32s(course->alt_nodes, src, 0x0D8, CAR_COURSE_SEG_NUM);
    fzc_f32s(course->alt_node_t, src, 0x0E8, CAR_COURSE_SEG_NUM);
    course->distance = fzc_f32(src, 0x0F8);
    course->lap_length = fzc_f32(src, 0x0FC);
    course->lap_distance = fzc_f32(src, 0x100);
    course->angle = fzc_u16(src, 0x104);
    memcpy(course->pad_106, src + 0x106, sizeof(course->pad_106));
    course->lateral = fzc_f32(src, 0x108);
    course->wrong_way = fzc_s32(src, 0x10C);
    course->wrong_way_changed = fzc_s32(src, 0x110);
    course->reverse_count = fzc_s8(src, 0x114);
    course->rank = fzc_u8(src, 0x115);
    course->unk_116 = fzc_u8(src, 0x116);
    course->best_lap = fzc_u8(src, 0x117);
    course->laps_done = fzc_s32(src, 0x118);
    course->line_crossings = fzc_s32(src, 0x11C);
    fzc_s32s(course->seg_nodes, src, 0x120, CAR_COURSE_SEG_NUM);
    fzc_f32s(course->seg_node_t, src, 0x130, CAR_COURSE_SEG_NUM);
    course->safe_node = fzc_s32(src, 0x140);
    course->safe_node_t = fzc_f32(src, 0x144);
    fzc_vec(&course->safe_pos, src, 0x148);
    course->safe_laps_done = fzc_s32(src, 0x154);
    course->safe_line_crossings = fzc_s32(src, 0x158);
    course->gates_left = fzc_u32(src, 0x15C);
    for (i = 0; i < (s32)ARRAY_COUNT(course->lap_times); i++) {
        fzc_read_time(&course->lap_times[i], src, 0x160 + (u32)i * 0xC);
    }
    fzc_read_time(&course->best_lap_time, src, 0x1CC);
    fzc_read_time(&course->total_time, src, 0x1D8);
    fzc_read_time(&course->race_time, src, 0x1E4);
    fzc_vec(&course->prev_pos, src, 0x1F0);

    /* the followed track node: the searched one exactly when it was found (car_course_update) */
    if (course->alt_nodes[0] >= 0) {
        course->track_node = course->alt_nodes;
        course->track_t = course->alt_node_t;
    } else {
        course->track_node = course->nodes;
        course->track_t = course->node_t;
    }
}

/* See fzc_file.h. Callers: operation_watch_update (title/operation.c), tests/game/test_fzc_file.c. */
void fzc_file_copy_course(CarCourse* dst, const CarCourse* src) {
    /* Record whether src followed the alt node set before the copy overwrites dst. */
    s32 alt = src->track_node == src->alt_nodes;

    memcpy(dst, src, sizeof(*dst));
    dst->track_node = alt ? dst->alt_nodes : dst->nodes;
    dst->track_t = alt ? dst->alt_node_t : dst->node_t;
}

/* ------------------------------------------------------------------------------------------------
 * CarTrackQuery (0xC0 bytes) and CarCurveCache (0x194 bytes)
 * --------------------------------------------------------------------------------------------- */

/* ColiTrackInfo (0x5C bytes); segs (0x1C) stay NULL */
static void fzc_read_track_info(ColiTrackInfo* dst, const u8* src, u32 off) {
    s32 i;

    dst->count = fzc_s32(src, off + 0x00);
    dst->flags = fzc_u32(src, off + 0x04);
    dst->wall_hit_dropped = fzc_s32(src, off + 0x08);
    fzc_vec(&dst->body_push, src, off + 0x0C);
    dst->touched_wall_side = fzc_u32(src, off + 0x18);
    for (i = 0; i < COLI_TRACK_INFO_NUM; i++) {
        dst->segs[i] = NULL;
    }
    fzc_f32s(dst->width, src, off + 0x2C, COLI_TRACK_INFO_NUM);
    fzc_u32s(dst->entry_flags, src, off + 0x3C, COLI_TRACK_INFO_NUM);
    fzc_s32s(dst->node, src, off + 0x4C, COLI_TRACK_INFO_NUM);
}

/* See fzc_file.h. Callers: operation_menu_init (title/operation.c), tests/game/test_fzc_file.c. */
void fzc_file_read_track_query(CarTrackQuery* rec, const u8* src) {
    u32 info = fzc_u32(src, 0x0);
    u32 prev = fzc_u32(src, 0x4);

    /* the query points at the record's own two infos; it swaps them every frame */
    if (info > prev) {
        rec->query.info = &rec->infos[1];
        rec->query.prev = &rec->infos[0];
    } else {
        rec->query.info = &rec->infos[0];
        rec->query.prev = &rec->infos[1];
    }
    fzc_read_track_info(&rec->infos[0], src, 0x08);
    fzc_read_track_info(&rec->infos[1], src, 0x64);
}

/* See fzc_file.h. Callers: operation_watch_update (title/operation.c), once per track query;
 * tests/game/test_fzc_file.c. */
void fzc_file_copy_track_query(CarTrackQuery* dst, const CarTrackQuery* src) {
    s32 info = src->query.info == &src->infos[1];
    s32 prev = src->query.prev == &src->infos[1];

    memcpy(dst, src, sizeof(*dst));
    dst->query.info = &dst->infos[info];
    dst->query.prev = &dst->infos[prev];
}

/* See fzc_file.h. Callers: operation_menu_init (title/operation.c), tests/game/test_fzc_file.c. */
void fzc_file_read_curve_cache(CarCurveCache* rec, const u8* src) {
    s32 i;

    rec->depth = fzc_s32(src, 0x000);
    for (i = 0; i < COLI_CURVE_CACHE_DEPTH; i++) {
        rec->segs[i] = NULL; /* 0x004 */
    }
    for (i = 0; i < COLI_CURVE_CACHE_DEPTH; i++) {
        fzc_s32s(rec->cursors[i], src, 0x02C + (u32)i * COLI_CURVE_CACHE_CURVES * 4, COLI_CURVE_CACHE_CURVES);
    }
}
