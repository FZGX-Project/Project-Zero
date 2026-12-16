/* shadowmap.c - the machines' shadows (main.rel 0x5672C-0x57710); see shadowmap.h.
 * Data: the file-name string (.data 0x1C660, "shadowmap.c") and the float constants (.rodata
 * 0x28B0-0x294F: 0, the unit axes, the copy clear colour, the material colour 00FF00FF, -3, 1, 20, 3, 100,
 * 128, 6, 0.05, 6.1) are literals in the code. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/shadowmap.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/font.h"
#include "main/objput.h"
#include "dol/avdisp.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
/* clang-format on */

/* The spare matrix of the mathutil block (MathutilScratch.spare_mtx; g_mtxa + 0x60 on the console). */
static inline MtxPtr shadow_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* port (0.4.0, car_shadows_port_redraw): the records whose shadow texture is to be drawn again (bit i: record i of the
 * array at s_port_redraw_base), and how many were drawn again so (car_port_shadows_redrawn). Not in the original. */
static const CarShadow* s_port_redraw_base;
static u64 s_port_redraw_pending;
static u32 s_port_redrawn;

/* Allocates the texture object and the texture buffer of `count` shadow records and clears them. */
/* @orig main_rel 0x0005672C */
void car_shadows_init(CarShadow* shadows, s8 count) {
    s32 i;
    u32 buf_size;

    s_port_redraw_pending = 0; /* port: new records (car_shadows_port_redraw) */
    for (i = 0; i < count; i++) {
        buf_size = GXGetTexBufferSize(CAR_SHADOW_TEX_SIZE, CAR_SHADOW_TEX_SIZE, GX_TF_I4, GX_FALSE, 0);
        shadows->flags = 0;
        shadows->tex_view = 0;
        shadows->alpha = 0.0f;
        shadows->tex_obj = alloc_malloc(g_main_heap, sizeof(GXTexObj), "shadowmap.c", 103);
        shadows->tex_buf = alloc_malloc(g_main_heap, buf_size, "shadowmap.c", 104);
        shadows->model = NULL;
        shadows->car = NULL;
        GXInitTexObj(shadows->tex_obj, shadows->tex_buf, CAR_SHADOW_TEX_SIZE, CAR_SHADOW_TEX_SIZE, GX_TF_I4, GX_CLAMP,
                     GX_CLAMP, GX_FALSE);
        GXInitTexObjLOD(shadows->tex_obj, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
        shadows++;
    }
}

/* Frees what car_shadows_init allocated and clears the records. */
/* @orig main_rel 0x00056858 */
void car_shadows_free(CarShadow* shadows, s8 count) {
    u32 i;

    for (i = 0; i < (u32)count; i++) {
        alloc_free(g_main_heap, shadows->tex_obj, "shadowmap.c", 135);
        alloc_free(g_main_heap, shadows->tex_buf, "shadowmap.c", 136);
        memset(shadows, 0, sizeof(CarShadow));
        shadows++;
    }
}

/* port (0.4.0; shadowmap.h): the top views of the records are drawn again at the next CarShadowPreRend. The view in
 * tex_view is forgotten (car_shadow_prerender draws a top view only while tex_view does not have it; flags is
 * rewritten by car_shadow_calc every frame, so it is not the place). Not in the original. */
void car_shadows_port_redraw(CarShadow* shadows, s8 count) {
    s32 i;

    s_port_redraw_base = shadows;
    for (i = 0; i < count && i < 64; i++) {
        if (shadows[i].tex_view & CAR_SHADOW_VIEW_TOP) {
            shadows[i].tex_view &= ~CAR_SHADOW_VIEW_TOP;
            s_port_redraw_pending |= (u64)1 << i;
        }
    }
}

/* How many top-view shadow textures were drawn again after car_shadows_port_redraw since the program started
 * (main and settings_dev_command print it). */
u32 car_port_shadows_redrawn(void) { return s_port_redrawn; }

/* Ties the shadow record to its machine and its machine model. */
/* @orig main_rel 0x000568EC */
void car_shadow_bind(CarShadow* shadow, Car* car, SelMachineModel* model) {
    shadow->car = car;
    shadow->model = model;
}

/* "CarShadowPreRend" event: renders the machine's silhouette (material colour, no lighting) with an
 * orthographic 6 x 6 unit projection into the 128 x 128 corner of the frame buffer and copies it, box-filtered
 * to 64 x 64 intensities, into the shadow texture (the first copy clears the corner). The top view does not
 * change, so it is rendered only once; the view along Car.ground_up is rendered every frame. Viewport, scissor
 * and projection are restored afterwards. */
/* @orig main_rel 0x000568F8 */
void car_shadow_prerender(void* arg) {
    CarShadow* shadow = arg;
    Car* car;
    u32 along;
    f32 viewport[6];
    u32 scissor_left;
    u32 scissor_top;
    u32 scissor_wd;
    u32 scissor_ht;
    f32 projection[7];
    f32 abs_x;
    f32 abs_y;
    f32 abs_z;
    Vec up;
    Vec eye;
    Vec at;
    Mtx view;
    Mtx44 ortho;
    GXColor clear_color;
    GXColor mat_color;
    GXColor amb_color;
    SelMachineModel* model;
    s32 slot;

    car = shadow->car;
    along = shadow->flags & CAR_SHADOW_VIEW_ALONG;
    if (!along && (shadow->tex_view & CAR_SHADOW_VIEW_TOP)) {
        return;
    }
    shadow->tex_view &= ~(CAR_SHADOW_VIEW_TOP | CAR_SHADOW_VIEW_ALONG);
    if (along) {
        shadow->tex_view |= CAR_SHADOW_VIEW_ALONG;
    } else {
        shadow->tex_view |= CAR_SHADOW_VIEW_TOP;
    }
    if (!along && s_port_redraw_pending != 0 && shadow >= s_port_redraw_base && shadow - s_port_redraw_base < 64 &&
        (s_port_redraw_pending & ((u64)1 << (shadow - s_port_redraw_base)))) {
        /* port: a top view drawn again after car_shadows_port_redraw (counted for the tests) */
        s_port_redraw_pending &= ~((u64)1 << (shadow - s_port_redraw_base));
        s_port_redrawn++;
    }
    GXGetViewportv(viewport);
    GXGetScissor(&scissor_left, &scissor_top, &scissor_wd, &scissor_ht);
    GXGetProjectionv(projection);

    if (along) {
        /* up: minus the world axis least aligned with ground_up; the eye 3 units against ground_up */
        abs_x = (f32)fabs(car->ground_up.x);
        abs_y = (f32)fabs(car->ground_up.y);
        abs_z = (f32)fabs(car->ground_up.z);
        if (abs_x <= abs_y && abs_x <= abs_z) {
            up.x = 1.0f;
            up.y = 0.0f;
            up.z = 0.0f;
        } else if (abs_y <= abs_z && abs_y <= abs_x) {
            up.x = 0.0f;
            up.y = 1.0f;
            up.z = 0.0f;
        } else {
            up.x = 0.0f;
            up.y = 0.0f;
            up.z = 1.0f;
        }
        up.x = -up.x;
        up.y = -up.y;
        up.z = -up.z;
        eye.x = car->ground_up.x * -3.0f;
        eye.y = car->ground_up.y * -3.0f;
        eye.z = car->ground_up.z * -3.0f;
        at.x = 0.0f;
        at.y = 0.0f;
        at.z = 0.0f;
        mathutil_mtxA_from_lookat_up(&eye, &up, &at);
        mathutil_mtxA_to_mtx(view);
    } else {
        /* looking straight down from 20 units above the machine's origin */
        mathutil_mtxA_from_rotate_x_sin_cos(1.0f, 0.0f);
        mathutil_mtxA_translate_neg_xyz(0.0f, 20.0f, 0.0f);
        mathutil_mtxA_to_mtx(view);
    }

    GXPortPassBegin(GX_PORT_PASS_CAR_SHADOW); /* port: the shadow quality option's pass (gx.h; nothing at normal) */
    C_MTXOrtho(ortho, CAR_SHADOW_HALF_SIZE, -CAR_SHADOW_HALF_SIZE, -CAR_SHADOW_HALF_SIZE, CAR_SHADOW_HALF_SIZE, 0.0f,
               100.0f);
    gxutil_set_projection(ortho, GX_ORTHOGRAPHIC);
    GXSetViewport(0.0f, 0.0f, 128.0f, 128.0f, 0.0f, 1.0f);
    gxutil_set_scissor(0, 0, 2 * CAR_SHADOW_TEX_SIZE, 2 * CAR_SHADOW_TEX_SIZE);
    gxutil_set_tex_copy_src(0, 0, 2 * CAR_SHADOW_TEX_SIZE, 2 * CAR_SHADOW_TEX_SIZE);
    gxutil_set_tex_copy_dst(CAR_SHADOW_TEX_SIZE, CAR_SHADOW_TEX_SIZE, GX_TF_I4, GX_TRUE);
    clear_color.r = 0;
    clear_color.g = 0;
    clear_color.b = 0;
    clear_color.a = 0;
    gxutil_set_copy_clear(clear_color, 0x00FFFFFF);
    GXCopyTex(shadow->tex_buf, GX_TRUE);
    screen_apply_clear_color();

    if (along) {
        mathutil_mtxA_sq_from_mtx(car->body_mtx);
        mathutil_mtxA_mult_left(view);
    } else {
        mathutil_mtxA_from_mtx(view);
    }
    gxutil_load_mtxa();
    gxutil_set_num_chans(1);
    gxutil_set_num_tex_gens(0);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    mat_color.r = 0x00;
    mat_color.g = 0xFF;
    mat_color.b = 0x00;
    mat_color.a = 0xFF;
    gxutil_set_mat_color(mat_color);
    amb_color.r = 0;
    amb_color.g = 0;
    amb_color.b = 0;
    amb_color.a = 0;
    gxutil_set_amb_color(amb_color);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT0, GX_DF_CLAMP, GX_AF_SPOT);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_PASSCLR);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    avdisp_set_mesh_func(objput_material_none);
    /* the first loaded model slot of the machine except slot 5 */
    model = shadow->model;
    for (slot = 0; slot < 6; slot++) {
        if (slot != 5 && (model->gma_mask & (1 << slot))) {
            car_model_draw(model, (s8)slot, model, 0, (u8)model->color, 1.0f);
            break;
        }
    }
    avdisp_set_mesh_func(NULL);
    GXCopyTex(shadow->tex_buf, GX_TRUE);
    GXInvalidateTexAll();
    GXPortPassEnd(); /* port */

    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
    gxutil_set_scissor(scissor_left, scissor_top, scissor_wd, scissor_ht);
    gxutil_set_projectionv(projection);
}

