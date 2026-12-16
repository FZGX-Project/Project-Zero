/* record.c - the sel module (fze.sel.rel, source file "record.c", the file name of its assert): the records of a
 * course (scene SMD_SEL_RECORD of sel.c). The record display itself is main.rel's (sel_static_disp.c,
 * ranking.c); this file picks the course, loads and frees the images, and runs the confirmation that erases a
 * course record (Y, then YES / NO). Entry points (sel/record.h): sel_rec_init, _update and _exit (sel.c's
 * sel_record_init / _update / _exit call them) and sel_rec_draw_confirm (the record scene's display task).
 * port: funcdb gives the first six functions (sel 0x25E1C .. 0x26550) to name_entry.c; they are
 * record.c's by the data layout (see sel/record.h and tools/decomp/unit_overrides.csv). The record
 * unit's own functions 0x26554 (erases the record and saves) and 0x266AC (draws the confirmation)
 * follow them in address order. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "sel/record.h"
#include "sel/sel.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/screen.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/background.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/font.h"
#include "main/memcard.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
#include "main/ranking.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sound effects (sound_se_play). */
#define SEL_REC_SE_DECIDE 0xA9011100u /* Y opened the confirmation, A decided */
#define SEL_REC_SE_CANCEL 0xA9011000u /* B closed the confirmation */
#define SEL_REC_SE_CURSOR 0xA9011300u /* YES / NO changed */

/* The course list (RaceSetup.cup) of the AX courses: its courses are shown only once unlocked. */
#define SEL_REC_CUP_AX 5
/* Courses of a course list (sel_cup_get_course index). */
#define SEL_REC_CUP_COURSES 6

/* The erase confirmation: its choices and the results of sel_rec_confirm_update. */
#define SEL_REC_CHOICE_YES 0
#define SEL_REC_CHOICE_NO 1
#define SEL_REC_CONFIRM_NONE 0
#define SEL_REC_CONFIRM_YES 1
#define SEL_REC_CONFIRM_NO 2

/* Entries of s_venue_ctgr. */
#define SEL_REC_VENUE_GROUP_NUM 14

/* The erase confirmation (sel_rec_draw_confirm): the screen is dimmed by a black quad of this alpha
 * (also while the memory card is busy), then a window with the question and YES / NO is drawn. */
#define SEL_REC_DIM_ALPHA 0xA0
#define SEL_REC_DIM_Z (-1.0f)
#define SEL_REC_SCREEN_W 640.0f
#define SEL_REC_SCREEN_H 480.0f
#define SEL_REC_WINDOW_SPRITE 2 /* FontSprite.id of the window frame (sprite_put_frame) */
#define SEL_REC_WINDOW_SPRITE_FLAGS 10
#define SEL_REC_WINDOW_X 320.0f
#define SEL_REC_WINDOW_Y 240.0f
#define SEL_REC_WINDOW_Z 0.1f
#define SEL_REC_WINDOW_W 400.0f
#define SEL_REC_WINDOW_H 200.0f
#define SEL_REC_QUESTION_Y 220.0f
#define SEL_REC_YES_NO_Y 0x118

/* The save header bytes sel_rec_erase_record writes after the save time: the sliders, the course
 * choice (cup, cup_course, course) and the players of g_race_setup. */
#define SEL_REC_HEADER_RACE_SETUP_SIZE 0x8A

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* The bitmap category with the course images of each venue group (g_bg_venue_group - 1; -1: none).
 * .rodata 0x1D70 (sel_rec_init) and 0x1D8C (sel_rec_exit): each function has its own copy of this
 * table as a local initializer, with the same values. */
static const s16 s_venue_ctgr[SEL_REC_VENUE_GROUP_NUM] = {
    0xB5, 0xB6, 0xAD, 0xB3, 0xB8, 0xB2, 0xB1, 0xAE, 0xB4, 0xB9, 0xB0, 0xAF, 0xB7, -1,
};

/* g_sel_rec_erase_msgs (.data 0x6A48 .. 0x6B43, table at 0x6B2C): the question of the erase
 * confirmation per g_language (drawn by 0x266AC). */
