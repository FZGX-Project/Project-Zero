/* stcoli.h - the course collision code of main.rel (dtk unit "stcoli"; its assert strings and the
 * neighbouring unit "coli" name the source file coli.c): the course collision data
 * (stage/COLI_COURSE<nn>.lz), the track search ("m_search") and the collision queries. */
/* Subsystem document: docs/game/collision.md */
#ifndef FZGX_MAIN_STCOLI_H
#define FZGX_MAIN_STCOLI_H

#define UNIT_main_rel_stcoli

#include "game.h"
#include "dol/avload.h"
#include "main/background.h"
#include "main/car.h"
#include "main/stcoli_types.h" /* ColiCurveCache, ColiTrackInfo, ColiTrackQuery */

/* ---------------------------------------------------------------------------------------------
 * The course collision data (stage/COLI_COURSE<nn>.lz).
 *
 * port: on the console the decompressed file is used in place (its 32-bit file offsets are turned
 * into pointers by coli_course_load). Natively coli_file.c converts the file into these structures
 * (host byte order, real pointers). The offsets in the comments are the console (file) ones; pointer
 * fields marked "file" are offsets in the file. */

/* A plane in the form dot(normal, p) + d (positive in front of the plane). */
typedef struct ColiPlane {
    /* 0x00 */ f32 d;
    /* 0x04 */ Vec normal;
} ColiPlane; /* size = 0x10 */

/* A collision polygon: its plane, its corners and, after the corners, the inward normals of its
 * edges (edge i goes from corner i to corner i + 1). Triangles (ColiTri) and quads (ColiQuad)
 * share this layout; the functions that handle both take a ColiPoly and the corner count. */
typedef struct ColiPoly {
    /* 0x00 */ ColiPlane plane;
    /* 0x10 */ Vec pts[8]; /* corners [0, n), edge normals [n, 2n) */
} ColiPoly;                /* size = 0x70 (a quad) */

typedef struct ColiTri {
    /* 0x00 */ ColiPlane plane;
    /* 0x10 */ Vec verts[3];
    /* 0x34 */ Vec edge_normals[3];
} ColiTri; /* size = 0x58 */

typedef ColiPoly ColiQuad; /* size = 0x70: verts pts[0..3], edge normals pts[4..7] */

/* A triangle seen as a ColiPoly (same layout up to its edge normals). */
static inline const ColiPoly* coli_tri_poly(const ColiTri* tri) { return (const ColiPoly*)(const void*)tri; }

/* Number of polygon lists of a collision mesh grid cell: surface kinds 0..10, kind 10 has three more
 * variants (one per screen count 2, 3, 4: coli_course_hit). */
#define COLI_MESH_KIND_NUM 11
#define COLI_MESH_GRID_NUM 14

/* The animation curves of a transform: scale x/y/z, rotation x/y/z (degrees), position x/y/z, in
 * this order; a curve with no keys uses the constant of the structure that holds it (ColiTrackSeg.scale, ...). */
#define COLI_CURVE_NUM 9
typedef struct ColiCurves {
    /* 0x00 */ s32 counts[COLI_CURVE_NUM];
    /* 0x24 */ AnimCurveKey* keys[COLI_CURVE_NUM]; /* file */
} ColiCurves;                                     /* size = 0x48 */
enum {
    COLI_CURVE_SCALE_X,
    COLI_CURVE_SCALE_Y,
    COLI_CURVE_SCALE_Z,
    COLI_CURVE_ROT_X,
    COLI_CURVE_ROT_Y,
    COLI_CURVE_ROT_Z,
    COLI_CURVE_POS_X,
    COLI_CURVE_POS_Y,
    COLI_CURVE_POS_Z
};

/* A curve given by its key count and keys (six of them in a ColiCurveSet). */
typedef struct ColiCurve {
    /* 0x00 */ s32 count;
    /* 0x04 */ AnimCurveKey* keys; /* file */
} ColiCurve;                       /* size = 0x8 */

typedef struct ColiCurveSet {
    /* 0x00 */ ColiCurve curves[6];
} ColiCurveSet; /* size = 0x30 */

/* ColiTrackSeg.flags (see also the cross-section kinds COLI_SEG_FLAG_* below, same bits) */
#define COLI_TRACK_SEG_SKIP 0x00000002u        /* not searched */
#define COLI_TRACK_SEG_WALL_NEG_X 0x00000400u  /* a wall at x = -0.5 of the surface (ColiTrackSeg.wall_height_neg_x) */
#define COLI_TRACK_SEG_WALL_POS_X 0x00000800u  /* a wall at x = +0.5 of the surface (ColiTrackSeg.wall_height_pos_x) */
#define COLI_TRACK_SEG_WALLS 0x00000C00u
#define COLI_TRACK_SEG_WALL_NEG_X_FRAME 0x00001000u /* the -x wall uses ColiTrackSeg.wall_frame */
#define COLI_TRACK_SEG_WALL_POS_X_FRAME 0x00002000u /* the +x wall uses ColiTrackSeg.wall_frame */
#define COLI_TRACK_SEG_SEARCH_SKIP 0x001E0002u /* children with one of these bits are not searched */
#define COLI_TRACK_SEG_ZONES 0x001E0000u /* zone segments (coli_track_seg_search_zone) */
/* the zones (ColiWork.zone_flags, Car.ground_zone_flags; coli_car_touch_zones turns them into the machine's
 * Car.flags3 surface flags, as the COLI_TOUCH_* kinds of the same name) */
#define COLI_TRACK_SEG_ZONE_DAMAGE 0x00020000u   /* CAR_FLAG3_DAMAGE */
#define COLI_TRACK_SEG_ZONE_DIRT 0x00040000u     /* CAR_FLAG3_DIRT (not while boosting) */
#define COLI_TRACK_SEG_ZONE_SLIPPERY 0x00080000u /* CAR_FLAG3_SLIPPERY */
#define COLI_TRACK_SEG_ZONE_PIT 0x00100000u      /* CAR_FLAG3_PIT */
/* the segment table index: cntlzw(flags & COLI_TRACK_SEG_KIND_MASK) (6..14, 32 for none) */
#define COLI_TRACK_SEG_KIND_MASK 0x03FE0000u
#define COLI_TRACK_SEG_KIND_NUM 33
#define COLI_TRACK_SEG_COUNT 0x04000000u /* takes a new ColiSegment slot in the search */

/* The frame of the walls of a track segment flagged COLI_TRACK_SEG_*_FRAME. */
typedef struct ColiSegWallFrame {
    /* 0x00 */ Mtx mtx;
    /* 0x30 */ f32 width; /* replaces the scale.x of the segment */
} ColiSegWallFrame;       /* size = 0x34 */

/* A node of a track segment tree: a transform (constant or animated) applied to its children; the
 * leaves with a cross-section kind (COLI_SEG_FLAG_*) are the track surface. */
