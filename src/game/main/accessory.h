/* accessory.h - accessory.c of main.rel: the vertex physics of the pilots' clothes and hair (collars,
 * capes, scarves, jackets, hair, ...: the "accessories") on the skeleton-animated pilot models of the
 * machine set-up screen (SelCar).
 *
 * A pilot's model sets (SelCar.gmas) contain, next to the pilot, deformable models named
 * "<PILOT>_<PART>_vtx" (and optionally "N_<PILOT>_<PART>_vtx", whose normals are copied onto it).
 * accessory_create makes one Accessory per such model listed in the kind table (98 kinds) and calls the
 * kind's init function; accessory_update runs the kind's update function every frame. The vertices of
 * a model that share a position form one node (AccessoryNode); the vertices with flag bit 0 are
 * simulated (Verlet integration with gravity, distance constraints between nodes (AccessoryLink),
 * spheres around the bones pushing them out), the others follow their bone. The update functions write
 * the node positions back into the model's vertices, which are then drawn as usual.
 *
 * Japanese part names: ERI collar (O outer, U under), MANT cape, MOMO thigh, KATAATE shoulder pad,
 * KOSHI/KOSI waist, HIGE beard, SUNE shin. */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_MAIN_ACCESSORY_H
#define FZGX_MAIN_ACCESSORY_H

#define UNIT_main_rel_accessory

#include "game.h"
#include "dol/avload.h"
#include "main/archive.h"
#include "main/motasglist.h"

/* Accessory slots (s_accessory_pool). */
#define ACCESSORY_MAX 70
/* Kinds of accessories (the kind tables of accessory.c). */
#define ACCESSORY_KIND_NUM 98
/* Kinds that are created for the third model set (SelCar.gma_index 2). */
#define ACCESSORY_ALT_KIND_NUM 19
/* Update passes of accessory_update: each accessory runs in the pass its kind gives (s_accessory_pass). */
#define ACCESSORY_PASS_NUM 64
/* Extra updates when the bone of an accessory jumped while the motion stood still. */
#define ACCESSORY_SETTLE_STEPS 60
/* Positions in s_accessory_shared_pos. */
#define ACCESSORY_SHARED_POS_MAX 256

/* Accessory.flags */
#define ACCESSORY_FLAG_RESET 0x2 /* put every node at its rest position on the next update */

/* AccessoryNode.flags: bit 0 of the vertex flags (GmaSkinVtx.flags) when the node is built; the init
 * functions invert it, after that it means ACCESSORY_NODE_PINNED. */
#define ACCESSORY_NODE_PINNED 0x1 /* follows the bone (not simulated) */
#define ACCESSORY_NODE_GROUND 0x4 /* the capes: the node lies on the floor */

/* Vertex indices a node has room for (only the first 4 are cleared; nothing limits the count). */
#define ACCESSORY_NODE_VTX_MAX 6

/* One position of an accessory's model: all vertices at that position. */
typedef struct AccessoryNode {
    /* 0x00 */ u8 flags;   /* ACCESSORY_NODE_* */
    /* 0x01 */ u8 group;   /* group of the node in some kinds (JAMES_JACKET: 0..3); 0 when built */
    /* 0x02 */ u8 vtx_num; /* vertices at this position */
    /* 0x03 */ u8 pad_03;
    /* 0x04 */ u16 vtx[ACCESSORY_NODE_VTX_MAX]; /* their indices in the model's GmaSkinVtx array */
    /* 0x10 */ Vec pos;                         /* position (space of the SelCar model) */
    /* 0x1C */ Vec prev;                        /* position before the last step */
    /* 0x28 */ Vec rest;                        /* rest position (space of the accessory's bone) */
    /* 0x34 */ Vec vel;                         /* movement per frame */
    /* 0x40 */ f32 weight; /* share of a constraint correction the node takes (link solves divide by the
                              sum of both nodes' weights); some kinds use it differently */
} AccessoryNode;           /* size = 0x44 */

/* A distance constraint between two nodes. */
typedef struct AccessoryLink {
    /* 0x0 */ AccessoryNode* a;
    /* 0x4 */ AccessoryNode* b;
    /* 0x8 */ f32 len2; /* squared rest distance */
} AccessoryLink;        /* size = 0xC (console) */

