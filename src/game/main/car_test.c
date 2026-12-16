/* car_test.c - the machine viewer debug mode (CAR TEST), the fog of the screens and the emblem drawing of the
 * machines (main.rel). See car_test.h. */
/* Subsystem document: docs/game/race.md */
/* clang-format off */
#include "game.h"
#include <float.h>
#include "main/car_test.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/avline.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/sel_static_disp.h"
#include "main/stcoli.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/lcmem.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
/* clang-format on */

/* ---- .data (0x1EEB0-0x1F1D7; the functions address it from 0x1EEB0) ---- */

/* 0x1EEF8: the names of the modes (CAR_TEST_MODE_*), shown at the top of the screen. */
static const char* s_car_test_mode_names[CAR_TEST_MODE_NUM] = {
    "CAR_TESTTOP", "CAR_SELECT", "CAR_CHECK", "LIGHT_CHG", "BGCOL_CHG", "ALL_DISP",
};

/* 0x1EF44: the buttons of each mode, shown under its name. */
static const char* s_car_test_mode_help[CAR_TEST_MODE_NUM] = {
    "(Menu:exit)", "(A:Check)\n(B:Top)", "(B:Select)", "(B:Top)", "(B:Top)", "(B:Top)",
};

/* s_car_machine_names (0x1F318): the short upper-case names of the machines, shown by the viewer. port: this
 * table and its strings (0x1F1D8-0x1F3BB) are the start of car.c's .data (car.c addresses its data from
 * 0x1F1D8), so the table is car.c's; only car_test.c uses it, and car.c (decompiled) does not define it, so it
 * is defined here. */
static const char* const s_car_machine_names[SEL_MACHINE_NUM] = {
    "RGAZE", "WCAT",  "GFOX",   "ITIGER", "FSTING",  "WGOOSE", "BFALCON", "DCLAW", "GSTAR", "LWY",   "MWOLF",
    "SPIRA", "DANC",  "AROBIN", "BFANG",  "SPHAN",   "GPAN",   "HSPEED",  "SANG",  "KMETE", "QMETE", "TNORI",
    "NTHUN", "WBOAR", "HHAWK",  "WWASP",  "MTY",     "MHURR",  "CBEAR",   "BBULL", "DARKS", "FATS",  "SCARP",
    "PINKS", "MGULL", "SRAT",   "SMOON",  "PRABBIT", "GTAXI",  "RROCK",   "RAINP",
};

/* ---- .bss ---- */

/* s_car_test (0x6D7E8; dtk's object is 8 bytes, the second word is not used): the viewer's state. */
static CarTestWork* s_car_test;
/* s_fog_frozen (0x6D7F0): non-zero: screen_fog_set keeps the applied fog (screen_fog_reset clears it; nothing
 * sets it). */
static s8 s_fog_frozen;
/* s_fog (0x6D7F4; dtk's object is 0x2C bytes, only this fog is used): the fog that is applied. */
static ScreenFog s_fog;

/* Colours of the viewer's text (font_print_set_color; .rodata 0x33B0 pool). */
static const GXColor s_car_test_red = {0xFF, 0x00, 0x00, 0x00};
static const GXColor s_car_test_white = {0xFF, 0xFF, 0xFF, 0x00};
static const GXColor s_car_test_gray = {0x7F, 0x7F, 0x7F, 0x00};

/* The distance of the light and its limit (sqrt(300)). */
#define CAR_TEST_LIGHT_DIST 17.320507f

/* A colour component after a change, at most 255 (the original clamps the u8 it has just stored, so this
 * never changes it). */
static inline u8 car_test_clamp_color(s32 value) { return (u8)((value > 0xFF) ? 0xFF : value); }

/* Sets up the CAR TEST viewer (a debug mode; nothing in the program calls it): its state, the background colour,
 * the lights and the part masks, a machine for every model; it starts in CAR_CHECK. */
/* @orig main_rel 0x0007BF9C */
void car_test_init(SelMachineModel* models, s8 heap_ok) {
    u32* part_masks;
    GXColor* bg_color;
    CarTestLight* lights;

    s_car_test = alloc_calloc(g_main_heap, sizeof(CarTestWork), "car_test.c", 51);
    bg_color = alloc_calloc(g_main_heap, sizeof(GXColor), "car_test.c", 52);
    lights = alloc_calloc(g_main_heap, CAR_TEST_LIGHT_NUM * sizeof(CarTestLight), "car_test.c", 53);
    part_masks = alloc_calloc(g_main_heap, SEL_MACHINE_NUM * sizeof(u32), "car_test.c", 54);
    /* Every part of every machine starts drawn. */
    lcmem_fill(part_masks, 0xFF, SEL_MACHINE_NUM * sizeof(u32));
    car_test_create_cars(models);
    car_test_init_lights(lights);
    s_car_test->models = models;
    s_car_test->menu_cursor = CAR_TEST_MODE_CHECK;
    s_car_test->mode = CAR_TEST_MODE_CHECK;
    s_car_test->slot = 0;
    s_car_test->part = car_model_get_part_count(&s_car_test->models[s_car_test->machine], s_car_test->slot);
    s_car_test->part_masks = part_masks;
    s_car_test->mode_names = s_car_test_mode_names;
    s_car_test->mode_help = s_car_test_mode_help;
    s_car_test->bg_color = bg_color;
    s_car_test->lights = lights;
    if (heap_ok == 0) {
        /* Heap failed: only a message is shown. */
        s_car_test->flags |= CAR_TEST_FLAG_NO_HEAP;
    }
    /* Enable the drop shadow for the text. */
    font_print_set_shadow_params(2, 2, 1.0f);
    font_print_set_shadow();
}

/* Gives every machine model a racer of its own (index and machine id = its number, energy 100). */
/* @orig main_rel 0x0007C13C */
void car_test_create_cars(SelMachineModel* models) {
    s32 i;

    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        models->car = alloc_calloc(g_main_heap, sizeof(Car), "car_test.c", 88);
        models->car->machine = i;
        models->car->index = i;
        models->car->energy = 100.0f;
        models++;
    }
}

/* Gives every light of the viewer a white colour (allocated), the distance CAR_TEST_LIGHT_DIST and the same
 * direction (car_test_init). */