typedef struct ColiTrackSeg ColiTrackSeg;
struct ColiTrackSeg {
    /* 0x00 */ u32 flags;
    /* 0x04 */ ColiCurves* curves; /* file */
    /* 0x08 */ ColiSegWallFrame* wall_frame; /* file */
    /* 0x0C */ s32 child_count;
    /* 0x10 */ ColiTrackSeg* children; /* file */
    /* 0x14 */ Vec scale;
    /* 0x20 */ Vec rot; /* degrees */
    /* 0x2C */ Vec pos;
    /* 0x38 */ u32 area_mask; /* background area bits (BackgroundWork.area_mask) of the course part */
    /* 0x3C */ f32 wall_height_pos_x;
    /* 0x40 */ f32 wall_height_neg_x;
    /* 0x44 */ u8 unused_44[8]; /* not used by the game; coli_file.c copies it */
    /* 0x4C */ s32 branch; /* 0: every branch, else only searched for this checkpoint index */
};                         /* size = 0x50 */

/* A checkpoint of a track node: the part of the course between two planes. */
typedef struct ColiCheckpoint {
    /* 0x00 */ f32 t_start; /* segment curve time at the start plane */
    /* 0x04 */ f32 t_end;
    /* 0x08 */ ColiPlane plane_start;
    /* 0x18 */ Vec pos_start;
    /* 0x24 */ ColiPlane plane_end;
    /* 0x34 */ Vec pos_end;
    /* 0x40 */ f32 dist_start; /* distance along the course at the start */
    /* 0x44 */ f32 dist_end;
    /* 0x48 */ f32 width; /* of the track there (the nearest-node search measures from its edge) */
    /* 0x4C */ s8 link_start; /* continues into the previous node */
    /* 0x4D */ s8 link_end;   /* continues into the next node */
    /* 0x4E */ u8 pad_4E[2];
} ColiCheckpoint; /* size = 0x50 */

/* A node of the course: its checkpoints (one per parallel branch) and its segment tree. */
typedef struct ColiTrackNode {
    /* 0x00 */ s32 checkpoint_count;
    /* 0x04 */ ColiCheckpoint* checkpoints; /* file */
    /* 0x08 */ ColiTrackSeg* seg;           /* file; consecutive nodes may share a tree */
} ColiTrackNode;                            /* size = 0xC */

struct ColiObjectTemplate;

/* A placed object of a collision mesh (ColiMesh.objs): drawn with the mesh's transform by
 * screen_effect.c (stage_draw_mesh_objects), its LOD chosen by its largest scale. */
typedef struct ColiMeshObj {
    /* 0x00 */ struct ColiObjectTemplate* tmpl; /* file */
    /* 0x04 */ Vec pos;
    /* 0x10 */ s16 rot[3];
    /* 0x16 */ u8 pad_16[2];
    /* 0x18 */ Vec scale;
} ColiMeshObj; /* size = 0x24 (console) */

/* ColiMesh.anim_flags */
#define COLI_MESH_ANIM_NO_LOOP 0x1 /* the mesh animation is not repeated (screen_effect.c) */

/* A collision mesh of the course (the static mesh and the moving ones): triangles and quads sorted
 * into a grid of cells on the x/z plane, a list of polygon indices (s16, ended by a negative one) per
 * cell and surface kind. */
typedef struct ColiMesh {
    /* 0x000 */ Vec pos;
    /* 0x00C */ s16 rot[3];
    /* 0x012 */ u16 anim_flags; /* COLI_MESH_ANIM_NO_LOOP */
    /* 0x014 */ ColiCurveSet* curves; /* file: rotation x/y/z (degrees), position x/y/z over time
                                         (screen_effect.c stage_animate_meshes) */
    /* 0x018 */ Vec pivot;
    /* 0x024 */ ColiTri* tris;                         /* file (no count: indexed by the grids' lists) */
    /* 0x028 */ s16** tri_grids[COLI_MESH_GRID_NUM];   /* file: grid_nx * grid_nz cell lists each */
    /* 0x060 */ f32 grid_x;                            /* x of the grid's first cell */
    /* 0x064 */ f32 grid_z;
    /* 0x068 */ f32 cell_w; /* size of a cell along x */
    /* 0x06C */ f32 cell_d; /* along z */
    /* 0x070 */ s32 grid_nx;
    /* 0x074 */ s32 grid_nz;
    /* 0x078 */ ColiQuad* quads;                       /* file */
    /* 0x07C */ s16** quad_grids[COLI_MESH_GRID_NUM];  /* file */
    /* 0x0B4 */ u32 unused_0B4;   /* not used by the game; coli_file.c copies it */
    /* 0x0B8 */ void* unused_0B8; /* not used by the game: a file pointer to a structure of unknown layout;
                                   * coli_file.c leaves it NULL */
    /* 0x0BC */ u32 unused_0BC;   /* not used by the game; coli_file.c copies it */
    /* 0x0C0 */ void* unused_0C0; /* as unused_0B8 */
    /* 0x0C4 */ u32 unused_0C4;   /* not used by the game; coli_file.c copies it */
    /* 0x0C8 */ void* unused_0C8; /* as unused_0B8 */
    /* 0x0CC */ u32 unused_0CC;   /* not used by the game; coli_file.c copies it */
    /* 0x0D0 */ void* unused_0D0; /* as unused_0B8 */
    /* 0x0D4 */ u32 obj_count;         /* number of objs */
    /* 0x0D8 */ ColiMeshObj* objs;     /* file: placed objects (screen_effect.c) */
    /* 0x0DC */ u32 origin_tmpl_count; /* number of origin_tmpls */
    /* 0x0E0 */ struct ColiObjectTemplate** origin_tmpls; /* file: objects drawn at the mesh's origin
                                                           (screen_effect.c) */
    /* 0x0E4 */ u32 unused_0E4;   /* not used by the game; coli_file.c copies it */
    /* 0x0E8 */ void* unused_0E8; /* as unused_0B8 */
    /* 0x0EC */ u8 unused_0EC[8]; /* not used by the game; coli_file.c copies it */
    /* 0x0F4 */ f32* point;  /* file: 4 f32, a point and [3] (copied to ColiMeshInst.unk_98) */
    /* 0x0F8 */ u8 unused_0F8[0xC]; /* not used by the game; coli_file.c copies it */
    /* 0x104 */ u32 flags;   /* copied to ColiMeshInst.flags */
    /* 0x108 */ f32 anim_loop_start; /* in stage frames: the animation repeats over anim_loop_start ..
                                         anim_loop_end (screen_effect.c stage_animate_meshes) */
    /* 0x10C */ f32 anim_loop_end;   /* both 0: the header's mesh_anim_loop_start / _end (coli_course_load) */
    union {
        struct {
            /* 0x110 */ void* unused_110; /* not used by the game; the same bytes as tex_scroll */
            /* 0x114 */ void* unused_114; /* not used by the game; the same bytes as tex_scroll */
            /* 0x118 */ void* unused_118; /* not used by the game; the same bytes as tex_scroll */
            /* 0x11C */ void* unused_11C; /* not used by the game; the same bytes as tex_scroll */
        };
        /* 0x110 */ f32* tex_scroll[4]; /* the same: per texture stage, the u and v scroll speeds (per
                                           second of the background animation time, screen_effect.c) */
    };
    /* 0x120 */ u8 unused_120[0x390]; /* not used by the game; coli_file.c copies it */
} ColiMesh; /* size = 0x4B0 */