/* out = a x b, each component as the original computes it: the first product rounded, the second one fused
 * (fnmsubs: a.y * b.z - a.z * b.y with one rounding of the subtraction). */
static inline void shadow_vec_cross(const Vec* a, const Vec* b, Vec* out) {
    out->x = ppc_fnmsubs(a->z, b->y, a->y * b->z);
    out->y = ppc_fnmsubs(a->x, b->z, a->z * b->x);
    out->z = ppc_fnmsubs(a->y, b->x, a->x * b->y);
}

/* "CarShadowCalc" event: the shadow is visible while the machine is above the ground (Car.ground_proximity > 0, or
 * always with CAR_FLAG_HELD) and a 6-unit sphere at it is on screen. Its matrix projects the machine's frame
 * (Car.body_mtx) along Car.ground_up onto the plane through Car.ground_point (top view), or puts an upright quad
 * frame at Car.ground_point (view along ground_up; unused: this function clears that bit first). Alpha: 0.05 x the
 * height, at most 1. */
/* @orig main_rel 0x00056D4C */
void car_shadow_calc(void* arg) {
    CarShadow* shadow = arg;
    Car* car;
    f32 height;
    f32 abs_x;
    f32 abs_y;
    f32 abs_z;
    f32 alpha;
    Vec axis;
    Vec dir;
    Vec side;
    Vec fwd;
    Vec normal;
    Vec zero;
    MathutilScratch* scratch;

    car = shadow->car;
    shadow->flags &= ~(CAR_SHADOW_VIEW_TOP | CAR_SHADOW_VIEW_ALONG);
    if (car->flags & CAR_FLAG_HELD) {
        height = 20.0f;
    } else {
        height = car->ground_proximity;
    }
    mathutil_mtxA_from_mtx(car->body_mtx);
    if (height <= 0.0f || camera_test_sphere(NULL, 6.0f) == 0) {
        shadow->flags &= ~CAR_SHADOW_VISIBLE;
        return;
    }
    shadow->flags |= CAR_SHADOW_VIEW_TOP;

    /* the world axis least aligned with ground_up */
    abs_x = (f32)fabs(car->ground_up.x);
    abs_y = (f32)fabs(car->ground_up.y);
    abs_z = (f32)fabs(car->ground_up.z);
    if (abs_x <= abs_y && abs_x <= abs_z) {
        axis.x = 1.0f;
        axis.y = 0.0f;
        axis.z = 0.0f;
    } else if (abs_y <= abs_z && abs_y <= abs_x) {
        axis.x = 0.0f;
        axis.y = 1.0f;
        axis.z = 0.0f;
    } else {
        axis.x = 0.0f;
        axis.y = 0.0f;
        axis.z = 1.0f;
    }

    if (shadow->flags & CAR_SHADOW_VIEW_ALONG) {
        /* an orthonormal frame (side, fwd, normal) with normal along ground_up, placed at ground_point */
        dir = car->ground_up;
        shadow_vec_cross(&axis, &dir, &side);
        shadow_vec_cross(&dir, &side, &fwd);
        shadow_vec_cross(&side, &fwd, &normal);
        mathutil_vec_normalize_len(&side);
        mathutil_vec_normalize_len(&fwd);
        mathutil_vec_normalize_len(&normal);
        shadow->mtx[0][0] = side.x;
        shadow->mtx[0][1] = fwd.x;
        shadow->mtx[0][2] = normal.x;
        shadow->mtx[0][3] = car->ground_point.x;
        shadow->mtx[1][0] = side.y;
        shadow->mtx[1][1] = fwd.y;
        shadow->mtx[1][2] = normal.y;
        shadow->mtx[1][3] = car->ground_point.y;
        shadow->mtx[2][0] = side.z;
        shadow->mtx[2][1] = fwd.z;
        shadow->mtx[2][2] = normal.z;
        shadow->mtx[2][3] = car->ground_point.z;
    } else {
        /* matrix A = R * scale(1, 1, 0) * R^-1 * machine frame, R = the frame (side, fwd, normal) with
         * normal = -ground_up: flattens the machine's frame along ground_up; its translation becomes ground_point */
        normal.x = -car->ground_up.x;
        normal.y = -car->ground_up.y;
        normal.z = -car->ground_up.z;
        shadow_vec_cross(&axis, &normal, &side);
        mathutil_vec_normalize_len(&side);
        shadow_vec_cross(&normal, &side, &fwd);
        mathutil_vec_normalize_len(&fwd);
        zero.x = 0.0f;
        zero.y = 0.0f;
        zero.z = 0.0f;
        g_mtxa[0][0] = side.x;
        g_mtxa[0][1] = fwd.x;
        g_mtxa[0][2] = normal.x;
        g_mtxa[0][3] = zero.x;
        g_mtxa[1][0] = side.y;
        g_mtxa[1][1] = fwd.y;
        g_mtxa[1][2] = normal.y;
        g_mtxa[1][3] = zero.y;
        g_mtxa[2][0] = side.z;
        g_mtxa[2][1] = fwd.z;
        g_mtxa[2][2] = normal.z;
        g_mtxa[2][3] = zero.z;
        mathutil_mtxA_push();
        mathutil_mtxA_rigid_invert();
        mathutil_mtxA_to_mtx(shadow_spare_mtx());
        mathutil_mtxA_pop();
        mathutil_mtxA_scale_xyz(1.0f, 1.0f, 0.0f);
        mathutil_mtxA_mult_right(shadow_spare_mtx());
        mathutil_mtxA_mult_right(car->body_mtx);
        scratch = mathutil_scratch();
        scratch->mtxa[0][3] = car->ground_point.x;
        scratch->mtxa[1][3] = car->ground_point.y;
        scratch->mtxa[2][3] = car->ground_point.z;
        mathutil_mtxA_to_mtx(shadow->mtx);
    }

    shadow->flags |= CAR_SHADOW_VISIBLE;
    alpha = 0.05f * height;
    if (alpha < 0.0f) {
        alpha = 0.0f;
    } else if (alpha > 1.0f) {
        alpha = 1.0f;
    }
    shadow->alpha = alpha;
    if (car->flags & CAR_FLAG_HELD) {
        shadow->alpha = 1.0f;
    }
}