/* @orig main_rel 0x0007C1E8 */
void car_test_init_lights(CarTestLight* lights) {
    s8 i;

    for (i = 0; i < CAR_TEST_LIGHT_NUM; i++) {
        lights->color = alloc_calloc(g_main_heap, sizeof(GXColor), "car_test.c", 104);
        memset(lights->color, 0xFF, sizeof(GXColor));
        lights->dist = CAR_TEST_LIGHT_DIST;
        lights->rot_y = (s16)0xE000;
        lights->rot_z = 0x2000;
        lights++;
    }
}

/* Draws a machine of the viewer (the one selected, or all of them in CAR_TEST_MODE_ALL): axis lines through
 * the origin, the pilot, then all its parts toggled on (CarTestWork.part_masks; models named "pos_..." are
 * position markers and skipped) and the body, or only the part selected; prints the time it took. */
/* @orig main_rel 0x0007C2A0 */
void car_test_draw_machine(SelMachineModel* model) {
    Vec x_axis[2];
    Vec y_axis[2];
    Vec z_axis[2];
    GXColor x_color = {0x00, 0xFF, 0x00, 0xFF};
    GXColor y_color = {0x00, 0xFF, 0x00, 0xFF};
    GXColor z_color = {0x00, 0xFF, 0x00, 0xFF};
    const GXColor* spec;
    s8 part_num;
    s16 i;
    s16 drawn;
    s16 usec;

    /* Skip the draw if the machines did not fit into the heap. */
    if (s_car_test->flags & CAR_TEST_FLAG_NO_HEAP) {
        return;
    }
    /* part_num is the model count of the slot; it is also the "all parts" selector. */
    part_num = (s8)model->gmas[s_car_test->slot].gma->model_count;
    /* Only draw the selected machine, unless the mode is CAR_TEST_MODE_ALL. */
    if (model->car->index != s_car_test->machine && s_car_test->mode != CAR_TEST_MODE_ALL) {
        return;
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtxB();
    /* The three axis lines, from -100 to 100, drawn with the view matrix. */
    mem_set_fast(x_axis, 0, sizeof(x_axis));
    mem_set_fast(y_axis, 0, sizeof(y_axis));
    mem_set_fast(z_axis, 0, sizeof(z_axis));
    x_axis[0].x = -100.0f;
    x_axis[1].x = 100.0f;
    y_axis[0].y = -100.0f;
    y_axis[1].y = 100.0f;
    z_axis[0].z = -100.0f;
    z_axis[1].z = 100.0f;
    avline_set_width(2);
    gxutil_load_mtxa();
    avline_draw_line(&x_axis[0], &x_axis[1], x_color);
    avline_draw_line(&y_axis[0], &y_axis[1], y_color);
    avline_draw_line(&z_axis[0], &z_axis[1], z_color);
    if (s_car_test->mode == CAR_TEST_MODE_ALL) {
        /* a grid of two columns, 6 apart */
        s8 index = (s8)model->car->index;

        model->car->pos.x = 3.0f - 6.0f * (f32)(index % 2);
        model->car->pos.z = -3.0f + 6.0f * (f32)(index / 2);
    }
    mathutil_mtxA_translate(&model->car->pos);
    /* In CAR_TEST_MODE_ALL the machine turns by one degree per frame. */
    if (s_car_test->mode == CAR_TEST_MODE_ALL) {
        mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360)));
    }
    /* The specular colour scale is the first light's colour; no textures with CAR_TEST_FLAG_NO_TEX. */
    spec = s_car_test->lights->color;
    avdisp_set_spec_color_scale(spec->r / 255.0f, spec->g / 255.0f, spec->b / 255.0f);
    avdisp_enable_textures((s_car_test->flags & CAR_TEST_FLAG_NO_TEX) == 0);
    /* The pilot, with the machine's matrix at its position. */
    mathutil_mtxA_push();
    mathutil_mtxA_from_translate(&model->car->pos);
    mathutil_mtxA_to_mtx(model->car->body_mtx);
    driver_update_machine(model);
    driver_draw_machine(model, 0);
    mathutil_mtxA_pop();
    model->model_slot = s_car_test->slot;
    perf_timer_start(3);
    /* Draw the toggled parts and the body, or only the selected part. */
    if (s_car_test->part == part_num) {
        drawn = 0;
        for (i = 0; i < part_num; i++) {
            if ((s_car_test->part_masks[s_car_test->machine] & (1u << i)) && i != 0) {
                if (drawn > model->fmi.part_num - 1) {
                    break;
                }
                /* Skip "pos_..." position markers. */
                if (strstr(model->gmas[s_car_test->slot].gma->models[i].name, "pos_") !=
                    model->gmas[s_car_test->slot].gma->models[i].name) {
                    if (model->gmas[s_car_test->slot].part_models[i] == NULL) {
                        drawn++;
                    } else {
                        mathutil_mtxA_push();
                        if (model->part_mtxs != NULL) {
                            car_model_pose_parts_rest(model, model);
                            mathutil_mtxA_peek();
                            mathutil_mtxA_mult_right(model->part_mtxs[drawn]);
                            gxutil_load_mtxa();
                            objput_draw_model_sorted(model->gmas[s_car_test->slot].part_models[i]);
                        }
                        mathutil_mtxA_pop();
                        drawn++;
                    }
                }
            }
        }
        gxutil_load_mtxa();
        car_model_draw_body(model, s_car_test->slot, 1.0f);
    } else {
        gxutil_load_mtxa();
        objput_draw_model_sorted(model->gmas[s_car_test->slot].part_models[s_car_test->part]);
    }
    /* Print the time the draw took. */
    usec = (s16)perf_timer_get_usec(3);
    print_locate_pixel(320, 400);
    print_printf("cpu:%d\n", usec);
    mathutil_mtxA_pop();
}

/* Pad 2 stick up: the bounding sphere and texture count of the model shown (all parts: the model names of
 * the slot's file and the first model of the file); pad 2 stick down: the textures of the machine's colour
 * variant. Shared by car_test_print's CAR_SELECT and CAR_CHECK screens (the same code twice there). */
