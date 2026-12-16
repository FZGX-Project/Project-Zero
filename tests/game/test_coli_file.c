/* test_coli_file.c - the course collision files of the disc (stage/COLI_COURSE<nn>.lz) decompressed with
 * som_decode and converted into native structures with coli_file_convert (main/coli_file.c); checks
 * that every file converts and that the native structures are consistent: counts in sane ranges, every
 * pointer inside the native block (or NULL), floats finite, indices in range, shared structures shared,
 * values equal to the file's; broken copies of them (cut short, words overwritten) fail cleanly. Needs
 * FZGX_DATA=<extracted data folder>; skipped without one. Small synthetic files check the bounds checks,
 * the 0 offsets the console fixed up without a test, the nesting limit and the grid sizes always. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "main/coli_file.h"
#include "main/som.h"

static int s_failures;
static int s_course;

#define CHECK(cond)                                                                                         \
  do {                                                                                                      \
    if (!(cond)) {                                                                                          \
      if (s_failures++ < 50) {                                                                              \
        fprintf(stderr, "COLI_COURSE%02d: %s:%d: CHECK(%s) failed\n", s_course, __FILE__, __LINE__, #cond); \
      }                                                                                                     \
    }                                                                                                       \
  } while (0)

/* The native block of the course being checked. */
static const u8* s_base;
static u32 s_size;

static int in_block(const void* p, size_t bytes) {
  const u8* q = p;

  return q >= s_base && bytes <= s_size && (size_t)(q - s_base) <= s_size - bytes;
}

/* `n` elements at `p`: NULL or inside the block. */
#define PTR_OK(p, n) ((p) == NULL || ((n) >= 0 && in_block((p), (size_t)(n) * sizeof(*(p)))))

static int fin(f32 f) { return isfinite(f); }
static int vec_ok(const Vec* v) { return fin(v->x) && fin(v->y) && fin(v->z); }

static void* test_alloc(u32 size, void* user) {
  (void)user;
  return malloc(size);
}

static void check_keys(s32 count, const AnimCurveKey* keys) {
  s32 i;

  CHECK(count >= 0 && count < 10000);
  CHECK(PTR_OK(keys, count));
  if (keys == NULL || count <= 0 || !PTR_OK(keys, count)) {
    return;
  }
  for (i = 0; i < count; i++) {
    CHECK(fin(keys[i].time) && fin(keys[i].value) && fin(keys[i].tangent_in) && fin(keys[i].tangent_out));
  }
}

static void check_curve_set(const ColiCurveSet* set) {
  s32 i;

  CHECK(PTR_OK(set, 1));
  if (set == NULL) {
    return;
  }
  for (i = 0; i < 6; i++) {
    check_keys(set->curves[i].count, set->curves[i].keys);
  }
}

static void check_seg(const ColiTrackSeg* seg, s32 depth) {
  s32 i;

  CHECK(depth < 32);
  CHECK(PTR_OK(seg, 1));
  if (seg == NULL || depth >= 32) {
    return;
  }
  CHECK(seg->curves != NULL && PTR_OK(seg->curves, 1)); /* the console dereferences it unconditionally */
  if (seg->curves != NULL) {
    for (i = 0; i < COLI_CURVE_NUM; i++) {
      check_keys(seg->curves->counts[i], seg->curves->keys[i]);
    }
  }
  CHECK(PTR_OK(seg->wall_frame, 1));
  if (seg->wall_frame != NULL) {
    CHECK(fin(seg->wall_frame->mtx[0][3]) && fin(seg->wall_frame->mtx[2][2]) && fin(seg->wall_frame->width));
  }
  CHECK(vec_ok(&seg->scale) && vec_ok(&seg->rot) && vec_ok(&seg->pos));
  CHECK(fin(seg->wall_height_pos_x) && fin(seg->wall_height_neg_x));
  CHECK(seg->child_count >= 0 && seg->child_count < 64);
  CHECK(PTR_OK(seg->children, seg->child_count));
  if (seg->children != NULL && seg->child_count > 0) {
    for (i = 0; i < seg->child_count; i++) {
      check_seg(&seg->children[i], depth + 1);
    }
  }
}

static void check_poly(const ColiPoly* poly, s32 n) {
  s32 i;

  CHECK(fin(poly->plane.d) && vec_ok(&poly->plane.normal));
  for (i = 0; i < 2 * n; i++) {
    CHECK(vec_ok(&poly->pts[i]));
  }
}

/* A cell list of polygon / node indices: ends with a negative index; every index below `limit` (or, with
 * `polys`, the element inside the block). */
static void check_index_list(const s16* list, s32 limit, const void* polys, size_t poly_size) {
  s32 n;

  for (n = 0; n < 100000; n++) {
    CHECK(PTR_OK(&list[n], 1));
    if (!PTR_OK(&list[n], 1) || list[n] < 0) {
      break;
    }
    if (limit >= 0) {
      CHECK(list[n] < limit);
    }
    if (polys != NULL) {
      CHECK(in_block((const u8*)polys + (size_t)list[n] * poly_size, poly_size));
    }
  }
}

static void check_grid(s16* const* grid, s32 cells, s32 limit, const void* polys, size_t poly_size) {
  s32 i;

  CHECK(PTR_OK(grid, cells));
  if (grid == NULL) {
    return;
  }
  for (i = 0; i < cells; i++) {
    if (grid[i] != NULL) {
      check_index_list(grid[i], limit, polys, poly_size);
    }
  }
}

