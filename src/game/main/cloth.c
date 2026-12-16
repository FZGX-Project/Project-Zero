/* cloth.c - cloth simulation test (main.rel): a debug scene that turns an effective model of
 * test_model/m_fut2/m_fut2.gma into a mass-spring cloth. Nothing in the game starts it. */
/* Subsystem document: docs/game/collision.md */
/* clang-format off */
#include "game.h"
#include "main/cloth.h"
#include "dol/avdisp.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/avline.h"
#include "main/camera.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
/* clang-format on */

/* Gravity of the hanging cloth per frame squared (9.8 m/s^2 at 60 frames per second); the position step
 * uses half of it in double precision, the velocity step the float value. */
#define CLOTH_GRAVITY (9.8f / 60.0 / 60.0)

/* ---- .data 0x3EFB8-0x3F183 ---------------------------------------------------------------------- */

/* 0x3EFB8: the test models (s_cloth_test_models). */
static ClothTestModel s_cloth_test_models[] = {
    {35, "m_fut2"},
};
/* 0x3F0BC: the word after the test model table (the original's symbol of the table, 0x108 bytes, covers it); not
 * used by the game. */
s32 g_cloth_unused_3F0BC = 1;

/* 0x3F0C0-0x3F0F7 (Shift-JIS strings), 0x3F110 (the table, inside lbl_1_data_3F0F8): the mode names. */
static const char* s_cloth_mode_names[CLOTH_MODE_NUM] = {
    /* うねうねモード(そうさなし) */
    "\x82\xA4\x82\xCB\x82\xA4\x82\xCB\x83\x82\x81[\x83h(\x82\xBB\x82\xA4\x82\xB3\x82\xC8\x82\xB5)",
    /* ぶらんぶらんモード(PAD0) */
    "\x82\xD4\x82\xE7\x82\xF1\x82\xD4\x82\xE7\x82\xF1\x83\x82\x81[\x83h(PAD0)",
    /* ぐるぐるモード(PAD1) */
    "\x82\xAE\x82\xE9\x82\xAE\x82\xE9\x83\x82\x81[\x83h(PAD1)",
};

/* ---- .bss 0x85250 --------------------------------------------------------------------------------- */

static ClothWork s_cloth;

/* ---- helpers (inlined by the original) ------------------------------------------------------------ */

/* Moves the model vertices of a node to the node's position. */
static inline void cloth_node_to_vtxs(const ClothNode* node, GmaSkinVtx* vtxs) {
    u32 i;

    for (i = 0; i < node->vtx_count; i++) {
        vtxs[node->vtx_indices[i]].pos = node->pos;
    }
}

/* Puts every node (and its vertices) back at its place in the model and stops it. */
static inline void cloth_reset(GmaModel* model, GmaSkinVtx* vtxs) {
    ClothNode* node;
    u32 i;

    if (model->flags & GMA_MODEL_VTX) {
        for (i = 0; i < s_cloth.node_count; i++) {
            node = &s_cloth.nodes[i];
            node->pos = node->base_pos;
            cloth_node_to_vtxs(node, vtxs);
            node->vel = (Vec){0.0f, 0.0f, 0.0f};
        }
    }
}

/* ---- functions ------------------------------------------------------------------------------------ */

/* Loads the test model (its TPL and GMA), adds the "ClothCalc" event to calc_list and "ClothDisp" to
 * disp_list, starts in the hang mode and sets up model 14 when it has GMA_MODEL_VTX. */