static inline void car_test_print_model_info(CarTestWork* work) {
    if (g_pad_buttons[1].stick & PAD_STICK_UP) {
        Gma* gma = work->models[work->machine].gmas[work->slot].gma;
        s8 count = (s8)gma->model_count;

        print_locate(20, 10);
        if (s_car_test->part == count) {
            const u8* first;
            s8 i;

            count = (s8)gma->model_count;
            print_printf("nmodel    :%d\n", (s32)gma->model_count);
            for (i = 0; i < count; i++) {
                print_printf("%s\n", gma->models[i].name);
            }
            /* port: the original reads the GCMF header at the start of the model data (Gma.model_data, the first
             * model of the file) as a GmaModel; natively the model data stays big-endian, so its centre, radius
             * and texture count are read with read_be_* */
            first = gma->model_data;
            print_printf("center    :%2.2f %2.2f %2.2f\n", read_be_f32(first + 0x08), read_be_f32(first + 0x0C),
                         read_be_f32(first + 0x10));
            print_printf("radius    :%2.2f\n", read_be_f32(first + 0x14));
            print_printf("ntex      :%d\n", read_be_u16(first + 0x18));
        } else {
            GmaModel* part = work->models[work->machine].gmas[work->slot].part_models[work->part];

            print_printf("center    :%2.2f %2.2f %2.2f\n", part->center.x, part->center.y, part->center.z);
            print_printf("radius    :%2.2f\n", part->radius);
            print_printf("ntex      :%d\n", part->tex_count);
        }
    }
    if (g_pad_buttons[1].stick & PAD_STICK_DOWN) {
        SelMachineModel* model = &work->models[work->machine];
        Tpl* tpl = model->tex[model->color % 4];
        const TplDesc* desc = tpl_descs(tpl);
        s8 i;

        print_locate(20, 10);
        print_printf("ntex      :%d\n", (s32)tpl->count);
        for (i = 0; (u32)i < tpl->count; i++) {
            print_printf("tex[%2d] ", i);
            print_printf("%3dx%3d mip%d\n", tpl_desc_width(&desc[i]), tpl_desc_height(&desc[i]),
                         tpl_desc_max_lod(&desc[i]));
        }
    }
}

/* Prints the viewer's screen: the mode and its buttons, the mode's own text, the machine shown; with pad 2 Y
 * held instead the machine's textures and the first texture of every model slot. */
/* @orig main_rel 0x0007C7CC */
void car_test_print(CarTestWork* work) {
    s8 machine = work->machine;
    s8 i;

    /* If the machines did not fit in the heap, show only the error message. */
    if (work->flags & CAR_TEST_FLAG_NO_HEAP) {
        font_print_set_pos(160.0f, 100.0f);
        /* Shift-JIS: "the machine is too big, it went over the heap!" */
        font_printf(
            "\x82\xAD\x82\xE9\x82\xDC\x83\x54\x83\x43\x83\x59\x82\xAA\x82\xA8\x82\xA8\x82\xAB\x82\xB7\x82\xAC"
            "\x82\xC4\x83\x71\x81\x5B\x83\x76\n"
            "\x82\xB1\x82\xA6\x82\xBF\x82\xE1\x82\xA2\x82\xDC\x82\xB5\x82\xBD\x81\x49\n");
        return;
    }
    if (g_pad_buttons[1].held & PAD_BUTTON_Y) {
        SelMachineModel* model;

        print_locate(20, 3);
        print_printf("%s\n", s_car_machine_names[work->models[work->machine].machine]);
        model = &work->models[work->machine];
        car_debug_print_tpl(model->tex[model->color % 4]);
        for (i = 0; i < CAR_TEST_SLOT_NUM; i++) {
            if (i != work->slot && ((1 << i) & work->models[work->machine].gma_mask)) {
                car_debug_draw_model_tex(work->models[work->machine].gmas[i].part_models[0], work->tex[i],
                                         (s16)(i * 150 + 10), 300, 0xFFFFFFFF, 0.35f);
            }
        }
        car_debug_draw_model_tex(work->models[work->machine].gmas[work->slot].part_models[0], work->tex[work->slot],
                                 (s16)(work->slot * 150 + 10), 300, 0xFF000000, 0.5f);
        return;
    }
    /* The mode's name and its help line. */
    font_print_set_align(1);
    font_print_set_pos(320.0f, 30.0f);
    font_printf("%s\n", work->mode_names[work->mode]);
    font_print_set_align(0);
    font_print_set_scale(0.5f, 1.0f);
    font_printf("%s\n", work->mode_help[work->mode]);
    font_print_set_scale(1.0f, 1.0f);
    switch (s_car_test->mode) {
        /* CAR_TEST_MODE_TOP: the modes 1..4, the chosen one in red. */
        case CAR_TEST_MODE_TOP:
            font_print_set_align(0);
            font_print_set_pos(120.0f, 100.0f);
            for (i = 0; i < CAR_TEST_MODE_ALL; i++) {
                if (i != 0) {
                    if (work->menu_cursor == i) {
                        font_print_set_color(s_car_test_red);
                    } else {
                        font_print_set_color(s_car_test_white);
                    }
                    font_printf("%d %s\n", i, work->mode_names[i]);
                }
            }
            font_print_set_color(s_car_test_white);
            font_print_set_pos(120.0f, 300.0f);
            font_print_set_scale(0.5f, 1.0f);
            font_printf("[Z]:Reset Car Position\n");
            font_print_set_scale(1.0f, 1.0f);
            break;
        /* CAR_TEST_MODE_CHECK: the specular colour, the component being changed in red. */
        case CAR_TEST_MODE_CHECK:
            font_print_set_align(0);
            font_print_set_pos(10.0f, 200.0f);
            font_print_set_scale(0.5f, 1.0f);
            font_printf("[Spec]\n");
            font_printf("(Pad2 Didital)\n");
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 0) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "R", work->lights->color->r);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 1) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "G", work->lights->color->g);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 2) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "B", work->lights->color->b);
            font_print_set_color(s_car_test_white);
            /* The light's buttons and the model's information (car_test_print_model_info). */
            font_printf("\n[MoveLight]\n");
            font_printf("Pad2 C-STICK,L,R\n");
            font_print_set_scale(1.0f, 1.0f);
            car_test_print_model_info(work);
            break;
        /* CAR_TEST_MODE_LIGHT: the specular colour only. */
        case CAR_TEST_MODE_LIGHT:
            font_print_set_align(0);
            font_print_set_pos(10.0f, 200.0f);
            font_print_set_scale(0.5f, 1.0f);
            font_printf("[Spec]\n");
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 0) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "R", work->lights->color->r);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 1) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "G", work->lights->color->g);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 2) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "B", work->lights->color->b);
            font_print_set_color(s_car_test_white);
            font_print_set_scale(1.0f, 1.0f);
            break;
        /* CAR_TEST_MODE_SELECT: the models of the slot, the sizes and the slot's name. */
        case CAR_TEST_MODE_SELECT: {
            SelMachineModel* model = &work->models[work->machine];
            Gma* gma = model->gmas[work->slot].gma;
            Tpl* tpl = model->tex[model->color % 4];
            const char* lod_names[6] = {"CARLOD_HI",  "CARLOD_MHI",   "CARLOD_MLOW",
                                        "CARLOD_LOW", "CARLOD_CRASH", "CARLOD_NODISP"};
            u32 bit;

            font_print_set_align(0);
            font_print_set_pos(10.0f, 100.0f);
            font_print_set_scale(0.5f, 0.5f);
            if (work->part == (s32)gma->model_count) {
                font_print_set_color(s_car_test_red);
            }
            /* The heading is red while all parts are shown. */
            font_printf("[DISP OBEY FLAGS]\n");
            font_print_set_color(s_car_test_white);
            font_printf("-----------------\n");
            /* List the slot's models: gray for off or pos_ entries, red for the selected part. */
            for (i = 0; i < (s32)gma->model_count; i++) {
                bit = 1u << i;
                if (!(bit & work->part_masks[work->machine]) ||
                    strstr(gma->models[i].name, "pos_") == gma->models[i].name) {
                    font_print_set_color(s_car_test_gray);
                }
                if (i == work->part) {
                    font_print_set_color(s_car_test_red);
                }
                if (strstr(gma->models[i].name, "pos_") == gma->models[i].name) {
                    font_printf("PosData\n");
                    font_print_set_color(s_car_test_white);
                } else {
                    font_printf("%s[%s]\n", gma->models[i].name,
                                (bit & work->part_masks[work->machine]) ? "ON" : "OFF");
                    font_print_set_color(s_car_test_white);
                }
            }
            font_print_set_color(s_car_test_white);
            font_printf("\n\n\n(Y:Tggle)\n(X:All Tggle)\n");
            font_print_set_scale(1.0f, 1.0f);
            /* The texture buffer bytes of the machine's texture file (avdisp_get_tpl_size) and the vertex data size of
             * the slot's models (avdisp_get_gma_vtx_size). */
            font_print_set_pos(410.0f, 100.0f);
            font_print_set_scale(0.5f, 0.5f);
            font_printf("TexSize:%7d\n", avdisp_get_tpl_size(tpl));
            font_printf("VtxNum :%7d\n", avdisp_get_gma_vtx_size(gma));
            font_print_set_scale(1.0f, 1.0f);
            car_test_print_model_info(work);
            /* The model slot's name. */
            font_print_set_pos(450.0f, 350.0f);
            font_print_set_scale(0.5f, 1.0f);
            font_printf("(LOD:C-Stick)\n\n");
            font_printf("     %s\n", lod_names[work->slot]);
            font_print_set_scale(1.0f, 1.0f);
            break;
        }
        /* Background colour screen: red for the component being changed. */
        case CAR_TEST_MODE_BGCOL:
            font_print_set_align(0);
            font_print_set_pos(120.0f, 200.0f);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 0) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "R", work->bg_color->r);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 1) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "G", work->bg_color->g);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 2) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "B", work->bg_color->b);
            font_print_set_color(s_car_test_red);
            if (work->sub_cursor != 3) {
                font_print_set_color(s_car_test_white);
            }
            font_printf("%s:%3d\n", "A", work->bg_color->a);
            font_print_set_color(s_car_test_white);
            break;
        /* CAR_TEST_MODE_ALL prints nothing more. */
        case CAR_TEST_MODE_ALL:
            return;
    }
    /* The machine shown: its number, name and colour variant. */
    {
        /* the colour variants (SelMachineModel.color); "CAR" is skipped when printed */
        const char* color_names[8] = {"CARCV0", "CARCV1", "CARCV2", "CARCV3", "CARSV0", "CARSV1", "CARSV2", "CARSV3"};

        font_print_set_align(0);
        font_print_set_pos(120.0f, 420.0f);
        font_printf("%2d/%2d:[%s](%s)\n", machine, SEL_MACHINE_NUM - 1, s_car_machine_names[machine],
                    color_names[work->models[work->machine].color] + 3);
    }
}