/* `tmpl` is NULL or an element of the course's templates. */
static int tmpl_ok(const ColiCourse* c, const ColiObjectTemplate* tmpl) {
  return tmpl == NULL || (c->templates != NULL && tmpl >= c->templates && tmpl < c->templates + c->template_count);
}

/* Big-endian reads of the file at offset `off` (0 when outside it). */
static const u8* s_file;
static u32 s_file_size;
static u32 fu32(u32 off) { return off + 4 <= s_file_size ? read_be_u32(s_file + off) : 0; }
static s32 fs32(u32 off) { return (s32)fu32(off); }
static s16 fs16(u32 off) { return off + 2 <= s_file_size ? read_be_s16(s_file + off) : 0; }
static f32 ff32(u32 off) { return off + 4 <= s_file_size ? read_be_f32(s_file + off) : 0.0f; }

/* Spot checks of fields of every structure type against the file (field offsets as on the console). */
static void check_against_file(const ColiCourse* c, const u8* file, u32 file_size) {
  u32 off;
  s32 i;
  s32 k;

  s_file = file;
  s_file_size = file_size;
  CHECK(c->mesh_anim_loop_start == ff32(0x00) && c->unused_10 == fs32(0x10) && c->unused_58 == fu32(0x58) &&
        c->is_loop == file[0x7D]);
  CHECK(c->node_grid_x == ff32(0xC0) && c->node_grid_nz == fs32(0xD4) && c->point_count == fu32(0xA4));
  /* the segment tree of node 0, its curves and keys */
  off = fu32(fu32(0x0C) + 8);
  if (c->track_nodes != NULL && c->track_nodes[0].seg != NULL) {
    const ColiTrackSeg* seg = c->track_nodes[0].seg;

    CHECK(seg->flags == fu32(off) && seg->child_count == fs32(off + 0xC) && seg->scale.y == ff32(off + 0x18));
    CHECK(seg->rot.z == ff32(off + 0x28) && seg->pos.z == ff32(off + 0x34) && seg->area_mask == fu32(off + 0x38));
    CHECK(seg->wall_height_pos_x == ff32(off + 0x3C) && seg->wall_height_neg_x == ff32(off + 0x40));
    CHECK(seg->branch == fs32(off + 0x4C));
    for (k = 0; seg->curves != NULL && k < COLI_CURVE_NUM; k++) {
      u32 curves = fu32(off + 4);

      CHECK(seg->curves->counts[k] == fs32(curves + (u32)k * 4));
      if (seg->curves->counts[k] > 0 && seg->curves->keys[k] != NULL) {
        u32 keys = fu32(curves + 0x24 + (u32)k * 4) + (u32)(seg->curves->counts[k] - 1) * 0x14;
        const AnimCurveKey* key = &seg->curves->keys[k][seg->curves->counts[k] - 1];

        CHECK(key->easing == fs32(keys) && key->time == ff32(keys + 4) && key->value == ff32(keys + 8));
        CHECK(key->tangent_in == ff32(keys + 0xC) && key->tangent_out == ff32(keys + 0x10));
      }
    }
    if (seg->child_count > 0 && seg->children != NULL) {
      u32 child = fu32(off + 0x10) + (u32)(seg->child_count - 1) * 0x50;

      CHECK(seg->children[seg->child_count - 1].flags == fu32(child));
      CHECK(seg->children[seg->child_count - 1].scale.x == ff32(child + 0x14));
    }
  }
  /* checkpoints of the last node */
  if (c->track_nodes != NULL && c->track_node_count > 0) {
    const ColiTrackNode* node = &c->track_nodes[c->track_node_count - 1];

    off = fu32(fu32(0x0C) + (u32)(c->track_node_count - 1) * 0xC + 4) + (u32)(node->checkpoint_count - 1) * 0x50;
    if (node->checkpoints != NULL && node->checkpoint_count > 0) {
      const ColiCheckpoint* cp = &node->checkpoints[node->checkpoint_count - 1];

      CHECK(cp->plane_end.d == ff32(off + 0x24) && cp->plane_end.normal.z == ff32(off + 0x30));
      CHECK(cp->pos_end.x == ff32(off + 0x34) && cp->dist_end == ff32(off + 0x44));
      CHECK(cp->link_start == (s8)file[off + 0x4C] && cp->link_end == (s8)file[off + 0x4D]);
    }
  }
  /* the polygons of the mesh */
  off = fu32(0x1C);
  if (c->meshes != NULL && c->mesh_count > 0) {
    const ColiMesh* m = &c->meshes[0];

    CHECK(m->grid_nx == fs32(off + 0x70) && m->cell_d == ff32(off + 0x6C) && m->flags == fu32(off + 0x104));
    CHECK(m->anim_loop_end == ff32(off + 0x10C));
    if (m->tris != NULL && m->tri_grids[0] != NULL && m->grid_nx * m->grid_nz > 0) {
      u32 tris = fu32(off + 0x24);

      CHECK(m->tris[0].plane.d == ff32(tris) && m->tris[0].verts[2].z == ff32(tris + 0x10 + 0x18 + 8));
      CHECK(m->tris[0].edge_normals[1].y == ff32(tris + 0x34 + 0xC + 4));
    }
    if (m->quads != NULL && m->quad_grids[0] != NULL && m->grid_nx * m->grid_nz > 0) {
      u32 quads = fu32(off + 0x78);

      CHECK(m->quads[0].plane.normal.x == ff32(quads + 4) && m->quads[0].pts[7].x == ff32(quads + 0x10 + 7 * 0xC));
    }
    for (k = 0; k < COLI_MESH_GRID_NUM; k++) {
      u32 grid = fu32(off + 0x28 + (u32)k * 4);
      s32 cell;

      for (cell = 0; m->tri_grids[k] != NULL && cell < m->grid_nx * m->grid_nz; cell++) {
        u32 list = fu32(grid + (u32)cell * 4);

        CHECK((list == 0) == (m->tri_grids[k][cell] == NULL));
        if (list != 0 && m->tri_grids[k][cell] != NULL) {
          CHECK(m->tri_grids[k][cell][0] == fs16(list));
        }
      }
    }
    for (k = 0; m->objs != NULL && k < (s32)m->obj_count; k++) {
      u32 obj = fu32(off + 0xD8) + (u32)k * 0x24;

      CHECK(m->objs[k].scale.y == ff32(obj + 0x1C) && m->objs[k].rot[1] == fs16(obj + 0x12));
    }
  }
  /* objects: animation, previous transform, skeleton motions, matrix */
  for (i = 0; c->objects != NULL && i < c->object_count; i++) {
    const ColiObject* o = &c->objects[i];
    u32 obj = fu32(0x54) + (u32)i * 0x40;

    CHECK(o->flags == fu32(obj) && o->area_mask == fu32(obj + 4) && o->extra_flags == (u16)fs16(obj + 0x1E));
    CHECK(o->scale.z == ff32(obj + 0x28) && o->fade == ff32(obj + 0x2C));
    if (o->anim != NULL) {
      u32 anim = fu32(obj + 0x30);

      CHECK(o->anim->end == ff32(anim + 4) && o->anim->trigger_box_mask == fu32(anim + 0x18));
      for (k = 0; k < COLI_OBJECT_ANIM_NUM; k++) {
        CHECK(o->anim->curves[k].count == fs32(anim + 0x1C + (u32)k * 0x18 + 0x10));
        if (o->anim->curves[k].count > 0 && o->anim->curves[k].keys != NULL) {
          u32 keys = fu32(anim + 0x1C + (u32)k * 0x18 + 0x14);

          CHECK(o->anim->curves[k].keys[0].value == ff32(keys + 8));
        }
      }
    }
    if (o->prev != NULL) {
      u32 prev = fu32(obj + 0x34);

      for (k = 0; k < 4; k++) {
        const ColiObjectScroll* sc = o->prev->scrolls[k];

        CHECK((fu32(prev + (u32)k * 4) == 0) == (sc == NULL));
        if (sc != NULL) {
          CHECK(sc->v == ff32(fu32(prev + (u32)k * 4) + 4));
        }
      }
    }
    if (o->skeleton != NULL && o->skeleton->motions != NULL && o->skeleton->count > 0) {
      u32 mot = fu32(fu32(obj + 0x38) + 0xC) + (u32)(o->skeleton->count - 1) * 0x1C;
      const ColiObjectMotion* mo = &o->skeleton->motions[o->skeleton->count - 1];

      CHECK(mo->end == fs32(mot + 4) && mo->motion_no == file[mot + 8] && mo->box_bit == (s8)file[mot + 0xB]);
      CHECK(o->skeleton->kind == fs32(fu32(obj + 0x38)));
    }
    if (o->mtx != NULL) {
      CHECK((*o->mtx)[2][1] == ff32(fu32(obj + 0x3C) + 0x24));
    }
  }
  /* templates: LOD names, collision */
  for (i = 0; c->templates != NULL && i < c->template_count; i++) {
    const ColiObjectTemplate* t = &c->templates[i];
    u32 tmpl = fu32(0x68) + (u32)i * 0x10;

    CHECK(t->flags == fu32(tmpl));
    for (k = 0; t->lods != NULL && k < t->lod_count; k++) {
      u32 lod = fu32(tmpl + 8) + (u32)k * 0x10;
      u32 name = fu32(lod + 4);

      CHECK(t->lods[k].flags == fu32(lod) && t->lods[k].distance == ff32(lod + 0xC));
      CHECK(name < file_size && t->lods[k].name != NULL && strcmp(t->lods[k].name, (const char*)file + name) == 0);
    }
    if (t->coli != NULL) {
      u32 col = fu32(tmpl + 0xC);

      CHECK(t->coli->flags == fu32(col) && t->coli->radius == ff32(col + 0x10) &&
            t->coli->quad_count == fs32(col + 0x18));
      if (t->coli->tri_count > 0 && t->coli->tris != NULL) {
        CHECK(t->coli->tris[t->coli->tri_count - 1].verts[0].y ==
              ff32(fu32(col + 0x1C) + (u32)(t->coli->tri_count - 1) * 0x58 + 0x14));
      }
    }
  }
  /* header lists */
  if (c->areas != NULL) {
    const ColiSurfaceArea* a = c->areas;

    CHECK(a->kind == file[fu32(0x14) + 0x10] && a->lateral_to == ff32(fu32(0x14) + 0xC));
  }
  if (c->fog != NULL) {
    CHECK(c->fog->type == (s8)file[fu32(0x84)] && c->fog->unused_08 == ff32(fu32(0x84) + 8));
  }
  if (c->gates != NULL && c->gate_count > 0) {
    off = fu32(0xB0) + (u32)(c->gate_count - 1) * 0x24;
    CHECK(c->gates[c->gate_count - 1].flags == fu32(off + 0x20) &&
          c->gates[c->gate_count - 1].rot[1] == fs16(off + 0xE));
  }
  if (c->points != NULL && c->point_count > 0) {
    const ColiCoursePoint* a8 = c->points;

    off = fu32(0xA8) + (c->point_count - 1) * 0x24;
    CHECK(a8[c->point_count - 1].flags == fu32(off + 0x20) && a8[c->point_count - 1].scale.x == ff32(off + 0x14));
  }
  if (c->anim_points != NULL && c->anim_point_count > 0) {
    off = fu32(0xB8) + (u32)(c->anim_point_count - 1) * 0x38;
    CHECK(c->anim_points[c->anim_point_count - 1].param == file[off + 3] &&
          c->anim_points[c->anim_point_count - 1].pos.z == ff32(off + 0x34));
    CHECK((fu32(off + 0x10) == 0) == (c->anim_points[c->anim_point_count - 1].curves == NULL));
  }
  if (c->unused_60 != NULL && c->unused_5C > 0) {
    off = fu32(0x60);
    CHECK(c->unused_60[0].scale.x == ff32(off + 0x18) && c->unused_60[0].rot[1] == fs16(off + 0x12));
    CHECK((u32)(c->unused_60[0].tmpl - c->templates) * 0x10 == fu32(off) - fu32(0x68));
  }
  if (c->bg_boxes != NULL && c->bg_box_count > 0) {
    CHECK(c->bg_boxes[0].size.z == ff32(fu32(0x98) + 0x1C));
  }
  if (c->boxes != NULL && c->box_count > 0) {
    CHECK(c->boxes[0].pos.y == ff32(fu32(0xA0) + 4));
  }
  CHECK(c->fall_base_y == NULL || c->fall_base_y[0] == ff32(fu32(0x24)));
  if (c->node_grid != NULL) {
    for (i = 0; i < c->node_grid_nx * c->node_grid_nz; i++) {
      u32 list = fu32(fu32(0xBC) + (u32)i * 4);

      CHECK((list == 0) == (c->node_grid[i] == NULL));
      if (list != 0 && c->node_grid[i] != NULL) {
        CHECK(c->node_grid[i][0] == fs16(list));
      }
    }
  }
}