/* @orig main_rel 0x001014B4 */
void cloth_test_init(EventList* calc_list, EventList* disp_list) {
    char path[256];
    GmaModel* model;

    s_cloth.model_index = 14;
    s_cloth.test_model = 0;
    s_cloth.tpl = NULL;
    s_cloth.gma = NULL;
    sprintf(path, "test_model/%s/%s.tpl", s_cloth_test_models[s_cloth.test_model].name,
            s_cloth_test_models[s_cloth.test_model].name);
    s_cloth.tpl = avload_load_tpl(path);
    sprintf(path, "test_model/%s/%s.gma", s_cloth_test_models[s_cloth.test_model].name,
            s_cloth_test_models[s_cloth.test_model].name);
    s_cloth.gma = avload_load_gma(path, s_cloth.tpl);
    GXInvalidateTexAll();
    event_set_list(calc_list);
    event_add("ClothCalc", cloth_test_calc, NULL, 5);
    event_set_list(disp_list);
    event_add("ClothDisp", cloth_test_disp, NULL, 5);
    s_cloth.mode = CLOTH_MODE_HANG;
    /* model_index wrapped to the model count of the test model. */
    s_cloth.model_index = (s_cloth.model_index + s_cloth_test_models[s_cloth.test_model].model_num) %
                          s_cloth_test_models[s_cloth.test_model].model_num;
    model = s_cloth.gma->models[s_cloth.model_index].model;
    if (model != NULL && (model->flags & GMA_MODEL_VTX)) {
        cloth_setup_model(model);
    }
}

/* Event "ClothCalc": Z shows or hides the links, Up / Down change the mode and reset the cloth, then
 * one step of the mode (only for a model with GMA_MODEL_VTX). */
/* @orig main_rel 0x0010161C */
void cloth_test_calc(void* arg) {
    GmaModel* model = s_cloth.gma->models[s_cloth.model_index].model;
    GmaSkinVtx* vtxs;

    (void)arg;
    if (model == NULL) {
        return;
    }
    vtxs = avdisp_get_skin_vtxs(model);
    if (g_pad_buttons_all.pressed & PAD_TRIGGER_Z) {
        s_cloth.show_links ^= 1;
    }
    /* the mode count is unsigned in the original (unsigned remainder) */
    if (g_pad_buttons_all.pressed & PAD_BUTTON_UP) {
        s_cloth.mode = (u32)(s_cloth.mode + 1 + CLOTH_MODE_NUM) % CLOTH_MODE_NUM;
        cloth_reset(model, vtxs);
    } else if (g_pad_buttons_all.pressed & PAD_BUTTON_DOWN) {
        s_cloth.mode = (u32)(s_cloth.mode - 1 + CLOTH_MODE_NUM) % CLOTH_MODE_NUM;
        cloth_reset(model, vtxs);
    }
    if (model->flags & GMA_MODEL_VTX) {
        /* Any other mode value runs the wave step too. */
        switch (s_cloth.mode) {
            case CLOTH_MODE_HANG:
                cloth_calc_hang();
                break;
            case CLOTH_MODE_SPIN:
                cloth_calc_spin();
                break;
            case CLOTH_MODE_WAVE:
            default:
                cloth_calc_wave();
                break;
        }
    }
}

/* Event "ClothDisp": the mode name and model number, a ball at the camera target (common model 4 at
 * half size), the model and, when shown, the links. Nothing is drawn in a frame with Left or Right
 * pressed. */