/* Run-time state of a ColiMesh (g_coli_mesh_insts, one per mesh). */
typedef struct ColiMeshInst {
    /* 0x00 */ u32 flags;
    /* 0x04 */ u8 unused_04[4];
    /* 0x08 */ Vec pos;
    /* 0x14 */ Vec offset; /* pos - pivot, from pos before stage_animate_meshes moves it */
    /* 0x20 */ s16 rot[3];
    /* 0x26 */ s16 prev_rot[3];
    /* 0x2C */ Mtx mtx;      /* the mesh's transform now */
    /* 0x5C */ Mtx prev_mtx; /* mtx as it was before the last stage_animate_meshes, then moved by -pivot (built
                                from offset and prev_rot; T(-pivot) after the record is set up) */
    /* 0x8C */ Vec point;   /* ColiMesh.point[0..2] transformed by mtx every frame (stage_update_mesh_points) */
    /* 0x98 */ f32 unk_98;  /* ColiMesh.point[3] (coli_course_load, stage_init_meshes); nothing reads it */
    /* 0x9C */ u32 unk_9C;  /* kept by coli_course_load and stage_init_meshes when they clear the record; nothing
                               sets it (0 from the allocation on) */
} ColiMeshInst;            /* size = 0xA0 */

/* One level of detail of a scene object template: its model, found by name in the stage's model
 * archives (coli_course_link_models). */
typedef struct ColiObjectLod {
    /* 0x00 */ u32 flags; /* COLI_OBJECT_LOD_* (set by coli_course_link_models) */
    /* 0x04 */ char* name;     /* file */
    /* 0x08 */ GmaModel* model;
    /* 0x0C */ f32 distance;
} ColiObjectLod; /* size = 0x10 */
/* (models of one opaque mesh and no translucent one) the mesh has a texture without GMA_TEX_ENV_MAP */
#define COLI_OBJECT_LOD_PLAIN_TEX 0x8u
/* ... the mesh has a texture with GMA_TEX_ENV_MAP (background.c loads the environment map matrix) */
#define COLI_OBJECT_LOD_ENV_MAP_TEX 0x10u

/* The collision of an object: triangles and quads in the object's space inside a bounding sphere. */
typedef struct ColiObjectColi {
    /* 0x00 */ u32 flags; /* surface kinds (bits 11..14, see coli_course_hit) */
    /* 0x04 */ Vec center;
    /* 0x10 */ f32 radius;
    /* 0x14 */ s32 tri_count;
    /* 0x18 */ s32 quad_count;
    /* 0x1C */ ColiTri* tris;   /* file */
    /* 0x20 */ ColiQuad* quads; /* file */
} ColiObjectColi;               /* size = 0x24 */

/* A scene object template. */
typedef struct ColiObjectTemplate {
    /* 0x00 */ u32 flags;
    /* 0x04 */ s32 lod_count;
    /* 0x08 */ ColiObjectLod* lods; /* file */
    /* 0x0C */ ColiObjectColi* coli; /* file */
} ColiObjectTemplate;                /* size = 0x10 */

/* The animation of an object (ColiObject.anim): 11 curves (background.c bg_objects_animate evaluates
 * them, index COLI_OBJECT_ANIM_*). */
typedef struct ColiObjectAnimCurve {
    /* 0x00 */ s32 cursor[4];          /* per screen: key index cache of anim_curve_eval_cached */
    /* 0x10 */ s32 count;              /* number of keys */
    /* 0x14 */ AnimCurveKey* keys;     /* file: the keys (NULL: the curve is not animated) */
} ColiObjectAnimCurve;                 /* size = 0x18 */
#define COLI_OBJECT_ANIM_SCALE_X 0
#define COLI_OBJECT_ANIM_SCALE_Y 1
#define COLI_OBJECT_ANIM_SCALE_Z 2
#define COLI_OBJECT_ANIM_ROT_X 3 /* degrees */
#define COLI_OBJECT_ANIM_ROT_Y 4
#define COLI_OBJECT_ANIM_ROT_Z 5
#define COLI_OBJECT_ANIM_POS_X 6
#define COLI_OBJECT_ANIM_POS_Y 7
#define COLI_OBJECT_ANIM_POS_Z 8
#define COLI_OBJECT_ANIM_VISIBLE 9 /* below 0.5: the object is hidden */
#define COLI_OBJECT_ANIM_FADE 10   /* ColiObject.fade */
#define COLI_OBJECT_ANIM_NUM 11
typedef struct ColiObjectAnim {
    /* 0x000 */ f32 start;     /* first frame of the animation (60 frames per second) */
    /* 0x004 */ f32 end;       /* end frame (the animation loops, or holds at it with COLI_OBJECT_EXTRA_ANIM_HOLD) */
    /* 0x008 */ s32 frame[4];  /* per screen, objects with flag 0x40000: the frame of the triggered
                                * animation; -1 not triggered, -2 finished and held */
    /* 0x018 */ u32 trigger_box_mask; /* coli_course_box_flags bits (car position) that trigger it */
    /* 0x01C */ ColiObjectAnimCurve curves[COLI_OBJECT_ANIM_NUM];
} ColiObjectAnim; /* size = 0x124 */

/* One motion of a skeleton-animated object (ColiObjectSkeleton.motions). */
typedef struct ColiObjectMotion {
    /* 0x00 */ s32 start;     /* first frame */
    /* 0x04 */ s32 end;       /* end frame (start == end == 0: follows the skeleton's own frame) */
    /* 0x08 */ u8 motion_no;  /* plays the skeleton's motion "M<motion_no>" */
    /* 0x09 */ u8 flags;      /* bits 5..7: BackgroundWork.player_mask bits it plays for; bit 0: holds
                               * at the end instead of stopping */
    /* 0x0A */ u8 unused_0A;  /* not used by the game; coli_file.c copies it */
    /* 0x0B */ s8 box_bit;    /* coli_course_box_flags bit (16 + box_bit) of the car that starts it;
                               * negative: it plays without a trigger */
    /* 0x0C */ s32 frame[4];  /* per screen: current frame, -1 idle, -2 finished and held */
} ColiObjectMotion;           /* size = 0x1C */

typedef struct MotModel MotModel;