/* Compares the racer of `model` with the machine shown and does nothing with the result (the original
 * computes the comparison and returns without a value; its body was probably compiled out). */
/* @orig main_rel 0x0007D694 */
void car_test_check_machine(SelMachineModel* model) {
    if (model->car->index == s_car_test->machine) {
        /* (nothing) */
    }
}

/* Adds `delta` to colour component `component` (0..3: r, g, b, a) of `color`. */
static inline void car_test_change_component(GXColor* color, s8 component, s8 delta) {
    switch (component) {
        case 0:
            color->r += delta;
            color->r = car_test_clamp_color(color->r);
            break;
        case 1:
            color->g += delta;
            color->g = car_test_clamp_color(color->g);
            break;
        case 2:
            color->b += delta;
            color->b = car_test_clamp_color(color->b);
            break;
        case 3:
            color->a += delta;
            color->a = car_test_clamp_color(color->a);
            break;
    }
}

/* The controls of the viewer (pad 1, some on pad 2). */
/* @orig main_rel 0x0007D6B8 */
void car_test_input(CarTestWork* work) {
    /* Skip input when the machine heap did not fit. */
    if (s_car_test->flags & CAR_TEST_FLAG_NO_HEAP) {
        return;
    }
    switch (work->mode) {
        /* CAR_TEST_MODE_TOP: up / down choose one of the modes 1..4, A enters it. */
        case CAR_TEST_MODE_TOP: {
            s8 dir = 0;

            if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_STICK_UP)) {
                dir = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_STICK_DOWN)) {
                dir++;
            }
            work->menu_cursor += dir;
            if (work->menu_cursor < CAR_TEST_MODE_SELECT) {
                work->menu_cursor = CAR_TEST_MODE_BGCOL;
            }
            if (work->menu_cursor > CAR_TEST_MODE_BGCOL) {
                work->menu_cursor = CAR_TEST_MODE_SELECT;
            }
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                work->mode = work->menu_cursor;
            }
            break;
        }
        case CAR_TEST_MODE_SELECT: {
            s8 dir_machine = 0;
            s8 dir_part = 0;
            s8 dir_tex = 0;
            s8 dir_slot;
            s8 count;

            /* Left / right: the machine. */
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT)) {
                dir_machine = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) {
                dir_machine++;
            }
            work->machine += dir_machine;
            if (work->machine < 0) {
                work->machine = SEL_MACHINE_NUM - 1;
            }
            if (work->machine > SEL_MACHINE_NUM - 1) {
                work->machine = 0;
            }
            count = (s8)work->models[work->machine].gmas[work->slot].gma->model_count;
            if (g_pad_buttons[1].held & PAD_BUTTON_Y) {
                /* pad 2 Y + stick up / down: the texture shown of the slot's first model */
                s8 tex_count;

                if (g_pad_buttons[1].stick_repeat & PAD_STICK_UP) {
                    dir_tex = -1;
                }
                if (g_pad_buttons[1].stick_repeat & PAD_STICK_DOWN) {
                    dir_tex++;
                }
                tex_count = (s8)work->models[work->machine].gmas[work->slot].part_models[0]->tex_count;
                if (dir_tex != 0) {
                    s32 tex = work->tex[work->slot] + dir_tex;

                    if (tex > tex_count - 1) {
                        tex = 0;
                    } else if (tex < 0) {
                        tex = tex_count - 1;
                    }
                    work->tex[work->slot] = tex;
                }
            }
            /* Up / down: the part; the entry after the last one is all parts. */
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_STICK_UP)) {
                dir_part = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_STICK_DOWN)) {
                dir_part++;
            }
            work->part += dir_part;
            if (work->part < 0) {
                work->part = count;
            }
            if (work->part > count) {
                work->part = 0;
            }
            /* A new machine starts with all parts and the first textures. */
            if (dir_machine != 0) {
                work->part = count;
                work->tex[0] = 0;
                work->tex[1] = 0;
                work->tex[2] = 0;
                work->tex[3] = 0;
                work->tex[4] = 0;
            }
            /* Y switches the part chosen on or off. */
            if (work->part != count && (g_pad_buttons[0].pressed & PAD_BUTTON_Y)) {
                work->part_masks[work->machine] ^= 1u << work->part;
            }
            /* X switches all parts off when bit 31 of the mask is set, else all on. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_X) {
                if (work->part_masks[work->machine] & 0x80000000u) {
                    memset(&work->part_masks[work->machine], 0, sizeof(u32));
                } else {
                    memset(&work->part_masks[work->machine], -1, sizeof(u32));
                }
            }
            /* A: to CAR_TEST_MODE_CHECK; B: back to the menu. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
                work->mode = CAR_TEST_MODE_CHECK;
            }
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                work->mode = CAR_TEST_MODE_TOP;
                work->sub_cursor = 0;
            }
            /* Pad 2 Z toggles texture-less drawing */
            if (g_pad_buttons[1].pressed & PAD_TRIGGER_Z) {
                work->flags ^= CAR_TEST_FLAG_NO_TEX;
            }
            /* the model slot: pad 2 Y + stick left / right, or the C stick */
            dir_slot = 0;
            if (g_pad_buttons[1].held & PAD_BUTTON_Y) {
                if (g_pad_buttons[1].stick_repeat & PAD_STICK_RIGHT) {
                    dir_slot = 1;
                } else if (g_pad_buttons[1].stick_repeat & PAD_STICK_LEFT) {
                    dir_slot = -1;
                }
            } else {
                u16 stick = g_pad_buttons[0].stick_repeat;

                if ((stick & PAD_SUBSTICK_DOWN) || (stick & PAD_SUBSTICK_RIGHT)) {
                    dir_slot = 1;
                } else if ((stick & PAD_SUBSTICK_UP) || (stick & PAD_SUBSTICK_LEFT)) {
                    dir_slot = -1;
                }
            }
            if (dir_slot != 0) {
                /* the next slot the machine has a model for */
                /* gma_mask bit n means slot n has a model */
                do {
                    s32 slot = work->slot + dir_slot;

                    work->slot = (slot > CAR_TEST_SLOT_NUM - 1) ? 0 : ((slot < 0) ? CAR_TEST_SLOT_NUM - 1 : slot);
                } while (!((1 << work->slot) & work->models[work->machine].gma_mask));
                work->part = car_model_get_part_count(&work->models[work->machine], work->slot);
            }
            break;
        }
        case CAR_TEST_MODE_CHECK: {
            /* B: back to CAR_TEST_MODE_SELECT. Pad 2: up / down choose the colour component, left / right change it, Z
             * switches the textures. */
            s8 dir_sub = 0;
            s8 delta = 0;

            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                work->mode = CAR_TEST_MODE_SELECT;
            }
            if (g_pad_buttons[1].repeat & PAD_BUTTON_UP) {
                dir_sub = -1;
            }
            if (g_pad_buttons[1].repeat & PAD_BUTTON_DOWN) {
                dir_sub++;
            }
            if (g_pad_buttons[1].repeat & PAD_BUTTON_LEFT) {
                delta = -1;
            }
            if (g_pad_buttons[1].repeat & PAD_BUTTON_RIGHT) {
                delta++;
            }
            work->sub_cursor += dir_sub;
            if (work->sub_cursor < 0) {
                work->sub_cursor = 2;
            }
            if (work->sub_cursor > 2) {
                work->sub_cursor = 0;
            }
            car_test_change_component(work->lights->color, work->sub_cursor, delta);
            if (g_pad_buttons[1].pressed & PAD_TRIGGER_Z) {
                work->flags ^= CAR_TEST_FLAG_NO_TEX;
            }
            break;
        }
        case CAR_TEST_MODE_LIGHT: {
            s8 dir_sub = 0;
            s8 delta = 0;

            /* CAR_TEST_MODE_LIGHT: B goes back to the menu. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                work->mode = CAR_TEST_MODE_TOP;
                work->sub_cursor = 0;
            }
            /* Either pad: up / down choose the colour component, left / right change it. */
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_STICK_UP) ||
                (g_pad_buttons[1].repeat & PAD_BUTTON_UP) || (g_pad_buttons[1].stick_repeat & PAD_STICK_UP)) {
                dir_sub = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_STICK_DOWN) ||
                (g_pad_buttons[1].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[1].stick_repeat & PAD_STICK_DOWN)) {
                dir_sub++;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT) ||
                (g_pad_buttons[1].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[1].stick_repeat & PAD_STICK_LEFT)) {
                delta = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT) ||
                (g_pad_buttons[1].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[1].stick_repeat & PAD_STICK_RIGHT)) {
                delta++;
            }
            work->sub_cursor += dir_sub;
            if (work->sub_cursor < 0) {
                work->sub_cursor = 2;
            }
            if (work->sub_cursor > 2) {
                work->sub_cursor = 0;
            }
            car_test_change_component(work->lights->color, work->sub_cursor, delta);
            break;
        }
        /* CAR_TEST_MODE_BGCOL: the same for the four components of the background colour, on pad 1. */
        case CAR_TEST_MODE_BGCOL: {
            s8 dir_sub = 0;
            s8 delta = 0;

            if ((g_pad_buttons[0].repeat & PAD_BUTTON_UP) || (g_pad_buttons[0].stick_repeat & PAD_STICK_UP)) {
                dir_sub = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_DOWN) || (g_pad_buttons[0].stick_repeat & PAD_STICK_DOWN)) {
                dir_sub++;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT)) {
                delta = -1;
            }
            if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) {
                delta++;
            }
            work->sub_cursor += dir_sub;
            if (work->sub_cursor < 0) {
                work->sub_cursor = 3;
            }
            if (work->sub_cursor > 3) {
                work->sub_cursor = 0;
            }
            car_test_change_component(work->bg_color, work->sub_cursor, delta);
            /* Y: all four components 0. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_Y) {
                lcmem_fill(work->bg_color, 0, sizeof(GXColor));
            }
            /* B: back to the menu. */
            if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
                work->mode = CAR_TEST_MODE_TOP;
                work->sub_cursor = 0;
            }
            break;
        }
    }
}