/* @orig main_rel 0x001018BC */
void cloth_test_disp(void* arg) {
    CameraState* camera = camera_get_state();
    GmaModel* model;
    AvLineVertex vtx_a;
    AvLineVertex vtx_b;
    u32 i;

    (void)arg;
    if (s_cloth.gma == NULL) {
        return;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_LEFT) {
        return;
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_RIGHT) {
        return;
    }
    model = s_cloth.gma->models[s_cloth.model_index].model;
    if (model == NULL) {
        return;
    }
    avdisp_get_skin_vtxs(model);
    font_print_reset();
    font_print_set_pos(20.0f, 50.0f);
    font_printf("%s", s_cloth_mode_names[s_cloth.mode]);
    print_locate(3, 3);
    print_printf("Cloth Test [%s] %d\n", s_cloth_test_models[s_cloth.test_model].name, s_cloth.model_index);

    /* the ball at the camera target (the common sphere model at half size) */
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_translate(&camera->at);
    mathutil_mtxA_scale_s(0.5f);
    gxutil_load_mtxa();
    objput_draw_model(g_common_gma->models[4].model);

    mathutil_mtxA_from_mtxB();
    gxutil_load_mtxa();
    objput_draw_model(model);

    if ((model->flags & GMA_MODEL_VTX) && s_cloth.show_links != 0) {
        avline_set_width(12);
        avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_scale_s(0.9999f);
        gxutil_load_mtxa();
        /* red ends are pinned nodes, green ends are free */
        for (i = 0; i < s_cloth.link_count; i++) {
            vtx_a.pos = s_cloth.links[i].node_a->pos;
            if (s_cloth.links[i].node_a->pinned & 1) {
                vtx_a.color = (GXColor){0xFF, 0x00, 0x00, 0xFF};
            } else {
                vtx_a.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
            }
            vtx_b.pos = s_cloth.links[i].node_b->pos;
            if (s_cloth.links[i].node_b->pinned & 1) {
                vtx_b.color = (GXColor){0xFF, 0x00, 0x00, 0xFF};
            } else {
                vtx_b.color = (GXColor){0x00, 0xFF, 0x00, 0xFF};
            }
            avline_ordtbl_add_line(&vtx_a, &vtx_b);
        }
    }
}

/* Kills the events of both lists and frees the TPL, the GMA and the nodes and links of the cloth. */
/* @orig main_rel 0x00101AE8 */
void cloth_test_exit(EventList* calc_list, EventList* disp_list) {
    event_set_list(calc_list);
    event_kill_all();
    event_set_list(disp_list);
    event_kill_all();
    if (s_cloth.tpl != NULL) {
        avload_free_tpl(s_cloth.tpl);
        s_cloth.tpl = NULL;
    }
    if (s_cloth.gma != NULL) {
        avload_free_gma(s_cloth.gma);
        s_cloth.gma = NULL;
    }
    if (s_cloth.nodes != NULL) {
        alloc_free(g_main_heap, s_cloth.nodes, "cloth.c", 257);
        s_cloth.nodes = NULL;
    }
    if (s_cloth.links != NULL) {
        alloc_free(g_main_heap, s_cloth.links, "cloth.c", 258);
        s_cloth.links = NULL;
    }
}

/* Builds the cloth of an effective model (GMA_MODEL_VTX; cloth_test_init): frees the previous one, makes
 * one node per vertex position, sets the groups and pins, sorts the nodes, then links the cloth group's
 * neighbours along the rows and the columns. */