/* The skeleton animation of an object (ColiObject.skeleton, objects with flag 0x1000). */
typedef struct ColiObjectSkeleton {
    /* 0x00 */ s32 kind;               /* index into background.c's skeleton object kinds (set at load) */
    /* 0x04 */ MotModel* model;        /* the skeleton (allocated by background.c bg_motion_load) */
    /* 0x08 */ s32 count;              /* number of motions */
    /* 0x0C */ ColiObjectMotion* motions; /* file */
} ColiObjectSkeleton;

/* The transform an object had in the previous frame (ColiObject.prev). */
typedef struct ColiObjectPrev {
    /* 0x00 */ void* scrolls[4]; /* file */
    /* 0x10 */ Vec pos;
    /* 0x1C */ s16 rot[3];
    /* 0x22 */ u8 pad_22[2];
    /* 0x24 */ Vec scale;
} ColiObjectPrev; /* size >= 0x30 */

/* What ColiObjectPrev.scrolls[n] point at (bg_aur.c): the texture scroll of texture layer n of the
 * object's model, in texture units per second (u along s, v along t). */
typedef struct ColiObjectScroll {
    /* 0x0 */ f32 u;
    /* 0x4 */ f32 v;
} ColiObjectScroll; /* size = 0x8 */

/* A scene object of the course. */
typedef struct ColiObject {
    /* 0x00 */ u32 flags; /* bits 0..3: the screen counts (1 << (n - 1)) it collides in;
                           * COLI_OBJECT_FLAG_TOUCHED, COLI_OBJECT_FLAG_DAMAGING */
    /* 0x04 */ u32 area_mask; /* drawn only when it shares a bit with BackgroundWork.area_mask */
    /* 0x08 */ ColiObjectTemplate* tmpl; /* file */
    /* 0x0C */ Vec pos;
    /* 0x18 */ s16 rot[3];
    /* 0x1E */ u16 extra_flags; /* bits 8..11: the races it is in (BackgroundWork.race_object_bits: one bit per story
                                 * difficulty, else COLI_OBJECT_EXTRA_ALL_RACES; background.c and the object
                                 * collisions test it); COLI_OBJECT_EXTRA_ANIM_HOLD, COLI_OBJECT_EXTRA_TIME_OFFSET;
                                 * bits 14..15: animation group (BackgroundWork.anim_*) */
    /* 0x20 */ Vec scale;
    /* 0x2C */ f32 fade; /* COLI_OBJECT_ANIM_FADE: 1.0 or more hides the object */
    /* 0x30 */ ColiObjectAnim* anim;   /* file */
    /* 0x34 */ ColiObjectPrev* prev;   /* file */
    /* 0x38 */ ColiObjectSkeleton* skeleton; /* file */
    /* 0x3C */ Mtx* mtx;             /* file: if set, the object's transform */
} ColiObject;                        /* size = 0x40 */

/* ColiObject.flags */
/* set when a machine touches the object (coli_course_touch_objects); bg_objects_animate turns it into
 * COLI_OBJECT_FLAG_DAMAGING (objects with flag 0x20000, when it animates more than one object) */
#define COLI_OBJECT_FLAG_TOUCHED 0x20000000u
/* touching the object only reports COLI_TOUCH_DAMAGE (coli_course_touch_objects); bg_objects_draw draws
 * g_game_extra_gma[2]'s model 32 in its place */
#define COLI_OBJECT_FLAG_DAMAGING 0x40000000u

/* ColiObject.extra_flags */
/* the object's animation holds at its end instead of looping (bg_objects_animate, bg_spot_update) */
#define COLI_OBJECT_EXTRA_ANIM_HOLD 1
/* the object's animation time is shifted by BackgroundWork.time_offset (bg_objects_animate) */
#define COLI_OBJECT_EXTRA_TIME_OFFSET 0x80
/* bits 8..11 all set: bg_init's BackgroundWork.race_object_bits unless story mode's level is 0, 1 or 2 (then
 * 0x100, 0x200 or 0x400) */
#define COLI_OBJECT_EXTRA_ALL_RACES 0xF00

/* An entry of ColiCourse.unused_60 (unused_5C of them): an object template placed
 * with a transform, laid out like ColiMeshObj. Nothing but the loader reads them. */
typedef struct ColiCoursePlacedObj {
    /* 0x00 */ ColiObjectTemplate* tmpl; /* file: an element of ColiCourse.templates */
    /* 0x04 */ Vec pos;
    /* 0x10 */ s16 rot[3];
    /* 0x16 */ u8 pad_16[2];
    /* 0x18 */ Vec scale;
} ColiCoursePlacedObj; /* size = 0x24 */

/* Lists of the course header whose entries are only fixed up by the console (layouts unknown beyond
 * their pointers; nothing reads them; natively their
 * pointers stay NULL, coli_file.c). */

typedef struct ColiCourseUnk78 {
    /* 0x00 */ void* unused_00;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x04 */ u8 unused_04[0x20]; /* not used by the game; coli_file.c copies it */
    /* 0x24 */ void* unused_24;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x28 */ u32 unused_28;      /* not used by the game; coli_file.c copies it */
    /* 0x2C */ void* unused_2C;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x30 */ u32 unused_30;      /* not used by the game; coli_file.c copies it */
    /* 0x34 */ void* unused_34;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x38 */ u32 unused_38;      /* not used by the game; coli_file.c copies it */
    /* 0x3C */ void* unused_3C;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x40 */ u32 unused_40;      /* not used by the game; coli_file.c copies it */
    /* 0x44 */ void* unused_44;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x48 */ u32 unused_48;      /* not used by the game; coli_file.c copies it */
    /* 0x4C */ void* unused_4C;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x50 */ u32 unused_50;      /* not used by the game; coli_file.c copies it */
    /* 0x54 */ void* unused_54;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x58 */ u8 unused_58[4];    /* not used by the game; coli_file.c copies it */
    /* 0x5C */ void* unused_5C;    /* not used by the game; coli_file.c leaves it NULL (the console fixed it
                                    * up only when unused_4C was set) */
    /* 0x60 */ u8 unused_60[0x10]; /* not used by the game; coli_file.c copies it */
} ColiCourseUnk78; /* size = 0x70 */

typedef struct ColiCourseUnk8C {
    /* 0x00 */ u8 unused_00[0xC];  /* not used by the game; coli_file.c copies it */
    /* 0x0C */ void* unused_0C;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x10 */ u32 unused_10;      /* not used by the game; coli_file.c copies it */
    /* 0x14 */ void* unused_14;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x18 */ u32 unused_18;      /* not used by the game; coli_file.c copies it */
    /* 0x1C */ void* unused_1C;    /* not used by the game; coli_file.c leaves it NULL */
    /* 0x20 */ u8 unused_20[0x80]; /* not used by the game; coli_file.c copies it */
} ColiCourseUnk8C; /* size = 0xA0 */