/* The light of the viewer: pad 2 C stick turns it, L / R move it nearer / further, B resets it; while it is
 * moved (or pad 2 A is held) it is drawn: a line from the origin, a model at its place and its two orbits.
 * Then it becomes the light of the machines (specular direction, GX light 0, ambient 0.6). */
/* @orig main_rel 0x0007E1DC */
void car_test_update_light(void) {
    Vec ring[21];
    GXLightObj light_obj;
    Vec pos;
    Vec origin;
    Vec radius;
    GXColor line_color;
    GXColor ring_color;
    u16 stick;
    s8 i;

    if (s_car_test->flags & CAR_TEST_FLAG_NO_HEAP) {
        return;
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_LEFT) {
        s_car_test->lights->rot_y += 0xB6;
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_RIGHT) {
        s_car_test->lights->rot_y = (s16)(s_car_test->lights->rot_y + 0x10000 - 0xB7);
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_UP) {
        s_car_test->lights->rot_z += 0xB6;
    }
    if (g_pad_buttons[1].stick & PAD_SUBSTICK_DOWN) {
        s_car_test->lights->rot_z = (s16)(s_car_test->lights->rot_z + 0x10000 - 0xB7);
    }
    if (g_pad_buttons[1].stick & PAD_TRIGGER_L_ANALOG) {
        s_car_test->lights->dist += 0.1f;
    }
    if (g_pad_buttons[1].stick & PAD_TRIGGER_R_ANALOG) {
        s_car_test->lights->dist -= 0.1f;
    }
    s_car_test->lights->rot_y = s_car_test->lights->rot_y % 0x10000;
    s_car_test->lights->rot_z = s_car_test->lights->rot_z % 0x10000;
    s_car_test->lights->dist = (s_car_test->lights->dist < 0.01f)                 ? 0.01f
                               : (s_car_test->lights->dist > CAR_TEST_LIGHT_DIST) ? CAR_TEST_LIGHT_DIST
                                                                                  : s_car_test->lights->dist;
    if (g_pad_buttons[1].pressed & PAD_BUTTON_B) {
        s_car_test->lights->dist = CAR_TEST_LIGHT_DIST;
        s_car_test->lights->rot_y = (s16)0xE000;
        s_car_test->lights->rot_z = 0x2000;
    }
    pos.x = s_car_test->lights->dist;
    pos.y = 0.0f;
    pos.z = 0.0f;
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_y(s_car_test->lights->rot_y);
    mathutil_mtxA_rotate_z(s_car_test->lights->rot_z);
    mathutil_mtxA_tf_point(&pos, &pos);
    stick = g_pad_buttons[1].stick;
    if ((stick & PAD_SUBSTICK_UP) || (stick & PAD_SUBSTICK_LEFT) || (stick & PAD_SUBSTICK_DOWN) ||
        (stick & PAD_SUBSTICK_RIGHT) || (stick & PAD_TRIGGER_L_ANALOG) || (stick & PAD_TRIGGER_R_ANALOG) ||
        (g_pad_buttons[1].held & PAD_BUTTON_A)) {
        origin.x = 0.0f;
        origin.y = 0.0f;
        origin.z = 0.0f;
        line_color.r = 0x00;
        line_color.g = 0xFF;
        line_color.b = 0x00;
        line_color.a = 0xFF;
        ring_color.r = 0xFF;
        ring_color.g = 0xFF;
        ring_color.b = 0xFF;
        ring_color.a = 0xFF;
        radius.x = s_car_test->lights->dist;
        radius.y = 0.0f;
        radius.z = 0.0f;
        mathutil_mtxA_from_mtxB();
        avline_set_width(6);
        avline_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
        avline_draw_line(&origin, &pos, line_color);
        mathutil_mtxA_translate(&pos);
        gxutil_load_mtxa();
        if (g_av_flags & AV_FLAG_EXT_MEM_IN_ARENA) {
            avdisp_draw_model(g_common_gma->models[4].model);
        }
        /* the orbit around y at the light's height */
        for (i = 0; i < 20; i++) {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((i * 360) / 20)));
            mathutil_mtxA_rotate_z(s_car_test->lights->rot_z);
            mathutil_mtxA_tf_point(&radius, &ring[i]);
        }
        memcpy(&ring[20], &ring[0], sizeof(Vec));
        mathutil_mtxA_from_mtxB();
        avline_draw_strip(21, ring, ring_color);
        /* the orbit around z in the light's direction */
        for (i = 0; i < 20; i++) {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_rotate_y(s_car_test->lights->rot_y);
            mathutil_mtxA_rotate_z((s16)(s32)(182.04445f * (f32)((i * 360) / 20)));
            mathutil_mtxA_tf_point(&radius, &ring[i]);
        }
        memcpy(&ring[20], &ring[0], sizeof(Vec));
        mathutil_mtxA_from_mtxB();
        avline_draw_strip(21, ring, ring_color);
    }
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&pos, &pos);
    light_add_spec(&pos);
    GXInitLightPos(&light_obj, pos.x, pos.y, pos.z);
    GXInitLightDir(&light_obj, pos.x, pos.y, pos.z);
    GXInitLightSpot(&light_obj, 0.0f, GX_SP_OFF);
    GXInitLightColor(&light_obj, *s_car_test->lights->color);
    GXInitLightDistAttn(&light_obj, 0.0f, 0.0f, GX_DA_OFF);
    light_add_obj(&light_obj, 1);
    light_create_set(1);
    avdisp_set_ambient(0.6f, 0.6f, 0.6f);
}

