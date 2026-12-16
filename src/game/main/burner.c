/* burner.c - the jet flames ("burners") of the machines (main.rel 0x981C4-0x9A1E4); see burner.h.
 * Every machine has the burners of the burner records of its .fmi file. Each frame burner_update_all
 * moves them with the machine and lets them follow its acceleration, boost and flash; burner_draw_all
 * puts the visible ones into the ordering table of font.c, which calls burner_flame_draw_node when the
 * translucent objects are drawn. */
/* Subsystem document: docs/game/machines.md */
/* clang-format off */
#include "game.h"
#include "main/burner.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/game_c.h"
#include "main/prog.h"
#include "main/ptclput.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/lcmem.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "main/camera.h"
#include "main/font.h"
/* clang-format on */

/* An entry of font.c's 2D ordering table queued by burner_flame_draw (sprite_work_alloc): the burner is drawn
 * by node.draw when the table is drawn (sorted by its position). */
typedef struct BurnerOrderNode {
    /* 0x0 */ FontOrderNode node; /* draw = burner_flame_draw_node */
    /* 0x8 */ Burner* burner;
} BurnerOrderNode; /* size = 0xC (console) */

/* Points of a flame trail (the drawing stops after 20: power is at most 10, one point per 0.5). */
#define BURNER_TRAIL_DRAW_NUM 20

static void burner_flame_init(Burner* burner);
static void burner_flame_destroy(Burner* burner);
static void burner_flame_update(Burner* burner);
static void burner_flame_draw(Burner* burner);
static void burner_flame_draw_node(FontOrderNode* order_node);
static void burner_flame_nop(Burner* burner);

/* 0x27DE0: the functions of each burner kind (BURNER_KIND_*). */
static BurnerKind s_burner_kinds[BURNER_KIND_NUM] = {
    {burner_flame_init, burner_flame_destroy, burner_flame_update, burner_flame_draw, burner_flame_nop},
    {NULL, NULL, NULL, NULL, NULL},
};

/* .bss 0x6EA00 */
static f32 s_burner_fade;         /* Burner.fade of the burners burner_create_car creates (burner_set_fade) */
static BurnerWork* s_burner_work; /* all burners (burner_init) */
static s32 s_burner_frame;        /* the current trail frame (Burner.trail), 0..BURNER_TRAIL_FRAME_NUM-1 */
static s32 s_burner_trail_ready;  /* set by the drawing once all trail frames have been filled */

/* The first active burner (the list nodes are the first member of Burner). */
static inline Burner* burner_first(void) { return (Burner*)s_burner_work->list.next; }

/* port: the colour components are stored with psq_st through GQR2 (u8, set up by mathutil_init): the
 * value is clamped to 0..255, then truncated. */
static u8 burner_quantize_u8(f32 x) {
    if (!(x > 0.0f)) {
        return 0;
    }
    if (x >= 255.0f) {
        return 255;
    }
    return (u8)x;
}

/* A random number 0..1 (inlined many times by the drawing). */
static inline f32 burner_rand_unit(void) { return (f32)(u16)effect_rand() / 32767.0f; }

/* The spare matrix of the mathutil block (MathutilScratch.spare_mtx; g_mtxa + 0x60 on the console). */
static inline MtxPtr burner_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* Allocates the burners (none active) and restarts the trail frames. */
/* @orig main_rel 0x000981C4 */
void burner_init(void) {
    s_burner_work = alloc_calloc(g_main_heap, sizeof(BurnerWork), "burner.c", 378);
    s_burner_work->list.next = NULL;
    s_burner_work->list.prev = NULL;
    s_burner_frame = 0;
    s_burner_trail_ready = 0;
}

/* Updates every burner and advances the trail frame (a task function of game.c and the winning
 * module). */
/* @orig main_rel 0x00098230 */
void burner_update_all(void) {
    Burner* burner;
    Burner* next;

    for (burner = burner_first(); burner != NULL; burner = next) {
        next = (Burner*)burner->link.next;
        s_burner_kinds[burner->kind].update(burner);
    }
    s_burner_frame++;
    if (s_burner_frame >= BURNER_TRAIL_FRAME_NUM) {
        s_burner_frame = 0;
    }
}