/* An entry of ColiCourse.anim_points (anim_point_count of them). phys.c (phys_place_from_course) places
 * its ROCK objects there (one per entry, animated by `curves`); on course 0x25 it places FLAG0 objects at the
 * entries whose param bits 0..3 equal the story difficulty instead. */
typedef struct ColiCourseAnimPoint {
    /* 0x00 */ u8 unused_00[2]; /* not used by the game; coli_file.c copies it */
    /* 0x02 */ u8 start_delay; /* phys.c: the rock's animation waits 20 * start_delay frames
                                * (PhysObj.anim_frame = -20 * start_delay) */
    /* 0x03 */ u8 param; /* bits 0..3: story difficulty of the entry (course 0x25); phys.c copies the
                           * byte to the rock's PhysObj.object */
    /* 0x04 */ Vec scale_mul; /* phys.c: the rock's scale is scale * scale_mul */
    /* 0x10 */ ColiCurveSet* curves; /* file: rotation x/y/z (degrees) and position x/y/z added to the
                                      * entry's transform (curves 0..2 and 3..5) */
    /* 0x14 */ Vec scale;
    /* 0x20 */ Vec rot; /* degrees */
    /* 0x2C */ Vec pos;
} ColiCourseAnimPoint; /* size = 0x38 */

/* An entry of ColiCourse.points (point_count of them): a point of the course; bg_aur.c emits sparks there
 * (bg_aur_sparks_update); phys.c (phys_place_from_course) places FLAG0 / ETANK objects at the entries
 * with COLI_COURSE_POINT_FLAG0_OBJ / COLI_COURSE_POINT_ETANK_OBJ. */
typedef struct ColiCoursePoint {
    /* 0x00 */ Vec pos;
    /* 0x0C */ s16 rot[3]; /* 0x10000 = full turn */
    /* 0x12 */ u8 pad_12[2];
    /* 0x14 */ Vec scale;
    /* 0x20 */ u32 flags; /* COLI_COURSE_POINT_FLAG0_OBJ, COLI_COURSE_POINT_ETANK_OBJ */
} ColiCoursePoint; /* size = 0x24 */

/* ColiCoursePoint.flags */
/* phys_place_from_course places a PHYS_KIND_FLAG0 object at the point */
#define COLI_COURSE_POINT_FLAG0_OBJ 0x40000000u
/* phys_place_from_course places a PHYS_KIND_ETANK object at the point (when not COLI_COURSE_POINT_FLAG0_OBJ) */
#define COLI_COURSE_POINT_ETANK_OBJ 0x80000000u

/* A box of the course that flags positions inside it (coli_course_box_flags). */
typedef struct ColiCourseBox {
    /* 0x00 */ Vec pos;
    /* 0x0C */ s16 rot[3];
    /* 0x12 */ u8 pad_12[2];
    /* 0x14 */ Vec size; /* the box reaches 5 * size to each side */
    /* 0x20 */ u32 flags;
} ColiCourseBox;          /* size = 0x24 */

/* An area of the course (ColiCourse.areas, coli_course_get_areas; the list ends with an entry whose
 * dist_to is -1). enemy_ctrl.c drives the computer machines into them (kind 1: the pit areas that
 * refill the energy, kind 3: dash plates). Distances are along the course (CarCourse.lap_distance), lateral
 * positions in course widths (+-0.5: the edges). */
typedef struct ColiSurfaceArea {
    /* 0x00 */ f32 dist_from;
    /* 0x04 */ f32 dist_to;
    /* 0x08 */ f32 lateral_from; /* round courses: may be larger than lateral_to (the area wraps around) */
    /* 0x0C */ f32 lateral_to;
    /* 0x10 */ u8 kind;   /* COLI_AREA_* */
    /* 0x11 */ u8 branch; /* the course branch (CarCourse.seg_index) the area is on, 0: any */
    /* 0x12 */ u8 pad_12[2];
} ColiSurfaceArea; /* size = 0x14 */

/* ColiSurfaceArea.kind values enemy_ctrl.c knows */
#define COLI_AREA_PIT 1
#define COLI_AREA_DASH 3

/* The course fog settings (ColiCourse.fog): only the first byte is read (screen_effect.c stage_init_fog; the
 * fog distances and colour are curves of ColiCourse.fog_curves). Nothing reads the rest. */
typedef struct ColiCourseFog {
    /* 0x00 */ s8 type; /* GXFogType */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ f32 unused_04;    /* not used by the game; coli_file.c copies it */
    /* 0x08 */ f32 unused_08;    /* not used by the game; coli_file.c copies it */
    /* 0x0C */ f32 unused_0C[3]; /* not used by the game; coli_file.c copies it */
    /* 0x18 */ f32 unused_18[3]; /* not used by the game; coli_file.c copies it */
} ColiCourseFog;              /* size = 0x24 */

