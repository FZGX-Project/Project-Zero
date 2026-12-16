/* emb_memcard.c - the memory card load / save of a single emblem from the emblem editor (fze.customize.rel): the
 * toolkit's "Load Emblem" / "Save Emblem" tools open the memory card file browser on emblem files and run the
 * chosen action (save, load, erase) on the editor's image; see customize/emb_memcard.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "customize/emb_memcard.h"
#include "customize/emblem.h"
#include "dol/gxutil.h"
#include "dol/osalloc.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/font.h"
#include "main/memcard.h"
/* clang-format on */

/* The file name of the allocations (.data 0x1A30). */
#define EMB_MEMCARD_FILE "emb_memcard.c"

static void emb_memcard_state_wait(void);
static void emb_memcard_state_action_init(void);
static void emb_memcard_state_save_proc(void);
static void emb_memcard_state_load_proc(void);
static void emb_memcard_state_del_proc(void);
static void emb_memcard_state_finish(void);

/* ---- .data 0x1958-0x1A3F ------------------------------------------------------------------------------ */

/* 0x1958: the state functions, indexed by EMB_MEMCARD_*. */
static void (*const s_state_funcs[EMB_MEMCARD_STATE_NUM])(void) = {
    emb_memcard_state_wait,      emb_memcard_state_action_init, emb_memcard_state_save_proc,
    emb_memcard_state_load_proc, emb_memcard_state_del_proc,    emb_memcard_state_finish,
};
/* 0x19F8 (the strings at 0x1970-0x19F6): the names of the states (debug, not referenced by the code). */
const char* const g_emb_memcard_state_names[EMB_MEMCARD_STATE_NUM] = {
    "EMB_MEMCARD_WAIT",      "EMB_MEMCARD_ACTION_INIT", "EMB_MEMCARD_SAVE_PROC",
    "EMB_MEMCARD_LOAD_PROC", "EMB_MEMCARD_DEL_PROC",    "EMB_MEMCARD_FINISH",
};
/* 0x1A10: the image of s_images the operation works on (emblem_get_card_index). */
static s32 s_card_index = -1;
/* 0x1A14: the current state (EMB_MEMCARD_*, -1: none). */
static s32 s_state = EMB_MEMCARD_NONE;
/* 0x1A18: the state requested for the next update (-1: none). */
static s32 s_state_next = EMB_MEMCARD_NONE;

/* ---- .bss 0x7ED58-0x7EDBF ----------------------------------------------------------------------------- */

/* 0x7ED58: the file browser. */
static MemcardBrowser s_browser;
/* 0x7EDA0: the emblem images of the operation (g_emblem_card_images when it started). The .bss slot is 0x20 bytes;
 * only this first word is used. */
static u8** s_images;

/* ---- the operation (called by toolkit.c) ------------------------------------------------------------- */

/* Starts the save: the file browser on the emblem files of both slots, offering "save" and "erase". */
/* @orig customize 0x0000BD98 */
void emb_memcard_save_init(void) {
    memcard_lists_init();
    memcard_browser_init(&s_browser);
    s_browser.actions = MEMCARD_ACTION_SAVE | MEMCARD_ACTION_ERASE;
    s_browser.types |= 1 << MEMCARD_FILE_EMBLEM;
    s_state_next = EMB_MEMCARD_WAIT;
    s_card_index = emblem_get_card_index();
    s_images = g_emblem_card_images;
}

/* Starts the load: the file browser on the emblem files of both slots, offering "load" and "erase". */
/* @orig customize 0x0000BE10 */
void emb_memcard_load_init(void) {
    memcard_lists_init();
    memcard_browser_init(&s_browser);
    s_browser.actions = MEMCARD_ACTION_LOAD | MEMCARD_ACTION_ERASE;
    s_browser.types |= 1 << MEMCARD_FILE_EMBLEM;
    s_state_next = EMB_MEMCARD_WAIT;
    s_card_index = emblem_get_card_index();
    s_images = g_emblem_card_images;
}

/* Once per frame while the operation runs (not during a fade): enters the requested state and runs the current one.
 */
/* @orig customize 0x0000BE88 */
void emb_memcard_update(void) {
    if (fade_is_active() == 0) {
        if (s_state_next >= 0) {
            s_state = s_state_next;
            s_state_next = EMB_MEMCARD_NONE;
        }
        s_state_funcs[s_state]();
    }
}

/* Ends the operation: closes the file browser and frees its lists. */
/* @orig customize 0x0000BEF0 */
void emb_memcard_exit(void) {
    /* port: the console passes &s_browser in r3; memcard_browser_exit takes no argument */
    memcard_browser_exit();
    memcard_lists_free();
}

