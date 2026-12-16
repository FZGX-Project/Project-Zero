/* test_fzc_file.c - the machine state files of the arcade controls explanation (operation/op_fzc_<name>.bin)
 * converted into native Car records (main/fzc_file.c).
 *
 * Always: synthetic files (every byte different, made here) are converted and every field is compared with an
 * independent reading of the big-endian bytes through a table of (console offset, element size, count, native
 * offset); the table is checked to cover every byte of each record except the pointers. The pointer rules of
 * fzc_file.h (track_node / track_t, the query order, NULL segments, Car pointers untouched) and the record copies
 * (pointers into the destination) are checked too.
 * With FZGX_DATA=<extracted data folder>: every operation/op_fzc_<name>.bin of the disc is converted and checked
 * the same way. The GameCube disc GFZE01 has none (the controls explanation is left from the arcade version), which
 * the test reports. */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "main/fzc_file.h"

static int s_failures;
static const char* s_ctx = "";

#define CHECK(cond)                                                                         \
  do {                                                                                      \
    if (!(cond)) {                                                                          \
      if (s_failures++ < 50) {                                                              \
        fprintf(stderr, "%s: %s:%d: CHECK(%s) failed\n", s_ctx, __FILE__, __LINE__, #cond); \
      }                                                                                     \
    }                                                                                       \
  } while (0)

/* ------------------------------------------------------------------------------------------------
 * Field tables: console offset, element size (1, 2, 4), element count, native offset
 * --------------------------------------------------------------------------------------------- */

typedef struct Field {
  u32 con;
  u32 size;
  u32 count;
  size_t nat;
} Field;

typedef struct Table {
  Field fields[256];
  int num;
} Table;

static void add(Table* t, u32 con, u32 size, u32 count, size_t nat) {
  if (t->num < (int)(sizeof(t->fields) / sizeof(t->fields[0]))) {
    t->fields[t->num].con = con;
    t->fields[t->num].size = size;
    t->fields[t->num].count = count;
    t->fields[t->num].nat = nat;
    t->num++;
  } else {
    CHECK(!"field table full");
  }
}

#define W(t, con, type, member) add((t), (con), 4, 1, offsetof(type, member))
#define H(t, con, type, member) add((t), (con), 2, 1, offsetof(type, member))
#define B(t, con, type, member) add((t), (con), 1, 1, offsetof(type, member))
#define BYTES(t, con, n, type, member) add((t), (con), 1, (n), offsetof(type, member))
#define WORDS(t, con, n, type, member) add((t), (con), 4, (n), offsetof(type, member))
#define V(t, con, type, member) WORDS(t, con, 3, type, member)
#define M(t, con, type, member) WORDS(t, con, 12, type, member)

static void car_table(Table* t) {
  int i;

  W(t, 0x000, Car, flags);
  H(t, 0x004, Car, index);
  H(t, 0x006, Car, machine);
  WORDS(t, 0x008, 13, Car, mass); /* mass .. camera_up_follow */
  BYTES(t, 0x03C, 0x20, Car, name);
  BYTES(t, 0x05C, 0x20, Car, unused_05C);
  V(t, 0x07C, Car, pos);
  V(t, 0x088, Car, prev_pos);
  V(t, 0x094, Car, momentum);
  V(t, 0x0A0, Car, angular_momentum);
  V(t, 0x0AC, Car, inertia);
  V(t, 0x0B8, Car, local_momentum);
  W(t, 0x0C4, Car, local_push_x);
  W(t, 0x0C8, Car, local_push_z);
  V(t, 0x0CC, Car, steer_frame_momentum);
  W(t, 0x0D8, Car, max_speed);
  W(t, 0x0DC, Car, start_boost_charge);
  V(t, 0x0E0, Car, unk_0E0);
  M(t, 0x0EC, Car, orientation);
  M(t, 0x11C, Car, prev_orientation);
  M(t, 0x14C, Car, body_mtx);
  WORDS(t, 0x17C, 3, Car, speed); /* speed, air_pitch, energy */
  H(t, 0x188, Car, camera_course_lock);
  B(t, 0x18A, Car, boost_timer);
  B(t, 0x18B, Car, boost_burn_timer);
  W(t, 0x18C, Car, boost_lift);
  W(t, 0x190, Car, spin_attack_turn);
  H(t, 0x194, Car, spin_attack_step);
  B(t, 0x196, Car, spin_attack_dir);
  B(t, 0x197, Car, brake_frames);
  WORDS(t, 0x198, 12, Car, wall_push_max); /* wall_push_max, wall_push_min, wall_push, ground_up */
  W(t, 0x1C8, Car, ground_proximity);
  W(t, 0x1CC, Car, ground_node);
  W(t, 0x1D0, Car, ground_node_t);
  V(t, 0x1D4, Car, ground_point);
  V(t, 0x1E0, Car, frame_start_pos);
  WORDS(t, 0x1EC, 9, Car, strafe_bank_sum); /* strafe_bank_sum .. prev_input_steer */
  H(t, 0x210, Car, race_score);
  B(t, 0x212, Car, attack_kos);
  B(t, 0x213, Car, wall_hits);
  H(t, 0x214, Car, respawn_timer);
  B(t, 0x216, Car, wall_bounce_timer);
  B(t, 0x217, Car, boost_count);
  WORDS(t, 0x218, 10, Car, flags3); /* flags3 .. throttle_decay */
  B(t, 0x240, Car, throttle_fade_frame);
  B(t, 0x241, Car, throttle_fade_len);
  BYTES(t, 0x242, 2, Car, pad_242);
  for (i = 0; i < 4; i++) {
    size_t n = offsetof(Car, contact_points) + (size_t)i * sizeof(CarContactPoint);
    u32 c = 0x244 + (u32)i * 0x5C;
    add(t, c + 0x00, 4, 1, n + offsetof(CarContactPoint, flags));
    add(t, c + 0x04, 4, 1, n + offsetof(CarContactPoint, unk_04));
    add(t, c + 0x08, 4, 15,
        n + offsetof(CarContactPoint, local_pos)); /* local_pos, prev_pos, pos, spring_dir, normal */
    add(t, c + 0x44, 4, 2, n + offsetof(CarContactPoint, spring_depth)); /* spring_depth, spring_len */
    add(t, c + 0x4C, 4, 3, n + offsetof(CarContactPoint, force));
    add(t, c + 0x58, 4, 1, n + offsetof(CarContactPoint, spring_force));
  }
  for (i = 0; i < 4; i++) {
    add(t, 0x3B4 + (u32)i * 0x30, 4, 12, offsetof(Car, wall_corners) + (size_t)i * sizeof(CarWallCorner));
  }
  BYTES(t, 0x474, 4, Car, player); /* player .. grip_hold_len */
  W(t, 0x478, Car, drag);
  W(t, 0x47C, Car, frames_since_reset);
  BYTES(t, 0x480, 4, Car, side_attack_timer); /* side_attack_timer .. air_frames */
  /* 0x484 .. 0x49F: pointers */
  V(t, 0x4A0, Car, effect_point);
  W(t, 0x4AC, Car, last_damage);
  H(t, 0x4B0, Car, strafe_roll);
  B(t, 0x4B2, Car, dash_boost_count);
  B(t, 0x4B3, Car, retire_noted);
  V(t, 0x4B4, Car, ahead_dir);
  BYTES(t, 0x4C0, 6, Car, ahead_lock_timer); /* ahead_lock_timer .. car_hit_grace_timer */
  H(t, 0x4C6, Car, boost_lock_timer);
  V(t, 0x4C8, Car, car_hit_sweep_start);
  WORDS(t, 0x4D4, 3, Car, body_yaw_target); /* body_yaw_target .. boost_burn_factor */
  H(t, 0x4E0, Car, wreck_kick_frames);
  BYTES(t, 0x4E2, 2, Car, pad_4E2);
  WORDS(t, 0x4E4, 6, Car, wreck_turn); /* wreck_turn, wreck_spin */
  W(t, 0x4FC, Car, ground_zone_flags);
  V(t, 0x500, Car, last_hit_push);
  BYTES(t, 0x50C, 4, Car, ground_branch);     /* ground_branch .. no_probe_hold */
  WORDS(t, 0x510, 4, Car, car_hit_radius);    /* car_hit_radius .. respawn_t_step */
  WORDS(t, 0x520, 24, Car, respawn_from_mtx); /* respawn_from_mtx, respawn_from_body_mtx */
  WORDS(t, 0x580, 4, Car, side_grip_force);   /* side_grip_force, coli_radius, half_width, flags2 */
  BYTES(t, 0x590, 4, Car, control_mode);      /* control_mode .. no_damage_timer */
  WORDS(t, 0x594, 3, Car, respawn_to_mtx);    /* the file ends inside respawn_to_mtx */
}

static void time_fields(Table* t, u32 con, size_t nat) {
  add(t, con + 0x0, 4, 2, nat + offsetof(CarTime, frames)); /* frames, frac */
  add(t, con + 0x8, 1, 2, nat + offsetof(CarTime, min));    /* min, sec */
  add(t, con + 0xA, 2, 1, nat + offsetof(CarTime, msec));
}

static void course_table(Table* t) {
  int i;

  WORDS(t, 0x000, 26, CarCourse, mtx);       /* mtx, scale, flat_width, height, origin, forward, up */
  WORDS(t, 0x068, 5, CarCourse, half_width); /* half_width, arc, center */
  W(t, 0x07C, CarCourse, seg_flags);
  WORDS(t, 0x080, 4, CarCourse, research); /* research, surface_width, seg_count, seg_index */
  /* 0x090, 0x094: pointers */
  W(t, 0x098, CarCourse, branch_count);
  WORDS(t, 0x09C, 4, CarCourse, containing_nodes);
  V(t, 0x0AC, CarCourse, search_pos);
  WORDS(t, 0x0B8, 16, CarCourse, nodes);   /* nodes, node_t, alt_nodes, alt_node_t */
  WORDS(t, 0x0F8, 3, CarCourse, distance); /* distance, lap_length, lap_distance */
  H(t, 0x104, CarCourse, angle);
  BYTES(t, 0x106, 2, CarCourse, pad_106);
  WORDS(t, 0x108, 3, CarCourse, lateral);       /* lateral, wrong_way, wrong_way_changed */
  BYTES(t, 0x114, 4, CarCourse, reverse_count); /* reverse_count, rank, unk_116, best_lap */
  WORDS(t, 0x118, 10, CarCourse, laps_done);    /* laps_done, line_crossings, seg_nodes, seg_node_t */
  W(t, 0x140, CarCourse, safe_node);
  W(t, 0x144, CarCourse, safe_node_t);
  V(t, 0x148, CarCourse, safe_pos);
  WORDS(t, 0x154, 3, CarCourse, safe_laps_done); /* safe_laps_done, safe_line_crossings, gates_left */
  for (i = 0; i < 9; i++) {
    time_fields(t, 0x160 + (u32)i * 0xC, offsetof(CarCourse, lap_times) + (size_t)i * sizeof(CarTime));
  }
  time_fields(t, 0x1CC, offsetof(CarCourse, best_lap_time));
  time_fields(t, 0x1D8, offsetof(CarCourse, total_time));
  time_fields(t, 0x1E4, offsetof(CarCourse, race_time));
  V(t, 0x1F0, CarCourse, prev_pos);
}

static void track_query_table(Table* t) {
  int i;

  for (i = 0; i < 2; i++) {
    size_t n = offsetof(CarTrackQuery, infos) + (size_t)i * sizeof(ColiTrackInfo);
    u32 c = 0x08 + (u32)i * 0x5C;
    /* count, flags, wall_hit_dropped, body_push, touched_wall_side */
    add(t, c + 0x00, 4, 7, n + offsetof(ColiTrackInfo, count));
    /* 0x1C: segs (pointers) */
    add(t, c + 0x2C, 4, 12, n + offsetof(ColiTrackInfo, width)); /* width, entry_flags, node */
  }
}

static void curve_cache_table(Table* t) {
  W(t, 0x000, CarCurveCache, depth);
  /* 0x004: segs (pointers) */
  WORDS(t, 0x02C, COLI_CURVE_CACHE_DEPTH * COLI_CURVE_CACHE_CURVES, CarCurveCache, cursors);
}

/* The table covers [0, size) once, except the given gaps (pointers); entries are in offset order. */
static void check_coverage(const Table* t, u32 size, const u32* gaps, int gap_num) {
  u32 at = 0;
  int i;
  int g = 0;

  for (i = 0; i < t->num; i++) {
    while (g < gap_num && gaps[g * 2] == at) {
      at += gaps[g * 2 + 1];
      g++;
    }
    CHECK(t->fields[i].con == at);
    at = t->fields[i].con + t->fields[i].size * t->fields[i].count;
  }
  while (g < gap_num && gaps[g * 2] == at) {
    at += gaps[g * 2 + 1];
    g++;
  }
  CHECK(at == size);
  CHECK(g == gap_num);
}

/* Every field of the native record at `nat` equals the big-endian bytes of the file at `con`. */
static void check_fields(const Table* t, const u8* nat, const u8* con) {
  int i;
  u32 k;

  for (i = 0; i < t->num; i++) {
    const Field* f = &t->fields[i];
    for (k = 0; k < f->count; k++) {
      const u8* n = nat + f->nat + k * f->size;
      const u8* c = con + f->con + k * f->size;
      if (f->size == 4) {
        u32 v;
        memcpy(&v, n, 4);
        CHECK(v == read_be_u32(c));
      } else if (f->size == 2) {
        u16 v;
        memcpy(&v, n, 2);
        CHECK(v == read_be_u16(c));
      } else {
        CHECK(*n == *c);
      }
    }
  }
}

static int all_zero(const void* p, size_t n) {
  const u8* b = p;
  size_t i;

  for (i = 0; i < n; i++) {
    if (b[i] != 0) {
      return 0;
    }
  }
  return 1;
}

/* ------------------------------------------------------------------------------------------------
 * One file
 * --------------------------------------------------------------------------------------------- */

static Table s_car_t, s_course_t, s_track_query_t, s_curve_cache_t;

/* Converts a file of FZC_FILE_SIZE bytes as operation_menu_init does and checks the records. */
static void check_file(const u8* file) {
  Car* car = calloc(1, sizeof(Car));
  CarCourse* course = calloc(1, sizeof(CarCourse));
  CarTrackQuery* track_queries = calloc(FZC_FILE_TRACK_QUERY_NUM, sizeof(CarTrackQuery));
  CarCurveCache* curve_cache = calloc(1, sizeof(CarCurveCache));
  CarCourse* course2 = calloc(1, sizeof(CarCourse));
  CarTrackQuery* track_query_copy = calloc(1, sizeof(CarTrackQuery));
  int j;

  if (car == NULL || course == NULL || track_queries == NULL || curve_cache == NULL || course2 == NULL ||
      track_query_copy == NULL) {
    CHECK(!"out of memory");
    return;
  }
  fzc_file_read_car(car, file);
  fzc_file_read_course(course, file + FZC_FILE_COURSE_OFFSET);
  for (j = 0; j < FZC_FILE_TRACK_QUERY_NUM; j++) {
    fzc_file_read_track_query(&track_queries[j],
                              file + FZC_FILE_TRACK_QUERY_OFFSET + (u32)j * FZC_FILE_TRACK_QUERY_SIZE);
  }
  fzc_file_read_curve_cache(curve_cache, file + FZC_FILE_CURVE_CACHE_OFFSET);

  /* the values */
  check_fields(&s_car_t, (const u8*)car, file);
  check_fields(&s_course_t, (const u8*)course, file + FZC_FILE_COURSE_OFFSET);
  for (j = 0; j < FZC_FILE_TRACK_QUERY_NUM; j++) {
    check_fields(&s_track_query_t, (const u8*)&track_queries[j],
                 file + FZC_FILE_TRACK_QUERY_OFFSET + (u32)j * FZC_FILE_TRACK_QUERY_SIZE);
  }
  check_fields(&s_curve_cache_t, (const u8*)curve_cache, file + FZC_FILE_CURVE_CACHE_OFFSET);

  /* Car: pointers and everything after the file's 0x5A0 bytes untouched (0); respawn_to_mtx only its first row's
   * first three floats */
  CHECK(car->cpu == NULL && car->curve_cache == NULL && car->course == NULL);
  for (j = 0; j < 4; j++) {
    CHECK(car->track_queries[j] == NULL);
  }
  CHECK(car->respawn_to_mtx[0][3] == 0.0f && all_zero(car->respawn_to_mtx[1], sizeof(car->respawn_to_mtx[1]) * 2));
  CHECK(all_zero(&car->body_rotation, sizeof(Car) - offsetof(Car, body_rotation)));

  /* CarCourse: the followed track node */
  if ((s32)read_be_u32(file + FZC_FILE_COURSE_OFFSET + 0x0D8) >= 0) {
    CHECK(course->track_node == course->alt_nodes && course->track_t == course->alt_node_t);
  } else {
    CHECK(course->track_node == course->nodes && course->track_t == course->node_t);
  }
  /* the copy points into the destination */
  memset(course2, 0xAB, sizeof(*course2));
  fzc_file_copy_course(course2, course);
  CHECK(course2->track_node == (course->track_node == course->alt_nodes ? course2->alt_nodes : course2->nodes));
  CHECK(course2->track_t == (course->track_t == course->alt_node_t ? course2->alt_node_t : course2->node_t));
  CHECK(memcmp(course2->nodes, course->nodes, sizeof(course->nodes) * 4) == 0 &&
        course2->prev_pos.z == course->prev_pos.z);

  /* CarTrackQuery: the query's order, no segments */
  for (j = 0; j < FZC_FILE_TRACK_QUERY_NUM; j++) {
    const u8* rec = file + FZC_FILE_TRACK_QUERY_OFFSET + (u32)j * FZC_FILE_TRACK_QUERY_SIZE;
    const CarTrackQuery* u = &track_queries[j];
    int swapped = read_be_u32(rec) > read_be_u32(rec + 4);
    int k;

    CHECK(u->query.info == &u->infos[swapped ? 1 : 0]);
    CHECK(u->query.prev == &u->infos[swapped ? 0 : 1]);
    for (k = 0; k < COLI_TRACK_INFO_NUM; k++) {
      CHECK(u->infos[0].segs[k] == NULL && u->infos[1].segs[k] == NULL);
    }
    memset(track_query_copy, 0xCD, sizeof(*track_query_copy));
    fzc_file_copy_track_query(track_query_copy, u);
    CHECK(track_query_copy->query.info == &track_query_copy->infos[swapped ? 1 : 0]);
    CHECK(track_query_copy->query.prev == &track_query_copy->infos[swapped ? 0 : 1]);
    CHECK(memcmp(track_query_copy->infos, u->infos, sizeof(u->infos)) == 0);
  }
  for (j = 0; j < COLI_CURVE_CACHE_DEPTH; j++) {
    CHECK(curve_cache->segs[j] == NULL);
  }

  free(car);
  free(course);
  free(track_queries);
  free(curve_cache);
  free(course2);
  free(track_query_copy);
}

/* ------------------------------------------------------------------------------------------------
 * Synthetic files
 * --------------------------------------------------------------------------------------------- */

static void put32(u8* p, u32 v) {
  p[0] = (u8)(v >> 24);
  p[1] = (u8)(v >> 16);
  p[2] = (u8)(v >> 8);
  p[3] = (u8)v;
}

static void check_synthetic(void) {
  static u8 file[FZC_FILE_SIZE];
  u32 i;
  int variant;

  for (variant = 0; variant < 2; variant++) {
    /* every byte different from its neighbours, offsets 256 apart differ too */
    for (i = 0; i < FZC_FILE_SIZE; i++) {
      file[i] = (u8)(i * 7u + (i >> 8) * 13u + 1u + (u32)variant * 0x55u);
    }
    /* console pointers: the query in both orders, the searched track node found or not */
    for (i = 0; i < FZC_FILE_TRACK_QUERY_NUM; i++) {
      u8* rec = file + FZC_FILE_TRACK_QUERY_OFFSET + i * FZC_FILE_TRACK_QUERY_SIZE;
      u32 base = 0x80F01000u + i * 0xE0u;
      int swapped = ((int)i + variant) & 1;
      put32(rec, base + (swapped ? 0x64u : 0x08u));
      put32(rec + 4, base + (swapped ? 0x08u : 0x64u));
    }
    put32(file + FZC_FILE_COURSE_OFFSET + 0x0D8, variant ? 0xFFFFFFFFu : 0x00000123u); /* alt_nodes[0] */
    s_ctx = variant ? "synthetic file 2" : "synthetic file 1";
    check_file(file);
  }
}

/* ------------------------------------------------------------------------------------------------
 * The disc's files
 * --------------------------------------------------------------------------------------------- */

/* The demo races of operation.c (s_segments). */
static const char* const s_names[] = {"run_stop",   "left_right", "dash_plate",       "normal_turn", "slide_turn",
                                      "drift_turn", "boost",      "boost_energy_pit", "jump"};

static int check_disc(const char* data) {
  char path[512];
  int found = 0;
  size_t i;

  for (i = 0; i < sizeof(s_names) / sizeof(s_names[0]); i++) {
    FILE* f;
    u8* file;
    long size;

    snprintf(path, sizeof(path), "%s/files/operation/op_fzc_%s.bin", data, s_names[i]);
    f = fopen(path, "rb");
    if (f == NULL) {
      continue;
    }
    found++;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    /* the console reads the file into the zeroed replay buffer: missing bytes read as 0 */
    file = calloc(1, (size_t)(size > (long)FZC_FILE_SIZE ? size : (long)FZC_FILE_SIZE));
    s_ctx = s_names[i];
    if (file == NULL || fread(file, 1, (size_t)size, f) != (size_t)size) {
      CHECK(!"cannot read the file");
    } else {
      CHECK(size >= (long)FZC_FILE_SIZE);
      check_file(file);
    }
    free(file);
    fclose(f);
  }
  return found;
}

int main(void) {
  const char* data = getenv("FZGX_DATA");
  static const u32 car_gaps[] = {0x484, 0x1C};
  static const u32 course_gaps[] = {0x090, 0x8};
  static const u32 track_query_gaps[] = {0x00, 0x8, 0x24, 0x10, 0x80, 0x10};
  static const u32 curve_cache_gaps[] = {0x004, 0x28};
  int found;

  car_table(&s_car_t);
  course_table(&s_course_t);
  track_query_table(&s_track_query_t);
  curve_cache_table(&s_curve_cache_t);
  s_ctx = "tables";
  check_coverage(&s_car_t, FZC_FILE_CAR_SIZE, car_gaps, 1);
  check_coverage(&s_course_t, FZC_FILE_COURSE_SIZE, course_gaps, 1);
  check_coverage(&s_track_query_t, FZC_FILE_TRACK_QUERY_SIZE, track_query_gaps, 3);
  check_coverage(&s_curve_cache_t, FZC_FILE_CURVE_CACHE_SIZE, curve_cache_gaps, 1);
  CHECK(FZC_FILE_SIZE == 0xC30);

  check_synthetic();
  if (s_failures != 0) {
    fprintf(stderr, "%d checks failed\n", s_failures);
    return 1;
  }
  if (data == NULL || data[0] == '\0') {
    printf("synthetic files pass; FZGX_DATA not set to a data folder: disc files skipped\n");
    return 0;
  }
  found = check_disc(data);
  if (s_failures != 0) {
    fprintf(stderr, "%d checks failed\n", s_failures);
    return 1;
  }
  if (found == 0) {
    printf(
        "synthetic files pass; the disc has no operation/op_fzc_*.bin files (GFZE01: the arcade controls "
        "explanation's data is not on the GameCube disc)\n");
  } else {
    printf("synthetic files and %d op_fzc files of the disc pass\n", found);
  }
  return 0;
}