/* The course collision file header. */
typedef struct ColiCourse {
    /* 0x00 */ f32 mesh_anim_loop_start; /* the loop range of every mesh whose own range is 0 .. 0 */
    /* 0x04 */ f32 mesh_anim_loop_end;
    /* 0x08 */ s32 track_node_count;
    /* 0x0C */ ColiTrackNode* track_nodes; /* file */
    /* 0x10 */ s32 unused_10; /* not used by the game; coli_file.c copies it */
    /* 0x14 */ void* areas; /* file */
    /* 0x18 */ s32 mesh_count;
    /* 0x1C */ ColiMesh* meshes; /* file */
    /* 0x20 */ u32* unused_20;   /* not used by the game; coli_file.c converts it (5 words) */
    /* 0x24 */ f32* fall_base_y; /* file: one f32: [0] - 900 is the lowest a machine may fall (stcoli.c 0x24A4C) */
    /* 0x28 */ u32 unused_28;   /* not used by the game; coli_file.c copies it */
    /* 0x2C */ void* unused_2C; /* not used by the game: a file pointer to a structure of unknown layout;
                                 * coli_file.c leaves it NULL */
    /* 0x30 */ u8 unused_30[0xC]; /* not used by the game; coli_file.c copies it */
    /* 0x3C */ void* unused_3C; /* as unused_2C */
    /* 0x40 */ u32 unused_40;   /* not used by the game; coli_file.c copies it */
    /* 0x44 */ void* unused_44; /* as unused_2C */
    /* 0x48 */ s32 object_count;
    /* 0x4C */ s32 coli_object_first;  /* coli_course_hit tests objects from here on */
    /* 0x50 */ s32 touch_object_first; /* coli_course_touch_objects tests objects from here on */
    /* 0x54 */ ColiObject* objects;    /* file */
    /* 0x58 */ u32 unused_58; /* not used by the game; coli_file.c copies it */
    /* 0x5C */ s32 unused_5C; /* not used by the game; coli_file.c copies it */
    /* 0x60 */ ColiCoursePlacedObj* unused_60; /* not used by the game; coli_file.c converts its unused_5C
                                                * entries */
    /* 0x64 */ s32 template_count;
    /* 0x68 */ ColiObjectTemplate* templates; /* file */
    /* 0x6C */ s32 unused_6C; /* not used by the game; coli_file.c copies it */
    /* 0x70 */ ColiObjectTemplate** unused_70; /* not used by the game; coli_file.c converts its unused_6C
                                                * pointers into templates */
    /* 0x74 */ s32 unused_74; /* not used by the game; coli_file.c copies it */
    /* 0x78 */ ColiCourseUnk78* unused_78; /* not used by the game; coli_file.c converts its
                                            * unused_74 entries */
    /* 0x7C */ u8 unused_7C; /* not used by the game; coli_file.c copies it */
    /* 0x7D */ u8 is_loop; /* the course is a closed circuit (the start and the goal meet) */
    /* 0x7E */ u8 pad_7E[2];
    /* 0x80 */ ColiCurveSet* fog_curves; /* file: fog start, end, red, green and blue over time
                                          * (screen_effect.c stage_animate_course_fog) */
    /* 0x84 */ struct ColiCourseFog* fog; /* file: the course fog type (NULL: GX_FOG_PERSP_EXP, screen_effect.c) */
    /* 0x88 */ s32 unused_88; /* not used by the game; coli_file.c copies it */
    /* 0x8C */ ColiCourseUnk8C* unused_8C; /* not used by the game; coli_file.c converts its
                                            * unused_88 entries */
    /* 0x90 */ f32* length;  /* file: one f32, the length of the course */
    /* 0x94 */ s32 bg_box_count;
    /* 0x98 */ ColiCourseBox* bg_boxes; /* file: boxes the background code tests (coli_course_bg_box_flags) */
    /* 0x9C */ s32 box_count;
    /* 0xA0 */ ColiCourseBox* boxes; /* file */
    /* 0xA4 */ u32 point_count;
    /* 0xA8 */ void* points; /* file: point_count ColiCoursePoint entries */
    /* 0xAC */ s32 gate_count;
    /* 0xB0 */ ColiCourseBox* gates; /* file: the gates a machine passes in order in a lap (coli_course_cross_gate;
                                        flags non-zero: an elliptic gate, else a rectangle; 5 * size to each side) */
    /* 0xB4 */ s32 anim_point_count;
    /* 0xB8 */ ColiCourseAnimPoint* anim_points; /* file: anim_point_count entries */
    /* 0xBC */ s16** node_grid; /* file: node_grid_nx * node_grid_nz cells on the x/z plane, each a list of
                                 * track node indices ended by a negative one (NULL: search every node) */
    /* 0xC0 */ f32 node_grid_x; /* x of the grid's first cell */
    /* 0xC4 */ f32 node_grid_z;
    /* 0xC8 */ f32 node_cell_w; /* size of a cell along x */
    /* 0xCC */ f32 node_cell_d; /* along z */
    /* 0xD0 */ s32 node_grid_nx;
    /* 0xD4 */ s32 node_grid_nz;
} ColiCourse; /* size = 0xE8 (0xD8..0xE7 zero) */

/* ---------------------------------------------------------------------------------------------
 * The search work in the locked cache. */

/* ColiSegment.flags: the track segment flags kept by the search (coli_track_seg_search keeps the
 * bits 0x07E00C01 of the segment's flags). The bits below are the ones whose meaning is known (coli.c
 * and the search function of each cross-section kind, s_coli_seg_search_funcs). */
/* the surface is seen from the other side (outside of a cylinder): the curvature is negated and,
 * for the driving frame, the frame is turned upside down */
#define COLI_SEG_FLAG_OUTSIDE 0x00000001u
/* flat cross-section whose height across the width follows the segment's pos.y curve, walls at its ends
 * (coli_track_seg_search_flat_profile) */
#define COLI_SEG_FLAG_FLAT_PROFILE 0x00200000u
/* "stadium" cross-section: a flat bottom and a flat top (ColiSegment.flat_width wide,
 * ColiSegment.height apart) joined by half circles */
#define COLI_SEG_FLAG_STADIUM 0x00400000u
/* open round (circular / elliptic) cross-section: the part of the ellipse below a cut given by the only child's
 * scale.y, or a nearly flat strip (coli_track_seg_search_round_open) */
#define COLI_SEG_FLAG_ROUND_OPEN 0x00800000u
/* closed round (circular / elliptic) cross-section: the whole ellipse, a tube or with COLI_SEG_FLAG_OUTSIDE a
 * cylinder seen from outside (coli_track_seg_search_round_closed) */
#define COLI_SEG_FLAG_ROUND_CLOSED 0x01000000u
/* flat cross-section: the plane y = 0 of the segment's space, -0.5 .. 0.5 widths, walls at its edges
 * (coli_track_seg_search_flat_plane) */
#define COLI_SEG_FLAG_FLAT_PLANE 0x02000000u
/* groups of the cross-section kinds */
#define COLI_SEG_SHAPE_FLAT (COLI_SEG_FLAG_FLAT_PROFILE | COLI_SEG_FLAG_FLAT_PLANE)
#define COLI_SEG_SHAPE_ROUND (COLI_SEG_FLAG_ROUND_OPEN | COLI_SEG_FLAG_ROUND_CLOSED)
#define COLI_SEG_SHAPE_CURVED (COLI_SEG_SHAPE_ROUND | COLI_SEG_FLAG_STADIUM)
/* the flags of a track segment the search keeps */
#define COLI_SEG_KEPT_FLAGS 0x07E00C01u

/* One track segment found under a track position by the search (coli_track_seg_search fills it):
 * its frame and the dimensions of its cross-section (ColiWork.segs, selected by
 * ColiWork.seg_count). */
typedef struct ColiSegment {
    /* 0x00 */ Mtx mtx;     /* frame of the segment at the position (matrix A at search time) */
    /* 0x30 */ Vec scale;   /* scale of the segment; scale.y / scale.x is the curvature (aspect) */
    /* 0x3C */ f32 flat_width; /* stadium: width of the flat bottom/top */
    /* 0x40 */ f32 height;     /* stadium: distance between the flat bottom and top */
    /* 0x44 */ Vec origin;     /* translation of mtx */
    /* 0x50 */ Vec forward;    /* -(z axis of mtx) */
    /* 0x5C */ Vec up;         /* y axis of mtx */
    /* 0x68 */ f32 width;      /* width of the cross-section (round: the diameter) */
    /* 0x6C */ f32 arc;        /* round: part of the full circle the surface covers; else 1.0 */
    /* 0x70 */ Vec center;     /* centre of the cross-section */
    /* 0x7C */ u32 flags;      /* COLI_SEG_FLAG_* */
} ColiSegment; /* size = 0x80 */