/* @orig main_rel 0x00101BC4 */
void cloth_setup_model(GmaModel* model) {
    GmaSkinHeader* header;
    GmaSkinVtx* vtx;
    ClothNode* node;
    ClothNode* other;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 found;
    u32 i;
    u32 j;
    u32 k;

    if (model == NULL) {
        return;
    }
    if (s_cloth.nodes != NULL) {
        alloc_free(g_main_heap, s_cloth.nodes, "cloth.c", 281);
        s_cloth.nodes = NULL;
    }
    if (s_cloth.links != NULL) {
        alloc_free(g_main_heap, s_cloth.links, "cloth.c", 282);
        s_cloth.links = NULL;
    }
    header = avdisp_get_skin_header(model);
    vtx = avdisp_get_skin_vtxs(model);

    /* one node per vertex position (coincident vertices share a node) */
    s_cloth.nodes = alloc_calloc(g_main_heap, header->vtx_count * sizeof(ClothNode), "cloth.c", 287);
    s_cloth.node_count = 0;
    for (i = 0; i < header->vtx_count; i++, vtx++) {
        found = -1;
        for (j = 0, node = s_cloth.nodes; j < s_cloth.node_count; j++, node++) {
            dx = node->pos.x - vtx->pos.x;
            dy = node->pos.y - vtx->pos.y;
            dz = node->pos.z - vtx->pos.z;
            if (ppc_len2(dx, dy, dz) < 1e-7) {
                found = j;
                break;
            }
        }
        if (found != -1) {
            /* port: no bound check on vtx_count in the original either */
            s_cloth.nodes[found].vtx_indices[s_cloth.nodes[found].vtx_count] = i;
            s_cloth.nodes[found].vtx_count++;
        } else {
            node = &s_cloth.nodes[s_cloth.node_count];
            node->base_pos = vtx->pos;
            node->prev_pos = node->base_pos;
            node->pos = node->prev_pos;
            node->vel = (Vec){0.0f, 0.0f, 0.0f};
            node->pinned = vtx->flags;
            node->vtx_count = 1;
            mem_set_fast(node->vtx_indices, 0xFF, sizeof(node->vtx_indices));
            node->vtx_indices[0] = i;
            node->weight = -1.0f;
            s_cloth.node_count++;
        }
    }

    /* groups and pinned nodes */
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        if (node->pinned & 1) {
            node->pinned = 1;
            node->group = CLOTH_GROUP_PINNED;
            node->weight = 0.0f;
        } else if (node->pos.x > 16.95f) {
            node->group = CLOTH_GROUP_CLOTH;
            if (node->pos.z > 1.95 || node->pos.z < -1.95) {
                node->pinned = 1;
                node->weight = 0.0f;
            }
            if (node->pos.y > 1.5f && fabs(node->pos.z) > 0.5 && fabs(node->pos.z) < 0.6) {
                node->pinned = 1;
                node->weight = 0.0f;
            }
        } else if (node->pos.y > 1.5f) {
            node->group = CLOTH_GROUP_HIGH;
        } else if (node->pos.z > 0.0f) {
            node->group = CLOTH_GROUP_POS_Z;
        } else {
            node->group = CLOTH_GROUP_NEG_Z;
        }
    }

    /* The row links below join consecutive nodes of this order. */
    /* sort by group, then by y, then (same y) by z, then (same y and z) by x */
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        for (j = i + 1, other = &s_cloth.nodes[i + 1]; j < s_cloth.node_count; j++, other++) {
            if (node->group > other->group) {
                cloth_swap(node, other, sizeof(ClothNode));
            }
        }
    }
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        for (j = i + 1, other = &s_cloth.nodes[i + 1]; j < s_cloth.node_count; j++, other++) {
            if (node->group == other->group && node->pos.y > other->pos.y) {
                cloth_swap(node, other, sizeof(ClothNode));
            }
        }
    }
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        for (j = i + 1, other = &s_cloth.nodes[i + 1]; j < s_cloth.node_count; j++, other++) {
            if (node->group == other->group && fabs(node->pos.y - other->pos.y) < 0.0001f &&
                node->pos.z > other->pos.z) {
                cloth_swap(node, other, sizeof(ClothNode));
            }
        }
    }
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        for (j = i + 1, other = &s_cloth.nodes[i + 1]; j < s_cloth.node_count; j++, other++) {
            if (node->group == other->group && fabs(node->pos.y - other->pos.y) < 0.0001f &&
                fabs(node->pos.z - other->pos.z) < 0.0001f && node->pos.x > other->pos.x) {
                cloth_swap(node, other, sizeof(ClothNode));
            }
        }
    }

    /* Count the row links: neighbours of the cloth at the same height. col_link_num first counts them all,
     * row_link_num those of the row at y = 0. (The original divides without checking for 0 rows.) */
    s_cloth.row_link_num = 0;
    s_cloth.col_link_num = 0;
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count - 1; i++, node++) {
        if (node[0].group == CLOTH_GROUP_CLOTH && node[1].group == CLOTH_GROUP_CLOTH &&
            fabs(node[0].pos.y - node[1].pos.y) < 0.0001f) {
            if (fabs(node[0].pos.y) < 0.0001f && fabs(node[1].pos.y) < 0.0001f) {
                s_cloth.row_link_num++;
            }
            s_cloth.col_link_num++;
        }
    }
    s_cloth.col_link_num = s_cloth.col_link_num / s_cloth.row_link_num - 1;
    s_cloth.link_count =
        s_cloth.row_link_num * (s_cloth.col_link_num + 1) + s_cloth.col_link_num * (s_cloth.row_link_num + 1);
    s_cloth.links = alloc_calloc(g_main_heap, s_cloth.link_count * sizeof(ClothLink), "cloth.c", 433);

    /* links along the rows */
    k = 0;
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count - 1; i++, node++) {
        if (node[0].group == CLOTH_GROUP_CLOTH && node[1].group == CLOTH_GROUP_CLOTH &&
            fabs(node[0].pos.y - node[1].pos.y) < 0.0001f) {
            s_cloth.links[k].node_a = &node[0];
            s_cloth.links[k].node_b = &node[1];
            s_cloth.links[k].rest_dist_sq = cloth_node_dist_sq(&node[0], &node[1]);
            s_cloth.links[k].unk_0C = 1.0f;
            s_cloth.links[k].unk_10 = 1.1f;
            s_cloth.links[k].unk_14 = 0.95f;
            k++;
        }
    }
    /* links along the columns: each node to the next one at the same z */
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        for (j = i + 1, other = &s_cloth.nodes[i + 1]; j < s_cloth.node_count; j++, other++) {
            if (node->group == CLOTH_GROUP_CLOTH && other->group == CLOTH_GROUP_CLOTH &&
                fabs(node->pos.z - other->pos.z) < 0.0001f) {
                s_cloth.links[k].node_a = node;
                s_cloth.links[k].node_b = other;
                s_cloth.links[k].rest_dist_sq = cloth_node_dist_sq(node, other);
                s_cloth.links[k].unk_0C = 1.0f;
                s_cloth.links[k].unk_10 = 1.1f;
                s_cloth.links[k].unk_14 = 0.95f;
                k++;
                break;
            }
        }
    }
}

