/* coli_file.c - port: the course collision file (stage/COLI_COURSE<nn>.lz, decompressed by som_decode)
 * as native structures (main/stcoli.h).
 *
 * The file is the console's memory image of ColiCourse and of everything it points to: big-endian, with
 * 32-bit offsets from the start of the file in the pointer fields (0: none). The console used it in place
 * after its loader (coli_course_load) had added the file's address to every offset. Natively the
 * structures have other sizes (8-byte pointers, alignment) and the host byte order, so the file is
 * converted into a new block in four steps:
 *
 * 1. plan: starting at the header, every pointer field is followed with the structure type and the
 *    element count that the console's fix-up code and the readers of the course data give it (see the
 *    per-type functions below). Every distinct (offset, type) becomes an object, an array of elements;
 *    a later reference to the same offset with a larger count extends it.
 * 2. merge: objects of the same type whose file ranges overlap become one object, the others being
 *    views into it, so that a pointer into the middle of an array (object templates referenced by the
 *    objects, triangle lists shared by objects, ...) points at the same native element, and arrays keep
 *    their element order. Objects of different types never share memory (a zero-length array may start
 *    where another structure starts).
 * 3. layout: the objects are placed in file order in one block; the header is at offset 0 of the file
 *    and so at the start of the block, which is freed through the ColiCourse pointer as the console
 *    freed the file.
 * 4. fill: every element is converted field by field (byte order, offsets -> pointers).
 *
 * One function per structure type serves both the plan (no destination: it only reports its pointer
 * fields) and the fill, so the two passes cannot disagree.
 *
 * An offset of 0 is NULL, except in the fields the console fixed up without testing them for 0: there
 * it became a pointer to the file start. Natively a 0 with no elements points at the start of the block
 * (the ColiCourse); the only such 0 on the disc is a fog curve without keys in COLI_COURSE44
 * (ColiCourse.fog_curves, curve 4 of the set), whose keys[0] screen_effect.c reads (the header's first fields,
 * which have the same offsets natively; on the console it also read keys[count - 1].time, 0x10 bytes before
 * the file: heap cell header bytes; natively it skips a curve without keys there). A 0 with elements (none
 * on the disc) gets them converted from the file's first bytes, which the console read as those elements,
 * so that they never reach past the native ColiCourse.
 *
 * Differences from the console: pointers to structures whose layout is unknown (never set in the disc's course files,
 * never read by the game: ColiCourse.unused_2C, unused_3C and unused_44, ColiMesh.unused_0B8, unused_0C0,
 * unused_0C8, unused_0D0 and unused_0E8 and the pointers of the ColiCourseUnk78 / ColiCourseUnk8C entries) are left
 * NULL and counted (ColiFileInfo.dropped_count).
 * Unknown byte fields are copied as they are (all zero in the disc's course files). Run-time pointers
 * the file has room for (ColiObjectLod.model, ColiObjectSkeleton.model) start as NULL. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/coli_file.h"
#include "dol/msl_stdlib.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/background.h"
#include "main/stcoli.h"
/* clang-format on */

/* The structure types of the file. */
typedef enum ColiFileKind {
    COLI_FILE_COURSE,        /* ColiCourse */
    COLI_FILE_TRACK_NODE,    /* ColiTrackNode */
    COLI_FILE_CHECKPOINT,    /* ColiCheckpoint */
    COLI_FILE_TRACK_SEG,     /* ColiTrackSeg */
    COLI_FILE_CURVES,        /* ColiCurves */
    COLI_FILE_CURVE_KEY,     /* AnimCurveKey */
    COLI_FILE_WALL_FRAME,    /* ColiSegWallFrame */
    COLI_FILE_SURFACE_AREA,  /* ColiSurfaceArea (lists ended by dist_to <= -1, as enemy_ctrl.c reads them) */
    COLI_FILE_MESH,          /* ColiMesh */
    COLI_FILE_CURVE_SET,     /* ColiCurveSet */
    COLI_FILE_FOG_CURVES,    /* ColiCurveSet whose keys the console fixed up without a test (fog_curves) */
    COLI_FILE_TRI,           /* ColiTri */
    COLI_FILE_QUAD,          /* ColiQuad */
    COLI_FILE_INDEX_LISTS,   /* s16* (the cell tables of the grids) */
    COLI_FILE_INDEX,         /* s16 (lists ended by a negative index) */
    COLI_FILE_MESH_OBJ,      /* ColiMeshObj */
    COLI_FILE_TEMPLATE_PTR,  /* ColiObjectTemplate* */
    COLI_FILE_F32,           /* f32 */
    COLI_FILE_U32,           /* u32 */
    COLI_FILE_OBJECT,        /* ColiObject */
    COLI_FILE_OBJECT_ANIM,   /* ColiObjectAnim */
    COLI_FILE_OBJECT_PREV,   /* ColiObjectPrev */
    COLI_FILE_OBJECT_SCROLL, /* ColiObjectScroll */
    COLI_FILE_OBJECT_SKELETON, /* ColiObjectSkeleton */
    COLI_FILE_OBJECT_MOTION, /* ColiObjectMotion */
    COLI_FILE_MTX,           /* Mtx */
    COLI_FILE_TEMPLATE,      /* ColiObjectTemplate */
    COLI_FILE_LOD,           /* ColiObjectLod */
    COLI_FILE_CHAR,          /* char (strings) */
    COLI_FILE_OBJECT_COLI,   /* ColiObjectColi */
    COLI_FILE_PLACED_OBJ,    /* ColiCoursePlacedObj */
    COLI_FILE_UNK78,         /* ColiCourseUnk78 */
    COLI_FILE_UNK8C,         /* ColiCourseUnk8C */
    COLI_FILE_FOG,           /* ColiCourseFog */
    COLI_FILE_BOX,           /* ColiCourseBox */
    COLI_FILE_POINT,         /* ColiCoursePoint */
    COLI_FILE_ANIM_POINT,    /* ColiCourseAnimPoint */
    COLI_FILE_KIND_NUM
} ColiFileKind;

/* An object of the file: `count` elements of type `kind` at `offset`. */
typedef struct ColiFileObj {
    u32 offset;
    s32 count;
    s32 kind;
    s32 index;  /* its index in ColiFileCtx.objs (in the sorted copies) */
    s32 root;   /* after the merge: the object holding its elements (itself for a root) */
    u32 native; /* roots: offset of the first element in the native block */
} ColiFileObj;

/* The state of a conversion. */
typedef struct ColiFileCtx {
    const u8* file;
    u32 size;
    u8* native; /* NULL while planning */
    ColiFileObj* objs;
    s32 obj_count;
    s32 obj_cap;
    s32* hash; /* (offset, kind) -> index in objs + 1; open addressing */
    u32 hash_cap;
    ColiFileObj* roots; /* the root objects sorted by kind, then offset */
    s32 root_count;
    s32 kind_roots[COLI_FILE_KIND_NUM + 1]; /* first index in roots of each kind */
    s32 depth;                              /* nesting of coli_file_plan (each level follows a pointer field) */
    s32 dropped;
    const char* error;
    u32 error_offset;
} ColiFileCtx;

/* Converts the element at file offset `off` into `dst` (NULL while planning). */
typedef void (*ColiFileConvFunc)(ColiFileCtx* ctx, u32 off, void* dst);

typedef struct ColiFileKindInfo {
    u32 file_size;   /* size of an element in the file (the console size) */
    u32 native_size; /* size of the native element */
    u32 align;       /* alignment of the native element */
    ColiFileConvFunc convert;
} ColiFileKindInfo;

static const ColiFileKindInfo s_coli_file_kinds[COLI_FILE_KIND_NUM];

/* The deepest chain of pointers the plan follows (e.g. header, track node, segment tree levels, curves,
 * keys); a broken file with a longer chain is rejected instead of exhausting the stack. */
#define COLI_FILE_MAX_DEPTH 256

/* Files of this size or more are rejected: every element count, list length
 * and merged array length is then at most the file size and fits in an s32 without overflowing. */
#define COLI_FILE_MAX_SIZE 0x40000000u

/* Records a conversion error at file offset `offset`; only the first one is kept. */
static void coli_file_fail(ColiFileCtx* ctx, const char* error, u32 offset) {
    if (ctx->error == NULL) {
        ctx->error = error;
        ctx->error_offset = offset;
    }
}

/* ---------------------------------------------------------------------------------------------
 * Reading the file (big-endian, bounds-checked: a read outside the file fails the conversion and
 * reads 0). */

/* Whether `len` bytes at `off` are inside the file; else the conversion fails. */
static BOOL coli_file_in_range(ColiFileCtx* ctx, u32 off, u64 len) {
    if ((u64)off + len > (u64)ctx->size) {
        coli_file_fail(ctx, "structure outside the file", off);
        return FALSE;
    }
    return TRUE;
}

