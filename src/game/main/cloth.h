/* cloth.h - cloth simulation test (main.rel 0x1014B4-0x102FCC, "cloth.c"): loads the test model
 * "test_model/m_fut2/m_fut2.gma", turns the vertices of one of its effective models into a mass-spring
 * cloth (nodes joined by distance links) and moves it in one of three modes (pad Up / Down switch, Z shows
 * the links). A debug scene: nothing in the game calls cloth_test_init / cloth_test_exit. */
/* Subsystem document: docs/game/collision.md */
#ifndef FZGX_MAIN_CLOTH_H
#define FZGX_MAIN_CLOTH_H
#define UNIT_main_rel_cloth

#include "game.h"
#include "dol/avload.h"

struct EventList;

/* ClothWork.mode: the simulation modes (names in s_cloth_mode_names). */
#define CLOTH_MODE_WAVE 0 /* "うねうねモード(そうさなし)": the free nodes wave (no control) */
#define CLOTH_MODE_HANG 1 /* "ぶらんぶらんモード(PAD0)": the cloth hangs and is pushed by a ball at the camera target */
#define CLOTH_MODE_SPIN 2 /* "ぐるぐるモード(PAD1)": the other nodes turn with the C stick of controller 2 */
#define CLOTH_MODE_NUM 3

/* ClothNode.group, set by cloth_setup_model from the vertex flags and the position in the model. */
#define CLOTH_GROUP_PINNED 0 /* GmaSkinVtx.flags bit 0 */
#define CLOTH_GROUP_CLOTH 1  /* x > 16.95: the simulated cloth (some of its nodes are pinned too) */
#define CLOTH_GROUP_HIGH 2   /* y > 1.5 */
#define CLOTH_GROUP_POS_Z 3  /* z > 0 */
#define CLOTH_GROUP_NEG_Z 4  /* the rest */

/* The model vertices one node moves (coincident vertices share a node). */
#define CLOTH_NODE_VTX_MAX 5

/* A node of the cloth: all vertices of the model at one position (vertices closer than sqrt(1e-7) are
 * merged). */
typedef struct ClothNode {
    /* 0x00 */ u8 pinned;    /* bit 0: the node does not move (GmaSkinVtx.flags bit 0, or the set-up rules) */
    /* 0x01 */ u8 group;     /* CLOTH_GROUP_* */
    /* 0x02 */ u8 vtx_count; /* entries of vtx_indices in use (the original adds them without a bound check) */
    /* 0x03 */ u8 pad_03;
    /* 0x04 */ u16 vtx_indices[CLOTH_NODE_VTX_MAX]; /* indices in the model's GmaSkinVtx array (0xFFFF: none) */
    /* 0x0E */ u8 pad_0E[2];
    /* 0x10 */ Vec pos;
    /* 0x1C */ Vec prev_pos;  /* pos before the last step */
    /* 0x28 */ Vec base_pos;  /* the position in the model */
    /* 0x34 */ Vec vel;       /* pos - prev_pos after the last step */
    /* 0x40 */ f32 weight;    /* 0.0f pinned, -1.0f free: a link moves each node by its share of the two weights */
} ClothNode; /* size = 0x44 */

/* A distance constraint between two nodes of group CLOTH_GROUP_CLOTH (neighbours in a row or a column). */
typedef struct ClothLink {
    /* 0x00 */ ClothNode* node_a;
    /* 0x04 */ ClothNode* node_b;
    /* 0x08 */ f32 rest_dist_sq; /* squared distance of the nodes in the model */
    /* 0x0C */ f32 unk_0C;       /* set to 1.0f for every link; never read */
    /* 0x10 */ f32 unk_10;       /* set to 1.1f for every link; never read */
    /* 0x14 */ f32 unk_14;       /* set to 0.95f for every link; never read */
} ClothLink; /* size = 0x18 (console) */

/* A test model: test_model/<name>/<name>.gma with its textures test_model/<name>/<name>.tpl. */
typedef struct ClothTestModel {
    /* 0x000 */ u32 model_num;    /* models in the GMA (ClothWork.model_index wraps around it) */
    /* 0x004 */ char name[0x100];
} ClothTestModel; /* size = 0x104 */

/* The state of the cloth test (.bss 0x85250). */
typedef struct ClothWork {
    /* 0x00 */ s32 show_links;    /* toggled by Z: draw the links (red ends: pinned nodes) */
    /* 0x04 */ u32 model_index;   /* the model of the GMA that is simulated */
    /* 0x08 */ u32 test_model;    /* index in s_cloth_test_models */
    /* 0x0C */ Tpl* tpl;
    /* 0x10 */ Gma* gma;
    /* 0x14 */ s32 mode;          /* CLOTH_MODE_* */
    /* 0x18 */ ClothNode* nodes;  /* one per distinct vertex position (allocated for every vertex) */
    /* 0x1C */ u32 node_count;
    /* 0x20 */ ClothLink* links;
    /* 0x24 */ u32 link_count;
    /* 0x28 */ u32 row_link_num;  /* links of one row of the cloth (counted in the row at y = 0) */
    /* 0x2C */ u32 col_link_num;  /* links of one column of the cloth (rows - 1) */
} ClothWork; /* size = 0x30 */

/* g_cloth_unused_3F0BC (.data 0x3F0BC, the word after the test model table; the original's symbol of the table
 * covers it): 1; not used by the game. */
extern s32 g_cloth_unused_3F0BC;

/* Loads the test model, adds the "ClothCalc" event to calc_list and "ClothDisp" to disp_list and sets up
 * model 14. */
void cloth_test_init(struct EventList* calc_list, struct EventList* disp_list);
/* Event "ClothCalc": pad input (Z: links on / off, Up / Down: mode, which also resets the cloth), then one
 * simulation step of the current mode. */
void cloth_test_calc(void* arg);
/* Event "ClothDisp": mode name and model, the ball at the camera target, the model and the links. */
void cloth_test_disp(void* arg);
/* Kills the events of both lists and frees the model and the cloth. */
void cloth_test_exit(struct EventList* calc_list, struct EventList* disp_list);
/* Builds the nodes and links of the cloth from the vertices of an effective model (GMA_MODEL_VTX). */
void cloth_setup_model(GmaModel* model);
/* Exchanges two memory blocks of `size` bytes (through a temporary heap block). */
void cloth_swap(void* a, void* b, u32 size);
/* Squared distance of the positions of two nodes. */
f32 cloth_node_dist_sq(const ClothNode* a, const ClothNode* b);
/* One step of CLOTH_MODE_WAVE / CLOTH_MODE_HANG / CLOTH_MODE_SPIN. */
void cloth_calc_wave(void);
void cloth_calc_hang(void);
void cloth_calc_spin(void);

#endif