/* One simulated accessory (a slot of s_accessory_pool; free while car is NULL). */
typedef struct Accessory {
    /* 0x00 */ u8 flags; /* ACCESSORY_FLAG_* */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ s32 gma_index;   /* SelCar.gma_index when it was created */
    /* 0x08 */ s32 kind;        /* index into the kind tables */
    /* 0x0C */ SelCar* car;     /* the pilot model it belongs to */
    /* 0x10 */ GmaModel* model; /* the "..._vtx" model whose vertices are moved */
    /* 0x14 */ s32 timer;       /* SHERLOK_MANT_U, SPADE_MANT: countdown; the cape is pulled back to its rest
                                   shape while it is below 30 / 35, it restarts at 30..39 / 40..59 */
    /* 0x18 */ u32 node_num;
    /* 0x1C */ u32 link_num;
    /* 0x20 */ u32 extra_num;        /* nodes in extra */
    /* 0x24 */ AccessoryNode* nodes; /* [node_num] */
    /* 0x28 */ AccessoryLink* links; /* [link_num] */
    /* 0x2C */ AccessoryNode* extra; /* [extra_num] more nodes of some kinds (PLISIA_HAIR: one per row
                                       of 6 nodes, NEELSEN_CAMERA, ...) */
    /* 0x30 */ GmaModel* model_n;    /* "N_<name>": gives the normals of model (NULL: none) */
    /* 0x34 */ Mtx bone_mtx;         /* matrix of the accessory's bone at the last update */
    /* 0x64 */ Vec* rest_vtx;        /* the model's vertex positions as loaded (put back when freed) */
} Accessory;                         /* size = 0x68 (console) */

/* Init and update function of a kind. */
typedef void (*AccessoryFunc)(Accessory* acc);

/* ---- accessory.c, part 1 (main_rel 0x107900-0x1155FF) ---- */

/* Clears every slot without freeing anything. Caller: main_prolog, once before its main loop. */
void accessory_init(void);
/* Creates the accessories of the model set car->gmas[car->gma_index] (sets 0..2 only) and runs their
 * init functions. */
void accessory_create(SelCar* car);
/* Frees the accessories of `car` (nothing for NULL). */
void accessory_free_car_checked(SelCar* car);
/* Caller: rob_update. Recreates the accessories when the model set changed, otherwise runs, for each
 * update pass, the update function of the first accessory of `car` whose kind has that pass (with the
 * extra settling steps). */
void accessory_update(SelCar* car);
/* Draws the accessories of `car` with the placement of the SelCar model (matrix B = view). */
void accessory_draw(SelCar* car);
/* The same, but only the accessories whose bounding sphere is visible. */
void accessory_draw_visible(SelCar* car);

/* 1 while accessory_update runs the extra updates of an accessory whose bone jumped while the motion
 * stood still (nothing reads it in the retail program). */
extern s32 g_accessory_settling;

/* Helpers of the update functions of the later parts (the JODY_HAIR, accessory_shoulder_pad_update):
 * pushes the free nodes of `acc` together away from a sphere around (x, y, z) in the space of bone
 * `bone`; rotates all nodes about bone `pivot_bone` until the free nodes are outside a sphere. */
void accessory_push_out_sphere_group(Accessory* acc, s32 bone, f32 radius, f32 x, f32 y, f32 z);
void accessory_push_out_sphere_rotate(Accessory* acc, s32 bone, s32 pivot_bone, f32 radius, f32 x, f32 y, f32 z);

/* Init / update functions of the kind tables (part 1). */
void accessory_gordon_collar_o_init(Accessory* acc);
void accessory_gordon_collar_o_update(Accessory* acc);
void accessory_gordon_collar_u_init(Accessory* acc);
void accessory_gordon_collar_u_update(Accessory* acc);
void accessory_collar_o_init(Accessory* acc);
void accessory_collar_o_update(Accessory* acc);
void accessory_collar_u_init(Accessory* acc);
void accessory_collar_u_update(Accessory* acc);
void accessory_pendant_init(Accessory* acc);
void accessory_pendant_update(Accessory* acc);
void accessory_falcon_front_o_init(Accessory* acc);
void accessory_falcon_front_o_update(Accessory* acc);
void accessory_falcon_front_u_init(Accessory* acc);
void accessory_falcon_front_u_update(Accessory* acc);
void accessory_james_hair_init(Accessory* acc);
void accessory_james_hair_update(Accessory* acc);
void accessory_james_jacket_init(Accessory* acc);
void accessory_james_jacket_update(Accessory* acc);
void accessory_arrow_mant_init(Accessory* acc);
void accessory_arrow_mant_update(Accessory* acc);
void accessory_shadow_mant_init(Accessory* acc);
void accessory_shadow_mant_update(Accessory* acc);
void accessory_boss_mant_init(Accessory* acc);
void accessory_boss_mant_update(Accessory* acc);
void accessory_boss_collar_init(Accessory* acc);
void accessory_boss_collar_update(Accessory* acc);
void accessory_guster_jacket_init(Accessory* acc);
void accessory_guster_jacket_update(Accessory* acc);
void accessory_scarf_init(Accessory* acc);
void accessory_scarf_update(Accessory* acc);
void accessory_earring_init(Accessory* acc);
void accessory_earring_update(Accessory* acc);