const char* const g_sel_rec_erase_msgs[6] = {
    "OK to erase this course record?",
    "GER OK to erase this course record?",
    "FRE OK to erase this course record?",
    "SPA OK to erase this course record?",
    "ITA OK to erase this course record?",
    /* "このコースのレコードを\nクリアしてもよろしいですか?" */
    "\x82\xB1\x82\xCC\x83\x52\x81\x5B\x83\x58\x82\xCC\x83\x8C\x83\x52\x81\x5B\x83\x68\x82\xF0"
    "\n"
    "\x83\x4E\x83\x8A\x83\x41\x82\xB5\x82\xC4\x82\xE0\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9"
    "?",
};

/* .data 0x6B44 .. 0x6B87: YES per g_language (table at 0x6B70; "はい" in Japanese). */
static const char* const s_yes_texts[6] = {
    "YES", "GER YES", "FRE YES", "SPA YES", "ITA YES", "\x82\xCD\x82\xA2",
};

/* .data 0x6B88 .. 0x6BCB: NO per g_language (table at 0x6BB4; "いいえ" in Japanese). */
static const char* const s_no_texts[6] = {
    "NO", "GER NO", "FRE NO", "SPA NO", "ITA NO", "\x82\xA2\x82\xA2\x82\xA6",
};

/* s_file_name (.data 0x6BD0): the file name of the assert in sel_rec_erase_record. */
static const char s_file_name[] = "record.c";

/* g_sel_rec_confirm (.bss 0x55CE1) */
u8 g_sel_rec_confirm;
/* g_sel_rec_confirm_choice (.bss 0x55CE2) */
u8 g_sel_rec_confirm_choice;

/* ---------------------------------------------------------------------------------------------- */
/* Functions                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* The bitmap category of the course images of `course`'s venue, -1 if none (the original repeats this
 * in sel_rec_init and sel_rec_exit, each with its own copy of the table). */
static inline s16 sel_rec_course_ctgr(s16 course) {
    s16 group = (s16)(g_bg_venue_group[g_course_venue[course]] - 1);

    if (group >= 0 && group <= SEL_REC_VENUE_GROUP_NUM - 1) {
        return s_venue_ctgr[group];
    }
    return -1;
}

/* Starts the record screen (sel_record_init): picks the first open course of the chosen course list
 * (g_race_setup.cup) as g_sel_record_course, starts the record list, loads the images and closes the erase
 * confirmation. */
/* @orig sel 0x00025E1C */
void sel_rec_init(void) {
    s32 i;
    s16 course;
    s16 ctgr;

    /* the first course of the list that is open (the AX courses: once unlocked) */
    for (i = 0; i < SEL_REC_CUP_COURSES; i++) {
        course = sel_cup_get_course(g_race_setup.cup, i);
        if (g_race_setup.cup == SEL_REC_CUP_AX) {
            if ((i == 5 && progress_is_ax_course_unlocked(0) == 0) ||
                (i != 5 && progress_is_ax_course_unlocked((u8)(i + 1)) == 0)) {
                course = -1;
            }
        }
        if (course != -1) {
            break;
        }
    }
    /* If no course is open, fall back to the first course of the list. */
    if (course != -1) {
        g_sel_record_course = (u8)course;
    } else {
        g_sel_record_course = (u8)sel_cup_get_course(g_race_setup.cup, 0);
    }

    /* Start the record list of that course and load the record screen's bitmap categories. */
    sel_ranking_set_rows(g_sel_result_screen);
    sel_ranking_records_init();
    ranking_init();
    ranking_load(g_sel_record_course);
    bitmap_load_ctgr(BITMAP_CTGR_PAS);
    bitmap_load_ctgr(BITMAP_CTGR_RES);
    bitmap_load_ctgr(BITMAP_CTGR_RESGC);
    /* The course images of every course of the list (locked AX courses too). */
    for (i = 0; i < SEL_REC_CUP_COURSES; i++) {
        course = sel_cup_get_course(g_race_setup.cup, i);
        if (course != -1) {
            ctgr = sel_rec_course_ctgr(course);
            if (ctgr != -1) {
                bitmap_load_ctgr(ctgr);
            }
        }
    }
    g_sel_rec_confirm = FALSE;
}