static void check_course(const ColiCourse* c, const u8* file, u32 file_size) {
  u32 nodes_off = read_be_u32(file + 0x0C);
  s32 i;
  s32 j;

  CHECK((const u8*)c == s_base);
  CHECK(fin(c->mesh_anim_loop_start) && fin(c->mesh_anim_loop_end));

  /* track nodes */
  CHECK(c->track_node_count > 0 && c->track_node_count < 4096);
  CHECK(c->track_nodes != NULL && PTR_OK(c->track_nodes, c->track_node_count));
  for (i = 0; c->track_nodes != NULL && i < c->track_node_count; i++) {
    const ColiTrackNode* node = &c->track_nodes[i];
    u32 seg_off = read_be_u32(file + nodes_off + (u32)i * 0xC + 8);

    CHECK(node->checkpoint_count > 0 && node->checkpoint_count <= 16);
    CHECK(PTR_OK(node->checkpoints, node->checkpoint_count));
    for (j = 0; node->checkpoints != NULL && j < node->checkpoint_count; j++) {
      const ColiCheckpoint* cp = &node->checkpoints[j];

      CHECK(fin(cp->t_start) && fin(cp->t_end) && fin(cp->dist_start) && fin(cp->dist_end) && fin(cp->width));
      CHECK(fin(cp->plane_start.d) && vec_ok(&cp->plane_start.normal) && vec_ok(&cp->pos_start));
      CHECK(fin(cp->plane_end.d) && vec_ok(&cp->plane_end.normal) && vec_ok(&cp->pos_end));
    }
    CHECK(node->seg != NULL);
    if (i == 0 || node->seg != c->track_nodes[i - 1].seg) {
      check_seg(node->seg, 0);
    }
    if (i > 0) {
      /* nodes that share a segment tree in the file share the native tree */
      u32 prev_off = read_be_u32(file + nodes_off + (u32)(i - 1) * 0xC + 8);

      CHECK((seg_off == prev_off) == (node->seg == c->track_nodes[i - 1].seg));
    }
  }
  if (c->track_nodes != NULL && c->track_nodes[0].checkpoints != NULL) {
    u32 cp_off = read_be_u32(file + nodes_off + 4);

    CHECK(c->track_nodes[0].checkpoints[0].t_start == read_be_f32(file + cp_off));
    CHECK(c->track_nodes[0].checkpoints[0].width == read_be_f32(file + cp_off + 0x48));
  }

  /* the node grid */
  if (c->node_grid != NULL) {
    CHECK(c->node_grid_nx > 0 && c->node_grid_nz > 0 && c->node_grid_nx * c->node_grid_nz <= 4096);
    CHECK(fin(c->node_grid_x) && fin(c->node_grid_z) && fin(c->node_cell_w) && fin(c->node_cell_d));
    check_grid(c->node_grid, c->node_grid_nx * c->node_grid_nz, c->track_node_count, NULL, 0);
  }

  /* surface areas: a list ended by dist_to <= -1 (the disc: -1) */
  if (c->areas != NULL) {
    const ColiSurfaceArea* a = c->areas;

    for (i = 0; i < 1000 && PTR_OK(&a[i], 1) && a[i].dist_to > -1.0f; i++) {
      CHECK(fin(a[i].dist_from) && fin(a[i].lateral_from) && fin(a[i].lateral_to));
    }
    CHECK(i < 1000 && PTR_OK(&a[i], 1));
  }

  /* meshes */
  CHECK(c->mesh_count >= 0 && c->mesh_count <= 16);
  CHECK(PTR_OK(c->meshes, c->mesh_count));
  for (i = 0; c->meshes != NULL && i < c->mesh_count; i++) {
    const ColiMesh* m = &c->meshes[i];
    s32 cells = m->grid_nx * m->grid_nz;

    CHECK(vec_ok(&m->pos) && vec_ok(&m->pivot));
    CHECK(m->grid_nx >= 0 && m->grid_nz >= 0 && cells <= 4096); /* 0 x 0: no grid (courses 38, 40, 49, 50) */
    CHECK(fin(m->grid_x) && fin(m->grid_z) && fin(m->cell_w) && fin(m->cell_d));
    if (m->curves != NULL) {
      check_curve_set(m->curves);
    }
    for (j = 0; j < COLI_MESH_GRID_NUM; j++) {
      check_grid(m->tri_grids[j], cells, -1, m->tris, sizeof(ColiTri));
      check_grid(m->quad_grids[j], cells, -1, m->quads, sizeof(ColiQuad));
      CHECK(m->tri_grids[j] == NULL || m->tris != NULL);
      CHECK(m->quad_grids[j] == NULL || m->quads != NULL);
    }
    if (m->tris != NULL) {
      check_poly(coli_tri_poly(&m->tris[0]), 3);
    }
    CHECK(m->unused_0B8 == NULL && m->unused_0C0 == NULL && m->unused_0C8 == NULL && m->unused_0D0 == NULL &&
          m->unused_0E8 == NULL);
    CHECK(PTR_OK(m->objs, (s32)m->obj_count));
    for (j = 0; m->objs != NULL && j < (s32)m->obj_count; j++) {
      CHECK(m->objs[j].tmpl != NULL && tmpl_ok(c, m->objs[j].tmpl));
      CHECK(vec_ok(&m->objs[j].pos) && vec_ok(&m->objs[j].scale));
    }
    CHECK(PTR_OK(m->origin_tmpls, (s32)m->origin_tmpl_count));
    for (j = 0; m->origin_tmpls != NULL && j < (s32)m->origin_tmpl_count; j++) {
      CHECK(m->origin_tmpls[j] != NULL && tmpl_ok(c, m->origin_tmpls[j]));
    }
    /* the mesh's template list is the header's unused_70 list in the file: the same native list */
    if (i == 0) {
      u32 a = read_be_u32(file + 0x70);
      u32 b = read_be_u32(file + read_be_u32(file + 0x1C) + 0xE0);

      CHECK((a == b) == ((void*)c->unused_70 == (void*)m->origin_tmpls));
    }
    CHECK(PTR_OK(m->point, 4));
    if (m->point != NULL) {
      CHECK(fin(m->point[0]) && fin(m->point[1]) && fin(m->point[2]) && fin(m->point[3]));
    }
    for (j = 0; j < 4; j++) {
      CHECK(PTR_OK(m->tex_scroll[j], 2));
    }
  }

  /* header lists */
  CHECK(PTR_OK(c->unused_20, 5));
  CHECK(c->fall_base_y != NULL && PTR_OK(c->fall_base_y, 1) && fin(c->fall_base_y[0]));
  CHECK(c->unused_2C == NULL && c->unused_3C == NULL && c->unused_44 == NULL);
  CHECK(c->unused_5C >= 0 && c->unused_5C < 1000 && PTR_OK(c->unused_60, c->unused_5C));
  for (i = 0; c->unused_60 != NULL && i < c->unused_5C; i++) {
    CHECK(c->unused_60[i].tmpl != NULL && tmpl_ok(c, c->unused_60[i].tmpl));
    CHECK(vec_ok(&c->unused_60[i].pos) && vec_ok(&c->unused_60[i].scale));
  }
  CHECK(c->unused_6C >= 0 && c->unused_6C < 1000 && PTR_OK(c->unused_70, c->unused_6C));
  for (i = 0; c->unused_70 != NULL && i < c->unused_6C; i++) {
    CHECK(c->unused_70[i] != NULL && tmpl_ok(c, c->unused_70[i]));
  }
  CHECK(c->unused_74 >= 0 && PTR_OK(c->unused_78, c->unused_74));
  CHECK(c->unused_88 >= 0 && PTR_OK(c->unused_8C, c->unused_88));
  if (c->fog_curves != NULL) {
    check_curve_set(c->fog_curves);
    for (i = 0; i < 6; i++) {
      /* screen_effect.c reads keys[0] of the first five: a curve without keys (COLI_COURSE44) points at
       * the start of the block like the console's pointed at the start of the file */
      CHECK(c->fog_curves->curves[i].count > 0 || c->fog_curves->curves[i].keys == (const void*)c);
    }
  }
  CHECK(PTR_OK(c->fog, 1));
  if (c->fog != NULL) {
    CHECK(c->fog->type >= 0 && c->fog->type < 16 && fin(c->fog->unused_04) && fin(c->fog->unused_08));
  }
  CHECK(c->length != NULL && PTR_OK(c->length, 1) && c->length[0] > 0.0f && fin(c->length[0]));
  CHECK(c->length == NULL || c->length[0] == read_be_f32(file + read_be_u32(file + 0x90)));
  CHECK(c->bg_box_count >= 0 && PTR_OK(c->bg_boxes, c->bg_box_count));
  CHECK(c->box_count >= 0 && PTR_OK(c->boxes, c->box_count));
  CHECK(c->gate_count >= 0 && PTR_OK(c->gates, c->gate_count));
  for (i = 0; c->gates != NULL && i < c->gate_count; i++) {
    CHECK(vec_ok(&c->gates[i].pos) && vec_ok(&c->gates[i].size));
  }
  CHECK((s32)c->point_count >= 0 && PTR_OK(c->points, (s32)c->point_count));
  CHECK(c->anim_point_count >= 0 && PTR_OK(c->anim_points, c->anim_point_count));
  for (i = 0; c->anim_points != NULL && i < c->anim_point_count; i++) {
    CHECK(vec_ok(&c->anim_points[i].pos) && vec_ok(&c->anim_points[i].scale_mul));
    if (c->anim_points[i].curves != NULL) {
      check_curve_set(c->anim_points[i].curves);
    }
  }

  /* templates */
  CHECK(c->template_count >= 0 && c->template_count < 4096 && PTR_OK(c->templates, c->template_count));
  for (i = 0; c->templates != NULL && i < c->template_count; i++) {
    const ColiObjectTemplate* t = &c->templates[i];

    CHECK(t->lod_count >= 0 && t->lod_count <= 16 && PTR_OK(t->lods, t->lod_count));
    for (j = 0; t->lods != NULL && j < t->lod_count; j++) {
      const char* name = t->lods[j].name;
      s32 k;

      CHECK(name != NULL && t->lods[j].model == NULL && fin(t->lods[j].distance));
      for (k = 0; name != NULL && k < 256 && PTR_OK(&name[k], 1) && name[k] != 0; k++) {
        CHECK(name[k] >= 0x20 && name[k] < 0x7F);
      }
      CHECK(name == NULL || (k < 256 && PTR_OK(&name[k], 1)));
    }
    CHECK(PTR_OK(t->coli, 1));
    if (t->coli != NULL) {
      const ColiObjectColi* col = t->coli;

      CHECK(vec_ok(&col->center) && fin(col->radius));
      CHECK(col->tri_count >= 0 && col->quad_count >= 0);
      CHECK(PTR_OK(col->tris, col->tri_count) && PTR_OK(col->quads, col->quad_count));
      for (j = 0; col->tris != NULL && j < col->tri_count; j++) {
        check_poly(coli_tri_poly(&col->tris[j]), 3);
      }
      for (j = 0; col->quads != NULL && j < col->quad_count; j++) {
        check_poly(&col->quads[j], 4);
      }
    }
  }

  /* objects */
  CHECK(c->object_count >= 0 && c->object_count < 20000 && PTR_OK(c->objects, c->object_count));
  CHECK(c->coli_object_first >= 0 && c->coli_object_first <= c->object_count);
  CHECK(c->touch_object_first >= 0 && c->touch_object_first <= c->object_count);
  for (i = 0; c->objects != NULL && i < c->object_count; i++) {
    const ColiObject* o = &c->objects[i];
    u32 obj_off = read_be_u32(file + 0x54) + (u32)i * 0x40;
    u32 tmpl_off = read_be_u32(file + obj_off + 0x08);

    CHECK(o->tmpl != NULL && tmpl_ok(c, o->tmpl));
    /* the same template element the file points at */
    CHECK(o->tmpl == NULL || (u32)(o->tmpl - c->templates) * 0x10 == tmpl_off - read_be_u32(file + 0x68));
    CHECK(vec_ok(&o->pos) && vec_ok(&o->scale) && fin(o->fade));
    CHECK(o->pos.x == read_be_f32(file + obj_off + 0x0C) && o->rot[2] == read_be_s16(file + obj_off + 0x1C));
    CHECK(PTR_OK(o->anim, 1));
    if (o->anim != NULL) {
      CHECK(fin(o->anim->start) && fin(o->anim->end));
      for (j = 0; j < COLI_OBJECT_ANIM_NUM; j++) {
        check_keys(o->anim->curves[j].count, o->anim->curves[j].keys);
      }
    }
    CHECK(PTR_OK(o->prev, 1));
    if (o->prev != NULL) {
      for (j = 0; j < 4; j++) {
        const ColiObjectScroll* s = o->prev->scrolls[j];

        CHECK(PTR_OK(s, 1));
        CHECK(s == NULL || (fin(s->u) && fin(s->v)));
      }
    }
    CHECK(PTR_OK(o->skeleton, 1));
    if (o->skeleton != NULL) {
      CHECK(o->skeleton->model == NULL && o->skeleton->count >= 0 && o->skeleton->count < 64);
      CHECK(PTR_OK(o->skeleton->motions, o->skeleton->count));
    }
    CHECK(PTR_OK(o->mtx, 1));
    if (o->mtx != NULL) {
      CHECK(fin((*o->mtx)[0][0]) && fin((*o->mtx)[1][3]) && fin((*o->mtx)[2][3]));
    }
  }
  check_against_file(c, file, file_size);
}

