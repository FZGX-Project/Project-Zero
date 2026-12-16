/* bg_san.h - bg_san.c of main.rel: backgrounds 8 and 9 (entries 8 and 9 of background.c's function table;
 * Sand Ocean, model list "SAN_WAVE_PAT_M", "SAN_WAVE_PAT_S", "GOROFRAG_vtx", "GOROFRAG2_vtx", object list
 * "PATLAMP_A".."PATLAMP_D"): the screen effect driven by the sand wave pattern, the sand splashes thrown up
 * where points of skeleton-animated objects cross the course surface, the drifting sand dust, the
 * "PATLAMP" spot lights and the two vertex-animated "GOROFRAG" models.
 *
 * funcdb lists main_rel 0xD720C-0xD8FC3 under "bg_lig"; they are bg_san.c (tools/decomp/unit_overrides.csv):
 * they are the function table entries 8 and 9 together with bg_san.c's object_func 0xD8FC4 (whose asserts
 * name "bg_san.c"), they use bg_san.c's .rodata pool (0x6490.., shared with 0xD9224 and 0xD9D8C) and its
 * .bss s_bg_san_frag_meshes (with 0xD9224, 0xD9D8C, 0xDA3A0, 0xDA6A8). They were decompiled with the bg_lig unit;
 * the rest of bg_san.c (0xD8FC4-0xDA7B7) follows in this file. funcdb's "bg_san" also lists 0xDA7B8-0xDC203: they
 * are backgrounds 4/5 Big Blue (bg_big.c) and 2/3 Port Town (bg_por.c), see tools/decomp/unit_overrides.csv. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_BG_SAN_H
#define FZGX_MAIN_BG_SAN_H

#define UNIT_main_rel_bg_san

#include "game.h"
#include "dol/avload.h"
#include "main/bg_common.h"

/* Points of skeleton-animated objects that throw sand where they cross the course surface (background.c
 * main_rel 0x9BBE4 tracks at most this many per frame). */
#define BG_SAN_TRACKED_NUM 4
/* Sand splash particles (bg_san_splash_spawn starts up to five at a time). */
#define BG_SAN_SPLASH_NUM 20
/* Sand dust particles: BG_SAN_DUST_NUM - 1 wander ahead of the camera's machine, the last one stays in
 * front of the camera. */
#define BG_SAN_DUST_NUM 15
/* Spot lights of the work block (bg_san.c's object_func panics "SPOT LIGHT OVER!" at the 32nd). */
#define BG_SAN_SPOT_MAX 32
/* The vertex-animated models "GOROFRAG_vtx" and "GOROFRAG2_vtx". */
#define BG_SAN_FRAG_NUM 2

/* A sand particle: a textured quad (efcmdl model 46) facing the camera. Splashes fly (vel, gravity) and fade
 * out; dust drifts and is placed again when it stays out of view. */
typedef struct BgSanParticle {
    /* 0x00 */ Vec pos;
    /* 0x0C */ Vec vel;   /* splashes only */
    /* 0x18 */ Vec color; /* r, g, b (0..255) */
    /* 0x24 */ f32 size;
    /* 0x28 */ s16 rot;       /* about the view axis (0x10000 = full turn) */
    /* 0x2A */ s16 rot_speed; /* added to rot every frame */
    /* 0x2C */ s16 life;      /* splashes: frames left (0: free); dust: frames out of view (placed again
                               * above 15) */
    /* 0x2E */ u8 pad_2E[2];
} BgSanParticle; /* size = 0x30 */

/* The work block of backgrounds 8 and 9 (BackgroundWork.work, 0x1C60 bytes on the console; natively
 * larger). */
typedef struct BgSanWork {
    /* 0x0000 */ Vec tracked_pos[BG_SAN_TRACKED_NUM]; /* the points of the previous frame
                                                       * (bg_san_set_tracked_pos / bg_san_get_tracked_pos) */
    /* 0x0030 */ BgSanParticle splashes[BG_SAN_SPLASH_NUM];
    /* 0x03F0 */ BgSanParticle dust[BG_SAN_DUST_NUM];
    /* 0x06C0 */ f32 dust_level; /* 0..1: eases to 1 inside course boxes with flag bit 0, to 0.5 with bit 1,
                                  * else to 0 (bg_san_dust_update) */
    /* 0x06C4 */ u8 unused_06C4[8];
    /* 0x06CC */ GXTexObj* wave_tex_m; /* the texture of model "SAN_WAVE_PAT_M": the screen effect (bg_san_init) */
    /* 0x06D0 */ GXTexObj* wave_tex_s; /* the texture of model "SAN_WAVE_PAT_S" */
    /* 0x06D4 */ s32 spot_count;
    /* 0x06D8 */ BgSpotLight spots[BG_SAN_SPOT_MAX];     /* the "PATLAMP_A".."PATLAMP_D" objects */
    /* 0x1C58 */ GmaModel* frag_models[BG_SAN_FRAG_NUM]; /* "GOROFRAG_vtx", "GOROFRAG2_vtx" (NULL: missing) */
} BgSanWork;                                             /* size = 0x1C60 (console) */