/* One frame of the record screen (sel_record_update, unless a cup's code shows the ranking password): Y opens
 * the erase confirmation; while it is shown it takes the controls, and YES erases the record and reloads the list.
 * Returns SEL_REC_CONFIRM_NONE, or the confirmation's result on the frame it closes. */
/* @orig sel 0x00026000 */
u8 sel_rec_update(void) {
    u8 result;

    /* Nothing while the memory card is busy. */
    if (memcard_get_busy() != 0) {
        return SEL_REC_CONFIRM_NONE;
    }
    /* If the erase confirmation is open, let it decide. */
    if (g_sel_rec_confirm) {
        result = sel_rec_confirm_update();
        if (result == SEL_REC_CONFIRM_YES) {
            sel_rec_erase_record();
            sel_ranking_records_reload(&g_sel_record_course);
        }
        if (result != SEL_REC_CONFIRM_NONE) {
            g_sel_rec_confirm = FALSE;
        }
        return result;
    }
    /* Y on controller port 0 opens the erase confirmation, with NO selected. */
    if (g_pad_buttons[0].pressed & PAD_BUTTON_Y) {
        sound_se_play(SEL_REC_SE_DECIDE);
        sel_rec_confirm_reset();
        g_sel_rec_confirm = TRUE;
    }
    /* The record list's controls (g_race_setup.main_port): left / right change the course, the list scrolls. */
    sel_ranking_records_update(&g_sel_record_course, g_race_setup.main_port);
    return SEL_REC_CONFIRM_NONE;
}

/* Ends the record screen (sel_record_exit): unloads the bitmap categories sel_rec_init loaded, in reverse
 * order, and ends the ranking and the record list. */
/* @orig sel 0x000260D4 */
void sel_rec_exit(void) {
    s32 i;
    s16 course;
    s16 ctgr;

    for (i = SEL_REC_CUP_COURSES - 1; i >= 0; i--) {
        course = sel_cup_get_course(g_race_setup.cup, i);
        if (course != -1) {
            ctgr = sel_rec_course_ctgr(course);
            if (ctgr != -1) {
                bitmap_unload_ctgr(ctgr);
            }
        }
    }
    bitmap_unload_ctgr(BITMAP_CTGR_RESGC);
    bitmap_unload_ctgr(BITMAP_CTGR_RES);
    bitmap_unload_ctgr(BITMAP_CTGR_PAS);
    ranking_exit();
    sel_ranking_records_exit();
}

/* Draws YES and NO of the erase confirmation at height y (from sel_rec_draw_confirm): the selected choice
 * white with a pulsing glow, the other grey; the texts follow g_language. */
/* @orig sel 0x000261E4 */
void sel_rec_draw_yes_no(s32 y, u8 choice) {
    GXColor pulse_a = {0xA0, 0x50, 0x50, 0x00};
    GXColor pulse_b = {0xA0, 0xA0, 0xA0, 0x00};
    GXColor pulse;
    GXColor color;
    GXColor shadow;

    pulse = color_pulse_now(&pulse_a, &pulse_b, 1.0f);
    font_print_reset();
    font_print_set_scale(0.75f, 0.75f);
    font_print_set_z(0.09f);
    font_print_set_align(9);
    font_print_add_flags(0x80000000);
    font_print_set_space_scale(0.5f);
    font_print_set_pos(288.0f, (f32)y);
    font_print_set_align(10);
    /* YES on the left, NO on the right. */
    if (choice == SEL_REC_CHOICE_YES) {
        font_glow_frame_begin();
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        font_print_set_color(color);
        font_printf("%s", s_yes_texts[g_language]);
        font_glow_frame_draw(pulse, 0.09f, 10.0f);
    } else {
        color = (GXColor){0x70, 0x70, 0x70, 0x00};
        font_print_set_color(color);
        shadow = (GXColor){0x00, 0x00, 0x00, 0x00};
        font_print_set_color_add(shadow);
        font_printf("%s", s_yes_texts[g_language]);
    }
    font_print_set_pos(352.0f, (f32)y);
    font_print_set_align(8);
    if (choice == SEL_REC_CHOICE_YES) {
        color = (GXColor){0x70, 0x70, 0x70, 0x00};
        font_print_set_color(color);
        shadow = (GXColor){0x00, 0x00, 0x00, 0x00};
        font_print_set_color_add(shadow);
        font_printf("%s", s_no_texts[g_language]);
    } else {
        font_glow_frame_begin();
        color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
        font_print_set_color(color);
        font_printf("%s", s_no_texts[g_language]);
        font_glow_frame_draw(pulse, 0.09f, 10.0f);
    }
}