/* Destroys every burner and frees them. */
/* @orig main_rel 0x000982C4 */
void burner_exit(void) {
    Burner* burner;
    Burner* next;

    for (burner = burner_first(); burner != NULL; burner = next) {
        next = (Burner*)burner->link.next;
        s_burner_kinds[burner->kind].destroy(burner);
    }
    alloc_free(g_main_heap, s_burner_work, "burner.c", 464);
}

/* Draws every burner (a task function of game.c and the winning module). */
/* @orig main_rel 0x0009835C */
void burner_draw_all(void) {
    Burner* burner;
    Burner* next;

    for (burner = burner_first(); burner != NULL; burner = next) {
        next = (Burner*)burner->link.next;
        s_burner_kinds[burner->kind].draw(burner);
    }
}

/* Creates the burners of `car` from the burner records of a .fmi file (car.c: the machine's
 * SelMachineModel.fmi, or the booster part's file of a custom machine). */
/* @orig main_rel 0x000983CC */
void burner_create_car(Car* car, const MachineFmi* fmi) {
    const FmiBurner* record;
    Burner tmpl;
    s32 i;

    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.car = car;
    record = fmi->burners;
    for (i = 0; i < fmi->burner_num; i++) {
        tmpl.kind = record->kind;
        tmpl.dir = record->dir;
        tmpl.offset = record->offset;
        tmpl.size = record->size / 14.0f;
        tmpl.color = record->color;
        tmpl.boost_color = record->boost_color;
        tmpl.fade = s_burner_fade;
        burner_create(&tmpl);
        record++;
    }
}

/* Destroys the burners of `car`. */
/* @orig main_rel 0x000984F0 */
void burner_destroy_car(Car* car) {
    Burner* burner;
    Burner* next;

    for (burner = burner_first(); burner != NULL; burner = next) {
        next = (Burner*)burner->link.next;
        if (burner->car == car) {
            s_burner_kinds[burner->kind].destroy(burner);
            burner_unlink(burner);
            burner_release(burner);
        }
    }
}

/* Puts out every burner (power and fade 0) and advances the trail frame (game.c, after a restart or a
 * camera cut). */
/* @orig main_rel 0x00098590 */
void burner_reset_all(void) {
    Burner* burner;
    Burner* next;

    for (burner = burner_first(); burner != NULL; burner = next) {
        next = (Burner*)burner->link.next;
        burner->power = 0.0f;
        burner->fade = 0.0f;
    }
    s_burner_frame++;
    if (s_burner_frame >= BURNER_TRAIL_FRAME_NUM) {
        s_burner_frame = 0;
    }
}

/* Puts out the burners of `car` and ends their flash (the title module's attract demo). */
/* @orig main_rel 0x000985EC */
void burner_reset_car(Car* car) {
    Burner* burner;
    Burner* next;

    for (burner = burner_first(); burner != NULL; burner = next) {
        next = (Burner*)burner->link.next;
        if (burner->car == car) {
            burner->power = 0.0f;
            burner->flash_time = 0;
        }
    }
}

/* Sets Burner.fade of the burners burner_create_car creates from now on (ghost.c). */
/* @orig main_rel 0x00098634 */
void burner_set_fade(f32 fade) { s_burner_fade = fade; }

/* Creates a burner as a copy of `tmpl`, links it into the list and initialises it by its kind. */
/* @orig main_rel 0x00098640 */
void burner_create(const Burner* tmpl) {
    Burner* burner;

    burner = burner_alloc();
    if (burner == NULL) {
        /* port: with all BURNER_NUM slots in use the original copies the template to address 0 */
        return;
    }
    lcmem_copy_words(burner, tmpl, sizeof(Burner));
    burner_link(burner);
    s_burner_kinds[burner->kind].init(burner);
}

/* Takes a free burner slot (its links cleared), or NULL if all are in use. */
/* @orig main_rel 0x000986A4 */
Burner* burner_alloc(void) {
    Burner* burner;
    s32 i;

    for (i = 0; i < BURNER_NUM; i++) {
        if (s_burner_work->used[i] == 0) {
            break;
        }
    }
    if (i == BURNER_NUM) {
        return NULL;
    }
    s_burner_work->used[i] = 1;
    burner = &s_burner_work->burners[i];
    burner->link.prev = NULL;
    burner->link.next = NULL;
    return burner;
}

