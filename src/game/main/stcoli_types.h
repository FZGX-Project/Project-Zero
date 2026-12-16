/* stcoli_types.h - the course collision records a machine owns (main/stcoli.h): the track information
 * of its queries and the curve key cache of its track search. Kept apart from stcoli.h so that car.h
 * (Car.track_queries, Car.curve_cache) can embed them without including the whole collision header. */
/* Subsystem document: docs/game/collision.md */
#ifndef FZGX_MAIN_STCOLI_TYPES_H
#define FZGX_MAIN_STCOLI_TYPES_H

#include "game.h"

typedef struct ColiTrackSeg ColiTrackSeg;

/* Values cached per searched segment by coli_track_seg_apply_transform (the curve key index of
 * each of the nine curves), a stack of up to ten levels. */
#define COLI_CURVE_CACHE_DEPTH 10
#define COLI_CURVE_CACHE_CURVES 9 /* COLI_CURVE_NUM */
typedef struct ColiCurveCache {
    /* 0x000 */ s32 depth;
    /* 0x004 */ ColiTrackSeg* segs[COLI_CURVE_CACHE_DEPTH];
    /* 0x02C */ s32 cursors[COLI_CURVE_CACHE_DEPTH][COLI_CURVE_CACHE_CURVES];
} ColiCurveCache; /* size = 0x194 */

/* Where a query found the track (filled by the track search). */
#define COLI_TRACK_INFO_NUM 4
typedef struct ColiTrackInfo {
    /* 0x00 */ s32 count;
    /* 0x04 */ u32 flags;   /* the top four bits of every entry's flags */
    /* 0x08 */ s32 wall_hit_dropped;  /* set when a wall lies inside a segment searched before
                                         (coli_track_seg_hit_wall) or when coli_seg_local_positions drops a list
                                         wall hit (the body_push facing test does not set it); then the flat
                                         sections' entries get 0x20000000 (coli_track_search) */
    /* 0x0C */ Vec body_push;         /* the push of the machine's body out of the course meshes in the previous
                                         frame (0: no body hit; coli_car_hit_walls); a wall that faces against it
                                         is not hit (coli_track_seg_hit_wall) */
    /* 0x18 */ u32 touched_wall_side; /* the track wall the machine's corners touched in the previous frame
                                         (coli_car_hit_walls): COLI_TRACK_WALL_SIDE_NEG_X, then no +x wall tests;
                                         COLI_TRACK_WALL_SIDE_POS_X, then no -x wall tests; 0 none or both */
    /* 0x1C */ ColiTrackSeg* segs[COLI_TRACK_INFO_NUM];
    /* 0x2C */ f32 width[COLI_TRACK_INFO_NUM]; /* scale.x of the segment */
    /* 0x3C */ u32 entry_flags[COLI_TRACK_INFO_NUM];
    /* 0x4C */ s32 node[COLI_TRACK_INFO_NUM];
} ColiTrackInfo; /* size = 0x5C (console) */

/* ColiTrackInfo.entry_flags bits of a recorded wall hit (coli_info_add_seg), kept by coli_car_hit_walls in
 * ColiTrackInfo.touched_wall_side */
/* the hit was the segment's -x wall (hit bit 0x80000000) */
#define COLI_TRACK_WALL_SIDE_NEG_X 0x8000u
/* the hit was the segment's +x wall (hit bit 0x40000000) */
#define COLI_TRACK_WALL_SIDE_POS_X 0x4000u
#define COLI_TRACK_WALL_SIDES 0xC000u

/* The track information a query fills in, and the one of the previous frame. */
typedef struct ColiTrackQuery {
    /* 0x0 */ ColiTrackInfo* info;
    /* 0x4 */ ColiTrackInfo* prev;
} ColiTrackQuery;

#endif