/* ---------------------------------------------------------------------------------------------
 * Synthetic files (big-endian, built here; no disc data). */

static u8 s_syn[0x6000];

static void put32(u32 off, u32 v) {
  s_syn[off + 0] = (u8)(v >> 24);
  s_syn[off + 1] = (u8)(v >> 16);
  s_syn[off + 2] = (u8)(v >> 8);
  s_syn[off + 3] = (u8)v;
}

static void putf(u32 off, f32 f) {
  u32 v;

  memcpy(&v, &f, sizeof(v));
  put32(off, v);
}

/* Converts the first `size` bytes of s_syn; a result is NULL exactly when an error is reported. */
static ColiCourse* syn_convert(u32 size, ColiFileInfo* info) {
  ColiCourse* c = coli_file_convert(s_syn, size, test_alloc, NULL, info);

  CHECK((c == NULL) == (info->error != NULL));
  if (c != NULL) {
    s_base = (const u8*)c;
    s_size = info->native_size;
  }
  return c;
}

/* A header with one track node at 0xE0 whose segment tree starts at 0x100 (segments 0x50 bytes apart). */
static void syn_track(void) {
  memset(s_syn, 0, sizeof(s_syn));
  put32(0x08, 1);
  put32(0x0C, 0xE0);
  put32(0xE0 + 0x8, 0x100);
}