/* Gives the slot of `burner` back. */
/* @orig main_rel 0x000987D0 */
void burner_release(Burner* burner) { s_burner_work->used[burner - s_burner_work->burners] = 0; }

/* Puts `burner` at the front of the list of active burners. */
/* @orig main_rel 0x00098804 */
void burner_link(Burner* burner) {
    BurnerLink* first;

    first = s_burner_work->list.next;
    burner->link.next = first;
    burner->link.prev = &s_burner_work->list;
    if (first != NULL) {
        first->prev = &burner->link;
    }
    s_burner_work->list.next = &burner->link;
}

/* Takes `burner` out of the list of active burners. */
/* @orig main_rel 0x00098840 */
void burner_unlink(Burner* burner) {
    BurnerLink* next;
    BurnerLink* prev;

    next = burner->link.next;
    prev = burner->link.prev;
    prev->next = next;
    if (next != NULL) {
        next->prev = prev;
    }
}

/* Kind 0 (flame), init: idle, shows its normal colour, starts flickering at a random phase and is placed
 * at the machine. */
/* @orig main_rel 0x0009885C */
static void burner_flame_init(Burner* burner) {
    Car* car = burner->car;

    burner->state = BURNER_STATE_IDLE;
    burner->cur_color = burner->color;
    burner->frame = effect_rand() & 1;
    mathutil_mtxA_from_translate(&car->pos);
    mathutil_mtxA_mult_right(car->orientation);
    mathutil_mtxA_tf_point(&burner->offset, &burner->world_pos);
}

/* Kind 0 (flame), destroy: nothing to do. */
/* @orig main_rel 0x000988D8 */
static void burner_flame_destroy(Burner* burner) { (void)burner; }

/* Kind 0 (flame), update: flash and boost state, flame power (eased towards the machine's acceleration),
 * colour, world position and direction, and the machine's transform for the drawing. */