/* Selects NO in the erase confirmation; sel_rec_update calls it when Y opens the confirmation. */
/* @orig sel 0x00026424 */
void sel_rec_confirm_reset(void) { g_sel_rec_confirm_choice = SEL_REC_CHOICE_NO; }

/* The controls of the erase confirmation, each frame it is shown (from sel_rec_update): left / right on
 * controller port 0 move between YES and NO, A decides, B cancels. Returns SEL_REC_CONFIRM_NONE while
 * undecided, SEL_REC_CONFIRM_YES, or SEL_REC_CONFIRM_NO (also for B). */
/* @orig sel 0x00026434 */
u8 sel_rec_confirm_update(void) {
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_LEFT)) {
        if (g_sel_rec_confirm_choice == SEL_REC_CHOICE_NO) {
            g_sel_rec_confirm_choice = SEL_REC_CHOICE_YES;
            sound_se_play(SEL_REC_SE_CURSOR);
        }
    }
    if ((g_pad_buttons[0].repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[0].stick_repeat & PAD_STICK_RIGHT)) {
        if (g_sel_rec_confirm_choice == SEL_REC_CHOICE_YES) {
            g_sel_rec_confirm_choice = SEL_REC_CHOICE_NO;
            sound_se_play(SEL_REC_SE_CURSOR);
        }
    }
    if (g_pad_buttons[0].pressed & PAD_BUTTON_A) {
        sound_se_play(SEL_REC_SE_DECIDE);
        if (g_sel_rec_confirm_choice == SEL_REC_CHOICE_YES) {
            return SEL_REC_CONFIRM_YES;
        }
        if (g_sel_rec_confirm_choice == SEL_REC_CHOICE_NO) {
            return SEL_REC_CONFIRM_NO;
        }
    }
    if (g_pad_buttons[0].pressed & PAD_BUTTON_B) {
        sound_se_play(SEL_REC_SE_CANCEL);
        return SEL_REC_CONFIRM_NO;
    }
    return SEL_REC_CONFIRM_NONE;
}

/* Erases the record of g_sel_record_course (YES in the erase confirmation, from sel_rec_update) and, with
 * a memory card in slot A, saves the game data again. */