/* A collision found by the queries. */
typedef struct ColiHit {
    /* 0x00 */ s32 branch; /* ColiWork.branch / node / node_t when it was found (track hits) */
    /* 0x04 */ s32 node;
    /* 0x08 */ f32 node_t;
    /* 0x0C */ u32 flags; /* surface kinds of what was hit (0: no hit) */
    /* 0x10 */ f32 t;     /* where along the movement */
    /* 0x14 */ Vec pos;
    /* 0x20 */ Vec normal;
    /* 0x2C */ Vec push;     /* how far to push out along the normal */
    /* 0x38 */ Vec wall_pos; /* track wall hits: a point of the wall */
    /* 0x44 */ u32* info_flags; /* track hits: the entry flags of the query's info entry (or NULL) */
} ColiHit;                      /* size = 0x48 (console) */

#define COLI_WORK_SEG_NUM 4
#define COLI_WORK_WALL_NUM 4
#define COLI_WORK_LIST_NUM 8

/* A track segment with walls searched by the current query: the inverse of its frame and its size,
 * so that later segments can tell whether a wall hit is covered by it. */
typedef struct ColiWall {
    /* 0x00 */ Mtx inv_mtx;
    /* 0x30 */ Vec scale;
    /* 0x3C */ f32 height; /* the larger wall height */
} ColiWall;                /* size = 0x40 */

/* Work area of the course collision (g_lc_work + 0x1B0, coli_get_work). */
typedef struct ColiWork {
    /* 0x000 */ f32 radius;  /* of the collision sphere */
    /* 0x004 */ f32 car_half_width; /* the tested machine's Car.half_width (0: no machine); how far the surface of a
                                       segment without walls reaches past its edges */
    /* 0x008 */ s32 last_index; /* last index of the node list / of the found segments */
    /* 0x00C */ s32 branch;     /* checkpoint index of the searched node */
    /* 0x010 */ s32 node;       /* the searched track node */
    /* 0x014 */ f32 node_t;     /* where in its checkpoint (0..1) */
    /* 0x018 */ u32 seg_flags;  /* COLI_SEG_KEPT_FLAGS of every searched segment */
    /* 0x01C */ s32 seg_count;  /* segments found (index of the next one in segs) */
    /* 0x020 */ s32 wall_count;
    /* 0x024 */ u32 zone_flags; /* COLI_TRACK_SEG_ZONES of the zones the old position is in */
    /* 0x028 */ s32 linked; /* the checkpoint links to both neighbours */
    /* 0x02C */ f32 flat_width;
    /* 0x030 */ f32 height;
    /* 0x034 */ ColiHit hits[5];
    /* 0x19C */ ColiHit list[COLI_WORK_LIST_NUM];
    /* 0x3DC */ s32 list_ids[COLI_WORK_LIST_NUM]; /* index into the query's info entries */
    /* 0x3FC */ s32 list_count;
    /* 0x400 */ ColiSegment segs[COLI_WORK_SEG_NUM];
    /* 0x600 */ ColiWall walls[COLI_WORK_WALL_NUM];
    /* 0x700 */ ColiTrackQuery* car_query; /* the track query of the car being tested (NULL: none) */
} ColiWork; /* size = 0x704 */

/* The part of the locked-cache scratch area (g_lc_work) the course collision uses. */
typedef struct StcoliScratch {
    /* 0x000 */ u8 pad_000[0xD4]; /* other units' part of g_lc_work (effect.c EffectLcWork, font.h SpriteLcWork) */
    /* 0x0D4 */ Vec tmp;
    /* 0x0E0 */ u8 pad_0E0[0xD0]; /* as pad_000 */
    /* 0x1B0 */ ColiWork work;
} StcoliScratch;

/* ColiCurveCache, ColiTrackInfo and ColiTrackQuery: main/stcoli_types.h */

/* A track segment search function (the segment kind table s_coli_seg_search_funcs). */
typedef void (*ColiSegSearchFunc)(const Vec* pos, const Vec* prev, u32 flags, ColiTrackSeg* seg, Vec* scale,
                                  ColiTrackQuery* query, ColiCurveCache* cache, s32 node, f32 t);

/* coli_course_touch_objects kinds (its `kinds` argument and result: bit n is mesh surface kind n) */
/* a damaging surface: mesh surface kind 0x80, or an object flagged COLI_OBJECT_FLAG_DAMAGING (coli_car_touch_zones
 * sets CAR_FLAG3_DAMAGE) */
#define COLI_TOUCH_DAMAGE 0x80u
#define COLI_TOUCH_OBJECT 0x4000u
/* the surface kinds coli_car_touch_zones turns into the machine's Car.flags3 surface flags */
#define COLI_TOUCH_PIT 0x2u        /* CAR_FLAG3_PIT (and CAR_FLAG2_USED_PIT) */
#define COLI_TOUCH_DASH_PLATE 0x8u /* CAR_FLAG3_DASH_PLATE (with CAR_FLAG_DASH_BOOST and CAR_FLAG_DASH_START) */
#define COLI_TOUCH_JUMP_PLATE 0x10u /* CAR_FLAG3_JUMP_PLATE (tested only while not CAR_FLAG2_LAUNCHED) */
#define COLI_TOUCH_SLIPPERY 0x20u  /* CAR_FLAG3_SLIPPERY */
#define COLI_TOUCH_DIRT 0x40u      /* CAR_FLAG3_DIRT (not while boosting) */

/* coli_course_hit `flags`: bits 0..10 ask for the mesh surface kinds 0..10 (bit n = kind n, as the kinds of
 * coli_course_touch_objects) */
/* mesh surface kind 2, whose meaning no use tells (coli_course_hit does not test it on the meshes of course 15 with
 * 0x04000000) */
#define COLI_HIT_FLAG_00000004 4u
/* the kinds that make coli_course_hit search the meshes: 0 and 2 (tested as a ray) and COLI_HIT_SWEPT_KINDS; with
 * none of them the meshes are not searched */
#define COLI_HIT_MESH_SEARCH_KINDS 0x705
/* kinds 8..10: tested with the sphere swept from `prev` to `pos` (the other kinds as a ray) */
#define COLI_HIT_SWEPT_KINDS 0x700
/* bits 11..13: the object kinds (ColiObjectColi.flags): an object is tested when it has one of the asked ones */
#define COLI_HIT_OBJECT_KINDS 0x3800

/* ---------------------------------------------------------------------------------------------
 * Globals and functions. */

/* g_coli_course: the loaded course collision data (NULL when none). */
extern ColiCourse* g_coli_course;
/* g_coli_mesh_insts: run-time state of the course's meshes (g_coli_course->mesh_count entries). */
extern ColiMeshInst* g_coli_mesh_insts;
/* g_file_header_buf: 32-byte buffer the course and model loaders read file headers into. */
extern u8 g_file_header_buf[32];