/* @orig main_rel 0x000988DC */
static void burner_flame_update(Burner* burner) {
    Car* car;
    SelMachineModel* model;
    Effect effect;
    Vec target_color;
    Vec dir;
    Vec vel;
    Vec pos;
    Vec prev_pos;
    u32 flash_short;
    u32 boost;
    u32 flash_long;
    s32 flashing;
    f32 flash;
    f32 target;

    car = burner->car;
    flashing = 0;
    prev_pos = burner->world_pos;
    flash_short = car->flags & CAR_FLAG_BURNER_FLASH;
    boost = car->flags & CAR_FLAG_BOOSTING;
    flash_long = car->flags & CAR_FLAG_BURNER_FLASH_LONG;
    if (flash_short) {
        burner->flash_time = 30;
    }
    if (flash_long) {
        burner->flash_time = 60;
    }
    if (burner->flash_time != 0) {
        flashing = 1;
        burner->flash_time--;
    }
    burner->frame++;
    flash = (f32)(burner->flash_time * burner->flash_time) / 900.0f;

    switch (burner->state) {
        case BURNER_STATE_IDLE:
            if (boost) {
                burner->state = BURNER_STATE_BOOST;
                burner->power *= 2.0f;
                if (burner->power > 10.0f) {
                    burner->power = 10.0f;
                }
            }
            if (flash_long) {
                burner->state = BURNER_STATE_FLASH;
            }
            if (flashing) {
                if (burner->state == BURNER_STATE_FLASH) {
                    burner->power = burner->power * (1.0 + 0.8 * flash);
                } else {
                    burner->power = burner->power * (1.0 + 0.1 * flash);
                }
                if (burner->power > 10.0f) {
                    burner->power = 10.0f;
                }
                /* a flash just started on the only screen, which follows this machine: a flash effect at the
                 * burner */
                if ((flash_short | flash_long) && camera_get_current_target() == car->index && camera_get_view_num() == 1) {
                    memset(&effect, 0, sizeof(effect));
                    effect.kind = EFFECT_KIND_ROCKET_START_E3SCN;
                    effect.car_index = car->index;
                    car_get_transform(car->index, g_mtxa);
                    mathutil_mtxA_tf_point(&burner->offset, &effect.pos);
                    effect.car_local_pos = burner->offset;
                    effect.color_r = (1.0f / 255.0f) * burner->color.x;
                    effect.color_g = (1.0f / 255.0f) * burner->color.y;
                    effect.color_b = (1.0f / 255.0f) * burner->color.z;
                    effect_spawn(&effect);
                }
            }
            break;
        case BURNER_STATE_BOOST:
            if (!boost) {
                burner->state = BURNER_STATE_IDLE;
            }
            break;
        case BURNER_STATE_FLASH:
            if (!flashing) {
                burner->state = BURNER_STATE_IDLE;
            }
            break;
    }

    /* the burner in world space (custom machines: relative to their booster part) */
    mathutil_mtxA_from_mtx(car->body_mtx);
    if (car->machine > 40) {
        model = car_model_get((s8)car->index);
        if (model != NULL && model->custom != NULL) {
            mathutil_mtxA_translate(sel_machine_disp_get_booster_pos(model->custom));
        }
    }
    mathutil_mtxA_tf_point(&burner->offset, &pos);
    vel.x = pos.x - prev_pos.x;
    vel.y = pos.y - prev_pos.y;
    vel.z = pos.z - prev_pos.z;
    mathutil_mtxA_tf_vec(&burner->dir, &dir);
    mathutil_vec_normalize_len(&dir);

    /* the power the flame eases towards */
    target = car->throttle_level;
    if (g_game_mode != MD_WINNING) {
        target = target * (car->input_accel < 0.0 ? 0.0 : (car->input_accel > 1.0 ? 1.0 : car->input_accel));
    }
    if (car->respawn_timer != 0) {
        target *= 0.0f;
    }
    if (boost) {
        target *= 2.0f;
    }
    if (flashing) {
        if (burner->state == BURNER_STATE_FLASH) {
            target = target * (1.0 + 0.8 * flash);
        } else {
            target = target * (1.0 + 0.1 * flash);
        }
    }
    burner->power = burner->power + 0.15f * (target - burner->power);
    if (burner->power > 10.0f) {
        burner->power = 10.0f;
    }
    burner->angle = (s16)((u16)effect_rand() - 0x8000);

    if (boost || flashing) {
        target_color = burner->boost_color;
    } else {
        target_color = burner->color;
    }
    burner->cur_color.x = burner->cur_color.x + 0.1f * (target_color.x - burner->cur_color.x);
    burner->cur_color.y = burner->cur_color.y + 0.11f * (target_color.y - burner->cur_color.y);
    burner->cur_color.z = burner->cur_color.z + 0.12f * (target_color.z - burner->cur_color.z);
    burner->world_pos = pos;
    burner->world_vel = vel;
    burner->world_dir = dir;

    if (car->machine > 40) {
        model = car_model_get((s8)car->index);
        if (model != NULL && model->custom != NULL) {
            mathutil_mtxA_from_mtx(car->body_mtx);
            mathutil_mtxA_translate(sel_machine_disp_get_booster_pos(model->custom));
            mathutil_mtxA_to_mtx(burner->mtx);
        }
    } else {
        mathutil_mtx_copy(car->body_mtx, burner->mtx);
    }
}

/* Kind 0 (flame), draw: if the flame (a sphere around its middle) is in view, queues it in the ordering
 * table (burner_flame_draw_node), sorted by its position. */
/* @orig main_rel 0x00098E18 */
static void burner_flame_draw(Burner* burner) {
    BurnerOrderNode* node;
    FontOrderNode* entry;
    Vec center;
    f32 half_len;

    center = burner->world_pos;
    half_len = 0.5f * (10.0f * (burner->power / 0.5f));
    center.x = center.x + burner->world_dir.x * half_len;
    center.y = center.y + burner->world_dir.y * half_len;
    center.z = center.z + burner->world_dir.z * half_len;
    half_len = half_len + 1.7f;
    mathutil_mtxA_from_mtxB();
    if (view_frustum_test_sphere(&center, half_len)) {
        mathutil_mtxA_from_mtxB();
        entry = sprite_order_bucket_pos(&burner->world_pos);
        node = sprite_work_alloc(sizeof(BurnerOrderNode));
        if (node != NULL) {
            node->node.draw = burner_flame_draw_node;
            node->burner = burner;
            sprite_order_insert(entry, node);
        }
    }
}