/* Exchanges two memory blocks of size bytes through a temporary heap block (the node sort of
 * cloth_setup_model). */
/* @orig main_rel 0x0010240C */
void cloth_swap(void* a, void* b, u32 size) {
    void* tmp = alloc_malloc(g_main_heap, size, "cloth.c", 561);

    mem_copy_fast(tmp, a, size);
    mem_copy_fast(a, b, size);
    mem_copy_fast(b, tmp, size);
    alloc_free(g_main_heap, tmp, "cloth.c", 565);
}

/* Squared distance of the positions of two nodes (the rest length of a link). */
/* @orig main_rel 0x001024C4 */
f32 cloth_node_dist_sq(const ClothNode* a, const ClothNode* b) {
    f32 dx = a->pos.x - b->pos.x;
    f32 dy = a->pos.y - b->pos.y;
    f32 dz = a->pos.z - b->pos.z;

    return ppc_len2(dx, dy, dz);
}

/* Wave mode: every node back to its model position, then each free node of the cloth group moved by up
 * to 0.01 along x, y and z by sines of the frame counter and its index. */
/* @orig main_rel 0x001024F8 */
void cloth_calc_wave(void) {
    GmaModel* model = s_cloth.gma->models[s_cloth.model_index].model;
    GmaSkinVtx* vtxs;
    ClothNode* node;
    u32 sq;
    u32 i;

    if (model == NULL) {
        return;
    }
    vtxs = avdisp_get_skin_vtxs(model);
    if (model->flags & GMA_MODEL_VTX) {
        for (i = 0; i < s_cloth.node_count; i++) {
            node = &s_cloth.nodes[i];
            node->pos = node->base_pos;
            cloth_node_to_vtxs(node, vtxs);
        }
    }
    for (i = 0; i < s_cloth.node_count; i++) {
        node = &s_cloth.nodes[i];
        if (node->group == CLOTH_GROUP_CLOTH && !(node->pinned & 1)) {
            sq = i * i;
            node->pos.x += 0.01 * mathutil_sin((s16)((g_frame_counter + sq) << 8));
            node->pos.y += 0.01 * mathutil_sin((s16)(((g_frame_counter + (sq + i)) << 7) + 0x4000));
            node->pos.z += 0.01 * mathutil_sin((s16)((g_frame_counter + i * sq) << 9));
            cloth_node_to_vtxs(node, vtxs);
        }
    }
}