static void check_synthetic(void) {
  ColiFileInfo info;
  ColiCourse* c;
  s32 i;

  s_course = -1;
  /* shorter than the header */
  memset(s_syn, 0, sizeof(s_syn));
  CHECK(coli_file_convert(s_syn, 0xD7, test_alloc, NULL, &info) == NULL && info.error != NULL && info.native_size == 0);
  /* 1 GB or more: rejected before anything is read (counts and list lengths would no longer fit an s32) */
  CHECK(coli_file_convert(s_syn, 0x40000000u, test_alloc, NULL, &info) == NULL && info.error != NULL);

  /* an empty header: no lists; the meshes (fixed up without a test, none) point at the header */
  c = syn_convert(0xD8, &info);
  CHECK(c != NULL);
  if (c != NULL) {
    CHECK(c->track_nodes == NULL && c->objects == NULL && c->templates == NULL && c->length == NULL);
    CHECK(c->mesh_count == 0 && (void*)c->meshes == (void*)c);
  }
  free(c);

  /* a mesh at offset 0 (fixed up without a test): the console read the file's first bytes as the mesh;
   * natively it is converted from there into its own element, never the ColiCourse, and must fit */
  put32(0x18, 1);
  putf(0x00, 1.5f);
  CHECK(syn_convert(0xD8, &info) == NULL);
  c = syn_convert(0x4B0, &info);
  CHECK(c != NULL);
  if (c != NULL) {
    CHECK((void*)c->meshes != (void*)c && PTR_OK(c->meshes, 1));
    CHECK(c->mesh_anim_loop_start == 1.5f && (!PTR_OK(c->meshes, 1) || c->meshes[0].pos.x == 1.5f));
  }
  free(c);

  /* a LOD name at offset 0 (fixed up without a test): the string at the file start */
  memset(s_syn, 0, sizeof(s_syn));
  s_syn[0] = 'A';
  s_syn[1] = 'B';
  put32(0x64, 1);
  put32(0x68, 0x100);
  put32(0x100 + 0x4, 1);
  put32(0x100 + 0x8, 0x110);
  c = syn_convert(0x120, &info);
  CHECK(c != NULL && c->template_count == 1 && PTR_OK(c->templates, 1));
  if (c != NULL && c->templates != NULL && PTR_OK(c->templates[0].lods, 1)) {
    const char* name = c->templates[0].lods[0].name;

    CHECK(name != NULL && (const void*)name != (const void*)c && PTR_OK(name, 3) && strcmp(name, "AB") == 0);
  }
  free(c);

  /* a segment that is its own child: planned once, the native child is the segment */
  syn_track();
  put32(0x100 + 0xC, 1);
  put32(0x100 + 0x10, 0x100);
  c = syn_convert(0x150, &info);
  CHECK(c != NULL && c->track_nodes != NULL && c->track_nodes[0].seg != NULL);
  if (c != NULL && c->track_nodes != NULL && c->track_nodes[0].seg != NULL) {
    CHECK(c->track_nodes[0].seg->child_count == 1 && c->track_nodes[0].seg->children == c->track_nodes[0].seg);
  }
  free(c);

  /* a chain of 300 nested segments is rejected (not a stack overflow); one of 200 converts */
  syn_track();
  for (i = 0; i < 299; i++) {
    put32(0x100 + (u32)i * 0x50 + 0xC, 1);
    put32(0x100 + (u32)i * 0x50 + 0x10, 0x100 + (u32)(i + 1) * 0x50);
  }
  CHECK(syn_convert(0x100 + 300 * 0x50, &info) == NULL && info.error != NULL);
  put32(0x100 + 199 * 0x50 + 0xC, 0);
  put32(0x100 + 199 * 0x50 + 0x10, 0);
  c = syn_convert(0x100 + 200 * 0x50, &info);
  CHECK(c != NULL);
  free(c);

  /* grid sizes whose product wraps around like the console's mullw: 0x8000 * 0x10000 is negative, so the
   * grid has no cells (and the mesh no triangles); 0x10001 * 0x10000 is 0x10000 cells, beyond the file */
  memset(s_syn, 0, sizeof(s_syn));
  put32(0x18, 1);
  put32(0x1C, 0x100);
  put32(0x100 + 0x24, 0x5B0);
  put32(0x100 + 0x28, 0x5B0);
  put32(0x100 + 0x70, 0x8000);
  put32(0x100 + 0x74, 0x10000);
  c = syn_convert(0x5C0, &info);
  CHECK(c != NULL && c->mesh_count == 1 && PTR_OK(c->meshes, 1));
  if (c != NULL && PTR_OK(c->meshes, 1)) {
    CHECK(c->meshes[0].tri_grids[0] != NULL && c->meshes[0].tri_grids[1] == NULL);
  }
  free(c);
  put32(0x100 + 0x70, 0x10001);
  CHECK(syn_convert(0x5C0, &info) == NULL);
}