/* Frees the viewer: the racers of the machine models, the models, the colours and the state (not the light
 * array); resets the text shadow and the specular colour scale and switches the textures on. */
/* @orig main_rel 0x0007E7A4 */
void car_test_free(CarTestWork* work) {
    s8 i;

    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        alloc_free(g_main_heap, work->models[i].car, "car_test.c", 787);
    }
    car_models_free(work->models, SEL_MACHINE_NUM);
    for (i = 0; i < CAR_TEST_LIGHT_NUM; i++) {
        alloc_free(g_main_heap, work->lights[i].color, "car_test.c", 801);
    }
    alloc_free(g_main_heap, work->bg_color, "car_test.c", 804);
    alloc_free(g_main_heap, work->part_masks, "car_test.c", 805);
    alloc_free(g_main_heap, work, "car_test.c", 806);
    font_print_clear_shadow();
    avdisp_set_spec_color_scale(1.0f, 1.0f, 1.0f);
    avdisp_enable_textures(1);
}

/* The applied fog becomes the fog of screen 0 (no course: off) and is not frozen any more (screen_effect.c). */
/* @orig main_rel 0x0007E8F4 */
void screen_fog_reset(void) {
    s_fog_frozen = 0;
    /* With a course: the fog of screen 0 (on while enabled or still blending). */
    if (g_coli_course != NULL) {
        s_fog.enable = (g_screen_fog[0].enable != 0 || g_screen_fog[0].blend_frames < 32);
        s_fog.type = g_screen_fog[0].type;
        s_fog.start_z = g_screen_fog[0].start_z;
        s_fog.end_z = g_screen_fog[0].end_z;
        s_fog.r = g_screen_fog[0].r;
        s_fog.g = g_screen_fog[0].g;
        s_fog.b = g_screen_fog[0].b;
    } else {
        /* No course: the fog off. */
        s_fog.enable = 0;
        s_fog.type = GX_FOG_PERSP_EXP2;
        s_fog.start_z = 0.0f;
        s_fog.end_z = 100.0f;
        s_fog.r = 0;
        s_fog.g = 0;
        s_fog.b = 0;
    }
}

