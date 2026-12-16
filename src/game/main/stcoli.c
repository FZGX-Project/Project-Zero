/* stcoli.c - the course collision of main.rel (dtk unit "stcoli", part of the original coli.c):
 * loading the course collision data (stage/COLI_COURSE<nn>.lz), the track search ("m_search":
 * finding the track segments under a position), the collision queries against the course's
 * meshes and objects, and the physics of the machines (from main_rel 0x2277C: contact with the course,
 * grip, drive, boosts, walls, machine against machine). */
/* Subsystem document: docs/game/collision.md */
/* clang-format off */
#include <float.h>
#include "game.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/burner.h"
#include "main/coli_file.h"
#include "main/bg_common.h"
#include "main/car.h"
#include "main/effect_car.h"
#include "main/get_line.h"
#include "main/load.h"
#include "main/som.h"
#include "main/sound.h"
#include "main/spline.h"
#include "dol/lcmem.h"
#include "main/screen_effect.h"
/* clang-format on */

/* Rotation units of the mathutil routines: 0x10000 = one turn. */
#define COLI_DEG_TO_S16 182.04445f

/* The locked-cache scratch area as the course collision uses it. */
static inline StcoliScratch* stcoli_scratch(void) { return (StcoliScratch*)g_lc_work; }

/* The exponent of `x` is not all ones (x is neither infinite nor NaN); the console tests the bits of
 * the stored single. */
static inline BOOL coli_is_finite(f32 x) {
    union {
        f32 f;
        u32 u;
    } v;

    v.f = x;
    return (v.u & 0x7F800000u) != 0x7F800000u;
}

/* The console's inline floor to an integer: fctiw with the rounding mode set to minus infinity
 * (saturating like fctiw). */
static inline s32 coli_floor_s32(f32 x) {
    f64 f = floor((f64)x);

    if (!(f >= -2147483648.0)) {
        return (s32)0x80000000u;
    }
    if (f > 2147483647.0) {
        return 0x7FFFFFFF;
    }
    return (s32)f;
}

/* Distance of `p` in front of `plane`. */
static inline f32 coli_plane_dist(const ColiPlane* plane, const Vec* p) {
    return plane->d + ppc_dot3(p->x, p->y, p->z, plane->normal.x, plane->normal.y, plane->normal.z);
}

/* Little-endian word of the .lz header. */
static inline u32 coli_read_le_u32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* port: the course file holds 32-bit offsets from the start of the file in its pointer fields; the
 * console's coli_course_load turned them into pointers in place with this (natively main/coli_file.c
 * converts the file instead). */
static inline void* coli_reloc(const void* field, void* base) { return (u8*)base + (uintptr_t)field; }

/* Clears the search state and the five hit records before a query (inlined on the console). */
static inline void coli_work_reset(ColiWork* work) {
    s32 i;

    work->seg_flags = 0;
    work->seg_count = 0;
    work->wall_count = 0;
    work->zone_flags = 0;
    work->segs[0].flags = 0;
    work->list_count = 0;
    for (i = 0; i < 5; i++) {
        work->hits[i].flags = 0;
        work->hits[i].t = -1.0f;
    }
}

/* Matrix A *= rotation about x / y / z by an angle in degrees (nothing for 0; inlined on the
 * console). */
static inline void coli_mtxa_rotate_x_deg(f32 deg) {
    if (0.0f != deg) {
        s32 a = (s32)(COLI_DEG_TO_S16 * deg);
        if ((u16)a != 0) {
            mathutil_mtxA_rotate_x((s16)a);
        }
    }
}
/* The same about y (see coli_mtxa_rotate_x_deg); used by coli_track_seg_apply_transform. */
static inline void coli_mtxa_rotate_y_deg(f32 deg) {
    if (0.0f != deg) {
        s32 a = (s32)(COLI_DEG_TO_S16 * deg);
        if ((u16)a != 0) {
            mathutil_mtxA_rotate_y((s16)a);
        }
    }
}
/* The same about z (see coli_mtxa_rotate_x_deg); used by coli_track_seg_apply_transform. */
static inline void coli_mtxa_rotate_z_deg(f32 deg) {
    if (0.0f != deg) {
        s32 a = (s32)(COLI_DEG_TO_S16 * deg);
        if ((u16)a != 0) {
            mathutil_mtxA_rotate_z((s16)a);
        }
    }
}

/* Matrix A = the transform of an object (its matrix, or translation * rotation z, y, x * scale;
 * inlined on the console). */
static inline void coli_mtxa_from_object(Mtx* mtx, const Vec* pos, const s16* rot, const Vec* scale, BOOL scaled) {
    if (mtx != NULL) {
        mathutil_mtxA_from_mtx(*mtx);
    } else {
        mathutil_mtxA_from_translate(pos);
        if (rot[2] != 0) {
            mathutil_mtxA_rotate_z(rot[2]);
        }
        if (rot[1] != 0) {
            mathutil_mtxA_rotate_y(rot[1]);
        }
        if (rot[0] != 0) {
            mathutil_mtxA_rotate_x(rot[0]);
        }
        if (scaled) {
            mathutil_mtxA_scale(scale);
        }
    }
}

/* ---------------------------------------------------------------------------------------------
 * Data. */

/* g_file_header_buf */
u8 g_file_header_buf[32];
/* g_coli_course */
ColiCourse* g_coli_course;
/* g_coli_mesh_insts (dtk object of 0x1C bytes; only its first word is used) */
ColiMeshInst* g_coli_mesh_insts;

/* s_course_override: a course number to load instead of the requested one (-1: none; a debug
 * setting, cleared after use). */
static s8 s_course_override = -1;

/* A checkpoint whose links to its neighbouring nodes are set when a course is loaded
 * (coli_course_link_checkpoints); the lists end with node -1. */
typedef struct ColiCheckpointLink {
    /* 0x0 */ s32 node;
    /* 0x4 */ s32 checkpoint;
    /* 0x8 */ s8 start; /* set link_start (course 7: make the start plane face +z) */
    /* 0x9 */ s8 end;   /* set link_end (course 7: make the end plane face -z) */
} ColiCheckpointLink; /* size = 0xC */

static const ColiCheckpointLink s_links_course3[] = {
    {0x8B, 0, 0, 1},
    {0x8C, 0, 1, 0},
    {-1, 0, 0, 0},
};
static const ColiCheckpointLink s_links_course7[] = {
    {0x20, 0, 1, 0}, {0x21, 0, 1, 0}, {0x22, 0, 1, 0}, {0x23, 0, 1, 0}, {0x24, 0, 1, 0}, {0x25, 0, 1, 0},
    {0x26, 0, 1, 0}, {0x27, 0, 1, 0}, {0x28, 0, 1, 0}, {0x29, 0, 1, 0}, {0x2A, 0, 1, 0}, {-1, 0, 0, 0},
};
static const ColiCheckpointLink s_links_course16[] = {
    {0x5E, 0, 0, 1}, {0x5F, 0, 1, 0}, {0x5F, 1, 1, 0}, {0x5F, 2, 1, 0}, {0x79, 0, 0, 1},
    {0x79, 1, 0, 1}, {0x79, 2, 0, 1}, {0x7A, 0, 1, 0}, {-1, 0, 0, 0},
};
static const ColiCheckpointLink s_links_course21[] = {
    {0x43, 0, 0, 1}, {0x44, 0, 1, 0}, {0x4F, 0, 0, 1}, {0x50, 0, 1, 0}, {0x5B, 0, 0, 1}, {0x5C, 0, 1, 0},
    {-1, 0, 0, 0},
};
static const ColiCheckpointLink s_links_course27[] = {
    {0x0A, 0, 0, 1}, {0x0B, 1, 1, 0}, {0x0B, 0, 1, 0}, {0x14, 0, 0, 1}, {0x15, 0, 1, 0}, {-1, 0, 0, 0},
};
/* The list of course 28, followed (same dtk object) by a list no course uses. */
static const ColiCheckpointLink s_links_course28[] = {
    {0x73, 0, 0, 1}, {0x74, 0, 1, 0}, {0x74, 1, 1, 0}, {0x74, 2, 1, 0}, {0x90, 0, 0, 1}, {0x90, 1, 0, 1},
    {0x90, 2, 0, 1}, {0x91, 0, 1, 0}, {0xA7, 0, 0, 1}, {0xA8, 0, 1, 0}, {0xA8, 1, 1, 0}, {0xA8, 2, 1, 0},
    {0xC6, 0, 0, 1}, {0xC6, 1, 0, 1}, {0xC6, 2, 0, 1}, {0xC7, 0, 1, 0}, {-1, 0, 0, 0},
    /* unused */
    {0x09, 0, 0, 1}, {0x0A, 0, 1, 0}, {0x13, 0, 0, 1}, {0x14, 0, 1, 0}, {-1, 0, 0, 0},
};

#define COLI_LINK_COURSE_NUM 36
static const ColiCheckpointLink* const s_checkpoint_links[COLI_LINK_COURSE_NUM] = {
    NULL, NULL, NULL, s_links_course3,  NULL, NULL, NULL, s_links_course7,  NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, s_links_course16, NULL, NULL, NULL, NULL, s_links_course21, NULL, NULL,
    NULL, NULL, NULL, s_links_course27, s_links_course28, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
};

static void coli_track_seg_search_default(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                          ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t);
static void coli_track_seg_search_flat_plane(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                             ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t);
static void coli_track_seg_search_round_closed(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg,
                                               Vec* scale, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                               f32 t);
static void coli_track_seg_search_round_open(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                             ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t);
static void coli_track_seg_search_stadium(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                          ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t);
static void coli_track_seg_search_flat_profile(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg,
                                               Vec* scale, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                               f32 t);
static void coli_track_seg_search_zone(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                       ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t);

/* s_coli_seg_search_funcs: the search function of each segment kind, indexed by
 * cntlzw(flags & COLI_TRACK_SEG_KIND_MASK) (6: COLI_SEG_FLAG_FLAT_PLANE ... 10: COLI_SEG_FLAG_FLAT_PROFILE,
 * 11..14: the bits 0x00100000..0x00020000, 32: none).
 * port: the same dtk object (s_coli_seg_search_funcs) continues with a second table of 33 functions indexed
 * the same way (the debug drawing g_coli_seg_draw_funcs, defined after its functions further down)
 * that nothing references, coli.c's assert strings (literals in coli.c) and the words -1, 0
 * (unreferenced). */
static const ColiSegSearchFunc s_coli_seg_search_funcs[COLI_TRACK_SEG_KIND_NUM] = {
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_flat_plane, coli_track_seg_search_round_closed, coli_track_seg_search_round_open,
    coli_track_seg_search_stadium,    coli_track_seg_search_flat_profile, coli_track_seg_search_zone,
    coli_track_seg_search_zone,       coli_track_seg_search_zone,         coli_track_seg_search_zone,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
    coli_track_seg_search_default,    coli_track_seg_search_default,      coli_track_seg_search_default,
};

static void coli_track_seg_search_children(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                           s32 branch, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                           f32 t);
static void coli_track_seg_add(ColiTrackSeg* seg, Vec* scale, const Vec* pos, f32 t);
static void coli_course_link_checkpoints(s32 course);
static void coli_track_seg_hit_ramp(const Vec* pos, const Vec* prev, ColiTrackSeg* seg, Vec* scale, f32 lx);
static void coli_track_seg_search_flat_banked(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg,
                                              Vec* scale, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                              f32 t);

/* ---------------------------------------------------------------------------------------------
 * Loading. */

/* Finds the model of every level of detail of the course's object templates in the model archives
 * `gma_vars` (a NULL-terminated list of pointers to model archive variables; empty variables are
 * skipped) by name ("MV_<name>" models match <name> too), and flags the levels whose model has a
 * single opaque mesh by the kind of its textures. */
/* @orig main_rel 0x0001384C */
void coli_course_link_models(Gma** const* gma_vars) {
    ColiObjectTemplate* tmpl;
    s32 i;

    tmpl = g_coli_course->templates;
    for (i = 0; i < g_coli_course->template_count; i++, tmpl++) {
        ColiObjectLod* lod = tmpl->lods;
        s32 j;

        for (j = 0; j < tmpl->lod_count; j++, lod++) {
            const char* name = lod->name;
            Gma** const* var;
            GmaModel* model = NULL;

            for (var = gma_vars; *var != NULL; var++) {
                s32 k;

                if (**var == NULL) {
                    continue;
                }
                for (k = 0; k < (s32)(**var)->model_count; k++) {
                    const char* model_name = (**var)->models[k].name;
                    BOOL mv = FALSE;

                    if (model_name[0] == 'M' && model_name[1] == 'V' && model_name[2] == '_') {
                        mv = TRUE;
                    }
                    if ((mv && strcmp(model_name + 3, name) == 0) || (!mv && strcmp(model_name, name) == 0)) {
                        model = (**var)->models[k].model;
                        goto found;
                    }
                }
            }
        found:
            lod->model = model;
            if (model != NULL && model->opaque_mesh_count == 1 && model->translucent_mesh_count == 0) {
                GmaTexture* textures = gma_model_textures(model);
                GmaMesh* mesh = gma_model_first_mesh(model);
                const u16* tex_index = mesh->tex_index;
                s32 n;

                for (n = mesh->tex_count; n > 0; n--, tex_index++) {
                    if (textures[*tex_index].flags & GMA_TEX_ENV_MAP) {
                        lod->flags |= COLI_OBJECT_LOD_ENV_MAP_TEX;
                    } else {
                        lod->flags |= COLI_OBJECT_LOD_PLAIN_TEX;
                    }
                }
            }
        }
    }
}

/* Fixes up the file offsets of a track segment tree (see coli_reloc).
 * port: console only, not called: natively coli_file.c converts the course file (its track segment
 * trees too) into native structures. Kept as the reference of the console's fix-up. */
/* @orig main_rel 0x00013A28 */
static void coli_track_seg_relocate(ColiTrackSeg* seg, ColiCourse* base) {
    ColiCurves* curves;
    s32 i;

    if (seg->curves != NULL) {
        seg->curves = coli_reloc(seg->curves, base);
    }
    if (seg->wall_frame != NULL) {
        seg->wall_frame = coli_reloc(seg->wall_frame, base);
    }
    if (seg->children != NULL) {
        seg->children = coli_reloc(seg->children, base);
    }
    curves = seg->curves;
    for (i = 0; i < COLI_CURVE_NUM; i++) {
        if (curves->keys[i] != NULL) {
            curves->keys[i] = coli_reloc(curves->keys[i], base);
        }
    }
    if (seg->child_count > 0) {
        ColiTrackSeg* child = seg->children;

        for (i = 0; i < seg->child_count; i++, child++) {
            coli_track_seg_relocate(child, base);
        }
    }
}

/* Loads the course collision data of `course` (stage/COLI_COURSE<nn>.lz; COLI_COURSE01 when it is
 * missing), fixes up its offsets, creates the run-time state of its meshes and, with
 * `init_objects`, lets background.c set up its objects. */
/* @orig main_rel 0x00013B98 */
void coli_course_load(s32 course, BOOL init_objects) {
    char path[32];
    LoadFile file;
    u32 packed_size;
    u32 data_size;
    u8* packed;
    void* data;
    ColiMeshInst* inst;
    ColiMesh* mesh;
    s32 i;

    if (s_course_override != -1) {
        course = s_course_override;
        s_course_override = -1;
    }
    sprintf(path, "stage/COLI_COURSE%02d.lz", course);
    if (!load_open(path, &file)) {
        load_open("stage/COLI_COURSE01.lz", &file);
    }
    load_read(&file, g_file_header_buf, sizeof(g_file_header_buf), 0);
    packed_size = (coli_read_le_u32(&g_file_header_buf[0]) + 0x27) & ~0x1Fu;
    data_size = coli_read_le_u32(&g_file_header_buf[4]);
    data = alloc_malloc(g_main_heap, (data_size + 0x1F) & ~0x1Fu, "stcoli.c", 385);
    packed = alloc_malloc(g_main_heap, packed_size, "stcoli.c", 386);
    if (load_read(&file, packed, (s32)packed_size, 0) < 0) {
        GAME_PANIC_AT("stcoli.c", 388, "cannot Read");
    }
    if (!load_close(&file)) {
        GAME_PANIC_AT("stcoli.c", 389, "cannot Close");
    }
    som_decode(packed, data);
    alloc_free(g_main_heap, packed, "stcoli.c", 393);

    /* Offsets -> pointers.
     * port: the console used the decompressed file as the ColiCourse and added its address to the file
     * offsets in place (coli_reloc): the track nodes (checkpoints; segment trees, coli_track_seg_relocate),
     * areas, the meshes (each one's anim_loop_start / anim_loop_end defaulting to the header's
     * mesh_anim_loop_start / mesh_anim_loop_end when both are 0, curves, triangles and quads with their 14
     * grids, unused_0B8, unused_0C0, unused_0C8, unused_0D0, objs, origin_tmpls, unused_0E8, point and the four
     * of tex_scroll), unused_20, fall_base_y, unused_2C, unused_3C, unused_44, unused_60[].tmpl, unused_70[], the
     * curves of fog_curves, fog, the unused_8C and unused_78 entries, length, bg_boxes, boxes, points, gates,
     * anim_points (curves), node_grid (and its cells), the objects (anim and its curve keys, prev and its
     * scrolls, skeleton and its motions, mtx, tmpl) and the templates (lods and their names, coli and its
     * triangles / quads). Natively coli_file_to_native builds the same structures with these pointers in a new
     * block of g_main_heap (main/coli_file.c); the file buffer is freed and the block, which starts with the
     * ColiCourse, is freed by coli_course_free in its place. */
    g_coli_course = coli_file_to_native(data, data_size);
    alloc_free(g_main_heap, data, "stcoli.c", 394);
    (void)coli_track_seg_relocate; /* port: the console fix-up the conversion replaces (not called) */
    mesh = g_coli_course->meshes;
    for (i = 0; i < g_coli_course->mesh_count; i++, mesh++) {
        if (0.0f == mesh->anim_loop_start && 0.0f == mesh->anim_loop_end) {
            mesh->anim_loop_start = g_coli_course->mesh_anim_loop_start;
            mesh->anim_loop_end = g_coli_course->mesh_anim_loop_end;
        }
    }

    /* The run-time state of the meshes. */
    g_coli_mesh_insts = alloc_malloc(g_main_heap, (u32)g_coli_course->mesh_count * (u32)sizeof(ColiMeshInst),
                                     "stcoli.c", 679);
    lcmem_fill(g_coli_mesh_insts, 0, (u32)g_coli_course->mesh_count * (u32)sizeof(ColiMeshInst));
    inst = g_coli_mesh_insts;
    mesh = g_coli_course->meshes;
    for (i = 0; i < g_coli_course->mesh_count; i++, inst++, mesh++) {
        u32 keep = inst->unk_9C;

        mem_set_fast(inst, 0, sizeof(ColiMeshInst));
        inst->unk_9C = keep;
        inst->pos.x = mesh->pos.x;
        inst->pos.y = mesh->pos.y;
        inst->pos.z = mesh->pos.z;
        inst->offset.x = mesh->pos.x - mesh->pivot.x;
        inst->offset.y = mesh->pos.y - mesh->pivot.y;
        inst->offset.z = mesh->pos.z - mesh->pivot.z;
        inst->rot[0] = mesh->rot[0];
        inst->rot[1] = mesh->rot[1];
        inst->rot[2] = mesh->rot[2];
        inst->prev_rot[0] = mesh->rot[0];
        inst->prev_rot[1] = mesh->rot[1];
        inst->prev_rot[2] = mesh->rot[2];
        mathutil_mtxA_from_identity();
        mathutil_mtxA_to_mtx(inst->mtx);
        mathutil_mtxA_translate_neg(&mesh->pivot);
        mathutil_mtxA_to_mtx(inst->prev_mtx);
        if (mesh->point != NULL) {
            inst->unk_98 = mesh->point[3];
        }
        inst->flags |= mesh->flags;
    }
    if (init_objects && g_coli_course->objects != NULL) {
        bg_motion_load(g_coli_course->objects, g_coli_course->object_count);
    }
    g_course_unit_length = g_coli_course->length[0] * (1.0f / 512.0f);
    g_course_units_per_length = 512.0f / g_coli_course->length[0];
    if (g_coli_course->track_nodes != NULL) {
        coli_course_link_checkpoints(course);
    }
}

/* Frees the course collision data (background.c releases its objects first). */
/* @orig main_rel 0x00014CB4 */
void coli_course_free(void) {
    if (g_coli_course != NULL) {
        if (g_coli_course->objects != NULL) {
            bg_motion_free(g_coli_course->objects, g_coli_course->object_count);
        }
        alloc_free(g_main_heap, g_coli_mesh_insts, "stcoli.c", 713);
        g_coli_mesh_insts = NULL;
        alloc_free(g_main_heap, g_coli_course, "stcoli.c", 715);
        g_coli_course = NULL;
    }
}

/* Queues the course collision file of `course` with load.c (to keep in ARAM with `permanent`). */
/* @orig main_rel 0x00014D5C */
void coli_course_prefetch(s32 course, BOOL permanent) {
    char path[32];

    sprintf(path, "stage/COLI_COURSE%02d.lz", course);
    if (permanent) {
        load_request_file(path, LOAD_REQ_FILE_PERMANENT);
    } else {
        load_request_file(path, LOAD_REQ_FILE);
    }
}

/* ColiCourse.areas of the loaded course (NULL without one). */
/* @orig main_rel 0x00014DC4 */
void* coli_course_get_areas(void) {
    if (g_coli_course != NULL) {
        return g_coli_course->areas;
    }
    return NULL;
}

/* Sets the links of the checkpoints listed for `course` (s_checkpoint_links); on course 7 the listed
 * checkpoints get axis-aligned start / end planes instead. */
/* @orig main_rel 0x00014DE8 */
static void coli_course_link_checkpoints(s32 course) {
    const ColiCheckpointLink* link;

    if (g_coli_course == NULL) {
        return;
    }
    if ((u32)course >= COLI_LINK_COURSE_NUM) {
        return;
    }
    link = s_checkpoint_links[course];
    if (link == NULL) {
        return;
    }
    for (; link->node >= 0; link++) {
        ColiTrackNode* node = &g_coli_course->track_nodes[link->node];
        ColiCheckpoint* cp;

        if (link->checkpoint >= node->checkpoint_count) {
            return;
        }
        cp = &node->checkpoints[link->checkpoint];
        if (link->start) {
            if (course == 7) {
                cp->plane_start.normal.x = 0.0f;
                cp->plane_start.normal.y = 0.0f;
                cp->plane_start.normal.z = 1.0f;
                cp->plane_start.d = -cp->pos_start.z;
            } else if (!cp->link_start) {
                cp->link_start = 1;
            }
        }
        if (link->end) {
            if (course == 7) {
                cp->plane_end.normal.x = 0.0f;
                cp->plane_end.normal.y = 0.0f;
                cp->plane_end.normal.z = -1.0f;
                cp->plane_end.d = cp->pos_end.z;
            } else if (!cp->link_end) {
                cp->link_end = 1;
            }
        }
    }
}

/* The course collision work area. */
/* @orig main_rel 0x00014F04 */
ColiWork* coli_get_work(void) { return &stcoli_scratch()->work; }

/* Sphere sweep against a polygon: a sphere of `radius` moving to `pos` (from `prev`, `move` = pos -
 * prev) and the polygon of `nverts` corners. On a hit `pos` is moved back to where the sphere
 * touches the plane, `out_t` gets how far back (0: not at all, 1: to prev) and the result is TRUE.
 * Polygons facing away from the movement only count with flags bit 0x00400000. */
/* @orig main_rel 0x00014F18 */
BOOL coli_poly_sweep_sphere(Vec* pos, const Vec* prev, const Vec* move, f32* out_t, const ColiPoly* poly, s32 nverts,
                            u32 flags, f32 radius) {
    const Vec* edge_end[14];
    Vec hit;
    Vec closest_a;
    Vec closest_b;
    StcoliScratch* scratch;
    f32 dn;
    f32 dist;
    f32 t_hit;
    f32 t_touch;
    f32 radius2;
    s32 i;

    dn = ppc_dot3(poly->plane.normal.x, poly->plane.normal.y, poly->plane.normal.z, move->x, move->y, move->z);
    if (dn > 0.0f && !(flags & 0x00400000)) {
        return FALSE;
    }
    dist = ppc_dot3(poly->plane.normal.x, poly->plane.normal.y, poly->plane.normal.z, pos->x, pos->y, pos->z) +
           poly->plane.d;
    t_hit = dist / dn;
    if (1.0f < t_hit || !coli_is_finite(t_hit)) {
        return FALSE;
    }
    t_touch = (dist - radius) / dn;
    if (t_touch < 0.0f || !coli_is_finite(t_touch)) {
        return FALSE;
    }
    if (t_hit < 0.0f) {
        t_hit = 0.0f;
    }
    hit.x = ppc_fmadds(move->x, -t_hit, pos->x);
    hit.y = ppc_fmadds(move->y, -t_hit, pos->y);
    hit.z = ppc_fmadds(move->z, -t_hit, pos->z);

    /* port: sic: the far end of edge i is corner i except for the last edge (whose far end is corner
     * 0), so all but the last edge are tested as single points. */
    for (i = 0; i < nverts - 1; i++) {
        edge_end[i] = &poly->pts[i];
    }
    edge_end[nverts - 1] = &poly->pts[0];

    radius2 = radius * radius;
    scratch = stcoli_scratch();
    for (i = 0; i < nverts; i++) {
        const Vec* corner = &poly->pts[i];
        const Vec* edge_normal = &poly->pts[nverts + i];

        scratch->tmp.x = hit.x - corner->x;
        scratch->tmp.y = hit.y - corner->y;
        scratch->tmp.z = hit.z - corner->z;
        if (ppc_dot3(scratch->tmp.x, scratch->tmp.y, scratch->tmp.z, edge_normal->x, edge_normal->y, edge_normal->z) <
            0.0f) {
            /* outside this edge: the sphere must reach the edge */
            if (coli_segment_segment_dist2(pos, prev, corner, edge_end[i], &closest_a, &closest_b) > radius2) {
                return FALSE;
            }
        }
    }
    if (t_touch > 1.0f) {
        t_touch = 1.0f;
    }
    pos->x = ppc_fmadds(move->x, -t_touch, pos->x);
    pos->y = ppc_fmadds(move->y, -t_touch, pos->y);
    pos->z = ppc_fmadds(move->z, -t_touch, pos->z);
    *out_t = 1.0f - t_touch;
    return TRUE;
}

/* Whether a sphere of `radius` at `pos` (coming from `prev`) touches the polygon of `nverts` (at
 * most 4) corners: the polygon must lie within -5 .. +10 of the sphere's centre along its normal, and
 * the centre must be inside the polygon or the movement pass within `radius` of an edge (measured in
 * the polygon's plane). */
/* @orig main_rel 0x00015248 */
BOOL coli_poly_touch_sphere(const Vec* pos, const Vec* prev, const ColiPoly* poly, s32 nverts, f32 radius) {
    Vec local[8];
    Vec u;
    Vec c;
    Vec origin;
    Vec local_prev;
    Vec closest_a;
    Vec closest_b;
    const Vec* n = &poly->plane.normal;
    StcoliScratch* scratch;
    BOOL near_plane;
    f32 radius2;
    s32 i;

    if (nverts > 4) {
        return FALSE;
    }

    /* A frame at `pos` whose y axis is the polygon's normal and x axis lies along its first edge. */
    u.x = poly->pts[1].x - poly->pts[0].x;
    u.y = poly->pts[1].y - poly->pts[0].y;
    u.z = poly->pts[1].z - poly->pts[0].z;
    c.y = ppc_fnmsubs(u.x, n->z, u.z * n->x);
    c.x = ppc_fnmsubs(u.z, n->y, u.y * n->z);
    c.z = ppc_fnmsubs(u.y, n->x, u.x * n->y);
    {
        f32 ux = ppc_fnmsubs(n->z, c.y, n->y * c.z);
        f32 uy = ppc_fnmsubs(n->x, c.z, n->z * c.x);
        f32 uz = ppc_fnmsubs(n->y, c.x, n->x * c.y);

        u.x = ux;
        u.y = uy;
        u.z = uz;
    }
    mathutil_vec_normalize_len(&u);
    mathutil_vec_normalize_len(&c);
    g_mtxa[0][0] = u.x;
    g_mtxa[0][1] = n->x;
    g_mtxa[0][2] = c.x;
    g_mtxa[0][3] = pos->x;
    g_mtxa[1][0] = u.y;
    g_mtxa[1][1] = n->y;
    g_mtxa[1][2] = c.y;
    g_mtxa[1][3] = pos->y;
    g_mtxa[2][0] = u.z;
    g_mtxa[2][1] = n->z;
    g_mtxa[2][2] = c.z;
    g_mtxa[2][3] = pos->z;
    mathutil_mtxA_rigid_invert();

    /* Near the plane: for some corner the centre lies between 5 below and 10 above it along the normal. */
    near_plane = FALSE;
    for (i = 0; i < nverts; i++) {
        f32 h;

        mathutil_mtxA_tf_point(&poly->pts[i], &local[i]);
        h = -local[i].y;
        if (-5.0f <= h && h <= 10.0f) {
            near_plane = TRUE;
        }
    }
    if (!near_plane) {
        return FALSE;
    }

    /* If the centre is on the inward side of every edge, it is inside the polygon. */
    scratch = stcoli_scratch();
    for (i = 0; i < nverts; i++) {
        const Vec* corner = &poly->pts[i];
        const Vec* edge_normal = &poly->pts[nverts + i];

        scratch->tmp.x = pos->x - corner->x;
        scratch->tmp.y = pos->y - corner->y;
        scratch->tmp.z = pos->z - corner->z;
        if (ppc_dot3(scratch->tmp.x, scratch->tmp.y, scratch->tmp.z, edge_normal->x, edge_normal->y, edge_normal->z) <
            0.0f) {
            break;
        }
    }
    if (i == nverts) {
        return TRUE;
    }

    /* Else: the movement (prev to the centre) must pass within `radius` of an edge, both flattened along the
     * normal onto the plane through the centre. */
    origin.x = 0.0f;
    origin.y = 0.0f;
    origin.z = 0.0f;
    mathutil_mtxA_tf_point(prev, &local_prev);
    radius2 = radius * radius;
    local_prev.y = 0.0f;
    local[0].y = 0.0f;
    for (i = 0; i < nverts; i++) {
        s32 next = (i == nverts - 1) ? 0 : i + 1;

        local[next].y = 0.0f;
        if (coli_segment_segment_dist2(&origin, &local_prev, &local[i], &local[next], &closest_a, &closest_b) < radius2) {
            return TRUE;
        }
    }
    return FALSE;
}

/* The grid cell of a mesh under `p` (-1 outside the grid; inlined on the console). */
static inline s32 coli_mesh_cell(const ColiMesh* mesh, const Vec* p) {
    s32 x = coli_floor_s32((p->x - mesh->grid_x) / mesh->cell_w);
    s32 z = coli_floor_s32((p->z - mesh->grid_z) / mesh->cell_d);

    if (x < 0 || x >= mesh->grid_nx) {
        return -1;
    }
    if (z < 0 || z >= mesh->grid_nz) {
        return -1;
    }
    return x + z * mesh->grid_nx;
}

/* The collision query of a moving sphere (radius from `car`, else 2): from `prev` to `pos` against
 * the track (with `flags` & 5, the track search coli_track_search over `nodes`), the course's
 * meshes (surface kinds 0..10 = flags bits 0..10; COLI_HIT_SWEPT_KINDS swept with the sphere, the others as a
 * ray) and its objects (flags & COLI_HIT_OBJECT_KINDS). On a hit `pos`, `out_normal` and `out_t` get the nearest
 * hit and the result is TRUE. */
/* @orig main_rel 0x00015578 */
BOOL coli_course_hit(Vec* pos, const Vec* prev, f32* out_t, Vec* out_normal, u32 flags, s32* nodes, s32 node_count,
                     ColiTrackQuery* query, ColiCurveCache* cache, Car* car) {
    /* hits[4] of the work area takes the nearest mesh or object hit. */
    StcoliScratch* scratch = stcoli_scratch();
    ColiWork* work = &scratch->work;
    Vec* hit_pos = &scratch->work.hits[4].pos;
    Vec* hit_normal = &scratch->work.hits[4].normal;
    s32 hit_mesh = -1;
    u32 screens;
    Vec start;
    Vec p0;
    Vec p1;
    Vec move;
    ColiMesh* mesh;
    ColiHit* best;
    s32 m;

    screens = bg_screen_bit();
    coli_work_reset(work);
    if (car != NULL) {
        work->radius = car->coli_radius;
        work->car_half_width = car->half_width;
    } else {
        work->radius = 2.0f;
        work->car_half_width = 0.0f;
        work->car_query = NULL;
    }
    /* t = 10: later than any hit time (0 .. 1), so the first hit replaces it. */
    work->hits[4].t = 10.0f;
    start = *pos;
    mesh = g_coli_course->meshes;
    if (flags & 5) {
        coli_track_search(pos, prev, flags, nodes, node_count, query, cache);
    }
    /* With 0x04000000 on course 15, surface kind 2 (COLI_HIT_FLAG_00000004) is not tested on the meshes (the objects
     * never test it; the track search above has already run). */
    if ((flags & 0x04000000) && stage_get_course() == 15) {
        flags &= ~COLI_HIT_FLAG_00000004;
    }

    /* The meshes. */
    if (flags & COLI_HIT_MESH_SEARCH_KINDS) {
        for (m = 0; m < g_coli_course->mesh_count; m++, mesh++) {
            s32 cell;
            s32 pass;

            p0 = start;
            p1 = *prev;
            /* Meshes after the first are tested in their own space: the start by the mesh's matrix, prev by its
             * previous one (mesh 0 is used as it is). */
            if (m > 0) {
                ColiMeshInst* inst = &g_coli_mesh_insts[m];

                mathutil_mtxA_from_mtx(inst->mtx);
                mathutil_mtxA_rigid_inv_tf_point(&p0, &p0);
                mathutil_mtxA_from_mtx(inst->prev_mtx);
                mathutil_mtxA_rigid_inv_tf_point(&p1, &p1);
            }
            /* The grid cell under prev; outside the grid the mesh is skipped. */
            cell = coli_mesh_cell(mesh, &p1);
            if (cell < 0) {
                continue;
            }
            /* Try quads first, then triangles. */
            for (pass = 0; pass < 2; pass++) {
                s16** const* grids;
                s32 nverts;
                Vec p0_save;
                s32 kind;

                if (pass == 0) {
                    grids = mesh->quad_grids;
                    nverts = 4;
                } else {
                    nverts = 3;
                    grids = mesh->tri_grids;
                }
                if (grids == NULL || hit_mesh >= 0) {
                    continue;
                }
                move.x = p0.x - p1.x;
                move.y = p0.y - p1.y;
                move.z = p0.z - p1.z;
                p0_save = p0;
                for (kind = 0; kind < COLI_MESH_KIND_NUM; kind++) {
                    s32 grid;
                    s16* list;

                    if (!(flags & (1u << kind))) {
                        continue;
                    }
                    /* Kind 10 has a grid per screen count (bg_screen_bit 1, 2, 4, 8: grids 10 .. 13). */
                    grid = kind;
                    if (kind == 10) {
                        if (screens == 2) {
                            grid = kind + 1;
                        } else if (screens == 4) {
                            grid = kind + 2;
                        } else if (screens == 8) {
                            grid = kind + 3;
                        }
                    }
                    list = grids[grid][cell];
                    if (list == NULL) {
                        continue;
                    }
                    for (; *list >= 0; list++) {
                        const ColiPoly* poly;
                        f32 t;
                        BOOL hit;

                        if (nverts == 4) {
                            poly = &mesh->quads[*list];
                        } else {
                            poly = coli_tri_poly(&mesh->tris[*list]);
                        }
                        if ((1u << kind) & COLI_HIT_SWEPT_KINDS) {
                            if (!coli_poly_sweep_sphere(&p0, &p1, &move, &t, poly, nverts, flags, work->radius)) {
                                continue;
                            }
                        } else {
                            /* a ray from p0 back to p1 */
                            const Vec* n = &poly->plane.normal;
                            f32 dn = ppc_dot3(n->x, n->y, n->z, move.x, move.y, move.z);

                            if (dn > 0.0f) {
                                hit = FALSE;
                            } else {
                                f32 tt = (poly->plane.d + ppc_dot3(n->x, n->y, n->z, p0.x, p0.y, p0.z)) / dn;

                                if (tt < 0.0f || 1.0f < tt || !coli_is_finite(tt)) {
                                    hit = FALSE;
                                } else {
                                    StcoliScratch* s = stcoli_scratch();
                                    Vec q;
                                    s32 i;

                                    q.x = ppc_fmadds(move.x, -tt, p0.x);
                                    q.y = ppc_fmadds(move.y, -tt, p0.y);
                                    q.z = ppc_fmadds(move.z, -tt, p0.z);
                                    hit = TRUE;
                                    /* Check that q is inside the polygon. */
                                    for (i = 0; i < nverts; i++) {
                                        const Vec* corner = &poly->pts[i];
                                        const Vec* edge_normal = &poly->pts[nverts + i];

                                        s->tmp.x = q.x - corner->x;
                                        s->tmp.y = q.y - corner->y;
                                        s->tmp.z = q.z - corner->z;
                                        if (ppc_dot3(s->tmp.x, s->tmp.y, s->tmp.z, edge_normal->x, edge_normal->y,
                                                     edge_normal->z) < 0.0f) {
                                            hit = FALSE;
                                            break;
                                        }
                                    }
                                    if (hit) {
                                        p0 = q;
                                        t = 1.0f - tt;
                                    }
                                }
                            }
                            if (!hit) {
                                continue;
                            }
                        }
                        /* The nearest hit so far (a tie takes the later polygon) goes into hits[4]. */
                        if (t <= scratch->work.hits[4].t) {
                            *hit_pos = p0;
                            *hit_normal = poly->plane.normal;
                            scratch->work.hits[4].t = t;
                            scratch->work.hits[4].flags = 1u << kind;
                            hit_mesh = m;
                            p0 = p0_save;
                        }
                    }
                    /* The first kind with a hit ends the mesh search: later kinds, passes and meshes are not tested. */
                    if (hit_mesh >= 0) {
                        break;
                    }
                }
            }
        }
    }

    /* The objects. */
    /* From coli_object_first on; on course 10 only while nodes[0] is 0x7F .. 0x8E. */
    if ((flags & COLI_HIT_OBJECT_KINDS) &&
        !(stage_get_course() == 10 && (nodes[0] <= 0x7E || nodes[0] >= 0x8F))) {
        ColiObject* obj = &g_coli_course->objects[g_coli_course->coli_object_first];
        s32 i;

        for (i = g_coli_course->coli_object_first; i < g_coli_course->object_count; i++, obj++) {
            ColiObjectColi* coli = obj->tmpl->coli;
            ColiObjectPrev* pv;
            BOOL scaled;
            f32 radius;
            f32 t;
            Vec p0_save;
            s32 k;

            /* An object without collision data ends the list; objects not shown for this screen count (flags bits
             * 0..3) or without an asked kind of COLI_HIT_OBJECT_KINDS are skipped. */
            if (coli == NULL) {
                break;
            }
            if (!(obj->flags & screens)) {
                continue;
            }
            if (!(coli->flags & flags & COLI_HIT_OBJECT_KINDS)) {
                continue;
            }
            pv = obj->prev;
            scaled = !(1.0f == obj->scale.x && 1.0f == obj->scale.y && 1.0f == obj->scale.z);
            coli_mtxa_from_object(obj->mtx, &obj->pos, obj->rot, &obj->scale, scaled);
            mathutil_mtxA_tf_point(&coli->center, &p0);
            if (scaled) {
                f32 smax = (obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y;
                f32 smin;
                f32 r;
                f32 dx;
                f32 dy;
                f32 dz;

                /* Scaled object: its bounding sphere grows by the largest scale. */
                smax = (obj->scale.z > smax) ? obj->scale.z : smax;
                dx = p0.x - start.x;
                dy = p0.y - start.y;
                dz = p0.z - start.z;
                r = coli->radius * smax;
                /* Skip the object when the centre of its sphere is farther than that from the start. */
                if (ppc_len2(dx, dy, dz) > r * r) {
                    continue;
                }
                /* The query sphere's radius in the object's space: divided by the smallest scale. */
                smin = (obj->scale.x < obj->scale.y) ? obj->scale.x : obj->scale.y;
                smin = (obj->scale.z < smin) ? obj->scale.z : smin;
                radius = stcoli_scratch()->work.radius / smin;
                mathutil_mtxA_push();
                mathutil_mtxA_invert();
                mathutil_mtxA_tf_point(&start, &p0);
                mathutil_mtxA_pop();
            } else {
                f32 dx = p0.x - start.x;
                f32 dy = p0.y - start.y;
                f32 dz = p0.z - start.z;

                if (ppc_len2(dx, dy, dz) > coli->radius * coli->radius) {
                    continue;
                }
                radius = stcoli_scratch()->work.radius;
                mathutil_mtxA_rigid_inv_tf_point(&start, &p0);
            }

            /* the previous position in the object's previous space */
            mathutil_mtxA_push();
            scaled = !(1.0f == pv->scale.x && 1.0f == pv->scale.y && 1.0f == pv->scale.z);
            coli_mtxa_from_object(obj->mtx, &pv->pos, pv->rot, &pv->scale, scaled);
            if (scaled) {
                mathutil_mtxA_invert();
                mathutil_mtxA_tf_point(prev, &p1);
            } else {
                mathutil_mtxA_rigid_inv_tf_point(prev, &p1);
            }
            mathutil_mtxA_pop();

            move.x = p0.x - p1.x;
            move.y = p0.y - p1.y;
            move.z = p0.z - p1.z;
            p0_save = p0;
            for (k = 0; k < coli->quad_count; k++) {
                if (coli_poly_sweep_sphere(&p0, &p1, &move, &t, &coli->quads[k], 4, flags, radius) &&
                    t <= scratch->work.hits[4].t) {
                    mathutil_mtxA_tf_point(&p0, hit_pos);
                    mathutil_mtxA_tf_vec(&coli->quads[k].plane.normal, hit_normal);
                    scratch->work.hits[4].t = t;
                    hit_mesh = 0;
                    scratch->work.hits[4].flags = coli->flags & COLI_HIT_OBJECT_KINDS;
                    p0 = p0_save;
                }
            }
            for (k = 0; k < coli->tri_count; k++) {
                if (coli_poly_sweep_sphere(&p0, &p1, &move, &t, coli_tri_poly(&coli->tris[k]), 3, flags, radius) &&
                    t <= scratch->work.hits[4].t) {
                    mathutil_mtxA_tf_point(&p0, hit_pos);
                    mathutil_mtxA_tf_vec(&coli->tris[k].plane.normal, hit_normal);
                    scratch->work.hits[4].t = t;
                    hit_mesh = 0;
                    scratch->work.hits[4].flags = coli->flags & COLI_HIT_OBJECT_KINDS;
                    p0 = p0_save;
                }
            }
        }
    }

    /* A hit on a moving mesh is in its space. */
    if (hit_mesh > 0) {
        mathutil_mtxA_from_mtx(g_coli_mesh_insts[hit_mesh].mtx);
        mathutil_mtxA_tf_point(hit_pos, hit_pos);
        mathutil_mtxA_tf_vec(hit_normal, hit_normal);
    }

    /* hits[4].push: along the hit normal, as long as the start minus the hit point projected on the normal
     * (0.5 longer for surface kind 2 and the objects, flags 0x3804). */
    if (scratch->work.hits[4].flags != 0) {
        StcoliScratch* s = stcoli_scratch();
        f32 c;
        f32 len;

        s->tmp.x = start.x - hit_pos->x;
        s->tmp.y = start.y - hit_pos->y;
        s->tmp.z = start.z - hit_pos->z;
        c = mathutil_vec_dot_normalized(&s->tmp, hit_normal);
        if (coli_is_finite(c)) {
            s->tmp.x *= c;
            s->tmp.y *= c;
            s->tmp.z *= c;
        }
        if (scratch->work.hits[4].flags & 0x3804) {
            len = 0.5f + mathutil_sqrt(ppc_len2(s->tmp.x, s->tmp.y, s->tmp.z));
        } else {
            len = mathutil_sqrt(ppc_len2(s->tmp.x, s->tmp.y, s->tmp.z));
        }
        s->work.hits[4].push.x = hit_normal->x * len;
        s->work.hits[4].push.y = hit_normal->y * len;
        s->work.hits[4].push.z = hit_normal->z * len;
    }

    /* The result: hits[3] (the track search) or hits[4] (meshes and objects), the smaller t (a tie takes
     * hits[4]; hits[4] is cleared when hits[3] wins). */
    work = &stcoli_scratch()->work;
    if (work->hits[3].flags == 0 && work->hits[4].flags == 0 && work->hits[0].flags == 0) {
        return FALSE;
    }
    if (work->hits[3].flags == 0) {
        best = &work->hits[4];
    } else if (work->hits[4].flags == 0) {
        best = &work->hits[3];
    } else if (work->hits[3].t < work->hits[4].t) {
        work->hits[4].flags = 0;
        best = &work->hits[3];
    } else {
        best = &work->hits[4];
    }
    *pos = best->pos;
    *out_normal = best->normal;
    *out_t = best->t;
    return TRUE;
}

/* Which surface kinds (bits 0..10 of `kinds`) of the course's meshes a sphere of radius 2.5 at
 * `pos` (coming from `prev`) touches, plus, with `kinds` & (COLI_TOUCH_DAMAGE | COLI_TOUCH_OBJECT), its objects:
 * COLI_TOUCH_DAMAGE for objects flagged COLI_OBJECT_FLAG_DAMAGING, else COLI_TOUCH_OBJECT (then `pos` is set to the
 * object's position and the object is flagged COLI_OBJECT_FLAG_TOUCHED). `node` is not used. */
/* @orig main_rel 0x000163BC */
u32 coli_course_touch_objects(Vec* pos, const Vec* prev, u32 kinds, s32 node) {
    u32 result = 0;
    Vec start;
    Vec p0;
    Vec p1;
    ColiMesh* mesh;
    s32 m;

    (void)node; /* port: the console compares it with the node count and discards the result */
    start = *pos;
    mesh = g_coli_course->meshes;
    for (m = 0; m < g_coli_course->mesh_count; m++, mesh++) {
        s32 cell;
        s32 pass;

        p0 = start;
        p1 = *prev;
        /* Meshes after the first are tested in their own space: the start by the mesh's matrix, prev by its
         * previous one (mesh 0 is used as it is). */
        if (m > 0) {
            ColiMeshInst* inst = &g_coli_mesh_insts[m];

            mathutil_mtxA_from_mtx(inst->mtx);
            mathutil_mtxA_rigid_inv_tf_point(&p0, &p0);
            mathutil_mtxA_from_mtx(inst->prev_mtx);
            mathutil_mtxA_rigid_inv_tf_point(&p1, &p1);
        }
        /* The grid cell under prev; outside the grid the mesh is skipped. */
        cell = coli_mesh_cell(mesh, &p1);
        if (cell < 0) {
            continue;
        }
        /* Check quads first, then triangles. */
        for (pass = 0; pass < 2; pass++) {
            s16** const* grids;
            s32 nverts;
            Vec p0_save;
            s32 kind;

            if (pass == 0) {
                grids = mesh->quad_grids;
                nverts = 4;
            } else {
                nverts = 3;
                grids = mesh->tri_grids;
            }
            if (grids == NULL) {
                continue;
            }
            p0_save = p0;
            for (kind = 0; kind < COLI_MESH_KIND_NUM; kind++) {
                s16* list;

                if (!(kinds & (1u << kind))) {
                    continue;
                }
                list = grids[kind][cell];
                if (list == NULL) {
                    continue;
                }
                for (; *list >= 0; list++) {
                    const ColiPoly* poly;

                    if (nverts == 4) {
                        poly = &mesh->quads[*list];
                    } else {
                        poly = coli_tri_poly(&mesh->tris[*list]);
                    }
                    /* Every touched kind is added to the result (unlike coli_course_hit, all kinds and polygons are
                     * tested). */
                    if (coli_poly_touch_sphere(&p0, &p1, poly, nverts, 2.5f)) {
                        result |= 1u << kind;
                        p0 = p0_save;
                    }
                }
            }
        }
    }

    if (kinds & (COLI_TOUCH_DAMAGE | COLI_TOUCH_OBJECT)) {
        u32 screens = bg_screen_bit();
        ColiObject* obj = &g_coli_course->objects[g_coli_course->touch_object_first];
        s32 i;

        for (i = g_coli_course->touch_object_first; i < g_coli_course->object_count; i++, obj++) {
            ColiObjectColi* coli = obj->tmpl->coli;
            ColiObjectPrev* pv;
            BOOL scaled;
            Vec p0_save;
            s32 k;

            /* The list ends at the first object without collision data or without collision flag COLI_TOUCH_OBJECT. */
            if (coli == NULL || !(coli->flags & COLI_TOUCH_OBJECT)) {
                break;
            }
            /* Skip objects not shown for this screen count (bg_screen_bit, flags bits 0..3). */
            if (!(obj->flags & screens)) {
                continue;
            }
            if (!(obj->extra_flags & g_bg_work.race_object_bits)) {
                continue;
            }
            /* Damaging objects need COLI_TOUCH_DAMAGE; others need COLI_TOUCH_OBJECT. */
            if (obj->flags & COLI_OBJECT_FLAG_DAMAGING) {
                if (!(kinds & COLI_TOUCH_DAMAGE)) {
                    continue;
                }
            } else if (!(kinds & COLI_TOUCH_OBJECT)) {
                continue;
            }
            pv = obj->prev;
            scaled = !(1.0f == obj->scale.x && 1.0f == obj->scale.y && 1.0f == obj->scale.z);
            coli_mtxa_from_object(obj->mtx, &obj->pos, obj->rot, &obj->scale, scaled);
            mathutil_mtxA_tf_point(&coli->center, &p0);
            if (scaled) {
                f32 smax = (obj->scale.x > obj->scale.y) ? obj->scale.x : obj->scale.y;
                f32 r;
                f32 dx;
                f32 dy;
                f32 dz;

                /* Scaled object: its bounding sphere grows by the largest scale; then the start goes into the object's
                 * space by the full inverse. */
                smax = (obj->scale.z > smax) ? obj->scale.z : smax;
                dx = p0.x - start.x;
                dy = p0.y - start.y;
                dz = p0.z - start.z;
                r = coli->radius * smax;
                if (ppc_len2(dx, dy, dz) > r * r) {
                    continue;
                }
                mathutil_mtxA_push();
                mathutil_mtxA_invert();
                mathutil_mtxA_tf_point(&start, &p0);
                mathutil_mtxA_pop();
            } else {
                /* Unscaled object: same bounding test with the plain radius, then rigid inverse transform. */
                f32 dx = p0.x - start.x;
                f32 dy = p0.y - start.y;
                f32 dz = p0.z - start.z;

                if (ppc_len2(dx, dy, dz) > coli->radius * coli->radius) {
                    continue;
                }
                mathutil_mtxA_rigid_inv_tf_point(&start, &p0);
            }

            /* prev goes into the object's space by its previous transform (ColiObject.prev). */
            mathutil_mtxA_push();
            scaled = !(1.0f == pv->scale.x && 1.0f == pv->scale.y && 1.0f == pv->scale.z);
            coli_mtxa_from_object(obj->mtx, &pv->pos, pv->rot, &pv->scale, scaled);
            if (scaled) {
                mathutil_mtxA_invert();
                mathutil_mtxA_tf_point(prev, &p1);
            } else {
                mathutil_mtxA_rigid_inv_tf_point(prev, &p1);
            }
            mathutil_mtxA_pop();

            /* port: the console also computes p0 - p1 here and never uses it */
            p0_save = p0;
            for (k = 0; k < coli->quad_count; k++) {
                if (coli_poly_touch_sphere(&p0, &p1, &coli->quads[k], 4, 2.5f)) {
                    if (obj->flags & COLI_OBJECT_FLAG_DAMAGING) {
                        result |= COLI_TOUCH_DAMAGE;
                    } else {
                        result |= COLI_TOUCH_OBJECT;
                        *pos = obj->pos;
                        obj->flags |= COLI_OBJECT_FLAG_TOUCHED;
                    }
                    p0 = p0_save;
                }
            }
            for (k = 0; k < coli->tri_count; k++) {
                if (coli_poly_touch_sphere(&p0, &p1, coli_tri_poly(&coli->tris[k]), 3, 2.5f)) {
                    if (obj->flags & COLI_OBJECT_FLAG_DAMAGING) {
                        result |= COLI_TOUCH_DAMAGE;
                    } else {
                        result |= COLI_TOUCH_OBJECT;
                        *pos = obj->pos;
                        obj->flags |= COLI_OBJECT_FLAG_TOUCHED;
                    }
                    p0 = p0_save;
                }
            }
        }
    }
    return result;
}

/* ---------------------------------------------------------------------------------------------
 * The track. */

/* Finds the track node containing `pos`, walking from `node` (forwards past the end plane,
 * backwards past the start plane; at most 10 nodes) and starting with checkpoint `*io_branch` (0
 * counts as 1). With `same_branch_count` the walk stays on nodes with as many checkpoints as the
 * first one and follows only linked checkpoints. Returns the node (-1: not found); on success
 * `*io_branch` is the checkpoint and `*out_t` where in it (0 at the start plane .. 1 at the end). */
/* @orig main_rel 0x00016BA0 */
s32 coli_track_find_node(const Vec* pos, f32* out_t, s32 node, s32* io_branch, BOOL same_branch_count) {
    /* Course 25 accepts positions up to 1.7 behind a plane (else 0.001). */
    ColiTrackNode* nodes;
    s32 node_count;
    s32 branch;
    s32 found = -1;
    s32 first_count;
    s32 tries;
    s32 i;
    BOOL is_loop;
    f32 tolerance;

    tolerance = (stage_get_course() == 25) ? 1.7f : 0.001f;
    *out_t = 0.0f;
    node_count = g_coli_course->track_node_count;
    nodes = g_coli_course->track_nodes;
    if (node < 0 || node_count <= node) {
        node = 0;
    }
    branch = *io_branch;
    is_loop = g_coli_course->is_loop;
    if (branch == 0) {
        branch = 1;
    }
    tries = (node_count >= 10) ? 10 : node_count;
    first_count = nodes[node].checkpoint_count;
    for (i = 0; i < tries; i++) {
        s32 index = (node + node_count) % node_count;
        s32 cp_index;
        ColiCheckpoint* cp;
        f32 d_start;
        f32 d_end;
        BOOL before_end;
        BOOL after_start;

        /* With same_branch_count the walk stops at a node with another checkpoint count. */
        if (same_branch_count && first_count != nodes[index].checkpoint_count) {
            break;
        }
        /* A branch beyond the node's checkpoints takes its last one. */
        if (branch != 0 && nodes[index].checkpoint_count <= branch) {
            cp_index = nodes[index].checkpoint_count - 1;
        } else {
            cp_index = branch;
        }
        cp = &nodes[index].checkpoints[cp_index];
        d_start = coli_plane_dist(&cp->plane_start, pos);
        d_end = coli_plane_dist(&cp->plane_end, pos);
        /* Node 0 and the last node test z = 0 (the start / goal line) instead of their open start / end plane;
         * on a closed circuit (is_loop) that test passes (for the last node not on course 41). */
        if (index == 0) {
            before_end = (-tolerance <= d_end);
            after_start = (pos->z < 0.0f);
            if (is_loop) {
                after_start = TRUE;
            }
        } else if (index == node_count - 1) {
            before_end = (pos->z >= 0.0f);
            after_start = (-tolerance <= d_start);
            if (is_loop && stage_get_course() != 41) {
                before_end = TRUE;
            }
        } else {
            before_end = (-tolerance <= d_end);
            after_start = (-tolerance <= d_start);
        }
        /* Past the end plane: the next node; before the start plane: the previous one (with same_branch_count
         * only through linked checkpoints). */
        if (!before_end) {
            if (same_branch_count && !cp->link_end) {
                break;
            }
            node++;
        } else if (!after_start) {
            if (same_branch_count && !cp->link_start) {
                break;
            }
            node--;
        } else {
            *io_branch = cp_index;
            found = index;
            *out_t = d_start / (d_start + d_end);
            break;
        }
    }
    return found;
}

/* Where `pos` is in checkpoint `branch` of track node `node` (0 at the start plane .. 1 at the end
 * plane, clamped at the planes; the first and the last node use the z = 0 plane of the start/goal
 * line instead of their open end). */
/* @orig main_rel 0x00016E68 */
f32 coli_track_get_node_t(const Vec* pos, s32 node, s32 branch) {
    s32 node_count;
    ColiCheckpoint* cp;
    f32 tolerance;
    f32 d_start;
    f32 d_end;

    tolerance = (stage_get_course() == 25) ? 1.7f : 0.001f;
    node_count = g_coli_course->track_node_count;
    if (node < 0 || node_count <= node) {
        node = 0;
    }
    cp = &g_coli_course->track_nodes[node].checkpoints[branch];
    if (node == 0) {
        if (!(pos->z < 0.0f)) {
            return 0.0f;
        }
        d_end = coli_plane_dist(&cp->plane_end, pos);
        if (!(-tolerance <= d_end)) {
            return 1.0f;
        }
        d_start = coli_plane_dist(&cp->plane_start, pos);
    } else if (node == node_count - 1) {
        if (!(pos->z >= 0.0f)) {
            return 1.0f;
        }
        d_start = coli_plane_dist(&cp->plane_start, pos);
        if (!(-tolerance <= d_start)) {
            return 0.0f;
        }
        d_end = coli_plane_dist(&cp->plane_end, pos);
    } else {
        d_end = coli_plane_dist(&cp->plane_end, pos);
        if (!(-tolerance <= d_end)) {
            return 1.0f;
        }
        d_start = coli_plane_dist(&cp->plane_start, pos);
        if (!(-tolerance <= d_start)) {
            return 0.0f;
        }
    }
    return d_start / (d_start + d_end);
}

/* An entry for a skipped node in the query's track info (inlined on the console). */
static inline void coli_track_info_add_none(ColiTrackQuery* query) {
    if (query != NULL) {
        ColiTrackInfo* info = query->info;

        info->segs[info->count] = NULL;
        info->width[info->count] = 1.0f;
        info->entry_flags[info->count] = 0;
        info->node[info->count] = -1;
        if (info->count < COLI_TRACK_INFO_NUM - 1) {
            info->count++;
        }
    }
}

/* The track search of a query: for every node of `nodes` (only the last ones: 1 .. node_count - 1
 * when there are several) finds the node containing the position (pos, prev or halfway, by flags
 * bits 0x80000 / 0x40000), then searches its segment tree (the segment kind functions add the
 * segments to the work area and test the track surfaces). Picks the nearest hit of the work area's
 * list into hits[2] and, by flags & 5, the result into hits[3] (TRUE when there is one). */
/* @orig main_rel 0x00017098 */
BOOL coli_track_search(const Vec* pos, const Vec* prev, u32 flags, s32* nodes, s32 node_count, ColiTrackQuery* query,
                       ColiCurveCache* cache) {
    ColiWork* work;
    s32 skipped = 0;
    BOOL multi = FALSE;
    s32 first;
    s32 last;
    s32 i;
    ColiHit* best;

    if (query != NULL) {
        query->info->count = 0;
        query->info->flags = 0;
        query->info->wall_hit_dropped = 0;
    }
    if (cache != NULL) {
        cache->depth = 0;
    }
    /* Several branches: flags 0x01800000 together with any of 0xF8000000. */
    if ((flags & 0x01800000) && (flags & 0xF8000000)) {
        multi = TRUE;
    }
    /* Node i is searched only with bit 0x80000000 >> i; 0x40000000 is added when 0x80000000 is set, else
     * 0x80000000. */
    if (multi) {
        flags |= (flags & 0x80000000) ? 0x40000000u : 0x80000000u;
    }
    if (node_count > 1) {
        last = node_count - 1;
        coli_get_work()->last_index = last;
        first = 1;
    } else {
        coli_get_work()->last_index = 1;
        first = 0;
        last = 0;
    }

    for (i = first; i <= last; i++) {
        s32 branch = i;
        s32 node = nodes[i];
        const Vec* p;
        Vec mid;
        f32 t;
        ColiTrackNode* tn;
        ColiTrackSeg* seg;
        f32 seg_t;
        Vec scale;

        if (multi && !(flags & (0x80000000u >> i))) {
            node = -1;
        }
        if (node < 0) {
            coli_track_info_add_none(query);
            skipped++;
            continue;
        }
        if (flags & 0x00080000) {
            mathutil_vec_lerp(0.5f, pos, prev, &mid);
            p = &mid;
        } else if (flags & 0x00040000) {
            p = prev;
        } else {
            p = pos;
        }
        /* With the same-branch flag, walk only nodes with the same checkpoint count. */
        if (flags & 0x00020000) {
            s32 b = branch;
            f32 tt;
            s32 found = coli_track_find_node(p, &tt, node, &b, TRUE);

            /* None found: the given node stays, its t from coli_track_get_node_t. */
            if (found < 0) {
                t = coli_track_get_node_t(p, node, branch);
            } else {
                node = found;
                t = tt;
                branch = b;
            }
        } else {
            node = coli_track_find_node(p, &t, node, &branch, FALSE);
        }
        if (node < 0) {
            coli_track_info_add_none(query);
            skipped++;
            continue;
        }

        tn = &g_coli_course->track_nodes[node];
        seg = tn->seg;
        /* t mapped onto checkpoint 0's t_start .. t_end. */
        seg_t = tn->checkpoints[0].t_start + t * (tn->checkpoints[0].t_end - tn->checkpoints[0].t_start);
        /* The node is skipped (no entry recorded) when both its tree and the search have a branch and they
         * differ. */
        if (branch != 0 && seg->branch != 0 && seg->branch != branch) {
            continue;
        }
        if (seg->flags & COLI_TRACK_SEG_SKIP) {
            continue;
        }
        work = coli_get_work();
        work->branch = branch;
        work->node = node;
        work->node_t = t;
        work->linked = (tn->checkpoints[branch].link_start && tn->checkpoints[branch].link_end) ? 1 : 0;
        /* linked is cleared when the previous query recorded last_index entries (never on course 8; on course 24
         * only on nodes 2-28, 31-51, 58-163 and 167-183). */
        if (query != NULL && work->last_index == query->prev->count) {
            if (stage_get_course() == 24) {
                if ((node >= 2 && node <= 28) || (node >= 31 && node <= 51) || (node >= 58 && node <= 163) ||
                    (node >= 167 && node <= 183)) {
                    coli_get_work()->linked = 0;
                }
            } else if (stage_get_course() != 8) {
                coli_get_work()->linked = 0;
            }
        }
        mathutil_mtxA_from_identity();
        scale.x = 1.0f;
        scale.y = 1.0f;
        scale.z = 1.0f;
        s_coli_seg_search_funcs[ppc_cntlzw(seg->flags & COLI_TRACK_SEG_KIND_MASK)](pos, prev, flags, seg, &scale, query,
                                                                                  cache, node, seg_t);
        coli_track_seg_search_children(pos, prev, flags, seg, &scale, branch, query, cache, node, seg_t);
        coli_get_work()->seg_count++;
    }
    coli_get_work()->seg_count += skipped;

    if (query != NULL) {
        ColiTrackInfo* info = query->info;

        /* With a dropped wall hit, flat entries (COLI_SEG_SHAPE_FLAT) also get 0x20000000; then every entry with
         * any of 0xF0000000 adds its flags to the info flags. */
        if (info->wall_hit_dropped != 0) {
            for (i = 0; i < query->info->count; i++) {
                if (query->info->entry_flags[i] & COLI_SEG_SHAPE_FLAT) {
                    query->info->entry_flags[i] |= 0x20000000;
                }
            }
        }
        for (i = 0; i < query->info->count; i++) {
            if (query->info->entry_flags[i] & 0xF0000000) {
                query->info->flags |= query->info->entry_flags[i];
            }
        }
        /* Several branches and not all of 0xF0000000 collected: search again without the bits 0xF8000000
         * (one pass). */
        if (multi && (query->info->flags & 0xF0000000) != 0xF0000000) {
            return coli_track_search(pos, prev, flags & 0x07FFFFFF, nodes, node_count, query, cache);
        }
    }

    /* the nearest hit of the list */
    work = coli_get_work();
    best = NULL;
    for (i = 0; i < work->list_count; i++) {
        ColiHit* h = &work->list[i];

        if (h->flags != 0 && (best == NULL || h->t < best->t)) {
            best = h;
        }
    }
    /* It becomes hits[2]; the query entries of the other hits lose their bits 0xF0000000. */
    if (best != NULL) {
        work->hits[2] = *best;
        if (query != NULL) {
            for (i = 0; i < coli_get_work()->list_count; i++) {
                ColiHit* h = &coli_get_work()->list[i];

                if (h->flags != 0 && h != best) {
                    query->info->entry_flags[coli_get_work()->list_ids[i]] &= 0x0FFFFFFF;
                }
            }
        }
    }

    /* flags & 5 = 5: hits[3] is the nearer of hits[1] and hits[2] (a tie keeps hits[1]). */
    work = coli_get_work();
    if ((flags & 5) == 5) {
        ColiHit* h;
        s32 j;

        if (work->hits[1].flags == 0 && work->hits[2].flags == 0) {
            return FALSE;
        }
        h = &work->hits[1];
        j = 0;
        if (work->hits[1].flags == 0) {
            j = 1;
            h = &work->hits[2];
            if (work->hits[2].flags == 0) {
                j = 2;
                h = &work->hits[3];
            }
        }
        best = h;
        for (; j < 2; j++, h++) {
            if (h->flags != 0 && h->t < best->t) {
                best = h;
            }
        }
        work->hits[3] = *best;
        return TRUE;
    }
    /* Else flags 1 takes hits[1], then flags 4 takes hits[2], when that one has a hit. */
    if ((flags & 1) && work->hits[1].flags != 0) {
        work->hits[3] = work->hits[1];
        return TRUE;
    }
    if ((flags & 4) && work->hits[2].flags != 0) {
        work->hits[3] = work->hits[2];
        return TRUE;
    }
    return FALSE;
}

/* Searches the segment tree of track node `node` at `t` (0..1 in its first checkpoint) for the
 * segments there (without a query: the work area's segment list only). `pos` is passed along
 * unused. */
/* @orig main_rel 0x00017920 */
void coli_track_search_node(s32 node, const Vec* pos, f32 t) {
    ColiTrackNode* tn = &g_coli_course->track_nodes[node];
    ColiCheckpoint* cp = tn->checkpoints;
    ColiTrackSeg* seg = tn->seg;
    f32 seg_t = cp->t_start + t * (cp->t_end - cp->t_start);
    ColiWork* work = coli_get_work();
    Vec scale;
    s32 count;

    coli_work_reset(work);
    work->radius = 2.0f;
    work->car_half_width = 0.0f;
    mathutil_mtxA_from_identity();
    scale.x = 1.0f;
    scale.y = 1.0f;
    scale.z = 1.0f;
    coli_get_work()->branch = 1;
    coli_track_seg_add(seg, &scale, pos, seg_t);
    coli_get_work()->seg_count++;
    work = coli_get_work();
    count = work->seg_count;
    if (count > 1) {
        count--;
    }
    work->last_index = count;
}

/* The found segment (1 .. seg_count - 1) whose origin is nearest to `pos` (0 with at most one). */
/* @orig main_rel 0x00017A9C */
s32 coli_work_nearest_seg(const Vec* pos) {
    ColiWork* work = coli_get_work();
    s32 best;
    f32 best_d;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 i;

    if (work->seg_count <= 1) {
        return 0;
    }
    dx = pos->x - work->segs[1].origin.x;
    dy = pos->y - work->segs[1].origin.y;
    dz = pos->z - work->segs[1].origin.z;
    best = 1;
    best_d = ppc_len2(dx, dy, dz);
    for (i = 2; i < work->seg_count; i++) {
        f32 d;

        dx = pos->x - work->segs[i].origin.x;
        dy = pos->y - work->segs[i].origin.y;
        dz = pos->z - work->segs[i].origin.z;
        d = ppc_len2(dx, dy, dz);
        if (best_d > d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

/* Whether track nodes `a` and `b` (of `count`) are joined by linked checkpoints along the shorter way
 * round, and (with `max_dist` > 0) not more than `max_dist` apart along the course. */
/* @orig main_rel 0x00017B5C */
BOOL coli_track_nodes_linked_within(s32 a, s32 b, s32 count, f32 max_dist) {
    ColiTrackNode* nodes;
    s32 n;
    s32 next;
    s32 done;
    s32 k;

    if (a == b) {
        return TRUE;
    }
    if (a > b) {
        s32 tmp = a;
        a = b;
        b = tmp;
    }
    n = b - a;
    if (count - n < n) {
        s32 tmp = a;
        a = b;
        b = tmp;
        n = count - n;
    }
    nodes = g_coli_course->track_nodes;
    if (max_dist > 0.0f) {
        f32 d = nodes[b].checkpoints->dist_start - nodes[a].checkpoints->dist_end;

        if (d < 0.0f) {
            d += g_coli_course->length[0];
        }
        if (d > max_dist) {
            return FALSE;
        }
    }
    next = a + 1;
    done = 0;
    for (k = n; k > 0; k--) {
        if (next > count - 1) {
            next = 0;
        }
        if (!g_coli_course->track_nodes[a].checkpoints->link_end) {
            break;
        }
        a = next;
        done++;
        next++;
    }
    if (n != 0 && done < n) {
        return FALSE;
    }
    return TRUE;
}

/* Whether track nodes `a` and `b` (of `count`) are joined by linked checkpoints along the shorter way
 * round (on course kind 3 the link after node 0x8B does not count). */
/* @orig main_rel 0x00017C6C */
BOOL coli_track_nodes_linked(s32 a, s32 b, s32 count) {
    s32 n;
    s32 next;
    s32 done;

    if (a == b) {
        return TRUE;
    }
    if (a > b) {
        s32 tmp = a;
        a = b;
        b = tmp;
    }
    n = b - a;
    if (count - n < n) {
        a = b;
        n = count - n;
    }
    next = a + 1;
    for (done = 0; done < n; done++, next++) {
        if (next > count - 1) {
            next = 0;
        }
        if (!g_coli_course->track_nodes[a].checkpoints->link_end) {
            break;
        }
        if (a == 0x8B && stage_get_course() == 3) {
            break;
        }
        a = next;
    }
    if (n != 0 && done < n) {
        return FALSE;
    }
    return TRUE;
}

/* ORs the flags of a segment tree into `*flags`. */
/* @orig main_rel 0x00017D5C */
void coli_track_seg_collect_flags(const ColiTrackSeg* seg, u32* flags) {
    s32 i;

    *flags |= seg->flags;
    for (i = 0; i < seg->child_count; i++) {
        coli_track_seg_collect_flags(&seg->children[i], flags);
    }
}

/* Whether no two neighbouring track nodes between `a` and `b` (the shorter way round) switch between
 * the two round cross-section kinds. */
/* @orig main_rel 0x00017FCC */
BOOL coli_track_nodes_round_compatible(s32 a, s32 b, s32 count) {
    s32 n;
    s32 next;
    s32 done;
    ColiTrackNode* prev_node;

    if (a == b) {
        return TRUE;
    }
    if (a > b) {
        s32 tmp = a;
        a = b;
        b = tmp;
    }
    n = b - a;
    if (count - n < n) {
        a = b;
        n = count - n;
    }
    next = a + 1;
    prev_node = &g_coli_course->track_nodes[a];
    for (done = 0; done < n; done++, next++) {
        ColiTrackNode* node;
        u32 prev_flags;
        u32 flags;

        if (next > count - 1) {
            next = 0;
        }
        node = &g_coli_course->track_nodes[next];
        flags = 0;
        prev_flags = 0;
        coli_track_seg_collect_flags(prev_node->seg, &prev_flags);
        coli_track_seg_collect_flags(node->seg, &flags);
        if ((prev_flags & COLI_SEG_FLAG_ROUND_CLOSED) && (flags & COLI_SEG_FLAG_ROUND_OPEN)) {
            break;
        }
        if ((flags & COLI_SEG_FLAG_ROUND_CLOSED) && (prev_flags & COLI_SEG_FLAG_ROUND_OPEN)) {
            break;
        }
        prev_node = node;
    }
    if (n != 0 && done < n) {
        return FALSE;
    }
    return TRUE;
}

/* Whether the checkpoint count of the track nodes between `a` and `b` (the shorter way round) never
 * goes up (`no_increase`) / never goes down. */
/* @orig main_rel 0x000180F4 */
static BOOL coli_track_nodes_check_count(s32 a, s32 b, s32 count, BOOL no_increase) {
    s32 n;
    s32 next;
    s32 done;
    ColiTrackNode* prev_node;
    s32 k;

    if (a == b) {
        return TRUE;
    }
    if (a > b) {
        s32 tmp = a;
        a = b;
        b = tmp;
    }
    n = b - a;
    if (count - n < n) {
        a = b;
        n = count - n;
    }
    next = a + 1;
    prev_node = &g_coli_course->track_nodes[a];
    done = 0;
    for (k = n; k > 0; k--, next++) {
        ColiTrackNode* node;

        if (next > count - 1) {
            next = 0;
        }
        node = &g_coli_course->track_nodes[next];
        if (no_increase) {
            if (prev_node->checkpoint_count < node->checkpoint_count) {
                break;
            }
        } else if (prev_node->checkpoint_count > node->checkpoint_count) {
            break;
        }
        prev_node = node;
        done++;
    }
    if (n != 0 && done < n) {
        return FALSE;
    }
    return TRUE;
}

/* No branch splits between track nodes `a` and `b`. */
/* @orig main_rel 0x000181CC */
BOOL coli_track_nodes_no_split(s32 a, s32 b, s32 count) { return coli_track_nodes_check_count(a, b, count, TRUE); }

/* No branches merge between track nodes `a` and `b`. */
/* @orig main_rel 0x000181F0 */
BOOL coli_track_nodes_no_merge(s32 a, s32 b, s32 count) { return coli_track_nodes_check_count(a, b, count, FALSE); }

/* Matrix A *= the transform of segment `seg` at time `t` (translation by its position times the
 * accumulated `scale`, rotation z, y, x), and `scale` *= its scale. With a cache the curves are
 * evaluated with the cached key indices of this level (reset when the level's segment changes) and
 * the level is pushed. */
/* @orig main_rel 0x00018214 */
void coli_track_seg_apply_transform(ColiTrackSeg* seg, Vec* scale, ColiCurveCache* cache, f32 t) {
    ColiCurves* c = seg->curves;
    f32 x;
    f32 y;
    f32 z;

    if (cache != NULL) {
        s32* cursor = cache->cursors[cache->depth];

        /* Reset the cursors when this level's segment changes. */
        if (cache->segs[cache->depth] != seg) {
            mem_set_fast(cursor, 0, sizeof(cache->cursors[0]));
        }
        /* Each value: its curve when there is one, else the segment's fixed value; the translation (times the
         * accumulated scale) is skipped when it is 0. */
        x = (c->keys[COLI_CURVE_POS_X] != NULL)
                ? anim_curve_eval_cached(c->counts[COLI_CURVE_POS_X], c->keys[COLI_CURVE_POS_X], &cursor[0], t)
                : seg->pos.x;
        y = (c->keys[COLI_CURVE_POS_Y] != NULL)
                ? anim_curve_eval_cached(c->counts[COLI_CURVE_POS_Y], c->keys[COLI_CURVE_POS_Y], &cursor[1], t)
                : seg->pos.y;
        z = (c->keys[COLI_CURVE_POS_Z] != NULL)
                ? anim_curve_eval_cached(c->counts[COLI_CURVE_POS_Z], c->keys[COLI_CURVE_POS_Z], &cursor[2], t)
                : seg->pos.z;
        if (0.0f != x || 0.0f != y || 0.0f != z) {
            mathutil_mtxA_translate_xyz(scale->x * x, scale->y * y, scale->z * z);
        }
        /* Rotation curves: apply z, then y, then x. */
        x = (c->keys[COLI_CURVE_ROT_X] != NULL)
                ? anim_curve_eval_cached(c->counts[COLI_CURVE_ROT_X], c->keys[COLI_CURVE_ROT_X], &cursor[3], t)
                : seg->rot.x;
        y = (c->keys[COLI_CURVE_ROT_Y] != NULL)
                ? anim_curve_eval_cached(c->counts[COLI_CURVE_ROT_Y], c->keys[COLI_CURVE_ROT_Y], &cursor[4], t)
                : seg->rot.y;
        z = (c->keys[COLI_CURVE_ROT_Z] != NULL)
                ? anim_curve_eval_cached(c->counts[COLI_CURVE_ROT_Z], c->keys[COLI_CURVE_ROT_Z], &cursor[5], t)
                : seg->rot.z;
        coli_mtxa_rotate_z_deg(z);
        coli_mtxa_rotate_y_deg(y);
        coli_mtxa_rotate_x_deg(x);
        /* Scale curves multiply the accumulated scale. */
        scale->x *= (c->keys[COLI_CURVE_SCALE_X] != NULL)
                        ? anim_curve_eval_cached(c->counts[COLI_CURVE_SCALE_X], c->keys[COLI_CURVE_SCALE_X], &cursor[6], t)
                        : seg->scale.x;
        scale->y *= (c->keys[COLI_CURVE_SCALE_Y] != NULL)
                        ? anim_curve_eval_cached(c->counts[COLI_CURVE_SCALE_Y], c->keys[COLI_CURVE_SCALE_Y], &cursor[7], t)
                        : seg->scale.y;
        scale->z *= (c->keys[COLI_CURVE_SCALE_Z] != NULL)
                        ? anim_curve_eval_cached(c->counts[COLI_CURVE_SCALE_Z], c->keys[COLI_CURVE_SCALE_Z], &cursor[8], t)
                        : seg->scale.z;
    } else {
        /* Uncached path: evaluate the curves directly. */
        x = (c->keys[COLI_CURVE_POS_X] != NULL)
                ? anim_curve_eval(c->counts[COLI_CURVE_POS_X], c->keys[COLI_CURVE_POS_X], t)
                : seg->pos.x;
        y = (c->keys[COLI_CURVE_POS_Y] != NULL)
                ? anim_curve_eval(c->counts[COLI_CURVE_POS_Y], c->keys[COLI_CURVE_POS_Y], t)
                : seg->pos.y;
        z = (c->keys[COLI_CURVE_POS_Z] != NULL)
                ? anim_curve_eval(c->counts[COLI_CURVE_POS_Z], c->keys[COLI_CURVE_POS_Z], t)
                : seg->pos.z;
        if (0.0f != x || 0.0f != y || 0.0f != z) {
            mathutil_mtxA_translate_xyz(scale->x * x, scale->y * y, scale->z * z);
        }
        x = (c->keys[COLI_CURVE_ROT_X] != NULL)
                ? anim_curve_eval(c->counts[COLI_CURVE_ROT_X], c->keys[COLI_CURVE_ROT_X], t)
                : seg->rot.x;
        y = (c->keys[COLI_CURVE_ROT_Y] != NULL)
                ? anim_curve_eval(c->counts[COLI_CURVE_ROT_Y], c->keys[COLI_CURVE_ROT_Y], t)
                : seg->rot.y;
        z = (c->keys[COLI_CURVE_ROT_Z] != NULL)
                ? anim_curve_eval(c->counts[COLI_CURVE_ROT_Z], c->keys[COLI_CURVE_ROT_Z], t)
                : seg->rot.z;
        coli_mtxa_rotate_z_deg(z);
        coli_mtxa_rotate_y_deg(y);
        coli_mtxa_rotate_x_deg(x);
        scale->x *= (c->keys[COLI_CURVE_SCALE_X] != NULL)
                        ? anim_curve_eval(c->counts[COLI_CURVE_SCALE_X], c->keys[COLI_CURVE_SCALE_X], t)
                        : seg->scale.x;
        scale->y *= (c->keys[COLI_CURVE_SCALE_Y] != NULL)
                        ? anim_curve_eval(c->counts[COLI_CURVE_SCALE_Y], c->keys[COLI_CURVE_SCALE_Y], t)
                        : seg->scale.y;
        scale->z *= (c->keys[COLI_CURVE_SCALE_Z] != NULL)
                        ? anim_curve_eval(c->counts[COLI_CURVE_SCALE_Z], c->keys[COLI_CURVE_SCALE_Z], t)
                        : seg->scale.z;
    }
    /* Remember the segment of this level; the depth stops at COLI_CURVE_CACHE_DEPTH - 1. */
    if (cache != NULL) {
        cache->segs[cache->depth] = seg;
        if (cache->depth < COLI_CURVE_CACHE_DEPTH - 1) {
            cache->depth++;
        }
    }
}

/* "m_search": one track segment at time `t`. Segments flagged COLI_TRACK_SEG_COUNT open a new slot
 * in the work area's segment list (at most 3, only on the first search of branch > 1); segments
 * without a flat-profile (COLI_SEG_FLAG_FLAT_PROFILE) / stadium cross-section apply their transform;
 * with `flags` & 0x00800000 the segment's frame and cross-section go to the current slot. */
/* @orig main_rel 0x00018784 */
void coli_track_seg_search(u32 flags, ColiTrackSeg* seg, Vec* scale, ColiCurveCache* cache, f32 t) {
    ColiWork* work = coli_get_work();
    ColiSegment* out;
    u32 kept;
    f32 width = 0.0f; /* port: only set (and used) for stadium segments */

    out = (flags & 0x00800000) ? &work->segs[work->seg_count] : NULL;
    kept = seg->flags & COLI_SEG_KEPT_FLAGS;
    coli_get_work()->seg_flags |= kept;
    if (seg->flags & COLI_TRACK_SEG_COUNT) {
        work = coli_get_work();
        if (work->branch == 1 || (work->branch > 1 && work->seg_count == 0)) {
            if (work->seg_count < 3) {
                work->seg_count++;
                if (out != NULL) {
                    out[1].flags = 0;
                    out++;
                }
            }
        }
    }
    /* The slot's frame: origin = the translation, forward = -z axis, up = y axis of matrix A. */
    if (!(seg->flags & (COLI_SEG_FLAG_STADIUM | COLI_SEG_FLAG_FLAT_PROFILE))) {
        coli_track_seg_apply_transform(seg, scale, cache, t);
        if (out != NULL) {
            mathutil_mtxA_to_mtx(out->mtx);
            out->scale = *scale;
            out->origin.x = g_mtxa[0][3];
            out->origin.y = g_mtxa[1][3];
            out->origin.z = g_mtxa[2][3];
            out->forward.x = -g_mtxa[0][2];
            out->forward.y = -g_mtxa[1][2];
            out->forward.z = -g_mtxa[2][2];
            out->up.x = g_mtxa[0][1];
            out->up.y = g_mtxa[1][1];
            out->up.z = g_mtxa[2][1];
        }
    }
    /* Stadium: flat part 2 * pos.x and height scale.y (curve or fixed value) times the accumulated scale;
     * its width is scale.x * (flat + height). */
    if (seg->flags & COLI_SEG_FLAG_STADIUM) {
        ColiCurves* c = seg->curves;
        f32 flat;
        f32 height;

        flat = (c->keys[COLI_CURVE_POS_X] != NULL)
                   ? anim_curve_eval(c->counts[COLI_CURVE_POS_X], c->keys[COLI_CURVE_POS_X], t)
                   : seg->pos.x;
        flat = 2.0f * flat;
        height = (c->keys[COLI_CURVE_SCALE_Y] != NULL)
                     ? anim_curve_eval(c->counts[COLI_CURVE_SCALE_Y], c->keys[COLI_CURVE_SCALE_Y], t)
                     : seg->scale.y;
        width = scale->x * (flat + height);
        flat = flat * scale->x;
        height = height * scale->y;
        coli_get_work()->flat_width = fabsf(flat);
        coli_get_work()->height = fabsf(height);
        if (out != NULL) {
            out->flat_width = fabsf(flat);
            out->height = fabsf(height);
        }
    }
    if (out != NULL) {
        out->flags |= kept;
        /* An open round tube with one child: width = the accumulated scale.x, arc = the child's scale.y. */
        if ((seg->flags & COLI_SEG_FLAG_ROUND_OPEN) && seg->child_count == 1) {
            ColiTrackSeg* child = seg->children;
            ColiCurves* cc = child->curves;

            out->width = scale->x;
            out->arc = (cc->keys[COLI_CURVE_SCALE_Y] != NULL)
                           ? anim_curve_eval(cc->counts[COLI_CURVE_SCALE_Y], cc->keys[COLI_CURVE_SCALE_Y], t)
                           : seg->children->scale.y;
        } else if (!(seg->flags & COLI_SEG_FLAG_FLAT_PROFILE)) {
            out->width = (seg->flags & COLI_SEG_FLAG_STADIUM) ? width : scale->x;
            out->arc = 1.0f;
        }
        /* centre = origin moved against up by half the height (stadium) or half scale.y (round); else the origin. */
        if (seg->flags & COLI_SEG_FLAG_STADIUM) {
            f32 k = -0.5f * out->height;

            out->center.x = ppc_fmadds(out->up.x, k, out->origin.x);
            out->center.y = ppc_fmadds(out->up.y, k, out->origin.y);
            out->center.z = ppc_fmadds(out->up.z, k, out->origin.z);
        } else if (seg->flags & COLI_SEG_SHAPE_ROUND) {
            f32 k = -0.5f * scale->y;

            out->center.x = ppc_fmadds(out->up.x, k, out->origin.x);
            out->center.y = ppc_fmadds(out->up.y, k, out->origin.y);
            out->center.z = ppc_fmadds(out->up.z, k, out->origin.z);
        } else {
            out->center = out->origin;
        }
    }
}

/* Runs the search function of their kind on the children of `seg` (only those of every branch or of
 * `branch`, not flagged COLI_TRACK_SEG_SKIP) and recursively on their children, each from the
 * transform and scale of `seg`. */
/* @orig main_rel 0x00018B40 */
static void coli_track_seg_search_children(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                           s32 branch, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                           f32 t) {
    s32 i;

    if (seg->child_count > 0) {
        ColiTrackSeg* child = seg->children;

        mathutil_mtxA_push();
        for (i = 0; i < seg->child_count; i++, child++) {
            Vec saved;

            if (branch != 0 && child->branch != 0 && child->branch != branch) {
                continue;
            }
            if (child->flags & COLI_TRACK_SEG_SKIP) {
                continue;
            }
            saved = *scale;
            mathutil_mtxA_peek();
            s_coli_seg_search_funcs[ppc_cntlzw(child->flags & COLI_TRACK_SEG_KIND_MASK)](pos, prev, flags, child,
                                                                                        scale, query, cache, node, t);
            coli_track_seg_search_children(pos, prev, flags, child, scale, branch, query, cache, node, t);
            *scale = saved;
        }
        mathutil_mtxA_pop();
    }
}

/* coli_track_seg_add on every child of `seg` not flagged COLI_TRACK_SEG_SEARCH_SKIP, each from the
 * transform and scale of `seg`. */
/* @orig main_rel 0x00018F28 */
static void coli_track_seg_add_children(ColiTrackSeg* seg, Vec* scale, const Vec* pos, f32 t) {
    s32 i;

    if (seg->child_count > 0) {
        ColiTrackSeg* child = seg->children;

        mathutil_mtxA_push();
        for (i = 0; i < seg->child_count; i++, child++) {
            Vec saved;

            if (child->flags & COLI_TRACK_SEG_SEARCH_SKIP) {
                continue;
            }
            saved = *scale;
            mathutil_mtxA_peek();
            coli_track_seg_add(child, scale, pos, t);
            *scale = saved;
        }
        mathutil_mtxA_pop();
    }
}

/* The search function of segments without a special kind: just "m_search". */
/* @orig main_rel 0x00018FFC */
static void coli_track_seg_search_default(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                          ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t) {
    (void)pos;
    (void)prev;
    (void)query;
    (void)node;
    coli_track_seg_search(flags, seg, scale, cache, t);
}

/* Adds `seg` and its subtree to the work area's segment list ("m_search" with 0x00800000). */
/* @orig main_rel 0x0001902C */
static void coli_track_seg_add(ColiTrackSeg* seg, Vec* scale, const Vec* pos, f32 t) {
    coli_track_seg_search(0x00800000, seg, scale, NULL, t);
    coli_track_seg_add_children(seg, scale, pos, t);
}

/* ---------------------------------------------------------------------------------------------
 * The surfaces of the track segments. */

/* Matrix A *= translation (x, 0, 0) (inlined on the console). */
static inline void coli_mtxa_translate_x(f32 x) {
    g_mtxa[0][3] = ppc_fmadds(g_mtxa[0][0], x, g_mtxa[0][3]);
    g_mtxa[1][3] = ppc_fmadds(g_mtxa[1][0], x, g_mtxa[1][3]);
    g_mtxa[2][3] = ppc_fmadds(g_mtxa[2][0], x, g_mtxa[2][3]);
}

/* Whether the previous frame's track info has an entry for the current one (same index) with flag
 * `bit`, the surface kind of `seg` (and its wall bits when the node list has the same length) and
 * either the same segment or a node linked within 200 of `node`; its node goes to `*out_prev_node`
 * (inlined on the console). */
static inline BOOL coli_prev_entry_matches(const ColiTrackQuery* query, const ColiTrackSeg* seg, u32 bit, s32 node,
                                           s32* out_prev_node) {
    const ColiTrackInfo* prev;
    s32 n;
    u32 prev_flags;
    u32 mask;
    u32 kind;

    if (query == NULL) {
        return FALSE;
    }
    n = query->info->count;
    prev = query->prev;
    prev_flags = prev->entry_flags[n];
    if (!(prev->count > n)) {
        return FALSE;
    }
    if (!(prev_flags & bit)) {
        return FALSE;
    }
    mask = 0x03E00000;
    if (coli_get_work()->last_index == prev->count) {
        mask |= COLI_TRACK_SEG_WALLS;
    }
    kind = seg->flags & mask;
    *out_prev_node = prev->node[n];
    if (kind != (kind & prev_flags)) {
        return FALSE;
    }
    if (prev->segs[n] != seg &&
        !coli_track_nodes_linked_within(prev->node[n], node, g_coli_course->track_node_count, 200.0f)) {
        return FALSE;
    }
    return TRUE;
}

/* coli_prev_entry_matches for side `side_index` (flag 0x80000000 >> side_index), except at the
 * branch points of course kinds 16 and 28 where the previous frame was on the other branch (inlined
 * on the console). */
static inline BOOL coli_prev_side_ok(const ColiTrackQuery* query, const ColiTrackSeg* seg, s32 side_index, s32 node) {
    s32 prev_node;

    if (!coli_prev_entry_matches(query, seg, 0x80000000u >> side_index, node, &prev_node)) {
        return FALSE;
    }
    if (stage_get_course() == 16) {
        if (node >= 0x5F && node <= 0x79 && !(prev_node >= 0x5F && prev_node <= 0x79)) {
            s32 branch = coli_get_work()->branch;

            if ((branch == 1 && side_index == 0) || (branch == 2 && side_index == 1)) {
                return FALSE;
            }
        }
    } else if (stage_get_course() == 28) {
        if (node >= 0x74 && node <= 0x90) {
            if (prev_node < 0x74) {
                s32 branch = coli_get_work()->branch;

                if ((branch == 1 && side_index == 1) || (branch == 2 && side_index == 0)) {
                    return FALSE;
                }
            }
            if (prev_node > 0x90) {
                s32 branch = coli_get_work()->branch;

                if ((branch == 1 && side_index == 0) || (branch == 2 && side_index == 1)) {
                    return FALSE;
                }
            }
        } else if (node >= 0xA8 && node <= 0xC6) {
            if (prev_node < 0xA8) {
                s32 branch = coli_get_work()->branch;

                if ((branch == 1 && side_index == 0) || (branch == 2 && side_index == 1)) {
                    return FALSE;
                }
            }
            if (prev_node > 0xC6) {
                s32 branch = coli_get_work()->branch;

                if ((branch == 1 && side_index == 1) || (branch == 2 && side_index == 0)) {
                    return FALSE;
                }
            }
        }
    }
    return TRUE;
}

/* The track info entry flags a hit belongs to (NULL without a query; inlined on the console). */
static inline u32* coli_query_entry_flags(ColiTrackQuery* query) {
    if (query != NULL) {
        return &query->info->entry_flags[query->info->count];
    }
    return NULL;
}

/* A wall of a track segment (`side` +1: the wall at x = -0.5 facing +x, COLI_TRACK_SEG_WALL_NEG_X;
 * -1: the wall at x = +0.5 facing -x): `lp` / `lq` are the new / old positions in the segment's
 * space (x in widths). Crossing the wall from inside (within its height with `check_height`), or
 * being beyond it where the previous frame was too, adds a hit to the work area's list unless a wall
 * segment searched before covers that point or the previous frame's movement leaves the wall.
 * Sets the side's bit (0x80000000 >> (side < 0)) in `*side_flags` while the wall counts. */
/* @orig main_rel 0x000192E8 */
static BOOL coli_track_seg_hit_wall(const Vec* pos, const Vec* prev, const Vec* lp, const Vec* lq, ColiTrackSeg* seg,
                                    Vec* scale, ColiTrackQuery* query, s32 node, u32* side_flags, BOOL check_height,
                                    f32 side) {
    s32 side_index;
    u32 hit_flag;
    f32 height;
    f32 half;
    f32 t = 0.0f; /* port: only set (and used) on a hit */
    BOOL beyond;
    BOOL hit;
    Vec wall_pos;
    Vec dir;

    half = 0.5f * side;
    if (side > 0.0f) {
        side_index = 0;
        hit_flag = COLI_TRACK_SEG_WALL_NEG_X;
        height = seg->wall_height_neg_x;
        beyond = (-0.5f >= lp->x);
        hit = (beyond && lq->x >= -0.5f);
    } else {
        side_index = 1;
        height = seg->wall_height_pos_x;
        hit_flag = COLI_TRACK_SEG_WALL_POS_X;
        beyond = (0.5f <= lp->x);
        hit = (beyond && lq->x <= 0.5f);
    }
    if (hit) {
        t = (lq->x + half) / (lq->x - lp->x);
        if (coli_is_finite(t) &&
            (!check_height || fabsf(lq->y + t * (lp->y - lq->y)) <= height)) {
            hit = TRUE;
        } else {
            hit = FALSE;
        }
        *side_flags |= 0x80000000u >> side_index;
    }
    if (!hit && beyond) {
        BOOL ok = coli_prev_side_ok(query, seg, side_index, node);

        if (ok && (!check_height || fabsf(lp->y) <= height || fabsf(lq->y) <= height)) {
            *side_flags |= 0x80000000u >> side_index;
            t = 0.0f;
            hit = TRUE;
        }
    }
    if (!hit) {
        return FALSE;
    }

    /* the point of the wall at the segment's origin */
    mathutil_mtxA_tf_point_xyz(&wall_pos, scale->x * (0.5f * -side), 0.0f, 0.0f);
    if (coli_get_work()->wall_count > 0) {
        s32 i;

        mathutil_mtxA_push();
        for (i = 0; i < coli_get_work()->wall_count; i++) {
            ColiWall* wall = &coli_get_work()->walls[i];
            f32 half_width;
            f32 wall_height;

            mathutil_mtxA_from_mtx(wall->inv_mtx);
            half_width = 0.5f * wall->scale.x;
            wall_height = wall->height;
            mathutil_mtxA_tf_point(&wall_pos, &stcoli_scratch()->tmp);
            if (fabsf(stcoli_scratch()->tmp.x) <= half_width - 0.1f && fabsf(stcoli_scratch()->tmp.y) <= wall_height) {
                /* inside a segment searched before: not a wall here */
                if (query != NULL) {
                    query->info->wall_hit_dropped = 1;
                }
                *side_flags &= ~(0x80000000u >> side_index);
                hit = FALSE;
                break;
            }
        }
        mathutil_mtxA_pop();
    }
    if (hit) {
        dir.x = g_mtxa[0][0] * side;
        dir.y = g_mtxa[1][0] * side;
        dir.z = g_mtxa[2][0] * side;
        if (query != NULL) {
            const Vec* v = &query->prev->body_push;

            if (ppc_dot3(v->x, v->y, v->z, dir.x, dir.y, dir.z) < 0.0f) {
                *side_flags &= ~(0x80000000u >> side_index);
                hit = FALSE;
            }
        }
    }
    if (hit) {
        ColiWork* work = coli_get_work();
        ColiHit* h = &work->list[work->list_count];
        s32 slot;
        f32 depth;

        h->flags = 0;
        h->t = -1.0f;
        slot = coli_get_work()->list_count++;
        h->wall_pos = wall_pos;
        h->pos.x = ppc_fmadds(pos->x - prev->x, t, prev->x);
        h->pos.y = ppc_fmadds(pos->y - prev->y, t, prev->y);
        h->pos.z = ppc_fmadds(pos->z - prev->z, t, prev->z);
        h->normal = dir;
        depth = scale->x * (side * (half + lp->x)) - 0.5f;
        if (depth < 0.0f) {
            f32 k = side * -depth;

            h->push.x = g_mtxa[0][0] * k;
            h->push.y = g_mtxa[1][0] * k;
            h->push.z = g_mtxa[2][0] * k;
        } else {
            h->push.x = 0.0f;
            h->push.y = 0.0f;
            h->push.z = 0.0f;
        }
        h->t = t;
        h->flags = hit_flag;
        h->branch = coli_get_work()->branch;
        h->node = coli_get_work()->node;
        h->node_t = coli_get_work()->node_t;
        h->info_flags = coli_query_entry_flags(query);
        coli_get_work()->list_ids[slot] = (query != NULL) ? query->info->count : 0;
    }
    return hit;
}

/* The segment's space for the surface tests (inlined on the console): records the segment as a wall
 * segment of this query, drops the list hits of walls it covers, and gives the new / old positions
 * in its space with x in widths. */
static inline void coli_seg_local_positions(const Vec* pos, const Vec* prev, const ColiTrackSeg* seg, const Vec* scale,
                                            ColiTrackQuery* query, Vec* lp, Vec* lq) {
    ColiWork* work;

    mathutil_mtxA_push();
    mathutil_mtxA_rigid_invert();
    work = coli_get_work();
    {
        ColiWall* wall = &work->walls[work->wall_count];

        wall->height = (seg->wall_height_neg_x > seg->wall_height_pos_x) ? seg->wall_height_neg_x
                                                                          : seg->wall_height_pos_x;
        wall->scale = *scale;
        mathutil_mtxA_to_mtx(wall->inv_mtx);
    }
    mathutil_mtxA_tf_point(pos, lp);
    if (coli_get_work()->list_count > 0) {
        ColiHit* h = coli_get_work()->list;
        f32 half_width = 0.5f * scale->x;
        s32 i;

        for (i = 0; i < coli_get_work()->list_count; i++, h++) {
            StcoliScratch* s;

            if (h->flags == 0) {
                continue;
            }
            mathutil_mtxA_tf_point(&h->wall_pos, &stcoli_scratch()->tmp);
            s = stcoli_scratch();
            if (!(fabsf(s->tmp.x) <= half_width - 0.1f)) {
                continue;
            }
            if (!(fabsf(s->tmp.y) <= seg->wall_height_neg_x || fabsf(s->tmp.y) <= seg->wall_height_pos_x)) {
                continue;
            }
            if (query != NULL) {
                query->info->entry_flags[coli_get_work()->list_ids[i]] &= 0x3FFF3FFF;
                if (h->flags & COLI_TRACK_SEG_WALLS) {
                    query->info->wall_hit_dropped = 1;
                }
            }
            h->flags = 0;
        }
    }
    lp->x /= scale->x;
    mathutil_mtxA_tf_point(prev, lq);
    lq->x /= scale->x;
    mathutil_mtxA_pop();
}

/* Whether the previous frame was on a surface of the kind of `seg` (an entry flagged 0x20000000 at
 * the same index, or with ColiWork.linked any such entry) on the same segment or a node linked
 * within 200 of `node` (inlined on the console). */
static inline BOOL coli_prev_linked(ColiTrackQuery* query, const ColiTrackSeg* seg, s32 node) {
    ColiTrackInfo* pv;
    s32 n;
    s32 k;
    u32 prev_flags;
    u32 kind;

    if (query == NULL) {
        return FALSE;
    }
    pv = query->prev;
    n = query->info->count;
    prev_flags = pv->entry_flags[n];
    k = n;
    if (!(pv->count > n && (prev_flags & 0x20000000))) {
        if (coli_get_work()->linked == 0) {
            return FALSE;
        }
        for (k = 0; k < pv->count; k++) {
            prev_flags = query->prev->entry_flags[k];
            if (prev_flags & 0x20000000) {
                break;
            }
        }
        if (!(k < pv->count)) {
            return FALSE;
        }
    }
    if (prev_flags & 0x02A00000) {
        prev_flags |= 0x02A00000;
    }
    kind = seg->flags & 0x03E00000;
    if (kind != (kind & prev_flags)) {
        return FALSE;
    }
    if (query->prev->segs[k] == seg) {
        return TRUE;
    }
    return coli_track_nodes_linked_within(query->prev->node[k], node, g_coli_course->track_node_count, 200.0f);
}

/* Records the segment in the query's track info (inlined on the console). */
static inline void coli_info_add_seg(ColiTrackQuery* query, ColiTrackSeg* seg, const Vec* scale, s32 node,
                                     u32 side_flags, u32 hit_flags, u32 touch_flags, BOOL wall_bits) {
    ColiTrackInfo* info = query->info;
    u32 up = (hit_flags & 0x02000000) ? 4 : 0;
    u32 hits = hit_flags & ~0x02000000u;
    u32 touches = touch_flags & ~0x02000000u;

    info->segs[info->count] = seg;
    query->info->width[query->info->count] = scale->x;
    info = query->info;
    info->entry_flags[info->count] = seg->flags | up;
    if (side_flags != 0 || hits != 0 || touches != 0) {
        info = query->info;
        info->entry_flags[info->count] |= touches | (side_flags | hits) | 0x10000000;
    }
    if (wall_bits) {
        if (hits & 0x80000000) {
            info = query->info;
            info->entry_flags[info->count] &= ~COLI_TRACK_WALL_SIDES;
            info = query->info;
            info->entry_flags[info->count] |= COLI_TRACK_WALL_SIDE_NEG_X;
        } else if (hits & 0x40000000) {
            info = query->info;
            info->entry_flags[info->count] &= ~COLI_TRACK_WALL_SIDES;
            info = query->info;
            info->entry_flags[info->count] |= COLI_TRACK_WALL_SIDE_POS_X;
        }
    }
    info = query->info;
    info->node[info->count] = node;
    info = query->info;
    if (info->count < COLI_TRACK_INFO_NUM - 1) {
        info->count++;
    }
}

/* The search function of flat surfaces (COLI_SEG_FLAG_FLAT_PLANE): "m_search", then in the segment's
 * space (x in widths, the surface at y = 0): drops list hits of walls covered by this segment,
 * crosses the surface downwards (hits[1], 0x20000000) or, with a query, upwards (hits[0],
 * 0x02000000; also when the previous frame was above), tests the walls (coli_track_seg_hit_wall),
 * a special wall on course kind 1 and the ramps of course kind 38 (coli_track_seg_hit_ramp), and
 * records the segment in the query's track info. */
/* @orig main_rel 0x00019AE0 */
static void coli_track_seg_search_flat_plane(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                             ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t) {
    u32 side_flags = 0xE0000000;
    u32 hit_flags = 0;   /* the hit kinds recorded */
    u32 touch_flags = 0; /* the surfaces crossed */
    f32 half = 0.5f;
    f32 neg_half;
    f32 f = 0.0f; /* port: where along the movement; only used after being set */
    BOOL check_up;
    BOOL below;
    BOOL linked;
    BOOL check_neg_x;
    BOOL check_pos_x;
    ColiHit* hit_up;
    ColiHit* hit_down;
    ColiWork* work;
    Vec lp;
    Vec lq;

    coli_track_seg_search(flags, seg, scale, cache, t);
    check_up = FALSE;
    if (query != NULL && stage_get_course() != 8) {
        check_up = TRUE;
    }

    coli_seg_local_positions(pos, prev, seg, scale, query, &lp, &lq);

    check_pos_x = flags & 4;
    check_neg_x = check_pos_x;
    work = coli_get_work();
    hit_down = &work->hits[1];
    hit_up = &work->hits[0];
    if (query != NULL) {
        u32 prev_flags = query->prev->touched_wall_side;

        if (prev_flags & COLI_TRACK_WALL_SIDE_NEG_X) {
            check_pos_x = FALSE;
        }
        if (prev_flags & COLI_TRACK_WALL_SIDE_POS_X) {
            check_neg_x = FALSE;
        }
    }
    if (!(seg->flags & COLI_TRACK_SEG_WALL_NEG_X) && !(seg->flags & COLI_TRACK_SEG_WALL_POS_X)) {
        /* no walls: the surface ends half the machine's width (ColiWork.car_half_width) beyond the edges */
        half = 0.5f + work->car_half_width / scale->x;
        if ((-half > lq.x && -half > lp.x) || (half < lq.x && half < lp.x)) {
            side_flags = 0;
        }
        if (work->last_index > 1 && lp.y > 5.0f && lq.y > 5.0f) {
            side_flags &= ~0x20000000u;
        }
    }
    if (stage_get_course() == 3 && coli_get_work()->node >= 0x7C && coli_get_work()->node <= 0x8B && lp.y > 50.0f &&
        lq.y > 50.0f) {
        side_flags &= ~0x20000000u;
    }
    if (lp.x > 0.0f) {
        check_neg_x = FALSE;
    }
    if (!(lp.x > 0.0f)) {
        check_pos_x = FALSE;
    }
    below = (0.0f >= lp.y);
    if (below) {
        side_flags &= ~0x20000000u;
    }

    /* Was the previous frame on a matching surface? */
    linked = coli_prev_linked(query, seg, node);

    /* Crossing the surface. */
    neg_half = -half;
    if (!((neg_half > lq.x && neg_half > lp.x) || (half < lq.x && half < lp.x))) {
        f32 qy = lq.y;
        f32 py = lp.y;

        f = qy / (qy - py);
        if (qy >= 0.0f && below && coli_is_finite(f)) {
            touch_flags |= 0x20000000;
            if (hit_down->flags == 0 || f < hit_down->t) {
                hit_flags = 0x20000000;
            }
        } else if (qy >= py) {
            if (f <= 1.0f && 0.0f <= f && coli_is_finite(f)) {
                touch_flags |= 0x20000000;
                if (hit_down->flags == 0 || f < hit_down->t) {
                    hit_flags = 0x20000000;
                }
            }
        } else if (check_up && !linked && f <= 1.0f && 0.0f <= f && coli_is_finite(f)) {
            touch_flags |= 0x02000000;
            if (hit_up->flags == 0 || f < hit_up->t) {
                hit_flags = 0x02000000;
            }
        }
    }
    if (linked && below && !(hit_flags & 0x20000000)) {
        /* still below the surface the previous frame was on */
        touch_flags |= 0x20000000;
        if (hit_down->flags == 0) {
            hit_flags = 0x20000000;
            f = 0.0f;
        }
    }
    if (check_up && hit_flags == 0) {
        BOOL ok = linked;
        s32 prev_node;

        if (!ok) {
            ok = !(0.0f >= lq.y);
        }
        /* port: on course kinds 16 and 28 the console tests the node ranges again with the same
         * result */
        if (!ok || coli_prev_entry_matches(query, seg, 0x4, node, &prev_node)) {
            if (!below) {
                touch_flags |= 0x02000000;
                if (hit_up->flags == 0) {
                    hit_flags = 0x02000000;
                    f = 0.0f;
                }
            }
        }
    }
    if (hit_flags != 0) {
        ColiHit* h = (hit_flags & 0x02000000) ? hit_up : hit_down;
        Vec lhit;
        BOOL record = FALSE;

        lhit.x = ppc_fmadds(lp.x - lq.x, f, lq.x);
        lhit.y = ppc_fmadds(lp.y - lq.y, f, lq.y);
        lhit.z = ppc_fmadds(lp.z - lq.z, f, lq.z);
        if (fabsf(lhit.x) <= half) {
            record = TRUE;
        } else if (!(hit_flags & 0x02000000) && (flags & 0x02000000) && linked) {
            /* beyond the edge: only where the previous frame had the wall of that side */
            if (lhit.x > 0.0f && (seg->flags & COLI_TRACK_SEG_WALL_POS_X) &&
                (query->prev->entry_flags[query->info->count] & 0x40000000)) {
                record = TRUE;
            } else if (lhit.x <= 0.0f && (seg->flags & COLI_TRACK_SEG_WALL_NEG_X) &&
                       (query->prev->entry_flags[query->info->count] & 0x80000000)) {
                record = TRUE;
            }
        }
        if (record) {
            f32 depth;

            h->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
            h->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
            h->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
            if (hit_flags & 0x02000000) {
                /* from below: the normal points down */
                h->normal.x = -g_mtxa[0][1];
                h->normal.y = -g_mtxa[1][1];
                h->normal.z = -g_mtxa[2][1];
                depth = -lp.y;
                if (depth < 0.0f) {
                    h->push.x = g_mtxa[0][1] * depth;
                    h->push.y = g_mtxa[1][1] * depth;
                    h->push.z = g_mtxa[2][1] * depth;
                } else {
                    h->push.x = 0.0f;
                    h->push.y = 0.0f;
                    h->push.z = 0.0f;
                }
            } else {
                h->normal.x = g_mtxa[0][1];
                h->normal.y = g_mtxa[1][1];
                h->normal.z = g_mtxa[2][1];
                depth = -lp.y;
                if (depth > 0.0f) {
                    h->push.x = g_mtxa[0][1] * depth;
                    h->push.y = g_mtxa[1][1] * depth;
                    h->push.z = g_mtxa[2][1] * depth;
                } else {
                    h->push.x = 0.0f;
                    h->push.y = 0.0f;
                    h->push.z = 0.0f;
                }
            }
            h->t = f;
            h->flags = 0x02000000;
            h->branch = coli_get_work()->branch;
            h->node = coli_get_work()->node;
            h->node_t = coli_get_work()->node_t;
            h->info_flags = coli_query_entry_flags(query);
        } else {
            hit_flags = 0;
            touch_flags = 0;
        }
        if (hit_flags & 0x02000000) {
            hit_flags = 0;
            side_flags = 0;
        }
    }

    /* The walls. */
    if (seg->flags & COLI_TRACK_SEG_WALL_NEG_X) {
        BOOL own_frame = (seg->flags & COLI_TRACK_SEG_WALL_NEG_X_FRAME) != 0;
        Vec lp_save;
        Vec lq_save;
        f32 width_save;

        if (own_frame) {
            lp_save = lp;
            lq_save = lq;
            width_save = scale->x;
            mathutil_mtxA_push();
            mathutil_mtxA_from_mtx(seg->wall_frame->mtx);
            mathutil_mtxA_push();
            mathutil_mtxA_rigid_invert();
            scale->x = seg->wall_frame->width;
            mathutil_mtxA_tf_point(pos, &lp);
            lp.x /= scale->x;
            mathutil_mtxA_tf_point(prev, &lq);
            lq.x /= scale->x;
            mathutil_mtxA_pop();
        }
        if (neg_half >= lp.x) {
            side_flags &= ~0x80000000u;
        }
        if (check_neg_x && coli_track_seg_hit_wall(pos, prev, &lp, &lq, seg, scale, query, node, &side_flags,
                                                   !(hit_flags & 0x20000000), 1.0f)) {
            hit_flags |= 0x80000000;
        }
        if (own_frame) {
            mathutil_mtxA_pop();
            lp = lp_save;
            lq = lq_save;
            scale->x = width_save;
        }
    }
    if (seg->flags & COLI_TRACK_SEG_WALL_POS_X) {
        BOOL own_frame = (seg->flags & COLI_TRACK_SEG_WALL_POS_X_FRAME) != 0;
        Vec lp_save;
        Vec lq_save;
        f32 width_save;

        if (own_frame) {
            lp_save = lp;
            lq_save = lq;
            width_save = scale->x;
            mathutil_mtxA_push();
            mathutil_mtxA_from_mtx(seg->wall_frame->mtx);
            mathutil_mtxA_push();
            mathutil_mtxA_rigid_invert();
            scale->x = seg->wall_frame->width;
            mathutil_mtxA_tf_point(pos, &lp);
            lp.x /= scale->x;
            mathutil_mtxA_tf_point(prev, &lq);
            lq.x /= scale->x;
            mathutil_mtxA_pop();
        }
        if (half <= lp.x) {
            side_flags &= ~0x40000000u;
        }
        if (check_pos_x && coli_track_seg_hit_wall(pos, prev, &lp, &lq, seg, scale, query, node, &side_flags,
                                                   !(hit_flags & 0x20000000), -1.0f)) {
            hit_flags |= 0x40000000;
        }
        if (own_frame) {
            mathutil_mtxA_pop();
            lp = lp_save;
            lq = lq_save;
            scale->x = width_save;
        }
    }

    /* The ramps of course kind 38. */
    if ((flags & 0x01000000) && stage_get_course() == 38 && hit_flags == 0) {
        if (!(side_flags & 0x20000000) && lp.x > 0.0f) {
            coli_track_seg_hit_ramp(pos, prev, seg, scale, lp.x);
        }
        if (!(side_flags & 0x80000000) && lp.x <= 0.0f) {
            coli_track_seg_hit_ramp(pos, prev, seg, scale, lp.x);
        }
    }

    /* A wall across the course at the start of node 0x6B of course kind 1. */
    if (((side_flags | hit_flags) & 0xE0000000) == 0xE0000000 && (flags & 0x01000004) == 0x01000004 &&
        coli_get_work()->node == 0x6B && stage_get_course() == 1) {
        Vec wall = g_coli_course->track_nodes[0x6B].checkpoints->pos_start;

        wall.x -= 0.5f;
        if (pos->x >= wall.x) {
            f32 u = (prev->x - wall.x) / (prev->x - pos->x);

            if (!coli_is_finite(u)) {
                u = 0.0f;
            }
            if (fabsf((prev->y + u * (pos->y - prev->y)) - wall.y) <= seg->wall_height_neg_x) {
                ColiHit* h = &coli_get_work()->list[coli_get_work()->list_count];
                f32 depth;

                h->flags = 0;
                h->t = -1.0f;
                coli_get_work()->list_count++;
                h->wall_pos = wall;
                h->pos.x = ppc_fmadds(pos->x - prev->x, u, prev->x);
                h->pos.y = ppc_fmadds(pos->y - prev->y, u, prev->y);
                h->pos.z = ppc_fmadds(pos->z - prev->z, u, prev->z);
                h->normal.x = -1.0f;
                h->normal.y = 0.0f;
                h->normal.z = 0.0f;
                depth = pos->x - wall.x;
                if (depth > 0.0f) {
                    h->push.x = -depth - 0.5f;
                    h->push.y = 0.0f;
                    h->push.z = 0.0f;
                } else {
                    h->push.x = 0.0f;
                    h->push.y = 0.0f;
                    h->push.z = 0.0f;
                }
                h->t = u;
                h->flags = COLI_TRACK_SEG_WALL_NEG_X;
                h->branch = coli_get_work()->branch;
                h->node = coli_get_work()->node;
                h->node_t = coli_get_work()->node_t;
                h->info_flags = coli_query_entry_flags(query);
            }
        }
    }

    work = coli_get_work();
    if (work->wall_count < 3) {
        work->wall_count++;
    }
    if (query != NULL) {
        coli_info_add_seg(query, seg, scale, node, side_flags, hit_flags, touch_flags, TRUE);
    }
}

/* The ramps of course kind 38 at the side of a flat segment (`lx` > 0: the +x side, tilted by
 * -0x31C7, else the -x side at the -x wall's height, tilted by -0xCCC): hits[4] gets a hit when the
 * sphere is more than 5 below the segment (0x100) or crosses the ramp downwards (0x400 on the -x
 * side; +x side: 0x200 more than 50 below, else 0x800). */
/* @orig main_rel 0x0001ACC0 */
static void coli_track_seg_hit_ramp(const Vec* pos, const Vec* prev, ColiTrackSeg* seg, Vec* scale, f32 lx) {
    StcoliScratch* scratch = stcoli_scratch();
    ColiHit* h = &scratch->work.hits[4];
    BOOL pos_side;
    f32 below;
    Vec lp;
    Vec lq;

    /* below: the world y of the position minus that of the segment's origin (matrix A). */
    pos_side = (lx > 0.0f);
    below = pos->y - g_mtxa[1][3];
    mathutil_mtxA_push();
    if (pos_side) {
        coli_mtxa_translate_x(0.5f * scale->x);
        mathutil_mtxA_rotate_z(-0x31C7);
    } else {
        mathutil_mtxA_translate_xyz(-0.5f * scale->x, seg->wall_height_neg_x, 0.0f);
        mathutil_mtxA_rotate_z(-0xCCC);
    }
    /* Invert the transform and move the current and previous sphere positions into ramp space. */
    mathutil_mtxA_push();
    mathutil_mtxA_rigid_invert();
    mathutil_mtxA_tf_point(pos, &lp);
    mathutil_mtxA_tf_point(prev, &lq);
    mathutil_mtxA_pop();
    /* More than 5 below: a hit at prev (t 0) with the ramp's y axis as normal, no push, flag 0x100 added. */
    if (below < -5.0f) {
        h->pos = *prev;
        h->normal.x = g_mtxa[0][1];
        h->normal.y = g_mtxa[1][1];
        h->normal.z = g_mtxa[2][1];
        h->push.x = 0.0f;
        h->push.y = 0.0f;
        h->push.z = 0.0f;
        h->t = 0.0f;
        h->flags |= 0x100;
        h->branch = coli_get_work()->branch;
        h->node = coli_get_work()->node;
        h->node_t = coli_get_work()->node_t;
        h->info_flags = NULL;
    }
    /* The position on or below the ramp plane (y <= 0 in its space): the hit is where prev -> pos meets
     * it (u from the two y values). */
    if (0.0f >= lp.y) {
        f32 u = lq.y / (lq.y - lp.y);
        f32 depth;
        Vec lhit;

        if (!coli_is_finite(u)) {
            u = 0.0f;
        }
        /* the hit point in the ramp's space (the console computes it and never uses it) */
        lhit.x = ppc_fmadds(lp.x - lq.x, u, lq.x);
        lhit.y = ppc_fmadds(lp.y - lq.y, u, lq.y);
        lhit.z = ppc_fmadds(lp.z - lq.z, u, lq.z);
        (void)lhit;
        h->pos.x = ppc_fmadds(pos->x - prev->x, u, prev->x);
        h->pos.y = ppc_fmadds(pos->y - prev->y, u, prev->y);
        h->pos.z = ppc_fmadds(pos->z - prev->z, u, prev->z);
        h->normal.x = g_mtxa[0][1];
        h->normal.y = g_mtxa[1][1];
        h->normal.z = g_mtxa[2][1];
        /* Push out along the normal by the depth below the ramp plane. */
        depth = -lp.y;
        if (depth > 0.0f) {
            h->push.x = g_mtxa[0][1] * depth;
            h->push.y = g_mtxa[1][1] * depth;
            h->push.z = g_mtxa[2][1] * depth;
        } else {
            h->push.x = 0.0f;
            h->push.y = 0.0f;
            h->push.z = 0.0f;
        }
        h->t = u;
        if (pos_side) {
            h->flags = (below < -50.0f) ? 0x200 : 0x800;
        } else {
            h->flags = 0x400;
        }
        h->branch = coli_get_work()->branch;
        h->node = coli_get_work()->node;
        h->node_t = coli_get_work()->node_t;
        h->info_flags = NULL;
    }
    mathutil_mtxA_pop();
}

/* The search function of the zone segments (the kinds 0x00100000..0x00020000): with flags bit
 * 0x00200000, when `t` is inside the time range of the segment's curves (or it has none) and the
 * old position is within the segment's box (-5 .. 10 high, 2.5 + half its width to each side), its
 * kind bits go to ColiWork.zone_flags. */
/* @orig main_rel 0x0001B010 */
static void coli_track_seg_search_zone(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                       ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t) {
    f32 t_min;
    f32 t_max;
    BOOL no_keys;
    s32 i;

    (void)pos;
    (void)query;
    (void)node;
    if (!(flags & 0x00200000)) {
        return;
    }
    /* port: the console walks the curves through two local tables of their byte offsets */
    t_min = FLT_MAX;
    t_max = 0.0f;
    no_keys = TRUE;
    for (i = 0; i < COLI_CURVE_NUM; i++) {
        AnimCurveKey* keys = seg->curves->keys[i];

        if (keys != NULL) {
            if (t_min > keys[0].time) {
                t_min = keys[0].time;
            }
            if (t_max < keys[seg->curves->counts[i] - 1].time) {
                t_max = keys[seg->curves->counts[i] - 1].time;
            }
            no_keys = FALSE;
        }
    }
    if (no_keys || (t_min < t && t < t_max)) {
        f32 width;
        f32 half;
        Vec lq;

        coli_track_seg_apply_transform(seg, scale, cache, t);
        width = scale->x;
        if (width < 0.0f) {
            width = -width;
        }
        half = 2.5f + 0.5f * width;
        mathutil_mtxA_rigid_inv_tf_point(prev, &lq);
        if (-5.0f < lq.y && lq.y < 10.0f && -half < lq.x && lq.x < half) {
            coli_get_work()->zone_flags |= seg->flags & COLI_TRACK_SEG_ZONES;
        }
    }
}

/* The position along the movement where the surface height `h` is crossed, and the hit kinds of it
 * (the surface crossing part shared by the flat surfaces; inlined on the console). `half` is half
 * the width in widths; returns the crossing in `*io_f`. */
static inline void coli_surface_cross(const Vec* lp, const Vec* lq, f32 h, f32 half, BOOL below, BOOL check_up,
                                      BOOL linked, const ColiHit* hit_up, const ColiHit* hit_down, u32* hit_flags,
                                      u32* touch_flags, f32* io_f) {
    if (!((-half > lq->x && -half > lp->x) || (half < lq->x && half < lp->x))) {
        f32 qy = lq->y;
        f32 py = lp->y;
        f32 f = (qy - h) / (qy - py);

        *io_f = f;
        if (qy >= h && below && coli_is_finite(f)) {
            *touch_flags |= 0x20000000;
            if (hit_down->flags == 0 || f < hit_down->t) {
                *hit_flags = 0x20000000;
            }
        } else if (qy >= py) {
            if (f <= 1.0f && 0.0f <= f && coli_is_finite(f)) {
                *touch_flags |= 0x20000000;
                if (hit_down->flags == 0 || f < hit_down->t) {
                    *hit_flags = 0x20000000;
                }
            }
        } else if (check_up && !linked && f <= 1.0f && 0.0f <= f && coli_is_finite(f)) {
            *touch_flags |= 0x02000000;
            if (hit_up->flags == 0 || f < hit_up->t) {
                *hit_flags = 0x02000000;
            }
        }
    }
}

/* Matrix A *= translation (0, y, 0) (inlined on the console). */
static inline void coli_mtxa_translate_y(f32 y) {
    g_mtxa[0][3] = ppc_fmadds(g_mtxa[0][1], y, g_mtxa[0][3]);
    g_mtxa[1][3] = ppc_fmadds(g_mtxa[1][1], y, g_mtxa[1][3]);
    g_mtxa[2][3] = ppc_fmadds(g_mtxa[2][1], y, g_mtxa[2][3]);
}

/* The surface hit after the crossing tests (inlined on the console): fills the hit record (its
 * position is set by the caller) with the surface at height `h` in the segment's space (normal: up,
 * or down for hits from below). */
static inline void coli_surface_hit_record(ColiHit* rec, u32 hit_flags, u32 kind, const Vec* lp, f32 h, f32 f,
                                           ColiTrackQuery* query) {
    f32 depth;

    if (hit_flags & 0x02000000) {
        rec->normal.x = -g_mtxa[0][1];
        rec->normal.y = -g_mtxa[1][1];
        rec->normal.z = -g_mtxa[2][1];
        depth = -(lp->y - h);
        if (depth < 0.0f) {
            rec->push.x = g_mtxa[0][1] * depth;
            rec->push.y = g_mtxa[1][1] * depth;
            rec->push.z = g_mtxa[2][1] * depth;
        } else {
            rec->push.x = 0.0f;
            rec->push.y = 0.0f;
            rec->push.z = 0.0f;
        }
    } else {
        rec->normal.x = g_mtxa[0][1];
        rec->normal.y = g_mtxa[1][1];
        rec->normal.z = g_mtxa[2][1];
        depth = -(lp->y - h);
        if (depth > 0.0f) {
            rec->push.x = g_mtxa[0][1] * depth;
            rec->push.y = g_mtxa[1][1] * depth;
            rec->push.z = g_mtxa[2][1] * depth;
        } else {
            rec->push.x = 0.0f;
            rec->push.y = 0.0f;
            rec->push.z = 0.0f;
        }
    }
    rec->t = f;
    rec->flags = kind;
    rec->branch = coli_get_work()->branch;
    rec->node = coli_get_work()->node;
    rec->node_t = coli_get_work()->node_t;
    rec->info_flags = coli_query_entry_flags(query);
}

/* The search function of flat surfaces (COLI_SEG_FLAG_FLAT_PROFILE) whose height across the segment
 * follows the curve pos.y (over -0.5 .. 0.5 of the width), with walls at the height of its ends
 * (no own wall frames). Courses of kinds 36 and 37 use coli_track_seg_search_flat_banked instead.
 * Otherwise as coli_track_seg_search_flat_plane; the hits are flagged 0x00200000. */
/* @orig main_rel 0x0001B2A4 */
static void coli_track_seg_search_flat_profile(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg,
                                               Vec* scale, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                               f32 t) {
    u32 side_flags;
    u32 hit_flags = 0;
    u32 touch_flags = 0;
    f32 f = 0.0f; /* port: only used after being set */
    f32 h;
    BOOL check_up;
    BOOL below;
    BOOL linked;
    BOOL check_neg_x;
    BOOL check_pos_x;
    ColiHit* hit_up;
    ColiHit* hit_down;
    ColiCurves* c;
    ColiWork* work;
    Vec lp;
    Vec lq;

    if (stage_get_course() == 36 || stage_get_course() == 37) {
        coli_track_seg_search_flat_banked(pos, prev, flags, seg, scale, query, cache, node, t);
        return;
    }
    side_flags = 0xE0000000;
    coli_track_seg_search(flags, seg, scale, cache, t);
    check_up = (query != NULL);
    coli_seg_local_positions(pos, prev, seg, scale, query, &lp, &lq);

    /* the height of the surface where the sphere is */
    c = seg->curves;
    if (c->keys[COLI_CURVE_POS_Y] != NULL) {
        AnimCurveKey* keys = c->keys[COLI_CURVE_POS_Y];
        f32 t0 = keys[0].time;
        f32 range = keys[c->counts[COLI_CURVE_POS_Y] - 1].time - t0;
        f32 x;

        if (flags & 0x00080000) {
            x = 0.5f * (lq.x + lp.x);
        } else if (flags & 0x00040000) {
            x = lq.x;
        } else {
            x = lp.x;
        }
        h = anim_curve_eval(c->counts[COLI_CURVE_POS_Y], keys, t0 + (0.5f + x) * range);
    } else {
        h = seg->pos.y;
    }
    h *= scale->y;

    check_pos_x = flags & 4;
    check_neg_x = check_pos_x;
    work = coli_get_work();
    hit_down = &work->hits[1];
    hit_up = &work->hits[0];
    if (query != NULL) {
        u32 prev_flags = query->prev->touched_wall_side;

        if (prev_flags & COLI_TRACK_WALL_SIDE_NEG_X) {
            check_pos_x = FALSE;
        }
        if (prev_flags & COLI_TRACK_WALL_SIDE_POS_X) {
            check_neg_x = FALSE;
        }
    }
    if (lp.x > 0.0f) {
        check_neg_x = FALSE;
    }
    if (!(lp.x > 0.0f)) {
        check_pos_x = FALSE;
    }
    below = (h >= lp.y);
    if (below) {
        side_flags &= ~0x20000000u;
    }
    linked = coli_prev_linked(query, seg, node);

    coli_surface_cross(&lp, &lq, h, 0.5f, below, check_up, linked, hit_up, hit_down, &hit_flags, &touch_flags, &f);
    if (linked && below && !(hit_flags & 0x20000000)) {
        touch_flags |= 0x20000000;
        if (hit_down->flags == 0) {
            hit_flags = 0x20000000;
            f = 0.0f;
        }
    }
    if (check_up && hit_flags == 0) {
        BOOL ok = linked;
        s32 prev_node;

        if (!ok) {
            ok = !(h >= lq.y);
        }
        if (!ok || coli_prev_entry_matches(query, seg, 0x4, node, &prev_node)) {
            if (!below) {
                touch_flags |= 0x02000000;
                if (hit_up->flags == 0) {
                    hit_flags = 0x02000000;
                    f = 0.0f;
                }
            }
        }
    }
    if (hit_flags != 0) {
        ColiHit* rec = (hit_flags & 0x02000000) ? hit_up : hit_down;
        Vec lhit;
        BOOL record = FALSE;

        lhit.x = ppc_fmadds(lp.x - lq.x, f, lq.x);
        lhit.y = ppc_fmadds(lp.y - lq.y, f, lq.y);
        lhit.z = ppc_fmadds(lp.z - lq.z, f, lq.z);
        if (fabsf(lhit.x) <= 0.5f) {
            record = TRUE;
        } else if (!(hit_flags & 0x02000000) && (flags & 0x02000000) && linked) {
            if (lhit.x > 0.0f && (seg->flags & COLI_TRACK_SEG_WALL_POS_X) &&
                (query->prev->entry_flags[query->info->count] & 0x40000000)) {
                record = TRUE;
            } else if (lhit.x <= 0.0f && (seg->flags & COLI_TRACK_SEG_WALL_NEG_X) &&
                       (query->prev->entry_flags[query->info->count] & 0x80000000)) {
                record = TRUE;
            }
        }
        if (record) {
            rec->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
            rec->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
            rec->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
            coli_surface_hit_record(rec, hit_flags, COLI_SEG_FLAG_FLAT_PROFILE, &lp, h, f, query);
        } else {
            hit_flags = 0;
            touch_flags = 0;
        }
        if (hit_flags & 0x02000000) {
            hit_flags = 0;
            side_flags = 0;
        }
    }

    /* The walls, at the height of the surface's ends. */
    if (seg->flags & COLI_TRACK_SEG_WALL_NEG_X) {
        ColiCurves* curves = seg->curves;
        f32 save_py;
        f32 save_qy;
        f32 k;

        mathutil_mtxA_push();
        save_py = lp.y;
        save_qy = lq.y;
        k = ((curves->keys[COLI_CURVE_POS_Y] != NULL) ? curves->keys[COLI_CURVE_POS_Y][0].value : seg->pos.y) *
            scale->y;
        coli_mtxa_translate_y(k);
        lp.y -= k;
        lq.y -= k;
        if (-0.5f >= lp.x) {
            side_flags &= ~0x80000000u;
        }
        if (check_neg_x && coli_track_seg_hit_wall(pos, prev, &lp, &lq, seg, scale, query, node, &side_flags,
                                                   !(hit_flags & 0x20000000), 1.0f)) {
            hit_flags |= 0x80000000;
        }
        mathutil_mtxA_pop();
        lp.y = save_py;
        lq.y = save_qy;
    }
    if (seg->flags & COLI_TRACK_SEG_WALL_POS_X) {
        ColiCurves* curves = seg->curves;
        f32 k;

        /* port: the console leaves matrix A translated here (nothing uses it afterwards) */
        k = ((curves->keys[COLI_CURVE_POS_Y] != NULL)
                 ? curves->keys[COLI_CURVE_POS_Y][curves->counts[COLI_CURVE_POS_Y] - 1].value
                 : seg->pos.y) *
            scale->y;
        coli_mtxa_translate_y(k);
        lp.y -= k;
        lq.y -= k;
        if (0.5f <= lp.x) {
            side_flags &= ~0x40000000u;
        }
        if (check_pos_x && coli_track_seg_hit_wall(pos, prev, &lp, &lq, seg, scale, query, node, &side_flags,
                                                   !(hit_flags & 0x20000000), -1.0f)) {
            hit_flags |= 0x40000000;
        }
    }

    work = coli_get_work();
    if (work->wall_count < 3) {
        work->wall_count++;
    }
    if (query != NULL) {
        coli_info_add_seg(query, seg, scale, node, side_flags, hit_flags, touch_flags, TRUE);
    }
}

/* The slope angle of the height curve of a banked surface at one end (time 0: the -x end, FLT_MAX:
 * the +x end; inlined on the console). */
static inline s16 coli_banked_end_angle(const ColiTrackSeg* seg, const Vec* scale, f32 range, f32 time) {
    ColiCurves* c = seg->curves;

    if (c->keys[COLI_CURVE_POS_Y] != NULL) {
        f32 slope = anim_curve_slope(c->counts[COLI_CURVE_POS_Y], c->keys[COLI_CURVE_POS_Y], time);

        return mathutil_atan(slope * ((scale->y * range) / scale->x));
    }
    return 0;
}

/* The flat surfaces (COLI_SEG_FLAG_FLAT_PROFILE) of courses of kinds 36 and 37: banked roads whose
 * height curve continues past its ends with the end tangent; beyond the edges the surface (and the
 * walls) follow the slope at the end. Uses the car's track query (ColiWork.car_query) for the link to
 * the previous frame when there is one and the query is not a multi-node one. No wall frames of its
 * own and no ColiWork.walls entry. */
/* @orig main_rel 0x0001C0D0 */
static void coli_track_seg_search_flat_banked(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg,
                                              Vec* scale, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                              f32 t) {
    ColiWork* work = coli_get_work();
    BOOL use_car_query = FALSE;
    u32 side_flags;
    u32 hit_flags = 0;
    u32 touch_flags = 0;
    f32 f = 0.0f; /* port: only used after being set */
    f32 h;
    f32 t0 = 0.0f;    /* port: only set and used with a height curve */
    f32 t1 = 0.0f;    /* port: as t0 */
    f32 range = 0.0f; /* port: as t0 */
    BOOL check_up;
    BOOL below;
    BOOL linked;
    BOOL check_neg_x;
    BOOL check_pos_x;
    BOOL have_pos_angle = FALSE;
    BOOL have_neg_angle = FALSE;
    s16 pos_angle = 0;
    s16 neg_angle = 0;
    ColiHit* hit_up;
    ColiHit* hit_down;
    ColiCurves* c;
    ColiTrackQuery* link_query;
    Vec lp;
    Vec lq;

    if (work->car_query != NULL && !(flags & 0x01800000)) {
        use_car_query = TRUE;
    }
    side_flags = 0xE0000000;
    coli_track_seg_search(flags, seg, scale, cache, t);
    c = seg->curves;
    check_up = (query != NULL);
    if (c->keys[COLI_CURVE_POS_Y] != NULL) {
        t0 = c->keys[COLI_CURVE_POS_Y][0].time;
        t1 = c->keys[COLI_CURVE_POS_Y][c->counts[COLI_CURVE_POS_Y] - 1].time;
        range = t1 - t0;
    }
    work = coli_get_work();
    hit_down = &work->hits[1];
    hit_up = &work->hits[0];
    mathutil_mtxA_push();
    mathutil_mtxA_rigid_invert();
    mathutil_mtxA_tf_point(pos, &lp);
    lp.x /= scale->x;
    mathutil_mtxA_tf_point(prev, &lq);
    lq.x /= scale->x;
    mathutil_mtxA_pop();
    check_neg_x = (flags & 4) && (seg->flags & COLI_TRACK_SEG_WALL_NEG_X);
    check_pos_x = (flags & 4) && (seg->flags & COLI_TRACK_SEG_WALL_POS_X);
    if (lp.x > 0.0f) {
        check_neg_x = FALSE;
    }
    if (!(lp.x > 0.0f)) {
        check_pos_x = FALSE;
    }

    /* the height of the surface where the sphere is */
    c = seg->curves;
    if (c->keys[COLI_CURVE_POS_Y] != NULL) {
        AnimCurveKey* keys = c->keys[COLI_CURVE_POS_Y];
        f32 x;
        f32 tt;

        if (flags & 0x00080000) {
            x = 0.5f * (lq.x + lp.x);
        } else if (flags & 0x00040000) {
            x = lq.x;
        } else {
            x = lp.x;
        }
        tt = t0 + (0.5f + x) * range;
        if (!(t1 >= tt)) {
            /* beyond the last key: continue with its tangent */
            AnimCurveKey* last = &keys[c->counts[COLI_CURVE_POS_Y] - 1];

            h = last->value + last->tangent_in * (tt - t1);
        } else {
            h = anim_curve_eval(c->counts[COLI_CURVE_POS_Y], keys, tt);
        }
    } else {
        h = seg->pos.y;
    }
    h *= scale->y;
    below = (h >= lp.y);
    if (below) {
        side_flags &= ~0x20000000u;
    }
    link_query = use_car_query ? coli_get_work()->car_query : query;
    linked = coli_prev_linked(link_query, seg, node);

    coli_surface_cross(&lp, &lq, h, 0.5f, below, check_up, linked, hit_up, hit_down, &hit_flags, &touch_flags, &f);
    if (linked && below && !(hit_flags & 0x20000000)) {
        touch_flags |= 0x20000000;
        if (hit_down->flags == 0) {
            hit_flags = 0x20000000;
            f = 0.0f;
        }
    }
    if (check_up && hit_flags == 0) {
        BOOL ok = linked;
        s32 prev_node;

        if (!ok) {
            ok = !(h >= lq.y);
        }
        if (!ok || coli_prev_entry_matches(query, seg, 0x4, node, &prev_node)) {
            if (!below) {
                touch_flags |= 0x02000000;
                if (hit_up->flags == 0) {
                    hit_flags = 0x02000000;
                    f = 0.0f;
                }
            }
        }
    }
    if (hit_flags != 0) {
        ColiHit* rec = (hit_flags & 0x02000000) ? hit_up : hit_down;
        Vec lhit;
        BOOL inside;
        BOOL record;

        lhit.x = ppc_fmadds(lp.x - lq.x, f, lq.x);
        lhit.y = ppc_fmadds(lp.y - lq.y, f, lq.y);
        lhit.z = ppc_fmadds(lp.z - lq.z, f, lq.z);
        inside = (fabsf(lhit.x) <= 0.5f);
        record = inside;
        if (!inside && linked) {
            if (!use_car_query && !(hit_flags & 0x02000000) && (flags & 0x02000000)) {
                if (lhit.x > 0.0f && check_pos_x && (query->prev->entry_flags[query->info->count] & 0x40000000)) {
                    record = TRUE;
                } else if (lhit.x <= 0.0f && check_neg_x &&
                           (query->prev->entry_flags[query->info->count] & 0x80000000)) {
                    record = TRUE;
                }
            }
            if (!record && use_car_query) {
                ColiTrackQuery* car_query = coli_get_work()->car_query;

                if (lhit.x > 0.0f && check_pos_x && (car_query->info->entry_flags[0] & 0x40000000)) {
                    record = TRUE;
                } else if (lhit.x <= 0.0f && check_neg_x &&
                           (coli_get_work()->car_query->info->entry_flags[0] & 0x80000000)) {
                    record = TRUE;
                }
            }
        }
        if (record) {
            rec->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
            rec->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
            rec->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
            if (!inside) {
                /* beyond an edge: tilt the surface by the end slope */
                mathutil_mtxA_push();
                if (lhit.x > 0.0f) {
                    have_pos_angle = TRUE;
                    pos_angle = coli_banked_end_angle(seg, scale, range, FLT_MAX);
                    if (pos_angle != 0) {
                        mathutil_mtxA_rotate_z(pos_angle);
                    }
                } else {
                    have_neg_angle = TRUE;
                    neg_angle = coli_banked_end_angle(seg, scale, range, 0.0f);
                    if (neg_angle != 0) {
                        mathutil_mtxA_rotate_z(neg_angle);
                    }
                }
            }
            coli_surface_hit_record(rec, hit_flags, COLI_SEG_FLAG_FLAT_PROFILE, &lp, h, f, query);
            if (!inside) {
                mathutil_mtxA_pop();
            }
            if (use_car_query) {
                check_pos_x = FALSE;
                check_neg_x = FALSE;
            }
        } else {
            hit_flags = 0;
            touch_flags = 0;
        }
        if (hit_flags & 0x02000000) {
            side_flags = 0;
            hit_flags = 0;
        }
    }

    /* The walls, at the ends of the surface, tilted by the end slopes. */
    if (check_neg_x) {
        ColiCurves* curves = seg->curves;
        f32 end_h = (curves->keys[COLI_CURVE_POS_Y] != NULL) ? curves->keys[COLI_CURVE_POS_Y][0].value : seg->pos.y;

        if (!have_neg_angle) {
            neg_angle = coli_banked_end_angle(seg, scale, range, 0.0f);
        }
        mathutil_mtxA_push();
        coli_mtxa_translate_y(end_h * scale->y);
        coli_mtxa_translate_x(-0.5f * scale->x);
        if (neg_angle != 0) {
            mathutil_mtxA_rotate_z(neg_angle);
        }
        coli_mtxa_translate_x(0.5f * scale->x);
        mathutil_mtxA_push();
        mathutil_mtxA_rigid_invert();
        mathutil_mtxA_tf_point(pos, &lp);
        lp.x /= scale->x;
        mathutil_mtxA_tf_point(prev, &lq);
        lq.x /= scale->x;
        mathutil_mtxA_pop();
        if (-0.5f >= lp.x) {
            side_flags &= ~0x80000000u;
        }
        if (coli_track_seg_hit_wall(pos, prev, &lp, &lq, seg, scale, query, node, &side_flags,
                                    !(hit_flags & 0x20000000), 1.0f)) {
            hit_flags |= 0x80000000;
        }
        mathutil_mtxA_pop();
    }
    if (check_pos_x) {
        ColiCurves* curves = seg->curves;
        f32 end_h = (curves->keys[COLI_CURVE_POS_Y] != NULL)
                        ? curves->keys[COLI_CURVE_POS_Y][curves->counts[COLI_CURVE_POS_Y] - 1].value
                        : seg->pos.y;

        if (!have_pos_angle) {
            pos_angle = coli_banked_end_angle(seg, scale, range, FLT_MAX);
        }
        mathutil_mtxA_push();
        coli_mtxa_translate_y(end_h * scale->y);
        coli_mtxa_translate_x(0.5f * scale->x);
        if (pos_angle != 0) {
            mathutil_mtxA_rotate_z(pos_angle);
        }
        coli_mtxa_translate_x(-0.5f * scale->x);
        mathutil_mtxA_push();
        mathutil_mtxA_rigid_invert();
        mathutil_mtxA_tf_point(pos, &lp);
        lp.x /= scale->x;
        mathutil_mtxA_tf_point(prev, &lq);
        lq.x /= scale->x;
        mathutil_mtxA_pop();
        if (0.5f <= lp.x) {
            side_flags &= ~0x40000000u;
        }
        if (coli_track_seg_hit_wall(pos, prev, &lp, &lq, seg, scale, query, node, &side_flags,
                                    !(hit_flags & 0x20000000), -1.0f)) {
            hit_flags |= 0x40000000;
        }
        mathutil_mtxA_pop();
    }

    if (query != NULL) {
        coli_info_add_seg(query, seg, scale, node, side_flags, hit_flags, touch_flags, FALSE);
    }
}

/* The new / old positions in the space of a round segment (its cross-section the circle of radius
 * 0.5 around the z axis after dividing x and y by the scale; inlined on the console). With
 * `project` (a circular tube with zones) the new position is replaced by a point 2000 out along
 * the old position's direction from the axis (or the axis for the outside), if the old position is
 * at least 1 from it; `*io_project` is cleared otherwise. `lp_raw` / `lq_raw` get the positions
 * before the division. */
static inline void coli_round_local_positions(const Vec* pos, const Vec* prev, const Vec* scale, BOOL outside,
                                              BOOL* io_project, Vec* lp, Vec* lq, Vec* lp_raw, Vec* lq_raw) {
    mathutil_mtxA_push();
    mathutil_mtxA_rigid_invert();
    mathutil_mtxA_tf_point(prev, lq);
    if (*io_project) {
        if (outside) {
            lp->x = 0.0f;
            lp->y = 0.0f;
            lp->z = 0.0f;
        } else if (lq->x * lq->x + lq->y * lq->y < 1.0f) {
            *io_project = FALSE;
        } else {
            f32 r = mathutil_rsqrt(lq->x * lq->x + lq->y * lq->y);

            lp->z = 0.0f;
            lp->x = lq->x + 2000.0f * (lq->x * r);
            lp->y = lq->y + 2000.0f * (lq->y * r);
        }
    }
    if (lq_raw != NULL) {
        *lq_raw = *lq;
    }
    lq->x /= scale->x;
    lq->y /= scale->y;
    if (!*io_project) {
        mathutil_mtxA_tf_point(pos, lp);
    }
    *lp_raw = *lp;
    lp->x /= scale->x;
    lp->y /= scale->y;
    mathutil_mtxA_pop();
}

/* The zones of a few round sections (course kinds 33 and 35: ColiWork.zone_flags COLI_TRACK_SEG_ZONE_PIT where
 * the old position is in a range of directions around the axis; inlined on the console). */
static inline void coli_round_zones(const Vec* lq) {
    ColiWork* work;
    s16 kind = stage_get_course();

    if (kind == 33) {
        s32 node;

        work = coli_get_work();
        node = work->node;
        if ((node >= 20 && node <= 21) || (node == 19 && 0.8f <= work->node_t) ||
            (node == 22 && 0.32f >= work->node_t)) {
            s16 a = mathutil_atan2(lq->y, lq->x);

            if (a >= 0x1800 && a <= 0x6800) {
                coli_get_work()->zone_flags = COLI_TRACK_SEG_ZONE_PIT;
            }
        } else if (work->branch == 2 && ((node >= 38 && work->node <= 39) || (node == 40 && 0.877f >= work->node_t))) {
            s16 a = mathutil_atan2(lq->y, lq->x);

            if (a >= 0x1800 && a <= 0x6800) {
                coli_get_work()->zone_flags = COLI_TRACK_SEG_ZONE_PIT;
            }
        }
    } else if (kind == 35) {
        work = coli_get_work();
        if (work->node >= 0x5B && work->node <= 0x66) {
            u16 a = (u16)mathutil_atan2(lq->y, lq->x);

            if (a >= 0x6000 && a <= 0xA000) {
                coli_get_work()->zone_flags = COLI_TRACK_SEG_ZONE_PIT;
            }
        }
    }
}

/* The search function of closed round surfaces (COLI_SEG_FLAG_ROUND_CLOSED): a tube (or,
 * flagged COLI_SEG_FLAG_OUTSIDE, a cylinder seen from outside) of elliptic cross-section. The
 * movement crossing the surface towards the outside of the tube (hits[1]) or, with a query, back
 * in (hits[0]); also when the previous frame was on it. The hits are flagged
 * COLI_SEG_FLAG_ROUND_CLOSED (| COLI_SEG_FLAG_OUTSIDE). */
/* @orig main_rel 0x0001D0CC */
static void coli_track_seg_search_round_closed(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg,
                                               Vec* scale, ColiTrackQuery* query, ColiCurveCache* cache, s32 node,
                                               f32 t) {
    u32 side_flags = 0x20000000;
    u32 hit_flags = 0;
    u32 touch_flags = 0;
    f32 f = 0.0f; /* port: only used after being set */
    f32 sign;
    BOOL outside;
    BOOL check_up;
    BOOL zones;
    BOOL project;
    BOOL below;
    BOOL prev_match;
    s32 prev_node;
    ColiHit* hit_up;
    ColiHit* hit_down;
    ColiWork* work;
    Vec lp;
    Vec lq;
    Vec lp_raw;
    Vec move;

    /* Set up the segment frame and scale for this search. */
    coli_track_seg_search(flags, seg, scale, cache, t);
    /* Read the outside flag and decide whether a query also tests the back-in crossing. */
    outside = seg->flags & COLI_SEG_FLAG_OUTSIDE;
    check_up = FALSE;
    if (query != NULL && !outside) {
        check_up = TRUE;
    }
    /* With zones (flags 0x00200000) a nearly circular tube (scale.y / scale.x within 1 % of 1) is tested
     * projected (coli_round_local_positions may clear that). */
    zones = flags & 0x00200000;
    project = FALSE;
    if (zones && fabsf(scale->y / scale->x - 1.0f) < 0.01f) {
        project = TRUE;
    }
    coli_round_local_positions(pos, prev, scale, outside, &project, &lp, &lq, &lp_raw, NULL);
    work = coli_get_work();
    hit_down = &work->hits[1];
    hit_up = &work->hits[0];
    sign = outside ? 1.0f : -1.0f;
    move.x = lp.x - lq.x;
    move.y = lp.y - lq.y;
    move.z = lp.z - lq.z;
    /* below: the new position is past the surface (outside the circle for a tube, inside it for OUTSIDE). */
    below = !(sign * ((lp.x * lp.x + lp.y * lp.y) - 0.25f) >= 0.0f);
    if (below) {
        side_flags &= ~0x20000000u;
    }
    /* prev_match: the previous query has a matching entry (coli_prev_entry_matches, bit 0x20000000). */
    prev_match = coli_prev_entry_matches(query, seg, 0x20000000, node, &prev_node);

    /* the crossing of the circle of radius 0.5 */
    /* f: a root of |lq + f * move| = 0.5 in x, y; the first one goes to hits[1] (when nearer than its hit);
     * only when it did not, with check_up and no match the other one goes to hits[0] (when nearer than its hit). */
    {
        f32 qq = lq.x * lq.x + lq.y * lq.y;
        f32 a = move.x * move.x + move.y * move.y;
        f32 b = move.x * lq.x + move.y * lq.y;
        f32 disc = b * b - a * (qq - 0.25f);

        if (disc >= 0.0f) {
            f32 s = mathutil_sqrt(disc);

            if (coli_is_finite(s)) {
                f32 ss = sign * s;

                f = -(b + ss) / a;
                if (0.0f <= f && f <= 1.0f && coli_is_finite(f)) {
                    touch_flags |= 0x20000000;
                    if (hit_down->flags == 0 || f < hit_down->t) {
                        hit_flags = 0x20000000;
                    }
                }
                if (check_up && !prev_match && !(hit_flags & 0x20000000)) {
                    f = -(b - ss) / a;
                    if (0.0f <= f && f <= 1.0f && coli_is_finite(f)) {
                        touch_flags |= 0x02000000;
                        if (hit_up->flags == 0 || f < hit_up->t) {
                            hit_flags = 0x02000000;
                        }
                    }
                }
            }
        }
    }
    /* A match, the new position past the surface, no hits[1] hit from the crossing above and flags 0x02000000:
     * a hits[1] touch, and a hit at t 0 when hits[1] is still empty. */
    if (prev_match && below && !(hit_flags & 0x20000000) && (flags & 0x02000000)) {
        touch_flags |= 0x20000000;
        if (hit_down->flags == 0) {
            hit_flags = 0x20000000;
            f = 0.0f;
        }
    }
    /* Without a match: whether the old position is on the open side (inside the circle for a tube). */
    if (!prev_match) {
        prev_match = (sign * ((lq.x * lq.x + lq.y * lq.y) - 0.25f) >= 0.0f);
    }
    /* check_up, no hit, prev_match (as just updated) false (or a previous entry with flag 4), the new position
     * not past the surface and flags 0x02000000: a hits[0] touch, and a hit at t 0 when hits[0] is still empty. */
    if (check_up && hit_flags == 0) {
        if (!prev_match || coli_prev_entry_matches(query, seg, 0x4, node, &prev_node)) {
            if (!below && (flags & 0x02000000)) {
                touch_flags |= 0x02000000;
                if (hit_up->flags == 0) {
                    hit_flags = 0x02000000;
                    f = 0.0f;
                }
            }
        }
    }
    /* A tube with flags 0x04000000 and no match drops the hits[1] hit. */
    if ((hit_flags & 0x20000000) && !outside && (flags & 0x04000000) && !prev_match) {
        hit_flags &= ~0x20000000u;
    }
    if (hit_flags != 0) {
        ColiHit* rec;
        Vec lhit;
        Vec n;
        f32 depth;

        lhit.x = ppc_fmadds(move.x, f, lq.x);
        lhit.y = ppc_fmadds(move.y, f, lq.y);
        lhit.z = ppc_fmadds(move.z, f, lq.z);
        if (hit_flags & 0x02000000) {
            /* back in: the surface seen from the other side */
            outside = !outside;
            sign = -sign;
            side_flags = 0;
            hit_flags = 0;
            rec = hit_up;
        } else {
            rec = hit_down;
        }
        /* Projected: the hit lies on prev -> the projected new position (lp_raw in world space); else on
         * prev -> pos. */
        if (project) {
            StcoliScratch* s = stcoli_scratch();

            mathutil_mtxA_tf_point(&lp_raw, &s->tmp);
            s = stcoli_scratch();
            rec->pos.x = ppc_fmadds(s->tmp.x - prev->x, f, prev->x);
            rec->pos.y = ppc_fmadds(s->tmp.y - prev->y, f, prev->y);
            rec->pos.z = ppc_fmadds(s->tmp.z - prev->z, f, prev->z);
        } else {
            rec->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
            rec->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
            rec->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
        }
        /* normal = sign * the local point's x, y (towards the axis for a tube, away from it for OUTSIDE and
         * back-in hits), in world space. */
        n.x = sign * lhit.x;
        n.y = sign * lhit.y;
        n.z = 0.0f;
        rec->normal = n;
        mathutil_mtxA_tf_vec(&rec->normal, &rec->normal);
        mathutil_vec_normalize_len(&rec->normal);
        /* push: how far the new position is past the surface, along the normal, scaled back. */
        depth = sign * (0.5f - mathutil_sqrt(lp.x * lp.x + lp.y * lp.y));
        if (depth > 0.0f) {
            mathutil_vec_set_len(&n, &n, depth);
            n.x *= scale->x;
            n.y *= scale->y;
            mathutil_mtxA_tf_vec(&n, &rec->push);
        } else {
            rec->push.x = 0.0f;
            rec->push.y = 0.0f;
            rec->push.z = 0.0f;
        }
        /* Projected: t becomes |hit - prev| / |pos - prev|. */
        if (project) {
            f32 dx = prev->x - rec->pos.x;
            f32 dy = prev->y - rec->pos.y;
            f32 dz = prev->z - rec->pos.z;
            f32 d_hit = mathutil_sqrt(ppc_len2(dx, dy, dz));

            dx = prev->x - pos->x;
            dy = prev->y - pos->y;
            dz = prev->z - pos->z;
            f = d_hit / mathutil_sqrt(ppc_len2(dx, dy, dz));
            if (!coli_is_finite(f)) {
                f = 0.0f;
            }
        }
        rec->t = f;
        rec->flags = COLI_SEG_FLAG_ROUND_CLOSED + (outside ? 1 : 0);
        rec->branch = coli_get_work()->branch;
        rec->node = coli_get_work()->node;
        rec->node_t = coli_get_work()->node_t;
        rec->info_flags = coli_query_entry_flags(query);
    }
    /* With zones (flags 0x00200000), a recorded hits[1] hit lets coli_round_zones set ColiWork.zone_flags from the
     * old position (a back-in hit cleared hit_flags). */
    if (hit_flags != 0 && zones) {
        coli_round_zones(&lq);
    }
    /* The query entry: the segment, width scale.x, its flags (| 4 for a hits[0] touch, | 0xF0000000 for a hits[1]
     * touch or, unless the hit was a back-in (hits[0]) one, the new position not past the surface). */
    if (query != NULL) {
        ColiTrackInfo* info = query->info;
        u32 up = (touch_flags & 0x02000000) ? 4 : 0;
        u32 touches = touch_flags & ~0x02000000u;

        info->segs[info->count] = seg;
        query->info->width[query->info->count] = scale->x;
        info = query->info;
        info->entry_flags[info->count] = seg->flags | up;
        if (side_flags != 0 || hit_flags != 0 || touches != 0) {
            info = query->info;
            info->entry_flags[info->count] |= 0xF0000000;
        }
        info = query->info;
        info->node[info->count] = node;
        info = query->info;
        if (info->count < COLI_TRACK_INFO_NUM - 1) {
            info->count++;
        }
    }
}

/* The search function of open round surfaces (COLI_SEG_FLAG_ROUND_OPEN): a part of a
 * tube (its arc given by the scale.y of its only child: the surface ends at a height `edge` of
 * 0.5 * cos(arc half turns)), or, when the cross-section is nearly flat (aspect < 0.1), a flat strip
 * with the elliptic height profile. The hits are flagged COLI_SEG_FLAG_ROUND_OPEN (|
 * COLI_SEG_FLAG_OUTSIDE). */
/* @orig main_rel 0x0001DCD8 */
static void coli_track_seg_search_round_open(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                             ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t) {
    f32 half = 0.5f;
    f32 edge = 0.0f; /* port: the console leaves a stale register value when there is no single child */
    f32 f = 0.0f;    /* port: only used after being set */
    f32 hgt = 0.0f;  /* port: only set (and used) for flat cross-sections */
    f32 sign;
    BOOL lip = TRUE;
    BOOL down = FALSE;
    BOOL up = FALSE;
    BOOL outside;
    BOOL check_up;
    BOOL flat;
    BOOL project;
    BOOL below;
    BOOL prev_match;
    s32 prev_node;
    ColiHit* hit_up;
    ColiHit* hit_down;
    ColiWork* work;
    Vec lp;
    Vec lq;
    Vec lp_raw;
    Vec lq_raw;
    Vec move;
    Vec lhit;

    if (seg->child_count == 1) {
        ColiTrackSeg* child = seg->children;
        ColiCurves* cc = child->curves;
        f32 arc;
        f32 s;
        f32 c;

        arc = (cc->keys[COLI_CURVE_SCALE_Y] != NULL)
                  ? anim_curve_eval(cc->counts[COLI_CURVE_SCALE_Y], cc->keys[COLI_CURVE_SCALE_Y], t)
                  : seg->children->scale.y;
        edge = arc;
        if (arc < 0.0f) {
            edge = 0.0f;
        } else if (arc > 1.0f) {
            edge = 1.0f;
        }
        mathutil_sin_cos((s16)(s32)(32768.0f * edge), &s, &c);
        edge = 0.5f * c;
    }
    coli_track_seg_search(flags, seg, scale, cache, t);
    outside = seg->flags & COLI_SEG_FLAG_OUTSIDE;
    check_up = FALSE;
    if (query != NULL && !outside) {
        check_up = TRUE;
    }
    flat = (scale->y / scale->x < 0.1f);
    project = FALSE;
    if ((flags & 0x00200000) && fabsf(scale->y / scale->x - 1.0f) < 0.01f) {
        project = TRUE;
    }
    coli_round_local_positions(pos, prev, scale, outside, &project, &lp, &lq, &lp_raw, &lq_raw);
    work = coli_get_work();
    hit_down = &work->hits[1];
    hit_up = &work->hits[0];
    sign = outside ? 1.0f : -1.0f;
    move.x = lp.x - lq.x;
    move.y = lp.y - lq.y;
    move.z = lp.z - lq.z;
    below = !(sign * ((lp.x * lp.x + lp.y * lp.y) - 0.25f) >= 0.0f);
    if (below) {
        lip = FALSE;
    }
    prev_match = coli_prev_entry_matches(query, seg, 0x20000000, node, &prev_node);

    if (flat) {
        /* a nearly flat strip: the height of the ellipse at the sphere's x */
        f32 aspect = scale->y / scale->x;
        Vec p;
        f32 u;

        half = 0.5f + 10.0f * (coli_get_work()->car_half_width / scale->x) * (0.1f - aspect);
        if (flags & 0x00080000) {
            mathutil_vec_lerp(0.5f, &lp_raw, &lq_raw, &p);
        } else if (flags & 0x00040000) {
            p = lq_raw;
        } else {
            p = lp_raw;
        }
        u = fabsf(p.x) / (0.5f * scale->x);
        if (u > 1.0f) {
            u = 1.0f;
        }
        hgt = sign * (0.5f * scale->y) * mathutil_sqrt(1.0f - u * u);
        if (hgt >= lp_raw.y) {
            lip = FALSE;
        }
        if (fabsf(p.x) <= half * scale->x) {
            f32 qy = lq_raw.y;
            f32 py = lp_raw.y;

            f = (qy - hgt) / (qy - py);
            if (qy >= py) {
                if (0.0f <= f && f <= 1.0f && coli_is_finite(f)) {
                    down = TRUE;
                } else if (py <= hgt && hgt <= qy) {
                    f = 0.0f;
                    down = TRUE;
                }
            } else if (check_up && !prev_match) {
                if (0.0f <= f && f <= 1.0f && coli_is_finite(f)) {
                    up = TRUE;
                } else if (py >= hgt && hgt >= qy) {
                    f = 0.0f;
                    up = TRUE;
                }
            }
        }
    } else {
        /* the crossing of the circle of radius 0.5 */
        f32 qq = lq.x * lq.x + lq.y * lq.y;
        f32 a = move.x * move.x + move.y * move.y;
        f32 b = move.x * lq.x + move.y * lq.y;
        f32 disc = b * b - a * (qq - 0.25f);

        if (disc >= 0.0f) {
            f32 s = mathutil_sqrt(disc);

            if (coli_is_finite(s)) {
                f32 ss = sign * s;

                f = -(b + ss) / a;
                if (0.0f <= f && f <= 1.0f && (hit_down->flags == 0 || f < hit_down->t) && coli_is_finite(f)) {
                    down = TRUE;
                }
                if (check_up && !down && !prev_match) {
                    f = -(b - ss) / a;
                    if (0.0f <= f && f <= 1.0f && (hit_up->flags == 0 || f < hit_up->t) && coli_is_finite(f)) {
                        up = TRUE;
                    }
                }
            }
        }
        if (prev_match && below && hit_down->flags == 0 && !down && (flags & 0x02000000)) {
            f = 0.0f;
            down = TRUE;
            up = FALSE;
        }
        if (!prev_match) {
            prev_match = (sign * ((lq.x * lq.x + lq.y * lq.y) - 0.25f) >= 0.0f);
        }
        if (check_up && !down) {
            if (!prev_match || coli_prev_entry_matches(query, seg, 0x4, node, &prev_node)) {
                if (!below && hit_up->flags == 0 && !up && (flags & 0x02000000)) {
                    up = TRUE;
                    f = 0.0f;
                }
            }
        }
    }
    if (up) {
        down = TRUE;
    }
    lhit.x = ppc_fmadds(move.x, f, lq.x);
    lhit.y = ppc_fmadds(move.y, f, lq.y);
    lhit.z = ppc_fmadds(move.z, f, lq.z);
    if (!flat && down) {
        /* only on the part of the circle the surface covers */
        if (outside) {
            if (lhit.y < edge) {
                down = FALSE;
                up = FALSE;
            } else if ((flags & 0x04000000) && lq.y < edge) {
                down = FALSE;
                up = FALSE;
            }
        } else {
            f32 neg_edge = -edge;

            if (lhit.y > neg_edge) {
                down = FALSE;
                up = FALSE;
            } else if (flags & 0x04000000) {
                if (lq.y > neg_edge) {
                    down = FALSE;
                    up = FALSE;
                } else if (!prev_match) {
                    down = FALSE;
                    up = FALSE;
                }
            }
        }
    }
    if (flat && -half <= lp.x && lp.x <= half && !outside && lp.y > -edge) {
        lip = TRUE;
    }
    if (down) {
        ColiHit* rec;
        Vec n;
        f32 depth;

        if (up) {
            /* back in: the surface seen from the other side */
            outside = !outside;
            sign = -sign;
            rec = hit_up;
            down = FALSE;
            lip = FALSE;
        } else {
            rec = hit_down;
        }
        if (project) {
            StcoliScratch* s = stcoli_scratch();

            mathutil_mtxA_tf_point(&lp_raw, &s->tmp);
            s = stcoli_scratch();
            rec->pos.x = ppc_fmadds(s->tmp.x - prev->x, f, prev->x);
            rec->pos.y = ppc_fmadds(s->tmp.y - prev->y, f, prev->y);
            rec->pos.z = ppc_fmadds(s->tmp.z - prev->z, f, prev->z);
        } else {
            rec->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
            rec->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
            rec->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
        }
        if (flat) {
            n.x = 0.0f;
            n.y = outside ? 1.0f : -1.0f;
        } else {
            /* the gradient of the ellipse */
            n.y = lhit.y / scale->y;
            n.x = lhit.x / scale->x;
            if (!coli_is_finite(n.y)) {
                n.x = 0.0f;
                n.y = outside ? 1.0f : -1.0f;
            }
        }
        n.x = sign * n.x;
        n.y = sign * n.y;
        n.z = 0.0f;
        rec->normal = n;
        mathutil_mtxA_tf_vec(&rec->normal, &rec->normal);
        mathutil_vec_normalize_len(&rec->normal);
        if (flat) {
            depth = hgt - lp_raw.y;
        } else {
            depth = sign * (half - mathutil_sqrt(lp.x * lp.x + lp.y * lp.y));
        }
        if (depth > 0.0f) {
            mathutil_vec_set_len(&n, &n, depth);
            if (flat) {
                n.x *= scale->x;
            } else {
                n.x *= scale->x;
                n.y *= scale->y;
            }
            mathutil_mtxA_tf_vec(&n, &rec->push);
        } else {
            rec->push.x = 0.0f;
            rec->push.y = 0.0f;
            rec->push.z = 0.0f;
        }
        if (project) {
            f32 dx = prev->x - rec->pos.x;
            f32 dy = prev->y - rec->pos.y;
            f32 dz = prev->z - rec->pos.z;
            f32 d_hit = mathutil_sqrt(ppc_len2(dx, dy, dz));

            dx = prev->x - pos->x;
            dy = prev->y - pos->y;
            dz = prev->z - pos->z;
            f = d_hit / mathutil_sqrt(ppc_len2(dx, dy, dz));
            if (!coli_is_finite(f)) {
                f = 0.0f;
            }
        }
        rec->t = f;
        rec->flags = COLI_SEG_FLAG_ROUND_OPEN + (outside ? 1 : 0);
        rec->branch = coli_get_work()->branch;
        rec->node = coli_get_work()->node;
        rec->node_t = coli_get_work()->node_t;
        rec->info_flags = coli_query_entry_flags(query);
    }
    if (query != NULL) {
        ColiTrackInfo* info = query->info;

        info->segs[info->count] = seg;
        query->info->width[query->info->count] = scale->x;
        if (lip || down) {
            info = query->info;
            info->entry_flags[info->count] = seg->flags | 0xF0000000;
        } else {
            info = query->info;
            info->entry_flags[info->count] = seg->flags;
        }
        if (up) {
            info = query->info;
            info->entry_flags[info->count] |= 4;
        }
        info = query->info;
        info->node[info->count] = node;
        info = query->info;
        if (info->count < COLI_TRACK_INFO_NUM - 1) {
            info->count++;
        }
    }
}

/* The search function of stadium surfaces (COLI_SEG_FLAG_STADIUM): two half circles of radius
 * height / 2 at x = +-flat_width / 2 joined by the flat bottom and top. Hits go to hits[1], flagged
 * COLI_SEG_FLAG_STADIUM (| COLI_SEG_FLAG_OUTSIDE). */
/* @orig main_rel 0x0001EBD4 */
static void coli_track_seg_search_stadium(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                          ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t) {
    u32 kind;
    u32 side_flags = 0xF0000000;
    u32 open_flags = 0xF0000000;
    u32 hit_bits = 0;
    BOOL linked_ok;
    f32 sign;
    f32 flat_width;
    f32 height;
    s32 s;

    if (seg->flags & COLI_SEG_FLAG_OUTSIDE) {
        sign = 1.0f;
        kind = COLI_SEG_FLAG_STADIUM | COLI_SEG_FLAG_OUTSIDE;
    } else {
        sign = -1.0f;
        kind = COLI_SEG_FLAG_STADIUM;
    }
    coli_track_seg_search(flags, seg, scale, cache, t);
    linked_ok = flags & 0x02000000;
    flat_width = coli_get_work()->flat_width;
    height = coli_get_work()->height;

    /* the half circles */
    for (s = 0; s <= 1; s++) {
        ColiWork* work = coli_get_work();
        ColiHit* h1 = &work->hits[1];
        BOOL hit = FALSE;
        BOOL inside;
        BOOL ok;
        f32 f = 0.0f; /* port: only used after being set */
        f32 rp;
        f32 rq;
        Vec lp;
        Vec lq;
        Vec move;

        mathutil_mtxA_push();
        coli_mtxa_translate_x(flat_width * ((s == 0) ? 0.5f : -0.5f));
        mathutil_mtxA_rigid_inv_tf_point(pos, &lp);
        lp.x /= height;
        lp.y /= height;
        mathutil_mtxA_rigid_inv_tf_point(prev, &lq);
        lq.x /= height;
        lq.y /= height;
        move.x = lp.x - lq.x;
        move.y = lp.y - lq.y;
        move.z = lp.z - lq.z;
        rp = (lp.x * lp.x + lp.y * lp.y) - 0.25f;
        rq = (lq.x * lq.x + lq.y * lq.y) - 0.25f;
        inside = (sign * rp <= 0.0f);
        if (inside) {
            side_flags &= ~(0x80000000u >> s);
        }
        if (rp > 0.0f && rq > 0.0f) {
            open_flags &= ~(0x80000000u >> s);
        }
        ok = coli_prev_side_ok(query, seg, s, node);
        {
            f32 a = move.x * move.x + move.y * move.y;
            f32 b = move.x * lq.x + move.y * lq.y;
            f32 disc = b * b - a * rq;

            if (disc >= 0.0f) {
                f32 sq = mathutil_sqrt(disc);

                if (coli_is_finite(sq)) {
                    f = -(b + sign * sq) / a;
                    if (0.0f <= f && f <= 1.0f && (h1->flags == 0 || f < h1->t) && coli_is_finite(f)) {
                        hit = TRUE;
                    }
                }
            }
        }
        if (ok && !hit && inside && h1->flags == 0 && linked_ok) {
            hit = TRUE;
            f = 0.0f;
        }
        if (hit) {
            /* only the outer half of the circle */
            f32 x = lq.x + f * move.x;

            if (s == 0) {
                if (!(x >= 0.0f)) {
                    hit = FALSE;
                }
            } else if (x > 0.0f) {
                hit = FALSE;
            }
        }
        if (hit) {
            Vec lhit;
            Vec n;
            f32 depth;

            lhit.x = ppc_fmadds(move.x, f, lq.x);
            lhit.y = ppc_fmadds(move.y, f, lq.y);
            lhit.z = ppc_fmadds(move.z, f, lq.z);
            h1->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
            h1->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
            h1->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
            n.x = sign * lhit.x;
            n.y = sign * lhit.y;
            n.z = 0.0f;
            h1->normal = n;
            mathutil_mtxA_tf_vec(&h1->normal, &h1->normal);
            mathutil_vec_normalize_len(&h1->normal);
            depth = sign * (0.5f - mathutil_sqrt(lp.x * lp.x + lp.y * lp.y));
            if (depth > 0.0f) {
                mathutil_vec_set_len(&n, &n, depth);
                n.x *= height;
                n.y *= height;
                mathutil_mtxA_tf_vec(&n, &h1->push);
            } else {
                h1->push.x = 0.0f;
                h1->push.y = 0.0f;
                h1->push.z = 0.0f;
            }
            h1->t = f;
            h1->flags = kind;
            h1->branch = coli_get_work()->branch;
            h1->node = coli_get_work()->node;
            h1->node_t = coli_get_work()->node_t;
            h1->info_flags = coli_query_entry_flags(query);
            hit_bits |= 0x80000000u >> s;
        }
        mathutil_mtxA_pop();
    }

    /* the flat bottom (2) and top (3) */
    for (s = 2; s <= 3; s++) {
        ColiWork* work = coli_get_work();
        ColiHit* h1 = &work->hits[1];
        BOOL hit = FALSE;
        BOOL below;
        BOOL ok;
        f32 f = 0.0f; /* port: only used after being set */
        Vec lp;
        Vec lq;

        mathutil_mtxA_push();
        if (s == 3) {
            mathutil_mtxA_rotate_z(-0x8000); /* half a turn */
        }
        if (seg->flags & COLI_SEG_FLAG_OUTSIDE) {
            coli_mtxa_translate_y(0.5f * height);
        } else {
            coli_mtxa_translate_y(-0.5f * height);
        }
        mathutil_mtxA_rigid_inv_tf_point(pos, &lp);
        lp.x /= flat_width;
        mathutil_mtxA_rigid_inv_tf_point(prev, &lq);
        lq.x /= flat_width;
        below = (0.0f >= lp.y);
        if (below) {
            side_flags &= ~(0x80000000u >> s);
        }
        if ((0.0f < sign * lp.y && 0.0f < sign * lq.y) || (-0.5f > lp.x && -0.5f > lq.x) ||
            (0.5f < lp.x && 0.5f < lq.x)) {
            open_flags &= ~(0x80000000u >> s);
        }
        ok = coli_prev_side_ok(query, seg, s, node);
        if (below && lq.y >= 0.0f && !((-0.5f > lq.x && -0.5f > lp.x) || (0.5f < lq.x && 0.5f < lp.x))) {
            f = lq.y / (lq.y - lp.y);
            if ((h1->flags == 0 || f < h1->t) && coli_is_finite(f)) {
                hit = TRUE;
            }
        }
        if (!hit && below && h1->flags == 0 && ok && linked_ok) {
            hit = TRUE;
            f = 0.0f;
        }
        if (hit) {
            Vec lhit;
            BOOL record = TRUE;

            lhit.x = ppc_fmadds(lp.x - lq.x, f, lq.x);
            lhit.y = ppc_fmadds(lp.y - lq.y, f, lq.y);
            lhit.z = ppc_fmadds(lp.z - lq.z, f, lq.z);
            if (!ok || (seg->flags & COLI_SEG_FLAG_OUTSIDE)) {
                if (!(-0.5f <= lhit.x && lhit.x <= 0.5f)) {
                    record = FALSE;
                }
            }
            if (record) {
                f32 depth;

                h1->pos.x = ppc_fmadds(pos->x - prev->x, f, prev->x);
                h1->pos.y = ppc_fmadds(pos->y - prev->y, f, prev->y);
                h1->pos.z = ppc_fmadds(pos->z - prev->z, f, prev->z);
                h1->normal.x = g_mtxa[0][1];
                h1->normal.y = g_mtxa[1][1];
                h1->normal.z = g_mtxa[2][1];
                depth = -lp.y;
                if (depth > 0.0f) {
                    h1->push.x = g_mtxa[0][1] * depth;
                    h1->push.y = g_mtxa[1][1] * depth;
                    h1->push.z = g_mtxa[2][1] * depth;
                } else {
                    h1->push.x = 0.0f;
                    h1->push.y = 0.0f;
                    h1->push.z = 0.0f;
                }
                h1->t = f;
                h1->flags = kind;
                h1->branch = coli_get_work()->branch;
                h1->node = coli_get_work()->node;
                h1->node_t = coli_get_work()->node_t;
                h1->info_flags = coli_query_entry_flags(query);
                hit_bits |= 0x80000000u >> s;
            }
        }
        mathutil_mtxA_pop();
    }

    /* the zones of course kind 32 */
    if (hit_bits != 0 && (flags & 0x00200000) && stage_get_course() == 32) {
        ColiWork* work = coli_get_work();
        s32 n = work->node;

        if ((n >= 30 && n <= 69) || (n == 92 && 0.5f <= work->node_t) || (n >= 93 && work->node <= 96) ||
            (n == 97 && 0.5f >= work->node_t) || (n >= 120 && work->node <= 139)) {
            work->zone_flags = COLI_TRACK_SEG_ZONE_SLIPPERY;
        }
    }
    if (!(seg->flags & COLI_SEG_FLAG_OUTSIDE)) {
        BOOL open = FALSE;

        if ((open_flags & 0x80000000) || (open_flags & 0x40000000) ||
            ((open_flags & 0x20000000) && (open_flags & 0x10000000))) {
            open = TRUE;
        }
        if (open || hit_bits != 0) {
            side_flags = 0xF0000000;
        } else {
            side_flags = 0;
        }
    }
    if (query != NULL) {
        ColiTrackInfo* info = query->info;
        u32 bits = side_flags | hit_bits;

        info->segs[info->count] = seg;
        query->info->width[query->info->count] = scale->x;
        if (bits != 0) {
            info = query->info;
            info->entry_flags[info->count] = seg->flags | bits;
        } else {
            info = query->info;
            info->entry_flags[info->count] = seg->flags;
        }
        info = query->info;
        info->node[info->count] = node;
        info = query->info;
        if (info->count < COLI_TRACK_INFO_NUM - 1) {
            info->count++;
        }
    }
}

/* The flags of the course's boxes (ColiCourse.boxes) with one of the bits of `mask` that contain
 * `pos`. */
/* @orig main_rel 0x0001FB80 */
u32 coli_course_box_flags(const Vec* pos, u32 mask) {
    u32 result = 0;
    s32 count = g_coli_course->box_count;
    ColiCourseBox* box = g_coli_course->boxes;
    s32 i;

    for (i = 0; i < count; i++, box++) {
        Vec local;

        if (!(box->flags & mask)) {
            continue;
        }
        mathutil_mtxA_from_translate(&box->pos);
        if (box->rot[2] != 0) {
            mathutil_mtxA_rotate_z(box->rot[2]);
        }
        if (box->rot[1] != 0) {
            mathutil_mtxA_rotate_y(box->rot[1]);
        }
        if (box->rot[0] != 0) {
            mathutil_mtxA_rotate_x(box->rot[0]);
        }
        mathutil_mtxA_rigid_inv_tf_point(pos, &local);
        if (fabsf(local.x) <= 5.0f * box->size.x && fabsf(local.y) <= 5.0f * box->size.y &&
            fabsf(local.z) <= 5.0f * box->size.z) {
            result |= box->flags;
        }
    }
    return result;
}

/* The flags of the background boxes of the course (ColiCourse.bg_boxes) that contain `pos`, among the boxes
 * with a flag in `mask` (like coli_course_box_flags). */
/* @orig main_rel 0x0001FC98 */
u32 coli_course_bg_box_flags(const Vec* pos, u32 mask) {
    u32 result = 0;
    s32 count = g_coli_course->bg_box_count;
    ColiCourseBox* box = g_coli_course->bg_boxes;
    s32 i;

    for (i = 0; i < count; i++, box++) {
        Vec local;

        if (!(box->flags & mask)) {
            continue;
        }
        mathutil_mtxA_from_translate(&box->pos);
        if (box->rot[2] != 0) {
            mathutil_mtxA_rotate_z(box->rot[2]);
        }
        if (box->rot[1] != 0) {
            mathutil_mtxA_rotate_y(box->rot[1]);
        }
        if (box->rot[0] != 0) {
            mathutil_mtxA_rotate_x(box->rot[0]);
        }
        mathutil_mtxA_rigid_inv_tf_point(pos, &local);
        if (fabsf(local.x) <= 5.0f * box->size.x && fabsf(local.y) <= 5.0f * box->size.y &&
            fabsf(local.z) <= 5.0f * box->size.z) {
            result |= box->flags;
        }
    }
    return result;
}

/* The distance of `p` from the segment a..b; `*out_closest` is the nearest point of the segment (a when the
 * segment has no length). The body of coli_point_segment_dist, which the console also inlines into
 * coli_track_find_nearest_node. */
static inline f32 coli_point_segment_dist_inline(const Vec* p, const Vec* a, const Vec* b, Vec* out_closest) {
    Vec ab;
    Vec ap;
    f32 t;

    ab.x = b->x - a->x;
    ab.y = b->y - a->y;
    ab.z = b->z - a->z;
    ap.x = a->x - p->x;
    ap.y = a->y - p->y;
    ap.z = a->z - p->z;
    t = -(ppc_dot3(ab.x, ab.y, ab.z, ap.x, ap.y, ap.z)) / (ppc_len2(ab.x, ab.y, ab.z));
    if (!coli_is_finite(t)) {
        *out_closest = *a;
        return mathutil_sqrt(ppc_len2(ap.x, ap.y, ap.z));
    }
    if (0.0f <= t && t <= 1.0f) {
        Vec* step = &stcoli_scratch()->tmp;

        step->x = ab.x * t;
        step->y = ab.y * t;
        step->z = ab.z * t;
        ap.x = ap.x + step->x;
        ap.y = ap.y + step->y;
        ap.z = ap.z + step->z;
        out_closest->x = a->x + step->x;
        out_closest->y = a->y + step->y;
        out_closest->z = a->z + step->z;
        return mathutil_sqrt(ppc_len2(ap.x, ap.y, ap.z));
    } else {
        Vec bp;
        f32 dist2_a;
        f32 dist2_b;

        bp.x = b->x - p->x;
        bp.y = b->y - p->y;
        bp.z = b->z - p->z;
        dist2_a = ppc_len2(ap.x, ap.y, ap.z);
        dist2_b = ppc_len2(bp.x, bp.y, bp.z);
        if (dist2_a < dist2_b) {
            *out_closest = *a;
            return mathutil_sqrt(dist2_a);
        }
        *out_closest = *b;
        return mathutil_sqrt(dist2_b);
    }
}

/* The distance of `p` from the segment a..b; `*out_closest` is the nearest point of the segment (a when the
 * segment has no length). */
/* @orig main_rel 0x0001FDB0 */
f32 coli_point_segment_dist(const Vec* p, const Vec* a, const Vec* b, Vec* out_closest) {
    return coli_point_segment_dist_inline(p, a, b, out_closest);
}

/* The squared distance between the segments a0..a1 and b0..b1; `*out_a` and `*out_b` are the nearest points
 * of the two segments (parameters clamped to the segments; a degenerate case takes the start). */
/* @orig main_rel 0x0001FFA0 */
f32 coli_segment_segment_dist2(const Vec* a0, const Vec* a1, const Vec* b0, const Vec* b1, Vec* out_a, Vec* out_b) {
    Vec u;
    Vec v;
    Vec w;
    Vec d;
    f32 uu;
    f32 uv;
    f32 vv;
    f32 wu;
    f32 wv;
    f32 s;
    f32 t;

    /* Set up the two segment directions and the offset between their starts. */
    w.x = a0->x - b0->x;
    v.x = b1->x - b0->x;
    u.x = a1->x - a0->x;
    v.y = b1->y - b0->y;
    u.y = a1->y - a0->y;
    w.y = a0->y - b0->y;
    v.z = b1->z - b0->z;
    w.z = a0->z - b0->z;
    u.z = a1->z - a0->z;
    wv = w.x * v.x + w.y * v.y + w.z * v.z;
    uv = v.x * u.x + v.y * u.y + v.z * u.z;
    vv = v.x * v.x + v.y * v.y + v.z * v.z;
    wu = w.x * u.x + w.y * u.y + w.z * u.z;
    uu = u.x * u.x + u.y * u.y + u.z * u.z;
    /* s, t of the nearest points of the two lines (t from the unclamped s; a non-finite one is 0); each is
     * clamped to 0..1 on its own below, so with a clamped s the points need not be the nearest. */
    s = (wv * uv - wu * vv) / (uu * vv - uv * uv);
    if (!coli_is_finite(s)) {
        s = 0.0f;
    }
    t = (wv + s * uv) / vv;
    if (!coli_is_finite(t)) {
        t = 0.0f;
    }
    /* out_a = a0 + s * (a1 - a0), s clamped to 0..1. */
    out_a->x = a1->x - a0->x;
    out_a->y = a1->y - a0->y;
    out_a->z = a1->z - a0->z;
    if (s < 0.0f) {
        s = 0.0f;
    } else if (s > 1.0f) {
        s = 1.0f;
    }
    out_a->x = out_a->x * s;
    out_a->y = out_a->y * s;
    out_a->z = out_a->z * s;
    out_a->x = a0->x + out_a->x;
    out_a->y = a0->y + out_a->y;
    out_a->z = a0->z + out_a->z;
    out_b->x = b1->x - b0->x;
    out_b->y = b1->y - b0->y;
    out_b->z = b1->z - b0->z;
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    out_b->x = out_b->x * t;
    out_b->y = out_b->y * t;
    out_b->z = out_b->z * t;
    out_b->x = b0->x + out_b->x;
    out_b->y = b0->y + out_b->y;
    out_b->z = b0->z + out_b->z;
    d.x = out_b->x - out_a->x;
    d.y = out_b->y - out_a->y;
    d.z = out_b->z - out_a->z;
    return ppc_len2(d.x, d.y, d.z);
}

/* ---------------------------------------------------------------------------------------------
 * Finding the track node of a position. */

/* The checkpoint tests of the node searches (inlined on the console): whether `pos` is before the
 * end plane and after the start plane of checkpoint `cp` of track node `node` (the first and the last
 * node use the z = 0 plane of the start/goal line for their open end). */
static inline void coli_checkpoint_sides(const ColiCheckpoint* cp, const Vec* pos, s32 node, s32 node_count,
                                         BOOL is_loop, f32 tolerance, f32* out_d_start, f32* out_d_end,
                                         BOOL* out_before_end, BOOL* out_after_start) {
    f32 d_start = coli_plane_dist(&cp->plane_start, pos);
    f32 d_end = coli_plane_dist(&cp->plane_end, pos);
    BOOL before_end;
    BOOL after_start;

    if (node == 0) {
        before_end = (-tolerance <= d_end);
        after_start = (pos->z < 0.0f);
        if (is_loop) {
            after_start = TRUE;
        }
    } else if (node == node_count - 1) {
        before_end = (pos->z >= 0.0f);
        after_start = (-tolerance <= d_start);
        if (is_loop && stage_get_course() != 41) {
            before_end = TRUE;
        }
    } else {
        before_end = (-tolerance <= d_end);
        after_start = (-tolerance <= d_start);
    }
    *out_d_start = d_start;
    *out_d_end = d_end;
    *out_before_end = before_end;
    *out_after_start = after_start;
}

/* The track node at `pos` searched from the end of the course backwards (from node 0 on closed
 * circuits), any checkpoint; node 0 with t = 0 when there is none. */
/* @orig main_rel 0x00020994 */
s32 coli_track_locate(const Vec* pos, f32* out_t) {
    f32 t = 0.0f;
    s32 found = 0;

    if (g_coli_course != NULL) {
        s32 node = g_coli_course->is_loop ? 0 : g_coli_course->track_node_count - 1;

        do {
            found = coli_track_find_node_from(pos, &t, node--, 0, NULL);
        } while (found < 0 && node >= 0);
        if (found < 0) {
            found = 0;
            t = 0.0f;
        }
    }
    *out_t = t;
    return found;
}

/* The track node whose checkpoint (between its planes) is nearest to `pos`, measured from the
 * checkpoint's centre line (minus half the track width, except on course 8). Only the nodes of the
 * node grid cell under `pos` are tried (all nodes without a grid); course 29 skips some ranges.
 * Returns -1 when there is none; `*out_t` is where in the checkpoint. */
/* @orig main_rel 0x00020A5C */
s32 coli_track_find_nearest_node(const Vec* pos, f32* out_t) {
    f32 tolerance;
    f32 best_dist;
    s32 best = -1;
    s32 node_count;
    BOOL is_loop;
    BOOL skip_ranges;
    BOOL minus_width;
    s16* list = NULL;
    s32 i;

    tolerance = (stage_get_course() == 25) ? 1.7f : 0.001f;
    best_dist = 0.0f;
    *out_t = 0.0f;
    if (g_coli_course == NULL) {
        return -1;
    }
    node_count = g_coli_course->track_node_count;
    if (node_count == 0) {
        return -1;
    }
    is_loop = g_coli_course->is_loop;
    if (g_coli_course->node_grid != NULL) {
        s32 x = (s32)(f32)coli_floor_s32((pos->x - g_coli_course->node_grid_x) / g_coli_course->node_cell_w);
        s32 z = (s32)(f32)coli_floor_s32((pos->z - g_coli_course->node_grid_z) / g_coli_course->node_cell_d);

        if (x < 0) {
            x = 0;
        } else if (x > g_coli_course->node_grid_nx - 1) {
            x = g_coli_course->node_grid_nx - 1;
        }
        if (z < 0) {
            z = 0;
        } else if (z > g_coli_course->node_grid_nz - 1) {
            z = g_coli_course->node_grid_nz - 1;
        }
        list = g_coli_course->node_grid[x + z * g_coli_course->node_grid_nx];
        if (list == NULL) {
            return -1;
        }
    }
    {
        s16 course = stage_get_course();

        skip_ranges = (course == 29);
        minus_width = (course != 8);
    }

    for (i = 0;;) {
        s32 node;
        ColiTrackNode* tn;
        ColiCheckpoint* cp;
        s32 j;
        s32 last;

        if (g_coli_course->node_grid != NULL) {
            node = list[i];
            if (node < 0) {
                break;
            }
        } else {
            node = i;
            if (i >= node_count) {
                break;
            }
        }
        i++;
        if (skip_ranges) {
            if ((node >= 107 && node <= 222) || (node >= 242 && node <= 305) || (node >= 19 && node <= 36) ||
                node == 37 || node == 241) {
                continue;
            }
        }
        tn = &g_coli_course->track_nodes[node];
        /* a node with several checkpoints tries only its first count - 1 ones (as the original does) */
        if (tn->checkpoint_count > 1) {
            last = tn->checkpoint_count - 1;
            j = 1;
        } else {
            j = 0;
            last = 0;
        }
        for (cp = tn->checkpoints; j <= last; j++, cp++) {
            f32 d_start;
            f32 d_end;
            BOOL before_end;
            BOOL after_start;
            f32 dist;
            Vec closest;

            coli_checkpoint_sides(cp, pos, node, node_count, is_loop, tolerance, &d_start, &d_end, &before_end,
                                  &after_start);
            if (!after_start || !before_end) {
                continue;
            }
            /* coli_point_segment_dist inlined on the console (the closest point goes to an unused local) */
            dist = coli_point_segment_dist_inline(pos, &cp->pos_start, &cp->pos_end, &closest);
            if (minus_width) {
                dist = dist - 0.5f * cp->width;
            }
            if (best < 0 || dist < best_dist) {
                best = node;
                best_dist = dist;
                *out_t = d_start / (d_start + d_end);
            }
        }
    }
    return best;
}

/* Finds the track node containing `pos` in checkpoint `branch`, trying the nodes alternately forwards
 * from `start` and backwards from start - 1 (closed circuits: only forwards). With a branch, a
 * direction stops at the first node whose segment tree flags or checkpoint count differ from those of
 * `start`; a direction also gives up when `pos` falls between two of its nodes. On success
 * `*out_t` is where in the checkpoint and `*out_pos` (if not NULL) the point of the checkpoint's
 * centre line there (else `pos`). Returns the node, -1 when not found. */
/* @orig main_rel 0x000210A8 */
s32 coli_track_find_node_from(const Vec* pos, f32* out_t, s32 start, s32 branch, Vec* out_pos) {
    f32 tolerance;
    ColiTrackNode* nodes;
    s32 node_count;
    s32 offsets[2];
    BOOL stopped[2];
    BOOL was_before_end[2];
    BOOL was_after_start[2];
    u32 seg_flags;
    s32 count;
    BOOL is_loop;
    s32 found;
    s32 i;

    /* Course 25 accepts positions up to 1.7 behind a plane (else 0.001); -1 without a course, track nodes
     * or a valid start. */
    tolerance = (stage_get_course() == 25) ? 1.7f : 0.001f;
    *out_t = 0.0f;
    if (out_pos != NULL) {
        *out_pos = *pos;
    }
    if (g_coli_course == NULL) {
        return -1;
    }
    node_count = g_coli_course->track_node_count;
    nodes = g_coli_course->track_nodes;
    if (node_count == 0) {
        return -1;
    }
    if (start < 0 || node_count <= start) {
        return -1;
    }
    offsets[0] = 0;
    offsets[1] = -1;
    seg_flags = nodes[start].seg->flags;
    stopped[1] = FALSE;
    stopped[0] = FALSE;
    is_loop = g_coli_course->is_loop;
    found = -1;
    count = nodes[start].checkpoint_count;
    was_before_end[1] = TRUE;
    was_before_end[0] = TRUE;
    was_after_start[1] = TRUE;
    was_after_start[0] = TRUE;
    for (i = 0; i < node_count; i++) {
        s32 dir = is_loop ? 0 : (i & 1);
        s32 index = (start + offsets[dir] + node_count) % node_count;
        ColiCheckpoint* cp;
        f32 d_start;
        f32 d_end;
        BOOL before_end;
        BOOL after_start;

        /* Move one node in this direction; with a branch, a direction stops when the segment flags or
         * checkpoint count change. */
        if (branch != 0 && (seg_flags != nodes[index].seg->flags || count != nodes[index].checkpoint_count)) {
            stopped[dir] = TRUE;
        }
        if (dir != 0) {
            offsets[dir]--;
        } else {
            offsets[dir]++;
        }
        if (stopped[dir]) {
            continue;
        }
        /* Inside both planes: found; t = d_start / (d_start + d_end) and the point at t from pos_start to
         * pos_end. */
        cp = &nodes[index].checkpoints[branch];
        coli_checkpoint_sides(cp, pos, index, node_count, is_loop, tolerance, &d_start, &d_end, &before_end,
                              &after_start);
        if (after_start && before_end) {
            found = index;
            *out_t = d_start / (d_start + d_end);
            if (out_pos != NULL) {
                StcoliScratch* scratch = stcoli_scratch();
                f32 t;

                scratch->tmp.x = cp->pos_end.x - cp->pos_start.x;
                scratch->tmp.y = cp->pos_end.y - cp->pos_start.y;
                scratch->tmp.z = cp->pos_end.z - cp->pos_start.z;
                t = *out_t;
                out_pos->x = ppc_fmadds(scratch->tmp.x, t, cp->pos_start.x);
                out_pos->y = ppc_fmadds(scratch->tmp.y, t, cp->pos_start.y);
                out_pos->z = ppc_fmadds(scratch->tmp.z, t, cp->pos_start.z);
            }
            break;
        }
        /* `pos` lies between this node and the one tried before in the same direction */
        if (dir == 0) {
            if (!was_before_end[dir] && !after_start) {
                found = -1;
                break;
            }
        } else if (!was_after_start[dir] && !before_end) {
            found = -1;
            break;
        }
        was_after_start[dir] = after_start;
        was_before_end[dir] = before_end;
    }
    return found;
}

/* The track node at distance `dist` along the course (wrapped into one lap), trying the nodes
 * alternately forwards and backwards from `node` (by the distances of their first checkpoint).
 * Returns the node (0 when there is none) and in `*out_t` where in it. */
/* @orig main_rel 0x000214C4 */
s32 coli_track_find_node_at_dist(f32* out_t, s32 node, f32 dist) {
    s32 node_count;
    s32 offsets[2];
    s32 found;
    s32 i;

    *out_t = 0.0f;
    if (g_coli_course == NULL) {
        return 0;
    }
    node_count = g_coli_course->track_node_count;
    if (node_count == 0) {
        return 0;
    }
    if (node < 0 || node_count <= node) {
        node = 0;
    }
    offsets[0] = 0;
    offsets[1] = -1;
    found = 0;
    if (!coli_is_finite(dist)) {
        return 0;
    }
    while (dist < 0.0f) {
        dist += g_coli_course->length[0];
    }
    while (dist >= g_coli_course->length[0]) {
        dist -= g_coli_course->length[0];
    }
    for (i = 0; i < node_count; i++) {
        s32 dir = i & 1;
        s32 index = (node + offsets[dir] + node_count) % node_count;
        ColiCheckpoint* cp;

        if (dir != 0) {
            offsets[dir]--;
        } else {
            offsets[dir]++;
        }
        cp = g_coli_course->track_nodes[index].checkpoints;
        if (cp->dist_start <= dist && dist <= cp->dist_end) {
            found = index;
            *out_t = (dist - cp->dist_start) / (cp->dist_end - cp->dist_start);
            break;
        }
    }
    return found;
}

/* The track node containing `pos`, followed from `node` (coli_track_find_node, any checkpoint
 * count); when it is not found, `node` itself with the position clamped into its first checkpoint. */
/* @orig main_rel 0x00021644 */
s32 coli_track_update_node(const Vec* pos, f32* out_t, s32 node) {
    s32 branch = 0;
    s32 found = coli_track_find_node(pos, out_t, node, &branch, FALSE);

    if (found < 0) {
        branch = 0;
        *out_t = coli_track_get_node_t(pos, node, branch);
        found = node;
    }
    return found;
}

/* The track node containing `pos`, followed from `node` (coli_track_find_node from checkpoint 0, any
 * checkpoint count; -1 when not found). */
/* @orig main_rel 0x000216C0 */
s32 coli_track_find_node_first(const Vec* pos, f32* out_t, s32 node) {
    s32 branch = 0;

    return coli_track_find_node(pos, out_t, node, &branch, FALSE);
}

/* Whether `pos` is in checkpoint `branch` of track node `node` (between its planes; on course 7 the
 * nodes 32..43 also take the positions between the z of their start and end points). Returns the
 * node, -1 when not. */
/* @orig main_rel 0x000216F0 */
s32 coli_track_node_contains(const Vec* pos, s32 node, s32 branch) {
    f32 tolerance;
    s32 node_count;
    ColiCheckpoint* cp;
    f32 d_start;
    f32 d_end;
    BOOL before_end;
    BOOL after_start;

    tolerance = (stage_get_course() == 25) ? 1.7f : 0.001f;
    if (g_coli_course == NULL) {
        return -1;
    }
    node_count = g_coli_course->track_node_count;
    if (node_count == 0) {
        return -1;
    }
    if (node < 0 || node_count <= node) {
        node = 0;
    }
    cp = &g_coli_course->track_nodes[node].checkpoints[branch];
    coli_checkpoint_sides(cp, pos, node, node_count, g_coli_course->is_loop, tolerance, &d_start, &d_end, &before_end,
                          &after_start);
    if (after_start && before_end) {
        return node;
    }
    if (stage_get_course() == 7 && node >= 32 && node <= 43 && cp->pos_start.z - 0.3f <= pos->z &&
        pos->z <= cp->pos_end.z + tolerance) {
        return node;
    }
    return -1;
}

/* ---------------------------------------------------------------------------------------------
 * The debug drawing of the track segments (g_coli_seg_draw_funcs, indexed like the search functions
 * s_coli_seg_search_funcs): each function applies the segment's transform to matrix A and draws its
 * cross-section as line strips at z = 0 of that frame (the points are transformed by matrix A, then
 * drawn with matrix B, the view). Nothing references the table. */

/* Segment kinds without a cross-section: only applies the segment's transform. */
/* @orig main_rel 0x0002192C */
static void coli_seg_draw_default(ColiTrackSeg* seg, Vec* scale, f32 t) {
    coli_track_seg_apply_transform(seg, scale, NULL, t);
}

/* A flat cross-section: the line from x = -0.5 to x = 0.5 (times scale->x) at y = 0 of matrix A, and
 * its walls up to y = `neg_height` at the -x edge and y = `pos_height` at the +x edge (no wall for 0). */
/* @orig main_rel 0x00021950 */
static void coli_seg_draw_flat(const Vec* scale, f32 neg_height, f32 pos_height) {
    BOOL neg_wall = 0.0f != neg_height;
    BOOL pos_wall = 0.0f != pos_height;
    Vec pts[6];

    pts[0].x = -0.5f;
    pts[0].y = 0.0f;
    pts[0].z = 0.0f;
    pts[0].x = pts[0].x * scale->x;
    mathutil_mtxA_tf_point(&pts[0], &pts[0]);
    pts[1].x = 0.5f;
    pts[1].y = 0.0f;
    pts[1].z = 0.0f;
    pts[1].x = pts[1].x * scale->x;
    mathutil_mtxA_tf_point(&pts[1], &pts[1]);
    if (neg_wall) {
        pts[2].x = -0.5f;
        pts[2].y = 0.0f;
        pts[2].z = 0.0f;
        pts[2].x = pts[2].x * scale->x;
        mathutil_mtxA_tf_point(&pts[2], &pts[2]);
        pts[3].x = -0.5f;
        pts[3].y = neg_height;
        pts[3].z = 0.0f;
        pts[3].x = pts[3].x * scale->x;
        mathutil_mtxA_tf_point(&pts[3], &pts[3]);
    }
    if (pos_wall) {
        pts[4].x = 0.5f;
        pts[4].y = 0.0f;
        pts[4].z = 0.0f;
        pts[4].x = pts[4].x * scale->x;
        mathutil_mtxA_tf_point(&pts[4], &pts[4]);
        pts[5].x = 0.5f;
        pts[5].y = pos_height;
        pts[5].z = 0.0f;
        pts[5].x = pts[5].x * scale->x;
        mathutil_mtxA_tf_point(&pts[5], &pts[5]);
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtxB();
    gxutil_load_mtxa();
    GXBegin(GX_LINESTRIP, GX_VTXFMT0, 2);
    GXPosition3f32(pts[0].x, pts[0].y, pts[0].z);
    GXPosition3f32(pts[1].x, pts[1].y, pts[1].z);
    if (neg_wall) {
        GXBegin(GX_LINESTRIP, GX_VTXFMT0, 2);
        GXPosition3f32(pts[2].x, pts[2].y, pts[2].z);
        GXPosition3f32(pts[3].x, pts[3].y, pts[3].z);
    }
    if (pos_wall) {
        GXBegin(GX_LINESTRIP, GX_VTXFMT0, 2);
        GXPosition3f32(pts[4].x, pts[4].y, pts[4].z);
        GXPosition3f32(pts[5].x, pts[5].y, pts[5].z);
    }
    mathutil_mtxA_pop();
}

/* Flat cross-section (COLI_SEG_FLAG_FLAT_PLANE) with the segment's walls. */
/* @orig main_rel 0x00021BE4 */
static void coli_seg_draw_flat_plane(ColiTrackSeg* seg, Vec* scale, f32 t) {
    coli_track_seg_apply_transform(seg, scale, NULL, t);
    coli_seg_draw_flat(scale, (seg->flags & COLI_TRACK_SEG_WALL_NEG_X) ? seg->wall_height_neg_x : 0.0f,
                       (seg->flags & COLI_TRACK_SEG_WALL_POS_X) ? seg->wall_height_pos_x : 0.0f);
}

/* Zone segments: a flat cross-section with walls of height 1 at both edges. */
/* @orig main_rel 0x00021C5C */
static void coli_seg_draw_zone(ColiTrackSeg* seg, Vec* scale, f32 t) {
    coli_track_seg_apply_transform(seg, scale, NULL, t);
    coli_seg_draw_flat(scale, 1.0f, 1.0f);
}

/* Flat cross-section (COLI_SEG_FLAG_FLAT_PROFILE) with the segment's walls; this one does not apply the
 * segment's transform (`t` is not used). */
/* @orig main_rel 0x00021CA0 */
static void coli_seg_draw_flat_profile(ColiTrackSeg* seg, Vec* scale, f32 t) {
    (void)t;
    coli_seg_draw_flat(scale, (seg->flags & COLI_TRACK_SEG_WALL_NEG_X) ? seg->wall_height_neg_x : 0.0f,
                       (seg->flags & COLI_TRACK_SEG_WALL_POS_X) ? seg->wall_height_pos_x : 0.0f);
}

/* Round cross-section (COLI_SEG_FLAG_ROUND_CLOSED): an ellipse of 16 points (diameters scale->x, scale->y). */
/* @orig main_rel 0x00021CFC */
static void coli_seg_draw_round_closed(ColiTrackSeg* seg, Vec* scale, f32 t) {
    Vec pts[16];
    s32 angle;
    s32 i;

    coli_track_seg_apply_transform(seg, scale, NULL, t);
    for (i = 0, angle = 0; i < 16; i++, angle += 0x1000) {
        f32 y = 0.5f * mathutil_sin((s16)(angle + 0x4000));

        pts[i].x = 0.5f * mathutil_sin((s16)angle);
        pts[i].y = y;
        pts[i].z = 0.0f;
        pts[i].x = pts[i].x * scale->x;
        pts[i].y = pts[i].y * scale->y;
        mathutil_mtxA_tf_point(&pts[i], &pts[i]);
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtxB();
    gxutil_load_mtxa();
    GXBegin(GX_LINESTRIP, GX_VTXFMT0, 17);
    for (i = 0; i < 16; i++) {
        GXPosition3f32(pts[i].x, pts[i].y, pts[i].z);
    }
    GXPosition3f32(pts[0].x, pts[0].y, pts[0].z);
    mathutil_mtxA_pop();
}

/* Round cross-section (COLI_SEG_FLAG_ROUND_OPEN): the ellipse, and for a segment with exactly one child
 * the line across it at the height of that child's scale.y (from its curve at `t` when it has keys),
 * y = -0.5 + scale.y of the child (times scale->y). */
/* @orig main_rel 0x00021F18 */
static void coli_seg_draw_round_open(ColiTrackSeg* seg, Vec* scale, f32 t) {
    Vec cut;
    Vec pts[16];
    s32 angle;
    s32 i;

    coli_track_seg_apply_transform(seg, scale, NULL, t);
    for (i = 0, angle = 0; i < 16; i++, angle += 0x1000) {
        f32 y = 0.5f * mathutil_sin((s16)(angle + 0x4000));

        pts[i].x = 0.5f * mathutil_sin((s16)angle);
        pts[i].y = y;
        pts[i].z = 0.0f;
        pts[i].x = pts[i].x * scale->x;
        pts[i].y = pts[i].y * scale->y;
        mathutil_mtxA_tf_point(&pts[i], &pts[i]);
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtxB();
    gxutil_load_mtxa();
    GXBegin(GX_LINESTRIP, GX_VTXFMT0, 17);
    for (i = 0; i < 16; i++) {
        GXPosition3f32(pts[i].x, pts[i].y, pts[i].z);
    }
    GXPosition3f32(pts[0].x, pts[0].y, pts[0].z);
    mathutil_mtxA_pop();

    if (seg->child_count == 1) {
        ColiTrackSeg* child = seg->children;
        ColiCurves* curves = child->curves;
        f32 height;
        f32 y;

        if (curves->keys[COLI_CURVE_SCALE_Y] != NULL) {
            height = anim_curve_eval(curves->counts[COLI_CURVE_SCALE_Y], curves->keys[COLI_CURVE_SCALE_Y], t);
        } else {
            height = child->scale.y;
        }
        y = -0.5f + height;
        cut.z = 0.0f;
        cut.x = 0.5f;
        cut.y = y;
        cut.x = cut.x * scale->x;
        cut.y = y * scale->y;
        /* the two points of the line take the first two slots of the ellipse */
        mathutil_mtxA_tf_point(&cut, &pts[0]);
        cut.x = -cut.x;
        mathutil_mtxA_tf_point(&cut, &pts[1]);
        mathutil_mtxA_push();
        mathutil_mtxA_from_mtxB();
        gxutil_load_mtxa();
        GXBegin(GX_LINESTRIP, GX_VTXFMT0, 2);
        GXPosition3f32(pts[0].x, pts[0].y, pts[0].z);
        GXPosition3f32(pts[1].x, pts[1].y, pts[1].z);
        mathutil_mtxA_pop();
    }
}

/* "Stadium" cross-section (COLI_SEG_FLAG_STADIUM): two half circles of diameter |scale.y * scale->y| (the
 * segment's scale.y from its curve at `t` when it has keys), |2 * pos.x * scale->x| apart (pos.x of the
 * segment, likewise), joined into one closed line of 18 points. */
/* @orig main_rel 0x0002221C */
static void coli_seg_draw_stadium(ColiTrackSeg* seg, Vec* scale, f32 t) {
    ColiCurves* curves = seg->curves;
    Vec pts[18];
    Vec* p = pts;
    f32 value;
    f32 dist;
    f32 diameter;
    s32 half;
    s32 i;

    if (curves->keys[COLI_CURVE_POS_X] != NULL) {
        value = anim_curve_eval(curves->counts[COLI_CURVE_POS_X], curves->keys[COLI_CURVE_POS_X], t);
    } else {
        value = seg->pos.x;
    }
    dist = fabsf(value * (2.0f * scale->x));
    if (curves->keys[COLI_CURVE_SCALE_Y] != NULL) {
        value = anim_curve_eval(curves->counts[COLI_CURVE_SCALE_Y], curves->keys[COLI_CURVE_SCALE_Y], t);
    } else {
        value = seg->scale.y;
    }
    diameter = fabsf(value * scale->y);
    for (half = 0; half < 2; half++) {
        MtxPtr m;
        f32 offset;
        s32 angle;

        mathutil_mtxA_push();
        offset = dist * (half == 0 ? 0.5f : -0.5f);
        angle = (half == 0) ? 0 : 0x8000;
        /* matrix A moved along its x axis by `offset` (inlined on the console) */
        m = mathutil_scratch()->mtxa;
        m[0][3] = ppc_fmadds(m[0][0], offset, m[0][3]);
        m[1][3] = ppc_fmadds(m[1][0], offset, m[1][3]);
        m[2][3] = ppc_fmadds(m[2][0], offset, m[2][3]);
        for (i = 0; i <= 8; i++, p++, angle += 0x1000) {
            f32 y = 0.5f * mathutil_sin((s16)(angle + 0x4000));

            p->x = 0.5f * mathutil_sin((s16)angle);
            p->y = y;
            p->z = 0.0f;
            p->x = p->x * diameter;
            p->y = p->y * diameter;
            mathutil_mtxA_tf_point(p, p);
        }
        mathutil_mtxA_pop();
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtxB();
    gxutil_load_mtxa();
    GXBegin(GX_LINESTRIP, GX_VTXFMT0, 19);
    for (i = 0; i < 18; i++) {
        GXPosition3f32(pts[i].x, pts[i].y, pts[i].z);
    }
    GXPosition3f32(pts[0].x, pts[0].y, pts[0].z);
    mathutil_mtxA_pop();
}

/* g_coli_seg_draw_funcs: the debug drawing function of each segment kind.
 * port: on the console the table follows s_coli_seg_search_funcs in the same dtk object
 * (s_coli_seg_search_funcs + 0x84). */
const ColiSegDrawFunc g_coli_seg_draw_funcs[COLI_TRACK_SEG_KIND_NUM] = {
    coli_seg_draw_default,    coli_seg_draw_default, coli_seg_draw_default,      coli_seg_draw_default,
    coli_seg_draw_default,    coli_seg_draw_default, coli_seg_draw_flat_plane,   coli_seg_draw_round_closed,
    coli_seg_draw_round_open, coli_seg_draw_stadium, coli_seg_draw_flat_profile, coli_seg_draw_zone,
    coli_seg_draw_zone,       coli_seg_draw_zone,    coli_seg_draw_zone,         coli_seg_draw_default,
    coli_seg_draw_default,    coli_seg_draw_default, coli_seg_draw_default,      coli_seg_draw_default,
    coli_seg_draw_default,    coli_seg_draw_default, coli_seg_draw_default,      coli_seg_draw_default,
    coli_seg_draw_default,    coli_seg_draw_default, coli_seg_draw_default,      coli_seg_draw_default,
    coli_seg_draw_default,    coli_seg_draw_default, coli_seg_draw_default,      coli_seg_draw_default,
    coli_seg_draw_default,
};

/* The console's srw: a shift by 32..63 gives 0 (only the low 6 bits of the count are used; the machine's
 * Car.ground_branch may be any byte). */
static inline u32 coli_srw(u32 x, u32 n) { return (n & 0x20) ? 0 : x >> (n & 0x1F); }

/* Whether the movement from `prev` to `pos` crosses one of the lap gates of the course (ColiCourse.gates)
 * still set in `*io_gates` (bit 0x80000000 >> i for gate i), searching from the first one still set:
 * the movement must go from z >= 0 to z < 0 in the gate's frame and pass inside it (an ellipse when
 * its flags are non-zero, else a rectangle; 5 * size to each side). On a crossing the bits of that gate
 * and of all gates before it are cleared. Returns the gate, -1 when none (or without a course). */
/* @orig main_rel 0x000224F8 */
s32 coli_course_cross_gate(const Vec* pos, const Vec* prev, u32* io_gates) {
    s32 found = -1;
    s32 i;
    ColiCourseBox* gate;

    if (stage_get_course() == -1) {
        return -1;
    }
    if (g_coli_course == NULL) {
        return -1;
    }
    i = (s32)ppc_cntlzw(*io_gates);
    mathutil_mtxA_push();
    gate = &g_coli_course->gates[i];
    for (; i < g_coli_course->gate_count; i++, gate++) {
        Vec now;
        Vec before;
        Vec delta;
        Vec cross;
        f32 dz;
        f32 t;
        f32 half_w;
        f32 half_h;

        /* the bit of gate i (rlwnm: the rotation count is taken modulo 32) */
        if (!((*io_gates >> (31 - (i & 31))) & 1)) {
            continue;
        }
        mathutil_mtxA_from_translate(&gate->pos);
        if (gate->rot[2] != 0) {
            mathutil_mtxA_rotate_z(gate->rot[2]);
        }
        if (gate->rot[1] != 0) {
            mathutil_mtxA_rotate_y(gate->rot[1]);
        }
        if (gate->rot[0] != 0) {
            mathutil_mtxA_rotate_x(gate->rot[0]);
        }
        mathutil_mtxA_rigid_invert();
        mathutil_mtxA_tf_point(pos, &now);
        mathutil_mtxA_tf_point(prev, &before);
        if (!(now.z < 0.0f) || before.z < 0.0f) {
            continue;
        }
        dz = now.z - before.z;
        half_h = 0.5f * (10.0f * gate->size.y);
        t = -(now.z / dz);
        half_w = 0.5f * (10.0f * gate->size.x);
        now.y = now.y / half_h;
        before.y = before.y / half_h;
        now.x = now.x / half_w;
        before.x = before.x / half_w;
        delta.z = dz;
        cross.z = ppc_fmadds(dz, t, now.z);
        delta.x = now.x - before.x;
        delta.y = now.y - before.y;
        cross.x = ppc_fmadds(delta.x, t, now.x);
        cross.y = ppc_fmadds(delta.y, t, now.y);
        if (gate->flags != 0) {
            if (cross.x * cross.x + cross.y * cross.y <= 1.0f) {
                found = i;
                break;
            }
        } else if (-1.0f <= cross.x && cross.x <= 1.0f && -1.0f <= cross.y && cross.y <= 1.0f) {
            found = i;
            break;
        }
    }
    mathutil_mtxA_pop();
    if (found >= 0) {
        *io_gates &= coli_srw(0xFFFFFFFFu, (u32)(found + 1));
    }
    return found;
}

/* ---------------------------------------------------------------------------------------------
 * The machines: setting up the physics state of a machine. */

/* Translation column of matrix A. */
static inline void coli_mtxa_get_translation(Vec* out) {
    out->x = mathutil_scratch()->mtxa[0][3];
    out->y = mathutil_scratch()->mtxa[1][3];
    out->z = mathutil_scratch()->mtxa[2][3];
}

/* The machine helpers further down (main_rel 0x287E8-0x2C688) that only this file calls. */
static void coli_car_point_prev_contact(Car* car, CarContactPoint* point);
static void coli_car_corner_save_pos(Car* car, CarWallCorner* corner);
static s32 coli_car_ground_contact(Car* car, Vec* out_normal);
static void coli_car_pre_update(Car* car, s32* out_grounded, Vec* out_normal);
static void coli_car_apply_spin(Car* car, const Vec* spin, f32 extra_y);
static void coli_car_add_torque(Car* car, const Vec* local_point, const Vec* force);
static void coli_car_apply_gravity(Car* car);
static void coli_car_apply_drag(Car* car);
static void coli_car_update_pitch(Car* car);
static void coli_car_limit_spin(Car* car);
static void coli_car_update_body_mtx(Car* car);
static s32 coli_car_ray_hit(Car* car, Vec* pos, const Vec* from, Vec* out_normal, u32 flags, f32* out_dist);
static f32 coli_car_tube_alignment(Car* car);
static s32 coli_car_update_respawn(Car* car);
static void coli_car_add_boost_points(Car* car);
static f32 coli_car_attack_strength(Car* car, u32 other_not_player);
static void coli_car_kick_spin(Car* car);
static void coli_car_watch_car_ahead(Car* car, Car* other, f32 dist);
static void coli_car_ko_bonus(Car* car);
static void coli_car_wreck_kick(Car* car);
static void coli_car_wreck_update(Car* car);
static f32 coli_car_contact(Car* car, ColiCarContact* contact, const Vec* point);
static s32 coli_car_sweep_spheres(const Vec* a0, const Vec* a1, const Vec* b0, const Vec* b1, f32* out_t,
                                  s32* out_touching, f32 radius_a, f32 radius_b);

/* Sets up machine `car` from its parameters (CarParam of cardata.lz): the parameters, the contact
 * points (CarParam.view_and_points from CAR_PARAM_CONTACT_POINTS) and the wall collision points (from
 * CAR_PARAM_WALL_CORNERS) whose reach gives the collision radius, then puts the machine at the origin (coli_car_reset).
 */
/* @orig main_rel 0x0002277C */
void coli_car_init(Car* car, const CarParam* param) {
    s32 i;

    car->flags = 0;
    car->index = 0;
    car->machine = 0;
    strncpy(car->name, param->name, sizeof(car->name) - 1);
    car->name[sizeof(car->name) - 1] = '\0';
    coli_car_set_param(car, param);
    car->inertia_x = 52.0f * car->mass * 0.0625f;
    car->inertia_y = 45.0f * car->mass * 0.0625f;
    car->inertia_z = 52.0f * car->mass * 0.0625f;
    car->boost_level = 0.0f;
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        CarContactPoint* point = &car->contact_points[i];

        point->spring_depth = 0.0f;
        point->local_pos.x = param->view_and_points[CAR_PARAM_CONTACT_POINTS + 3 * i];
        point->local_pos.y = param->view_and_points[CAR_PARAM_CONTACT_POINTS + 1 + 3 * i];
        point->local_pos.z = param->view_and_points[CAR_PARAM_CONTACT_POINTS + 2 + 3 * i];
        point->prev_pos.x = 0.0f;
        point->prev_pos.y = 0.0f;
        point->prev_pos.z = 0.0f;
        point->flags = 0;
        point->unk_04 = 0.0f;
        point->spring_len = 1.7f;
    }
    car->coli_radius = 0.0f;
    car->half_width = 1.0f;
    for (i = 0; i < (s32)ARRAY_COUNT(car->wall_corners); i++) {
        CarWallCorner* corner = &car->wall_corners[i];
        f32 len;

        corner->local_pos.x = param->view_and_points[CAR_PARAM_WALL_CORNERS + 3 * i];
        corner->local_pos.y = param->view_and_points[CAR_PARAM_WALL_CORNERS + 1 + 3 * i];
        corner->local_pos.z = param->view_and_points[CAR_PARAM_WALL_CORNERS + 2 + 3 * i];
        corner->impulse.x = 0.0f;
        corner->impulse.y = 0.0f;
        corner->impulse.z = 0.0f;
        len = mathutil_sqrt(ppc_len2(corner->local_pos.x, corner->local_pos.y, corner->local_pos.z));
        if (car->coli_radius < len) {
            car->coli_radius = len;
        }
        if (car->half_width < fabsf(corner->local_pos.x)) {
            car->half_width = fabsf(corner->local_pos.x);
        }
    }
    car->coli_radius = car->coli_radius + 0.1f;
    car->player = -1;
    car->camera_index = -1;
    car->control_mode = 0;
    car->energy_max = 100;
    mathutil_mtxA_push();
    mathutil_mtxA_from_identity();
    coli_car_reset(car, TRUE);
    mathutil_mtxA_pop();
}

/* One frame of the drive of machine parameters `param` at full throttle without steering (the acceleration
 * graph of the machine selection, sel_static_disp.c): `*io_level` is the throttle level (Car.throttle_level),
 * `*io_speed` the speed (momentum per weight), as coli_car_drive_force and coli_car_apply_drag would change them. */
/* @orig main_rel 0x000229EC */
void coli_car_param_simulate(const CarParam* param, f32* io_level, f32* io_speed) {
    f32 accel = param->stats[CAR_PARAM_ACCELERATION];
    f32 speed = *io_speed;
    f32 level;
    f32 force;
    f32 grip;

    level = 40.0f * accel / 348.0f + *io_level;
    force = level - speed;
    grip = level / (36.0f + 40.0f * param->stats[CAR_PARAM_TOP_SPEED]);
    if (grip < 0.0f) {
        grip = 0.0f;
    }
    grip = grip * (4.0f * (accel * (0.6f + accel)));
    if (speed < 0.0f) {
        grip = grip * 5.0f;
    }
    *io_level = level - force * grip;
    if (*io_level > param->stats[CAR_PARAM_THROTTLE_DECAY]) {
        *io_level = *io_level - param->stats[CAR_PARAM_THROTTLE_DECAY];
    } else {
        *io_level = 0.0f;
    }
    if (speed < 0.0f) {
        force = force * 0.05f;
    }
    *io_speed = *io_speed + 1000.0f * force / param->stats[CAR_PARAM_WEIGHT];
    *io_speed = *io_speed - 8.0f * (*io_speed * *io_speed) / param->stats[CAR_PARAM_WEIGHT];
    if (216.0 * *io_speed < 2.0) {
        *io_speed = 0.0f;
    }
}

/* Applies the balance slider (`slider` 0..1, 0.5 neutral; towards 0 more acceleration, towards 1 more
 * top speed) to the parameters of a machine (CarParam.stats). */
/* @orig main_rel 0x00022B10 */
void coli_car_param_apply_slider(CarParam* param, f32 slider) {
    f32 s = slider - 0.5f;
    BOOL boost = TRUE;
    f32 speed_ref;
    f32 accel_ref;
    f32 speed_delta;
    f32 value;

    /* the drift factor */
    if (s > 0.0f) {
        accel_ref = 0.0f;
        speed_ref = 1.0f;
        value = param->stats[CAR_PARAM_DRIFT_FACTOR];
        if (value > 1.0f) {
            param->stats[CAR_PARAM_DRIFT_FACTOR] = value - value * s * 1.8f;
        }
    } else {
        value = param->stats[CAR_PARAM_DRIFT_FACTOR];
        speed_ref = 0.0f;
        accel_ref = 1.4f;
        if (value < 1.0f) {
            param->stats[CAR_PARAM_DRIFT_FACTOR] = value - (2.0f - value) * s * 2.0f;
        } else if (value < 1.5f) {
            param->stats[CAR_PARAM_DRIFT_FACTOR] = value - value * s * 1.2f;
        } else {
            param->stats[CAR_PARAM_DRIFT_FACTOR] = value - (1.2f - (value - 1.5f)) * (value * s);
        }
        if (param->stats[CAR_PARAM_DRIFT_FACTOR] > 2.3f) {
            param->stats[CAR_PARAM_DRIFT_FACTOR] = 2.3f;
        }
    }
    if (s < 0.0f && param->stats[CAR_PARAM_ACCELERATION] >= 0.5f && param->stats[CAR_PARAM_TOP_SPEED] <= 0.2f) {
        boost = FALSE;
    }

    /* the top speed */
    value = param->stats[CAR_PARAM_TOP_SPEED];
    speed_delta = s * fabs(speed_ref - value);
    if (s > 0.0f) {
        f32 scale = 1.0f;

        if (param->stats[CAR_PARAM_ACCELERATION] < 0.4f) {
            scale = 3.2f;
        } else if (param->stats[CAR_PARAM_ACCELERATION] >= 0.5f) {
            if (value < 0.15f) {
                scale = 0.0f;
            } else {
                scale = -0.25f;
            }
        }
        speed_delta = speed_delta * (0.16f * scale);
    } else {
        f32 factor = (value - 0.12f) / 0.08f;

        if (factor > 1.0f) {
            factor = 1.0f;
        }
        speed_delta = speed_delta * (0.45f * (0.4f + 0.2f * factor));
    }

    /* the acceleration */
    value = param->stats[CAR_PARAM_ACCELERATION];
    if (value > 0.6f && s < 0.0f) {
        param->stats[CAR_PARAM_ACCELERATION] = value + 2.0f * s * fabs(0.7f - value);
    } else {
        param->stats[CAR_PARAM_ACCELERATION] =
            param->stats[CAR_PARAM_ACCELERATION] + 0.6f * (-s * fabs(accel_ref - value));
    }
    value = param->stats[CAR_PARAM_ACCELERATION];
    if (value < 0.4f) {
        f32 scale = 1.0f;

        if (value < 0.31f) {
            scale = 1.5f;
            speed_delta = speed_delta * 1.5f;
        }
        value = param->stats[CAR_PARAM_SIDE_DRAG];
        if (value > 0.03f) {
            scale = scale * 1.5f;
        }
        if (s < 0.0f) {
            scale = scale * 2.0f;
        }
        param->stats[CAR_PARAM_SIDE_DRAG] = param->stats[CAR_PARAM_SIDE_DRAG] - fabs(value * s * scale * 0.7f);
        if (param->stats[CAR_PARAM_SIDE_DRAG] < 0.01f) {
            param->stats[CAR_PARAM_SIDE_DRAG] = 0.01f;
        }
    }
    if (param->stats[CAR_PARAM_WEIGHT] < 700.0f && param->stats[CAR_PARAM_ACCELERATION] > 0.7f) {
        param->stats[CAR_PARAM_ACCELERATION] = 0.7f;
    }
    param->stats[CAR_PARAM_TOP_SPEED] = param->stats[CAR_PARAM_TOP_SPEED] + speed_delta;
    if (s > 0.0f) {
        param->stats[CAR_PARAM_TURN_TORQUE] = param->stats[CAR_PARAM_TURN_TORQUE] * (1.0f - 0.6f * s);
    } else {
        param->stats[CAR_PARAM_TURN_TORQUE] = param->stats[CAR_PARAM_TURN_TORQUE] * (1.0f - 0.2f * s);
    }
    value = 1.0f + 0.25f * s;
    param->stats[CAR_PARAM_GRIP_LIMIT] = param->stats[CAR_PARAM_GRIP_LIMIT] * value;
    param->stats[CAR_PARAM_SLIDE_GRIP_LIMIT] = param->stats[CAR_PARAM_SLIDE_GRIP_LIMIT] * value;
    if (boost) {
        param->stats[CAR_PARAM_BOOST_STRENGTH] = param->stats[CAR_PARAM_BOOST_STRENGTH] * (1.0f + 0.1f * s);
    }
}

/* Copies the parameters of a machine (CarParam of cardata.lz) into it. */
/* @orig main_rel 0x00022E8C */
void coli_car_set_param(Car* car, const CarParam* param) {
    car->mass = param->stats[CAR_PARAM_WEIGHT];
    car->grip_limit = param->stats[CAR_PARAM_GRIP_LIMIT];
    car->slide_grip_limit = param->stats[CAR_PARAM_SLIDE_GRIP_LIMIT];
    car->turn_torque = param->stats[CAR_PARAM_TURN_TORQUE];
    car->strafe_thrust_angle = param->stats[CAR_PARAM_STRAFE_THRUST_ANGLE];
    car->steer_thrust_angle = param->stats[CAR_PARAM_STEER_THRUST_ANGLE];
    car->slide_spin_damping = param->stats[CAR_PARAM_SLIDE_SPIN_DAMPING];
    car->damage_factor = param->stats[CAR_PARAM_DAMAGE_FACTOR];
    car->side_grip_strength = param->stats[CAR_PARAM_SIDE_GRIP_STRENGTH];
    car->drift_factor = param->stats[CAR_PARAM_DRIFT_FACTOR];
    car->grip_hold_len = param->byte_params[CAR_PARAM_BYTE_GRIP_HOLD_LEN];
    car->camera_turn_follow = param->view_and_points[CAR_PARAM_CAMERA_TURN_FOLLOW];
    car->camera_up_follow = param->view_and_points[CAR_PARAM_CAMERA_UP_FOLLOW];
    car->strafe_turn_torque = param->stats[CAR_PARAM_STRAFE_TURN_TORQUE];
    car->acceleration = param->stats[CAR_PARAM_ACCELERATION];
    car->top_speed = param->stats[CAR_PARAM_TOP_SPEED];
    car->boost_strength = 0.57 * param->stats[CAR_PARAM_BOOST_STRENGTH];
    car->boost_duration = param->stats[CAR_PARAM_BOOST_DURATION];
    car->side_drag = param->stats[CAR_PARAM_SIDE_DRAG];
    car->throttle_decay = param->stats[CAR_PARAM_THROTTLE_DECAY];
    if (param->byte_params[CAR_PARAM_BYTE_FLAGS] & CAR_PARAM_BYTE_FLAG_NO_SCRAPE_CAMERA) {
        car->flags |= CAR_FLAG_NO_SCRAPE_CAMERA;
    } else {
        car->flags &= ~CAR_FLAG_NO_SCRAPE_CAMERA;
    }
    if (param->byte_params[CAR_PARAM_BYTE_FLAGS] & CAR_PARAM_BYTE_FLAG_02) {
        car->flags |= CAR_FLAG_80000000;
    } else {
        car->flags &= ~CAR_FLAG_80000000;
    }
}

/* Puts machine `car` at rest at matrix A (its position and orientation): clears its motion, its
 * controls and its state (`full`: also the flags and records kept over a retry), and its course
 * collision records. */
/* @orig main_rel 0x00022F90 */
void coli_car_reset(Car* car, BOOL full) {
    static const Quaternion identity = {0.0f, 0.0f, 0.0f, 1.0f};
    s32 i;

    /* clear the machine's motion and push fields */
    car->momentum.x = 0.0f;
    car->momentum.y = 0.0f;
    car->momentum.z = 0.0f;
    car->steer_frame_momentum.x = 0.0f;
    car->steer_frame_momentum.y = 0.0f;
    car->steer_frame_momentum.z = 0.0f;
    car->local_momentum_x = 0.0f;
    car->local_momentum_y = 0.0f;
    car->local_momentum_z = 0.0f;
    car->angular_momentum.x = 0.0f;
    car->angular_momentum.y = 0.0f;
    car->angular_momentum.z = 0.0f;
    car->wall_push.x = 0.0f;
    car->wall_push.y = 0.0f;
    car->wall_push.z = 0.0f;
    car->wall_push_min.x = 0.0f;
    car->wall_push_min.y = 0.0f;
    car->wall_push_min.z = 0.0f;
    car->wall_push_max.x = 0.0f;
    car->wall_push_max.y = 0.0f;
    car->wall_push_max.z = 0.0f;
    car->unk_0E0.x = 0.0f;
    car->unk_0E0.y = 0.0f;
    car->unk_0E0.z = 0.0f;
    car->wreck_turn.x = 0.0f;
    car->wreck_turn.y = 0.0f;
    car->wreck_turn.z = 0.0f;
    car->wreck_spin.x = 0.0f;
    car->wreck_spin.y = 0.0f;
    car->wreck_spin.z = 0.0f;
    /* ground_up = matrix A's y axis; the position records at its translation, ground_point 0.1 below it
     * along that axis. */
    mathutil_mtxA_tf_vec_xyz(&car->ground_up, 0.0f, 1.0f, 0.0f);
    coli_mtxa_get_translation(&car->pos);
    coli_mtxa_get_translation(&car->prev_pos);
    coli_mtxa_get_translation(&car->car_hit_sweep_start);
    mathutil_mtxA_push();
    mathutil_mtxA_translate_xyz(0.0f, -0.1f, 0.0f);
    coli_mtxa_get_translation(&car->ground_point);
    mathutil_mtxA_pop();
    coli_mtxa_get_translation(&car->frame_start_pos);

    /* clear controls and ground search state */
    car->input_steer = 0.0f;
    car->prev_input_steer = 0.0f;
    car->drag = 0.0f;
    car->input_accel = 0.0f;
    car->input_brake = 0.0f;
    car->input_strafe = 0.0f;
    car->input_pitch = 0.0f;
    car->ground_proximity = 0.0f;
    car->ground_node = 0;
    car->ground_node_t = 0.0f;
    car->local_push_x = 0.0f;
    car->camera_course_lock = 0;
    car->local_push_z = 0.0f;
    /* restore energy to full */
    car->energy = (f32)car->energy_max;
    car->boost_burn_timer[0] = 0;
    /* clear the driving and attack state */
    car->air_pitch = 0.0f;
    car->boost_timer = 0;
    car->strafe_bank_sum = 0.0f;
    car->strafe_bank = 0.0f;
    car->drive_frames = 0;
    car->speed = 0.0f;
    car->start_boost_charge = 0.0f;
    car->control_mode = 0;
    car->boost_lift = 0.0f;
    car->grip_hold_timer = 0;
    car->air_frames = 0;
    car->spin_attack_turn = 0;
    car->spin_attack_step = 0;
    car->spin_attack_dir = 0;
    car->unk_208 = 200.0f;
    car->last_damage = 0.0f;
    car->frames_since_reset = 0;
    car->side_attack_timer = 0;
    car->brake_frames = 0;
    car->attack_kos = 0;
    car->race_score = 0;
    car->respawn_timer = 0;
    car->wall_bounce_timer = 0;
    car->flags3 = 0;
    car->ground_seg_flags = 0;
    car->ground_hit_flags = 0;
    car->dash_boost_count = 0;
    car->ahead_lock_timer = 0;
    car->ahead_index = 0xFF;
    car->unk_4C4 = 0;
    car->wreck_kick_frames = 0;
    car->side_grip_force = 0.0f;
    car->retire_noted = 0;
    car->boost_lock_timer = 0;
    car->car_hit_grace_timer = 0;
    car->fallen_frames = 0;
    car->strafe_tap = 0;
    /* clear the course-search and respawn state */
    car->ground_zone_flags = 0;
    car->ground_branch = 4;
    car->respawn_t_step = 0.0f;
    car->respawn_t = 0.0f;
    car->body_yaw_target = 0.0f;
    car->body_yaw = 0.0f;
    car->bob_level = 0.0f;
    car->wreck_frames = 0;
    car->boost_burn_factor = 1.0f;
    car->unk_591 = 0;
    car->ko_frames = 0;
    car->no_damage_timer = 0;
    car->no_probe_hold = 0;
    /* reset the hit radius and body rotation */
    car->car_hit_radius = 2.0f;
    car->body_rotation = identity;
    car->car_hit_skip_mask = 0xFFFFFFFFu;
    car->respawn_no_hit_timer = 0;

    /* the orientation without the translation */
    /* build the orientation matrices and the respawn matrix */
    mathutil_mtxA_push();
    mathutil_scratch()->mtxa[0][3] = 0.0f;
    mathutil_scratch()->mtxa[1][3] = 0.0f;
    mathutil_scratch()->mtxa[2][3] = 0.0f;
    mathutil_mtxA_to_mtx(car->orientation);
    mathutil_mtxA_to_mtx(car->prev_orientation);
    coli_car_update_view_orientation(car);
    mathutil_mtxA_sq_to_mtx(car->respawn_from_mtx);
    car->respawn_from_mtx[0][3] = car->pos.x;
    car->respawn_from_mtx[1][3] = car->pos.y;
    car->respawn_from_mtx[2][3] = car->pos.z;
    mathutil_mtx_copy(car->respawn_from_mtx, car->respawn_to_mtx);
    mathutil_mtxA_pop();

    /* the transform of the machine (the custom machines sit 0.5 higher) */
    mathutil_mtxA_push();
    if (car->machine > 40) {
        mathutil_mtxA_translate_xyz(0.0f, 0.5f, 0.0f);
    }
    mathutil_mtxA_to_mtx(car->body_mtx);
    mathutil_mtxA_to_mtx(car->respawn_from_body_mtx);
    mathutil_mtxA_pop();

    /* Reset the throttle and boost display state and the effect point. */
    car->throttle_level = 0.0f;
    car->boost_level = 0.0f;
    car->throttle_fade_frame = 0;
    car->throttle_fade_len = 0;
    car->effect_point.x = 0.0f;
    car->effect_point.y = 0.0f;
    car->effect_point.z = 0.0f;
    /* The flags kept: NON_RACER, CPU, NOT_PLAYER, NO_SCRAPE_CAMERA (without `full` also FINISHED, and of
     * flags2 only USED_PIT); `full` also clears the race counts. */
    if (full) {
        car->flags &= CAR_FLAG_NON_RACER | CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER | CAR_FLAG_NO_SCRAPE_CAMERA;
        car->respawn_count = 0;
        car->max_speed = 0.0f;
        car->ko_count = 0;
        car->wall_hits = 0;
        car->boost_count = 0;
    } else {
        car->flags &=
            CAR_FLAG_NON_RACER | CAR_FLAG_CPU | CAR_FLAG_FINISHED | CAR_FLAG_NOT_PLAYER | CAR_FLAG_NO_SCRAPE_CAMERA;
        car->flags2 &= CAR_FLAG2_USED_PIT;
    }
    car->flags2 &=
        ~(CAR_FLAG2_WALL_DAMAGE | CAR_FLAG2_WRECK_EXPLODE | CAR_FLAG2_WRECK | CAR_FLAG2_WRECK_BODY | CAR_FLAG2_FALLEN);

    /* the contact and wall collision points where the machine is now */
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        CarContactPoint* point = &car->contact_points[i];
        CarWallCorner* corner = &car->wall_corners[i];

        point->flags = 0;
        point->spring_depth = 0.0f;
        point->spring_force = 0.0f;
        mathutil_mtxA_tf_point(&point->local_pos, &point->prev_pos);
        mathutil_mtxA_tf_point(&point->local_pos, &point->pos);
        point->force.x = 0.0f;
        point->force.y = 0.0f;
        point->force.z = 0.0f;
        mathutil_mtxA_tf_vec_xyz(&point->normal, 0.0f, 1.0f, 0.0f);
        mathutil_mtxA_tf_vec_xyz(&point->spring_dir, 0.0f, 1.0f, 0.0f);
        mathutil_mtxA_tf_point_xyz(&corner->sweep_start, 0.0f, 0.1f, 0.0f);
        mathutil_mtxA_tf_point(&corner->local_pos, &corner->pos);
        corner->impulse.x = 0.0f;
        corner->impulse.y = 0.0f;
        corner->impulse.z = 0.0f;
    }
    for (i = 0; i < (s32)ARRAY_COUNT(car->track_queries); i++) {
        coli_car_query_init(car->track_queries[i]);
    }
    /* Clear the curve cache and reset the course record. */
    coli_car_cache_clear(car->curve_cache);
    coli_car_course_reset(car->course, full);
}

/* Places machine `car` at matrix A (coli_car_reset), moving forwards at `speed` (km/h; 0: at rest),
 * and updates where it is on the course. */
/* @orig main_rel 0x00023500 */
void coli_car_place(Car* car, f32 speed) {
    f32 momentum = speed / 216.0 * car->mass;

    coli_car_reset(car, TRUE);
    if (0.0f != speed) {
        mathutil_mtxA_tf_vec_xyz(&car->momentum, 0.0f, 0.0f, -momentum);
        car->throttle_level = speed / 200.0f;
        car->flags |= CAR_FLAG_STARTED;
        car->input_accel = 1.0f;
        car->drive_frames = 90;
    }
    car_course_update_simple(car, 1);
}

/* Points the track query of `rec` at its two information records and clears them. */
/* @orig main_rel 0x000235C8 */
void coli_car_query_init(CarTrackQuery* rec) {
    if (rec != NULL) {
        memset(rec, 0, sizeof(*rec));
        rec->query.info = &rec->infos[0];
        rec->query.prev = &rec->infos[1];
    }
}

/* Clears the curve key cache of a machine's track searches. */
/* @orig main_rel 0x00023610 */
void coli_car_cache_clear(CarCurveCache* cache) {
    if (cache != NULL) {
        memset(cache, 0, sizeof(*cache));
    }
}

/* Resets where a machine is on the course (`full`: also the laps, times and race progress; otherwise
 * only the fields up to unk_116) and makes car_course_update search its track node anew when `full`. */
/* @orig main_rel 0x00023640 */
void coli_car_course_reset(CarCourse* course, BOOL full) {
    if (course != NULL) {
        if (full) {
            memset(course, 0, sizeof(*course));
            course->line_crossings = -1;
            course->gates_left = 0xFFFFFFFFu;
        } else {
            memset(course, 0, offsetof(CarCourse, best_lap));
        }
        course->research = full;
        course->track_node = course->nodes;
        course->track_t = course->node_t;
        course->containing_nodes[0] = -1;
        course->nodes[0] = -1;
        course->alt_nodes[0] = -1;
    }
}

/* The physics of machine `car` for one frame (car_calc_event): its contact with the course, the
 * steering, the drive and the collisions, then its new position and orientation. */
/* @orig main_rel 0x000236CC */
void coli_car_update(Car* car) {
    s32 grounded;
    Vec normal;
    Vec prev_momentum;
    f32 torque;
    f32 spin;
    f32 inv_mass;
    s32 i;

    if (coli_car_update_respawn(car) != 0) {
        car->flags2 &= ~CAR_FLAG2_PHYSICS_RAN;
        return;
    }
    car->flags2 |= CAR_FLAG2_PHYSICS_RAN;
    coli_car_pre_update(car, &grounded, &normal);
    if (coli_car_probe_ground(car) != 0 && grounded != 0) {
        car->ground_up = normal;
    }
    prev_momentum = car->momentum;
    torque = coli_car_steer_torque(car);
    coli_car_update_slide_flags(car);
    spin = car->angular_momentum_y;
    if (car->drive_frames != 0) {
        for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
            coli_car_point_grip(car, &car->contact_points[i], spin);
        }
    }
    if (car->flags & CAR_FLAG_AIRBORNE_LONG) {
        car->side_grip_force = car->side_grip_force * 0.02f;
    }
    if (fabs(car->input_strafe) > 0.01f) {
        car->side_grip_force = car->side_grip_force * 0.04f;
    }
    coli_car_apply_drive(car, &prev_momentum, torque);
    coli_car_limit_spin(car);
    mathutil_mtxA_from_mtx(car->orientation);
    coli_car_update_pitch(car);
    coli_car_apply_gravity(car);
    coli_car_apply_drag(car);

    /* move */
    inv_mass = 1.0f / car->mass;
    car->pos.x = ppc_fmadds(car->momentum.x, inv_mass, car->pos.x); /* ps_madds0 */
    car->pos.y = ppc_fmadds(car->momentum.y, inv_mass, car->pos.y);
    car->pos.z = ppc_fmadds(car->momentum.z, inv_mass, car->pos.z); /* fmadds */
    coli_car_hit_mines(car);
    mathutil_scratch()->mtxa[0][3] = car->pos.x;
    mathutil_scratch()->mtxa[1][3] = car->pos.y;
    mathutil_scratch()->mtxa[2][3] = car->pos.z;
    coli_car_apply_spin(car, &car->angular_momentum, 0.0f);
    mathutil_scratch()->mtxa[0][3] = 0.0f;
    mathutil_scratch()->mtxa[1][3] = 0.0f;
    mathutil_scratch()->mtxa[2][3] = 0.0f;
    mathutil_mtxA_to_mtx(car->orientation);

    if (car->flags & CAR_FLAG_ACCEL_PRESSED) {
        car->flags |= CAR_FLAG_BURNER_FLASH;
    }
    if (car->flags & CAR_FLAG_HELD) {
        car->flags &= ~(CAR_FLAG_BURNER_FLASH_LONG | CAR_FLAG_BURNER_FLASH);
    }
    if (car->flags & CAR_FLAG_STARTED) {
        u8 timer = car->drive_frames;

        if (timer < 30) {
            if (timer % 6 == 0) {
                coli_car_kick_spin(car);
            }
        } else if (timer < 90) {
            car->angular_momentum.x = 0.0f;
            car->angular_momentum.y = 0.0f;
            car->angular_momentum.z = 0.0f;
        }
    }
    if (car->wall_bounce_timer != 0) {
        car->wall_bounce_timer--;
    }
    car->flags &=
        ~(CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_PUSH | CAR_FLAG_WALL_HIT | CAR_FLAG_ACCEL_PRESSED | CAR_FLAG_BRAKE);
    car->unk_208 = 200.0f;
    coli_car_move_ground_point(car);
}

/* car.c's constants (main_rel .rodata 0x3508) for the machine ids 0 and 1 (other machines use 1.0): [0] the
 * scale of the model of a generic machine (coli_car_update_body_mtx), [1] the scale of the collision
 * radius (coli_car_collide_cars). */
static const f32 s_machine_scale[2][2] = {{3.0f, 2.0f}, {2.0f, 1.5f}};

/* Machines a and b against each other (car_update_event, every pair): when their swept spheres
 * (radius Car.car_hit_radius, from the position of the previous frame at most 3000 km/h away) touch, they
 * are pushed apart, exchange momentum along the contact normal (stronger for attacks, the spin and
 * side attacks, weaker for the story vehicles), lose throttle, take damage (main_rel 0x24F10) and
 * shake the controllers. Returns TRUE on a collision. */
/* @orig main_rel 0x000239C4 */
s32 coli_car_collide_cars(Car* a, Car* b) {
    f32 radius_a;
    f32 radius_b;
    f32 mass_a;
    f32 mass_b;
    f32 dist;
    f32 t;
    s32 touching;
    BOOL respond;
    Vec from_a;
    Vec from_b;
    Vec mom_a;
    Vec mom_b;
    Vec at_a;
    Vec at_b;
    Vec normal;
    Vec mid;
    Vec contact_normal;
    Vec impulse_a;
    Vec impulse_b;
    Vec add;
    Vec tmp;
    Vec local;
    ColiCarContact contact_a;
    ColiCarContact contact_b;
    f32 v_a;
    f32 v_b;
    f32 exchange;
    f32 share_a;
    f32 share_b;
    f32 hard_a;
    f32 hard_b;
    f32 scale_a;
    f32 scale_b;
    f32 damage_a;
    f32 damage_b;
    f32 len;
    f32 depth_a;
    f32 depth_b;
    BOOL both_cpu;
    BOOL hurt_a;
    BOOL hurt_b;
    BOOL broke_a;
    BOOL broke_b;

    if ((a->flags2 | b->flags2) & CAR_FLAG2_FALLEN) {
        return FALSE;
    }
    if (a->flags & CAR_FLAG_NON_RACER) {
        f32 k = (a->machine >= 2) ? 1.0f : s_machine_scale[a->machine][1];

        radius_a = 0.8f * (a->car_hit_radius * k);
        mass_a = a->mass;
    } else {
        radius_a = a->car_hit_radius;
        mass_a = a->mass;
    }
    if (b->flags & CAR_FLAG_NON_RACER) {
        f32 k = (b->machine >= 2) ? 1.0f : s_machine_scale[b->machine][1];

        radius_b = 0.8f * (b->car_hit_radius * k);
        mass_b = b->mass;
    } else {
        radius_b = b->car_hit_radius;
        mass_b = b->mass;
    }
    dist = mathutil_sqrt(ppc_len2(a->pos.x - b->pos.x, a->pos.y - b->pos.y, a->pos.z - b->pos.z));
    if (dist > a->speed / 216.0 + b->speed / 216.0 + radius_a + radius_b) {
        a->car_hit_skip_mask &= ~(0x80000000u >> b->index);
        b->car_hit_skip_mask &= ~(0x80000000u >> a->index);
        return FALSE;
    }
    coli_car_watch_car_ahead(a, b, dist);
    coli_car_watch_car_ahead(b, a, dist);

    /* where each machine came from (at most 3000 km/h away) and its momentum */
    if (mathutil_sqrt(ppc_len2(a->car_hit_sweep_start.x - a->pos.x, a->car_hit_sweep_start.y - a->pos.y,
                               a->car_hit_sweep_start.z - a->pos.z)) > 3000.0 / 216.0) {
        from_a.x = a->pos.x - a->car_hit_sweep_start.x;
        from_a.y = a->pos.y - a->car_hit_sweep_start.y;
        from_a.z = a->pos.z - a->car_hit_sweep_start.z;
        mathutil_vec_set_len(&from_a, &from_a, 13.888889f);
        from_a.x = a->pos.x + from_a.x;
        from_a.y = a->pos.y + from_a.y;
        from_a.z = a->pos.z + from_a.z;
        mathutil_vec_set_len(&a->momentum, &mom_a, 3000.0 / 216.0 * mass_a);
    } else {
        from_a = a->car_hit_sweep_start;
        mom_a = a->momentum;
    }
    if (mathutil_sqrt(ppc_len2(b->car_hit_sweep_start.x - b->pos.x, b->car_hit_sweep_start.y - b->pos.y,
                               b->car_hit_sweep_start.z - b->pos.z)) > 3000.0 / 216.0) {
        from_b.x = b->pos.x - b->car_hit_sweep_start.x;
        from_b.y = b->pos.y - b->car_hit_sweep_start.y;
        from_b.z = b->pos.z - b->car_hit_sweep_start.z;
        mathutil_vec_set_len(&from_b, &from_b, 13.888889f);
        from_b.x = b->pos.x + from_b.x;
        from_b.y = b->pos.y + from_b.y;
        from_b.z = b->pos.z + from_b.z;
        mathutil_vec_set_len(&b->momentum, &mom_b, 3000.0 / 216.0 * mass_b);
    } else {
        from_b = b->car_hit_sweep_start;
        mom_b = b->momentum;
    }

    /* the swept spheres */
    if (coli_car_sweep_spheres(&from_a, &a->pos, &from_b, &b->pos, &t, &touching, radius_a, radius_b) == 0) {
        if (touching == 0) {
            a->car_hit_skip_mask &= ~(0x80000000u >> b->index);
            b->car_hit_skip_mask &= ~(0x80000000u >> a->index);
        }
        return FALSE;
    }
    radius_a = radius_a + radius_b;
    t = 1.0f - t;
    mathutil_vec_lerp(t, &from_a, &a->pos, &at_a);
    mathutil_vec_lerp(t, &from_b, &b->pos, &at_b);
    dist = mathutil_sqrt(ppc_len2(at_a.x - at_b.x, at_a.y - at_b.y, at_a.z - at_b.z));
    respond = FALSE;
    if (dist < radius_a && dist > FLT_EPSILON) {
        respond = TRUE;
    }
    if (respond) {
        /* no response while one of them skips the other (Car.car_hit_skip_mask, until they are apart) */
        if ((a->car_hit_skip_mask & (0x80000000u >> b->index)) || (b->car_hit_skip_mask & (0x80000000u >> a->index))) {
            respond = FALSE;
        }
    } else {
        a->car_hit_skip_mask &= ~(0x80000000u >> b->index);
        b->car_hit_skip_mask &= ~(0x80000000u >> a->index);
    }
    if (!respond) {
        return FALSE;
    }

    /* push them apart */
    normal.x = at_b.x - at_a.x;
    normal.y = at_b.y - at_a.y;
    normal.z = at_b.z - at_a.z;
    mathutil_vec_normalize_len(&normal);
    {
        f32 half = 0.5f * (0.01f + radius_a - dist);
        f32 neg = -half;

        a->pos.x = ppc_fmadds(normal.x, neg, at_a.x);
        a->pos.y = ppc_fmadds(normal.y, neg, at_a.y);
        a->pos.z = ppc_fmadds(normal.z, neg, at_a.z);
        b->pos.x = ppc_fmadds(normal.x, half, at_b.x);
        b->pos.y = ppc_fmadds(normal.y, half, at_b.y);
        b->pos.z = ppc_fmadds(normal.z, half, at_b.z);
    }
    mid.x = (a->pos.x + b->pos.x) * 0.5f;
    mid.y = (a->pos.y + b->pos.y) * 0.5f;
    mid.z = (a->pos.z + b->pos.z) * 0.5f;
    depth_a = coli_car_contact(a, &contact_a, &mid);
    depth_b = coli_car_contact(b, &contact_b, &mid);
    if (depth_a > depth_b) {
        contact_normal = contact_a.normal;
    } else {
        contact_normal.x = -contact_b.normal.x;
        contact_normal.y = -contact_b.normal.y;
        contact_normal.z = -contact_b.normal.z;
    }

    /* the speeds along the contact normal */
    len = mathutil_sqrt(ppc_len2(mom_a.x, mom_a.y, mom_a.z));
    if (len > FLT_EPSILON) {
        v_a = len * (mathutil_vec_dot_normalized(&contact_normal, &mom_a) / mass_a);
    } else {
        v_a = 0.0f;
    }
    len = mathutil_sqrt(ppc_len2(mom_b.x, mom_b.y, mom_b.z));
    if (len > FLT_EPSILON) {
        v_b = len * (mathutil_vec_dot_normalized(&contact_normal, &mom_b) / mass_b);
    } else {
        v_b = 0.0f;
    }
    exchange = 2.0f * (v_a - v_b) / (mass_a + mass_b);
    a->throttle_level = a->throttle_level + 800.0f * (contact_a.front_back_z * exchange);
    b->throttle_level = b->throttle_level + 800.0f * (contact_b.front_back_z * exchange);
    if (a->throttle_level < 0.0f) {
        a->throttle_level = 0.0f;
    }
    if (b->throttle_level < 0.0f) {
        b->throttle_level = 0.0f;
    }
    share_a = mass_a * exchange;
    share_b = -mass_b * exchange;
    hard_a = coli_car_attack_strength(a, b->flags & CAR_FLAG_NOT_PLAYER);
    hard_b = coli_car_attack_strength(b, a->flags & CAR_FLAG_NOT_PLAYER);
    if (a->flags & CAR_FLAG_NO_INPUT) {
        hard_a = hard_a * 1.5f;
        hard_b = hard_b * 1.2f;
    }
    if (b->flags & CAR_FLAG_NO_INPUT) {
        hard_b = hard_b * 1.5f;
        hard_a = hard_a * 1.2f;
    }

    /* the impulses along the normal, mostly without their part along each machine's up vector */
    scale_a = hard_b * (share_b * mass_a);
    scale_b = hard_a * (share_a * mass_b);
    impulse_a.x = normal.x * scale_a;
    impulse_a.y = normal.y * scale_a;
    impulse_a.z = normal.z * scale_a;
    impulse_b.x = normal.x * scale_b;
    impulse_b.y = normal.y * scale_b;
    impulse_b.z = normal.z * scale_b;
    tmp.x = 0.95f * (impulse_a.x * a->ground_up.x);
    tmp.y = 0.95f * (impulse_a.y * a->ground_up.y);
    tmp.z = 0.95f * (impulse_a.z * a->ground_up.z);
    impulse_a.z = impulse_a.z - tmp.z;
    impulse_a.x = impulse_a.x - tmp.x;
    impulse_a.y = impulse_a.y - tmp.y;
    tmp.x = 0.95f * (impulse_b.x * b->ground_up.x);
    tmp.y = 0.95f * (impulse_b.y * b->ground_up.y);
    tmp.z = 0.95f * (impulse_b.z * b->ground_up.z);
    impulse_b.z = impulse_b.z - tmp.z;
    impulse_b.x = impulse_b.x - tmp.x;
    impulse_b.y = impulse_b.y - tmp.y;
    a->last_hit_push = impulse_a;
    b->last_hit_push = impulse_b;
    if ((a->flags | b->flags) & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK)) {
        scale_b = 1.5f;
        scale_a = scale_b;
    } else {
        scale_b = 2.2f;
        scale_a = scale_b;
    }
    if (a->flags & CAR_FLAG_NON_RACER) {
        scale_a = 1.0f;
    }
    if (b->flags & CAR_FLAG_NON_RACER) {
        scale_b = 1.0f;
    }
    add.x = impulse_a.x * scale_a;
    add.y = impulse_a.y * scale_a;
    add.z = impulse_a.z * scale_a;
    if (mathutil_sqrt(ppc_len2(a->momentum.x, a->momentum.y, a->momentum.z)) >
            0.1f &&
        mathutil_sqrt(ppc_len2(impulse_a.x, impulse_a.y, impulse_a.z)) > 0.1f) {
        f32 k = mathutil_vec_dot_normalized(&a->momentum, &impulse_a);

        if (k > 0.0f) {
            k = 0.0f;
        }
        k = 1.0f + 0.7f * k;
        add.x = add.x * k;
        add.y = add.y * k;
        add.z = add.z * k;
    }
    a->momentum.x = add.x + mom_a.x;
    a->momentum.y = add.y + mom_a.y;
    a->momentum.z = add.z + mom_a.z;
    add.x = impulse_b.x * scale_b;
    add.y = impulse_b.y * scale_b;
    add.z = impulse_b.z * scale_b;
    if (mathutil_sqrt(ppc_len2(b->momentum.x, b->momentum.y, b->momentum.z)) >
            0.1f &&
        mathutil_sqrt(ppc_len2(impulse_b.x, impulse_b.y, impulse_b.z)) > 0.1f) {
        f32 k = mathutil_vec_dot_normalized(&b->momentum, &impulse_b);

        if (k > 0.0f) {
            k = 0.0f;
        }
        k = 1.0f + 0.7f * k;
        add.x = add.x * k;
        add.y = add.y * k;
        add.z = add.z * k;
    }
    b->momentum.x = add.x + mom_b.x;
    b->momentum.y = add.y + mom_b.y;
    b->momentum.z = add.z + mom_b.z;

    /* the damage: an attacking player's machine takes none from a computer machine it attacks */
    mathutil_mtxA_push();
    broke_a = FALSE;
    broke_b = FALSE;
    both_cpu = (a->flags & CAR_FLAG_NOT_PLAYER) && (b->flags & CAR_FLAG_NOT_PLAYER);
    hurt_b = TRUE;
    hurt_a = TRUE;
    if (!(a->flags & CAR_FLAG_NOT_PLAYER)) {
        if ((b->flags & CAR_FLAG_NOT_PLAYER) && (a->flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK)) &&
            !(b->flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK))) {
            hurt_a = FALSE;
        }
    } else if (!(b->flags & CAR_FLAG_NOT_PLAYER) && (b->flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK)) &&
               !(a->flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK))) {
        hurt_b = FALSE;
    }
    mathutil_mtxA_from_mtx(a->orientation);
    tmp.x = normal.x * -0.5f;
    tmp.y = normal.y * -0.5f;
    tmp.z = normal.z * -0.5f;
    /* the result is not used */
    mathutil_mtxA_rigid_inv_tf_vec(&tmp, &tmp);
    mathutil_mtxA_rigid_inv_tf_vec(&impulse_a, &local);
    a->local_push_x = a->local_push_x + local.x;
    a->local_push_z = a->local_push_z + local.z;
    damage_a =
        hard_b *
        (0.002f * mathutil_sqrt(ppc_len2(impulse_a.x, impulse_a.y, impulse_a.z))) /
        hard_a;
    if (both_cpu) {
        damage_a = damage_a * 0.001f;
    }
    if (b->flags & CAR_FLAG_NO_INPUT) {
        damage_a = damage_a * 0.3f;
    }
    if (hurt_a && a->car_hit_grace_timer == 0) {
        if (coli_car_damage(a, damage_a) != 0) {
            broke_a = TRUE;
        }
    }
    rumble_request_car(a->player, 4, 12);
    mathutil_mtxA_from_mtx(b->orientation);
    tmp.x = normal.x * 0.5f;
    tmp.y = normal.y * 0.5f;
    tmp.z = normal.z * 0.5f;
    /* the result is not used */
    mathutil_mtxA_rigid_inv_tf_vec(&tmp, &tmp);
    mathutil_mtxA_rigid_inv_tf_vec(&impulse_b, &local);
    b->local_push_x = b->local_push_x + local.x;
    b->local_push_z = b->local_push_z + local.z;
    damage_b =
        hard_a *
        (0.002f * mathutil_sqrt(ppc_len2(impulse_b.x, impulse_b.y, impulse_b.z))) /
        hard_b;
    if (both_cpu) {
        damage_b = damage_b * 0.001f;
    }
    if (a->flags & CAR_FLAG_NO_INPUT) {
        damage_b = damage_b * 0.3f;
    }
    if (hurt_b && b->car_hit_grace_timer == 0) {
        if (coli_car_damage(b, damage_b) != 0) {
            broke_b = TRUE;
        }
    }
    if (broke_a) {
        coli_car_ko_bonus(b);
        if (b->camera_index != -1 && !(b->flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
            sound_se_play(0xA9092100);
        }
    }
    if (broke_b) {
        coli_car_ko_bonus(a);
        if (a->camera_index != -1 && !(a->flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
            sound_se_play(0xA9092100);
        }
    }
    rumble_request_car(b->player, 4, 12);
    if (damage_a + damage_b > 0.4) {
        rumble_request_car(a->player, 2, 9);
        rumble_request_car(b->player, 2, 9);
    } else if (damage_a + damage_b > 0.1) {
        rumble_request_car(a->player, 3, 9);
        rumble_request_car(b->player, 3, 9);
    }
    if (a->flags & CAR_FLAG_NO_INPUT) {
        a->energy = 0.0f;
    }
    if (b->flags & CAR_FLAG_NO_INPUT) {
        b->energy = 0.0f;
    }
    mathutil_mtxA_pop();
    a->flags |= CAR_FLAG_CAR_HIT | CAR_FLAG_STARTED;
    b->flags |= CAR_FLAG_CAR_HIT | CAR_FLAG_STARTED;
    return TRUE;
}

/* Whether machine `car` is to be put back on the course (coli_car_post_update then starts Car.respawn_timer):
 * off the course with CAR_FLAG_RESTORE or CAR_FLAG_FINISHED; out of energy (CAR_FLAG_NO_INPUT) with
 * CAR_FLAG_RESTORE when it was hit (CAR_FLAG_CAR_HIT, CAR_FLAG_WALL_HIT, CAR_FLAG_FINISHED) or `always`; in the
 * frame it fell (CAR_FLAG_JUST_FELL) with CAR_FLAG_RESTORE; never with CAR_FLAG_RACE_OVER. Plays the fall / out of
 * energy sound once for a player's machine (not in some story and race modes). */
/* @orig main_rel 0x000248C0 */
s32 coli_car_should_respawn(Car* car, BOOL always) {
    s32 respawn = FALSE;
    u32 flags = car->flags;

    if (flags & CAR_FLAG_OFF_COURSE) {
        if (flags & CAR_FLAG_RESTORE) {
            respawn = TRUE;
        } else if (flags & CAR_FLAG_FINISHED) {
            respawn = TRUE;
        }
        if (!(flags & CAR_FLAG_FINISHED) && car->retire_noted == 0) {
            if (!(g_game_mode == MD_STORY && g_race_mode.kind == 5) && g_race_mode.kind != 6 &&
                car->camera_index != -1 && !(flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
                sound_se_play(0xA9072100);
            }
            car->retire_noted = 1;
        }
    } else {
        u32 no_energy = flags & CAR_FLAG_NO_INPUT;

        if (no_energy && car->retire_noted == 0 && !(flags & CAR_FLAG_FINISHED)) {
            if (car->camera_index != -1 && !(flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
                sound_se_play(0xA9072200);
            }
            car->retire_noted = 1;
        }
        flags = car->flags;
        if ((flags & CAR_FLAG_RESTORE) && no_energy &&
            ((flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_HIT | CAR_FLAG_FINISHED)) || always)) {
            respawn = TRUE;
        }
    }
    flags = car->flags;
    if ((flags & CAR_FLAG_JUST_FELL) && (flags & CAR_FLAG_RESTORE)) {
        respawn = TRUE;
    }
    if (flags & CAR_FLAG_RACE_OVER) {
        respawn = FALSE;
    }
    return respawn;
}

/* After the collisions of all machines (car_update_event): the contact and wall points follow the
 * machine, a machine below the course is put back (main_rel 0x25004), the speed (km/h) and the top
 * speed, the retirement (Car.respawn_timer frames, 180 or 270) and the slowing down of a stopped computer
 * machine. */
/* @orig main_rel 0x00024A4C */
void coli_car_post_update(Car* car) {
    /* port: the console tests a register that is only set when CAR_FLAG3_DAMAGE is; otherwise it holds
     * the caller's (car_update_event's) loop offset, which is not zero there, so it is TRUE either way */
    BOOL boosted = TRUE;
    s32 i;

    if (!(car->flags2 & CAR_FLAG2_PHYSICS_RAN)) {
        return;
    }
    mathutil_mtxA_from_mtx(car->orientation);
    mathutil_scratch()->mtxa[0][3] = car->pos.x;
    mathutil_scratch()->mtxa[1][3] = car->pos.y;
    mathutil_scratch()->mtxa[2][3] = car->pos.z;
    if (car->wreck_kick_frames != 0) {
        coli_car_wreck_update(car);
    }
    if (car->flags3 & CAR_FLAG3_DAMAGE) {
        coli_car_damage(car, 1.0f / 3.0f);
        boosted = TRUE;
        if ((car->flags2 & CAR_FLAG2_WALL_DAMAGE) && (car->flags & CAR_FLAG_NO_INPUT)) {
            coli_car_fall_off(car);
        }
    }
    mathutil_mtxA_from_mtx(car->orientation);
    mathutil_scratch()->mtxa[0][3] = car->pos.x;
    mathutil_scratch()->mtxa[1][3] = car->pos.y;
    mathutil_scratch()->mtxa[2][3] = car->pos.z;
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        CarContactPoint* point = &car->contact_points[i];
        CarWallCorner* corner = &car->wall_corners[i];

        point->prev_pos = point->pos;
        mathutil_mtxA_tf_point_xyz(&point->pos, point->local_pos.x,
                                   point->local_pos.y + point->spring_depth - point->spring_len, point->local_pos.z);
        corner->sweep_start = corner->pos;
        mathutil_mtxA_tf_point(&corner->local_pos, &corner->pos);
    }

    /* fell below the course */
    if (!(car->flags2 & CAR_FLAG2_FALLEN)) {
        if (car->pos.y < -5000.0f || g_coli_course->fall_base_y[0] - 900.0f > car->pos.y) {
            coli_car_fall_off(car);
        }
    }
    if (car->pos.y < -10000.0f) {
        car->pos.y = -10000.0f;
        car->momentum.x = 0.0f;
        car->momentum.y = 0.0f;
        car->momentum.z = 0.0f;
    }
    coli_car_update_body_mtx(car);

    /* the speed */
    if (car->flags & CAR_FLAG_HELD) {
        car->speed = 0.0f;
    } else {
        car->speed = 216.0 * (mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass);
        if (car->speed > car->max_speed) {
            f32 speed = car->speed;

            if ((speed < 80.0f + car->max_speed || speed < 1700.0f) &&
                !(car->flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_PUSH | CAR_FLAG_WALL_HIT))) {
                car->max_speed = speed;
            }
        }
    }

    if (coli_car_should_respawn(car, TRUE) != 0) {
        if (car->respawn_timer == 0) {
            u32 flags;

            car->respawn_timer = 180;
            flags = car->flags;
            if ((flags & CAR_FLAG_NO_INPUT) && ((flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_HIT)) || boosted)) {
                car->respawn_timer = (u16)(s32)(car->respawn_timer + 90.0);
            }
            if (car->flags & CAR_FLAG_JUST_FELL) {
                car->respawn_timer = 180;
            }
        }
    } else {
        u32 flags = car->flags;

        if (!(flags & (CAR_FLAG_OUT_OF_RACE | CAR_FLAG_NOT_PLAYER | CAR_FLAG_RESTORE))) {
            if ((flags & CAR_FLAG_NO_INPUT) && car->wreck_kick_frames == 0) {
                coli_car_wreck_kick(car);
            }
        } else if ((flags & (CAR_FLAG_NOT_PLAYER | CAR_FLAG_NO_INPUT)) == (CAR_FLAG_NOT_PLAYER | CAR_FLAG_NO_INPUT)) {
            /* a computer machine out of energy comes to a stop */
            if (car->speed < 10.0f) {
                struct SelMachineModel* model;

                car->momentum.x = 0.0f;
                car->momentum.y = 0.0f;
                car->momentum.z = 0.0f;
                car->pos = car->prev_pos;
                car->flags |= CAR_FLAG_OUT_OF_RACE;
                model = car_model_get((s8)car->index);
                if (!(car->flags2 & CAR_FLAG2_WRECK)) {
                    car->flags2 |= CAR_FLAG2_WRECK_EXPLODE;
                    model->flags |= SEL_MACHINE_MODEL_FLAG_WRECK;
                }
                car->flags2 |= CAR_FLAG2_WRECK;
                if (g_main_loop_count + car->index == 0) {
                    sound_se_play(0xA9092E00);
                    if (car->camera_index != -1 && !(car->flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
                        sound_se_play(0xA9091200);
                    }
                }
            } else if (car->speed < 100.0f) {
                car->momentum.x = car->momentum.x * 0.95f;
                car->momentum.y = car->momentum.y * 0.95f;
                car->momentum.z = car->momentum.z * 0.95f;
            } else if (car->speed < 400.0f) {
                car->momentum.x = car->momentum.x * 0.99f;
                car->momentum.y = car->momentum.y * 0.99f;
                car->momentum.z = car->momentum.z * 0.99f;
            }
        }
    }
    if (car->ahead_lock_timer == 0 && !(car->flags & (CAR_FLAG_OFF_COURSE | CAR_FLAG_NO_INPUT))) {
        if (mathutil_sqrt(ppc_len2(car->ahead_dir.x, car->ahead_dir.y, car->ahead_dir.z)) < 200.0f) {
            car->ahead_lock_timer = 60;
        }
    }
}

/* Damage `damage` to machine `car` (none during a respawn or for 60 frames after it was destroyed,
 * Car.no_damage_timer): times its damage factor Car.damage_factor, at most 20 for a player's machine and 1.01 times
 * the maximum energy; Car.last_damage keeps it (the flash). At no energy left the machine gets no more controls.
 * Returns TRUE when this destroyed the machine. */
/* @orig main_rel 0x00024F10 */
s32 coli_car_damage(Car* car, f32 damage) {
    f32 max;

    if (car->respawn_timer != 0 || car->no_damage_timer != 0) {
        return FALSE;
    }
    damage = damage * car->damage_factor;
    if (!(car->flags & CAR_FLAG_NOT_PLAYER) && damage > 20.0f) {
        damage = 20.0f;
    }
    max = 1.01f * (f32)car->energy_max;
    if (damage > max) {
        damage = max;
    }
    car->last_damage = damage;
    car->energy = car->energy - car->last_damage;
    if (car->energy < 0.0f) {
        s32 destroyed;

        if (car->flags & (CAR_FLAG_FINISHED | CAR_FLAG_NO_INPUT)) {
            destroyed = FALSE;
        } else {
            car->no_damage_timer = 60;
            destroyed = TRUE;
        }
        car->flags |= CAR_FLAG_NO_INPUT;
        car->energy = 0.0f;
        car->throttle_level = 0.0f;
        return destroyed;
    }
    return FALSE;
}

/* Machine `car` fell off the course (coli_car_post_update: below the course; also car.c and the story
 * scripts): unless it already did (CAR_FLAG2_FALLEN), the player's controller rumbles, the machine is
 * out of the race (CAR_FLAG_OFF_COURSE, no more controls, CAR_FLAG_WALL_HIT, CAR_FLAG_JUST_FELL: retired),
 * loses its energy and all motion, and its model is hidden. */
/* @orig main_rel 0x00025004 */
void coli_car_fall_off(Car* car) {
    struct SelMachineModel* model = car_model_get((s8)car->index);

    if (car->flags2 & CAR_FLAG2_FALLEN) {
        return;
    }
    if (car->player != -1) {
        rumble_request_car(car->player, RUMBLE_STEADY, 30);
    }
    car->flags |= CAR_FLAG_OFF_COURSE;
    car->flags |= CAR_FLAG_NO_INPUT;
    car->flags |= CAR_FLAG_WALL_HIT;
    car->flags |= CAR_FLAG_JUST_FELL;
    car->flags2 |= CAR_FLAG2_FALLEN;
    car->energy = 0.0f;
    car->throttle_level = 0.0f;
    car->momentum.x = 0.0f;
    car->momentum.y = 0.0f;
    car->momentum.z = 0.0f;
    car->angular_momentum.x = 0.0f;
    car->angular_momentum.y = 0.0f;
    car->angular_momentum.z = 0.0f;
    car->speed = 0.0f;
    car->flags2 &= ~CAR_FLAG2_WRECK;
    model->flags &= ~SEL_MACHINE_MODEL_FLAG_WRECK;
    model->flags |= SEL_MACHINE_MODEL_FLAG_HIDDEN;
}

/* Machine `car` reached the goal (car_update_event, once): unless CAR_FLAG_FINISHED is already set, the
 * race score Car.race_score gets half the energy left (Car.energy), 25 each for Car.boost_count == 0,
 * Car.dash_boost_count == 0 and CAR_FLAG_NO_INPUT and 40 without CAR_FLAG2_USED_PIT, less Car.wall_hits (not below
 * 0); then CAR_FLAG_FINISHED is set (no more goal checks). */
/* @orig main_rel 0x000250F8 */
void coli_car_goal_score(Car* car) {
    if (!(car->flags & CAR_FLAG_FINISHED)) {
        /* port: the console computes (wall_hits * 60) / 60 as an unsigned division */
        u32 penalty = (u32)(car->wall_hits * 60) / 60u;

        car->race_score = (u16)(s32)((f32)car->race_score + 0.5f * car->energy);
        if (car->boost_count == 0) {
            car->race_score = car->race_score + 25;
        }
        if (car->dash_boost_count == 0) {
            car->race_score = car->race_score + 25;
        }
        if (!(car->flags2 & CAR_FLAG2_USED_PIT)) {
            car->race_score = car->race_score + 40;
        }
        if (car->flags & CAR_FLAG_NO_INPUT) {
            car->race_score = car->race_score + 25;
        }
        if (car->race_score > penalty) {
            car->race_score = car->race_score - penalty;
        } else {
            car->race_score = 0;
        }
    }
    car->flags |= CAR_FLAG_FINISHED;
}

/* Two moving spheres (radii `radius_a` and `radius_b`) moving from a0 to a1 and from b0 to b1: whether
 * they meet, with `*out_t` the part of the movement where they first touch (0 when they touch at the
 * start; 100 without a hit). `*out_touching` is set when they do not move against each other. */
/* @orig main_rel 0x000251F8 */
static s32 coli_car_sweep_spheres(const Vec* a0, const Vec* a1, const Vec* b0, const Vec* b1, f32* out_t,
                                  s32* out_touching, f32 radius_a, f32 radius_b) {
    Vec d0;
    Vec dv;
    f32 aa;
    f32 bb;
    f32 cc;
    f32 r;
    f32 disc;

    *out_t = 100.0f;
    *out_touching = 0;
    d0.x = a0->x - b0->x;
    d0.y = a0->y - b0->y;
    d0.z = a0->z - b0->z;
    dv.x = (a1->x - b1->x) - d0.x;
    dv.y = (a1->y - b1->y) - d0.y;
    dv.z = (a1->z - b1->z) - d0.z;
    aa = dv.x * dv.x + dv.y * dv.y + dv.z * dv.z;
    if (FLT_EPSILON > aa) {
        *out_touching = 1;
        return FALSE;
    }
    r = radius_a + radius_b;
    cc = d0.x * d0.x + d0.y * d0.y + d0.z * d0.z - r * r;
    bb = d0.x * dv.x + d0.y * dv.y + d0.z * dv.z;
    disc = bb * bb - aa * cc;
    if (0.0f > disc) {
        return FALSE;
    }
    if (0.0f >= cc) {
        *out_t = 0.0f;
        return TRUE;
    }
    if (!(0.0f >= cc + (bb + (aa + bb)))) {
        if (0.0f <= bb) {
            return FALSE;
        }
        if (-bb >= aa) {
            return FALSE;
        }
    }
    *out_t = -(bb + mathutil_sqrt(disc)) / aa;
    return TRUE;
}

/* The turning torque of the steering this frame (0 unless CAR_FLAG_STARTED): added to the spin
 * Car.angular_momentum_y (cleared below 1), less while contact points slide and during a side attack. */
/* @orig main_rel 0x000253A4 */
f32 coli_car_steer_torque(Car* car) {
    u32 flags = car->flags;
    f32 grip;
    f32 torque;
    s32 i;

    if (!(flags & CAR_FLAG_STARTED)) {
        return 0.0f;
    }
    grip = 1.0f;
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        if (car->contact_points[i].flags & CAR_CONTACT_FLAG_SCRAPE) {
            grip -= 0.25f;
        }
    }
    torque = (car->turn_torque + grip * (car->strafe_turn_torque * (car->input_strafe * car->input_steer))) *
             -car->input_steer;
    if (flags & CAR_FLAG_SIDE_ATTACK) {
        torque = torque * 0.3f;
    }
    car->angular_momentum_y = car->angular_momentum_y + 1.5f * torque;
    if (fabs(car->angular_momentum_y) < 1.0) {
        car->angular_momentum_y = 0.0f;
    }
    car->prev_input_steer = car->input_steer;
    return torque;
}

/* The drive of machine `car`: the thrust (main_rel 0x26F34) scaled by the course contact
 * (main_rel 0x2B478), turned by the steering, the extra pushes above 200 km/h and the strafe
 * offset Car.strafe_bank_sum. `prev_momentum` and `torque` are passed by the caller but not used. */
/* @orig main_rel 0x00025480 */
void coli_car_apply_drive(Car* car, const Vec* prev_momentum, f32 torque) {
    f32 lateral;
    f32 thrust;
    f32 speed;
    f32 drift;
    f32 contact;
    f32 tilt;
    Vec push;

    (void)prev_momentum;
    (void)torque;
    lateral = fabsf(car->local_momentum_x);
    thrust = -car->local_momentum_z;
    speed =
        mathutil_sqrt(ppc_len2(car->steer_frame_momentum.x, car->steer_frame_momentum.y, car->steer_frame_momentum.z));
    if (!(car->flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_PUSH | CAR_FLAG_WALL_HIT)) &&
        speed > 10.0f * car->mass / 216.0) {
        f32 forward = car->steer_frame_momentum.z / speed;

        drift = (1.0f - forward * forward) * car->drift_factor;
        if (drift > 1.0f) {
            drift = 1.0f;
        }
    } else {
        drift = 0.0f;
    }
    thrust = coli_car_drive_force(car, thrust, lateral, drift);
    contact = coli_car_tube_alignment(car);
    contact = 0.6f + 0.55f * fabs(contact);
    if (contact > 1.0f) {
        contact = 1.0f;
    }
    thrust = thrust * contact;
    car->momentum.x = car->momentum.x * contact;
    car->momentum.y = car->momentum.y * contact;
    car->momentum.z = car->momentum.z * contact;
    if (car->flags & CAR_FLAG_BOOSTING) {
        car->local_push_z = car->local_push_z + 0.05f * thrust;
    } else {
        car->local_push_z = car->local_push_z + 0.25f * thrust;
    }

    /* airborne: thrust only while the nose points along the course up vector */
    if (car->flags & CAR_FLAG_AIRBORNE) {
        tilt = 3.4f * (0.3f + (g_mtxa[0][2] * car->ground_up.x + g_mtxa[1][2] * car->ground_up.y +
                               g_mtxa[2][2] * car->ground_up.z));
        if (tilt > 1.0f) {
            tilt = 1.0f;
        } else {
            if (tilt < 0.0f) {
                tilt = 0.0f;
            }
            tilt = tilt * tilt;
        }
    } else {
        tilt = 1.0f;
    }

    mathutil_mtxA_push();
    {
        f32 steer = car->input_steer * car->steer_thrust_angle;
        f32 yaw = -(steer + car->input_strafe * car->strafe_thrust_angle);
        f32 clamped;

        if (car->flags & CAR_FLAG_SIDE_ATTACK) {
            yaw = 0.0f;
        }
        car->body_yaw_target = 0.75f * -steer;
        if (yaw < -45.0f) {
            clamped = -45.0f;
        } else if (yaw > 45.0f) {
            clamped = 45.0f;
        } else {
            clamped = yaw;
        }
        mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * clamped));
    }
    mathutil_mtxA_tf_vec_xyz(&push, 0.0f, 0.0f, -thrust * tilt);
    car->momentum.x = push.x + car->momentum.x;
    car->momentum.y = push.y + car->momentum.y;
    car->momentum.z = push.z + car->momentum.z;
    mathutil_mtxA_pop();

    /* above 200 km/h */
    speed = mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z));
    if (speed / car->mass > 200.0 / 216.0) {
        if (car->side_attack_timer == 6) {
            f32 len = speed;

            if (speed > 1200.0 / 216.0 * car->mass) {
                len = 1200.0 / 216.0 * car->mass;
            }
            mathutil_mtxA_tf_vec_xyz(&push, car->side_attack * len, 0.0f, 0.0f);
            car->momentum.x = push.x + car->momentum.x;
            car->momentum.y = push.y + car->momentum.y;
            car->momentum.z = push.z + car->momentum.z;
        }
        if (car->flags3 & CAR_FLAG3_JUMP_PLATE) {
            mathutil_mtxA_tf_vec_xyz(&push, 0.0f, 1.13f * speed, 0.0f);
            car->momentum.x = push.x + car->momentum.x;
            car->momentum.y = push.y + car->momentum.y;
            car->momentum.z = push.z + car->momentum.z;
            car->flags2 |= CAR_FLAG2_LAUNCHED;
            car->angular_momentum.x = 0.0f;
            car->angular_momentum.z = 0.0f;
        }
    }
    car->strafe_bank = car->strafe_bank_sum / 20.0f;
    car->strafe_bank_sum = car->strafe_bank_sum + (8.0f * car->input_strafe - 5.0f * car->strafe_bank);
}

/* The sliding of the contact points (CAR_CONTACT_FLAG_SCRAPE: braking while steering, the spin
 * attack; not airborne, not below speed 0.1, not while accelerating) and the strafing flag. */
/* @orig main_rel 0x00025870 */
void coli_car_update_slide_flags(Car* car) {
    u32 flags;
    s32 i;

    if (car->grip_hold_timer != 0) {
        car->grip_hold_timer--;
    }
    flags = car->flags;
    if (!(flags & CAR_FLAG_AIRBORNE)) {
        if (car->throttle_level > 0.1f) {
            if (flags & CAR_FLAG_ACCEL_PRESSED) {
                for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
                    car->contact_points[i].flags &= ~CAR_CONTACT_FLAG_SCRAPE;
                }
                car->grip_hold_timer = car->grip_hold_len;
            } else {
                BOOL slide = FALSE;

                if ((flags & CAR_FLAG_BRAKE) && fabs(car->input_steer) > 0.1f) {
                    slide = TRUE;
                }
                if (car->flags & CAR_FLAG_SPIN_ATTACK) {
                    slide = TRUE;
                }
                if (slide) {
                    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
                        car->contact_points[i].flags |= CAR_CONTACT_FLAG_SCRAPE;
                    }
                }
            }
        }
    } else {
        for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
            car->contact_points[i].flags &= ~CAR_CONTACT_FLAG_SCRAPE;
        }
    }
    flags = car->flags;
    if ((flags & CAR_FLAG_STRAFING) && fabs(car->input_steer) < 0.1f) {
        car->flags = flags & ~CAR_FLAG_STRAFING;
    }
    if (fabs(car->input_strafe) > 0.3f) {
        car->flags |= CAR_FLAG_STRAFING;
    }
    if (car->flags & CAR_FLAG_STRAFING) {
        for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
            car->contact_points[i].flags |= CAR_CONTACT_FLAG_STRAFE;
        }
    }
}

/* Extends the range min..max (per axis) by v: a value above max raises max, else one below min lowers
 * min (inlined on the console). */
static inline void coli_extend_range(const Vec* v, Vec* min, Vec* max) {
    if (v->x > max->x) {
        max->x = v->x;
    } else if (v->x < min->x) {
        min->x = v->x;
    }
    if (v->y > max->y) {
        max->y = v->y;
    } else if (v->y < min->y) {
        min->y = v->y;
    }
    if (v->z > max->z) {
        max->z = v->z;
    } else if (v->z < min->z) {
        min->z = v->z;
    }
}

/* The walls of machine `car` this frame (car_update_event via coli_car_wall_response): its body (from
 * the previous point of wall corner 0 to its position) and its four wall corners against the course
 * (coli_car_hit_body, coli_car_hit_corner). The pushes out of the walls are combined per axis of the
 * machine into Car.wall_push_max (per axis the largest positive push of each of the three kinds of hit, added)
 * and Car.wall_push_min (the same for the negative pushes), their sum
 * Car.wall_push; each corner's own push goes into its CarWallCorner.impulse. Returns whether it is a real
 * wall hit (not only a scrape along a side). */
/* @orig main_rel 0x00025A14 */
s32 coli_car_hit_walls(Car* car) {
    StcoliScratch* scratch;
    u32 flags = 0x22800;
    u32 corner_flags;
    s32 body_hit;
    s32 searched;
    s32 followed;
    BOOL pinned;
    BOOL wall;
    u32 side;
    Vec body_pos;
    Vec body_push;
    u32 masks[COLI_CAR_HIT_NUM];
    u32* refs[4][COLI_CAR_HIT_NUM];
    Vec max[3];
    Vec min[3];
    Vec pushes[4][COLI_CAR_HIT_NUM];
    s32 i;

    if (car->flags & CAR_FLAG_AIRBORNE) {
        flags |= 0x1700;
    }
    body_hit = coli_car_hit_body(car, &car->wall_corners[0].sweep_start, NULL, flags, &body_push, &body_pos);
    searched = car_get_searched_node(car->index);
    followed = car_get_followed_node(car->index);
    corner_flags = 0x01020005;
    if (searched < 0 || searched == followed) {
        corner_flags |= 0x02000000;
    }
    switch (stage_get_course()) {
        case 24:
            if (car->ground_branch < 4) {
                corner_flags |= coli_srw(0x80000000u, car->ground_branch);
            }
            break;
        case 16: {
            s32 node = *car->course->track_node;

            if (node >= 0x62 && node <= 0x77) {
                corner_flags |= coli_srw(0x80000000u, car->ground_branch);
            }
            break;
        }
        case 8: {
            s32 node = *car->course->track_node;

            if ((node >= 0x22 && node <= 0x24) || (node >= 0x2D && node <= 0x2F)) {
                corner_flags |= coli_srw(0x80000000u, car->ground_branch);
            }
            break;
        }
        case 28: {
            s32 node = *car->course->track_node;

            if ((node >= 0x77 && node <= 0x8E) || (node >= 0xAA && node <= 0xC4)) {
                corner_flags |= coli_srw(0x80000000u, car->ground_branch);
            }
            break;
        }
        default:
            break;
    }

    /* the four wall corners */
    masks[0] = 0;
    masks[1] = 0;
    masks[2] = 0;
    masks[3] = 0;
    for (i = 0; i < (s32)ARRAY_COUNT(car->wall_corners); i++) {
        coli_car_hit_corner(car, &car->wall_corners[i], &car->track_queries[i]->query, corner_flags, pushes[i], refs[i],
                            masks, 1u << (31 - i));
    }
    for (i = 0; i < (s32)ARRAY_COUNT(car->track_queries); i++) {
        ColiTrackInfo* prev = car->track_queries[i]->query.prev;

        if (body_hit) {
            prev->body_push = body_push;
        } else {
            prev->body_push.x = 0.0f;
            prev->body_push.y = 0.0f;
            prev->body_push.z = 0.0f;
        }
    }

    /* the walls only push the machine while it is on the ground */
    if (car->ground_proximity <= FLT_EPSILON) {
        car->no_probe_hold = 0;
    } else if (!(car->ground_hit_flags & (COLI_SEG_FLAG_ROUND_CLOSED | COLI_SEG_FLAG_ROUND_OPEN)) &&
               (car->flags & CAR_FLAG_AIRBORNE)) {
        car->no_probe_hold = 0;
    }
    pinned = FALSE;
    if (!((stage_get_course() == 29 || stage_get_course() == 39) && body_hit != 0)) {
        for (i = 0; i < (s32)ARRAY_COUNT(car->track_queries); i++) {
            if (car->no_probe_hold != 0 || (car->track_queries[i]->query.prev->flags & 0xF0000000u) != 0xF0000000u) {
                if (!(car->flags & CAR_FLAG_AIRBORNE) && car->ground_proximity > FLT_EPSILON) {
                    car->no_probe_hold = 1;
                }
                pinned = TRUE;
                break;
            }
        }
    }
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        if (pinned) {
            car->contact_points[i].flags |= CAR_CONTACT_FLAG_NO_PROBE;
            pushes[i][0].x = 0.0f;
            pushes[i][0].y = 0.0f;
            pushes[i][0].z = 0.0f;
            masks[0] = 0;
            pushes[i][1] = pushes[i][3];
            masks[1] = masks[3];
            if (refs[i][0] != NULL) {
                *refs[i][0] &= 0x0FFFFFFFu;
            }
            if (refs[i][1] != NULL) {
                *refs[i][1] &= 0x0FFFFFFFu;
            }
        } else {
            car->contact_points[i].flags &= ~CAR_CONTACT_FLAG_NO_PROBE;
            masks[3] = 0;
            if (refs[i][3] != NULL) {
                *refs[i][3] &= ~0x4u;
            }
        }
    }

    /* track wall pushes against the body's own push are dropped */
    if (body_hit && masks[0] != 0) {
        for (i = 0; i < 4; i++) {
            if (masks[0] & (0x80000000u >> i)) {
                if (ppc_dot3(body_push.x, body_push.y, body_push.z, pushes[i][0].x, pushes[i][0].y, pushes[i][0].z) < 0.0f) {
                    pushes[i][0].x = 0.0f;
                    pushes[i][0].y = 0.0f;
                    pushes[i][0].z = 0.0f;
                    masks[0] = masks[0] & ~(0x80000000u >> i);
                    if (refs[i][0] != NULL) {
                        *refs[i][0] &= 0x0FFFFFFBu;
                    }
                }
            }
        }
    }

    /* which sides of the track the corners touched (COLI_TRACK_WALL_SIDES: both, then none) */
    side = 0;
    if (masks[0] & 0x80000000u) {
        side = *refs[0][0];
    }
    if (masks[0] & 0x40000000u) {
        side |= *refs[1][0];
    }
    if (masks[0] & 0x20000000u) {
        side |= *refs[2][0];
    }
    if (masks[0] & 0x10000000u) {
        side |= *refs[3][0];
    }
    side &= COLI_TRACK_WALL_SIDES;
    if (side == COLI_TRACK_WALL_SIDES) {
        side = 0;
    }
    for (i = 0; i < (s32)ARRAY_COUNT(car->track_queries); i++) {
        car->track_queries[i]->query.prev->touched_wall_side = side;
    }

    for (i = 0; i < (s32)ARRAY_COUNT(car->wall_corners); i++) {
        car->wall_corners[i].impulse.x = pushes[i][0].x + pushes[i][2].x;
        car->wall_corners[i].impulse.y = pushes[i][0].y + pushes[i][2].y;
        car->wall_corners[i].impulse.z = pushes[i][0].z + pushes[i][2].z;
    }
    car->wall_push_max.x = 0.0f;
    car->wall_push_max.y = 0.0f;
    car->wall_push_max.z = 0.0f;
    car->wall_push_min.x = 0.0f;
    car->wall_push_min.y = 0.0f;
    car->wall_push_min.z = 0.0f;

    /* the largest push each way along each axis of the machine, per kind of hit */
    scratch = stcoli_scratch();
    if (body_hit || masks[0] != 0 || masks[1] != 0 || masks[2] != 0) {
        s32 k;

        mathutil_mtxA_push();
        mathutil_mtxA_rigid_invert();
        for (k = 0; k < 3; k++) {
            min[k].x = 0.0f;
            max[k].x = 0.0f;
            min[k].y = 0.0f;
            max[k].y = 0.0f;
            min[k].z = 0.0f;
            max[k].z = 0.0f;
            if (k == 0 && body_hit) {
                mathutil_mtxA_tf_vec(&body_push, &scratch->tmp);
                coli_extend_range(&scratch->tmp, &min[k], &max[k]);
            }
            for (i = 0; i < 4; i++) {
                if (masks[k] & (0x80000000u >> i)) {
                    mathutil_mtxA_tf_vec(&pushes[i][k], &scratch->tmp);
                    coli_extend_range(&scratch->tmp, &min[k], &max[k]);
                }
            }
        }
        mathutil_mtxA_pop();
        car->wall_push_max.x = max[0].x + max[1].x;
        car->wall_push_max.y = max[0].y + max[1].y;
        car->wall_push_max.z = max[0].z + max[1].z;
        car->wall_push_max.x = max[2].x + car->wall_push_max.x;
        car->wall_push_max.y = max[2].y + car->wall_push_max.y;
        car->wall_push_max.z = max[2].z + car->wall_push_max.z;
        car->wall_push_min.x = min[0].x + min[1].x;
        car->wall_push_min.y = min[0].y + min[1].y;
        car->wall_push_min.z = min[0].z + min[1].z;
        car->wall_push_min.x = min[2].x + car->wall_push_min.x;
        car->wall_push_min.y = min[2].y + car->wall_push_min.y;
        car->wall_push_min.z = min[2].z + car->wall_push_min.z;
        mathutil_mtxA_tf_vec(&car->wall_push_min, &car->wall_push_min);
        mathutil_mtxA_tf_vec(&car->wall_push_max, &car->wall_push_max);
    }
    car->wall_push.x = car->wall_push_max.x + car->wall_push_min.x;
    car->wall_push.y = car->wall_push_max.y + car->wall_push_min.y;
    car->wall_push.z = car->wall_push_max.z + car->wall_push_min.z;

    /* the body's push goes to the wall corner nearest to where the body touched (unless it has one) */
    if (body_hit) {
        s32 nearest = 0;
        f32 nearest_d2 = 0.0f;

        scratch->tmp.x = body_pos.x - car->wall_push.x;
        scratch->tmp.y = body_pos.y - car->wall_push.y;
        scratch->tmp.z = body_pos.z - car->wall_push.z;
        /* two corners per pass (unrolled so in the original) */
        for (i = 0; i < 4; i += 2) {
            const Vec* p = &car->wall_corners[i].pos;
            f32 d2 = ppc_len2(scratch->tmp.x - p->x, scratch->tmp.y - p->y, scratch->tmp.z - p->z);

            if (i == 0 || nearest_d2 > d2) {
                nearest = i;
                nearest_d2 = d2;
            }
            p = &car->wall_corners[i + 1].pos;
            d2 = ppc_len2(scratch->tmp.x - p->x, scratch->tmp.y - p->y, scratch->tmp.z - p->z);
            if (nearest_d2 > d2) {
                nearest = i + 1;
                nearest_d2 = d2;
            }
        }
        if (0.0f == car->wall_corners[nearest].impulse.x && 0.0f == car->wall_corners[nearest].impulse.y &&
            0.0f == car->wall_corners[nearest].impulse.z) {
            car->wall_corners[nearest].impulse = body_push;
        }
    }
    if (masks[3] != 0) {
        car->flags3 |= CAR_FLAG3_DAMAGE;
        car->flags2 |= CAR_FLAG2_WALL_DAMAGE;
    }

    /* the result */
    wall = FALSE;
    if (body_hit) {
        wall = TRUE;
    } else if (masks[0] != 0 && !(0.0f == max[0].x && 0.0f == max[0].y && 0.0f == max[0].z && 0.0f == min[0].x &&
                                  0.0f == min[0].y && 0.0f == min[0].z)) {
        wall = TRUE;
    }
    if (!wall) {
        return FALSE;
    }
    wall = FALSE;
    if (masks[1] != 0 && !(0.0f == max[1].x && 0.0f == max[1].y && 0.0f == max[1].z && 0.0f == min[1].x &&
                           0.0f == min[1].y && 0.0f == min[1].z)) {
        wall = TRUE;
    }
    if (!wall) {
        return TRUE;
    }
    {
        Vec push0;
        Vec push1;
        f32 len0;
        f32 len1;

        push0.x = max[0].x + min[0].x;
        push0.y = max[0].y + min[0].y;
        push0.z = max[0].z + min[0].z;
        push1.x = max[1].x + min[1].x;
        push1.y = max[1].y + min[1].y;
        push1.z = max[1].z + min[1].z;
        len0 = ppc_len2(push0.x, push0.y, push0.z);
        len1 = ppc_len2(push1.x, push1.y, push1.z);
        if (len1 < len0) {
            return TRUE;
        }
        if (!body_hit) {
            return FALSE;
        }
        if (len1 < ppc_len2(body_push.x, body_push.y, body_push.z)) {
            return TRUE;
        }
        return FALSE;
    }
}

/* The walls (car_update_event, matrix A = the machine's transform): main_rel 0x25A14 finds the push
 * out of the walls (Car.wall_push). A hit at speed bounces the machine off the wall (and damages it,
 * shakes the controller, slows the throttle and the boost); otherwise a machine with
 * CAR_FLAG_LANDED is kept on the course surface. Then the machine is pushed out. */
/* @orig main_rel 0x000266A8 */
void coli_car_wall_response(Car* car) {
    s32 hit;
    f32 push_len;
    f32 speed;
    f32 dot;
    f32 damage;
    BOOL collide;
    Vec push;
    Vec local;

    /* find the wall push and measure its length and the machine speed */
    hit = coli_car_hit_walls(car);
    push_len = mathutil_sqrt(ppc_len2(car->wall_push.x, car->wall_push.y, car->wall_push.z));
    speed = mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass;
    /* A push over 0.5 / 216: CAR_FLAG_WALL_HIT (counted in wall_hits, up to 180) when coli_car_hit_walls
     * reported a hit, else CAR_FLAG_WALL_PUSH; a landed machine with Car.speed over 0.1 also rumbles. */
    if (push_len > 0.5 / 216.0) {
        if (hit != 0) {
            car->flags |= CAR_FLAG_WALL_HIT;
            if (car->wall_hits < 180) {
                car->wall_hits++;
            }
        } else {
            car->flags |= CAR_FLAG_WALL_PUSH;
        }
        /* a landed machine with Car.speed over 0.1 shakes the controller by push size */
        if ((car->flags & CAR_FLAG_LANDED) && car->speed > 0.1) {
            if (push_len > 2.0) {
                rumble_request_car(car->player, 2, 9);
            } else if (push_len > 0.5) {
                rumble_request_car(car->player, 3, 9);
            } else {
                rumble_request_car(car->player, 4, 9);
            }
        }
    }
    /* a real collision needs both a push and speed */
    collide = FALSE;
    if (push_len > 1.0 / 216.0 && speed > 1.0 / 216.0) {
        collide = TRUE;
    }
    /* after 60 drive frames, only a wall hit counts as a collision */
    if (car->drive_frames > 60) {
        BOOL moving = collide;

        collide = FALSE;
        if (moving && (car->flags & CAR_FLAG_WALL_HIT)) {
            collide = TRUE;
        }
    }

    if (collide) {
        /* bounce off the wall */
        /* dot: the cosine between the push and the momentum, at most 0 (below 0 when moving against the push,
         * into the wall). */
        car->last_hit_push = car->wall_push;
        dot = mathutil_vec_dot_normalized(&car->wall_push, &car->momentum);
        if (dot > 0.0f) {
            dot = 0.0f;
        }
        /* Fast hits damage the machine and shake the controller. */
        if (speed > 5.0 / 216.0) {
            f32 slant = fabs(mathutil_vec_dot_normalized(&car->wall_push, &car->ground_up));

            damage = 0.0f;
            /* Damage only for a push across the course up vector (|cosine| < 0.7): (0.15 + dot^2) / 1.5 *
             * |momentum|, / 2000 for non-players, else / 500 (x 0.15 while wall_bounce_timer runs). */
            if (slant < 0.7f) {
                damage = (0.15f + dot * dot) / 1.5f;
                damage = damage * mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z));
                if (car->flags & CAR_FLAG_NOT_PLAYER) {
                    damage = damage / 2000.0f;
                } else {
                    damage = damage / 500.0f;
                    if (car->wall_bounce_timer != 0) {
                        damage = damage * 0.15f;
                    }
                }
            }
            /* dot < -0.5 ends the dash, boost and action Y flags and the boost timers. */
            if (dot < -0.5f) {
                car->flags &= ~(CAR_FLAG_DASH_START | CAR_FLAG_DASH_BOOST | CAR_FLAG_ACTION_Y | CAR_FLAG_BOOSTING);
                car->boost_timer = 0;
                car->boost_burn_timer[0] = 0;
            }
            /* Shake the controller by damage. */
            if (car->speed > 0.1f) {
                if (damage > 0.4) {
                    rumble_request_car(car->player, 2, 9);
                } else if (damage > 0.2) {
                    rumble_request_car(car->player, 3, 9);
                } else {
                    rumble_request_car(car->player, 4, 9);
                }
            }
            /* Only a wall hit outside a respawn and no_damage_timer: energy -= damage * damage_factor (at most 20
             * for players and 1.01 * energy_max); below 0 it is 0 with throttle 0 and CAR_FLAG_NO_INPUT. */
            if ((car->flags & CAR_FLAG_WALL_HIT) && car->respawn_timer == 0 && car->no_damage_timer == 0) {
                f32 energy = damage * car->damage_factor;
                f32 max;

                if (!(car->flags & CAR_FLAG_NOT_PLAYER) && energy > 20.0f) {
                    energy = 20.0f;
                }
                max = 1.01f * (f32)car->energy_max;
                if (energy > max) {
                    energy = max;
                }
                car->last_damage = energy;
                car->energy = car->energy - car->last_damage;
                if (car->energy < 0.0f) {
                    if (!(car->flags & (CAR_FLAG_FINISHED | CAR_FLAG_NO_INPUT))) {
                        car->no_damage_timer = 60;
                    }
                    car->flags |= CAR_FLAG_NO_INPUT;
                    car->energy = 0.0f;
                    car->throttle_level = 0.0f;
                }
            }
        }
        /* push: the momentum's part along the wall push (length dot * |momentum|, so into the wall). */
        mathutil_vec_set_len(&car->wall_push, &push,
                             dot * mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)));
        /* Against the momentum (dot < 0): throttle_level and boost_level shrink, more the more head-on (less
         * while wall_bounce_timer runs). */
        if (dot < 0.0f) {
            f32 s;
            f32 throttle;

            if (car->wall_bounce_timer == 0) {
                s = mathutil_sqrt(1.0f - (dot / 0.7f) * (dot / 0.7f));
                throttle = 0.2f + 0.6f * s;
                car->throttle_level = car->throttle_level * throttle;
                car->boost_level = car->boost_level * (0.3f + 0.4f * throttle);
            } else {
                s = mathutil_sqrt(1.0f - (dot / 0.7f) * (dot / 0.7f));
                throttle = 0.64f + 0.35f * s;
                car->throttle_level = car->throttle_level * throttle;
                car->boost_level = car->boost_level * (0.3f + 0.6f * throttle);
            }
        }
        /* From 400 km/h: that part times -bounce is added (bounce 1 .. 3.4 by dot and state); the first bounce
         * sets CAR_CONTACT_FLAG_SCRAPE on all points; wall_bounce_timer = 20. */
        if (speed > 400.0 / 216.0) {
            f32 bounce;
            f32 k;
            s32 i;

            if (car->flags & CAR_FLAG_NO_INPUT) {
                bounce = 3.4f - 1.7f * fabs(dot);
            } else if (car->wall_bounce_timer != 0) {
                bounce = 2.0 - fabs(dot);
            } else {
                bounce = 3.0 - 1.5 * fabs(dot);
            }
            /* the original tests dot < -0.4 && speed > 700 km/h here, with the same code in both branches */
            k = -bounce;
            push.x = push.x * k;
            push.y = push.y * k;
            push.z = push.z * k;
            car->momentum.x = push.x + car->momentum.x;
            car->momentum.y = push.y + car->momentum.y;
            car->momentum.z = push.z + car->momentum.z;
            if (car->wall_bounce_timer == 0) {
                for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
                    car->contact_points[i].flags |= CAR_CONTACT_FLAG_SCRAPE;
                }
            }
            car->wall_bounce_timer = 20;
        } else {
            /* Slower: that part is removed (moving into the wall the momentum keeps only its part across the push;
             * moving away dot was cut to 0 and nothing changes). */
            f32 k = -1.0f;

            push.x = push.x * k;
            push.y = push.y * k;
            push.z = push.z * k;
            car->momentum.x = push.x + car->momentum.x;
            car->momentum.y = push.y + car->momentum.y;
            car->momentum.z = push.z + car->momentum.z;
        }
        /* The push in the machine's frame adds to local_push_x / local_push_z (the body tilt in
         * coli_car_update_body_mtx). */
        mathutil_mtxA_rigid_inv_tf_vec(&push, &local);
        car->local_push_x = car->local_push_x + local.x;
        car->local_push_z = car->local_push_z + local.z;
        /* Started machines: each wall corner's impulse as torque at its point moved 0.2 along z. */
        if (car->flags & CAR_FLAG_STARTED) {
            s32 i;

            for (i = 0; i < (s32)ARRAY_COUNT(car->wall_corners); i++) {
                Vec corner = car->wall_corners[i].local_pos;

                corner.z = corner.z + 0.2f;
                coli_car_add_torque(car, &corner, &car->wall_corners[i].impulse);
            }
        }
        /* After 60 drive frames: turn the machine's up axis to the course up vector (coli_car_align_to_up). */
        if (car->drive_frames > 60) {
            coli_car_align_to_up(car);
        }
    } else if (car->flags & CAR_FLAG_LANDED) {
        /* keep the machine on the surface: take the momentum away from the up vector */
        f32 len = mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z));

        /* Only from 10 km/h on. */
        if (!(len / car->mass < 10.0 / 216.0)) {
            Vec up;
            Vec normal;
            Vec tangent;
            f32 align;
            f32 along;
            f32 across;
            f32 normal_len;

            /* align: the cosine of the machine's up axis with the course up (at least 0); along: of the momentum
             * with it. */
            mathutil_mtxA_tf_vec_xyz(&up, 0.0f, 1.0f, 0.0f);
            align = mathutil_vec_dot_normalized(&up, &car->ground_up);
            along = mathutil_vec_dot_normalized(&car->momentum, &car->ground_up);
            len = mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z));
            if (align < 0.0f) {
                align = 0.0f;
            }
            /* normal: the momentum's part along the course up, tangent the rest; throttle_level *= align. */
            normal_len = len * along;
            car->throttle_level = car->throttle_level * align;
            across = 2.0 * fabs(0.5f + along);
            normal.x = car->ground_up.x * normal_len;
            normal.y = car->ground_up.y * normal_len;
            normal.z = car->ground_up.z * normal_len;
            tangent.x = car->momentum.x - normal.x;
            tangent.y = car->momentum.y - normal.y;
            tangent.z = car->momentum.z - normal.z;
            /* Momentum against the course up (along between -0.95 and -0.05): the tangent part gets the length
             * 0.9 * (1 - 1.11 * across) * align. */
            if (across < 0.9f) {
                mathutil_vec_set_len(&tangent, &tangent, 0.9f * ((1.0f - 1.11f * across) * align));
            }
            /* momentum = momentum - align * normal + tangent (the tangent part is added on top of the momentum that
             * already holds it). */
            normal.x = normal.x * align;
            normal.y = normal.y * align;
            normal.z = normal.z * align;
            car->momentum.x = car->momentum.x - normal.x;
            car->momentum.y = car->momentum.y - normal.y;
            car->momentum.z = car->momentum.z - normal.z;
            car->momentum.x = car->momentum.x + tangent.x;
            car->momentum.y = car->momentum.y + tangent.y;
            car->momentum.z = car->momentum.z + tangent.z;
        }
    }
    /* Move the machine by the wall push */
    car->pos.x = car->pos.x + car->wall_push.x;
    car->pos.y = car->pos.y + car->wall_push.y;
    car->pos.z = car->pos.z + car->wall_push.z;
}

/* The forward force of machine `car` this frame (returned) and its throttle level Car.throttle_level: the
 * accelerator (no control while out of energy, the start boost charge Car.start_boost_charge while
 * CAR_FLAG_HELD), the boosts (CAR_FLAG_ACTION_Y / CAR_FLAG_DASH_START: Car.boost_level, burning energy for
 * Car.boost_burn_timer frames, CAR_FLAG_BOOSTING while one runs), the drag against `resistance` (the momentum
 * along the machine, -Car.local_momentum_z) and `lateral` (|Car.local_momentum_x|), the drift (`drift` 0..1) and the
 * brake. */
/* @orig main_rel 0x00026F34 */
f32 coli_car_drive_force(Car* car, f32 resistance, f32 lateral, f32 drift) {
    u32 flags = car->flags;
    u32 started;
    f32 accel;
    f32 boost;
    f32 level;
    f32 force;
    f32 grip;
    f32 brake;

    if ((flags & CAR_FLAG_NO_INPUT) && car->wreck_kick_frames < 120) {
        if (car->brake_frames > 60) {
            car->input_accel = 0.0f;
            car->input_brake = 0.0001f;
        } else {
            car->brake_frames++;
        }
        return 0.0f;
    }

    /* the accelerator */
    accel = car->input_accel;
    if (car->flags2 & CAR_FLAG2_STRAFE_RAMP) {
        if (accel < 0.0f || car->brake_frames >= 30) {
            accel = 0.0f;
        }
    } else if (accel < 0.0f || car->input_brake > 0.0f) {
        accel = 0.0f;
    }
    started = flags & CAR_FLAG_STARTED;
    if (!started && accel < 0.3f) {
        accel = 0.0f;
    }
    if (accel > FLT_EPSILON) {
        if (!started) {
            car->flags |= CAR_FLAG_STARTED;
            car->drive_frames = 1;
        }
        if (car->flags & CAR_FLAG_HELD) {
            car->start_boost_charge = car->start_boost_charge + accel;
        } else if (car->start_boost_charge > 0.0f) {
            car->throttle_level = 1.0f;
            car->flags |= CAR_FLAG_BURNER_FLASH_LONG | CAR_FLAG_BURNER_FLASH;
            car->start_boost_charge = 0.0f;
        }
    } else if (car->start_boost_charge > 0.0f) {
        car->start_boost_charge = car->start_boost_charge - 2.0f;
        if (car->start_boost_charge < 0.0f) {
            car->start_boost_charge = 0.0f;
        }
        if (!(car->flags & CAR_FLAG_HELD)) {
            car->throttle_level = 0.0f;
        }
    } else if (flags & CAR_FLAG_HELD) {
        car->throttle_level = 0.0f;
    }

    flags = car->flags;
    if (flags & CAR_FLAG_HELD) {
        car->throttle_level = 0.014f * car->start_boost_charge;
        car->throttle_fade_len = 0;
        car->throttle_fade_frame = 0;
        return -resistance;
    }
    resistance = resistance / car->mass;

    /* a player's boost request (CAR_FLAG_ACTION_Y) is held back for a few frames after a boost */
    if (car->player != -1) {
        u32 action = (flags >> 6) & 1;

        if (car->boost_lock_timer != 0) {
            car->flags = flags & ~CAR_FLAG_ACTION_Y;
            car->boost_lock_timer--;
        }
        if (action) {
            if (car->boost_lock_timer != 0) {
                car->boost_lock_timer++;
            } else {
                car->boost_lock_timer = 6;
            }
        }
    }

    /* the boosts */
    flags = car->flags;
    if (flags & CAR_FLAG_DASH_START) {
        s32 frames;

        boost = 1.0f - car->boost_level / (9.0f * car->boost_strength);
        frames = (s32)(0.5f * (60.0f * car->boost_duration));
        coli_car_add_boost_points(car);
        if ((u8)frames > car->boost_timer) {
            car->boost_timer = (u8)frames;
        }
        car->flags &= ~CAR_FLAG_ACTION_Y;
        car->flags |= CAR_FLAG_BOOSTING;
        if (boost < 0.2f) {
            boost = 0.2f;
        }
        car->boost_level = car->boost_level + 2.0f * car->boost_strength * boost;
        rumble_request_car(car->player, 3, 15);
        if (car->dash_boost_count < 100) {
            car->dash_boost_count++;
        }
    } else if (car->boost_timer != 0) {
        car->flags = flags & ~CAR_FLAG_ACTION_Y;
        car->flags |= CAR_FLAG_BOOSTING;
    } else if ((flags & CAR_FLAG_ACTION_Y) && car->energy > 1.0f && accel > 0.0f) {
        s32 frames;

        boost = 1.0f - car->boost_level / (9.0f * car->boost_strength);
        coli_car_add_boost_points(car);
        frames = (s32)(60.0f * car->boost_duration);
        car->boost_timer = (u8)frames;
        car->boost_burn_timer[0] = (u8)frames;
        car->flags |= CAR_FLAG_BOOSTING;
        car->flags &= ~CAR_FLAG_DASH_BOOST;
        if (boost < 0.2f) {
            boost = 0.2f;
        }
        if (car->boost_count < 100) {
            car->boost_count++;
        }
        car->boost_level = car->boost_level + car->boost_strength * boost;
        rumble_request_car(car->player, 1, 15);
    } else {
        car->flags = flags & ~(CAR_FLAG_DASH_BOOST | CAR_FLAG_ACTION_Y | CAR_FLAG_BOOSTING);
        car->boost_level = car->boost_level - (4.0f + 0.5f * car->boost_level) / 60.0f;
    }
    if (car->flags & CAR_FLAG_SPIN_ATTACK) {
        car->boost_level = car->boost_level - (3.0f + 0.5f * car->boost_level) / 60.0f;
        accel = accel * 0.8f;
    } else {
        car->boost_level = car->boost_level - (2.0f + 0.5f * car->boost_level) / 60.0f;
    }
    if (car->boost_level < 0.0f) {
        car->boost_level = 0.0f;
    }
    accel = accel * (40.0f * car->acceleration);

    /* a running boost burns energy */
    if (car->flags & CAR_FLAG_BOOSTING) {
        u8 left;

        if (car->boost_burn_timer[0] != 0) {
            car->energy = car->energy - 0.16666667f * car->boost_burn_factor;
            car->boost_burn_timer[0]--;
        }
        left = car->boost_timer - 1;
        car->boost_timer = left;
        if (left == 0 && car->speed > 1200.0f) {
            f32 extra = (car->speed - 1200.0f) / 60.0f;

            if (extra > 10.0f) {
                extra = 10.0f;
            }
            if (extra > (f32)car->boost_lock_timer) {
                car->boost_lock_timer = (u16)(s32)extra;
            }
        }
        if (car->energy < 0.01f) {
            car->energy = 0.01f;
            car->boost_burn_timer[0] = 0;
            if (car->flags & CAR_FLAG_DASH_BOOST) {
                s32 frames = (s32)(0.5f * (60.0f * car->boost_duration));

                if (car->boost_timer > (u8)frames) {
                    car->boost_timer = (u8)frames;
                }
            } else {
                car->boost_timer = 0;
            }
        }
    }

    /* the throttle level and the drag */
    level = accel / 348.0f + car->throttle_level;
    lateral = lateral * car->acceleration / car->mass;
    force = level - resistance;
    grip = level / ((36.0f + 40.0f * car->top_speed) + car->boost_level * 2.0f);
    if (grip < 0.0f) {
        grip = 0.0f;
    }
    grip = grip * (4.0f * (car->acceleration * (0.6f + car->acceleration)));
    flags = car->flags;
    if (flags & (CAR_FLAG_DASH_START | CAR_FLAG_ACTION_Y)) {
        grip = 0.0f;
    } else if (flags & CAR_FLAG_BOOSTING) {
        if (car->mass > 1000.0f) {
            grip = grip * 0.5f;
        } else {
            grip = grip * 0.3f;
        }
    }
    if (force > 0.0f) {
        if (resistance < 0.0f || (car->flags3 & CAR_FLAG3_DIRT)) {
            grip = grip * 5.0f;
        }
    }
    {
        f32 loss = (1.0f - drift) * (force * grip + lateral * car->side_drag);

        if (car->input_accel < 1.0f) {
            loss = loss * (0.05f + 0.95f * car->input_accel);
        }
        car->throttle_level = level - loss;
    }

    /* the brake */
    if (car->input_brake > 0.05f) {
        if (car->brake_frames < 30) {
            car->brake_frames++;
        }
    } else {
        car->brake_frames = 0;
    }
    if (car->flags2 & CAR_FLAG2_STRAFE_RAMP) {
        if (car->brake_frames >= 15) {
            brake = car->input_brake * (0.5f * grip);
        } else {
            brake = 0.0f;
        }
    } else {
        brake = car->input_brake * (0.5f * grip);
    }
    if (brake > 0.12f) {
        brake = 0.12f;
    }
    if (brake > car->throttle_level) {
        car->throttle_level = 0.0f;
    } else {
        car->throttle_level = car->throttle_level - brake;
    }
    if (car->throttle_level > car->throttle_decay) {
        car->throttle_level = car->throttle_level - car->throttle_decay;
    } else {
        car->throttle_level = 0.0f;
    }
    if (!(brake > 0.0f)) {
        f32 scale = 1.0f;

        if (!(car->flags & CAR_FLAG_ACCEL_PRESSED)) {
            scale = 0.3f;
        }
        if (resistance < 0.0f) {
            force = force * (0.5f * scale);
        } else if (force < 0.0f) {
            force = force * (0.5f * scale);
        }
    }

    /* the throttle fades out over throttle_fade_len frames */
    if (car->throttle_fade_len != 0) {
        f32 t = (f32)car->throttle_fade_frame / (3.0f * (f32)car->throttle_fade_len);

        car->throttle_level = car->throttle_level * (1.0f - 0.6f * (t * t));
        if (car->throttle_fade_frame > car->throttle_fade_len || car->throttle_level <= 0.0f) {
            car->throttle_fade_frame = 0;
            car->throttle_fade_len = 0;
        } else {
            car->throttle_fade_frame++;
        }
    }

    flags = car->flags;
    if (flags & CAR_FLAG_NO_INPUT) {
        f32 k = car->speed / 100.0f;

        if (k > 1.0f) {
            k = 1.0f;
        }
        force = force * (0.2f - 0.15f * k);
    }
    if (flags & (CAR_FLAG_DASH_BOOST | CAR_FLAG_BOOSTING)) {
        if (car->mass > 1000.0f) {
            force = 1600.0f * force;
        } else {
            force = 1200.0f * force;
        }
    } else {
        force = 1000.0f * force;
    }
    return force;
}

/* The side grip of contact point `point` of machine `car`: its sideways slip (in the frame turned by
 * half the steering) is cancelled by a force (limited by the grip; beyond it the point slides), less
 * on ice, more on rough ground, none during a side attack. Adds the force to the machine and takes
 * `spin` (Car.angular_momentum_y before the points) partly out of its spin. */
/* @orig main_rel 0x000278B8 */
void coli_car_point_grip(Car* car, CarContactPoint* point, f32 spin) {
    Vec slip;
    Vec force;
    Vec world;
    Vec push;
    u32 sliding;
    u32 flags;
    f32 len;
    f32 kmh;
    f32 grip;
    f32 side;
    BOOL soft;
    BOOL steering;

    /* slip: the point's movement since the last frame, reversed (prev_pos - pos). */
    slip.x = point->prev_pos.x - point->pos.x;
    slip.y = point->prev_pos.y - point->pos.y;
    slip.z = point->prev_pos.z - point->pos.z;
    sliding = point->flags & CAR_CONTACT_FLAG_SCRAPE;
    mathutil_mtxA_push();
    {
        f32 yaw = -(car->input_steer * car->steer_thrust_angle + car->input_strafe * car->strafe_thrust_angle);
        f32 clamped;

        if (yaw < -45.0f) {
            clamped = -45.0f;
        } else if (yaw > 45.0f) {
            clamped = 45.0f;
        } else {
            clamped = yaw;
        }
        mathutil_mtxA_rotate_y((s16)((s16)(s32)(182.04445f * clamped) / 2));
    }
    /* The slip in the turned frame. */
    mathutil_mtxA_rigid_inv_tf_vec(&slip, &slip);
    /* kmh: 216 * |slip| / 1000 (for the grip fade below). */
    len = mathutil_sqrt(ppc_len2(slip.x, slip.y, slip.z));
    kmh = 216.0 * len / 1000.0;
    /* Start the grip force along the side axis and take the side slip. */
    force.y = 0.0f;
    force.x = 1.0f;
    force.z = 0.0f;
    side = slip.x;

    /* the grip limit */
    soft = FALSE;
    /* A strafe point that is not sliding gets the soft limit. */
    if (!sliding && (point->flags & CAR_CONTACT_FLAG_STRAFE)) {
        soft = TRUE;
    }
    /* Soft or grip_hold_timer: grip 20. */
    if (soft || car->grip_hold_timer != 0) {
        grip = 20.0f;
    } else {
        /* Otherwise use the machine grip limit, with slide-grip rules. */
        grip = car->grip_limit;
        /* With CAR_FLAG2_STRAFE_RAMP a sliding point with brake_frames < 30 takes slide_grip_limit (at most
         * grip_limit). */
        if (car->flags2 & CAR_FLAG2_STRAFE_RAMP) {
            if (sliding && car->brake_frames < 30) {
                grip = car->slide_grip_limit;
                if (grip > car->grip_limit) {
                    grip = car->grip_limit;
                }
            }
        } else if (sliding && car->brake_frames == 0) {
            /* A sliding point with no braking uses the slide limit. */
            grip = car->slide_grip_limit;
        }
    }
    /* Clear the strafe flag when the side slip is below slide_grip_limit. */
    if (fabsf(side) < car->slide_grip_limit) {
        point->flags &= ~CAR_CONTACT_FLAG_STRAFE;
    }
    /* Steering counts only when the point is sliding or the steer input is high. */
    steering = TRUE;
    if (!sliding && !(fabs(car->input_steer) > 0.7f)) {
        steering = FALSE;
    }
    /* Beyond the limit while steering: scrape and clamp the side slip. */
    if (fabsf(side) > grip && steering) {
        point->flags |= CAR_CONTACT_FLAG_SCRAPE;
        if (side < 0.0f) {
            grip = -grip;
        }
        side = grip;
    } else {
        /* Else a slip below FLT_EPSILON becomes 0 and SCRAPE is cleared. */
        if (fabs(side) < FLT_EPSILON) {
            side = 0.0f;
        }
        point->flags &= ~CAR_CONTACT_FLAG_SCRAPE;
    }

    /* Machine or wall hits, wall pushes and the side attack cancel the side grip. */
    flags = car->flags;
    if (flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_PUSH | CAR_FLAG_WALL_HIT | CAR_FLAG_SIDE_ATTACK)) {
        side = 0.0f;
    }
    /* Out of race cuts the side slip to a fifth. */
    if (flags & CAR_FLAG_OUT_OF_RACE) {
        side = side * 0.2f;
    } else if (flags & CAR_FLAG_NO_INPUT) {
        /* CAR_FLAG_NO_INPUT: times 0.01 * (wreck_kick_frames - 4), 0 .. 0.05. */
        f32 k = 0.01f * ((f32)car->wreck_kick_frames - 4.0f);
        f32 clamped;

        if (k < 0.0f) {
            clamped = 0.0f;
        } else if (k > 0.05f) {
            clamped = 0.05f;
        } else {
            clamped = k;
        }
        side = side * clamped;
    }
    /* strength = side * mass, scaled below. */
    if (0.0f != side) {
        f32 strength = side * car->mass;

        /* Weak grip (side_grip_strength < 0.1) without a hold: faded in below; else times side_grip_strength. */
        if (car->side_grip_strength < 0.1f && car->grip_hold_timer == 0) {
            /* A point on the ground without action Y: from 0.1 at kmh 0.2 towards side_grip_strength at kmh 0.8,
             * that change times 0.3 + 0.7 * |input_steer| (none when scraping, less while wall_bounce_timer runs);
             * else 0.1. */
            if (!(point->flags & CAR_CONTACT_FLAG_OFF) && !(flags & CAR_FLAG_ACTION_Y)) {
                f32 v = kmh;
                f32 fade = 1.0f - (f32)car->wall_bounce_timer / 20.0f;
                f32 k;

                if (kmh < 0.2f) {
                    v = 0.2f;
                } else if (kmh > 0.8f) {
                    v = 0.8f;
                }
                k = (v - 0.2f) / 0.6f * (car->side_grip_strength - 0.1f);
                if (point->flags & CAR_CONTACT_FLAG_SCRAPE) {
                    k = 0.0f;
                } else {
                    k = k * (0.3f + 0.7f * fabs(car->input_steer));
                }
                strength = strength * (0.1f + k * fade);
            } else {
                strength = strength * 0.1f;
            }
        } else {
            strength = strength * car->side_grip_strength;
        }
        /* slippery ground cuts the grip hard; dirt doubles it */
        if (car->flags3 & CAR_FLAG3_SLIPPERY) {
            strength = strength * 0.003f;
        } else if (car->flags3 & CAR_FLAG3_DIRT) {
            strength = strength * 2.0f;
        }
        /* rotate the side force into world space and add it to the point */
        force.z = force.z * strength;
        force.x = force.x * strength;
        force.y = force.y * strength;
        mathutil_mtxA_tf_vec(&force, &world);
        point->force.x = world.x + point->force.x;
        point->force.y = world.y + point->force.y;
        point->force.z = world.z + point->force.z;
        /* side_grip_force sums the strengths (0.6 of it for a scraping point). */
        if (point->flags & CAR_CONTACT_FLAG_SCRAPE) {
            strength = strength * 0.6f;
        }
        car->side_grip_force = car->side_grip_force + strength;
    }
    /* leave the steering frame */
    mathutil_mtxA_pop();

    /* The point's whole force (spring and grip) adds to the momentum. */
    push = point->force;
    car->momentum.x = push.x + car->momentum.x;
    car->momentum.y = push.y + car->momentum.y;
    car->momentum.z = push.z + car->momentum.z;
    /* Torque only while wall_bounce_timer is below 6 (it is set to 20 at a wall bounce). */
    if (car->wall_bounce_timer < 6) {
        coli_car_add_torque(car, &point->local_pos, &point->force);
    }
    /* the result is not used */
    mathutil_mtxA_rigid_inv_tf_vec(&push, &push);
    /* angular_momentum_y loses 0.125 * spin; a sliding point (no machine hit) scales spin by
     * slide_spin_damping first. */
    if (sliding && !(car->flags & CAR_FLAG_CAR_HIT)) {
        spin = spin * car->slide_spin_damping;
    }
    car->angular_momentum_y = car->angular_momentum_y - 0.125f * spin;
}

/* Moves Car.ground_point (the point below the machine) with the machine (not while CAR_FLAG_HELD). */
/* @orig main_rel 0x00027DE4 */
void coli_car_move_ground_point(Car* car) {
    if (!(car->flags & CAR_FLAG_HELD)) {
        Vec move;

        move.x = car->pos.x - car->prev_pos.x;
        move.y = car->pos.y - car->prev_pos.y;
        move.z = car->pos.z - car->prev_pos.z;
        car->ground_point.x = car->ground_point.x + move.x;
        car->ground_point.y = car->ground_point.y + move.y;
        car->ground_point.z = car->ground_point.z + move.z;
    }
}

/* Looks for the course below machine `car` (from its position, matrix A, 2000 down its up axis):
 * on success the up vector Car.ground_up becomes the surface normal and Car.ground_point the point found,
 * Car.ground_proximity 20 minus its distance below the machine, with the track node and the segment and
 * zone flags there; otherwise the machine has no ground (up = 0, 1, 0). Returns whether there is
 * ground. Courses 36 and 37 test with the track information shared by the four contact queries. */
/* @orig main_rel 0x00027E34 */
s32 coli_car_probe_ground(Car* car) {
    u32 hit_flags = 0x04060005u;
    s32 searched;
    s32 followed;
    ColiWork* work;
    Vec below;
    Vec origin;
    Vec normal;
    f32 t;
    s32 result;
    /* port: the console keeps these three on its stack and leaves ColiWork.car_query pointing at them when it
     * returns; the wall tests of all machines run later (car_update_event: coli_car_wall_response ->
     * coli_car_hit_body -> coli_track_seg_search_flat_banked) and still read that query on courses 36 and 37,
     * i.e. a dead stack frame. Natively they are static so the pointer stays valid and holds what this function
     * left there. */
    static ColiTrackQuery s_query;
    static ColiTrackInfo s_info;
    static ColiTrackInfo s_prev;

    searched = car_get_searched_node(car->index);
    followed = car_get_followed_node(car->index);
    if (searched < 0 || searched == followed) {
        hit_flags |= 0x00200000u;
    }
    car->ground_zone_flags = 0;
    work = coli_get_work();
    mathutil_mtxA_tf_point_xyz(&below, 0.0f, -2000.0f, 0.0f);
    coli_mtxa_get_translation(&origin);
    car->ground_point = below;
    if (stage_get_course() == 36 || stage_get_course() == 37) {
        s32 i;

        /* port: cleared on every use; the console sets only the fields used below */
        memset(&s_info, 0, sizeof(s_info));
        memset(&s_prev, 0, sizeof(s_prev));
        s_query.info = &s_info;
        s_query.prev = &s_prev;
        s_prev.count = 1;
        s_prev.segs[0] = car->track_queries[0]->query.prev->segs[0];
        s_query.prev->entry_flags[0] = car->track_queries[0]->query.prev->entry_flags[0];
        s_query.prev->node[0] = car->track_queries[0]->query.prev->node[0];
        s_query.info->count = 0;
        s_query.info->entry_flags[0] = car->track_queries[0]->query.info->entry_flags[0];
        for (i = 1; i < (s32)ARRAY_COUNT(car->track_queries); i++) {
            s_query.prev->entry_flags[0] &= car->track_queries[i]->query.prev->entry_flags[0];
            s_query.info->entry_flags[0] &= car->track_queries[i]->query.info->entry_flags[0];
        }
        /* as on the console, the work keeps pointing at this query afterwards */
        coli_get_work()->car_query = &s_query;
    }
    if (coli_car_ray_hit(car, &car->ground_point, &origin, &normal, hit_flags, &t) != 0) {
        t = 20.0f + (t - 2000.0f);
        if (t <= 0.0f && !(car->flags & CAR_FLAG_OFF_COURSE) && (work->hits[3].flags & COLI_SEG_SHAPE_CURVED) &&
            (hit_flags & 0x00200000u)) {
            if (!(work->hits[3].flags & COLI_SEG_FLAG_ROUND_OPEN) || stage_get_course() != 15) {
                t = FLT_EPSILON;
            }
        }
        car->ground_zone_flags = work->zone_flags;
    } else {
        t = 0.0f;
    }
    if (t <= 0.0f) {
        car->ground_up.x = 0.0f;
        result = 0;
        car->ground_up.y = 1.0f;
        car->ground_up.z = 0.0f;
        car->ground_point = origin;
        car->ground_proximity = 0.0f;
        car->ground_seg_flags = 0;
        car->ground_hit_flags = 0;
    } else {
        result = 1;
        car->ground_up = normal;
        car->ground_proximity = t;
        car->ground_node = work->hits[3].node;
        car->ground_node_t = work->hits[3].node_t;
        car->ground_seg_flags = work->segs[work->hits[3].branch].flags;
        car->ground_hit_flags = work->hits[3].flags;
    }
    return result;
}

/* The mines of the course (objects of touch kind COLI_TOUCH_OBJECT): when the machine runs into one it is
 * thrown off it (4 units away from the point it touched, around the machine's up axis), loses energy
 * (unless invincible), and the hit makes a sound, an effect and a jolt. */
/* @orig main_rel 0x00028184 */
void coli_car_hit_mines(Car* car) {
    Vec pos = car->pos;
    Vec move;
    Vec rel;
    Vec proj;
    Vec center;
    Vec delta;
    f32 len;
    f32 u;
    f32 sign;
    f32 dist;
    f32 height;
    f32 across;
    f32 along;
    f32 strength;

    mathutil_mtxA_push();
    if (coli_course_touch_objects(&pos, &car->prev_pos, COLI_TOUCH_OBJECT, car_get_track_node(car->index)) != 0) {
        move.x = car->pos.x - car->prev_pos.x;
        move.y = car->pos.y - car->prev_pos.y;
        move.z = car->pos.z - car->prev_pos.z;
        rel.x = pos.x - car->prev_pos.x;
        rel.y = pos.y - car->prev_pos.y;
        rel.z = pos.z - car->prev_pos.z;
        len = mathutil_sqrt(ppc_len2(move.x, move.y, move.z));

        /* the point of the movement nearest to where the machine was pushed */
        u = (ppc_dot3(move.x, move.y, move.z, rel.x, rel.y, rel.z)) / (len * len);
        proj.x = move.x * u;
        proj.y = move.y * u;
        proj.z = move.z * u;
        proj.x = proj.x + car->prev_pos.x;
        proj.y = proj.y + car->prev_pos.y;
        proj.z = proj.z + car->prev_pos.z;
        sign = (car->speed > 600.0f) ? 1.0f : -1.0f;

        rel.x = proj.x - pos.x;
        rel.y = proj.y - pos.y;
        rel.z = proj.z - pos.z;
        dist = mathutil_sqrt(ppc_len2(rel.x, rel.y, rel.z));
        height = dist * mathutil_vec_dot_normalized(&car->ground_up, &rel);
        center.x = car->ground_up.x * height;
        center.y = car->ground_up.y * height;
        center.z = car->ground_up.z * height;
        center.x = center.x + pos.x;
        center.y = center.y + pos.y;
        center.z = center.z + pos.z;
        rel.x = proj.x - center.x;
        rel.y = proj.y - center.y;
        rel.z = proj.z - center.z;
        across = mathutil_sqrt(ppc_len2(rel.x, rel.y, rel.z)) * 0.25f;
        along = sign * mathutil_sqrt(1.0f - across * across);
        across = mathutil_sqrt(1.0f - along * along);
        if (across > FLT_EPSILON) {
            mathutil_vec_set_len(&rel, &rel, across);
        } else {
            rel.x = 0.0f;
            rel.y = 0.0f;
            rel.z = 0.0f;
        }
        if (along > FLT_EPSILON) {
            mathutil_vec_set_len(&move, &move, along);
        } else {
            move.x = 0.0f;
            move.y = 0.0f;
            move.z = 0.0f;
        }
        move.x = rel.x + move.x;
        move.y = rel.y + move.y;
        move.z = rel.z + move.z;
        mathutil_vec_set_len(&move, &move, 4.0f);
        car->pos.x = move.x + center.x;
        car->pos.y = move.y + center.y;
        car->pos.z = move.z + center.z;

        /* the jolt */
        delta.x = car->pos.x - pos.x;
        delta.y = car->pos.y - pos.y;
        delta.z = car->pos.z - pos.z;
        mathutil_mtxA_from_mtx(car->orientation);
        mathutil_mtxA_rigid_inv_tf_vec(&delta, &delta);
        strength = mathutil_sqrt(ppc_len2(delta.x, delta.y, delta.z)) / 20.0f;
        {
            f32 volume;

            if (strength < 0.01f) {
                volume = 0.01f;
            } else if (strength > 0.6f) {
                volume = 0.6f;
            } else {
                volume = strength;
            }
            sound_car_scrape(car->index, volume);
        }
        mathutil_vec_set_len(&delta, &delta, 1200.0 / 216.0 * car->mass);
        car->local_push_x = car->local_push_x + 6.0f * delta.x;
        car->local_push_z = car->local_push_z + 2.0f * delta.z;
        mathutil_mtxA_tf_vec(&delta, &delta);
        car->momentum.x = delta.x + car->momentum.x;
        car->momentum.y = delta.y + car->momentum.y;
        car->momentum.z = delta.z + car->momentum.z;
        car->flags3 |= CAR_FLAG3_MINE_HIT;

        /* the damage */
        if (car->respawn_timer == 0 && car->no_damage_timer == 0) {
            f32 damage = 20.0f * car->damage_factor;
            f32 max;

            if (!(car->flags & CAR_FLAG_NOT_PLAYER) && damage > 20.0f) {
                damage = 20.0f;
            }
            max = 1.01f * (f32)car->energy_max;
            if (damage > max) {
                damage = max;
            }
            car->last_damage = damage;
            car->energy = car->energy - car->last_damage;
            if (car->energy < 0.0f) {
                if (!(car->flags & (CAR_FLAG_FINISHED | CAR_FLAG_NO_INPUT))) {
                    car->no_damage_timer = 60;
                }
                car->flags |= CAR_FLAG_NO_INPUT;
                car->energy = 0.0f;
                car->throttle_level = 0.0f;
            }
        }
        effect_car_bomb_hit(car->index, &proj, &delta, strength / 10.0f);
    }
    mathutil_mtxA_pop();
}

/* The course objects and zones machine `car` touches (coli_course_touch_objects kinds COLI_TOUCH_*;
 * the zones are those coli_car_probe_ground found under it) set its surface flags (Car.flags3):
 * CAR_FLAG3_PIT (and CAR_FLAG2_USED_PIT), CAR_FLAG3_DASH_PLATE (with CAR_FLAG_DASH_BOOST and
 * CAR_FLAG_DASH_START), CAR_FLAG3_DIRT, CAR_FLAG3_SLIPPERY, CAR_FLAG3_JUMP_PLATE, CAR_FLAG3_DAMAGE. */
/* @orig main_rel 0x00028660 */
void coli_car_touch_zones(Car* car) {
    u32 kinds = COLI_TOUCH_DASH_PLATE | COLI_TOUCH_DAMAGE;
    u32 zones;
    u32 touched;

    mathutil_mtxA_push();
    if (!(car->flags2 & CAR_FLAG2_LAUNCHED)) {
        kinds |= COLI_TOUCH_JUMP_PLATE;
    }
    zones = car->ground_zone_flags;
    if (!(zones & COLI_TRACK_SEG_ZONE_PIT)) {
        kinds |= COLI_TOUCH_PIT;
    }
    if (!(zones & COLI_TRACK_SEG_ZONE_SLIPPERY)) {
        kinds |= COLI_TOUCH_SLIPPERY;
    }
    if (!(zones & COLI_TRACK_SEG_ZONE_DIRT)) {
        kinds |= COLI_TOUCH_DIRT;
    }
    if (!(zones & COLI_TRACK_SEG_ZONE_DAMAGE)) {
        kinds |= COLI_TOUCH_DAMAGE;
    }
    if (car->flags & CAR_FLAG_AIRBORNE) {
        touched = 0;
    } else {
        touched = coli_course_touch_objects(&car->pos, &car->prev_pos, kinds, car_get_track_node(car->index));
    }
    if (touched & COLI_TOUCH_DASH_PLATE) {
        car->flags |= CAR_FLAG_DASH_BOOST | CAR_FLAG_DASH_START;
        car->flags3 |= CAR_FLAG3_DASH_PLATE;
    }
    if ((car->ground_zone_flags & COLI_TRACK_SEG_ZONE_PIT) || (touched & COLI_TOUCH_PIT)) {
        if (!(car->flags & CAR_FLAG_NO_INPUT)) {
            car->flags2 |= CAR_FLAG2_USED_PIT;
            car->flags3 |= CAR_FLAG3_PIT;
        }
    }
    if (!(car->flags & CAR_FLAG_BOOSTING)) {
        if ((car->ground_zone_flags & COLI_TRACK_SEG_ZONE_DIRT) || (touched & COLI_TOUCH_DIRT)) {
            car->flags3 |= CAR_FLAG3_DIRT;
        }
    }
    if ((car->ground_zone_flags & COLI_TRACK_SEG_ZONE_SLIPPERY) || (touched & COLI_TOUCH_SLIPPERY)) {
        car->flags3 |= CAR_FLAG3_SLIPPERY;
    }
    if (touched & COLI_TOUCH_JUMP_PLATE) {
        car->flags3 |= CAR_FLAG3_JUMP_PLATE;
    }
    if ((car->ground_zone_flags & COLI_TRACK_SEG_ZONE_DAMAGE) || (touched & COLI_TOUCH_DAMAGE)) {
        car->flags3 |= CAR_FLAG3_DAMAGE;
    }
    mathutil_mtxA_pop();
}

/* The timers of the spin attack (Car.spin_attack_turn: the remaining turn, 0x10000 a full turn, turned
 * Car.spin_attack_step per frame and slowing down over the last two turns; Car.spin_attack_dir the direction) and of
 * the side attack (Car.side_attack_timer: 6 when it starts, counted down, it ends at 1; a machine or wall hit of the
 * frame before or the accelerator below 0.5 ends it early). Both need 300 km/h, a running spin cancels the side
 * attack, a running side attack the spin. */
/* @orig main_rel 0x000287E8 */
static void coli_car_update_attacks(Car* car) {
    /* Below 300 km/h no new spin attack (a running one goes on) and no side attack. */
    if (car->speed < 300.0f) {
        if ((u32)car->spin_attack_turn == 0) {
            car->flags &= ~CAR_FLAG_SPIN_ATTACK;
        }
        car->flags &= ~CAR_FLAG_SIDE_ATTACK;
    }
    if (car->side_attack_timer != 0) {
        car->flags &= ~CAR_FLAG_SPIN_ATTACK;
    }
    if (car->flags & CAR_FLAG_SPIN_ATTACK) {
        u32 left = (u32)car->spin_attack_turn;

        if (left == 0) {
            car->spin_attack_turn = 0x40000;
            car->spin_attack_step = 0x1000;
            /* Direction follows the steer input. */
            if (car->input_steer > 0.0f) {
                car->spin_attack_dir = 0;
            } else {
                car->spin_attack_dir = 1;
            }
        } else if (left > (u16)car->spin_attack_step) {
            car->spin_attack_turn = (s32)(left - (u16)car->spin_attack_step);
            if ((u32)car->spin_attack_turn < 0x20000u) {
                car->spin_attack_step = (s16)((u16)car->spin_attack_step - 0x41);
                if ((u16)car->spin_attack_step < 0x50) {
                    car->spin_attack_step = 0x50;
                }
            }
        } else {
            car->spin_attack_turn = 0;
            car->spin_attack_step = 0;
            car->flags &= ~CAR_FLAG_SPIN_ATTACK;
        }
        car->flags &= ~CAR_FLAG_SIDE_ATTACK;
    } else {
        car->spin_attack_turn = 0;
    }
    if (car->flags & CAR_FLAG_SIDE_ATTACK) {
        u8 timer = car->side_attack_timer;

        if (timer == 0) {
            car->side_attack_timer = 6;
        } else if (timer == 1) {
            car->flags &= ~CAR_FLAG_SIDE_ATTACK;
        } else {
            car->side_attack_timer = timer - 1;
        }
        if ((car->flags & (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_HIT)) || car->input_accel < 0.5f) {
            car->flags &= ~CAR_FLAG_SIDE_ATTACK;
            car->side_attack_timer = 1;
        }
    } else {
        car->side_attack_timer = 0;
    }
    if (car->unk_4C4 != 0) {
        car->unk_4C4--;
    }
    /* No attack running: attack_kos = 0. */
    if (!(car->flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK))) {
        car->attack_kos = 0;
    }
}

/* The start of the physics frame of machine `car` (coli_car_update): clears the per-frame flags, applies
 * the course objects and zones it touches, keeps the previous transform (Car.prev_orientation, prev_pos) and the
 * previous contact points, finds the ground under the contact points (`*out_grounded` whether a surface
 * normal was found, `*out_normal` that normal), counts the frames in the air (Car.air_frames,
 * CAR_FLAG_AIRBORNE, CAR_FLAG_AIRBORNE_LONG, CAR_FLAG_LANDED), refills the energy in the pit areas, computes the
 * speed and advances the attack and other timers. */
/* @orig main_rel 0x000289B4 */
static void coli_car_pre_update(Car* car, s32* out_grounded, Vec* out_normal) {
    BOOL was_on_dash_plate;
    BOOL all_off;
    f32 angle;
    s32 i;

    if (car->flags & CAR_FLAG_HELD) {
        car->input_steer = 0.0f;
        car->input_pitch = 0.0f;
        car->input_brake = 0.0f;
        car->input_strafe = 0.0f;
        car->flags &= ~(CAR_FLAG_SIDE_ATTACK | CAR_FLAG_ACTION_Y | CAR_FLAG_SPIN_ATTACK);
    }
    car->flags &= ~(CAR_FLAG_JUST_FELL | CAR_FLAG_DASH_START | CAR_FLAG_BURNER_FLASH_LONG | CAR_FLAG_BURNER_FLASH |
                    CAR_FLAG_NEW_LAP | CAR_FLAG_LANDED | CAR_FLAG_AIRBORNE_LONG | CAR_FLAG_AIRBORNE);
    was_on_dash_plate = (car->flags3 & CAR_FLAG3_DASH_PLATE) != 0;
    car->flags2 &= ~(CAR_FLAG2_WRECK_EXPLODE | CAR_FLAG2_WALL_DAMAGE);
    car->flags3 = 0;
    if (!(car->flags & CAR_FLAG_RACE_OVER)) {
        coli_car_touch_zones(car);
    }
    if (was_on_dash_plate) {
        car->flags &= ~CAR_FLAG_DASH_START;
    }

    /* the previous frame */
    mathutil_mtxA_from_mtx(car->prev_orientation);
    mathutil_scratch()->mtxa[0][3] = car->prev_pos.x;
    mathutil_scratch()->mtxa[1][3] = car->prev_pos.y;
    mathutil_scratch()->mtxa[2][3] = car->prev_pos.z;
    mathutil_mtx_copy(car->orientation, car->prev_orientation);
    car->car_hit_sweep_start = car->pos;
    car->prev_pos = car->car_hit_sweep_start;
    for (i = 0; i < (s32)ARRAY_COUNT(car->contact_points); i++) {
        CarContactPoint* point = &car->contact_points[i];

        coli_car_point_prev_contact(car, point);
        if (point->flags & CAR_CONTACT_FLAG_SCRAPE) {
            car->contact_points[0].flags |= CAR_CONTACT_FLAG_SCRAPE;
            car->contact_points[1].flags |= CAR_CONTACT_FLAG_SCRAPE;
            car->contact_points[2].flags |= CAR_CONTACT_FLAG_SCRAPE;
            car->contact_points[3].flags |= CAR_CONTACT_FLAG_SCRAPE;
        }
    }

    /* the ground */
    mathutil_mtxA_from_mtx(car->orientation);
    mathutil_scratch()->mtxa[0][3] = car->pos.x;
    mathutil_scratch()->mtxa[1][3] = car->pos.y;
    mathutil_scratch()->mtxa[2][3] = car->pos.z;
    if (car->flags & CAR_FLAG_STARTED) {
        *out_grounded = coli_car_ground_contact(car, out_normal);
    } else {
        *out_grounded = 0;
    }
    all_off = TRUE;
    for (i = 0; i < (s32)ARRAY_COUNT(car->wall_corners); i++) {
        if (!(car->contact_points[i].flags & CAR_CONTACT_FLAG_OFF)) {
            all_off = FALSE;
        }
        coli_car_corner_save_pos(car, &car->wall_corners[i]);
    }
    if (all_off) {
        car->flags |= CAR_FLAG_AIRBORNE;
        if (car->air_frames < 180) {
            car->air_frames++;
        }
        if (car->air_frames > 10) {
            car->flags |= CAR_FLAG_AIRBORNE_LONG;
        }
    } else {
        if (car->air_frames != 0) {
            car->flags |= CAR_FLAG_LANDED;
        }
        car->air_frames = 0;
        car->flags &= ~CAR_FLAG_AIRBORNE_LONG;
        car->flags2 &= ~CAR_FLAG2_LAUNCHED;
    }
    car->side_grip_force = 0.0f;
    car->local_push_x = car->local_push_x * 0.8f;
    car->local_push_z = car->local_push_z * 0.9f;
    if (car->flags & CAR_FLAG_STARTED) {
        if (car->drive_frames != 255) {
            car->drive_frames++;
        }
    }
    if ((car->flags & CAR_FLAG_FINISHED) || (car->flags3 & CAR_FLAG3_PIT)) {
        car->energy = car->energy + 1.1111112f;
        if (car->energy > (f32)car->energy_max) {
            car->energy = (f32)car->energy_max;
        }
    }
    car->speed =
        (f32)(216.0 * (mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass));
    if ((car->flags & CAR_FLAG_OUT_OF_RACE) && !(car->flags & CAR_FLAG_AIRBORNE)) {
        if (car->speed < 10.0f) {
            car->momentum.x = 0.0f;
            car->momentum.y = 0.0f;
            car->momentum.z = 0.0f;
        } else {
            car->momentum.x = car->momentum.x * 0.9f;
            car->momentum.y = car->momentum.y * 0.9f;
            car->momentum.z = car->momentum.z * 0.9f;
        }
    }
    coli_car_update_attacks(car);
    if (car->car_hit_grace_timer != 0) {
        car->car_hit_grace_timer--;
    } else if (car->flags & CAR_FLAG_CAR_HIT) {
        car->car_hit_grace_timer = 6;
    }
    if (car->no_damage_timer != 0) {
        car->no_damage_timer--;
    }

    /* the momentum in the machine's frame, and in the frame turned by the steering */
    mathutil_mtxA_rigid_inv_tf_vec(&car->momentum, &car->local_momentum);
    mathutil_mtxA_push();
    angle = -(car->input_steer * car->steer_thrust_angle + car->input_strafe * car->strafe_thrust_angle);
    if (angle < -45.0f) {
        angle = -45.0f;
    } else if (angle > 45.0f) {
        angle = 45.0f;
    }
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * angle));
    mathutil_mtxA_rigid_inv_tf_vec(&car->momentum, &car->steer_frame_momentum);
    car->steer_frame_momentum.y = 0.0f;
    mathutil_mtxA_pop();

    car->frame_start_pos = car->pos;
    car->frames_since_reset++;
    if (car->strafe_tap != 0) {
        s32 count = (car->strafe_tap & 0xF) - 1;

        if (count != 0) {
            car->strafe_tap = (u8)((car->strafe_tap & 0xF0) | count);
        } else {
            car->strafe_tap = 0;
        }
    }
    car->ahead_dir.x = 10000.0f;
    car->ahead_dir.y = 0.0f;
    car->ahead_dir.z = 0.0f;
    if (car->ahead_lock_timer != 0) {
        car->ahead_lock_timer--;
    }
    if (car->ko_frames != 0) {
        if (car->ko_frames < 120) {
            car->ko_frames++;
        } else {
            car->ko_frames = 0;
        }
    }
}

/* Turns matrix A by the angular momentum `spin` of machine `car` (in its frame; `extra_y` added to the
 * y part): the x and z parts lose a dead zone of 3, each part is divided by the machine's inertia
 * (Car.inertia) and the result is a rotation about that axis by its length (radians). */
/* @orig main_rel 0x00028F08 */
static void coli_car_apply_spin(Car* car, const Vec* spin, f32 extra_y) {
    Vec axis;
    Quaternion q;
    Mtx rot;
    f32 len;

    axis.x = spin->x;
    axis.y = spin->y + extra_y;
    axis.z = spin->z;
    if (axis.x > 3.0f) {
        axis.x = axis.x - 3.0f;
    } else if (axis.x < -3.0f) {
        axis.x = axis.x + 3.0f;
    } else {
        axis.x = 0.0f;
    }
    if (axis.z > 3.0f) {
        axis.z = axis.z - 3.0f;
    } else if (axis.z < -3.0f) {
        axis.z = axis.z + 3.0f;
    } else {
        axis.z = 0.0f;
    }
    axis.x = axis.x / car->inertia_x;
    axis.y = axis.y / car->inertia_y;
    axis.z = axis.z / car->inertia_z;
    len = mathutil_sqrt(ppc_len2(axis.x, axis.y, axis.z));
    /* port: the console builds the quaternion over the axis in the same stack slot */
    mathutil_quat_from_axis_angle(&q, &axis, (s16)(s32)(10430.378f * len));
    mathutil_mtxA_push();
    mathutil_mtxA_from_quat(&q);
    mathutil_mtxA_to_mtx(rot);
    mathutil_mtxA_pop();
    mathutil_mtxA_mult_right(rot);
}

/* Adds the torque of force `force` (world space; turned into the machine's frame by matrix A) applied at
 * `local_point` (machine frame) to the angular momentum Car.angular_momentum of machine `car`. The body of
 * coli_car_add_torque, which the console also inlines into coli_car_kick_spin. */
static inline void coli_car_add_torque_inline(Car* car, const Vec* local_point, const Vec* force) {
    Vec p;
    Vec f;
    Vec torque;

    p = *local_point;
    mathutil_mtxA_rigid_inv_tf_vec(force, &f);
    torque.x = ppc_fnmsubs(p.z, f.y, p.y * f.z);
    torque.y = ppc_fnmsubs(p.x, f.z, p.z * f.x);
    torque.z = ppc_fnmsubs(p.y, f.x, p.x * f.y);
    car->angular_momentum.x = car->angular_momentum.x + torque.x;
    car->angular_momentum.y = car->angular_momentum.y + torque.y;
    car->angular_momentum.z = car->angular_momentum.z + torque.z;
}

/* Adds the torque of force `force` (world space; turned into the machine's frame by matrix A) applied at
 * `local_point` (machine frame) to the angular momentum Car.angular_momentum of machine `car`. */
/* @orig main_rel 0x00029044 */
static void coli_car_add_torque(Car* car, const Vec* local_point, const Vec* force) {
    coli_car_add_torque_inline(car, local_point, force);
}

/* Gravity and levelling of machine `car` (matrix A is its orientation; the result is stored in
 * Car.orientation): pulls its momentum along -Car.ground_up (the course up vector) by its weight times a
 * factor (1.8 .. 2.1 from the weight, then 1.3; in the air 1.8 instead for the computer machines, and 0.6
 * instead for every machine while Car.ground_proximity is 0, which coli_car_probe_ground sets when it finds
 * no ground), and turns the machine towards that up vector: in the air its axis (0, cos, sin) of the
 * pitch Car.air_pitch (degrees) by up to 15 (50 with Car.ground_seg_flags bits 0x01800000) degrees, on the ground
 * when it leans more than about 45 degrees by up to 40 degrees. */
/* @orig main_rel 0x000290E8 */
static void coli_car_apply_gravity(Car* car) {
    f32 mass = car->mass;
    f32 g;
    f32 pull;
    Vec grav;

    /* factor 1.5 + weight / 4000; below 1.8 it becomes 3.6 minus it, above 2.0 it is 2.0. */
    g = 1.5f + mass / 4000.0f;
    if (g < 1.8f) {
        g = (f32)(3.6 - g);
    } else if (g > 2.0f) {
        g = 2.0f;
    }
    /* x 1.3; in the air x 1.8 for non-players, x 0.6 with ground_proximity <= 0. */
    if (car->flags & CAR_FLAG_AIRBORNE) {
        if (car->ground_proximity > 0.0f) {
            if (car->flags & CAR_FLAG_NOT_PLAYER) {
                g = g * 1.8f;
            } else {
                g = g * 1.3f;
            }
        } else {
            g = g * 0.6f;
        }
    } else {
        g = g * 1.3f;
    }
    /* momentum += ground_up * (-0.09 * weight * factor): a pull against the course up vector. */
    pull = 10.0f * -(0.0090000005f * mass) * g;
    grav.x = car->ground_up.x * pull;
    grav.y = car->ground_up.y * pull;
    grav.z = car->ground_up.z * pull;
    car->momentum.x = car->momentum.x + grav.x;
    car->momentum.y = car->momentum.y + grav.y;
    car->momentum.z = car->momentum.z + grav.z;

    /* In the air: up = matrix A applied to (0, cos, sin) of air_pitch, turned towards the course up vector. */
    if (car->flags & CAR_FLAG_AIRBORNE) {
        f32 sin_cos[2];
        Vec up;
        f32 dot;

        mathutil_sin_cos_v((s16)(s32)(182.04445f * car->air_pitch), sin_cos);
        mathutil_mtxA_tf_vec_xyz(&up, 0.0f, sin_cos[1], sin_cos[0]);
        dot = mathutil_vec_dot_normalized(&up, &car->ground_up);
        /* Only rotate when the pitch axis is far enough from the course up vector. */
        if (dot < 0.992f) {
            f32 align = dot + 0.008f;
            f32 max_deg;
            Vec axis;
            Quaternion q;
            Mtx prev;

            if (car->ground_seg_flags & 0x01800000u) {
                max_deg = 50.0f;
            } else {
                max_deg = 15.0f;
            }
            /* The turn axis: up x the course up vector. */
            axis.x = ppc_fnmsubs(up.z, car->ground_up.y, up.y * car->ground_up.z);
            axis.y = ppc_fnmsubs(up.x, car->ground_up.z, up.z * car->ground_up.x);
            axis.z = ppc_fnmsubs(up.y, car->ground_up.x, up.x * car->ground_up.y);
            /* Axis shorter than 0.1 or align below 0.008: only an upside-down machine gets another axis. */
            if (mathutil_sqrt(ppc_len2(axis.x, axis.y, axis.z)) < 0.1f || align < 0.008f) {
                Vec y_axis;

                mathutil_mtxA_tf_vec_xyz(&y_axis, 0.0f, 1.0f, 0.0f);
                if (!(mathutil_vec_dot_normalized(&y_axis, &car->ground_up) > 0.0f)) {
                    /* upside down: turn about the machine's z axis, away from its x axis */
                    Vec x_axis;

                    x_axis.x = g_mtxa[0][0];
                    x_axis.y = g_mtxa[1][0];
                    x_axis.z = g_mtxa[2][0];
                    axis.x = g_mtxa[0][2];
                    axis.y = g_mtxa[1][2];
                    axis.z = g_mtxa[2][2];
                    if (mathutil_vec_dot_normalized(&car->ground_up, &x_axis) > 0.0) {
                        axis.x = -axis.x;
                        axis.y = -axis.y;
                        axis.z = -axis.z;
                    }
                }
            }
            /* align: 0 below 0, else squared; the turn is max_deg * (1 - align). */
            if (align < 0.0) {
                align = 0.0f;
            } else {
                align = align * align;
            }
            mathutil_quat_from_axis_angle(&q, &axis, (s16)(s32)(182.04445f * (max_deg * (1.0f - align))));
            mathutil_mtxA_to_mtx(prev);
            mathutil_mtxA_from_quat(&q);
            mathutil_mtxA_mult_right(prev);
        }
        mathutil_mtxA_to_mtx(car->orientation);
    } else {
        /* Ground case: level the machine toward ground_up when it leans too far. */
        Vec y_axis;
        f32 dot;

        mathutil_mtxA_tf_vec_xyz(&y_axis, 0.0f, 1.0f, 0.0f);
        dot = mathutil_vec_dot_normalized(&y_axis, &car->ground_up);
        /* Only level when the machine leans more than about 45 degrees. */
        if (dot < 0.7f) {
            f32 align;
            Vec axis;
            Quaternion q;
            Mtx prev;
            s16 angle;

            /* The turn: 40 degrees * (1 - dot / 0.7), 40 when dot < 0. */
            if (dot < 0.0) {
                align = 0.0f;
            } else {
                align = dot / 0.7f;
            }
            angle = (s16)(s32)(182.04445f * (40.0f * (1.0f - align)));
            /* about y axis x the course up vector. */
            axis.x = ppc_fnmsubs(y_axis.z, car->ground_up.y, y_axis.y * car->ground_up.z);
            axis.y = ppc_fnmsubs(y_axis.x, car->ground_up.z, y_axis.z * car->ground_up.x);
            axis.z = ppc_fnmsubs(y_axis.y, car->ground_up.x, y_axis.x * car->ground_up.y);
            mathutil_quat_from_axis_angle(&q, &axis, angle);
            mathutil_mtxA_to_mtx(prev);
            mathutil_mtxA_from_quat(&q);
            mathutil_mtxA_mult_right(prev);
        }
        mathutil_mtxA_to_mtx(car->orientation);
    }
}

/* The air resistance of machine `car`: below 2 km/h it stops (momentum and Car.drag 0), above 9990 km/h
 * its momentum is cut to 46.25. Otherwise the part of the momentum across the course up vector
 * Car.ground_up gets a drag of 8 * speed^2 (per weight; in the air less while the nose points down,
 * Car.drag keeps it) and the part along it a damping of drag * its share (scaled down for machines
 * lighter than 1100, 0.5 with CAR_FLAG_BOOSTING, 0.6 else, more in the air with the nose up); the drag
 * fades in over the frames of Car.wreck_kick_frames (from 4 to 104). */
/* @orig main_rel 0x000294D0 */
static void coli_car_apply_drag(Car* car) {
    f32 speed;
    f32 up_share;
    f32 nose_up;
    f32 along;
    f32 drag;
    f32 damp;
    Vec fwd;
    Vec part;
    Vec force;

    speed = mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass;
    /* Below 2 km/h, stop the machine and clear drag. */
    if (216.0 * speed < 2.0) {
        car->momentum.x = 0.0f;
        car->momentum.y = 0.0f;
        car->momentum.z = 0.0f;
        car->drag = 0.0f;
        return;
    }
    /* Above 9990 km/h, cap the momentum length. */
    if (216.0 * speed > 9990.0) {
        mathutil_vec_set_len(&car->momentum, &car->momentum, 46.25f);
        return;
    }
    /* Split momentum into the part along the course up vector and the rest. */
    up_share = mathutil_vec_dot_normalized(&car->ground_up, &car->momentum);
    mathutil_mtxA_tf_vec_xyz(&fwd, 0.0f, 0.0f, -1.0f);
    nose_up = mathutil_vec_dot_normalized(&car->ground_up, &fwd);
    along = car->mass * (up_share * speed);
    drag = speed * (8.0f * speed);
    part.x = car->ground_up.x * along;
    part.y = car->ground_up.y * along;
    part.z = car->ground_up.z * along;
    force.x = car->momentum.x - part.x;
    force.y = car->momentum.y - part.y;
    force.z = car->momentum.z - part.z;
    /* In the air, cut drag when the nose points down. */
    if (car->flags & CAR_FLAG_AIRBORNE) {
        if (nose_up < 0.0f) {
            nose_up = 1.0f + nose_up;
            if (nose_up < 0.0f) {
                nose_up = 0.0f;
            }
            drag = drag * nose_up;
        } else {
            nose_up = nose_up + 1.0f;
        }
    }
    mathutil_vec_set_len(&force, &force, drag);
    car->drag = drag;
    /* Light machines get a weaker up-share. */
    if (car->mass < 1100.0f) {
        f32 w = car->mass / 1100.0f;

        up_share = up_share * (w * w);
    }
    /* Scale the up-share damping by boost and air state. */
    if (!(car->flags & CAR_FLAG_BOOSTING) && (car->flags & CAR_FLAG_AIRBORNE)) {
        if (up_share < 0.0f && nose_up > 0.8f) {
            up_share = up_share * (0.6f + 4.0f * (nose_up - 0.8f));
        } else {
            up_share = up_share * 0.6f;
        }
    } else if (car->flags & CAR_FLAG_BOOSTING) {
        up_share = up_share * 0.5f;
    } else {
        up_share = up_share * 0.6f;
    }
    damp = drag * up_share;
    part.x = car->ground_up.x * damp;
    part.y = car->ground_up.y * damp;
    part.z = car->ground_up.z * damp;
    force.x = part.x + force.x;
    force.y = part.y + force.y;
    force.z = part.z + force.z;
    /* Fade the force in over the wreck kick frames. */
    if (car->wreck_kick_frames != 0) {
        f32 fade = 0.01f * ((f32)car->wreck_kick_frames - 4.0f);

        if (fade < 0.0f) {
            fade = 0.0f;
        } else if (fade > 1.0f) {
            fade = 1.0f;
        }
        force.x = force.x * fade;
        force.y = force.y * fade;
        force.z = force.z * fade;
    }
    car->momentum.x = car->momentum.x - force.x;
    car->momentum.y = car->momentum.y - force.y;
    car->momentum.z = car->momentum.z - force.z;
}

/* The pitch of machine `car` in the air (Car.air_pitch, degrees, -50..60; 0 on the ground or before the
 * machine has been on the course for 60 frames): steering (twice its size, unless
 * CAR_FLAG2_LAUNCHED) or the pitch input (4 times it while steering little, else twice it times the
 * room left up to 2; doubled while CAR_FLAG_BOOSTING without CAR_FLAG_DASH_BOOST) changes it, longer flights
 * (Car.air_frames above 60 frames) tip the nose down faster, Car.ground_seg_flags bits 0x01800000 slow it down. */
/* @orig main_rel 0x00029800 */
static void coli_car_update_pitch(Car* car) {
    BOOL active = FALSE;
    f32 delta;

    if (car->drive_frames > 60 && (car->flags & CAR_FLAG_AIRBORNE)) {
        active = TRUE;
    }
    if (active) {
        delta = (f32)(2.0 * fabsf(car->input_steer));
        if (car->flags2 & CAR_FLAG2_LAUNCHED) {
            delta = 0.0f;
        }
        if (delta < 0.1f) {
            delta = delta + 4.0f * car->input_pitch;
        } else {
            delta = (f32)(delta + (f64)(2.0f * car->input_pitch) * fabsf(2.0f - delta));
            if ((car->flags & CAR_FLAG_BOOSTING) && !(car->flags & CAR_FLAG_DASH_BOOST)) {
                delta = delta * 2.0f;
            }
        }
        if (car->air_frames > 60) {
            f32 flight = (f32)(s32)(car->air_frames - 60) / 120.0f;

            if (flight > 1.0f) {
                flight = 1.0f;
            }
            flight = 0.3f * flight;
            delta = delta * (1.0f + flight);
            delta = delta + flight;
        }
        if (car->ground_seg_flags & 0x01800000u) {
            delta = delta * 0.3f;
        }
        car->air_pitch = car->air_pitch + delta;
        if (car->air_pitch < -50.0f) {
            car->air_pitch = -50.0f;
        } else if (car->air_pitch > 60.0f) {
            car->air_pitch = 60.0f;
        }
    } else {
        car->air_pitch = 0.0f;
    }
}

/* Car.view_orientation: matrix A turned about x by the pitch of the machine's contact points (the z of the
 * back points against the front ones: 30 degrees per unit of difference, at most 0.2). */
/* @orig main_rel 0x00029968 */
void coli_car_update_view_orientation(Car* car) {
    f32 diff;
    f32 pitch;

    mathutil_mtxA_push();
    diff = car->contact_points[2].local_pos.z / -car->contact_points[0].local_pos.z - 1.0f;
    if (diff < -0.2f) {
        pitch = -0.2f;
    } else if (diff > 0.2f) {
        pitch = 0.2f;
    } else {
        pitch = diff;
    }
    mathutil_mtxA_rotate_x((s16)(s32)(182.04445f * (30.0f * pitch)));
    mathutil_mtxA_to_mtx(car->view_orientation);
    mathutil_mtxA_pop();
}

/* The bits of a float as an integer (the console reads the stored float as a word). */
static inline u32 coli_f32_bits(f32 x) {
    union {
        f32 f;
        u32 u;
    } v;

    v.f = x;
    return v.u;
}

/* The transform of the body of machine `car` (Car.body_mtx, what is drawn and what the pilot sits in), from
 * matrix A (its orientation, normalised and stored in Car.orientation): a hovering bob (Car.bob_level, larger at
 * low Car.throttle_level and while the machine settles on the course), Car.view_orientation
 * (coli_car_update_view_orientation), the turn by Car.wreck_turn, then - unless CAR_FLAG2_WRECK_BODY keeps the last
 * one - the yaw Car.body_yaw, the banking from the steering, the strafe (Car.strafe_roll) and the yaw spin and the
 * pitch and roll of the pushes on the machine (Car.local_push_z, Car.local_push_x), smoothed through the quaternion
 * Car.body_rotation, and the spin attack turn;
 * a shake from the drag (Car.drag), the lift Car.boost_lift (CAR_FLAG_BOOSTING), a jitter on CAR_FLAG3_DIRT
 * surfaces and the scale of generic machines. */
/* @orig main_rel 0x00029A0C */
static void coli_car_update_body_mtx(Car* car) {
    f32 bob;
    f32 bob_roll;
    f32 lift;
    f32 shake;
    Vec pos;
    u32 noise;
    struct SelMachineModel* model;

    /* Ease the hover bob toward its target, scaled down while the machine settles. */
    if (car->throttle_level > 2.0f) {
        bob = 0.0f;
    } else {
        bob = (2.0f - car->throttle_level) * 0.5f;
    }
    if (car->drive_frames < 90) {
        bob = bob * ((f32)car->drive_frames / 90.0f);
    }
    car->bob_level = car->bob_level + 0.05f * (bob - car->bob_level);
    bob = car->bob_level;
    /* Turn the smoothed bob into roll and lift offsets. */
    bob_roll = (f32)(s16)(s32)(182.04445f * (0.5f * (bob * mathutil_sin((s16)(g_frame_counter * 0x109)))));
    lift = 0.006f * (bob * mathutil_sin((s16)(g_frame_counter * 0x1A3)));
    /* Custom machines (machine > 40) get up to 0.5 more lift in the first 90 drive frames. */
    if (car->drive_frames < 90 && car->machine > 40) {
        lift = lift + 0.5f * (1.0f - (f32)car->drive_frames / 90.0f);
    }
    /* Build the body position from the lift/bob offset and the machine position. */
    mathutil_mtxA_tf_vec_xyz(&pos, 0.0f, lift - 0.2f * bob, 0.0f);
    pos.x = pos.x + car->pos.x;
    pos.y = pos.y + car->pos.y;
    pos.z = pos.z + car->pos.z;
    /* Normalise the basis and clear the translation before storing orientation. */
    mathutil_mtxA_normalize_basis();
    mathutil_scratch()->mtxa[0][3] = 0.0f;
    mathutil_scratch()->mtxa[1][3] = 0.0f;
    mathutil_scratch()->mtxa[2][3] = 0.0f;
    mathutil_mtxA_to_mtx(car->orientation);
    /* Then the view orientation and the turn by wreck_turn (z, y, x). */
    coli_car_update_view_orientation(car); /* inlined on the console */
    mathutil_mtxA_rotate_z((s16)(s32)(10430.378f * (car->wreck_turn.z / car->inertia_z)));
    mathutil_mtxA_rotate_y((s16)(s32)(10430.378f * (car->wreck_turn.y / car->inertia_y)));
    mathutil_mtxA_rotate_x((s16)(s32)(10430.378f * (car->wreck_turn.x / car->inertia_x)));
    mathutil_mtxA_push();
    /* Push it; with CAR_FLAG2_WRECK_BODY the stored body matrix is kept. */
    if (car->flags2 & CAR_FLAG2_WRECK_BODY) {
        mathutil_mtxA_from_mtx(car->body_mtx);
    } else {
        f32 speed;
        s32 roll;
        f32 bank_left;
        f32 pitch;
        f32 side;
        Quaternion q;
        Mtx rot;

        /* A rotation from identity: yaw body_yaw (eased, started machines only), roll from the yaw spin
         * times the speed plus strafe_roll. */
        mathutil_mtxA_push();
        mathutil_mtxA_from_identity();
        if (car->flags & CAR_FLAG_STARTED) {
            car->body_yaw = car->body_yaw + 0.05f * (car->body_yaw_target - car->body_yaw);
            mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * car->body_yaw));
        }
        speed = (f32)(mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass /
                      (1000.0 / 216.0));
        car->strafe_roll =
            (s16)(s32)(182.04445f * (car->strafe_thrust_angle / 15.0f * (-5.0f * car->strafe_bank * speed)));
        roll = (s16)(s32)(10430.378f * (speed * (4.5f * (car->angular_momentum.y / car->inertia_y))));
        roll = roll + car->strafe_roll;
        bank_left = 1.0f - (f32)(roll < 0 ? -roll : roll) / 3640.0f;
        if (bank_left < 0.0f) {
            bank_left = 0.0f;
        }
        pitch = bank_left * (0.7f * (car->local_push_z / car->inertia_x));
        side = 2.5f * (car->local_push_x / car->inertia_z);
        /* Clamp the pitch and side push from the machine's local pushes. */
        if (pitch > 0.3f) {
            pitch = 0.3f;
        } else if (pitch < -0.3f) {
            pitch = -0.3f;
        }
        if (side > 0.5f) {
            side = 0.5f;
        } else if (side < -0.5f) {
            side = -0.5f;
        }
        mathutil_mtxA_rotate_x((s16)(s32)(10430.378f * pitch));
        roll = roll + (s16)(s32)(10430.378f * -side);
        if (roll > 0x238E) {
            roll = 0x238E;
        } else if (roll < -0x238E) {
            roll = -0x238E;
        }
        /* Smooth the body rotation, then apply the spin attack turn. */
        mathutil_mtxA_rotate_z((s16)(s32)((f32)roll + bob_roll));
        mathutil_mtxA_to_quat(&q);
        mathutil_quat_slerp(&car->body_rotation, &car->body_rotation, &q, 0.2f);
        mathutil_mtxA_from_quat(&car->body_rotation);
        mathutil_mtxA_to_mtx(rot);
        mathutil_mtxA_pop();
        mathutil_mtxA_mult_right(rot);
        if ((u32)car->spin_attack_turn != 0) {
            if (car->spin_attack_dir != 0) {
                mathutil_mtxA_rotate_y((s16)-car->spin_attack_turn);
            } else {
                mathutil_mtxA_rotate_y((s16)car->spin_attack_turn);
            }
        }
    }
    mathutil_scratch()->mtxa[0][3] = pos.x;
    mathutil_scratch()->mtxa[1][3] = pos.y;
    mathutil_scratch()->mtxa[2][3] = pos.z;

    /* port: the console takes the noise from the bits of the stored floats */
    noise = coli_f32_bits(car->momentum.z) ^ (coli_f32_bits(car->momentum.x) ^ coli_f32_bits(car->momentum.y));
    shake = 0.00006f * car->drag;
    mathutil_mtxA_rotate_z(
        (s16)(s32)(10430.378f *
                   (shake * ((f32)((noise ^ coli_f32_bits(car->angular_momentum.y)) & 0xFFFF) / 65536.0f))));
    mathutil_mtxA_rotate_x(
        (s16)(s32)(10430.378f *
                   (shake * ((f32)((noise ^ coli_f32_bits(car->angular_momentum.x)) & 0xFFFF) / 65536.0f))));
    /* Boosting: boost_lift eases towards 4.5 * local_push_z / inertia_x (at least 0, at most 0.3); else it
     * shrinks by 5 % a call. */
    if (car->flags & CAR_FLAG_BOOSTING) {
        f32 push = car->local_push_z;

        if (push < 0.0f) {
            push = 0.0f;
        }
        car->boost_lift = car->boost_lift + 0.2f * (4.5f * (push / car->inertia_x) - car->boost_lift);
        if (car->boost_lift > 0.3f) {
            car->boost_lift = 0.3f;
        }
    } else {
        car->boost_lift = car->boost_lift - 0.05f * car->boost_lift;
    }
    /* Apply the boost lift along the body's local y axis. */
    mathutil_scratch()->mtxa[0][3] =
        ppc_fmadds(mathutil_scratch()->mtxa[0][1], car->boost_lift, mathutil_scratch()->mtxa[0][3]);
    mathutil_scratch()->mtxa[1][3] =
        ppc_fmadds(mathutil_scratch()->mtxa[1][1], car->boost_lift, mathutil_scratch()->mtxa[1][3]);
    mathutil_scratch()->mtxa[2][3] =
        ppc_fmadds(mathutil_scratch()->mtxa[2][1], car->boost_lift, mathutil_scratch()->mtxa[2][3]);
    /* CAR_FLAG3_DIRT: a jitter of x, z within +-0.5 (from the same noise) times 0.15 * (0.1 + speed /
     * 900, at most 1). */
    if (car->flags3 & CAR_FLAG3_DIRT) {
        f32 strength = 0.1f + car->speed / 900.0f;
        Vec jitter;

        if (strength > 1.0f) {
            strength = 1.0f;
        }
        jitter.y = 0.0f;
        jitter.x = (f32)((noise ^ coli_f32_bits(car->angular_momentum.y)) & 0xFFFF) / 65536.0f - 0.5f;
        jitter.z = (f32)((noise ^ coli_f32_bits(car->angular_momentum.z)) & 0xFFFF) / 65536.0f - 0.5f;
        mathutil_mtxA_tf_vec(&jitter, &jitter);
        strength = 0.15f * strength;
        jitter.x = jitter.x * strength;
        jitter.y = jitter.y * strength;
        jitter.z = jitter.z * strength;
        mathutil_mtxA_translate(&jitter);
    }
    /* Common models: scaled by s_machine_scale for machines 0 and 1. */
    model = car_model_get((s8)car->index);
    if (model->flags & SEL_MACHINE_MODEL_FLAG_COMMON) {
        mathutil_mtxA_scale_s(car->machine >= 2 ? 1.0f : s_machine_scale[car->machine][0]);
    }
    mathutil_mtxA_to_mtx(car->body_mtx);
    mathutil_mtxA_pop();
}

/* Damps the angular momentum Car.angular_momentum of machine `car` in the air (x by 0.9, z by 0.99) and limits
 * its yaw part y to the inertia Car.inertia_y (in the air), 0.2 of it (on landing, CAR_FLAG_LANDED) or
 * 0.05 of it (on the ground). */
/* @orig main_rel 0x0002A214 */
static void coli_car_limit_spin(Car* car) {
    f32 limit;
    f32 yaw;

    if (car->flags & CAR_FLAG_AIRBORNE) {
        car->angular_momentum.x = car->angular_momentum.x * 0.9f;
        car->angular_momentum.z = car->angular_momentum.z * 0.99f;
        limit = car->inertia_y;
    } else if (car->flags & CAR_FLAG_LANDED) {
        limit = 0.2f * car->inertia_y;
    } else {
        limit = 0.05f * car->inertia_y;
    }
    yaw = car->angular_momentum.y;
    if (fabsf(yaw) > limit) {
        if (yaw < 0.0f) {
            car->angular_momentum.y = -limit;
        } else {
            car->angular_momentum.y = limit;
        }
    }
}

/* Turns the orientation of machine `car` (Car.orientation) so that its up axis (matrix A's) becomes the
 * course up vector Car.ground_up. */
/* @orig main_rel 0x0002A2A4 */
void coli_car_align_to_up(Car* car) {
    Vec up;
    Quaternion turn;

    mathutil_mtxA_tf_vec_xyz(&up, 0.0f, 1.0f, 0.0f);
    mathutil_mtxA_push();
    mathutil_quat_from_dirs(&turn, &up, &car->ground_up);
    mathutil_mtxA_from_quat(&turn);
    mathutil_mtxA_mult_right(car->orientation);
    mathutil_mtxA_to_mtx(car->orientation);
    mathutil_mtxA_pop();
}

/* Machine `car` destroyed another one (coli_car_collide_cars): one more knock-out (Car.ko_count and
 * Car.attack_kos), worth attack_kos times 10 points (15 while a boost runs, Car.boost_timer) of the race score
 * Car.race_score; Car.ko_frames becomes 1 if it was 0, and the machine gets 6.67 energy back (up to its
 * maximum Car.energy_max). */
/* @orig main_rel 0x0002A318 */
static void coli_car_ko_bonus(Car* car) {
    s32 points = 10;

    car->ko_count++;
    car->attack_kos++;
    if (car->boost_timer != 0) {
        points = 15;
    }
    car->race_score = car->race_score + car->attack_kos * points;
    if (car->ko_frames == 0) {
        car->ko_frames = 1;
    }
    if (car->energy < (f32)car->energy_max) {
        car->energy = car->energy + 6.6666665f;
        if (car->energy > (f32)car->energy_max) {
            car->energy = (f32)car->energy_max;
        }
    }
}

/* A boost of machine `car` while another one still runs (Car.boost_timer) earns points (Car.race_score): 20 on a
 * dash plate (CAR_FLAG_DASH_BOOST), else 10. */
/* @orig main_rel 0x0002A3E4 */
static void coli_car_add_boost_points(Car* car) {
    if (car->boost_timer == 0) {
        return;
    }
    if (car->flags & CAR_FLAG_DASH_BOOST) {
        car->race_score += 20;
    } else {
        car->race_score += 10;
    }
}

/* The strength of machine `car` in a collision with another machine (`other_not_player`: the other one's
 * CAR_FLAG_NOT_PLAYER): attacks (spin or side) of the computer machines 3.5 / 4, of the players' machines
 * against computer machines 5 * (0.5 + spin speed / 8192) / 6, against players 3 * that / 2; without an
 * attack the computer machines 0.8, the players' 1. */
/* @orig main_rel 0x0002A41C */
static f32 coli_car_attack_strength(Car* car, u32 other_not_player) {
    u32 flags = car->flags;
    f32 strength = 1.0f;

    if (flags & (CAR_FLAG_SIDE_ATTACK | CAR_FLAG_SPIN_ATTACK)) {
        if (flags & CAR_FLAG_NOT_PLAYER) {
            if (flags & CAR_FLAG_SPIN_ATTACK) {
                strength = strength * 3.5f;
            } else {
                strength = strength * 4.0f;
            }
        } else {
            f32 spin = 0.5f + 0.5f * ((f32)(u16)car->spin_attack_step * 0.000244140625f);

            if (other_not_player != 0) {
                if (flags & CAR_FLAG_SPIN_ATTACK) {
                    strength = strength * (5.0f * spin);
                } else {
                    strength = strength * 6.0f;
                }
            } else {
                if (flags & CAR_FLAG_SPIN_ATTACK) {
                    strength = strength * (3.0f * spin);
                } else {
                    strength = strength * 2.0f;
                }
            }
        }
    } else if (flags & CAR_FLAG_NOT_PLAYER) {
        strength = strength * 0.8f;
    }
    return strength;
}

/* A ray of machine `car` against the course: from `from` to `*pos` with the course hit kinds `flags`
 * (coli_course_hit with the machine's track nodes and curve cache, no track query). On a hit `*pos` becomes
 * the hit position, `*out_normal` the surface normal and `*out_dist` the distance from the hit to the
 * end of the ray (0 without a hit). Returns whether it hit. */
/* @orig main_rel 0x0002A500 */
static s32 coli_car_ray_hit(Car* car, Vec* pos, const Vec* from, Vec* out_normal, u32 flags, f32* out_dist) {
    CarCourse* course = car_get_course(car->index);
    Vec hit_pos;
    f32 t;
    f32 dist;
    s32 hit;

    mathutil_mtxA_push();
    hit_pos = *pos;
    if (coli_course_hit(&hit_pos, from, &t, out_normal, flags, course->containing_nodes, course->branch_count, NULL,
                        car->curve_cache, car)) {
        f32 dx = pos->x - from->x;
        f32 dy = pos->y - from->y;
        f32 dz = pos->z - from->z;
        f32 len = mathutil_sqrt(ppc_len2(dx, dy, dz));

        hit = TRUE;
        *pos = hit_pos;
        dist = (1.0f - t) * len;
    } else {
        hit = FALSE;
        dist = 0.0f;
    }
    mathutil_mtxA_pop();
    *out_dist = dist;
    return hit;
}

/* CarContactPoint.prev_pos of contact point `point` of machine `car`: the point lowered to the course by its
 * suspension (local y + spring_depth - spring_len) and transformed by matrix A (the machine's previous frame). */
/* @orig main_rel 0x0002A638 */
static void coli_car_point_prev_contact(Car* car, CarContactPoint* point) {
    (void)car;
    mathutil_mtxA_tf_point_xyz(&point->prev_pos, point->local_pos.x,
                               (point->local_pos.y + point->spring_depth) - point->spring_len, point->local_pos.z);
}

/* CarWallCorner.sweep_start of wall corner `corner`: the machine's position (the start of the corner's sweep). */
/* @orig main_rel 0x0002A678 */
static void coli_car_corner_save_pos(Car* car, CarWallCorner* corner) { corner->sweep_start = car->pos; }

/* The machine fell into a destroying surface (mesh kinds 9 and 10): it is out of the race and its model
 * is hidden (inlined twice on the console). */
static inline void coli_car_destroy(Car* car) {
    struct SelMachineModel* model = car_model_get((s8)car->index);

    if (!(car->flags2 & CAR_FLAG2_FALLEN)) {
        if (car->player != -1) {
            rumble_request_car(car->player, 2, 30);
        }
        car->flags |= CAR_FLAG_OFF_COURSE;
        car->flags |= CAR_FLAG_NO_INPUT;
        car->flags |= CAR_FLAG_WALL_HIT;
        car->flags |= CAR_FLAG_JUST_FELL;
        car->flags2 |= CAR_FLAG2_FALLEN;
        car->energy = 0.0f;
        car->throttle_level = 0.0f;
        car->momentum.x = 0.0f;
        car->momentum.y = 0.0f;
        car->momentum.z = 0.0f;
        car->angular_momentum.x = 0.0f;
        car->angular_momentum.y = 0.0f;
        car->angular_momentum.z = 0.0f;
        car->speed = 0.0f;
        car->flags2 &= ~CAR_FLAG2_WRECK;
        model->flags &= ~SEL_MACHINE_MODEL_FLAG_WRECK;
        model->flags |= SEL_MACHINE_MODEL_FLAG_HIDDEN;
    }
}

/* The body of machine `car` against the course meshes: a sweep from `prev` to its position (the
 * translation of matrix A) with the course hit kinds `flags` (kinds 8..10 only while airborne). On a
 * hit `*out_push` is the push out of the mesh and `*out_pos` the position; kind 8 is off the course,
 * kinds 9 and 10 destroy the machine. Swaps the query's information records (if any). */
/* @orig main_rel 0x0002A694 */
s32 coli_car_hit_body(Car* car, const Vec* prev, ColiTrackQuery* query, u32 flags, Vec* out_push, Vec* out_pos) {
    Vec pos;
    Vec normal;
    f32 t;
    s32 hit;

    if (!(car->flags & CAR_FLAG_AIRBORNE)) {
        flags &= ~0x700u;
    }
    coli_mtxa_get_translation(&pos);
    mathutil_mtxA_push();
    hit = coli_course_hit(&pos, prev, &t, &normal, flags, car->course->containing_nodes, car->course->branch_count,
                          query, car->curve_cache, car);
    mathutil_mtxA_pop();
    if (query != NULL) {
        ColiTrackInfo* info = query->info;

        query->info = query->prev;
        query->prev = info;
    }
    if (hit) {
        ColiWork* work = coli_get_work();

        if (work->hits[4].flags == 0x100) {
            car->flags |= CAR_FLAG_OFF_COURSE;
            hit = FALSE;
        } else {
            *out_push = work->hits[4].push;
            *out_pos = pos;
            if (work->hits[4].flags & 0x600) {
                coli_car_destroy(car);
            }
            if (work->hits[4].flags & 0x100) {
                car->flags |= CAR_FLAG_OFF_COURSE;
            }
        }
    }
    if (!hit) {
        out_push->x = 0.0f;
        out_push->y = 0.0f;
        out_push->z = 0.0f;
        out_pos->x = 0.0f;
        out_pos->y = 0.0f;
        out_pos->z = 0.0f;
    }
    return hit;
}

/* Wall corner `corner` of machine `car` against the course: a sweep from its previous to its new point
 * (matrix A) with the hit kinds `flags`. The pushes of the kinds of hits go into `pushes` ([0] the track
 * walls (ColiWork.hits[2]), [1] hits[1], [2] the meshes (hits[4]; kind 8 is off the course, 9 and 10
 * destroy the machine), [3] hits[0]) with the information entry flags of [0], [1] and [3] in
 * `info_flags`; `bit` (the corner's) is set in masks[n] for each kind n that hit. Swaps the query's
 * information records (if any). */
/* @orig main_rel 0x0002A8D0 */
s32 coli_car_hit_corner(Car* car, CarWallCorner* corner, ColiTrackQuery* query, u32 flags, Vec* pushes,
                        u32** info_flags, u32* masks, u32 bit) {
    Vec pos;
    Vec normal;
    f32 t;
    s32 hit;

    /* The corner in world space (matrix A), swept from its sweep_start. */
    mathutil_mtxA_tf_point(&corner->local_pos, &corner->pos);
    mathutil_mtxA_push();
    pos = corner->pos;
    hit = coli_course_hit(&pos, &corner->sweep_start, &t, &normal, flags, car->course->containing_nodes,
                          car->course->branch_count, query, car->curve_cache, car);
    mathutil_mtxA_pop();
    if (query != NULL) {
        ColiTrackInfo* info = query->info;

        query->info = query->prev;
        query->prev = info;
    }
    pushes[0].x = 0.0f;
    pushes[0].y = 0.0f;
    pushes[0].z = 0.0f;
    pushes[1].x = 0.0f;
    pushes[1].y = 0.0f;
    pushes[1].z = 0.0f;
    pushes[2].x = 0.0f;
    pushes[2].y = 0.0f;
    pushes[2].z = 0.0f;
    pushes[3].x = 0.0f;
    pushes[3].y = 0.0f;
    pushes[3].z = 0.0f;
    info_flags[3] = NULL;
    info_flags[2] = NULL;
    info_flags[1] = NULL;
    info_flags[0] = NULL;
    if (hit) {
        ColiWork* work = coli_get_work();

        if (work->hits[2].flags != 0) {
            pushes[0] = work->hits[2].push;
            info_flags[0] = work->hits[2].info_flags;
            masks[0] |= bit;
        }
        if (work->hits[1].flags != 0) {
            pushes[1] = work->hits[1].push;
            info_flags[1] = work->hits[1].info_flags;
            masks[1] |= bit;
        }
        if (work->hits[4].flags != 0) {
            u32 kinds = work->hits[4].flags;

            if (kinds & 0x100) {
                car->flags |= CAR_FLAG_OFF_COURSE;
                hit = FALSE;
            } else if (kinds & 0x600) {
                pushes[2] = work->hits[4].push;
                coli_car_destroy(car);
            } else {
                pushes[2] = work->hits[4].push;
            }
            masks[2] |= bit;
        }
        if (work->hits[0].flags != 0) {
            pushes[3] = work->hits[0].push;
            info_flags[3] = work->hits[0].info_flags;
            masks[3] |= bit;
        }
    }
    return hit;
}

/* Contact point `point` of machine `car` against the course below it: a ray from the point (matrix A) to
 * 2000 below it (coli_course_hit kinds 0x60005) finds the ground. The point's spring reaches
 * 2 * spring_len times 0.1 .. 0.5 (growing with Car.drive_frames); its compression (CarContactPoint.spring_depth) gives
 * the push CarContactPoint.spring_force (a stop at the full compression, the spring and its damping), applied along
 * the surface normal (spring_dir, force = spring_dir * spring_force). Points without ground are flagged
 * CAR_CONTACT_FLAG_NO_GROUND, points that do not reach it CAR_CONTACT_FLAG_OFF. */
/* @orig main_rel 0x0002ABD4 */
static void coli_car_point_suspension(Car* car, CarContactPoint* point) {
    Vec top;
    f32 reach;
    f32 depth;
    f32 force;

    reach = 0.1f + (f32)car->drive_frames / 90.0f;
    if (reach > 0.5f) {
        reach = 0.5f;
    }
    reach = reach * (2.0f * point->spring_len);
    mathutil_mtxA_tf_point(&point->local_pos, &top);
    mathutil_mtxA_tf_point_xyz(&point->pos, point->local_pos.x, point->local_pos.y - 2000.0f, point->local_pos.z);
    if ((point->flags & CAR_CONTACT_FLAG_NO_PROBE) ||
        (car->ground_proximity <= 0.0f && (point->flags & CAR_CONTACT_FLAG_OFF))) {
        point->flags |= CAR_CONTACT_FLAG_NO_GROUND;
        depth = 0.0f;
    } else {
        /* Probe the course below the point with the machine's matrix. */
        CarCourse* course = car_get_course(car->index);
        Vec pos;
        f32 t;
        f32 dist;
        BOOL hit;

        mathutil_mtxA_push();
        pos = point->pos;
        if (coli_course_hit(&pos, &top, &t, &point->normal, 0x60005, course->containing_nodes, course->branch_count,
                            NULL, car->curve_cache, car)) {
            f32 dx = point->pos.x - top.x;
            f32 dy = point->pos.y - top.y;
            f32 dz = point->pos.z - top.z;
            f32 len = mathutil_sqrt(ppc_len2(dx, dy, dz));

            hit = TRUE;
            point->pos = pos;
            dist = (1.0f - t) * len;
        } else {
            dist = 0.0f;
            hit = FALSE;
        }
        mathutil_mtxA_pop();
        if (hit) {
            point->flags &= ~CAR_CONTACT_FLAG_NO_GROUND;
            depth = (dist - 2000.0f) + reach;
        } else {
            point->flags |= CAR_CONTACT_FLAG_NO_GROUND;
            depth = 0.0f;
        }
    }
    if (depth <= 0.0f) {
        /* The point does not reach the ground: reset the spring and flag it off. */
        force = 0.0f;
        point->flags |= CAR_CONTACT_FLAG_OFF;
        point->spring_depth = 0.0f;
        point->spring_dir.x = 0.0f;
        point->spring_dir.y = 1.0f;
        point->spring_dir.z = 0.0f;
        if (point->flags & CAR_CONTACT_FLAG_NO_GROUND) {
            point->normal.x = 0.0f;
            point->normal.y = 1.0f;
            point->normal.z = 0.0f;
        }
    } else {
        /* The point touches: stop beyond full reach, then spring and damping. */
        f32 k;
        f32 prev_depth;

        point->flags &= ~CAR_CONTACT_FLAG_OFF;
        if (depth > reach) {
            force = 0.5f * (depth - point->spring_depth) * car->mass;
            depth = reach;
        } else {
            force = 0.0f;
        }
        k = car->mass / 1200.0f;
        prev_depth = point->spring_depth;
        point->spring_depth = depth;
        point->spring_dir = point->normal;
        force = force + 0.0090000005f * (9000.0f * depth) * k;
        force = force - k * (10000.0f * (0.0090000005f * (prev_depth - depth)));
    }
    /* Store the push along the spring direction. */
    point->spring_force = force;
    point->force.x = point->spring_dir.x * force;
    point->force.y = point->spring_dir.y * force;
    point->force.z = point->spring_dir.z * force;
}

/* The contact points of machine `car` against the course (coli_car_point_suspension each, with its own
 * track query). The surface normal under the machine is the cross product of two edges between the
 * points on the ground (all four or three of them; on courses 36 and 37 also points that are off the
 * ground but above it): it is stored as the normal of every point and in `*out_normal`. Car.ground_branch
 * becomes the track branch all points are on; on course 15 a machine whose points all stand on the
 * meshes is airborne; three or more points on track walls set CAR_FLAG3_DAMAGE. Returns whether a
 * normal was found. */
/* @orig main_rel 0x0002AF0C */
static s32 coli_car_ground_contact(Car* car, Vec* out_normal) {
    /* the points of the two edges (a = p[0] - p[1], b = p[2] - p[3]) for the ground masks 0xF, 0xE, 0xD,
     * 0xB and 0x7 */
    static const u8 s_edges[5][4] = {{2, 1, 0, 3}, {2, 3, 1, 3}, {0, 2, 3, 2}, {3, 1, 0, 1}, {1, 0, 2, 0}};
    u8 branches[4];
    s32 found = FALSE;
    u8 free_count = 0;
    u32 probed = 0;
    u32 grounded = 0;
    const u8* edges = NULL;
    s32 wall_count = 0;
    BOOL special = TRUE;
    s32 i;

    if (stage_get_course() != 36 && stage_get_course() != 37) {
        special = FALSE;
    }
    for (i = 0; i < 4; i++) {
        CarContactPoint* point = &car->contact_points[i];

        branches[i] = 4;
        coli_get_work()->car_query = &car->track_queries[i]->query;
        coli_car_point_suspension(car, point);
        /* Keep points that reached the ground, or special-course points above it. */
        if (!(point->flags & CAR_CONTACT_FLAG_OFF) ||
            (special && !(point->flags & CAR_CONTACT_FLAG_NO_GROUND) && car->ground_proximity > 0.0f)) {
            ColiWork* work = coli_get_work();
            u32 seg_flags;

            if (work->hits[4].flags == 0) {
                free_count++;
            }
            seg_flags = work->hits[3].flags;
            if (seg_flags & COLI_TRACK_SEG_WALLS) {
                wall_count++;
            } else if (seg_flags & (COLI_SEG_SHAPE_FLAT | COLI_SEG_SHAPE_CURVED)) {
                branches[i] = (u8)work->hits[3].branch;
            }
            probed |= 1u << i;
            if (!(point->flags & CAR_CONTACT_FLAG_OFF)) {
                grounded |= 1u << i;
            }
        }
    }
    /* Course 15: when every probed point stands on the meshes (hits[4]), all points are taken off the
     * ground. */
    if (grounded != 0 && free_count == 0 && stage_get_course() == 15) {
        grounded = 0;
        /* Clear the points so they do not push the machine. */
        for (i = 0; i < 4; i++) {
            CarContactPoint* point = &car->contact_points[i];

            point->flags |= CAR_CONTACT_FLAG_OFF | CAR_CONTACT_FLAG_NO_GROUND;
            point->spring_force = 0.0f;
            point->spring_depth = 0.0f;
            point->spring_dir.x = 0.0f;
            point->spring_dir.y = 1.0f;
            point->spring_dir.z = 0.0f;
            point->normal.x = 0.0f;
            point->normal.y = 1.0f;
            point->normal.z = 0.0f;
            point->force.x = 0.0f;
            point->force.y = 0.0f;
            point->force.z = 0.0f;
        }
    }
    /* If all four points are on the same track branch, that is the machine's ground branch. */
    if (branches[0] == branches[1] && branches[1] == branches[2] && branches[2] == branches[3]) {
        car->ground_branch = branches[0];
    }
    /* The edge pair for the grounded points (all four or three); otherwise on courses 36 / 37 for the
     * probed ones. */
    if (grounded == 0xF) {
        edges = s_edges[0];
    } else if (grounded == 0xE) {
        edges = s_edges[1];
    } else if (grounded == 0xD) {
        edges = s_edges[2];
    } else if (grounded == 0xB) {
        edges = s_edges[3];
    } else if (grounded == 0x7) {
        edges = s_edges[4];
    } else if (special) {
        if (probed == 0xF) {
            edges = s_edges[0];
        } else if (probed == 0xE) {
            edges = s_edges[1];
        } else if (probed == 0xD) {
            edges = s_edges[2];
        } else if (probed == 0xB) {
            edges = s_edges[3];
        } else if (probed == 0x7) {
            edges = s_edges[4];
        }
    }
    if (edges != NULL) {
        const Vec* p0 = &car->contact_points[edges[0]].pos;
        const Vec* p1 = &car->contact_points[edges[1]].pos;
        const Vec* p2 = &car->contact_points[edges[2]].pos;
        const Vec* p3 = &car->contact_points[edges[3]].pos;
        Vec a;
        Vec b;
        Vec n;

        a.x = p0->x - p1->x;
        a.y = p0->y - p1->y;
        a.z = p0->z - p1->z;
        b.x = p2->x - p3->x;
        b.y = p2->y - p3->y;
        b.z = p2->z - p3->z;
        n.x = ppc_fnmsubs(a.z, b.y, a.y * b.z);
        n.y = ppc_fnmsubs(a.x, b.z, a.z * b.x);
        n.z = ppc_fnmsubs(a.y, b.x, a.x * b.y);
        if (coli_is_finite(mathutil_vec_normalize_len(&n))) {
            /* Store the normal on every point and push the springs along it. */
            for (i = 0; i < 4; i++) {
                CarContactPoint* point = &car->contact_points[i];

                point->normal = n;
                *out_normal = point->normal;
                if (!(point->flags & CAR_CONTACT_FLAG_NO_GROUND)) {
                    point->spring_dir = n;
                    point->force.x = point->spring_dir.x * point->spring_force;
                    point->force.y = point->spring_dir.y * point->spring_force;
                    point->force.z = point->spring_dir.z * point->spring_force;
                }
                found = TRUE;
            }
        }
        /* With `edges` set, three or more points on track walls: CAR_FLAG3_DAMAGE and CAR_FLAG2_WALL_DAMAGE. */
        if (wall_count >= 3) {
            car->flags3 |= CAR_FLAG3_DAMAGE;
            car->flags2 |= CAR_FLAG2_WALL_DAMAGE;
        }
    }
    return found;
}

/* How much machine `car` points along the course in a round tube (ColiSegment flags COLI_SEG_SHAPE_ROUND,
 * with a track node from Car.ground_proximity): the normalised dot product of its forward axis (-z of matrix A)
 * with the course direction CarCourse.forward; 1.0 elsewhere. */
/* @orig main_rel 0x0002B478 */
static f32 coli_car_tube_alignment(Car* car) {
    CarCourse* course = car->course;
    StcoliScratch* scratch;

    if (!(course->seg_flags & COLI_SEG_SHAPE_ROUND) || car->ground_proximity <= 0.0f) {
        return 1.0f;
    }
    scratch = stcoli_scratch();
    scratch->tmp.x = -g_mtxa[0][2];
    scratch->tmp.y = -g_mtxa[1][2];
    scratch->tmp.z = -g_mtxa[2][2];
    return mathutil_vec_dot_normalized(&scratch->tmp, &course->forward);
}

/* A random kick of the angular momentum of machine `car` (while it lands after being placed on the course,
 * coli_car_update): an upward push of 3.5 / 216 times its weight at a point 0.5 .. 1.5 to the side and 0.5
 * .. 2.0 behind its centre, both taken from the bits of its position, Car.throttle_level and its angular
 * momentum. */
/* @orig main_rel 0x0002B524 */
static void coli_car_kick_spin(Car* car) {
    u32 noise;
    f32 side;
    f32 back;
    Vec point;
    Vec force;

    /* port: the console takes the noise from the bits of the stored floats */
    noise = coli_f32_bits(car->pos.z) ^ (coli_f32_bits(car->pos.x) ^ coli_f32_bits(car->pos.y));
    noise = noise ^ coli_f32_bits(car->throttle_level);
    side = 2.0f * ((f32)((noise ^ coli_f32_bits(car->angular_momentum.x)) & 0xFFFF) / 65536.0f) - 1.0f;
    back = 0.5f + 1.5f * ((f32)((noise ^ coli_f32_bits(car->angular_momentum.y)) & 0xFFFF) / 65536.0f);
    if (side > 0.0f) {
        side = side + 0.5f;
    } else {
        side = side - 0.5f;
    }
    force.x = 0.0f;
    point.x = side;
    force.z = 0.0f;
    point.y = 0.0f;
    point.z = back;
    force.y = (f32)(3.5 / 216.0 * car->mass);
    coli_car_add_torque_inline(car, &point, &force);
}

/* Throws the wreck of machine `car` about (a destroyed machine: coli_car_post_update starts it, then
 * coli_car_wreck_update every frame while the machine is not airborne). k = (0.0015 * speed - 1, clamped
 * to 0..1) * 450 / 216: an upward push of 0.2 * k times its weight along the course up vector Car.ground_up,
 * and the spin Car.wreck_spin = its angular momentum plus the torque of a push of k times its weight along
 * matrix A's (-x, 0.5, -z) at the point (x, 0, z) of the machine, x and z random in +-(0.5 .. 1.5) from the
 * bits of its position and angular momentum. From kick 31 on (Car.wreck_kick_frames) its body Car.body_mtx turns
 * towards the course up vector, up to 7.5 degrees a frame. Car.wreck_kick_frames counts the kicks (2 .. 240). */
/* @orig main_rel 0x0002B684 */
static void coli_car_wreck_kick(Car* car) {
    u32 noise;
    Vec dir;
    Vec push;
    Vec local;
    Vec torque;
    f32 t;
    f32 k;
    f32 impulse;

    /* port: the console takes the noise from the bits of the stored floats */
    noise = coli_f32_bits(car->pos.z) ^ (coli_f32_bits(car->pos.x) ^ coli_f32_bits(car->pos.y));
    dir.x = 2.0f * ((f32)((noise ^ coli_f32_bits(car->angular_momentum.x)) & 0xFFFF) / 65536.0f) - 1.0f;
    dir.y = 0.0f;
    dir.z = 2.0f * ((f32)((noise ^ coli_f32_bits(car->angular_momentum.y)) & 0xFFFF) / 65536.0f) - 1.0f;
    if (dir.x > 0.0f) {
        dir.x = dir.x + 0.5f;
    } else {
        dir.x = dir.x - 0.5f;
    }
    if (dir.z > 0.0f) {
        dir.z = dir.z + 0.5f;
    } else {
        dir.z = dir.z - 0.5f;
    }
    t = 0.0015f * car->speed - 1.0f;
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    k = (f32)(t * (450.0f / 216.0));

    /* push: matrix A applied to (-x, 0.5, -z), times k * weight (only for the spin; the momentum gets the
     * push along the course up vector below). */
    mathutil_mtxA_tf_vec_xyz(&push, -dir.x, 0.5f, -dir.z);
    impulse = k * car->mass;
    push.x = push.x * impulse;
    push.y = push.y * impulse;
    push.z = push.z * impulse;
    car->flags2 |= CAR_FLAG2_LAUNCHED;
    /* wreck_spin = angular_momentum + dir x (half the push in the machine's frame). */
    mathutil_mtxA_rigid_inv_tf_vec(&push, &local);
    local.x = local.x * 0.5f;
    local.y = local.y * 0.5f;
    local.z = local.z * 0.5f;
    torque.x = ppc_fnmsubs(dir.z, local.y, dir.y * local.z);
    torque.y = ppc_fnmsubs(dir.x, local.z, dir.z * local.x);
    torque.z = ppc_fnmsubs(dir.y, local.x, dir.x * local.y);
    car->wreck_spin.x = car->angular_momentum.x + torque.x;
    car->wreck_spin.y = car->angular_momentum.y + torque.y;
    car->wreck_spin.z = car->angular_momentum.z + torque.z;
    mathutil_vec_set_len(&car->ground_up, &push, 0.2f * (k * car->mass));
    car->momentum.x = car->momentum.x + push.x;
    car->momentum.y = car->momentum.y + push.y;
    car->momentum.z = car->momentum.z + push.z;

    /* From kick 31 on, turn the body matrix toward the course up vector. */
    if (car->wreck_kick_frames > 30) {
        Vec up;
        Vec axis;
        Quaternion turn;
        f32 d;

        car->flags2 |= CAR_FLAG2_WRECK_BODY;
        mathutil_mtxA_push();
        mathutil_mtxA_from_mtx(car->body_mtx);
        mathutil_mtxA_tf_vec_xyz(&up, 0.0f, 1.0f, 0.0f);
        d = mathutil_vec_dot_normalized(&up, &car->ground_up);
        if (d < 0.99f) {
            axis.x = ppc_fnmsubs(up.z, car->ground_up.y, up.y * car->ground_up.z);
            axis.y = ppc_fnmsubs(up.x, car->ground_up.z, up.z * car->ground_up.x);
            axis.z = ppc_fnmsubs(up.y, car->ground_up.x, up.x * car->ground_up.y);
            if (mathutil_sqrt(ppc_len2(axis.x, axis.y, axis.z)) > 0.1f) {
                f32 d2 = (d < 0.0) ? 0.0f : d * d;

                mathutil_quat_from_axis_angle(&turn, &axis, (s16)(s32)(1365.0f * (1.0f - d2)));
                mathutil_mtxA_from_quat(&turn);
                mathutil_mtxA_mult_right(car->body_mtx);
                mathutil_mtxA_to_mtx(car->body_mtx);
            }
        }
        mathutil_mtxA_pop();
    }
    /* Count the kick, keeping the count between 2 and 240. */
    if (car->wreck_kick_frames < 2) {
        car->wreck_kick_frames = 2;
    } else {
        car->wreck_kick_frames++;
        if (car->wreck_kick_frames >= 240) {
            car->wreck_kick_frames = 240;
        }
    }
}

/* The wreck of machine `car` (coli_car_post_update while Car.wreck_kick_frames runs): thrown about while it is not
 * airborne (coli_car_wreck_kick), its spin Car.wreck_spin added up in Car.wreck_turn during its first 60 kicks.
 * Car.wreck_frames counts the frames up to 60 (game mode 9) or 240; then a wreck that is not airborne stops
 * where it was in the previous frame, it is drawn as the crash model from then on (SEL_MACHINE_MODEL_FLAG_WRECK,
 * once, with a rumble of the player's controller) and the destruction sounds play; Car.wreck_frames stays at the
 * limit. */
/* @orig main_rel 0x0002BA48 */
static void coli_car_wreck_update(Car* car) {
    u16 limit = 60;

    if (g_game_mode != 9) {
        limit = 240;
    }
    if (!(car->flags & CAR_FLAG_AIRBORNE)) {
        coli_car_wreck_kick(car);
    }
    if (car->wreck_kick_frames < 60) {
        car->wreck_turn.x = car->wreck_spin.x + car->wreck_turn.x;
        car->wreck_turn.y = car->wreck_spin.y + car->wreck_turn.y;
        car->wreck_turn.z = car->wreck_spin.z + car->wreck_turn.z;
    }
    car->wreck_frames++;
    if (car->wreck_frames >= limit) {
        if (!(car->flags & CAR_FLAG_AIRBORNE)) {
            struct SelMachineModel* model;

            car->momentum.x = 0.0f;
            car->momentum.y = 0.0f;
            car->momentum.z = 0.0f;
            car->pos = car->prev_pos;
            model = car_model_get((s8)car->index);
            if (!(car->flags2 & (CAR_FLAG2_WRECK | CAR_FLAG2_FALLEN))) {
                car->flags2 |= CAR_FLAG2_WRECK;
                car->flags2 |= CAR_FLAG2_WRECK_EXPLODE;
                model->flags |= SEL_MACHINE_MODEL_FLAG_WRECK;
                if (car->player != -1) {
                    rumble_request_car(car->player, RUMBLE_STEADY, 30);
                }
            }
            if (g_main_loop_count + car->index == 0) {
                sound_se_play(0xA9092E00);
                if (car->camera_index != -1 && !(car->flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
                    sound_se_play(0xA9091200);
                }
            }
        }
        car->wreck_frames = (u8)limit;
    }
}

/* Machine `other` (`dist` away) as seen from machine `car`: Car.ahead_dir becomes the direction (machine frame,
 * normalised) to `other` when it is in front (z below -0.1) and nearer than the length of Car.ahead_dir (10000 at
 * the start of the frame, then 1) and Car.ahead_index that machine's number; while Car.ahead_lock_timer runs only
 * that machine is followed (kept in front). */
/* @orig main_rel 0x0002BBD0 */
static void coli_car_watch_car_ahead(Car* car, Car* other, f32 dist) {
    if (car->ahead_lock_timer == 0) {
        if (dist < mathutil_sqrt(ppc_len2(car->ahead_dir.x, car->ahead_dir.y, car->ahead_dir.z))) {
            Vec local;

            mathutil_mtxA_push();
            mathutil_mtxA_from_mtx(car->orientation);
            mathutil_scratch()->mtxa[0][3] = car->pos.x;
            mathutil_scratch()->mtxa[1][3] = car->pos.y;
            mathutil_scratch()->mtxa[2][3] = car->pos.z;
            mathutil_mtxA_rigid_inv_tf_point(&other->pos, &local);
            mathutil_vec_normalize_len(&local);
            if (local.z < -0.1f) {
                car->ahead_dir = local;
                car->ahead_index = (u8)other->index;
                mathutil_vec_normalize_len(&car->ahead_dir);
            }
            mathutil_mtxA_pop();
        }
    } else if (car->ahead_index == other->index) {
        mathutil_mtxA_push();
        mathutil_mtxA_from_mtx(car->orientation);
        mathutil_scratch()->mtxa[0][3] = car->pos.x;
        mathutil_scratch()->mtxa[1][3] = car->pos.y;
        mathutil_scratch()->mtxa[2][3] = car->pos.z;
        mathutil_mtxA_rigid_inv_tf_point(&other->pos, &car->ahead_dir);
        mathutil_vec_normalize_len(&car->ahead_dir);
        if (car->ahead_dir.z > -0.1f) {
            car->ahead_dir.z = -0.1f;
        }
        mathutil_mtxA_pop();
    }
}

/* Where `point` touches the body of machine `car` (`*contact`): the direction to it in the machine's frame
 * (less the course up vector), the main axis of that direction as the contact normal (the up part
 * counts 0.05; turned into world space) and the machine's speed. Returns the size of that main part. */
/* @orig main_rel 0x0002BD30 */
static f32 coli_car_contact(Car* car, ColiCarContact* contact, const Vec* point) {
    Vec up;
    f32 ax;
    f32 ay;
    f32 az;
    f32 depth;

    /* dir: the point in the machine's frame (orientation at pos) minus the course up vector in that frame,
     * normalised ((0, 0, -1) when it is 0). */
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtx(car->orientation);
    mathutil_scratch()->mtxa[0][3] = car->pos.x;
    mathutil_scratch()->mtxa[1][3] = car->pos.y;
    mathutil_scratch()->mtxa[2][3] = car->pos.z;
    mathutil_mtxA_rigid_inv_tf_point(point, &contact->dir);
    mathutil_mtxA_rigid_inv_tf_vec(&car->ground_up, &up);
    contact->dir.x = contact->dir.x - up.x;
    contact->dir.y = contact->dir.y - up.y;
    contact->dir.z = contact->dir.z - up.z;
    if (mathutil_sqrt(ppc_len2(contact->dir.x, contact->dir.y, contact->dir.z)) > FLT_EPSILON) {
        mathutil_vec_normalize_len(&contact->dir);
    } else {
        contact->dir.x = 0.0f;
        contact->dir.y = 0.0f;
        contact->dir.z = -1.0f;
    }
    /* Weight the up part down and measure the three axis sizes. */
    ay = (f32)(0.05f * fabs(contact->dir.y));
    ax = (f32)fabs(contact->dir.x);
    contact->front_back_z = 0.0f;
    az = (f32)fabs(contact->dir.z);
    /* Choose the largest axis as the normal; front/back z is kept only for the z axis. */
    if (ax > ay) {
        if (ax > az) {
            depth = ax;
            contact->normal.x = contact->dir.x;
            contact->normal.y = 0.0f;
            contact->normal.z = 0.0f;
        } else {
            depth = az;
            contact->normal.x = 0.0f;
            contact->normal.y = 0.0f;
            contact->normal.z = contact->dir.z;
            contact->front_back_z = contact->dir.z;
        }
    } else if (ay > az) {
        depth = ay;
        contact->normal.x = 0.0f;
        contact->normal.y = contact->dir.y;
        contact->normal.z = 0.0f;
    } else {
        depth = az;
        contact->normal.x = 0.0f;
        contact->normal.y = 0.0f;
        contact->normal.z = contact->dir.z;
        contact->front_back_z = contact->dir.z;
    }
    mathutil_vec_normalize_len(&contact->normal);
    /* Speed is the momentum magnitude over the machine's mass, or zero if not finite. */
    if (!coli_is_finite(car->momentum.x) || !coli_is_finite(car->momentum.y) || !coli_is_finite(car->momentum.z)) {
        contact->speed = 0.0f;
    } else {
        contact->speed = mathutil_sqrt(ppc_len2(car->momentum.x, car->momentum.y, car->momentum.z)) / car->mass;
    }
    mathutil_mtxA_tf_vec(&contact->normal, &contact->normal);
    mathutil_mtxA_pop();
    return (f32)fabs(depth);
}

/* Sound effect `se` of the respawn, only for a player's machine that a camera follows (Car.camera_index; inlined
 * on the console). */
static inline void coli_car_respawn_se(Car* car, u32 se) {
    if (car->camera_index != -1 && !(car->flags & (CAR_FLAG_CPU | CAR_FLAG_NOT_PLAYER))) {
        sound_se_play(se);
    }
}

/* The respawn of machine `car` after it left the course (Car.respawn_timer counts the frames down from 180, see
 * coli_car_post_update): no machine collisions meanwhile (Car.car_hit_skip_mask, Car.respawn_no_hit_timer 60 more
 * frames); at 150 its transforms are kept (Car.respawn_from_mtx, respawn_from_body_mtx) and its place on the track
 * centre is found (Car.respawn_to_mtx); from 149 to 20 it is moved there (Car.respawn_t accelerating by
 * Car.respawn_t_step); at 20 it is put down there, reset with its energy (at least half the maximum) and a new respawn
 * counted (Car.respawn_count); until 0 it gets no controls (CAR_FLAG_HELD). CAR_FLAG_RACE_OVER ends it at once. Sound
 * effects at 179, 170, 149, 20 and 0. Returns TRUE while the machine is being moved (its physics are skipped). */
/* @orig main_rel 0x0002BF8C */
static s32 coli_car_update_respawn(Car* car) {
    /* Keep collisions skipped while the no-hit timer runs. */
    if (car->respawn_no_hit_timer != 0) {
        car->car_hit_skip_mask = 0xFFFFFFFFu;
        car->respawn_no_hit_timer--;
    }
    /* Not respawning. */
    if (car->respawn_timer == 0) {
        return FALSE;
    }
    /* While respawning: no machine hits, respawn_no_hit_timer held at 60, the timer counts down. */
    car->car_hit_skip_mask = 0xFFFFFFFFu;
    car->respawn_no_hit_timer = 60;
    car->respawn_timer--;
    if (car->respawn_timer == 179) {
        coli_car_respawn_se(car, 0xA9092200u);
    }
    if (car->respawn_timer == 170) {
        coli_car_respawn_se(car, 0xA9092300u);
    }
    if (car->respawn_timer == 20) {
        coli_car_respawn_se(car, 0xA9092500u);
    }
    if (car->respawn_timer == 0) {
        coli_car_respawn_se(car, 0xA9092600u);
        coli_car_respawn_se(car, 0xA9092400u);
        coli_car_respawn_se(car, 0xA9061C00u);
    }
    /* CAR_FLAG_RACE_OVER ends it: position and orientation from the body matrix. */
    if (car->flags & CAR_FLAG_RACE_OVER) {
        car->respawn_timer = 0;
        mathutil_mtxA_push();
        mathutil_mtxA_from_mtx(car->body_mtx);
        coli_mtxa_get_translation(&car->pos);
        coli_mtxa_get_translation(&car->prev_pos);
        mathutil_scratch()->mtxa[0][3] = 0.0f;
        mathutil_scratch()->mtxa[1][3] = 0.0f;
        mathutil_scratch()->mtxa[2][3] = 0.0f;
        mathutil_mtxA_to_mtx(car->orientation);
        mathutil_mtxA_to_mtx(car->prev_orientation);
        mathutil_mtxA_pop();
        coli_car_respawn_se(car, 0xA9092400u);
    }
    /* At the end of the respawn, clear the held flag. */
    if (car->respawn_timer == 0) {
        car->flags &= ~CAR_FLAG_HELD;
        return FALSE;
    }
    /* In the last 20 frames the machine stays held. */
    if (car->respawn_timer < 20) {
        car->flags |= CAR_FLAG_HELD;
        return FALSE;
    }
    /* Move the machine from its saved place toward the track-center point while the respawn timer runs down. */
    if (car->respawn_timer < 150) {
        StcoliScratch* scratch;
        Vec target;

        if (car->respawn_timer == 149) {
            coli_car_respawn_se(car, 0xA9091200u);
        }
        /* the console converts the difference as an unsigned number (below 60 it is huge) */
        /* respawn_t_step grows by 0.00049 a frame, except at timer 60 .. 104 where it shrinks; respawn_t
         * is clamped to 0..1. */
        if ((f32)(u32)(car->respawn_timer - 60) < 45.0f) {
            car->respawn_t_step = car->respawn_t_step - 0.00049382716f;
        } else {
            car->respawn_t_step = car->respawn_t_step + 0.00049382716f;
        }
        car->respawn_t = car->respawn_t + car->respawn_t_step;
        if (car->respawn_t < 0.0f) {
            car->respawn_t = 0.0f;
        } else if (car->respawn_t > 1.0f) {
            car->respawn_t = 1.0f;
        }
        /* Blend position and rotation toward the track-center matrix. */
        scratch = stcoli_scratch();
        scratch->tmp.x = car->respawn_from_mtx[0][3];
        scratch->tmp.y = car->respawn_from_mtx[1][3];
        scratch->tmp.z = car->respawn_from_mtx[2][3];
        target.x = car->respawn_to_mtx[0][3];
        target.y = car->respawn_to_mtx[1][3];
        target.z = car->respawn_to_mtx[2][3];
        mathutil_vec_lerp(car->respawn_t, &scratch->tmp, &target, &car->pos);
        mtx_slerp_rotation(car->respawn_from_mtx, car->respawn_to_mtx, car->orientation, car->respawn_t);
        car->orientation[2][3] = 0.0f;
        car->orientation[1][3] = 0.0f;
        car->orientation[0][3] = 0.0f;
        mtx_slerp_rotation(car->respawn_from_body_mtx, car->respawn_to_mtx, car->body_mtx, car->respawn_t);
        car->body_mtx[0][3] = car->pos.x;
        car->body_mtx[1][3] = car->pos.y;
        car->body_mtx[2][3] = car->pos.z;
        /* At the last frame of the move, place the machine down and reset it. */
        if (car->respawn_timer == 20) {
            u16 timer;
            f32 energy;
            u32 restore;
            u8 respawns;
            f32 half;

            car->pos.x = car->respawn_to_mtx[0][3];
            car->pos.y = car->respawn_to_mtx[1][3];
            car->pos.z = car->respawn_to_mtx[2][3];
            mathutil_mtx_sq_copy(car->respawn_from_mtx, car->orientation);
            car->orientation[2][3] = 0.0f;
            car->orientation[1][3] = 0.0f;
            car->orientation[0][3] = 0.0f;
            mathutil_mtx_copy(car->respawn_from_body_mtx, car->body_mtx);
            car->body_mtx[0][3] = car->pos.x;
            car->body_mtx[1][3] = car->pos.y;
            car->body_mtx[2][3] = car->pos.z;
            /* coli_car_reset (not full) at the target, keeping the timer and CAR_FLAG_RESTORE; one more respawn
             * counted, drive_frames 60. */
            timer = car->respawn_timer;
            energy = car->energy;
            restore = car->flags & CAR_FLAG_RESTORE;
            respawns = car->respawn_count;
            mathutil_mtxA_push();
            mathutil_mtxA_from_mtx(car->respawn_to_mtx);
            coli_car_reset(car, FALSE);
            car->respawn_timer = timer;
            car->flags |= CAR_FLAG_STARTED;
            car->drive_frames = 60;
            car->respawn_count = respawns + 1;
            car->flags |= restore;
            /* Keep at least half the maximum energy, or the energy it had. */
            half = (f32)car->energy_max * 0.5f;
            if (energy <= half) {
                car->energy = half;
            } else {
                car->energy = energy;
            }
            car_course_update_simple(car, TRUE);
            mathutil_mtxA_pop();
            car->flags |= CAR_FLAG_HELD;
            /* The four wall corners' sweep start = the point (0, 1, 0) through matrix A; then one wall check. */
            mathutil_mtxA_push();
            mathutil_mtxA_translate_xyz(0.0f, 1.0f, 0.0f);
            coli_mtxa_get_translation(&car->wall_corners[0].sweep_start);
            coli_mtxa_get_translation(&car->wall_corners[1].sweep_start);
            coli_mtxa_get_translation(&car->wall_corners[2].sweep_start);
            coli_mtxa_get_translation(&car->wall_corners[3].sweep_start);
            coli_car_hit_walls(car);
            mathutil_mtxA_pop();
            return FALSE;
        }
        /* The machine is still being moved, so its physics are skipped. */
        return TRUE;
    }
    /* Before the move starts, capture the current pose and find the track-center target. */
    if (car->respawn_timer < 180) {
        if (car->respawn_timer == 150) {
            car->respawn_t = 0.0f;
            car->respawn_t_step = 0.0f;
            mathutil_mtx_sq_copy(car->orientation, car->respawn_from_mtx);
            car->respawn_from_mtx[0][3] = car->pos.x;
            car->respawn_from_mtx[1][3] = car->pos.y;
            car->respawn_from_mtx[2][3] = car->pos.z;
            mathutil_mtx_copy(car->body_mtx, car->respawn_from_body_mtx);
            mathutil_mtxA_push();
            car_place_on_track_center(car);
            mathutil_mtxA_to_mtx(car->respawn_to_mtx);
            mathutil_mtxA_pop();
            return TRUE;
        }
        return FALSE;
    }
    /* Keep the body matrix translation in step with the position. */
    car->body_mtx[0][3] = car->pos.x;
    car->body_mtx[1][3] = car->pos.y;
    car->body_mtx[2][3] = car->pos.z;
    return FALSE;
}

/* Clears the course tracking records of machine `car` (the title module's demo playback, operation.c):
 * its four track queries (coli_car_query_init), its curve key cache and where it is on the course
 * (coli_car_course_reset without the laps and times; all inlined on the console). */
/* @orig main_rel 0x0002C688 */
void coli_car_reset_tracking(Car* car) {
    s32 i;

    for (i = 0; i < 4; i++) {
        coli_car_query_init(car->track_queries[i]);
    }
    coli_car_cache_clear(car->curve_cache);
    coli_car_course_reset(car->course, FALSE);
}