/* The free nodes of the cloth fall one step (hang and spin modes; above y = 0.01). */
static inline void cloth_fall(void) {
    ClothNode* node;
    u32 i;

    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        if (node->group == CLOTH_GROUP_CLOTH && !(node->pinned & 1)) {
            node->prev_pos = node->pos;
            node->pos.y += node->vel.y - CLOTH_GRAVITY * 0.5;
            if (node->pos.y < 0.01f) {
                node->pos.y = 0.01f;
            }
            node->vel.y -= (f32)CLOTH_GRAVITY;
        }
    }
}

/* Pulls the two nodes of every stretched link back to the link's length, by their weights. */
static inline void cloth_solve_links(void) {
    ClothLink* link;
    ClothNode* node_a;
    ClothNode* node_b;
    Vec delta;
    f32 dist;
    f32 inv_dist;
    f32 share;
    f32 share_a;
    f32 share_b;
    u32 i;

    for (i = 0, link = s_cloth.links; i < s_cloth.link_count; i++, link++) {
        node_a = link->node_a;
        node_b = link->node_b;
        delta.x = node_a->pos.x - node_b->pos.x;
        delta.y = node_a->pos.y - node_b->pos.y;
        delta.z = node_a->pos.z - node_b->pos.z;
        dist = ppc_len2(delta.x, delta.y, delta.z);
        if (dist - 0.0001f > link->rest_dist_sq) {
            inv_dist = mathutil_rsqrt_and_sqrt(dist, &dist);
            dist = inv_dist * (dist - mathutil_sqrt(link->rest_dist_sq));
            delta.x *= dist;
            delta.y *= dist;
            delta.z *= dist;
            share = 1.0f / (node_a->weight + node_b->weight);
            share_a = node_a->weight * share;
            share_b = node_b->weight * share;
            node_a->pos.x -= delta.x * share_a;
            node_a->pos.y -= delta.y * share_a;
            node_a->pos.z -= delta.z * share_a;
            node_b->pos.x += delta.x * share_b;
            node_b->pos.y += delta.y * share_b;
            node_b->pos.z += delta.z * share_b;
        }
    }
}

/* vel = the movement of the last step, for every node. */
static inline void cloth_update_vel(void) {
    ClothNode* node;
    u32 i;

    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        node->vel.x = node->pos.x - node->prev_pos.x;
        node->vel.y = node->pos.y - node->prev_pos.y;
        node->vel.z = node->pos.z - node->prev_pos.z;
    }
}

/* Hang mode: the free nodes fall, stretched links are pulled back, the ball (radius 0.55) at the camera
 * target pushes the free nodes of the links it touches out, then the velocities and the vertices of the
 * free cloth nodes. */