/* The applied fog becomes the fog of the current camera view (with a course, unless frozen) and goes to the
 * model renderer and GX (game.c's "FogMain" event, the winning and interview modules). */
/* @orig main_rel 0x0007E9C4 */
void screen_fog_set(void) {
    if (g_coli_course != NULL && s_fog_frozen == 0) {
        ScreenFog* fog = &g_screen_fog[camera_get_current_view()];

        s_fog.enable = (fog->enable != 0 || fog->blend_frames < 32);
        s_fog.type = fog->type;
        s_fog.start_z = fog->start_z;
        s_fog.end_z = fog->end_z;
        s_fog.r = fog->r;
        s_fog.g = fog->g;
        s_fog.b = fog->b;
    }
    objput_set_fog_enable(s_fog.enable);
    /* Type, range and colour only while the fog is on. */
    if (s_fog.enable) {
        objput_set_fog(s_fog.type, s_fog.start_z, s_fog.end_z);
        objput_set_fog_color(s_fog.r, s_fog.g, s_fog.b);
    }
    screen_fog_apply_gx();
}

/* Switches the fog of the model renderer off (game.c's "FogOff" event, the winning and interview modules). */
/* @orig main_rel 0x0007EAE8 */
void screen_fog_off(void) { objput_set_fog_enable(0); }

/* Programs the applied fog into GX, or switches the GX fog off (screen_fog_set). */
/* @orig main_rel 0x0007EB0C */
void screen_fog_apply_gx(void) {
    GXColor color;

    color.r = s_fog.r;
    color.g = s_fog.g;
    color.b = s_fog.b;
    color.a = 0; /* port: the original leaves the alpha byte unset (GX does not use the fog colour's alpha) */
    if (s_fog.enable) {
        gxutil_set_fog((GXFogType)s_fog.type, s_fog.start_z, s_fog.end_z);
        gxutil_set_fog_color(color);
        gxutil_enable_fog(1);
    } else {
        gxutil_enable_fog(0);
    }
}

/* ---- emblems ---- */

/* The spare matrix of the mathutil block (MathutilScratch.spare_mtx; g_mtxa + 0x60 on the console). */
static inline MtxPtr car_emblem_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* Scales matrix A towards the viewer so that an emblem drawn with it lies about `offset` in front of the
 * model it is on: by 1 + offset / z, z the depth of matrix A's origin in view space (the view looks down -z);
 * by 0 (nothing to see) at z = 0 or from z = 0.1 + offset on (the original compares in double). */
static inline void car_emblem_scale_to_view(f32 offset) {
    MtxPtr mtxa = mathutil_scratch()->mtxa;
    Vec pos;
    f32 scale;

    pos.x = mtxa[0][3];
    pos.y = mtxa[1][3];
    pos.z = mtxa[2][3];
    scale = 0.0f;
    if (fabsf(pos.z) >= FLT_EPSILON && pos.z < 0.1 + offset) {
        scale = 1.0f + offset / pos.z;
    }
    mathutil_mtxA_to_mtx(car_emblem_spare_mtx());
    mathutil_mtxA_from_scale_s(scale);
    mathutil_mtxA_mult_right(car_emblem_spare_mtx());
}

/* The position of part record `index` of the machine's .fmi file (SelMachineModel.fmi); the original copies the
 * 12 bytes with mem_copy_fast inline. */
static void car_emblem_fmi_part_pos(const SelMachineModel* model, s32 index, Vec* out) {
    mem_copy_fast(out, &model->fmi.parts[index].pos, sizeof(Vec));
}