void coli_course_link_models(Gma** const* gma_vars);
void coli_course_load(s32 course, BOOL init_objects);
void coli_course_free(void);
void coli_course_prefetch(s32 course, BOOL permanent);
void* coli_course_get_areas(void);
ColiWork* coli_get_work(void);
BOOL coli_poly_sweep_sphere(Vec* pos, const Vec* prev, const Vec* move, f32* out_t, const ColiPoly* poly, s32 nverts,
                            u32 flags, f32 radius);
BOOL coli_poly_touch_sphere(const Vec* pos, const Vec* prev, const ColiPoly* poly, s32 nverts, f32 radius);
BOOL coli_course_hit(Vec* pos, const Vec* prev, f32* out_t, Vec* out_normal, u32 flags, s32* nodes,
                     s32 node_count, ColiTrackQuery* query, ColiCurveCache* cache, Car* car);
u32 coli_course_touch_objects(Vec* pos, const Vec* prev, u32 kinds, s32 node);
u32 coli_course_box_flags(const Vec* pos, u32 mask);
s32 coli_track_find_node(const Vec* pos, f32* out_t, s32 node, s32* io_branch, BOOL same_branch_count);
f32 coli_track_get_node_t(const Vec* pos, s32 node, s32 branch);
BOOL coli_track_search(const Vec* pos, const Vec* prev, u32 flags, s32* nodes, s32 node_count,
                       ColiTrackQuery* query, ColiCurveCache* cache);
void coli_track_search_node(s32 node, const Vec* pos, f32 t);
s32 coli_work_nearest_seg(const Vec* pos);
BOOL coli_track_nodes_linked_within(s32 a, s32 b, s32 count, f32 max_dist);
BOOL coli_track_nodes_linked(s32 a, s32 b, s32 count);
void coli_track_seg_collect_flags(const ColiTrackSeg* seg, u32* flags);
BOOL coli_track_nodes_round_compatible(s32 a, s32 b, s32 count);
BOOL coli_track_nodes_no_split(s32 a, s32 b, s32 count);
BOOL coli_track_nodes_no_merge(s32 a, s32 b, s32 count);
void coli_track_seg_apply_transform(ColiTrackSeg* seg, Vec* scale, ColiCurveCache* cache, f32 t);
void coli_track_seg_search(u32 flags, ColiTrackSeg* seg, Vec* scale, ColiCurveCache* cache, f32 t);

/* The debug drawing of a track segment's cross-section (g_coli_seg_draw_funcs). */
typedef void (*ColiSegDrawFunc)(ColiTrackSeg* seg, Vec* scale, f32 t);
/* The debug drawing function of each segment kind, indexed like s_coli_seg_search_funcs (the game
 * never references the table). */
extern const ColiSegDrawFunc g_coli_seg_draw_funcs[COLI_TRACK_SEG_KIND_NUM];

u32 coli_course_bg_box_flags(const Vec* pos, u32 mask);
s32 coli_course_cross_gate(const Vec* pos, const Vec* prev, u32* io_gates);
f32 coli_point_segment_dist(const Vec* p, const Vec* a, const Vec* b, Vec* out_closest);
f32 coli_segment_segment_dist2(const Vec* a0, const Vec* a1, const Vec* b0, const Vec* b1, Vec* out_a, Vec* out_b);
s32 coli_track_locate(const Vec* pos, f32* out_t);
s32 coli_track_find_nearest_node(const Vec* pos, f32* out_t);
s32 coli_track_find_node_from(const Vec* pos, f32* out_t, s32 start, s32 branch, Vec* out_pos);
s32 coli_track_find_node_at_dist(f32* out_t, s32 start, f32 dist);
s32 coli_track_update_node(const Vec* pos, f32* out_t, s32 node);
s32 coli_track_find_node_first(const Vec* pos, f32* out_t, s32 node);
s32 coli_track_node_contains(const Vec* pos, s32 node, s32 branch);

/* The machines (main_rel 0x2277C-): their physics state and its collisions with the course. */

/* Where a point touches a machine's body (coli_car_contact fills it and returns the depth). */
typedef struct ColiCarContact {
    /* 0x00 */ u8 unused_00[0xC];
    /* 0x0C */ Vec dir;    /* the point in the machine's frame less the course up vector, normalised
                              ((0, 0, -1) when too short) */
    /* 0x18 */ Vec normal; /* the largest part of dir (y counted 0.05) as an axis, turned into world space */
    /* 0x24 */ u8 unused_24[0xC];
    /* 0x30 */ f32 speed;  /* the machine's speed (|momentum| / weight; 0 when not finite) */
    /* 0x34 */ f32 front_back_z; /* dir.z when the point is at the front or back (z is dir's largest part), else 0;
                                    scales the throttle change of the collision (coli_car_collide_cars) */
} ColiCarContact; /* size = 0x38 */

s32 coli_car_collide_cars(Car* a, Car* b);
s32 coli_car_damage(Car* car, f32 damage);
void coli_car_init(Car* car, const CarParam* param);
void coli_car_param_simulate(const CarParam* param, f32* io_level, f32* io_speed);
void coli_car_param_apply_slider(CarParam* param, f32 slider);
void coli_car_set_param(Car* car, const CarParam* param);
void coli_car_reset(Car* car, BOOL full);
void coli_car_place(Car* car, f32 speed);
void coli_car_query_init(CarTrackQuery* rec);
void coli_car_cache_clear(CarCurveCache* cache);
void coli_car_course_reset(CarCourse* course, BOOL full);
void coli_car_update(Car* car);
s32 coli_car_should_respawn(Car* car, BOOL always);
void coli_car_post_update(Car* car);
void coli_car_fall_off(Car* car);
void coli_car_goal_score(Car* car);
void coli_car_reset_tracking(Car* car);
f32 coli_car_steer_torque(Car* car);
void coli_car_apply_drive(Car* car, const Vec* prev_momentum, f32 torque);
void coli_car_update_slide_flags(Car* car);
/* The kinds of hits of a wall corner (coli_car_hit_corner): [0] track walls (ColiWork.hits[2]),
 * [1] hits[1], [2] meshes (hits[4]), [3] hits[0]. */
#define COLI_CAR_HIT_NUM 4
s32 coli_car_hit_walls(Car* car);
void coli_car_wall_response(Car* car);
f32 coli_car_drive_force(Car* car, f32 resistance, f32 lateral, f32 drift);
void coli_car_point_grip(Car* car, CarContactPoint* point, f32 spin);
void coli_car_move_ground_point(Car* car);
s32 coli_car_probe_ground(Car* car);
void coli_car_hit_mines(Car* car);
void coli_car_touch_zones(Car* car);
void coli_car_update_view_orientation(Car* car);
void coli_car_align_to_up(Car* car);
s32 coli_car_hit_body(Car* car, const Vec* prev, ColiTrackQuery* query, u32 flags, Vec* out_push, Vec* out_pos);
s32 coli_car_hit_corner(Car* car, CarWallCorner* corner, ColiTrackQuery* query, u32 flags, Vec* pushes,
                        u32** info_flags, u32* masks, u32 bit);

#endif