/* Draw function of a CarShadowSprite: the quad (view space, identity position matrix) with the shadow
 * texture's intensity as alpha and the sprite colour (TEV register 0) as colour, alpha-tested (> 79), blended
 * with the destination alpha. */
/* @orig main_rel 0x000571E8 */
void car_shadow_sprite_draw(FontOrderNode* node) {
    CarShadowSprite* sprite = (CarShadowSprite*)node;

    gxutil_load_tex_obj(sprite->tex_obj, GX_TEXMAP0);
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    gxutil_set_num_chans(0);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevColor(GX_TEVREG0, sprite->color);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_enable_fog(FALSE);
    gxutil_set_cull_mode(GX_CULL_BACK);
    GXSetAlphaCompare(GX_GREATER, 79, GX_AOP_AND, GX_LEQUAL, 255);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_INVDSTALPHA, GX_BL_DSTALPHA, GX_LO_CLEAR);
    gxutil_set_z_mode(GX_TRUE, sprite->z_func, GX_FALSE);
    mathutil_mtxA_from_identity();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(sprite->corners[0].x, sprite->corners[0].y, sprite->corners[0].z);
    GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(sprite->corners[1].x, sprite->corners[1].y, sprite->corners[1].z);
    GXTexCoord2f32(1.0f, 0.0f);
    GXPosition3f32(sprite->corners[2].x, sprite->corners[2].y, sprite->corners[2].z);
    GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(sprite->corners[3].x, sprite->corners[3].y, sprite->corners[3].z);
    GXTexCoord2f32(0.0f, 1.0f);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
}