/* ---- accessory.c, part 2 (main_rel 0x115B58-0x127FB7) ---- */

/* Init / update functions of the kind tables: JODY_HAIR_*_U and _B, JACK_HAIR, PLISIA_HAIR, EAD_HIGE,
 * GOMA/SHIO waist cloths (KOSHI), BABA_JACKET, NEELSEN_MOMO, the other thigh / shin cloths (GORDON,
 * PLISIA _MOMO, PJ_SUNE), MRS_HAIR, NEELSEN_CAMERA, DON_MANT, SHERLOK_MANT_U/O, SPADE_MANT,
 * DAIGOROH_JACKET, LILY_JACKET, LILY_ERI, DIGIBOY_MOMO, the jackets of NEELSEN, GOROH and ROGER. */
void accessory_jody_hair_u_init(Accessory* acc);
void accessory_jody_hair_u_update(Accessory* acc);
void accessory_jody_hair_b_init(Accessory* acc);
void accessory_jody_hair_b_update(Accessory* acc);
void accessory_jack_hair_init(Accessory* acc);
void accessory_jack_hair_update(Accessory* acc);
void accessory_plisia_hair_init(Accessory* acc);
void accessory_plisia_hair_update(Accessory* acc);
void accessory_ead_beard_init(Accessory* acc);
void accessory_ead_beard_update(Accessory* acc);
void accessory_waist_init(Accessory* acc);
void accessory_waist_update(Accessory* acc);
void accessory_baba_jacket_init(Accessory* acc);
void accessory_baba_jacket_update(Accessory* acc);
void accessory_neelsen_momo_init(Accessory* acc);
void accessory_neelsen_momo_update(Accessory* acc);
void accessory_momo_init(Accessory* acc);
void accessory_momo_update(Accessory* acc);
void accessory_mrs_hair_init(Accessory* acc);
void accessory_mrs_hair_update(Accessory* acc);
void accessory_neelsen_camera_init(Accessory* acc);
void accessory_neelsen_camera_update(Accessory* acc);
void accessory_don_mant_init(Accessory* acc);
void accessory_don_mant_update(Accessory* acc);
void accessory_sherlok_mant_u_init(Accessory* acc);
void accessory_sherlok_mant_u_update(Accessory* acc);
void accessory_sherlok_mant_o_init(Accessory* acc);
void accessory_sherlok_mant_o_update(Accessory* acc);
void accessory_spade_mant_init(Accessory* acc);
void accessory_spade_mant_update(Accessory* acc);
void accessory_daigoroh_jacket_init(Accessory* acc);
void accessory_daigoroh_jacket_update(Accessory* acc);
void accessory_lily_jacket_init(Accessory* acc);
void accessory_lily_jacket_update(Accessory* acc);
void accessory_lily_collar_init(Accessory* acc);
void accessory_lily_collar_update(Accessory* acc);
void accessory_digiboy_momo_init(Accessory* acc);
void accessory_digiboy_momo_update(Accessory* acc);
void accessory_jacket_init(Accessory* acc);
void accessory_jacket_update(Accessory* acc);

/* ---- accessory.c, the rest (main_rel 0x127FB8-0x128AFF; the file ends there: the functions from
 * 0x128B00 on are ax_data.c and car_marker.c) ---- */

/* Init / update of the shoulder pads (FALCON_KATAATE, BLOOD_KATAATE_2, JODY_KATAATE_R/L). */
void accessory_shoulder_pad_init(Accessory* acc);
void accessory_shoulder_pad_update(Accessory* acc);

/* The wind vector (s_accessory_wind): every call in a frame whose g_frame_counter is a multiple of 16
 * draws a new random one, other calls return the last one. */
void accessory_get_wind(Vec* out);
/* Swaps two blocks of `size` bytes. */
void accessory_swap(void* a, void* b, s32 size);
/* Squared distance between two nodes. */
f32 accessory_node_dist2(const AccessoryNode* a, const AccessoryNode* b);
/* Distance of `p` from the line through `a` and `b`. */
f32 accessory_dist_to_line(const Vec* a, const Vec* b, const Vec* p);
/* x to the integer power n. */
f32 accessory_powi(s32 n, f32 x);

#endif