/* BgSanFragNode.flags: bit 0 of the vertex flags (GmaSkinVtx.flags) when the node is built; bg_san_frag_build
 * inverts it, after that it means BG_SAN_FRAG_NODE_PINNED (as accessory.c's ACCESSORY_NODE_PINNED). */
#define BG_SAN_FRAG_NODE_PINNED 0x1 /* stays where it is (weight 0) */
/* Vertex indices a node has room for (only the first 4 are cleared; nothing limits the count). */
#define BG_SAN_FRAG_NODE_VTX_MAX 6
/* The first node of the cloth grid after bg_san_frag_build has sorted the nodes: before it the pinned nodes,
 * from it rows of BG_SAN_FRAG_ROW_LEN nodes (the first row starts and ends with a pinned node). */
#define BG_SAN_FRAG_GRID_FIRST 31
#define BG_SAN_FRAG_ROW_LEN 11
/* Distance constraints bg_san_frag_build allocates (unused ones stay zero and are skipped). */
#define BG_SAN_FRAG_LINK_NUM 220

/* One position of a "GOROFRAG" model: all vertices at that position (the layout of accessory.c's
 * AccessoryNode). */
typedef struct BgSanFragNode {
    /* 0x00 */ u8 flags;   /* BG_SAN_FRAG_NODE_PINNED */
    /* 0x01 */ u8 unk_01;  /* 0 when built */
    /* 0x02 */ u8 vtx_num; /* vertices at this position */
    /* 0x03 */ u8 pad_03;
    /* 0x04 */ u16 vtx[BG_SAN_FRAG_NODE_VTX_MAX]; /* their indices in the model's GmaSkinVtx array */
    /* 0x10 */ Vec pos;
    /* 0x1C */ Vec prev;   /* position before the last step */
    /* 0x28 */ Vec rest;   /* the vertex position as loaded */
    /* 0x34 */ Vec vel;    /* movement per frame */
    /* 0x40 */ f32 weight; /* share of a constraint correction the node takes (link solves divide by the sum of
                              both nodes' weights): 0 pinned, grid nodes -(row + 1) / 12 (at least -1), the
                              other free nodes -1 */
} BgSanFragNode;           /* size = 0x44 */

/* A distance constraint between two nodes. */
typedef struct BgSanFragLink {
    /* 0x0 */ BgSanFragNode* a;
    /* 0x4 */ BgSanFragNode* b;
    /* 0x8 */ f32 len2; /* squared rest distance */
} BgSanFragLink;        /* size = 0xC (console) */

/* The cloth state of a "GOROFRAG" model (s_bg_san_frag_meshes): bg_san_frag_build builds it from the model,
 * bg_san_frag_step moves the nodes and writes the model's vertex positions, bg_san_frag_update_normals would
 * write its normals, bg_san_frag_free puts the original vertex positions back and frees it. */
typedef struct BgSanFragMesh {
    /* 0x00 */ u8 unused_00[4];
    /* 0x04 */ GmaModel* nrm_model; /* the model whose vertex normals bg_san_frag_update_normals writes; nothing
                                     * sets it (the normals are never updated) */
    /* 0x08 */ u8 unused_08[4];
    /* 0x0C */ u32 node_num;
    /* 0x10 */ u32 link_num;
    /* 0x14 */ BgSanFragNode* nodes; /* [node_num] (NULL: not built) */
    /* 0x18 */ BgSanFragLink* links; /* [link_num] */
    /* 0x1C */ Vec* saved_pos;       /* the model's original vertex positions */
} BgSanFragMesh;                     /* size = 0x20 (console) */

void bg_san_load(void);
void bg_san_init(void);
void bg_san_pre_update(void);
void bg_san_update(void);
void bg_san_free(void);
void bg_san_draw(void);
void bg_san_unused_hook(void);
void bg_san_set_tracked_pos(const Vec* pos, s16 index);
void bg_san_get_tracked_pos(Vec* out, s16 index);
void bg_san_splash_spawn(const Vec* pos, f32 scale);
s32 bg_san_model_func(s32 index, void* item);
s32 bg_san_object_func(s32 index, void* item);

#endif