/* The byte at `off` (0 outside the file). */
static u8 coli_file_u8(ColiFileCtx* ctx, u32 off) { return coli_file_in_range(ctx, off, 1) ? ctx->file[off] : 0; }

/* The signed byte at `off` (0 outside the file). */
static s8 coli_file_s8(ColiFileCtx* ctx, u32 off) { return (s8)coli_file_u8(ctx, off); }

/* The big-endian u16 at `off` (0 outside the file). */
static u16 coli_file_u16(ColiFileCtx* ctx, u32 off) {
    return coli_file_in_range(ctx, off, 2) ? read_be_u16(ctx->file + off) : 0;
}

/* The big-endian s16 at `off` (0 outside the file). */
static s16 coli_file_s16(ColiFileCtx* ctx, u32 off) { return (s16)coli_file_u16(ctx, off); }

/* The big-endian u32 at `off` (0 outside the file). */
static u32 coli_file_u32(ColiFileCtx* ctx, u32 off) {
    return coli_file_in_range(ctx, off, 4) ? read_be_u32(ctx->file + off) : 0;
}

/* The big-endian s32 at `off` (0 outside the file). */
static s32 coli_file_s32(ColiFileCtx* ctx, u32 off) { return (s32)coli_file_u32(ctx, off); }

/* The big-endian f32 at `off` (0 outside the file). */
static f32 coli_file_f32(ColiFileCtx* ctx, u32 off) {
    return coli_file_in_range(ctx, off, 4) ? read_be_f32(ctx->file + off) : 0.0f;
}

/* The Vec (three f32) at `off`. */
static Vec coli_file_vec(ColiFileCtx* ctx, u32 off) {
    Vec v;

    v.x = coli_file_f32(ctx, off + 0x0);
    v.y = coli_file_f32(ctx, off + 0x4);
    v.z = coli_file_f32(ctx, off + 0x8);
    return v;
}

/* The ColiPlane at `off`: d, then the normal. */
static ColiPlane coli_file_plane(ColiFileCtx* ctx, u32 off) {
    ColiPlane p;

    p.d = coli_file_f32(ctx, off + 0x0);
    p.normal = coli_file_vec(ctx, off + 0x4);
    return p;
}

/* The 3x4 matrix at `off` (twelve f32, row by row) into `m`. */
static void coli_file_mtx(ColiFileCtx* ctx, u32 off, Mtx m) {
    s32 r;
    s32 c;

    for (r = 0; r < 3; r++) {
        for (c = 0; c < 4; c++) {
            m[r][c] = coli_file_f32(ctx, off + (u32)(r * 4 + c) * 4);
        }
    }
}

/* Bytes of unknown meaning (copied as they are). */
static void coli_file_bytes(ColiFileCtx* ctx, u32 off, void* dst, u32 len) {
    if (coli_file_in_range(ctx, off, len)) {
        memcpy(dst, ctx->file + off, len);
    } else {
        memset(dst, 0, len);
    }
}

/* ---------------------------------------------------------------------------------------------
 * The objects. */

/* The first slot of (offset, kind) in a hash table of `cap` slots (a power of two). */
static u32 coli_file_hash_slot(u32 offset, s32 kind, u32 cap) {
    u32 h = offset * 2654435761u ^ ((u32)kind * 40503u);

    return (h ^ (h >> 15)) & (cap - 1);
}

/* The index of the object (offset, kind) in ctx->objs, or -1 (linear probing from its slot). */
static s32 coli_file_find(ColiFileCtx* ctx, u32 offset, s32 kind) {
    u32 slot;

    if (ctx->hash_cap == 0) {
        return -1;
    }
    for (slot = coli_file_hash_slot(offset, kind, ctx->hash_cap); ctx->hash[slot] != 0;
         slot = (slot + 1) & (ctx->hash_cap - 1)) {
        const ColiFileObj* obj = &ctx->objs[ctx->hash[slot] - 1];

        if (obj->offset == offset && obj->kind == kind) {
            return ctx->hash[slot] - 1;
        }
    }
    return -1;
}

/* Adds object `index` to the hash table (the entry is index + 1; 0 is an empty slot). */
static void coli_file_hash_insert(ColiFileCtx* ctx, s32 index) {
    const ColiFileObj* obj = &ctx->objs[index];
    u32 slot = coli_file_hash_slot(obj->offset, obj->kind, ctx->hash_cap);

    while (ctx->hash[slot] != 0) {
        slot = (slot + 1) & (ctx->hash_cap - 1);
    }
    ctx->hash[slot] = index + 1;
}

/* A new object (index), or -1 when out of memory. port: the planning tables are temporary host memory. */
static s32 coli_file_new_obj(ColiFileCtx* ctx, u32 offset, s32 kind, s32 count) {
    ColiFileObj* obj;
    s32 i;

    if (ctx->obj_count == ctx->obj_cap) {
        /* (at most 2^30 objects: the table size and the hash table size below never overflow) */
        s32 cap = ctx->obj_cap == 0 ? 1024 : ctx->obj_cap <= 0x1FFFFFFF ? ctx->obj_cap * 2 : 0x40000000;
        ColiFileObj* objs = ctx->obj_cap < cap ? realloc(ctx->objs, (size_t)cap * sizeof(ColiFileObj)) : NULL;

        if (objs == NULL) {
            coli_file_fail(ctx, "out of memory", offset);
            return -1;
        }
        ctx->objs = objs;
        ctx->obj_cap = cap;
    }
    if ((u32)(ctx->obj_count + 1) * 2 > ctx->hash_cap) {
        u32 cap = ctx->hash_cap != 0 ? ctx->hash_cap * 2 : 4096;
        s32* hash = calloc(cap, sizeof(s32));

        if (hash == NULL) {
            coli_file_fail(ctx, "out of memory", offset);
            return -1;
        }
        free(ctx->hash);
        ctx->hash = hash;
        ctx->hash_cap = cap;
        for (i = 0; i < ctx->obj_count; i++) {
            coli_file_hash_insert(ctx, i);
        }
    }
    obj = &ctx->objs[ctx->obj_count];
    obj->offset = offset;
    obj->count = count;
    obj->kind = kind;
    obj->index = ctx->obj_count;
    obj->root = ctx->obj_count;
    obj->native = 0;
    coli_file_hash_insert(ctx, ctx->obj_count);
    return ctx->obj_count++;
}

/* Plans `count` elements of type `kind` at file offset `offset` (and, once, what they point to). */
static void coli_file_plan(ColiFileCtx* ctx, u32 offset, s32 kind, s32 count) {
    const ColiFileKindInfo* info = &s_coli_file_kinds[kind];
    s32 index;
    s32 first;
    s32 i;

    if (count < 0) {
        count = 0; /* the console's loops (i < count) do nothing */
    }
    if (ctx->error != NULL || !coli_file_in_range(ctx, offset, (u64)count * info->file_size)) {
        return;
    }
    index = coli_file_find(ctx, offset, kind);
    if (index >= 0) {
        first = ctx->objs[index].count;
        if (first >= count) {
            return;
        }
        ctx->objs[index].count = count;
    } else {
        if (coli_file_new_obj(ctx, offset, kind, count) < 0) {
            return;
        }
        first = 0;
    }
    /* the new elements (the table may move during the calls: no pointers into it are kept) */
    if (ctx->depth >= COLI_FILE_MAX_DEPTH) {
        coli_file_fail(ctx, "structures nested too deeply", offset);
        return;
    }
    ctx->depth++;
    for (i = first; i < count && ctx->error == NULL; i++) {
        info->convert(ctx, offset + (u32)i * info->file_size, NULL);
    }
    ctx->depth--;
}