/* Queues the shadow quad of a machine (car_disp_event, colour black with the machine's alpha): only when
 * car_shadow_calc made it visible and the texture holds the view it wants and when its 3-unit sphere is in
 * the view frustum. Farther than 6.1 units from the eye the quad is moved 3 units towards the eye (scaled
 * about the eye) and depth-tested, nearer it is drawn over everything. */
/* @orig main_rel 0x0005745C */
void car_shadow_draw(CarShadow* shadow, const GXColor* color) {
    u32 views;
    CarShadowSprite* sprite;
    SpriteLcWork* lc;
    FontOrderNode* bucket;
    MathutilScratch* scratch;

    if (!(shadow->flags & CAR_SHADOW_VISIBLE)) {
        return;
    }
    views = shadow->flags & shadow->tex_view;
    if (!(views & CAR_SHADOW_VIEW_TOP) && !(views & CAR_SHADOW_VIEW_ALONG)) {
        return;
    }
    /* port: the console allocates 0x44 bytes (the native node holds 8-byte pointers) */
    sprite = sprite_work_alloc(sizeof(CarShadowSprite));
    if (sprite == NULL) {
        return;
    }
    mathutil_mtxA_from_mtxB();
    lc = (SpriteLcWork*)g_lc_work;
    lc->test_pos.x = shadow->mtx[0][3];
    lc->test_pos.y = shadow->mtx[1][3];
    lc->test_pos.z = shadow->mtx[2][3];
    if (view_frustum_test_sphere(&lc->test_pos, CAR_SHADOW_HALF_SIZE) == 0) {
        return;
    }
    mathutil_mtxA_mult_right(shadow->mtx);
    bucket = sprite_order_bucket_z(g_mtxa[2][3]);
    sprite->node.draw = car_shadow_sprite_draw;

    /* the quad's centre in view space; its distance in front of the eye */
    scratch = mathutil_scratch();
    lc->test_pos.x = scratch->mtxa[0][3];
    lc->test_pos.y = scratch->mtxa[1][3];
    lc->test_pos.z = scratch->mtxa[2][3];
    lc->test_pos.z = -lc->test_pos.z;
    if (lc->test_pos.z > 6.1) {
        mathutil_mtxA_to_mtx(shadow_spare_mtx());
        mathutil_mtxA_from_scale_s((lc->test_pos.z - CAR_SHADOW_HALF_SIZE) / lc->test_pos.z);
        mathutil_mtxA_mult_right(shadow_spare_mtx());
        sprite->z_func = GX_LEQUAL;
    } else {
        sprite->z_func = GX_ALWAYS;
    }

    if (shadow->flags & CAR_SHADOW_VIEW_ALONG) {
        mathutil_mtxA_tf_point_xyz(&sprite->corners[0], -CAR_SHADOW_HALF_SIZE, -CAR_SHADOW_HALF_SIZE, 0.0f);
        mathutil_mtxA_tf_point_xyz(&sprite->corners[1], CAR_SHADOW_HALF_SIZE, -CAR_SHADOW_HALF_SIZE, 0.0f);
        mathutil_mtxA_tf_point_xyz(&sprite->corners[2], CAR_SHADOW_HALF_SIZE, CAR_SHADOW_HALF_SIZE, 0.0f);
        mathutil_mtxA_tf_point_xyz(&sprite->corners[3], -CAR_SHADOW_HALF_SIZE, CAR_SHADOW_HALF_SIZE, 0.0f);
    } else {
        mathutil_mtxA_tf_point_xyz(&sprite->corners[0], -CAR_SHADOW_HALF_SIZE, 0.0f, -CAR_SHADOW_HALF_SIZE);
        mathutil_mtxA_tf_point_xyz(&sprite->corners[1], CAR_SHADOW_HALF_SIZE, 0.0f, -CAR_SHADOW_HALF_SIZE);
        mathutil_mtxA_tf_point_xyz(&sprite->corners[2], CAR_SHADOW_HALF_SIZE, 0.0f, CAR_SHADOW_HALF_SIZE);
        mathutil_mtxA_tf_point_xyz(&sprite->corners[3], -CAR_SHADOW_HALF_SIZE, 0.0f, CAR_SHADOW_HALF_SIZE);
    }
    sprite->tex_obj = shadow->tex_obj;
    sprite->color = *color;
    sprite->color.a = (u8)(s32)((f32)sprite->color.a * shadow->alpha);
    sprite_order_insert(bucket, sprite);
}