/* Drawn by the emblem editor while g_emb_memcard_visible is set: the queued sprites, the screen dimmed by a
 * translucent black quad, and the file browser unless a card action or the end of the operation is running. */
/* @orig customize 0x0000BF1C */
void emb_memcard_draw(void) {
    GXColor color = {0x00, 0x00, 0x00, 0xA0};

    if (g_emb_memcard_visible == 0) {
        return;
    }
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
    GXSetTevColor(GX_TEVREG0, color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(0.0f, 0.0f, -1.0f);
    GXPosition3f32(640.0f, 0.0f, -1.0f);
    GXPosition3f32(640.0f, 480.0f, -1.0f);
    GXPosition3f32(0.0f, 480.0f, -1.0f);
    if (!memcard_get_busy()) {
        switch (s_state) {
            case EMB_MEMCARD_SAVE_PROC:
            case EMB_MEMCARD_LOAD_PROC:
            case EMB_MEMCARD_FINISH:
                break;
            case EMB_MEMCARD_DEL_PROC:
                break;
            default:
                memcard_browser_draw(&s_browser);
                break;
        }
    }
}

/* ---- the states ------------------------------------------------------------------------------------- */

/* EMB_MEMCARD_WAIT: the file browser runs until the player chooses an action (-> EMB_MEMCARD_ACTION_INIT) or leaves
 * it (the operation has ended: g_emb_memcard_done). */
/* @orig customize 0x0000C128 */
static void emb_memcard_state_wait(void) {
    s8 result;

    g_emb_memcard_done = 0;
    result = (s8)memcard_browser_update(&s_browser);
    if (result == 0) {
        s_state_next = EMB_MEMCARD_ACTION_INIT;
    } else if (result == 1) {
        g_emb_memcard_done = 1;
    }
}

/* EMB_MEMCARD_ACTION_INIT: starts the chosen action; a save writes the image of the editor as an emblem file. */
/* @orig customize 0x0000C188 */
static void emb_memcard_state_action_init(void) {
    s8 action = s_browser.action;

    if (action == MEMCARD_ACTION_SAVE) {
        s_browser.data = s_images[s_card_index];
        s_browser.data_size = EMBLEM_IMAGE_BYTES;
        s_browser.type = MEMCARD_FILE_EMBLEM;
        s_state_next = EMB_MEMCARD_SAVE_PROC;
    } else if (action == MEMCARD_ACTION_LOAD) {
        s_state_next = EMB_MEMCARD_LOAD_PROC;
    } else if (action == MEMCARD_ACTION_ERASE) {
        s_state_next = EMB_MEMCARD_DEL_PROC;
    }
    memcard_browser_action_start(&s_browser);
}

/* EMB_MEMCARD_SAVE_PROC: waits for the save, reports a failure, then ends. */
/* @orig customize 0x0000C234 */
static void emb_memcard_state_save_proc(void) {
    if (!memcard_get_busy()) {
        if (!memcard_is_done()) {
            OSReport("result_code: %d\n", memcard_get_last_result());
        }
        s_state_next = EMB_MEMCARD_FINISH;
    }
}

/* EMB_MEMCARD_LOAD_PROC: copies the loaded emblem file into the editor's image, frees the copy the browser made of
 * it, then ends. */
/* @orig customize 0x0000C28C */
static void emb_memcard_state_load_proc(void) {
    mem_copy_fast(s_images[s_card_index], s_browser.data, s_browser.data_size);
    if (s_browser.data != NULL) {
        alloc_free(g_main_heap, s_browser.data, EMB_MEMCARD_FILE, 316);
        s_browser.data = NULL;
        s_browser.data_size = 0;
    }
    s_state_next = EMB_MEMCARD_FINISH;
}

/* EMB_MEMCARD_DEL_PROC: waits for the erase, ends the action, then back to the file browser. */
/* @orig customize 0x0000C328 */
static void emb_memcard_state_del_proc(void) {
    if (!memcard_get_busy()) {
        memcard_browser_action_end(&s_browser);
        if (s_browser.data != NULL) {
            alloc_free(g_main_heap, s_browser.data, EMB_MEMCARD_FILE, 340);
            s_browser.data = NULL;
            s_browser.data_size = 0;
        }
        s_state_next = EMB_MEMCARD_WAIT;
    }
}

/* EMB_MEMCARD_FINISH: closes the file browser; the operation has ended (g_emb_memcard_done). */
/* @orig customize 0x0000C3B4 */
static void emb_memcard_state_finish(void) {
    /* port: the console passes &s_browser in r3; memcard_browser_exit takes no argument */
    memcard_browser_exit();
    memcard_lists_free();
    g_emb_memcard_done = 1;
    s_state = EMB_MEMCARD_NONE;
    s_state_next = EMB_MEMCARD_NONE;
}