/* Broken copies of a disc file (cut in half; a few words overwritten, deterministically): the conversion
 * fails cleanly or returns a block that starts with the ColiCourse; it never reads outside the file. */
static void check_corrupted(const u8* file, u32 size) {
  u8* copy = malloc(size);
  u32 seed = 0x2545F491u * (u32)(s_course + 1);
  ColiFileInfo info;
  ColiCourse* c;
  s32 v;
  s32 w;

  CHECK(coli_file_convert(file, size / 2, test_alloc, NULL, &info) == NULL && info.error != NULL);
  if (copy == NULL) {
    return;
  }
  for (v = 0; v < 8; v++) {
    memcpy(copy, file, size);
    for (w = 0; w < 4; w++) {
      u32 off;
      u32 value;

      seed = seed * 1664525u + 1013904223u;
      off = ((seed >> 8) % (size / 4)) * 4;
      seed = seed * 1664525u + 1013904223u;
      value = (v & 1) ? seed : (seed >> 8) % (size + 0x100);
      copy[off + 0] = (u8)(value >> 24);
      copy[off + 1] = (u8)(value >> 16);
      copy[off + 2] = (u8)(value >> 8);
      copy[off + 3] = (u8)value;
    }
    c = coli_file_convert(copy, size, test_alloc, NULL, &info);
    CHECK((c == NULL) == (info.error != NULL));
    CHECK(c == NULL || (info.native_size >= sizeof(ColiCourse) && info.native_size % 32 == 0));
    free(c);
  }
  free(copy);
}