/* The native address of the element of type `kind` at file offset `offset` (after the layout). */
static void* coli_file_resolve(ColiFileCtx* ctx, u32 offset, s32 kind) {
    const ColiFileKindInfo* info = &s_coli_file_kinds[kind];
    s32 lo = ctx->kind_roots[kind];
    s32 hi = ctx->kind_roots[kind + 1];
    const ColiFileObj* root;
    u32 rel;

    /* the last root of this kind starting at or before `offset` */
    while (hi - lo > 1) {
        s32 mid = (lo + hi) / 2;

        if (ctx->roots[mid].offset <= offset) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    if (lo >= ctx->kind_roots[kind + 1] || ctx->roots[lo].offset > offset) {
        coli_file_fail(ctx, "reference not planned", offset);
        return NULL;
    }
    root = &ctx->roots[lo];
    rel = offset - root->offset;
    if (rel % info->file_size != 0 || rel / info->file_size > (u32)root->count) {
        coli_file_fail(ctx, "reference not planned", offset);
        return NULL;
    }
    return ctx->native + root->native + (rel / info->file_size) * info->native_size;
}

/* `count` elements of type `kind` at file offset `offset`: planned (NULL while planning), else their native
 * address. */
static void* coli_file_at(ColiFileCtx* ctx, u32 offset, s32 kind, s32 count) {
    if (ctx->error != NULL) {
        return NULL;
    }
    if (ctx->native == NULL) {
        coli_file_plan(ctx, offset, kind, count);
        return NULL;
    }
    return coli_file_resolve(ctx, offset, kind);
}

/* A pointer field at `field`: `count` elements of type `kind` at the offset stored there (NULL for 0). */
static void* coli_file_ptr(ColiFileCtx* ctx, u32 field, s32 kind, s32 count) {
    u32 offset = coli_file_u32(ctx, field);

    if (offset == 0) {
        return NULL;
    }
    return coli_file_at(ctx, offset, kind, count);
}

/* A pointer field the console fixed up without testing it for 0 (see the top of the file): an offset of
 * 0 without elements is the start of the block, the ColiCourse; with elements, those at file offset 0. */
static void* coli_file_ptr_untested(ColiFileCtx* ctx, u32 field, s32 kind, s32 count) {
    if (coli_file_u32(ctx, field) != 0) {
        return coli_file_ptr(ctx, field, kind, count);
    }
    if (count <= 0) {
        return ctx->native;
    }
    return coli_file_at(ctx, 0, kind, count);
}

/* The number of elements of a list that ends with a marker element (the marker included). */
static s32 coli_file_list_count(ColiFileCtx* ctx, u32 offset, s32 kind) {
    u32 elem = s_coli_file_kinds[kind].file_size;
    s32 n;

    for (n = 1; coli_file_in_range(ctx, offset, (u64)n * elem); n++) {
        u32 last = offset + (u32)(n - 1) * elem;

        if ((kind == COLI_FILE_INDEX && coli_file_s16(ctx, last) < 0) ||
            (kind == COLI_FILE_CHAR && coli_file_u8(ctx, last) == 0) ||
            (kind == COLI_FILE_SURFACE_AREA && !(coli_file_f32(ctx, last + 0x4) > -1.0f))) {
            return n;
        }
    }
    return 0; /* no end marker: the range check failed */
}

/* The list ended by a marker element at file offset `offset` (see coli_file_at). */
static void* coli_file_list_at(ColiFileCtx* ctx, u32 offset, s32 kind) {
    if (ctx->error != NULL) {
        return NULL;
    }
    if (ctx->native == NULL) {
        coli_file_plan(ctx, offset, kind, coli_file_list_count(ctx, offset, kind));
        return NULL;
    }
    return coli_file_resolve(ctx, offset, kind);
}

/* A pointer field at `field` to a list ended by a marker element (NULL for 0). */
static void* coli_file_list(ColiFileCtx* ctx, u32 field, s32 kind) {
    u32 offset = coli_file_u32(ctx, field);

    if (offset == 0) {
        return NULL;
    }
    return coli_file_list_at(ctx, offset, kind);
}

/* The number of cells of a grid: nx * nz with the console's 32-bit wrap-around (mullw; a negative count
 * makes the console's loops do nothing). */
static s32 coli_file_cells(s32 nx, s32 nz) { return (s32)((u32)nx * (u32)nz); }

/* A pointer field at `field` to a structure of unknown layout: left NULL (counted when set). */
static void* coli_file_dropped_ptr(ColiFileCtx* ctx, u32 field) {
    if (ctx->native == NULL && coli_file_u32(ctx, field) != 0) {
        ctx->dropped++;
    }
    return NULL;
}

/* ---------------------------------------------------------------------------------------------
 * The structure types (file offsets of the fields: see the console offsets in main/stcoli.h). Each
 * builds the native element in a local and stores it when there is a destination. */

/* AnimCurveKey: easing, time, value, the two tangents. */
static void coli_file_curve_key(ColiFileCtx* ctx, u32 off, void* dst) {
    AnimCurveKey k;

    k.easing = coli_file_s32(ctx, off + 0x00);
    k.time = coli_file_f32(ctx, off + 0x04);
    k.value = coli_file_f32(ctx, off + 0x08);
    k.tangent_in = coli_file_f32(ctx, off + 0x0C);
    k.tangent_out = coli_file_f32(ctx, off + 0x10);
    if (dst != NULL) {
        *(AnimCurveKey*)dst = k;
    }
}

/* ColiCurves: nine key counts, then nine key offsets (coli_track_seg_relocate). */
static void coli_file_curves(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCurves c;
    s32 i;

    for (i = 0; i < COLI_CURVE_NUM; i++) {
        c.counts[i] = coli_file_s32(ctx, off + (u32)i * 4);
        c.keys[i] = coli_file_ptr(ctx, off + 0x24 + (u32)i * 4, COLI_FILE_CURVE_KEY, c.counts[i]);
    }
    if (dst != NULL) {
        *(ColiCurves*)dst = c;
    }
}

/* ColiCurveSet: six (count, keys) pairs (the inlined fix-ups of coli_course_load; those of the course fog
 * curves do not test the keys for 0). */
static void coli_file_curve_set_any(ColiFileCtx* ctx, u32 off, void* dst, BOOL untested) {
    ColiCurveSet s;
    s32 i;

    for (i = 0; i < 6; i++) {
        u32 field = off + (u32)i * 8 + 4;

        s.curves[i].count = coli_file_s32(ctx, off + (u32)i * 8);
        s.curves[i].keys = untested ? coli_file_ptr_untested(ctx, field, COLI_FILE_CURVE_KEY, s.curves[i].count)
                                    : coli_file_ptr(ctx, field, COLI_FILE_CURVE_KEY, s.curves[i].count);
    }
    if (dst != NULL) {
        *(ColiCurveSet*)dst = s;
    }
}

/* ColiCurveSet (the curves of the meshes and animated points). */
static void coli_file_curve_set(ColiFileCtx* ctx, u32 off, void* dst) { coli_file_curve_set_any(ctx, off, dst, FALSE); }

/* ColiCurveSet of ColiCourse.fog_curves (keys fixed up without a test for 0). */
static void coli_file_fog_curves(ColiFileCtx* ctx, u32 off, void* dst) { coli_file_curve_set_any(ctx, off, dst, TRUE); }

/* ColiCheckpoint: the t range, the start and end planes and points, distances, width and links. */
static void coli_file_checkpoint(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCheckpoint cp;

    cp.t_start = coli_file_f32(ctx, off + 0x00);
    cp.t_end = coli_file_f32(ctx, off + 0x04);
    cp.plane_start = coli_file_plane(ctx, off + 0x08);
    cp.pos_start = coli_file_vec(ctx, off + 0x18);
    cp.plane_end = coli_file_plane(ctx, off + 0x24);
    cp.pos_end = coli_file_vec(ctx, off + 0x34);
    cp.dist_start = coli_file_f32(ctx, off + 0x40);
    cp.dist_end = coli_file_f32(ctx, off + 0x44);
    cp.width = coli_file_f32(ctx, off + 0x48);
    cp.link_start = coli_file_s8(ctx, off + 0x4C);
    cp.link_end = coli_file_s8(ctx, off + 0x4D);
    coli_file_bytes(ctx, off + 0x4E, cp.pad_4E, sizeof(cp.pad_4E));
    if (dst != NULL) {
        *(ColiCheckpoint*)dst = cp;
    }
}

/* ColiSegWallFrame: its matrix and width. */
static void coli_file_wall_frame(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiSegWallFrame f;

    coli_file_mtx(ctx, off + 0x00, f.mtx);
    f.width = coli_file_f32(ctx, off + 0x30);
    if (dst != NULL) {
        *(ColiSegWallFrame*)dst = f;
    }
}

/* ColiTrackSeg (main_rel 0x13A28 coli_track_seg_relocate: curves, wall frame, children; the curves'
 * keys; the children recursively). */
static void coli_file_track_seg(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiTrackSeg s;

    s.flags = coli_file_u32(ctx, off + 0x00);
    s.curves = coli_file_ptr(ctx, off + 0x04, COLI_FILE_CURVES, 1);
    s.wall_frame = coli_file_ptr(ctx, off + 0x08, COLI_FILE_WALL_FRAME, 1);
    s.child_count = coli_file_s32(ctx, off + 0x0C);
    s.children = coli_file_ptr(ctx, off + 0x10, COLI_FILE_TRACK_SEG, s.child_count);
    s.scale = coli_file_vec(ctx, off + 0x14);
    s.rot = coli_file_vec(ctx, off + 0x20);
    s.pos = coli_file_vec(ctx, off + 0x2C);
    s.area_mask = coli_file_u32(ctx, off + 0x38);
    s.wall_height_pos_x = coli_file_f32(ctx, off + 0x3C);
    s.wall_height_neg_x = coli_file_f32(ctx, off + 0x40);
    coli_file_bytes(ctx, off + 0x44, s.unused_44, sizeof(s.unused_44));
    s.branch = coli_file_s32(ctx, off + 0x4C);
    if (dst != NULL) {
        *(ColiTrackSeg*)dst = s;
    }
}

/* ColiTrackNode: its checkpoints and its segment tree (consecutive nodes may share a tree; the console
 * fixed a tree up only for the first of them, natively they share the converted tree). */
static void coli_file_track_node(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiTrackNode n;

    n.checkpoint_count = coli_file_s32(ctx, off + 0x0);
    n.checkpoints = coli_file_ptr(ctx, off + 0x4, COLI_FILE_CHECKPOINT, n.checkpoint_count);
    n.seg = coli_file_ptr(ctx, off + 0x8, COLI_FILE_TRACK_SEG, 1);
    if (dst != NULL) {
        *(ColiTrackNode*)dst = n;
    }
}

/* ColiSurfaceArea: the distance and lateral ranges, kind and branch. */
static void coli_file_surface_area(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiSurfaceArea a;

    a.dist_from = coli_file_f32(ctx, off + 0x00);
    a.dist_to = coli_file_f32(ctx, off + 0x04);
    a.lateral_from = coli_file_f32(ctx, off + 0x08);
    a.lateral_to = coli_file_f32(ctx, off + 0x0C);
    a.kind = coli_file_u8(ctx, off + 0x10);
    a.branch = coli_file_u8(ctx, off + 0x11);
    coli_file_bytes(ctx, off + 0x12, a.pad_12, sizeof(a.pad_12));
    if (dst != NULL) {
        *(ColiSurfaceArea*)dst = a;
    }
}

/* ColiTri: its plane, three vertices and three edge normals. */
static void coli_file_tri(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiTri t;
    s32 i;

    t.plane = coli_file_plane(ctx, off + 0x00);
    for (i = 0; i < 3; i++) {
        t.verts[i] = coli_file_vec(ctx, off + 0x10 + (u32)i * 0xC);
        t.edge_normals[i] = coli_file_vec(ctx, off + 0x34 + (u32)i * 0xC);
    }
    if (dst != NULL) {
        *(ColiTri*)dst = t;
    }
}

/* ColiQuad: its plane, four vertices (pts[0..3]) and four edge normals (pts[4..7]). */
static void coli_file_quad(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiQuad q;
    s32 i;

    q.plane = coli_file_plane(ctx, off + 0x00);
    for (i = 0; i < 8; i++) {
        q.pts[i] = coli_file_vec(ctx, off + 0x10 + (u32)i * 0xC);
    }
    if (dst != NULL) {
        *(ColiQuad*)dst = q;
    }
}

/* A cell of a grid: its list of polygon / track node indices. */
static void coli_file_index_lists(ColiFileCtx* ctx, u32 off, void* dst) {
    s16* list = coli_file_list(ctx, off, COLI_FILE_INDEX);

    if (dst != NULL) {
        *(s16**)dst = list;
    }
}

/* One s16 of an index list. */
static void coli_file_index(ColiFileCtx* ctx, u32 off, void* dst) {
    s16 i = coli_file_s16(ctx, off);

    if (dst != NULL) {
        *(s16*)dst = i;
    }
}

/* One f32 of an f32 array. */
static void coli_file_f32_elem(ColiFileCtx* ctx, u32 off, void* dst) {
    f32 f = coli_file_f32(ctx, off);

    if (dst != NULL) {
        *(f32*)dst = f;
    }
}

/* One u32 of a u32 array. */
static void coli_file_u32_elem(ColiFileCtx* ctx, u32 off, void* dst) {
    u32 u = coli_file_u32(ctx, off);

    if (dst != NULL) {
        *(u32*)dst = u;
    }
}

/* An element of ColiCourse.unused_70 (fixed up without a test) and ColiMesh.origin_tmpls. */
static void coli_file_template_ptr(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectTemplate* tmpl = coli_file_ptr_untested(ctx, off, COLI_FILE_TEMPLATE, 1);

    if (dst != NULL) {
        *(ColiObjectTemplate**)dst = tmpl;
    }
}

/* ColiMeshObj. The console's mesh loop fixed up only the list pointer (ColiMesh.objs), not the template
 * offsets of its entries (the loop over ColiCourse.unused_60 fixed up the template offsets of that list,
 * coli_course_load). Natively both lists get the converted templates. */
static void coli_file_mesh_obj(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiMeshObj o;

    o.tmpl = coli_file_ptr(ctx, off + 0x00, COLI_FILE_TEMPLATE, 1);
    o.pos = coli_file_vec(ctx, off + 0x04);
    o.rot[0] = coli_file_s16(ctx, off + 0x10);
    o.rot[1] = coli_file_s16(ctx, off + 0x12);
    o.rot[2] = coli_file_s16(ctx, off + 0x14);
    coli_file_bytes(ctx, off + 0x16, o.pad_16, sizeof(o.pad_16));
    o.scale = coli_file_vec(ctx, off + 0x18);
    if (dst != NULL) {
        *(ColiMeshObj*)dst = o;
    }
}

/* The number of polygons of a mesh: one more than the largest index in the cell lists of its 14 grids
 * at `grids` (the mesh has no count; the console only indexes the polygons through the cell lists). */
static s32 coli_file_mesh_poly_count(ColiFileCtx* ctx, u32 grids, s32 cells) {
    s32 count = 0;
    s32 g;
    s32 i;

    for (g = 0; g < COLI_MESH_GRID_NUM && ctx->error == NULL; g++) {
        u32 grid = coli_file_u32(ctx, grids + (u32)g * 4);

        if (grid == 0) {
            continue;
        }
        for (i = 0; i < cells && ctx->error == NULL; i++) {
            u32 list = coli_file_u32(ctx, grid + (u32)i * 4);
            s16 index;

            if (list == 0) {
                continue;
            }
            for (; (index = coli_file_s16(ctx, list)) >= 0 && ctx->error == NULL; list += 2) {
                if (index >= count) {
                    count = index + 1;
                }
            }
        }
    }
    return count;
}

/* ColiMesh (the mesh loop of coli_course_load: curves, triangles and quads with their 14 grids each,
 * the lists at 0xB8..0xE8, the point at 0xF4, the texture scrolls at 0x110..0x11C). */
static void coli_file_mesh(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiMesh m;
    s32 cells;
    s32 i;

    memset(&m, 0, sizeof(m));
    m.pos = coli_file_vec(ctx, off + 0x000);
    m.rot[0] = coli_file_s16(ctx, off + 0x00C);
    m.rot[1] = coli_file_s16(ctx, off + 0x00E);
    m.rot[2] = coli_file_s16(ctx, off + 0x010);
    m.anim_flags = coli_file_u16(ctx, off + 0x012);
    m.curves = coli_file_ptr(ctx, off + 0x014, COLI_FILE_CURVE_SET, 1);
    m.pivot = coli_file_vec(ctx, off + 0x018);
    m.grid_x = coli_file_f32(ctx, off + 0x060);
    m.grid_z = coli_file_f32(ctx, off + 0x064);
    m.cell_w = coli_file_f32(ctx, off + 0x068);
    m.cell_d = coli_file_f32(ctx, off + 0x06C);
    m.grid_nx = coli_file_s32(ctx, off + 0x070);
    m.grid_nz = coli_file_s32(ctx, off + 0x074);
    cells = coli_file_cells(m.grid_nx, m.grid_nz);
    m.tris = coli_file_ptr(ctx, off + 0x024, COLI_FILE_TRI, coli_file_mesh_poly_count(ctx, off + 0x028, cells));
    m.quads = coli_file_ptr(ctx, off + 0x078, COLI_FILE_QUAD, coli_file_mesh_poly_count(ctx, off + 0x07C, cells));
    for (i = 0; i < COLI_MESH_GRID_NUM; i++) {
        m.tri_grids[i] = coli_file_ptr(ctx, off + 0x028 + (u32)i * 4, COLI_FILE_INDEX_LISTS, cells);
        m.quad_grids[i] = coli_file_ptr(ctx, off + 0x07C + (u32)i * 4, COLI_FILE_INDEX_LISTS, cells);
    }
    m.unused_0B4 = coli_file_u32(ctx, off + 0x0B4);
    m.unused_0B8 = coli_file_dropped_ptr(ctx, off + 0x0B8);
    m.unused_0BC = coli_file_u32(ctx, off + 0x0BC);
    m.unused_0C0 = coli_file_dropped_ptr(ctx, off + 0x0C0);
    m.unused_0C4 = coli_file_u32(ctx, off + 0x0C4);
    m.unused_0C8 = coli_file_dropped_ptr(ctx, off + 0x0C8);
    m.unused_0CC = coli_file_u32(ctx, off + 0x0CC);
    m.unused_0D0 = coli_file_dropped_ptr(ctx, off + 0x0D0);
    m.obj_count = coli_file_u32(ctx, off + 0x0D4);
    m.objs = coli_file_ptr(ctx, off + 0x0D8, COLI_FILE_MESH_OBJ, (s32)m.obj_count);
    m.origin_tmpl_count = coli_file_u32(ctx, off + 0x0DC);
    m.origin_tmpls = coli_file_ptr(ctx, off + 0x0E0, COLI_FILE_TEMPLATE_PTR, (s32)m.origin_tmpl_count);
    m.unused_0E4 = coli_file_u32(ctx, off + 0x0E4);
    m.unused_0E8 = coli_file_dropped_ptr(ctx, off + 0x0E8);
    coli_file_bytes(ctx, off + 0x0EC, m.unused_0EC, sizeof(m.unused_0EC));
    m.point = coli_file_ptr(ctx, off + 0x0F4, COLI_FILE_F32, 4);
    coli_file_bytes(ctx, off + 0x0F8, m.unused_0F8, sizeof(m.unused_0F8));
    m.flags = coli_file_u32(ctx, off + 0x104);
    m.anim_loop_start = coli_file_f32(ctx, off + 0x108);
    m.anim_loop_end = coli_file_f32(ctx, off + 0x10C);
    for (i = 0; i < 4; i++) {
        m.tex_scroll[i] = coli_file_ptr(ctx, off + 0x110 + (u32)i * 4, COLI_FILE_F32, 2);
    }
    coli_file_bytes(ctx, off + 0x120, m.unused_120, sizeof(m.unused_120));
    if (dst != NULL) {
        *(ColiMesh*)dst = m;
    }
}

/* ColiObjectAnim: range, frames, trigger box mask and its curves (0x18 bytes each: four
 * cursors, count, keys). */
static void coli_file_object_anim(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectAnim a;
    s32 i;
    s32 j;

    a.start = coli_file_f32(ctx, off + 0x00);
    a.end = coli_file_f32(ctx, off + 0x04);
    for (i = 0; i < 4; i++) {
        a.frame[i] = coli_file_s32(ctx, off + 0x08 + (u32)i * 4);
    }
    a.trigger_box_mask = coli_file_u32(ctx, off + 0x18);
    for (i = 0; i < COLI_OBJECT_ANIM_NUM; i++) {
        u32 c = off + 0x1C + (u32)i * 0x18;

        for (j = 0; j < 4; j++) {
            a.curves[i].cursor[j] = coli_file_s32(ctx, c + (u32)j * 4);
        }
        a.curves[i].count = coli_file_s32(ctx, c + 0x10);
        a.curves[i].keys = coli_file_ptr(ctx, c + 0x14, COLI_FILE_CURVE_KEY, a.curves[i].count);
    }
    if (dst != NULL) {
        *(ColiObjectAnim*)dst = a;
    }
}

/* ColiObjectScroll: u and v. */
static void coli_file_object_scroll(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectScroll s;

    s.u = coli_file_f32(ctx, off + 0x0);
    s.v = coli_file_f32(ctx, off + 0x4);
    if (dst != NULL) {
        *(ColiObjectScroll*)dst = s;
    }
}

/* ColiObjectPrev: four scroll pointers, then position, rotation and scale. */
static void coli_file_object_prev(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectPrev p;
    s32 i;

    for (i = 0; i < 4; i++) {
        p.scrolls[i] = coli_file_ptr(ctx, off + (u32)i * 4, COLI_FILE_OBJECT_SCROLL, 1);
    }
    p.pos = coli_file_vec(ctx, off + 0x10);
    p.rot[0] = coli_file_s16(ctx, off + 0x1C);
    p.rot[1] = coli_file_s16(ctx, off + 0x1E);
    p.rot[2] = coli_file_s16(ctx, off + 0x20);
    coli_file_bytes(ctx, off + 0x22, p.pad_22, sizeof(p.pad_22));
    p.scale = coli_file_vec(ctx, off + 0x24);
    if (dst != NULL) {
        *(ColiObjectPrev*)dst = p;
    }
}

/* ColiObjectMotion: frame range, motion number, flags, box bit and frames. */
static void coli_file_object_motion(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectMotion m;
    s32 i;

    m.start = coli_file_s32(ctx, off + 0x00);
    m.end = coli_file_s32(ctx, off + 0x04);
    m.motion_no = coli_file_u8(ctx, off + 0x08);
    m.flags = coli_file_u8(ctx, off + 0x09);
    m.unused_0A = coli_file_u8(ctx, off + 0x0A);
    m.box_bit = coli_file_s8(ctx, off + 0x0B);
    for (i = 0; i < 4; i++) {
        m.frame[i] = coli_file_s32(ctx, off + 0x0C + (u32)i * 4);
    }
    if (dst != NULL) {
        *(ColiObjectMotion*)dst = m;
    }
}

/* ColiObjectSkeleton: kind and its motions (the model is loaded at run time by background.c). */
static void coli_file_object_skeleton(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectSkeleton u;

    u.kind = coli_file_s32(ctx, off + 0x0);
    u.model = NULL; /* run time: the skeleton background.c loads */
    u.count = coli_file_s32(ctx, off + 0x8);
    u.motions = coli_file_ptr(ctx, off + 0xC, COLI_FILE_OBJECT_MOTION, u.count);
    if (dst != NULL) {
        *(ColiObjectSkeleton*)dst = u;
    }
}

/* One Mtx of a matrix array. */
static void coli_file_mtx_elem(ColiFileCtx* ctx, u32 off, void* dst) {
    Mtx m;

    coli_file_mtx(ctx, off, m);
    if (dst != NULL) {
        memcpy(dst, m, sizeof(Mtx));
    }
}

/* ColiObject (the object loop of coli_course_load: animation, previous transform, skeleton motions,
 * matrix, template). */
static void coli_file_object(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObject o;

    o.flags = coli_file_u32(ctx, off + 0x00);
    o.area_mask = coli_file_u32(ctx, off + 0x04);
    o.tmpl = coli_file_ptr_untested(ctx, off + 0x08, COLI_FILE_TEMPLATE, 1);
    o.pos = coli_file_vec(ctx, off + 0x0C);
    o.rot[0] = coli_file_s16(ctx, off + 0x18);
    o.rot[1] = coli_file_s16(ctx, off + 0x1A);
    o.rot[2] = coli_file_s16(ctx, off + 0x1C);
    o.extra_flags = coli_file_u16(ctx, off + 0x1E);
    o.scale = coli_file_vec(ctx, off + 0x20);
    o.fade = coli_file_f32(ctx, off + 0x2C);
    o.anim = coli_file_ptr(ctx, off + 0x30, COLI_FILE_OBJECT_ANIM, 1);
    o.prev = coli_file_ptr(ctx, off + 0x34, COLI_FILE_OBJECT_PREV, 1);
    o.skeleton = coli_file_ptr(ctx, off + 0x38, COLI_FILE_OBJECT_SKELETON, 1);
    o.mtx = coli_file_ptr(ctx, off + 0x3C, COLI_FILE_MTX, 1);
    if (dst != NULL) {
        *(ColiObject*)dst = o;
    }
}

/* One char of a string. */
static void coli_file_char(ColiFileCtx* ctx, u32 off, void* dst) {
    char c = (char)coli_file_u8(ctx, off);

    if (dst != NULL) {
        *(char*)dst = c;
    }
}

/* ColiObjectLod: flags, name, distance (the model is linked at run time by coli_course_link_models). */
static void coli_file_lod(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectLod l;

    l.flags = coli_file_u32(ctx, off + 0x0);
    /* fixed up without a test: an offset of 0 is the string at the file start (the bytes the console
     * read there, see the top of the file) */
    l.name = coli_file_u32(ctx, off + 0x4) == 0 ? coli_file_list_at(ctx, 0, COLI_FILE_CHAR)
                                                : coli_file_list(ctx, off + 0x4, COLI_FILE_CHAR);
    l.model = NULL; /* run time: coli_course_link_models */
    l.distance = coli_file_f32(ctx, off + 0xC);
    if (dst != NULL) {
        *(ColiObjectLod*)dst = l;
    }
}

/* ColiObjectColi: flags, bounding sphere, triangles and quads. */
static void coli_file_object_coli(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectColi c;

    c.flags = coli_file_u32(ctx, off + 0x00);
    c.center = coli_file_vec(ctx, off + 0x04);
    c.radius = coli_file_f32(ctx, off + 0x10);
    c.tri_count = coli_file_s32(ctx, off + 0x14);
    c.quad_count = coli_file_s32(ctx, off + 0x18);
    c.tris = coli_file_ptr(ctx, off + 0x1C, COLI_FILE_TRI, c.tri_count);
    c.quads = coli_file_ptr(ctx, off + 0x20, COLI_FILE_QUAD, c.quad_count);
    if (dst != NULL) {
        *(ColiObjectColi*)dst = c;
    }
}

/* ColiObjectTemplate: flags, its LODs (fixed up without a test) and collision. */
static void coli_file_template(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiObjectTemplate t;

    t.flags = coli_file_u32(ctx, off + 0x0);
    t.lod_count = coli_file_s32(ctx, off + 0x4);
    t.lods = coli_file_ptr_untested(ctx, off + 0x8, COLI_FILE_LOD, t.lod_count);
    t.coli = coli_file_ptr(ctx, off + 0xC, COLI_FILE_OBJECT_COLI, 1);
    if (dst != NULL) {
        *(ColiObjectTemplate*)dst = t;
    }
}

/* ColiCoursePlacedObj: template (fixed up without a test), position, rotation, scale. */
static void coli_file_placed_obj(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCoursePlacedObj u;

    u.tmpl = coli_file_ptr_untested(ctx, off + 0x00, COLI_FILE_TEMPLATE, 1);
    u.pos = coli_file_vec(ctx, off + 0x04);
    u.rot[0] = coli_file_s16(ctx, off + 0x10);
    u.rot[1] = coli_file_s16(ctx, off + 0x12);
    u.rot[2] = coli_file_s16(ctx, off + 0x14);
    coli_file_bytes(ctx, off + 0x16, u.pad_16, sizeof(u.pad_16));
    u.scale = coli_file_vec(ctx, off + 0x18);
    if (dst != NULL) {
        *(ColiCoursePlacedObj*)dst = u;
    }
}

/* ColiCourseUnk78 (what its offsets point to is unknown). */
static void coli_file_unk78(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCourseUnk78 u;

    u.unused_00 = coli_file_dropped_ptr(ctx, off + 0x00);
    coli_file_bytes(ctx, off + 0x04, u.unused_04, sizeof(u.unused_04));
    u.unused_24 = coli_file_dropped_ptr(ctx, off + 0x24);
    u.unused_28 = coli_file_u32(ctx, off + 0x28);
    u.unused_2C = coli_file_dropped_ptr(ctx, off + 0x2C);
    u.unused_30 = coli_file_u32(ctx, off + 0x30);
    u.unused_34 = coli_file_dropped_ptr(ctx, off + 0x34);
    u.unused_38 = coli_file_u32(ctx, off + 0x38);
    u.unused_3C = coli_file_dropped_ptr(ctx, off + 0x3C);
    u.unused_40 = coli_file_u32(ctx, off + 0x40);
    u.unused_44 = coli_file_dropped_ptr(ctx, off + 0x44);
    u.unused_48 = coli_file_u32(ctx, off + 0x48);
    u.unused_4C = coli_file_dropped_ptr(ctx, off + 0x4C);
    u.unused_50 = coli_file_u32(ctx, off + 0x50);
    u.unused_54 = coli_file_dropped_ptr(ctx, off + 0x54);
    coli_file_bytes(ctx, off + 0x58, u.unused_58, sizeof(u.unused_58));
    /* the console fixed unused_5C up only when unused_4C was set */
    u.unused_5C = coli_file_u32(ctx, off + 0x4C) != 0 ? coli_file_dropped_ptr(ctx, off + 0x5C) : NULL;
    coli_file_bytes(ctx, off + 0x60, u.unused_60, sizeof(u.unused_60));
    if (dst != NULL) {
        *(ColiCourseUnk78*)dst = u;
    }
}

/* ColiCourseUnk8C (what its offsets point to is unknown). */
static void coli_file_unk8c(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCourseUnk8C u;

    coli_file_bytes(ctx, off + 0x00, u.unused_00, sizeof(u.unused_00));
    u.unused_0C = coli_file_dropped_ptr(ctx, off + 0x0C);
    u.unused_10 = coli_file_u32(ctx, off + 0x10);
    u.unused_14 = coli_file_dropped_ptr(ctx, off + 0x14);
    u.unused_18 = coli_file_u32(ctx, off + 0x18);
    u.unused_1C = coli_file_dropped_ptr(ctx, off + 0x1C);
    coli_file_bytes(ctx, off + 0x20, u.unused_20, sizeof(u.unused_20));
    if (dst != NULL) {
        *(ColiCourseUnk8C*)dst = u;
    }
}

/* ColiCourseFog: type and its values. */
static void coli_file_fog(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCourseFog f;
    s32 i;

    f.type = coli_file_s8(ctx, off + 0x00);
    coli_file_bytes(ctx, off + 0x01, f.pad_01, sizeof(f.pad_01));
    f.unused_04 = coli_file_f32(ctx, off + 0x04);
    f.unused_08 = coli_file_f32(ctx, off + 0x08);
    for (i = 0; i < 3; i++) {
        f.unused_0C[i] = coli_file_f32(ctx, off + 0x0C + (u32)i * 4);
        f.unused_18[i] = coli_file_f32(ctx, off + 0x18 + (u32)i * 4);
    }
    if (dst != NULL) {
        *(ColiCourseFog*)dst = f;
    }
}

/* ColiCourseBox (bg_boxes, boxes, gates): position, rotation, size, flags. */
static void coli_file_box(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCourseBox b;

    b.pos = coli_file_vec(ctx, off + 0x00);
    b.rot[0] = coli_file_s16(ctx, off + 0x0C);
    b.rot[1] = coli_file_s16(ctx, off + 0x0E);
    b.rot[2] = coli_file_s16(ctx, off + 0x10);
    coli_file_bytes(ctx, off + 0x12, b.pad_12, sizeof(b.pad_12));
    b.size = coli_file_vec(ctx, off + 0x14);
    b.flags = coli_file_u32(ctx, off + 0x20);
    if (dst != NULL) {
        *(ColiCourseBox*)dst = b;
    }
}

/* ColiCoursePoint: position, rotation, scale, flags. */
static void coli_file_point(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCoursePoint u;

    u.pos = coli_file_vec(ctx, off + 0x00);
    u.rot[0] = coli_file_s16(ctx, off + 0x0C);
    u.rot[1] = coli_file_s16(ctx, off + 0x0E);
    u.rot[2] = coli_file_s16(ctx, off + 0x10);
    coli_file_bytes(ctx, off + 0x12, u.pad_12, sizeof(u.pad_12));
    u.scale = coli_file_vec(ctx, off + 0x14);
    u.flags = coli_file_u32(ctx, off + 0x20);
    if (dst != NULL) {
        *(ColiCoursePoint*)dst = u;
    }
}

/* ColiCourseAnimPoint: start delay, param, scale factor, curves and its transform. */
static void coli_file_anim_point(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCourseAnimPoint u;

    coli_file_bytes(ctx, off + 0x00, u.unused_00, sizeof(u.unused_00));
    u.start_delay = coli_file_u8(ctx, off + 0x02);
    u.param = coli_file_u8(ctx, off + 0x03);
    u.scale_mul = coli_file_vec(ctx, off + 0x04);
    u.curves = coli_file_ptr(ctx, off + 0x10, COLI_FILE_CURVE_SET, 1);
    u.scale = coli_file_vec(ctx, off + 0x14);
    u.rot = coli_file_vec(ctx, off + 0x20);
    u.pos = coli_file_vec(ctx, off + 0x2C);
    if (dst != NULL) {
        *(ColiCourseAnimPoint*)dst = u;
    }
}

/* ColiCourse, the header (coli_course_load). */
static void coli_file_course(ColiFileCtx* ctx, u32 off, void* dst) {
    ColiCourse c;

    memset(&c, 0, sizeof(c));
    c.mesh_anim_loop_start = coli_file_f32(ctx, off + 0x00);
    c.mesh_anim_loop_end = coli_file_f32(ctx, off + 0x04);
    c.track_node_count = coli_file_s32(ctx, off + 0x08);
    c.track_nodes = coli_file_ptr(ctx, off + 0x0C, COLI_FILE_TRACK_NODE, c.track_node_count);
    c.unused_10 = coli_file_s32(ctx, off + 0x10);
    c.areas = coli_file_list(ctx, off + 0x14, COLI_FILE_SURFACE_AREA);
    c.mesh_count = coli_file_s32(ctx, off + 0x18);
    c.meshes = coli_file_ptr_untested(ctx, off + 0x1C, COLI_FILE_MESH, c.mesh_count);
    c.unused_20 = coli_file_ptr(ctx, off + 0x20, COLI_FILE_U32, 5);
    c.fall_base_y = coli_file_ptr(ctx, off + 0x24, COLI_FILE_F32, 1);
    c.unused_28 = coli_file_u32(ctx, off + 0x28);
    c.unused_2C = coli_file_dropped_ptr(ctx, off + 0x2C);
    coli_file_bytes(ctx, off + 0x30, c.unused_30, sizeof(c.unused_30));
    c.unused_3C = coli_file_dropped_ptr(ctx, off + 0x3C);
    c.unused_40 = coli_file_u32(ctx, off + 0x40);
    c.unused_44 = coli_file_dropped_ptr(ctx, off + 0x44);
    c.object_count = coli_file_s32(ctx, off + 0x48);
    c.coli_object_first = coli_file_s32(ctx, off + 0x4C);
    c.touch_object_first = coli_file_s32(ctx, off + 0x50);
    c.objects = coli_file_ptr(ctx, off + 0x54, COLI_FILE_OBJECT, c.object_count);
    c.unused_58 = coli_file_u32(ctx, off + 0x58);
    c.unused_5C = coli_file_s32(ctx, off + 0x5C);
    c.unused_60 = coli_file_ptr(ctx, off + 0x60, COLI_FILE_PLACED_OBJ, c.unused_5C);
    c.template_count = coli_file_s32(ctx, off + 0x64);
    /* the console fixed the templates up only when there are some */
    c.templates =
        c.template_count > 0 ? coli_file_ptr_untested(ctx, off + 0x68, COLI_FILE_TEMPLATE, c.template_count) : NULL;
    c.unused_6C = coli_file_s32(ctx, off + 0x6C);
    c.unused_70 = coli_file_ptr(ctx, off + 0x70, COLI_FILE_TEMPLATE_PTR, c.unused_6C);
    c.unused_74 = coli_file_s32(ctx, off + 0x74);
    c.unused_78 = coli_file_ptr(ctx, off + 0x78, COLI_FILE_UNK78, c.unused_74);
    c.unused_7C = coli_file_u8(ctx, off + 0x7C);
    c.is_loop = coli_file_u8(ctx, off + 0x7D);
    coli_file_bytes(ctx, off + 0x7E, c.pad_7E, sizeof(c.pad_7E));
    c.fog_curves = coli_file_ptr(ctx, off + 0x80, COLI_FILE_FOG_CURVES, 1);
    c.fog = coli_file_ptr(ctx, off + 0x84, COLI_FILE_FOG, 1);
    c.unused_88 = coli_file_s32(ctx, off + 0x88);
    c.unused_8C = coli_file_ptr(ctx, off + 0x8C, COLI_FILE_UNK8C, c.unused_88);
    c.length = coli_file_ptr(ctx, off + 0x90, COLI_FILE_F32, 1);
    c.bg_box_count = coli_file_s32(ctx, off + 0x94);
    c.bg_boxes = coli_file_ptr(ctx, off + 0x98, COLI_FILE_BOX, c.bg_box_count);
    c.box_count = coli_file_s32(ctx, off + 0x9C);
    c.boxes = coli_file_ptr(ctx, off + 0xA0, COLI_FILE_BOX, c.box_count);
    c.point_count = coli_file_u32(ctx, off + 0xA4);
    c.points = coli_file_ptr(ctx, off + 0xA8, COLI_FILE_POINT, (s32)c.point_count);
    c.gate_count = coli_file_s32(ctx, off + 0xAC);
    c.gates = coli_file_ptr(ctx, off + 0xB0, COLI_FILE_BOX, c.gate_count);
    c.anim_point_count = coli_file_s32(ctx, off + 0xB4);
    c.anim_points = coli_file_ptr(ctx, off + 0xB8, COLI_FILE_ANIM_POINT, c.anim_point_count);
    c.node_grid_x = coli_file_f32(ctx, off + 0xC0);
    c.node_grid_z = coli_file_f32(ctx, off + 0xC4);
    c.node_cell_w = coli_file_f32(ctx, off + 0xC8);
    c.node_cell_d = coli_file_f32(ctx, off + 0xCC);
    c.node_grid_nx = coli_file_s32(ctx, off + 0xD0);
    c.node_grid_nz = coli_file_s32(ctx, off + 0xD4);
    c.node_grid =
        coli_file_ptr(ctx, off + 0xBC, COLI_FILE_INDEX_LISTS, coli_file_cells(c.node_grid_nx, c.node_grid_nz));
    if (dst != NULL) {
        *(ColiCourse*)dst = c;
    }
}

#define COLI_FILE_KIND(file_size, type, func) {(file_size), (u32)sizeof(type), (u32) _Alignof(type), (func)}

static const ColiFileKindInfo s_coli_file_kinds[COLI_FILE_KIND_NUM] = {
    /* COLI_FILE_COURSE */ COLI_FILE_KIND(0xD8, ColiCourse, coli_file_course),
    /* COLI_FILE_TRACK_NODE */ COLI_FILE_KIND(0xC, ColiTrackNode, coli_file_track_node),
    /* COLI_FILE_CHECKPOINT */ COLI_FILE_KIND(0x50, ColiCheckpoint, coli_file_checkpoint),
    /* COLI_FILE_TRACK_SEG */ COLI_FILE_KIND(0x50, ColiTrackSeg, coli_file_track_seg),
    /* COLI_FILE_CURVES */ COLI_FILE_KIND(0x48, ColiCurves, coli_file_curves),
    /* COLI_FILE_CURVE_KEY */ COLI_FILE_KIND(0x14, AnimCurveKey, coli_file_curve_key),
    /* COLI_FILE_WALL_FRAME */ COLI_FILE_KIND(0x34, ColiSegWallFrame, coli_file_wall_frame),
    /* COLI_FILE_SURFACE_AREA */ COLI_FILE_KIND(0x14, ColiSurfaceArea, coli_file_surface_area),
    /* COLI_FILE_MESH */ COLI_FILE_KIND(0x4B0, ColiMesh, coli_file_mesh),
    /* COLI_FILE_CURVE_SET */ COLI_FILE_KIND(0x30, ColiCurveSet, coli_file_curve_set),
    /* COLI_FILE_FOG_CURVES */ COLI_FILE_KIND(0x30, ColiCurveSet, coli_file_fog_curves),
    /* COLI_FILE_TRI */ COLI_FILE_KIND(0x58, ColiTri, coli_file_tri),
    /* COLI_FILE_QUAD */ COLI_FILE_KIND(0x70, ColiQuad, coli_file_quad),
    /* COLI_FILE_INDEX_LISTS */ COLI_FILE_KIND(0x4, s16*, coli_file_index_lists),
    /* COLI_FILE_INDEX */ COLI_FILE_KIND(0x2, s16, coli_file_index),
    /* COLI_FILE_MESH_OBJ */ COLI_FILE_KIND(0x24, ColiMeshObj, coli_file_mesh_obj),
    /* COLI_FILE_TEMPLATE_PTR */ COLI_FILE_KIND(0x4, ColiObjectTemplate*, coli_file_template_ptr),
    /* COLI_FILE_F32 */ COLI_FILE_KIND(0x4, f32, coli_file_f32_elem),
    /* COLI_FILE_U32 */ COLI_FILE_KIND(0x4, u32, coli_file_u32_elem),
    /* COLI_FILE_OBJECT */ COLI_FILE_KIND(0x40, ColiObject, coli_file_object),
    /* COLI_FILE_OBJECT_ANIM */ COLI_FILE_KIND(0x124, ColiObjectAnim, coli_file_object_anim),
    /* COLI_FILE_OBJECT_PREV */ COLI_FILE_KIND(0x30, ColiObjectPrev, coli_file_object_prev),
    /* COLI_FILE_OBJECT_SCROLL */ COLI_FILE_KIND(0x8, ColiObjectScroll, coli_file_object_scroll),
    /* COLI_FILE_OBJECT_SKELETON */ COLI_FILE_KIND(0x10, ColiObjectSkeleton, coli_file_object_skeleton),
    /* COLI_FILE_OBJECT_MOTION */ COLI_FILE_KIND(0x1C, ColiObjectMotion, coli_file_object_motion),
    /* COLI_FILE_MTX */ COLI_FILE_KIND(0x30, Mtx, coli_file_mtx_elem),
    /* COLI_FILE_TEMPLATE */ COLI_FILE_KIND(0x10, ColiObjectTemplate, coli_file_template),
    /* COLI_FILE_LOD */ COLI_FILE_KIND(0x10, ColiObjectLod, coli_file_lod),
    /* COLI_FILE_CHAR */ COLI_FILE_KIND(0x1, char, coli_file_char),
    /* COLI_FILE_OBJECT_COLI */ COLI_FILE_KIND(0x24, ColiObjectColi, coli_file_object_coli),
    /* COLI_FILE_PLACED_OBJ */ COLI_FILE_KIND(0x24, ColiCoursePlacedObj, coli_file_placed_obj),
    /* COLI_FILE_UNK78 */ COLI_FILE_KIND(0x70, ColiCourseUnk78, coli_file_unk78),
    /* COLI_FILE_UNK8C */ COLI_FILE_KIND(0xA0, ColiCourseUnk8C, coli_file_unk8c),
    /* COLI_FILE_FOG */ COLI_FILE_KIND(0x24, ColiCourseFog, coli_file_fog),
    /* COLI_FILE_BOX */ COLI_FILE_KIND(0x24, ColiCourseBox, coli_file_box),
    /* COLI_FILE_POINT */ COLI_FILE_KIND(0x24, ColiCoursePoint, coli_file_point),
    /* COLI_FILE_ANIM_POINT */ COLI_FILE_KIND(0x38, ColiCourseAnimPoint, coli_file_anim_point),
};

/* ---------------------------------------------------------------------------------------------
 * Merge, layout, fill. */

/* Order of the merge: by kind, then offset, the longer object first. */
static int coli_file_cmp_kind(const void* a, const void* b) {
    const ColiFileObj* x = a;
    const ColiFileObj* y = b;

    if (x->kind != y->kind) {
        return x->kind < y->kind ? -1 : 1;
    }
    if (x->offset != y->offset) {
        return x->offset < y->offset ? -1 : 1;
    }
    if (x->count != y->count) {
        return x->count > y->count ? -1 : 1;
    }
    return 0;
}

/* Order of the layout: by file offset (then kind). */
static int coli_file_cmp_offset(const void* a, const void* b) {
    const ColiFileObj* x = a;
    const ColiFileObj* y = b;

    if (x->offset != y->offset) {
        return x->offset < y->offset ? -1 : 1;
    }
    if (x->kind != y->kind) {
        return x->kind < y->kind ? -1 : 1;
    }
    return 0;
}

/* Merges the objects of the same kind whose ranges overlap (step 2); fills ctx->roots. */
static void coli_file_merge(ColiFileCtx* ctx) {
    ColiFileObj* sorted;
    s32 n = ctx->obj_count;
    s32 i;
    s32 kind;

    sorted = malloc((size_t)(n > 0 ? n : 1) * sizeof(ColiFileObj));
    ctx->roots = malloc((size_t)(n > 0 ? n : 1) * sizeof(ColiFileObj));
    if (sorted == NULL || ctx->roots == NULL) {
        free(sorted);
        coli_file_fail(ctx, "out of memory", 0);
        return;
    }
    memcpy(sorted, ctx->objs, (size_t)n * sizeof(ColiFileObj));
    /* main.dol's qsort, as for every sort of the game code, so that the result never depends on the host's C library
     * (objects that compare equal are the same object: kind, offset and count) */
    msl_qsort(sorted, (size_t)n, sizeof(ColiFileObj), coli_file_cmp_kind);
    ctx->root_count = 0;
    for (i = 0; i < n; i++) {
        const ColiFileObj* obj = &sorted[i];
        u32 elem = s_coli_file_kinds[obj->kind].file_size;
        ColiFileObj* root = ctx->root_count > 0 ? &ctx->objs[ctx->roots[ctx->root_count - 1].index] : NULL;

        if (root != NULL && root->kind == obj->kind && obj->offset < root->offset + (u32)root->count * elem) {
            u32 rel = obj->offset - root->offset;
            s32 end = (s32)(rel / elem) + obj->count;

            if (rel % elem != 0) {
                coli_file_fail(ctx, "structures of the same type overlap at different element boundaries", obj->offset);
                break;
            }
            ctx->objs[obj->index].root = root->index;
            if (end > root->count) {
                root->count = end;
            }
        } else {
            ctx->roots[ctx->root_count++] = *obj;
        }
    }
    free(sorted);
    /* the roots with their final counts, and where each kind starts */
    kind = 0;
    for (i = 0; i < ctx->root_count; i++) {
        ctx->roots[i] = ctx->objs[ctx->roots[i].index];
        while (kind <= ctx->roots[i].kind) {
            ctx->kind_roots[kind++] = i;
        }
    }
    while (kind <= COLI_FILE_KIND_NUM) {
        ctx->kind_roots[kind++] = ctx->root_count;
    }
}

/* Places the root objects in file order (step 3); returns the size of the native block. */
static u32 coli_file_layout(ColiFileCtx* ctx) {
    ColiFileObj* order = malloc((size_t)(ctx->root_count > 0 ? ctx->root_count : 1) * sizeof(ColiFileObj));
    u64 size = 0;
    s32 i;

    if (order == NULL) {
        coli_file_fail(ctx, "out of memory", 0);
        return 0;
    }
    memcpy(order, ctx->roots, (size_t)ctx->root_count * sizeof(ColiFileObj));
    msl_qsort(order, (size_t)ctx->root_count, sizeof(ColiFileObj), coli_file_cmp_offset);
    for (i = 0; i < ctx->root_count; i++) {
        const ColiFileKindInfo* info = &s_coli_file_kinds[order[i].kind];

        size = (size + info->align - 1) & ~(u64)(info->align - 1);
        ctx->objs[order[i].index].native = (u32)size;
        size += (u64)order[i].count * info->native_size;
    }
    free(order);
    for (i = 0; i < ctx->root_count; i++) {
        ctx->roots[i].native = ctx->objs[ctx->roots[i].index].native;
    }
    if (size > 0x7FFFFFFF) {
        coli_file_fail(ctx, "file too large", 0);
        return 0;
    }
    return (u32)((size + 31) & ~(u64)31);
}

/* See coli_file.h. Callers: coli_file_to_native, tests/game/test_coli_file.c. */
ColiCourse* coli_file_convert(const void* file, u32 size, ColiFileAllocFunc alloc, void* user, ColiFileInfo* info) {
    ColiFileCtx ctx;
    ColiCourse* course = NULL;
    u32 native_size = 0;
    s32 i;

    memset(&ctx, 0, sizeof(ctx));
    ctx.file = file;
    ctx.size = size;

    /* 1. plan, from the header at the start of the file */
    if (size >= COLI_FILE_MAX_SIZE) {
        coli_file_fail(&ctx, "file too large", 0);
    }
    coli_file_plan(&ctx, 0, COLI_FILE_COURSE, 1);
    /* 2. merge, 3. layout */
    if (ctx.error == NULL) {
        coli_file_merge(&ctx);
    }
    if (ctx.error == NULL) {
        native_size = coli_file_layout(&ctx);
    }
    /* The header must land at the start of the native block. */
    if (ctx.error == NULL && ctx.objs[0].native != 0) {
        coli_file_fail(&ctx, "the header is not at the start of the block", 0);
    }
    /* 4. fill */
    if (ctx.error == NULL) {
        ctx.native = alloc(native_size, user);
        if (ctx.native == NULL) {
            coli_file_fail(&ctx, "out of memory", 0);
        }
    }
    if (ctx.error == NULL) {
        memset(ctx.native, 0, native_size);
        for (i = 0; i < ctx.root_count && ctx.error == NULL; i++) {
            const ColiFileObj* root = &ctx.roots[i];
            const ColiFileKindInfo* kind = &s_coli_file_kinds[root->kind];
            s32 e;

            for (e = 0; e < root->count && ctx.error == NULL; e++) {
                kind->convert(&ctx, root->offset + (u32)e * kind->file_size,
                              ctx.native + root->native + (u32)e * kind->native_size);
            }
        }
        /* port: the block is only handed out complete. A fill error cannot happen with a planned file (the
         * plan read every field the fill reads and planned every element the fill resolves); if it did (an
         * internal error), the block would stay allocated: `alloc` has no counterpart to free it. */
        course = ctx.error == NULL ? (ColiCourse*)(void*)ctx.native : NULL;
    }

    if (info != NULL) {
        info->native_size = course != NULL ? native_size : 0;
        info->object_count = ctx.root_count;
        info->view_count = ctx.obj_count - ctx.root_count;
        info->dropped_count = ctx.dropped;
        info->error = ctx.error;
        info->error_offset = ctx.error_offset;
    }
    free(ctx.objs);
    free(ctx.hash);
    free(ctx.roots);
    return course;
}

/* The native block of coli_file_to_native. */
static void* coli_file_heap_alloc(u32 size, void* user) {
    (void)user;
    return alloc_malloc(g_main_heap, size, "coli_file.c", 1343);
}

/* See coli_file.h. Caller: coli_course_load. */
ColiCourse* coli_file_to_native(const void* file, u32 size) {
    ColiFileInfo info;
    ColiCourse* course = coli_file_convert(file, size, coli_file_heap_alloc, NULL, &info);

    if (course == NULL) {
        OSPanic("coli_file.c", 1351, "course collision file: %s (offset 0x%X)", info.error, info.error_offset);
    }
    if (info.dropped_count != 0) {
        OSReport("coli_file: %d offsets of structures of unknown layout left NULL\n", info.dropped_count);
    }
    return course;
}