/* Kind 0 (flame), drawn from the ordering table: additive sprites of the effect models (efcmdl.gma) - the
 * core glow at the nozzle (model 17), a halo (model 14), a lens flare when the flame points at the camera
 * (model 23, two stars) and the trail of the flame (model 45); for the machine the only screen follows,
 * also the trail points of the last frames. */
/* @orig main_rel 0x00098F28 */
static void burner_flame_draw_node(FontOrderNode* order_node) {
    BurnerOrderNode* node = (BurnerOrderNode*)order_node;
    PtclPutPoint points[BURNER_TRAIL_DRAW_NUM];
    PtclPutPoint glow;
    PtclPutPoint halo;
    PtclPutPoint flare;
    GXColor base_color;
    Burner* burner;
    Car* car;
    GmaModel* model;
    Vec color;
    Vec view_dir;
    Vec dir;
    Vec pos;
    f32 fade;
    f32 size;
    f32 flicker;
    f32 tan_half;
    f32 radius;
    f32 t;
    f32 excess;
    f32 scale;
    f32 dot;
    f32 facing;
    f32 screen_size;
    f32 alpha;
    f32 power;
    f32 step;
    f32 age_fade;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist2;
    s32 count;
    s32 age;
    s32 i;
    s32 j;
    s16 angle;

    burner = node->burner;
    color = burner->cur_color;
    car = burner->car;
    /* port: the frame interpolation's tag: the flame moves with its machine (docs/FRAMERATE.md; nothing changes);
     * a ghost's machine (index -2) by the address of its matrix */
    GXPortInterpObject(car->index >= 0 ? 0x10000u + (u32)car->index : 0u, car->body_mtx);
    fade = burner_get_camera_fade(car);
    if (fade == 1.0f && burner->fade > 0.0f) {
        fade = burner->fade;
    }
    size = burner->size;
    if (burner->power > 1.0) {
        size *= 1.0f + (burner->power - 1.0f) / 40.0f;
    }
    if (burner->flash_time != 0) {
        size *= 1.0f + ((f32)(burner->flash_time * burner->flash_time) / 900.0f) / 5.0f;
    }
    flicker = 1.0f - 0.05f * (f32)(burner->frame & 1);
    tan_half = prog_get_tan_half_fovy();
    dir = burner->world_dir;
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_vec(&dir, &view_dir);

    /* additive sprites: colour = konstant colour, alpha = konstant alpha * texture alpha */
    gxutil_set_num_chans(0);
    gxutil_set_cull_mode(GX_CULL_NONE);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_KONST, GX_CC_ONE, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_FALSE);
    gxutil_enable_fog(0);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_CLEAR);
    if (camera_is_chase_view(camera_get_current_view()) != 0 && camera_get_current_target() == car->index) {
        /* the machine the camera of this screen follows: its flames are never hidden */
        gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    }

    /* the core glow at the nozzle */
    model = g_efcmdl_gma->models[17].model;
    if (burner->power > 1.0f) {
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_mult_right(burner->mtx);
        mathutil_mtxA_translate(&burner->offset);
        radius = size * ((0.8f + 1.6000001f / burner->power) * flicker);
        if (car->machine == 4) { /* Fire Stingray */
            radius *= 0.6f;
        }
        if (view_frustum_test_sphere(&model->center, radius)) {
            gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
            glow.flags = 0;
            glow.pos = model->center;
            glow.radius = 0.70710677f * radius;
            glow.angle = burner->angle;
            t = burner->power - 1.0f;
            if (t > 1.0f) {
                t = 1.0f;
            }
            glow.color.r = burner_quantize_u8(fade * (color.x * t));
            glow.color.g = burner_quantize_u8(fade * (color.y * t));
            glow.color.b = burner_quantize_u8(fade * (color.z * t));
            glow.color.a = 0xFF;
            ptclput_draw_point(&glow);
        }
    }

    /* the halo, brighter the more the flame points at the camera */
    if ((1.0f + view_dir.z) * burner->power > 0.0f) {
        model = g_efcmdl_gma->models[14].model;
        mathutil_mtxA_from_mtxB_translate(&burner->world_pos);
        mathutil_mtxA_sq_from_identity();
        radius = (1.7f * flicker) * size;
        if (car->machine == 4) { /* Fire Stingray */
            radius *= 0.6f;
        }
        if (view_frustum_test_sphere(&model->center, radius)) {
            pos.x = mathutil_scratch()->mtxa[0][3];
            pos.y = mathutil_scratch()->mtxa[1][3];
            pos.z = mathutil_scratch()->mtxa[2][3];
            if (pos.z < -1.8000001f) {
                /* far away: scaled up a little (as if it were 1.7 closer) */
                mathutil_mtxA_to_mtx(burner_spare_mtx());
                mathutil_mtxA_from_identity();
                mathutil_mtxA_scale_s((1.7f + pos.z) / pos.z);
                mathutil_mtxA_mult_right(burner_spare_mtx());
            }
            gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
            halo.flags = 0;
            halo.pos = model->center;
            halo.radius = 0.70710677f * radius;
            halo.angle = 0;
            t = burner->power;
            if (t > 1.0f) {
                t = 1.0f;
            }
            t = t * (0.5f * (1.0f + view_dir.z));
            halo.color.r = burner_quantize_u8(fade * (color.x * t));
            halo.color.g = burner_quantize_u8(fade * (color.y * t));
            halo.color.b = burner_quantize_u8(fade * (color.z * t));
            halo.color.a = 0xFF;
            ptclput_draw_point(&halo);
        }
    }

    /* the lens flare (two stars turned by the screen position) when the flame points at the camera */
    if (view_dir.z > 0.0f && burner->power > 1.2f) {
        excess = burner->power - 1.2f;
        model = g_efcmdl_gma->models[23].model;
        mathutil_mtxA_from_mtxB_translate(&burner->world_pos);
        mathutil_mtxA_sq_from_identity();
        pos.x = mathutil_scratch()->mtxa[0][3];
        pos.y = mathutil_scratch()->mtxa[1][3];
        pos.z = mathutil_scratch()->mtxa[2][3];
        scale = 0.24f + 0.64f * view_dir.z;
        if (pos.z < 0.0f) {
            radius = tan_half * (scale * (-0.2f * pos.z));
            if (view_frustum_test_sphere(&model->center, radius)) {
                if (pos.z < -2.1f) {
                    mathutil_mtxA_to_mtx(burner_spare_mtx());
                    mathutil_mtxA_from_identity();
                    mathutil_mtxA_scale_s((2.0f + pos.z) / pos.z);
                    mathutil_mtxA_mult_right(burner_spare_mtx());
                }
                gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
                flare.flags = 0;
                flare.pos = model->center;
                flare.radius = 0.70710677f * radius;
                t = (2.0f * excess) / (-0.2f * pos.z);
                if (t > 0.5f) {
                    t = 0.5f;
                }
                t = t * view_dir.z;
                t = t * (0.5f + 0.5f * (f32)(burner->frame & 1));
                flare.color.r = burner_quantize_u8(fade * (color.x * t));
                flare.color.g = burner_quantize_u8(fade * (color.y * t));
                flare.color.b = burner_quantize_u8(fade * (color.z * t));
                flare.color.a = 0xFF;
                mathutil_mtxA_scale_xyz(1.0f, 0.6f, 1.0f);
                pos.x = mathutil_scratch()->mtxa[0][3];
                pos.y = mathutil_scratch()->mtxa[1][3];
                pos.z = mathutil_scratch()->mtxa[2][3];
                flare.angle = (s16)(s32)((32768.0f * pos.x + 24576.0f * pos.y) / pos.z);
                ptclput_draw_point(&flare);
                flare.radius = flare.radius * 0.75f;
                flare.angle = (s16)((s32)((53248.0f * pos.x + 40960.0f * pos.y) / pos.z) + 0x6000);
                ptclput_draw_point(&flare);
            }
        }
    }

    /* the trail: points along the flame, shrinking, faded in by the size on the screen (side views show
     * more of it); the points are also stored as the current trail frame */
    /* port: the original clears 0x1E1 bytes, one byte past the array (into padding) */
    memset(points, 0, sizeof(points));
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&burner->world_pos, &pos);
    dot = mathutil_vec_dot_normalized_safe(&pos, &view_dir);
    facing = (f32)(1.0 - fabs(dot));
    screen_size = -(((0.11313709f * (10.0f + 80.0f * facing)) * size) / (pos.z * tan_half));
    if (screen_size > 0.05f) {
        if (screen_size > 0.15f) {
            alpha = 1.0f;
        } else {
            alpha = 9.999999f * (screen_size - 0.05f);
        }
        power = burner->power;
        step = (0.11313709f * (1.0f + 0.9f * power)) * size;
        model = g_efcmdl_gma->models[45].model;
        base_color.r = burner_quantize_u8(fade * (color.x * alpha));
        base_color.g = burner_quantize_u8(fade * (color.y * alpha));
        base_color.b = burner_quantize_u8(fade * (color.z * alpha));
        base_color.a = 0xFF;
        angle = burner->angle;
        count = 0;
        pos = burner->world_pos;
        /* matrix A: from world space into the camera-aligned space around the burner */
        camera_get_target_mtx(camera_get_current_view(), g_mtxa);
        mathutil_scratch()->mtxa[0][3] = burner->world_pos.x;
        mathutil_scratch()->mtxa[1][3] = burner->world_pos.y;
        mathutil_scratch()->mtxa[2][3] = burner->world_pos.z;
        mathutil_mtxA_rigid_invert();
        for (i = 0; power > 0.0f; power -= 0.5f, i++) {
            mathutil_mtxA_tf_point(&pos, &burner->trail[s_burner_frame][i]);
            points[count].pos = pos;
            points[count].pos.x += 0.2f * (burner_rand_unit() - 0.5f);
            points[count].pos.y += 0.2f * (burner_rand_unit() - 0.5f);
            points[count].pos.z += 0.2f * (burner_rand_unit() - 0.5f);
            points[count].radius = 0.70710677f * step;
            points[count].angle = angle;
            if (power < 4.0f) {
                points[count].color.r = burner_quantize_u8(fade * (alpha * (color.x * (power * 0.25f))));
                points[count].color.g = burner_quantize_u8(fade * (alpha * (color.y * (power * 0.25f))));
                points[count].color.b = burner_quantize_u8(fade * (alpha * (color.z * (power * 0.25f))));
                points[count].color.a = 0xFF;
            } else {
                points[count].color = base_color;
            }
            count++;
            pos.x = pos.x + 0.4f * (dir.x * step);
            pos.y = pos.y + 0.4f * (dir.y * step);
            pos.z = pos.z + 0.4f * (dir.z * step);
            step *= 0.95f;
            angle = (s16)(angle + 0x2345);
        }
        gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
        mathutil_mtxA_from_mtxB();
        if (count > 0) {
            ptclput_draw_point_list(count, points);
        }
    }

    /* the machine the only screen follows: the trail points of the last frames (older ones darker) where
     * they moved away from the current ones */
    if (camera_get_view_num() < 2 && camera_get_current_target() == car->index && camera_is_chase_view(camera_get_current_view()) != 0) {
        if (s_burner_trail_ready == 0 && s_burner_frame >= BURNER_TRAIL_FRAME_NUM - 1) {
            s_burner_trail_ready = 1;
        }
        if (s_burner_trail_ready != 0) {
            for (j = 0; j < BURNER_TRAIL_FRAME_NUM; j++) {
                /* port: the original clears 0x1E1 bytes, one byte past the array (into padding) */
                memset(points, 0, sizeof(points));
                mathutil_mtxA_from_mtxB();
                mathutil_mtxA_tf_point(&burner->world_pos, &pos);
                power = burner->power;
                model = g_efcmdl_gma->models[45].model;
                step = (0.11313709f * (1.0f + 0.9f * power)) * size;
                if (j < s_burner_frame) {
                    age = j + BURNER_TRAIL_FRAME_NUM - s_burner_frame;
                } else {
                    age = j - s_burner_frame;
                }
                age_fade = 1.0f * (0.25f * (f32)age);
                base_color.r = burner_quantize_u8(fade * (color.x * age_fade));
                base_color.g = burner_quantize_u8(fade * (color.y * age_fade));
                base_color.b = burner_quantize_u8(fade * (color.z * age_fade));
                base_color.a = 0xFF;
                angle = burner->angle;
                count = 0;
                pos = burner->world_pos;
                camera_get_target_mtx(camera_get_current_view(), g_mtxa);
                mathutil_scratch()->mtxa[0][3] = burner->world_pos.x;
                mathutil_scratch()->mtxa[1][3] = burner->world_pos.y;
                mathutil_scratch()->mtxa[2][3] = burner->world_pos.z;
                for (i = 0; power > 0.0f; power -= 0.5f, i++) {
                    dx = burner->trail[j][i].x - burner->trail[s_burner_frame][i].x;
                    dy = burner->trail[j][i].y - burner->trail[s_burner_frame][i].y;
                    dz = burner->trail[j][i].z - burner->trail[s_burner_frame][i].z;
                    dist2 = fmaf(dz, dz, fmaf(dy, dy, dx * dx));
                    if (dist2 < 0.05) {
                        continue;
                    }
                    mathutil_mtxA_tf_point(&burner->trail[j][i], &points[count].pos);
                    points[count].pos.x += 0.15f * (burner_rand_unit() - 0.5f);
                    points[count].pos.y += 0.15f * (burner_rand_unit() - 0.5f);
                    points[count].pos.z += 0.15f * (burner_rand_unit() - 0.5f);
                    t = 2.0f * dist2;
                    t = t < 0.1f ? 0.1f : (t > 1.0f ? 1.0f : t);
                    points[count].radius = (0.70710677f * step) * t;
                    points[count].angle = angle;
                    if (power < 4.0f) {
                        points[count].color.r = burner_quantize_u8(fade * (age_fade * (color.x * (power * 0.25f))));
                        points[count].color.g = burner_quantize_u8(fade * (age_fade * (color.y * (power * 0.25f))));
                        points[count].color.b = burner_quantize_u8(fade * (age_fade * (color.z * (power * 0.25f))));
                        points[count].color.a = 0xFF;
                    } else {
                        points[count].color = base_color;
                    }
                    angle = (s16)(angle + 0x2345);
                    count++;
                    pos.x = pos.x + 0.4f * (dir.x * step);
                    pos.y = pos.y + 0.4f * (dir.y * step);
                    pos.z = pos.z + 0.4f * (dir.z * step);
                    step *= 0.95f;
                }
                gxutil_load_tex_obj(model->tex_objs, GX_TEXMAP0);
                mathutil_mtxA_from_mtxB();
                if (count > 0) {
                    ptclput_draw_point_list(count, points);
                }
            }
        }
    }
    GXPortInterpObjectEnd(); /* port: (above) */
}

/* Kind 0 (flame), entry 4 of the kind table (BurnerKind.unused_10): empty, and nothing calls that entry. */
/* @orig main_rel 0x0009A0A4 */
static void burner_flame_nop(Burner* burner) { (void)burner; }

/* The brightness of the flames of `car` for the current screen: 1, or when that screen's camera follows
 * the machine, 0 within sqrt(15) of the camera rising to 1 at sqrt(50). */
/* @orig main_rel 0x0009A0A8 */
f32 burner_get_camera_fade(Car* car) {
    Vec cam_pos;
    f32 fade;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist2;
    f32 t;

    fade = 1.0f;
    if (camera_is_chase_view((u8)car->camera_index) != 0 && car->camera_index == camera_get_current_view()) {
        camera_get_eye((u8)car->camera_index, &cam_pos);
        dx = cam_pos.x - car->pos.x;
        dy = cam_pos.y - car->pos.y;
        dz = cam_pos.z - car->pos.z;
        dist2 = fmaf(dz, dz, fmaf(dy, dy, dx * dx));
        t = (dist2 - 15.0f > 0.0f ? dist2 - 15.0f : 0.0f) / 35.0f;
        fade = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    }
    return fade;
}