int main(void) {
  const char* data = getenv("FZGX_DATA");
  char path[512];
  s32 files = 0;
  s32 n;

  check_synthetic();
  if (s_failures != 0) {
    printf("%d failures (synthetic files)\n", s_failures);
    return 1;
  }
  if (data == NULL || data[0] == '\0') {
    printf("synthetic files pass; FZGX_DATA not set to a data folder: disc files skipped\n");
    return 0;
  }
  for (n = 0; n < 100; n++) {
    FILE* f;
    long packed_size;
    u8* packed;
    u8* file;
    u32 size;
    ColiFileInfo info;
    ColiCourse* course;

    snprintf(path, sizeof(path), "%s/files/stage/COLI_COURSE%02d.lz", data, (int)n);
    f = fopen(path, "rb");
    if (f == NULL) {
      continue;
    }
    s_course = n;
    files++;
    fseek(f, 0, SEEK_END);
    packed_size = ftell(f);
    fseek(f, 0, SEEK_SET);
    packed = malloc((size_t)packed_size + 32);
    CHECK(packed != NULL && fread(packed, 1, (size_t)packed_size, f) == (size_t)packed_size);
    fclose(f);
    size = (u32)packed[4] | ((u32)packed[5] << 8) | ((u32)packed[6] << 16) | ((u32)packed[7] << 24);
    file = malloc(size + 32);
    CHECK(som_decode(packed, file) == size);
    free(packed);

    course = coli_file_convert(file, size, test_alloc, NULL, &info);
    CHECK(course != NULL && info.error == NULL);
    if (course == NULL) {
      fprintf(stderr, "COLI_COURSE%02d: %s at 0x%X\n", (int)n, info.error, (unsigned)info.error_offset);
      free(file);
      continue;
    }
    CHECK(info.dropped_count == 0);
    s_base = (const u8*)course;
    s_size = info.native_size;
    check_course(course, file, size);
    check_corrupted(file, size);
    printf("COLI_COURSE%02d: file 0x%X -> native 0x%X bytes, %d objects (%d views), %d nodes, %d objects\n", (int)n,
           (unsigned)size, (unsigned)info.native_size, (int)info.object_count, (int)info.view_count,
           (int)course->track_node_count, (int)course->object_count);
    free(course);
    free(file);
  }
  CHECK(files == 37);
  if (s_failures != 0) {
    printf("%d failures\n", s_failures);
    return 1;
  }
  printf("%d course files converted\n", (int)files);
  return 0;
}