/* @orig sel 0x00026554 */
void sel_rec_erase_record(void) {
    s16 index;
    s16 cup;
    MemcardRequest req;
    /* port: the comment buffer fills the rest of the original stack frame (0x30 .. 0x13C) */
    char comment[0x10C];
    u8* dst;

    sel_cup_find_course(g_sel_record_course, &cup, &index);
    /* The record gets its default entries again (built from the course's staff ghost time). */
    progress_init_record(cup, index, &g_game_progress.records[cup * SEL_REC_CUP_COURSES + index]);
    /* Save only when slot A has a card. */
    if (memcard_has_card(0) != 0) {
        progress_store_to_save();
        /* after the save time: the parts of g_race_setup the menus restore after a reset.
         * port: written in host byte order (the save data is the port's own format) */
        dst = (u8*)g_save_header + sizeof(u32);
        mem_copy_fast(dst, g_race_setup.slider, sizeof(g_race_setup.slider));
        dst += sizeof(g_race_setup.slider);
        mem_copy_fast(dst, &g_race_setup.cup, 3 * sizeof(s16)); /* cup, cup_course, course */
        dst += 3 * sizeof(s16);
        mem_copy_fast(dst, g_race_setup.players, sizeof(g_race_setup.players));
        dst += sizeof(g_race_setup.players);
        if ((u32)(dst - ((u8*)g_save_header + sizeof(u32))) != SEL_REC_HEADER_RACE_SETUP_SIZE) {
            GAME_PANIC_AT(s_file_name, 0x184, "OKASII by tokieda\n");
        }
        memcard_make_comment(1, comment);
        memset(&req, 0, sizeof(req));
        req.type = MEMCARD_FILE_GAME;
        req.flags = MEMCARD_FILE_FLAG_AUTO;
        req.data = &g_save_data;
        req.file_name = comment;
        /* Request the save to slot A; the record screen waits while the memory card is busy. */
        memcard_request(MEMMODE_SAVE, 0, &req);
    }
}

/* The erase confirmation, drawn by the record screen's display function (sel_record_disp): dims the screen
 * while the memory card is busy or the confirmation is shown, and while it is shown draws the window, the
 * question (per g_language) and YES / NO. */
/* @orig sel 0x000266AC */
void sel_rec_draw_confirm(void) {
    const char* msg;
    FontSprite sprite;
    GXColor dim = {0x00, 0x00, 0x00, SEL_REC_DIM_ALPHA};

    if (memcard_get_busy() != 0 || g_sel_rec_confirm) {
        /* dim the screen */
        sprite_queue_draw();
        gxutil_set_z_mode(GX_FALSE, GX_ALWAYS, GX_FALSE);
        gxutil_set_num_chans(1);
        gxutil_set_num_tex_gens(0);
        gxutil_set_num_tev_stages(1);
        gxutil_set_tev_direct(GX_TEVSTAGE0);
        gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_CLAMP, GX_AF_NONE);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
        gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
        gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
        gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
        gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        gxutil_set_cull_mode(GX_CULL_BACK);
        gxutil_set_vtx_desc_direct(1 << GX_VA_POS);
        GXSetTevColor(GX_TEVREG0, dim);
        GXBegin(GX_QUADS, GX_VTXFMT7, 4);
        GXPosition3f32(0.0f, 0.0f, SEL_REC_DIM_Z);
        GXPosition3f32(SEL_REC_SCREEN_W, 0.0f, SEL_REC_DIM_Z);
        GXPosition3f32(SEL_REC_SCREEN_W, SEL_REC_SCREEN_H, SEL_REC_DIM_Z);
        GXPosition3f32(0.0f, SEL_REC_SCREEN_H, SEL_REC_DIM_Z);
    }
    if (g_sel_rec_confirm) {
        /* the window */
        sprite = g_font_sprite_default;
        sprite.id = SEL_REC_WINDOW_SPRITE;
        sprite.x = SEL_REC_WINDOW_X;
        sprite.y = SEL_REC_WINDOW_Y;
        sprite.z = SEL_REC_WINDOW_Z;
        sprite.flags = SEL_REC_WINDOW_SPRITE_FLAGS;
        sprite_put_frame(&sprite, SEL_REC_WINDOW_W, SEL_REC_WINDOW_H, 13.0f, 26.0f);
        /* the question */
        msg = g_sel_rec_erase_msgs[g_language];
        font_set_proportional(1);
        font_set_spacing(1.5f);
        font_print_reset();
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_z(0.09f);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_align(9);
        font_print_set_pos(SEL_REC_WINDOW_X, SEL_REC_QUESTION_Y);
        font_print_set_gap(-1.0f, 8.0f);
        font_print(msg);
        font_set_proportional(0);
        font_set_spacing(0.0f);
        /* YES / NO */
        sel_rec_draw_yes_no(SEL_REC_YES_NO_Y, g_sel_rec_confirm_choice);
    }
}