/* Draws the body emblem of a machine (bg_cas.c), a little towards the viewer; `alpha` is not used. */
/* @orig main_rel 0x0007EB8C */
void car_emblem_draw_body(SelMachineModel* model, f32 alpha) {
    CarEmblemSet* sets = model->emblem_set;
    s8 slot = (s8)model->model_slot;
    GmaModel* emblem;

    (void)alpha;
    if (sets == NULL) {
        return;
    }
    /* Model 0 of the emblem file of the model slot; model 1 for CAR_MACHINE_EMBLEM_2 (Fire Stingray). */
    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        emblem = sets->models[slot].gma->models[0].model;
    } else if (model->machine == CAR_MACHINE_EMBLEM_2) {
        emblem = sets->models[slot].gma->models[1].model;
    } else {
        emblem = sets->models[slot].gma->models[0].model;
    }
    car_emblem_scale_to_view(0.05f);
    gxutil_load_mtxa();
    objput_draw_model(emblem);
}

/* Draws the emblem of part `part` of a machine (a parts machine's cockpit or booster, the Fire Stingray's part, a
 * Rainbow Phoenix wing; nothing for other machines) for the three functions below; flags: CAR_EMBLEM_DRAW_*. */
/* @orig main_rel 0x0007ECB8 */
void car_emblem_draw_part(SelMachineModel* model, s16 part, u32 flags) {
    CarEmblemSet* sets = model->emblem_set;
    GmaModel* emblem;
    Vec offset;

    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        /* a parts machine: emblem set `part` (cockpit 1, booster 2) */
        if (flags & CAR_EMBLEM_DRAW_OFFSET) {
            const Vec* part_pos = NULL;

            if (part == 1) {
                part_pos = sel_machine_disp_get_cockpit_pos(model->custom);
            } else if (part == 2) {
                part_pos = sel_machine_disp_get_booster_pos(model->custom);
            }
            /* port: guarded; for another part the original translates by the vector at address 0 (never
             * happens: the callers draw part 0 with car_emblem_draw_body) */
            if (part_pos != NULL) {
                mathutil_mtxA_translate(part_pos);
            }
        }
        car_emblem_scale_to_view(0.05f);
        gxutil_load_mtxa();
        gxutil_load_mtxa();
        objput_draw_model(sets[part].models[model->model_slot].gma->models[0].model);
    } else if (model->machine == CAR_MACHINE_EMBLEM_2) {
        /* Fire Stingray: the part (record 0 of the .fmi file) turns with Car.angular_momentum_y */
        if (flags & CAR_EMBLEM_DRAW_POSE) {
            car_emblem_fmi_part_pos(model, 0, &offset);
            mathutil_mtxA_translate(&offset);
            if (model->car != NULL) {
                f32 angle = -30.0f * model->car->angular_momentum_y * 0.00390625f;

                /* at most 30 degrees either way */
                angle = (angle < -30.0f) ? -30.0f : ((angle > 30.0f) ? 30.0f : angle);
                mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * angle));
            }
        } else if (flags & CAR_EMBLEM_DRAW_OFFSET) {
            car_emblem_fmi_part_pos(model, 0, &offset);
            mathutil_mtxA_translate(&offset);
        }
        car_emblem_scale_to_view(0.05f);
        gxutil_load_mtxa();
        gxutil_load_mtxa();
        objput_draw_model(sets->models[model->model_slot].gma->models[0].model);
    } else if (model->machine == CAR_MACHINE_RAINP) {
        /* Rainbow Phoenix: the wings (parts 1 and 2, .fmi records 0 and 1) open like car_pose_rainp */
        if (flags & (CAR_EMBLEM_DRAW_POSE | CAR_EMBLEM_DRAW_OFFSET)) {
            car_emblem_fmi_part_pos(model, part - 1, &offset);
            mathutil_mtxA_translate(&offset);
        }
        if (flags & CAR_EMBLEM_DRAW_POSE) {
            f32 open = 0.0f;
            Car* car = model->car;

            if (car != NULL) {
                if (car->flags & (CAR_FLAG_BOOSTING | CAR_FLAG_ACTION_Y)) {
                    f32 t = (180.0f / ((car->flags & (CAR_FLAG_DASH_BOOST | CAR_FLAG_DASH_START)) ? 44.0f : 89.0f)) *
                            car->boost_timer;

                    t = (t < 0.0f) ? 0.0f : ((t > 180.0f) ? 180.0f : t);
                    open = mathutil_sin((s16)(s32)(182.04445f * (s16)t));
                }
                /* up to 60 degrees, the two wings in opposite directions */
                if (part == 1) {
                    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (s16)(360.0f - open * 60.0f)));
                } else {
                    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (s16)(open * 60.0f)));
                }
            }
        }
        if (model->model_slot == 0) {
            /* model slot 0: the emblem model of the part */
            emblem = sets->models[0].gma->models[part].model;
            car_emblem_scale_to_view(0.03f);
            gxutil_load_mtxa();
        } else {
            /* other slots: the part model itself */
            emblem = model->gmas[model->model_slot].gma->models[part].model;
        }
        gxutil_load_mtxa();
        objput_draw_model(emblem);
    }
}

/* car_emblem_draw_part with CAR_EMBLEM_DRAW_POSE (bg_cas.c); `alpha` is not used. */
/* @orig main_rel 0x0007F1E8 */
void car_emblem_draw_part_posed(SelMachineModel* model, s16 part, f32 alpha) {
    (void)alpha;
    car_emblem_draw_part(model, part, CAR_EMBLEM_DRAW_POSE);
}

/* car_emblem_draw_part with CAR_EMBLEM_DRAW_OFFSET (bg_cas.c); `alpha` is not used. */
/* @orig main_rel 0x0007F20C */
void car_emblem_draw_part_offset(SelMachineModel* model, s16 part, f32 alpha) {
    (void)alpha;
    car_emblem_draw_part(model, part, CAR_EMBLEM_DRAW_OFFSET);
}

/* car_emblem_draw_part without a flag (bg_cas.c); `alpha` is not used. */
/* @orig main_rel 0x0007F230 */
void car_emblem_draw_part_in_place(SelMachineModel* model, s16 part, f32 alpha) {
    (void)alpha;
    car_emblem_draw_part(model, part, 0);
}