/* @orig main_rel 0x00102750 */
void cloth_calc_hang(void) {
    GmaModel* model = s_cloth.gma->models[s_cloth.model_index].model;
    GmaSkinVtx* vtxs;
    CameraState* camera;
    ClothLink* link;
    ClothNode* node;
    ClothNode* node_a;
    ClothNode* node_b;
    Vec delta;
    f32 dist_a;
    f32 dist_b;
    f32 scale_a;
    f32 scale_b;
    s32 hit;
    u32 i;

    if (model == NULL) {
        return;
    }
    vtxs = avdisp_get_skin_vtxs(model);
    cloth_fall();
    cloth_solve_links();

    /* the ball (radius 0.55) at the camera target pushes the free nodes of the links it touches out */
    camera = camera_get_state();
    for (i = 0, link = s_cloth.links; i < s_cloth.link_count; i++, link++) {
        node_a = link->node_a;
        hit = FALSE;
        delta.x = node_a->pos.x - camera->at.x;
        delta.y = node_a->pos.y - camera->at.y;
        delta.z = node_a->pos.z - camera->at.z;
        dist_a = mathutil_sqrt(ppc_len2(delta.x, delta.y, delta.z));
        node_b = link->node_b;
        delta.x = node_b->pos.x - camera->at.x;
        delta.y = node_b->pos.y - camera->at.y;
        delta.z = node_b->pos.z - camera->at.z;
        dist_b = mathutil_sqrt(ppc_len2(delta.x, delta.y, delta.z));
        if (dist_a < 0.55f || dist_b < 0.55f) {
            hit = TRUE;
        }
        if (hit) {
            scale_a = 0.55f / dist_a;
            scale_b = 0.55f / dist_b;
            if (!(node_a->pinned & 1) && scale_a > 1.0f) {
                delta.x = node_a->pos.x - camera->at.x;
                delta.y = node_a->pos.y - camera->at.y;
                delta.z = node_a->pos.z - camera->at.z;
                delta.x *= scale_a;
                delta.y *= scale_a;
                delta.z *= scale_a;
                node_a->pos.x = delta.x + camera->at.x;
                node_a->pos.y = delta.y + camera->at.y;
                node_a->pos.z = delta.z + camera->at.z;
            }
            if (!(node_b->pinned & 1) && scale_b > 1.0f) {
                delta.x = node_b->pos.x - camera->at.x;
                delta.y = node_b->pos.y - camera->at.y;
                delta.z = node_b->pos.z - camera->at.z;
                delta.x *= scale_b;
                delta.y *= scale_b;
                delta.z *= scale_b;
                node_b->pos.x = delta.x + camera->at.x;
                node_b->pos.y = delta.y + camera->at.y;
                node_b->pos.z = delta.z + camera->at.z;
            }
        }
    }

    cloth_update_vel();
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        if (node->group == CLOTH_GROUP_CLOTH && !(node->pinned & 1)) {
            cloth_node_to_vtxs(node, vtxs);
        }
    }
}

/* Spin mode: the free nodes fall; the pinned nodes and the other groups turn about (16.4, 0.75, 0) by
 * controller 2's C stick (x about y, y about z); then the links, the velocities and every vertex. */
/* @orig main_rel 0x00102C08 */
void cloth_calc_spin(void) {
    Mtx mtx;
    GmaModel* model;
    GmaSkinVtx* vtxs;
    ClothNode* node;
    u32 i;

    /* the turn of the pinned and other nodes: the C stick of controller 2 around (16.4, 0.75, 0) */
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate_xyz(16.4f, 0.75f, 0.0f);
    /* A full C stick deflection is half a turn (32768). */
    mathutil_mtxA_rotate_y((s16)(s32)(32768.0f * g_pad_analog_f[1].substick_x));
    mathutil_mtxA_rotate_z((s16)(s32)(32768.0f * g_pad_analog_f[1].substick_y));
    mathutil_mtxA_translate_xyz(-16.4f, -0.75f, 0.0f);
    mathutil_mtxA_to_mtx(mtx);

    model = s_cloth.gma->models[s_cloth.model_index].model;
    if (model == NULL) {
        return;
    }
    vtxs = avdisp_get_skin_vtxs(model);
    cloth_fall();
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        if (node->group != CLOTH_GROUP_CLOTH || (node->pinned & 1)) {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_mult_right(mtx);
            mathutil_mtxA_tf_point(&node->base_pos, &node->pos);
        }
    }
    cloth_solve_links();
    cloth_update_vel();
    for (i = 0, node = s_cloth.nodes; i < s_cloth.node_count; i++, node++) {
        cloth_node_to_vtxs(node, vtxs);
    }
}
