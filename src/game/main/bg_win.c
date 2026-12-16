/* bg_win.c - background 20 (models bg/bg_win_gx, entry 20 of background.c's function table): the stage
 * of the winning ceremony and of the interview module (see bg_win.h).
 *
 * The file starts at main_rel 0x15B428 (bg_win_load, right after the record codes of ranking.c's last
 * part); its .rodata starts with s_bg_win_points_init (the cleared BgWinPoints of bg_win_init) and its
 * file name string "bg_win.c" is lbl_1_data_4C930. */
/* Subsystem document: docs/game/courses.md */
/* clang-format off */
#include "game.h"
#include "main/bg_win.h"
#include "main/background.h"
#include "main/stcoli.h"
#include "dol/avload.h"
#include "dol/util.h"
#include "dol/mathutil_ext.h"
#include "main/_prolog.h"
#include "main/game_c.h"
#include "main/camera.h"
#include "main/font.h"
#include "main/sound.h"
#include "main/bitmap.h"
#include "main/enemy_ctrl.h"
#include "main/sel_static_disp.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "main/car.h"
#include "main/ranking.h"
#include "main/archive.h"
#include "main/ax_data.h"
#include "main/spline.h"
#include "main/ghost.h"
/* clang-format on */

/* ColiObject.flags: the object is left out of the normal object drawing. */
#define BG_WIN_OBJ_HIDDEN 0x80000000u

/* s_bg_win_points_init */
static const BgWinPoints s_bg_win_points_init = {
    {0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f},
    {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
};

/* BgFuncs.load (nothing to do). */
/* @orig main_rel 0x0015B428 */
void bg_win_load(void) {}

/* BgFuncs.init: clears the positions and object lists, then registers the scene objects (background.c
 * calls bg_win_object_func for them). */
/* @orig main_rel 0x0015B42C */
void bg_win_init(void) {
    BgWinWork* work = g_bg_work.work;

    work->points = s_bg_win_points_init;
    work->ceremony_count = 0;
    work->city_count = 0;
    work->spot_count = 0;
    bg_init_objects();
    work->unk_00 = -1;
}

/* BgFuncs.pre_update (nothing to do). */
/* @orig main_rel 0x0015B4F8 */
void bg_win_pre_update(void) {}

/* BgFuncs.update */
/* @orig main_rel 0x0015B4FC */
void bg_win_update(void) { bg_objects_animate_all(); }

/* BgFuncs.free (nothing to do). */
/* @orig main_rel 0x0015B51C */
void bg_win_free(void) {}

/* BgFuncs.draw */
/* @orig main_rel 0x0015B520 */
void bg_win_draw(void) { bg_draw_objects_default(); }

/* BgFuncs.unused_18, which nothing calls (empty). */
/* @orig main_rel 0x0015B540 */
void bg_win_unused_hook(void) {}

/* Hides every scene object of the course (winning module). */
/* @orig main_rel 0x0015B544 */
void bg_win_hide_all_objects(void) {
    ColiObject* obj = g_coli_course->objects;
    s16 i;

    for (i = 0; i < g_coli_course->object_count; i++) {
        obj->flags |= BG_WIN_OBJ_HIDDEN;
        obj++;
    }
}

/* Shows the Mute City scenery objects (winning module). */
/* @orig main_rel 0x0015B588 */
void bg_win_show_city(void) {
    BgWinWork* work = g_bg_work.work;
    s16 i;

    for (i = 0; i < work->city_count; i++) {
        work->city[i]->flags &= ~BG_WIN_OBJ_HIDDEN;
    }
}

/* Shows the award ceremony objects (winning module). */
/* @orig main_rel 0x0015B5CC */
void bg_win_show_ceremony(void) {
    BgWinWork* work = g_bg_work.work;
    s16 i;

    for (i = 0; i < work->ceremony_count; i++) {
        work->ceremony[i]->flags &= ~BG_WIN_OBJ_HIDDEN;
    }
}

/* Hides the award ceremony objects (winning module). */
/* @orig main_rel 0x0015B610 */
void bg_win_hide_ceremony(void) {
    BgWinWork* work = g_bg_work.work;
    s16 i;

    for (i = 0; i < work->ceremony_count; i++) {
        work->ceremony[i]->flags |= BG_WIN_OBJ_HIDDEN;
    }
}

/* Hides the spot lights of the award ceremony (winning and interview modules). */
/* @orig main_rel 0x0015B654 */
void bg_win_hide_spots(void) {
    BgWinWork* work = g_bg_work.work;
    s16 i;

    for (i = 0; i < work->spot_count; i++) {
        work->spots[i]->flags |= BG_WIN_OBJ_HIDDEN;
    }
}

/* BgFuncs.model_func: keeps the models of the five "FTV_*" patterns (item: GmaModelEntry*). */
/* @orig main_rel 0x0015B698 */
s32 bg_win_model_func(s32 index, void* item) {
    BgWinWork* work = g_bg_work.work;
    GmaModelEntry* entry = item;

    switch (index) {
        case 0:
            work->models[BG_WIN_MODEL_LOGO] = entry->model;
            break;
        case 1:
            work->models[BG_WIN_MODEL_RING] = entry->model;
            break;
        case 2:
            work->models[BG_WIN_MODEL_RING_F] = entry->model;
            break;
        case 3:
            work->models[BG_WIN_MODEL_EARTH] = entry->model;
            break;
        case 4:
            work->models[BG_WIN_MODEL_RING_T] = entry->model;
            break;
    }
    return 1;
}

/* Adds an object to the ceremony list (kept only while the list has room; the count goes on, see
 * the check of bg_win_object_func). */
#define BG_WIN_ADD_CEREMONY(work, obj)                        \
    do {                                                      \
        if ((work)->ceremony_count < BG_WIN_CEREMONY_MAX) {   \
            (work)->ceremony[(work)->ceremony_count] = (obj); \
        }                                                     \
        (work)->ceremony_count++;                             \
    } while (0)

/* BgFuncs.object_func: registers the scene objects (item: ColiObject*; index: the entry of
 * background.c's s_bg_win_object_names the object's name matched). The podium places keep their
 * positions in BgWinPoints and lose their transform (their mtx is cleared). */
/* @orig main_rel 0x0015B70C */
s32 bg_win_object_func(s32 index, void* item) {
    BgWinWork* work = g_bg_work.work;
    ColiObject* obj = item;

    switch (index) {
        case 0: /* "CARDISP" */
            work->points.car_disp = obj->pos;
            break;
        case 1: /* "GALDISP" */
            work->points.gal_disp = obj->pos;
            break;
        case 2: /* "WINNER01" */
            obj->mtx = NULL;
            work->points.winner[0] = obj->pos;
            work->winner_obj[0] = obj;
            BG_WIN_ADD_CEREMONY(work, obj);
            break;
        case 3: /* "WINNER02" */
            obj->mtx = NULL;
            work->points.winner[1] = obj->pos;
            work->winner_obj[1] = obj;
            BG_WIN_ADD_CEREMONY(work, obj);
            break;
        case 4: /* "WINNER03" */
            obj->mtx = NULL;
            work->points.winner[2] = obj->pos;
            work->winner_obj[2] = obj;
            BG_WIN_ADD_CEREMONY(work, obj);
            break;
        case 5: /* "WINNER04" */
            obj->mtx = NULL;
            work->winner_obj[3] = obj;
            BG_WIN_ADD_CEREMONY(work, obj);
            break;
        case 6: /* "HYOUSYOUSPOT" */
            if (work->spot_count < BG_WIN_SPOT_MAX) {
                work->spots[work->spot_count] = obj;
            }
            work->spot_count++;
            /* fall through: the spot lights are ceremony objects as well */
        case 7: /* "HYOUSYOU" */
            BG_WIN_ADD_CEREMONY(work, obj);
            break;
        case 8:  /* "MUT_GROUND" */
        case 9:  /* "MUT_STARS" */
        case 10: /* "MUT_CITY_LIGHTS" */
            if (work->city_count < BG_WIN_CITY_MAX) {
                work->city[work->city_count] = obj;
            }
            work->city_count++;
            break;
    }
    if (work->city_count >= BG_WIN_CITY_MAX) {
        GAME_PANIC_AT("bg_win.c", 355, "win gr over");
    }
    if (work->ceremony_count >= BG_WIN_CEREMONY_MAX) {
        GAME_PANIC_AT("bg_win.c", 356, "win bg over");
    }
    return 1;
}

/* ------------------------------------------------------------------------------------------------
 * The message catalog (GNU gettext MO file "<lang>.gmo")
 * --------------------------------------------------------------------------------------------- */

/* The header of an MO file. */
typedef struct LangCatalog {
    /* 0x00 */ u32 magic;        /* 0x950412DE (not converted) */
    /* 0x04 */ u32 revision;     /* (not converted) */
    /* 0x08 */ u32 count;        /* strings */
    /* 0x0C */ u32 orig_offset;  /* LangCatalogString[count]: the original texts, sorted */
    /* 0x10 */ u32 trans_offset; /* LangCatalogString[count]: their translations */
    /* 0x14 */ u32 hash_size;    /* (converted, not used) */
    /* 0x18 */ u32 hash_offset;  /* (converted, not used) */
} LangCatalog;                   /* size = 0x1C */

/* A string of the catalog: offset from the start of the file, length without the terminating 0. */
typedef struct LangCatalogString {
    /* 0x0 */ u32 length;
    /* 0x4 */ u32 offset;
} LangCatalogString; /* size = 0x8 */

/* The catalog of the language loaded (main_load_lang_data), NULL if there is none. */
static LangCatalog* s_lang_catalog;

/* A little endian word of the file in the CPU's byte order.
 * port: the console converts the words with lwbrx (to big endian); this does the same for any CPU. */
static inline u32 lang_le32(const u32* p) {
    const u8* b = (const u8*)p;
    return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
}

/* Keeps the catalog and converts its header and string tables to the CPU's byte order (in place, once). */
/* @orig main_rel 0x0015B970 */
void lang_set_catalog(void* data) {
    LangCatalog* catalog = data;
    LangCatalogString* orig;
    LangCatalogString* trans;
    u32 i;

    s_lang_catalog = catalog;
    if (catalog == NULL) {
        return;
    }
    catalog->count = lang_le32(&catalog->count);
    catalog->orig_offset = lang_le32(&catalog->orig_offset);
    catalog->trans_offset = lang_le32(&catalog->trans_offset);
    catalog->hash_size = lang_le32(&catalog->hash_size);
    catalog->hash_offset = lang_le32(&catalog->hash_offset);
    for (i = 0; i < catalog->count; i++) {
        orig = (LangCatalogString*)((u8*)catalog + catalog->orig_offset) + i;
        trans = (LangCatalogString*)((u8*)catalog + catalog->trans_offset) + i;
        orig->offset = lang_le32(&orig->offset);
        orig->length = lang_le32(&orig->length);
        trans->offset = lang_le32(&trans->offset);
        trans->length = lang_le32(&trans->length);
    }
}

/* The translation of a text (gettext): the text itself if there is no catalog or no translation. */
/* @orig main_rel 0x0015BA78 */
const char* lang_gettext(const char* text) {
    LangCatalog* catalog = s_lang_catalog;
    const LangCatalogString* orig;
    const LangCatalogString* trans;
    u32 length;
    u32 i;

    if (catalog == NULL) {
        return text;
    }
    length = (u32)strlen(text);
    for (i = 0; i < catalog->count; i++) {
        orig = (const LangCatalogString*)((const u8*)catalog + catalog->orig_offset) + i;
        if (length == orig->length && str_equal((const char*)catalog + orig->offset, text)) {
            trans = (const LangCatalogString*)((const u8*)catalog + catalog->trans_offset) + i;
            return (const char*)catalog + trans->offset;
        }
    }
    return text;
}

/* ------------------------------------------------------------------------------------------------
 * Button codes (see bg_win.h)
 * --------------------------------------------------------------------------------------------- */

/* The keys of each controller (.bss 0x8F8E0; dtk keeps it together with s_code_input_combos). */
static CodeInputKeys s_code_input_pads[CODE_INPUT_PAD_NUM];
/* The keys of each combination of controllers (index: pads mask; .bss 0x8F900). */
static CodeInputKeys s_code_input_combos[CODE_INPUT_COMBO_NUM];
/* The newest entry of each combination's history (index: pads mask). */
static u16 s_code_input_history_pos[CODE_INPUT_COMBO_NUM];
/* The key changes of each combination (index: pads mask - 1; ring buffers, 0: empty). */
static u16 s_code_input_history[CODE_INPUT_COMBO_NUM - 1][CODE_INPUT_HISTORY_LEN];
/* The codes looked for (code_input_init). */
static const CodeInputTable* s_code_input_table;
/* The last code entered (CODE_INPUT_NONE: none) and the frames it is still returned. */
static u16 s_code_input_result;
static u16 s_code_input_result_timer;

/* The frames a code is reported (and the history ignored) after it was entered. */
#define CODE_INPUT_RESULT_FRAMES 120
/* The frames the controllers of a combination may differ before CODE_KEY_INVALID. */
#define CODE_INPUT_JOIN_FRAMES 10
/* The limit of the counters that saturate. */
#define CODE_INPUT_COUNT_MAX 120

/* Starts looking for the codes of a table (table: a CodeInputTable, see bg_win.h). */
/* @orig main_rel 0x0015BB34 */
void code_input_init(const void* table) {
    mem_set_fast(s_code_input_pads, 0, sizeof(s_code_input_pads));
    /* the original clears only the first sizeof(s_code_input_pads) bytes of the combinations (entries
     * 0..3); the others keep their state */
    mem_set_fast(s_code_input_combos, 0, sizeof(s_code_input_pads));
    mem_set_fast(s_code_input_history_pos, 0, sizeof(s_code_input_history_pos));
    mem_set_fast(s_code_input_history, 0, sizeof(s_code_input_history));
    s_code_input_table = table;
    s_code_input_result = CODE_INPUT_NONE;
    s_code_input_result_timer = 0;
}

/* Called once per frame: reads the controllers, records the key changes of every combination of
 * controllers and returns the index of the code just entered (CODE_INPUT_NONE: none). A code found is
 * returned for CODE_INPUT_RESULT_FRAMES frames, then the search goes on with an empty history. */
/* @orig main_rel 0x0015BBC4 */
u16 code_input_update(void) {
    s32 pads;
    u16 pos;
    u16* history;
    u16 result;

    if (s_code_input_result_timer != 0) {
        s_code_input_result_timer--;
        return s_code_input_result;
    }
    code_input_read_pads();
    for (pads = 1; pads < CODE_INPUT_COMBO_NUM; pads++) {
        history = s_code_input_history[pads - 1];
        pos = s_code_input_history_pos[pads];
        code_input_combine((u16)pads, &s_code_input_combos[pads]);
        if (history[pos] == 0) {
            history[pos] = s_code_input_combos[pads].keys;
        } else if (s_code_input_combos[pads].keys != history[pos]) {
            pos = (u16)((pos + 1) % CODE_INPUT_HISTORY_LEN);
            s_code_input_history_pos[pads] = pos;
            history[pos] = s_code_input_combos[pads].keys;
        }
    }
    result = code_input_find();
    s_code_input_result = result;
    if (result != CODE_INPUT_NONE) {
        s_code_input_result_timer = CODE_INPUT_RESULT_FRAMES;
        mem_set_fast(s_code_input_history, 0, sizeof(s_code_input_history));
    }
    return s_code_input_result;
}

/* Whether a code was just entered: its presses, newest last, must be the newest entries of the
 * history of its combination of controllers (with the held keys of its CODE_INPUT_KIND_HOLD words
 * added to each; an entry with only the held keys between two presses is skipped). */
/* @orig main_rel 0x0015BCDC */
BOOL code_input_match(const u32* code) {
    const u32* word = code;
    u16 pads = 0;
    u16 hold = 0;
    s32 count = 0;
    const u16* history;
    s32 newest;
    s32 back;
    s32 i;
    u32 w;
    u16 entry;

    for (; *word != CODE_INPUT_END; word++) {
        if (pads == 0) {
            pads = (u16)(*word & 0xF);
        }
        if ((*word >> 24) == CODE_INPUT_KIND_HOLD) {
            hold = (u16)(hold | ((*word >> 4) & 0xFFFF));
        }
        count++;
    }
    if (count == 0) {
        return FALSE;
    }
    newest = s_code_input_history_pos[pads] + CODE_INPUT_HISTORY_LEN;
    history = s_code_input_history[pads - 1];
    back = 0;
    for (i = 0; i < count; i++) {
        w = code[(u16)(count - i - 1)]; /* the original truncates the index to 16 bits */
        entry = history[(u16)((newest - back) % CODE_INPUT_HISTORY_LEN)];
        if ((w >> 24) == CODE_INPUT_KIND_HOLD) {
            continue;
        }
        if (hold != 0 && entry == hold) {
            back++;
            entry = history[(u16)((newest - back) % CODE_INPUT_HISTORY_LEN)];
        }
        if ((s32)entry != (s32)(((w >> 4) & 0xFFFF) | hold)) {
            return FALSE;
        }
        back++;
    }
    return TRUE;
}

/* The index of the first code of the table that was just entered, CODE_INPUT_NONE if none was. */
/* @orig main_rel 0x0015BE38 */
u16 code_input_find(void) {
    u32 i;

    for (i = 0; i < s_code_input_table->count; i++) {
        if (code_input_match(s_code_input_table->codes[i])) {
            return (u16)i;
        }
    }
    return CODE_INPUT_NONE;
}

/* The keys of a combination of controllers (bit n of pads: controller n + 1): the keys they all press,
 * CODE_KEY_INVALID if two of them press different keys or if some press nothing for
 * CODE_INPUT_JOIN_FRAMES frames while the others press keys held CODE_INPUT_JOIN_FRAMES frames or more;
 * 0 while they press nothing (or have not all joined yet). */
/* @orig main_rel 0x0015BEBC */
void code_input_combine(u16 pads, CodeInputKeys* out) {
    const CodeInputKeys* pad = s_code_input_pads;
    u32 max_hold = 0;
    u32 keys = 0;
    u32 idle = 0;
    u32 i;
    u32 mismatch;

    for (i = 0; i < CODE_INPUT_PAD_NUM; i++, pad++) {
        if (!((1 << i) & pads)) {
            continue;
        }
        if (pad->keys == 0) {
            idle++;
            continue;
        }
        if (keys == 0) {
            keys = pad->keys;
        } else if (keys != pad->keys) {
            keys = CODE_KEY_INVALID;
            break;
        }
        if (max_hold < pad->hold_time) {
            max_hold = pad->hold_time;
        }
    }
    if (keys != CODE_KEY_INVALID) {
        if (keys == 0) {
            out->mismatch_time = 0;
        } else if (idle != 0) {
            /* some controllers press nothing: invalid once that lasted CODE_INPUT_JOIN_FRAMES frames */
            mismatch = out->mismatch_time;
            keys = (mismatch >= CODE_INPUT_JOIN_FRAMES) ? CODE_KEY_INVALID : 0;
            if (mismatch == 0) {
                out->mismatch_time = 1;
            } else {
                out->mismatch_time = (u8)(mismatch + (mismatch < CODE_INPUT_COUNT_MAX));
            }
        } else if (max_hold < CODE_INPUT_JOIN_FRAMES) {
            out->mismatch_time = 0;
        } else {
            if (out->keys == CODE_KEY_INVALID) {
                keys = CODE_KEY_INVALID;
            }
            if (out->mismatch_time != 0) {
                out->mismatch_time = (u8)(out->mismatch_time + (out->mismatch_time < CODE_INPUT_COUNT_MAX));
            }
        }
    }
    if (keys != out->keys) {
        out->prev_keys = out->keys;
        out->keys = (u16)keys;
        out->hold_time = 0;
        out->idle_time = 0;
        return;
    }
    out->hold_time++;
    out->idle_time++;
}

/* The CODE_KEY_* bits of controller buttons and directions (PadButtons.held / pressed and stick /
 * stick_pressed). */
static inline u16 code_input_keys_of(u16 buttons, u16 stick) {
    u16 keys = 0;

    if (buttons & PAD_TRIGGER_Z) {
        keys |= CODE_KEY_Z;
    }
    if (buttons & PAD_BUTTON_X) {
        keys |= CODE_KEY_X;
    }
    if (buttons & PAD_BUTTON_Y) {
        keys |= CODE_KEY_Y;
    }
    if (buttons & PAD_BUTTON_LEFT) {
        keys |= CODE_KEY_LEFT;
    }
    if (buttons & PAD_BUTTON_RIGHT) {
        keys |= CODE_KEY_RIGHT;
    }
    if (buttons & PAD_BUTTON_A) {
        keys |= CODE_KEY_A;
    }
    if (stick & PAD_SUBSTICK_UP) {
        keys |= CODE_KEY_C_UP;
    }
    if (stick & PAD_SUBSTICK_DOWN) {
        keys |= CODE_KEY_C_DOWN;
    }
    if (stick & PAD_SUBSTICK_LEFT) {
        keys |= CODE_KEY_C_LEFT;
    }
    if (stick & PAD_SUBSTICK_RIGHT) {
        keys |= CODE_KEY_C_RIGHT;
    }
    if (buttons & PAD_TRIGGER_L) {
        keys |= CODE_KEY_L;
    }
    if (buttons & PAD_TRIGGER_R) {
        keys |= CODE_KEY_R;
    }
    return keys;
}

/* Updates the keys of the four controllers from g_pad_buttons. A press counts only when the keys pressed
 * are all held now or (with other keys held) include a key held before for less than
 * CODE_INPUT_JOIN_FRAMES frames. */
/* @orig main_rel 0x0015C0AC */
void code_input_read_pads(void) {
    CodeInputKeys* pad = s_code_input_pads;
    const PadButtons* buttons = g_pad_buttons;
    s32 i;
    u16 pressed;
    u16 held;

    for (i = 0; i < CODE_INPUT_PAD_NUM; i++, pad++, buttons++) {
        pressed = code_input_keys_of(buttons->pressed, buttons->stick_pressed);
        held = code_input_keys_of(buttons->held, buttons->stick);
        if (pressed != held) {
            if (!(pressed & pad->keys) || pad->hold_time >= CODE_INPUT_JOIN_FRAMES) {
                pressed = 0;
            }
        }
        if (pressed != 0) {
            pad->press_gap = pad->idle_time;
            pad->idle_time = 0;
            pad->hold_time = 0;
        } else {
            pad->idle_time = (u8)(pad->idle_time + (pad->idle_time < CODE_INPUT_COUNT_MAX));
            if (held != 0) {
                pad->hold_time = (u8)(pad->hold_time + (pad->hold_time < CODE_INPUT_COUNT_MAX));
            } else {
                pad->hold_time = 0;
            }
        }
        if (pad->keys != held) {
            pad->prev_keys = pad->keys;
            pad->keys = held;
        }
    }
}

/* a * b - c + d (main_load_car_data builds its constants with it). */
/* @orig main_rel 0x0015C35C */
s32 calc_mul_sub_add(s32 a, s32 b, s32 c, s32 d) {
    /* port: computed with wrapping 32-bit arithmetic like the console */
    return (s32)((u32)d + ((u32)a * (u32)b - (u32)c));
}

/* ------------------------------------------------------------------------------------------------
 * Race messages of each screen (see bg_win.h)
 * --------------------------------------------------------------------------------------------- */

/* The viewport (left, top, width, height) of each screen, taken while race_msg_draw runs for it; the
 * sprite vertex functions below cut the sprites to it. */
static f32 s_race_msg_viewports[RACE_MSG_NUM][4];
/* The messages of each player (screen). */
static RaceMsg s_race_msg[RACE_MSG_NUM];
/* .bss 0x8FE78 (inside dtk's object of s_race_msg): cleared by race_msg_reset, not read by these
 * functions. */
f32 g_race_msg_unk_8FE78;
/* race_msg_set_lead_gap_list ran: race_msg_update shows the gap to the leader once. */
static u8 s_race_msg_lead_gap_pending;
/* The player (-1: none) who led each lap ((lap - 1) % 4; dtk object 0x20 bytes, 4 entries used). */
static s32 s_race_msg_lap_leaders[4];
/* The event list of the gap display of race_msg_update. */
static EventList* s_race_msg_lead_gap_list;

/* Priority level of the timer events. */
#define RACE_MSG_EVENT_LEVEL 13
/* RaceMsg timers: 0xFF while a notice waits to be drawn the first time. */
#define RACE_MSG_TIMER_WAIT 0xFF

/* FontSprite.flags anchors of the message sprites. */
#define RACE_MSG_SPRITE_CENTER (SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT)) /* 0xA */
#define RACE_MSG_SPRITE_RIGHT (SPRITE_ALIGN_END | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT))     /* 0xB */
#define RACE_MSG_SPRITE_TOP_LEFT (1 | (1 << SPRITE_FLAG_ALIGN_Y_SHIFT))                                   /* 0x5 */

/* The result draw event of the race (game.c's game_event_result_draw), run once per screen: keeps the
 * screen's viewport, draws the player's lap messages, the goal / result displays of the screens that
 * finished, and the time attack result. */
/* @orig main_rel 0x0015C36C */
void race_msg_draw(void) {
    u8 view = camera_get_current_view();
    u8 bit = (u8)(1 << view);
    f32 viewport[6];
    u8 finished;

    if (g_game_settings.flags & GAME_SETTINGS_FLAG_REPLAY_PLAYBACK) {
        return;
    }
    GXGetViewportv(viewport);
    s_race_msg_viewports[view][0] = viewport[0];
    s_race_msg_viewports[view][1] = viewport[1];
    s_race_msg_viewports[view][2] = viewport[2];
    s_race_msg_viewports[view][3] = viewport[3];
    finished = (u8)(g_game_screens_out_race_over | g_game_screens_out_off_course | g_game_screens_at_goal |
                    g_game_screens_out_no_input) &
               bit;
    if (finished) {
        /* only these parts of the screen's race HUD stay */
        g_enemy_ctrl_work.screen_flags[view] &= 0x3C2u;
    }
    if (!finished && !(s_race_msg[view].flags & RACE_MSG_FLAG_HIDDEN)) {
        race_msg_draw_screen(view);
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_NO_RESULTS) {
        return;
    }
    if (finished) {
        race_msg_draw_finish(view, bit);
    }
    if ((g_game_settings.flags & GAME_SETTINGS_FLAG_RECORD) && bitmap_is_loaded(0x97) &&
        g_game_goal_timers[view] == 0) {
        font_print_reset();
        font_print_set_fit_viewport(1);
        sel_result_disp();
        font_print_set_fit_viewport(0);
    }
}

/* FontSprite.vertex_func: cuts the sprite to the viewport of screen (s32)sprite->vertex_param. */
/* @orig main_rel 0x0015C4EC */
void race_msg_sprite_scissor(FontSprite* sprite, FontVertex* vertices) {
    const f32* viewport = s_race_msg_viewports[(s32)sprite->vertex_param];

    (void)vertices;
    gxutil_set_scissor((u32)viewport[0], (u32)viewport[1], (u32)viewport[2], (u32)viewport[3]);
}

/* FontSprite.vertex_func: sprite->vertex_param = screen * 1000000 + dx: cuts the sprite to the screen's
 * viewport and moves its left edge (vertices 0 and 1) by dx. */
/* @orig main_rel 0x0015C5A4 */
void race_msg_sprite_scissor_shift(FontSprite* sprite, FontVertex* vertices) {
    s32 screen = (s32)(sprite->vertex_param / 1000000.0f);
    const f32* viewport = s_race_msg_viewports[screen];

    gxutil_set_scissor((u32)viewport[0], (u32)viewport[1], (u32)viewport[2], (u32)viewport[3]);
    vertices[0].x += sprite->vertex_param - (f32)(screen * 1000000);
    vertices[1].x += sprite->vertex_param - (f32)(screen * 1000000);
}

/* The sprite parameters of race_msg_draw_result that the original converts to the viewport one by one. */
static inline void race_msg_sprite_to_viewport(FontSprite* sprite) {
    sprite->scale_x = sprite_viewport_scale_x(sprite->scale_x);
    sprite->scale_y = sprite_viewport_scale_y(sprite->scale_y);
    sprite->x = sprite_viewport_x(sprite->x);
    sprite->y = sprite_viewport_y(sprite->y);
}

/* The result display of a player who finished (frames: g_game_goal_timers of the player, counting down;
 * race_msg_draw_finish kind 3). Time attack (GameSettings.race_kind == 2): "FINISH" (letters dropping in
 * one by one, slanted) or the staff ghost sprites, then "NEW RECORD" flying in when the time beats the
 * course's best (sounds at frames 420 and 360). Other races: after the start delay (300 frames unless
 * flag 0x04000000) the placing ("1st", "2nd", ...) zooming in. */
/* @orig main_rel 0x0015C6C0 */
void race_msg_draw_result(s32 frames, s32 player) {
    /* the letters F, I, N, I, S, H on BITMAP_ID(0x94, 0x1B): x, y, width, height */
    static const s32 finish_letters[6][4] = {
        {0, 0, 75, 100}, {76, 0, 35, 100}, {152, 0, 75, 100}, {76, 0, 35, 100}, {228, 0, 75, 100}, {304, 0, 75, 100},
    };
    FontSprite sprite;
    RankingEntry best;
    RankingEntry speed;
    RankingEntry lap;
    AxRecord ax_record;
    GameRacerResult* result;
    const s32* letter;
    s32 start;
    u32 half_h;
    u32 full_h;
    u32 other_h;
    s32 upper_y;
    s32 lower_y;
    s32 countdown;
    s32 x;
    s32 screen_base;
    s32 i;
    s32 clamped;
    u32 time;
    u32 ax_time;
    u32 time_limit;
    u32 id;
    s16 cup;
    s16 course_index;
    BOOL no_ax_record;
    BOOL is_record;
    u8 rank;
    s32 place;
    s32 n;
    u8 suffix;
    u8 digit;
    f32 t;
    f32 fade;
    f32 appear;
    f32 grow;
    f32 squeeze;
    f32 zoom;
    f32 alpha;
    f32 zoom_x;

    if (g_game_settings.flags & GAME_SETTINGS_FLAG_RECORD) {
        return;
    }
    if (g_game_settings.race_kind == GAME_RACE_KIND_TIME_ATTACK) {
        start = 0;
    } else if (g_game_settings.flags & GAME_SETTINGS_FLAG_PRACTICE) {
        start = 0;
    } else {
        start = 300;
    }
    result = &g_game_settings.results[car_get(player)->index];
    half_h = bitmap_get_height(BITMAP_ID(0x94, 0x1D)) >> 1;
    full_h = bitmap_get_height(BITMAP_ID(0x94, 0x1D));
    ranking_get_course_records(g_game_settings.course, &best, &speed, &lap);
    time = result->time[g_game_settings.cup_race];
    if (best.record.time > time || time < g_game_settings.target_time) {
        if (g_game_settings.race_kind == 2 && ghost_get_result() != 0) {
            other_h = bitmap_get_height(BITMAP_ID(0x94, 0x20));
        } else {
            other_h = bitmap_get_height(BITMAP_ID(0x94, 0x1B));
        }
        upper_y = (s32)((240.0f - (f32)((s32)half_h / 2)) - (f32)((s32)full_h / 2));
        lower_y = (s32)((240.0f + (f32)((s32)half_h / 2)) + (f32)((s32)other_h / 2));
    } else {
        if (g_game_settings.race_kind == 2) {
            (void)ghost_get_result(); /* asked here too; both of the original's cases are the same */
        }
        upper_y = 240;
        lower_y = 0;
    }

    if (g_game_settings.race_kind == 2 && ghost_get_result() != 0) {
        /* the staff ghost race */
        countdown = 480 - frames;
        t = (f32)countdown / 120.0f;
        fade = 0.0f;
        if (!(t < fade)) {
            fade = 1.0f;
            if (!(t > fade)) {
                fade = t;
            }
        }
        if (ghost_get_result() == 1) {
            t = (f32)countdown / 10.0f;
            appear = 0.0f;
            if (!(t < appear)) {
                appear = 1.0f;
                if (!(t > appear)) {
                    appear = t;
                }
            }
            sprite = g_font_sprite_default;
            grow = 20.0f * (1.0f - appear);
            sprite.flags = RACE_MSG_SPRITE_CENTER;
            sprite.id = BITMAP_ID(0x94, 0x34);
            sprite.x = 320.0f;
            sprite.alpha = appear;
            sprite.scale_y = sprite.scale_y / (1.0f + grow);
            sprite.color_add.b = sprite.color_add.g = sprite.color_add.r = (u8)(s32)((255.0f * grow) / 10.0f);
            sprite.scale_x = sprite.scale_x * (1.0f + grow);
            sprite.y = (f32)upper_y;
            race_msg_sprite_to_viewport(&sprite);
            sprite_put(&sprite);
        } else {
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x94, 0x20);
            sprite.x = 320.0f;
            sprite.y = (f32)upper_y;
            sprite.flags = RACE_MSG_SPRITE_CENTER;
            race_msg_sprite_to_viewport(&sprite);
            sprite.alpha = fade;
            sprite_put(&sprite);
        }
    } else {
        /* "FINISH": the letters drop in one every 5 frames from frame 480 on, zooming from 5x to 1x and
         * wobbling; squeezed and flashing before the start delay ends */
        x = finish_letters[0][2] + 1;
        x += finish_letters[1][2];
        x += 1;
        x += finish_letters[2][2];
        x += 1;
        x += finish_letters[3][2];
        x += 1;
        x += finish_letters[4][2];
        x += 1;
        x += finish_letters[5][2];
        t = mathutil_tan(0xAAA);
        squeeze = 2.0f * (f32)(start + 10 - frames);
        screen_base = player * 1000000;
        x = (s32)((f32)x + (f32)finish_letters[0][3] * t);
        x = (s32)(320.0f - (f32)(x / 2));
        for (i = 0, letter = finish_letters[0]; i < 6; i++, letter += 4) {
            if (frames > 480 - i * 5 || frames < start) {
                continue;
            }
            zoom = (f32)frames - (f32)(480 - (i + 1) * 5);
            if (zoom < 1.0f) {
                if (zoom < 0.0f && zoom > -10.0f) {
                    zoom = 1.0f + 0.25f * mathutil_sin((s16)(s32)((32768.0f * -zoom) / 10.0f));
                } else {
                    zoom = 1.0f;
                }
            }
            sprite = g_font_sprite_default;
            sprite.id = BITMAP_ID(0x94, 0x1B);
            sprite_set_sub_image(&sprite, BITMAP_ID(0x94, 0x1B), (s16)letter[0], (s16)letter[1], (s16)letter[2],
                                 (s16)letter[3]);
            sprite.x = (f32)(x + letter[2] / 2);
            sprite.z = 100.0f - zoom;
            sprite.y = (f32)upper_y;
            sprite.alpha = 1.0f - (0.5f * (zoom - 1.0f)) / 5.0f;
            if (frames < start + 10) {
                sprite.scale_y = sprite.scale_y / squeeze;
                sprite.scale_x = sprite.scale_x * squeeze;
                sprite.color_add.b = sprite.color_add.g = sprite.color_add.r = (u8)(s32)((255.0f * squeeze) / 10.0f);
                sprite.alpha = 1.0f - squeeze / 20.0f;
            }
            sprite.scale_x = sprite.scale_x * zoom;
            sprite.scale_y = sprite.scale_y * zoom;
            race_msg_sprite_to_viewport(&sprite);
            sprite.vertex_func = race_msg_sprite_scissor_shift;
            t = sprite_viewport_scale_x((f32)letter[3] * mathutil_tan(0xAAA));
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_CENTER;
            sprite.vertex_param = (f32)screen_base + t;
            sprite_put(&sprite);
            x += letter[2];
            x += 1;
        }
    }

    if (g_game_settings.race_kind == 2) {
        /* time attack: "NEW RECORD" */
        result = &g_game_settings.results[car_get(player)->index];
        sel_cup_find_course(g_game_settings.course, &cup, &course_index);
        no_ax_record = FALSE;
        time_limit = g_game_settings.target_time;
        ax_get_record((u8)course_index, &ax_record);
        ax_time = (u32)ax_record.minutes * 60000 + ax_record.milliseconds + (u32)ax_record.seconds * 1000;
        if (ax_record.runs == 0 || ax_time == 0x7FFFF) {
            no_ax_record = TRUE;
        }
        if ((s32)ax_time > (s32)time_limit) {
            no_ax_record = TRUE;
        }
        ranking_get_course_records(g_game_settings.course, &best, &speed, &lap);
        time = result->time[g_game_settings.cup_race];
        id = 0;
        if (best.record.time > time) {
            is_record = TRUE;
            id = BITMAP_ID(0x94, 0x1D);
            if (game_is_own_scene_or_replay()) {
                if (frames == 420) {
                    sound_se_play(0xA9064900);
                }
                if (frames == 360) {
                    sound_se_play(0xA9064A00);
                }
            }
        } else if (no_ax_record && time < g_game_settings.target_time) {
            is_record = FALSE;
        } else if (ax_time > time) {
            is_record = FALSE;
            if (game_is_own_scene_or_replay() && frames == 420) {
                sound_se_play(0xA9072A00);
            }
        } else {
            is_record = FALSE;
        }
        if (!is_record || frames <= start || frames >= 480) {
            return;
        }
        sprite = g_font_sprite_default;
        sprite.id = id;
        sprite.x = 320.0f;
        sprite.y = (f32)lower_y;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_CENTER;
        if (frames < 420) {
            clamped = 420;
        } else if (frames > 480) {
            clamped = 480;
        } else {
            clamped = frames;
        }
        sprite.alpha = (f32)(480 - clamped) / 60.0f;
        if (is_record == TRUE && sprite.alpha < 1.0f) {
            /* flies in from the right */
            t = 1.0f - sprite.alpha;
            grow = 1.0f + 10.0f * t;
            sprite.alpha = sprite.alpha / 1.5f;
            sprite.scale_y = sprite.scale_y / grow;
            sprite.x = 320.0f + 5120.0f * t;
            sprite.scale_x = sprite.scale_x * grow;
        }
        if (frames < start + 10) {
            squeeze = 2.0f * (f32)(start + 10 - frames);
            sprite.scale_y = sprite.scale_y / squeeze;
            sprite.scale_x = sprite.scale_x * squeeze;
            sprite.color_add.b = sprite.color_add.g = sprite.color_add.r = (u8)(s32)((255.0f * squeeze) / 10.0f);
            sprite.alpha = 1.0f - squeeze / 20.0f;
        }
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);
        if (is_record == TRUE && sprite.alpha < 1.0f) {
            /* a second copy trailing on the left */
            sprite.x = sprite_viewport_x(320.0f - 5120.0f * (1.0f - sprite.alpha));
            sprite_put(&sprite);
        }
        return;
    }

    /* the placing: zooms in from 20x after the start delay, "1st".."3rd" large, then digits and suffix */
    if (frames > start) {
        return;
    }
    rank = (u8)sel_result_get_rank(player);
    place = rank + 1;
    n = place % 100;
    if (n >= 10 && n <= 20) {
        suffix = 3; /* "th" */
    } else {
        n %= 10;
        suffix = (n >= 4 || n == 0) ? 3 : (u8)(n - 1); /* "st", "nd", "rd", "th" */
    }
    zoom = 20.0f - (f32)(start - frames);
    if (zoom < 1.0f) {
        zoom = 1.0f;
    }
    alpha = 1.0f - (0.5f * (zoom - 1.0f)) / 20.0f;
    if (frames == start - 5) {
        sound_rank_voice(rank);
    }
    if (rank < 3) {
        /* "1", "2", "3" */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x59);
        sprite_grid_set(0, 0, 0x70, (s16)bitmap_get_height(BITMAP_ID(0x94, 0x59)), 3, 1);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)rank, 0);
        sprite.x = 320.0f;
        sprite.y = (f32)((s32)(bitmap_get_height(sprite.id) >> 1) + 0x90);
        sprite.scale_x = sprite.scale_x * zoom;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.alpha = alpha;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_RIGHT;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);

        /* "st", "nd", "rd" */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x24);
        sprite_grid_set(0, 0, 0x78, (s16)bitmap_get_height(BITMAP_ID(0x94, 0x24)), 3, 1);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)suffix, 0);
        sprite.x = 320.0f;
        sprite.y = 208.0f;
        sprite.scale_x = sprite.scale_x * zoom;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.alpha = alpha;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_TOP_LEFT;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);
    } else if (rank < 9) {
        /* "4".."9" from the digit sheet (5 x 2) */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x5A);
        sprite_grid_set(0, 0, 0x70, (s16)(bitmap_get_height(BITMAP_ID(0x94, 0x5A)) >> 1), 5, 2);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)(place % 5), (s16)(place / 5));
        sprite.x = 320.0f;
        sprite.y = (f32)((s32)(bitmap_get_height(sprite.id) >> 1) / 2 + 0x90);
        sprite.scale_x = sprite.scale_x * zoom;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.alpha = alpha;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_RIGHT;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);

        /* "th" */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x26);
        sprite_grid_set(0, 0, 0x78, (s16)bitmap_get_height(BITMAP_ID(0x94, 0x26)), 4, 1);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)suffix, 0);
        sprite.x = 320.0f;
        sprite.y = 208.0f;
        sprite.scale_x = sprite.scale_x * zoom;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.alpha = alpha;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_TOP_LEFT;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);
    } else {
        /* two digits (ones centred, tens to the left of them) and the suffix */
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x5A);
        sprite_grid_set(0, 0, 0x70, (s16)(bitmap_get_height(BITMAP_ID(0x94, 0x5A)) >> 1), 5, 2);
        digit = (u8)(place % 10);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)(digit % 5), (s16)(digit / 5));
        sprite.x = 320.0f;
        sprite.y = (f32)((s32)(bitmap_get_height(sprite.id) >> 1) / 2 + 0x90);
        zoom_x = 0.9f * zoom;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.scale_x = sprite.scale_x * zoom_x;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_CENTER;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x5A);
        sprite_grid_set(0, 0, 0x70, (s16)(bitmap_get_height(BITMAP_ID(0x94, 0x5A)) >> 1), 5, 2);
        digit = (u8)(place / 10);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)(digit % 5), (s16)(digit / 5));
        sprite.x = 320.0f - 50.0f * zoom;
        sprite.y = (f32)((s32)(bitmap_get_height(sprite.id) >> 1) / 2 + 0x90);
        sprite.scale_x = sprite.scale_x * zoom_x;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_RIGHT;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(0x94, 0x26);
        sprite_grid_set(0, 0, 0x78, (s16)bitmap_get_height(BITMAP_ID(0x94, 0x26)), 4, 1);
        sprite_set_grid_cell(&sprite, sprite.id, (s16)suffix, 0);
        sprite.x = 370.0f;
        sprite.y = 208.0f;
        sprite.scale_x = sprite.scale_x * zoom;
        sprite.scale_y = sprite.scale_y * zoom;
        sprite.alpha = alpha;
        sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_TOP_LEFT;
        race_msg_sprite_to_viewport(&sprite);
        sprite.vertex_func = race_msg_sprite_scissor;
        sprite.vertex_param = (f32)player;
        sprite_put(&sprite);
    }
}

/* The goal sprite in the middle of the screen (frames: g_game_goal_timers of the player): faded out after
 * 240 frames (twice as fast with several screens or in the race kinds with GameSettings.spare_machines == 0),
 * otherwise faded in over the first 60 frames. */
/* @orig main_rel 0x0015DD7C */
void race_msg_draw_goal(s32 frames) {
    FontSprite sprite = g_font_sprite_default;
    f32 t;

    if (g_game_settings.flags & GAME_SETTINGS_FLAG_RESTORE) {
        return;
    }
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.id = BITMAP_ID(0x94, 0x2B);
    sprite.flags = RACE_MSG_SPRITE_CENTER;
    if (camera_get_view_num() > 1 || g_game_settings.spare_machines == 0) {
        if (240.0f < (f32)frames) {
            t = 2.0f * (((f32)frames - 240.0f) / 60.0f);
            sprite.alpha = t;
            if (t > 1.0f) {
                sprite.alpha = 1.0f;
            }
            sprite.alpha = 1.0f - sprite.alpha;
        } else {
            sprite.alpha = 1.0f;
        }
    } else if (240.0f < (f32)frames) {
        t = ((f32)frames - 240.0f) / 60.0f;
        if (t > 1.0f) {
            t = 1.0f;
        }
        sprite.alpha = 1.0f - t;
    } else if ((f32)frames < 60.0f) {
        sprite.alpha = (f32)frames / 60.0f;
    } else {
        sprite.alpha = 1.0f;
    }
    sprite.scale_y = 1.0f;
    sprite.scale_x = 1.0f;
    sprite.x = sprite_viewport_x(sprite.x);
    sprite.y = sprite_viewport_y(sprite.y);
    sprite.z = 2.0f;
    sprite.scale_x *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    sprite.scale_y *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    sprite_put(&sprite);
}

/* The display of a screen whose player finished (screen_bit: 1 << player; the flags of game.c say how):
 * the goal sprite (1, 2, 4) or the time attack result (3), then the matching goal sound state. */
/* @orig main_rel 0x0015DFD4 */
void race_msg_draw_finish(s32 player, u8 screen_bit) {
    s32 kind;

    if (g_game_screens_out_race_over & screen_bit) {
        kind = 4;
    } else if (g_game_screens_out_off_course & screen_bit) {
        kind = 2;
    } else if (g_game_screens_out_no_input & screen_bit) {
        kind = 1;
    } else if (g_game_screens_at_goal & screen_bit) {
        kind = 3;
    } else {
        return;
    }
    if (g_game_settings.flags & GAME_SETTINGS_FLAG_RECORD) {
        s_race_msg[player].goal_shown = 0;
    } else {
        s_race_msg[player].goal_shown = 1;
    }
    font_print_set_pos(320.0f, 128.0f);
    font_print_reset();
    font_print_set_fit_viewport(1);
    font_print_set_shadow();
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    switch (kind) {
        case 1:
        case 2:
        case 4:
            if (s_race_msg[player].goal_shown) {
                race_msg_draw_goal(g_game_goal_timers[player]);
            }
            break;
        case 3:
            race_msg_draw_result(g_game_goal_timers[player], player);
            break;
    }
    font_print_clear_shadow();
    font_print_set_fit_viewport(0);
    sound_car_goal_state(player, (u8)kind);
}

/* The lap progress of a player for the race HUD: laps completed minus the part of the lap time display
 * still to come (race_msg_draw_screen). */
/* @orig main_rel 0x0015E1D0 */
f32 race_msg_get_progress(s32 player) { return s_race_msg[player].progress; }

/* "count_down_event": counts a u8 timer down to 0, then ends. */
/* @orig main_rel 0x0015E1E8 */
void race_msg_count_down_event(void* timer) {
    u8* count = timer;

    if (*count == 0) {
        event_end_self();
    } else {
        (*count)--;
    }
}

/* "ex_time_cnt": like race_msg_count_down_event, but a timer at RACE_MSG_TIMER_WAIT stays there. */
/* @orig main_rel 0x0015E220 */
void race_msg_ex_time_event(void* timer) {
    u8* count = timer;

    if (*count == 0) {
        event_end_self();
    } else if (*count != RACE_MSG_TIMER_WAIT) {
        (*count)--;
    }
}

/* Stops the lap messages of a player (race_msg_draw no longer calls race_msg_draw_screen). */
/* @orig main_rel 0x0015E260 */
void race_msg_hide(s32 player) { s_race_msg[player].flags |= RACE_MSG_FLAG_HIDDEN; }

/* Clears the messages of all players (game_reset_race). */
/* @orig main_rel 0x0015E27C */
void race_msg_reset(void) {
    s32 i;

    for (i = 0; i < RACE_MSG_NUM; i++) {
        s_race_msg[i].flags = 0;
        s_race_msg[i].ex_time_a = 0;
        s_race_msg[i].ex_time_b = 0;
        s_race_msg[i].lap_timer = 0;
        s_race_msg[i].lap = 0;
        s_race_msg[i].gap_timer = 0;
        s_race_msg[i].goal_shown = 0;
        s_race_msg[i].notice_timer = 0;
        s_race_msg[i].progress = 0.0f;
    }
    g_race_msg_unk_8FE78 = 0.0f;
    s_race_msg_lead_gap_pending = 0;
}

/* Shows a time (gap) for 60 frames to a player who is less than 4 laps behind the leading lap. */
/* @orig main_rel 0x0015E330 */
void race_msg_start_lap_gap(s32 player, u32 time, EventList* list) {
    RaceMsg* msg = &s_race_msg[player];
    EventList* prev;

    if (g_game_settings.leader_laps - msg->lap < 4) {
        msg->flags |= RACE_MSG_FLAG_LAP_GAP;
        msg->gap_time = time;
        prev = event_set_list(list);
        event_add("count_down_event", race_msg_count_down_event, &msg->gap_timer, RACE_MSG_EVENT_LEVEL);
        msg->gap_timer = 60;
        event_set_list(prev);
    }
}

/* Records the player (-1: none) who led the lap GameSettings.leader_laps and the time shown to him. */
/* @orig main_rel 0x0015E3E0 */
void race_msg_set_lap_leader(s32 player, u32 time) {
    /* GameSettings.leader_laps >= 1 here (a lap was completed) */
    s_race_msg_lap_leaders[(g_game_settings.leader_laps - 1) % 4] = player;
    if (player != -1) {
        s_race_msg[player].gap_time = time;
    }
}

/* Arms the gap display of race_msg_update (in the event list given). */
/* @orig main_rel 0x0015E434 */
void race_msg_set_lead_gap_list(EventList* list) {
    s_race_msg_lead_gap_list = list;
    s_race_msg_lead_gap_pending = 1;
}

/* Once armed: shows the gap display for 60 frames to the leader of lap GameSettings.second_laps if that
 * lap is less than 4 laps behind the leading lap. */
/* @orig main_rel 0x0015E44C */
void race_msg_update(void) {
    EventList* list = s_race_msg_lead_gap_list;
    s32 player;
    RaceMsg* msg;
    EventList* prev;

    if (s_race_msg_lead_gap_pending == 0) {
        return;
    }
    /* port: the original reads the leader before the check above, every frame; until the first lap is completed
     * GameSettings.second_laps is 0 and that read is s_race_msg_lap_leaders[-1] (harmless on the console, out of
     * bounds natively). The value is only used when armed, and race_msg_set_lead_gap_list runs right after
     * game.c sets second_laps to the lap (>= 1), so reading it here is equivalent. */
    player = s_race_msg_lap_leaders[(g_game_settings.second_laps - 1) % 4];
    s_race_msg_lead_gap_pending = 0;
    if (g_game_settings.leader_laps - g_game_settings.second_laps < 4 && player != -1) {
        msg = &s_race_msg[player];
        msg->flags |= RACE_MSG_FLAG_LEAD_GAP;
        prev = event_set_list(list);
        event_add("count_down_event", race_msg_count_down_event, &msg->gap_timer, RACE_MSG_EVENT_LEVEL);
        msg->gap_timer = 60;
        event_set_list(prev);
    }
}

/* Starts the first notice of a player (once per race): it waits until race_msg_draw_screen shows it. */
/* @orig main_rel 0x0015E540 */
void race_msg_start_ex_time_a(s32 player, EventList* list) {
    RaceMsg* msg = &s_race_msg[player];
    EventList* prev;

    if (!(msg->flags & RACE_MSG_FLAG_EX_TIME_A)) {
        prev = event_set_list(list);
        event_add("ex_time_cnt", race_msg_ex_time_event, &msg->ex_time_a, RACE_MSG_EVENT_LEVEL);
        msg->ex_time_a = RACE_MSG_TIMER_WAIT;
        event_set_list(prev);
        msg->flags |= RACE_MSG_FLAG_EX_TIME_A;
    }
}

/* Starts the final lap notice of a player (once per race). */
/* @orig main_rel 0x0015E5E4 */
void race_msg_start_ex_time_b(s32 player, EventList* list) {
    RaceMsg* msg = &s_race_msg[player];
    EventList* prev;

    if (!(msg->flags & RACE_MSG_FLAG_EX_TIME_B)) {
        prev = event_set_list(list);
        event_add("ex_time_cnt", race_msg_ex_time_event, &msg->ex_time_b, RACE_MSG_EVENT_LEVEL);
        msg->ex_time_b = RACE_MSG_TIMER_WAIT;
        event_set_list(prev);
        msg->flags |= RACE_MSG_FLAG_EX_TIME_B;
    }
}

/* A player completed a lap: shows its time for 90 frames and keeps it. */
/* @orig main_rel 0x0015E688 */
void race_msg_set_lap_time(s32 player, u32 time, u8 lap, EventList* list) {
    EventList* prev = event_set_list(list);
    RaceMsg* msg = &s_race_msg[player];

    event_add("count_down_event", race_msg_count_down_event, &msg->lap_timer, RACE_MSG_EVENT_LEVEL);
    msg->lap_timer = 90;
    event_set_list(prev);
    /* lap >= 1 */
    msg->lap_times[(lap - 1) % RACE_MSG_LAP_NUM] = time;
    msg->lap_time = time;
    msg->lap = lap;
}

/* Starts the notice of a player (game.c; sprite BITMAP_ID(0x94, 0x31)): it waits until race_msg_draw_screen
 * shows it, then counts down from 120 ("ex_time_cnt" event in the event list given). */
/* @orig main_rel 0x0015E764 */
void race_msg_start_notice(s32 player, EventList* list) {
    EventList* prev = event_set_list(list);
    RaceMsg* msg = &s_race_msg[player];

    event_add("ex_time_cnt", race_msg_ex_time_event, &msg->notice_timer, RACE_MSG_EVENT_LEVEL);
    msg->notice_timer = RACE_MSG_TIMER_WAIT;
    event_set_list(prev);
    /* the original stores the start value a second time */
    msg->notice_timer = RACE_MSG_TIMER_WAIT;
}

/* The final lap notice of a player's screen (race_msg_draw_screen; sprite BITMAP_ID(0x94, 0x1A), timer
 * RaceMsg.ex_time_b from 120): the four quarters of the image fly in from the corners during the first 10
 * frames; it flashes white during the last 16 frames and fades out rising and widening during the last 10. */
/* @orig main_rel 0x0015E7F4 */
void race_msg_draw_final_lap(RaceMsg* msg, s32 player) {
    /* the quarters of the image: the anchor (FontSprite.flags) is the corner at the centre of the image */
    static const u32 quarter_flags[4] = {
        SPRITE_ALIGN_END | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT), /* 0xF: top left quarter */
        SPRITE_ALIGN_END | (1 << SPRITE_FLAG_ALIGN_Y_SHIFT),               /* 0x7: bottom left quarter */
        1 | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT),               /* 0xD: top right quarter */
        1 | (1 << SPRITE_FLAG_ALIGN_Y_SHIFT),                              /* 0x5: bottom right quarter */
    };
    /* ... and their texture coordinates u0, v0, u1, v1 */
    static const f32 quarter_uv[4][4] = {
        {0.0f, 0.0f, 0.5f, 0.5f},
        {0.0f, 0.5f, 0.5f, 1.0f},
        {0.5f, 0.0f, 1.0f, 0.5f},
        {0.5f, 0.5f, 1.0f, 1.0f},
    };
    FontSprite sprite;
    f32 t;
    f32 dx;
    f32 dy;
    f32 k;
    f32 s;
    s32 i;

    if (msg->ex_time_b == RACE_MSG_TIMER_WAIT) {
        if (game_is_own_scene_or_replay()) {
            sound_se_play(0xA9061700);
        }
        msg->ex_time_b = 120;
    }
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0x94, 0x1A);
    sprite.x = sprite_viewport_x(320.0f);
    sprite.y = sprite_viewport_y(150.0f);
    sprite.z = 0.001f;
    sprite.scale_x *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    sprite.scale_y *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_CENTER;
    sprite.vertex_param = (f32)player;
    sprite.vertex_func = race_msg_sprite_scissor;
    if (msg->ex_time_b > 110) {
        /* the first 10 frames: the quarters (half size) fly in from the corners */
        sprite.scale_x = sprite.scale_x * 0.5f;
        sprite.scale_y = sprite.scale_y * 0.5f;
        for (i = 0; i < 4; i++) {
            sprite.u0 = quarter_uv[i][0];
            sprite.v0 = quarter_uv[i][1];
            sprite.u1 = quarter_uv[i][2];
            sprite.v1 = quarter_uv[i][3];
            sprite.flags = quarter_flags[i] | SPRITE_FLAG_VERTEX_FUNC;
            t = 1.0f - (f32)(120 - msg->ex_time_b) / 10.0f;
            dy = 40.0f * t;
            dx = 350.0f * t;
            if (i & 1) {
                dy = -dy;
            }
            if (i & 2) {
                dx = -dx;
            }
            sprite.x = sprite_viewport_x(320.0f - dx);
            sprite.y = sprite_viewport_y(150.0f - dy);
            sprite_put(&sprite);
        }
    } else {
        if (msg->ex_time_b < 16) {
            /* the last 16 frames: flashes white */
            s = 1.4f * mathutil_sin((s16)((16 - msg->ex_time_b) << 11));
            if (s > 1.0f) {
                s = 1.0f;
            }
            sprite.color_add.b = sprite.color_add.g = sprite.color_add.r = (u8)(s32)(255.0f * s);
        }
        if (msg->ex_time_b < 10) {
            /* the last 10 frames: fades out, rising and widening */
            t = (f32)msg->ex_time_b / 10.0f;
            sprite.alpha = t;
            k = 1.0f - t;
            k = k * k;
            sprite.y = sprite.y - 90.0f * k;
            k = 1.0f + 2.0f * k;
            sprite.scale_x = 1.5f * k * ((camera_get_view_num() == 1) ? 1.0f : 0.8f);
            sprite.scale_y = k * ((camera_get_view_num() == 1) ? 1.0f : 0.8f);
        }
        sprite_put(&sprite);
    }
}

/* |a - b| of two PROGRESS_TIME times, as a PROGRESS_TIME time (inlined twice in race_msg_draw_gap). */
static inline u32 race_msg_time_diff(u32 a, u32 b) {
    u32 msec_a = (((a >> 20) & 0xFF) * 60 + ((a >> 12) & 0xFF)) * 1000 + (a & 0xFFF);
    u32 msec_b = (((b >> 20) & 0xFF) * 60 + ((b >> 12) & 0xFF)) * 1000 + (b & 0xFFF);
    u32 diff = msec_a - msec_b;

    if (msec_b > msec_a) {
        diff = msec_b - msec_a;
    }
    return PROGRESS_TIME(diff / 60000, diff / 1000 % 60, diff % 1000);
}

/* The gap display of a player's screen (race_msg_draw_screen; timer RaceMsg.gap_timer from 60): the time
 * difference between GameSettings.leader_lap_totals of the player's lap and RaceMsg.gap_time
 * (RACE_MSG_FLAG_LAP_GAP), else between leader_lap_totals and second_lap_totals of lap GameSettings.second_laps. Green
 * with the sign glyph ';' when the first time is not the smaller one (second_lap_totals case: not the larger one), red
 * with ':' otherwise; fades and stretches in and out over 15 frames. Nothing if one of the times is 0. */
/* @orig main_rel 0x0015EC40 */
void race_msg_draw_gap(RaceMsg* msg) {
    BOOL green = TRUE;
    f32 alpha;
    f32 t;
    f32 scale_y;
    f32 pos_y;
    u32 time_a;
    u32 time_b;
    u32 gap;
    s32 index;
    char sign;

    if (msg->gap_timer > 45) {
        t = (f32)(60 - msg->gap_timer) / 15.0f;
        alpha = 0.5f * t;
    } else if (msg->gap_timer < 15) {
        t = (f32)msg->gap_timer / 15.0f;
        alpha = 0.5f * t;
    } else {
        alpha = 0.5f;
        t = 1.0f;
    }
    if (msg->flags & RACE_MSG_FLAG_LAP_GAP) {
        /* RaceMsg.lap >= 1 here */
        time_a = g_game_settings.leader_lap_totals[(msg->lap - 1) % 4];
        if (time_a == 0) {
            return;
        }
        time_b = msg->gap_time;
        if (time_b == 0) {
            return;
        }
        gap = race_msg_time_diff(time_a, time_b);
        if (time_a < time_b) {
            green = FALSE;
        }
    } else {
        /* GameSettings.second_laps >= 1 here */
        index = (g_game_settings.second_laps - 1) % 4;
        time_a = g_game_settings.leader_lap_totals[index];
        time_b = g_game_settings.second_lap_totals[index];
        if (time_a == 0) {
            return;
        }
        if (time_b == 0) {
            return;
        }
        gap = race_msg_time_diff(time_a, time_b);
        if (time_a > time_b) {
            green = FALSE;
        }
    }
    if (green) {
        font_print_set_color((GXColor){0x00, 0xFF, 0x00, 0x00});
        sign = ';';
    } else {
        font_print_set_color((GXColor){0xE6, 0x00, 0x00, 0xFF});
        sign = ':';
    }
    font_print_set_font(10);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_alpha(alpha);
    scale_y = 0.9f * ((camera_get_view_num() == 1) ? 1.0f : 0.8f);
    font_print_set_scale(0.885f * t * ((camera_get_view_num() == 1) ? 1.0f : 0.8f), scale_y);
    pos_y = sprite_viewport_y(250.0f);
    font_print_set_pos(sprite_viewport_x(315.0f), pos_y);
    font_printf("%c%02d<%02d=%03d", sign, (s32)((gap >> 20) & 0xFF), (s32)((gap >> 12) & 0xFF), (s32)(gap & 0xFFF));
    font_print_set_color((GXColor){0xFF, 0xFF, 0xFF, 0x00});
}

/* The lap messages of a player's screen (race_msg_draw): the notice of race_msg_start_notice, else the
 * final lap notice or the first notice, then the lap time, the gap display, and the lap progress. */
/* @orig main_rel 0x0015EFEC */
void race_msg_draw_screen(s32 player) {
    RaceMsg* msg = &s_race_msg[player];
    BOOL no_notice = TRUE;
    FontSprite sprite;
    f32 s;
    f32 c;
    f32 t;
    f32 alpha;
    f32 scale_y;
    f32 pos_y;
    u32 time;

    font_print_reset();
    font_print_set_shadow();
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    if (g_enemy_ctrl_work.screen_flags[player] & 0x4u) {
        if (msg->notice_timer != 0) {
            if (msg->notice_timer == RACE_MSG_TIMER_WAIT) {
                if (game_is_own_scene_or_replay()) {
                    sound_se_play(0xA9061A00);
                    sound_se_play(0xA9092800);
                }
                msg->notice_timer = 120;
            }
            sprite = g_font_sprite_default;
            sprite.x = sprite_viewport_x(320.0f);
            sprite.y = sprite_viewport_y(150.0f);
            sprite.z = 0.01f;
            sprite.id = BITMAP_ID(0x94, 0x31);
            sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_CENTER;
            sprite.vertex_func = race_msg_sprite_scissor;
            sprite.vertex_param = (f32)player;
            sprite.scale_x *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
            sprite.scale_y *= (camera_get_view_num() == 1) ? 1.0f : 0.8f;
            if (msg->notice_timer > 90) {
                /* the first 30 frames: flashes white while it unfolds vertically */
                s = mathutil_sin((s16)((120 - msg->notice_timer) * 0x444));
                c = mathutil_sqrt(1.0f - s * s);
                sprite.color_add.b = sprite.color_add.g = sprite.color_add.r = (u8)(s32)(255.0f * s);
                sprite.scale_y = sprite.scale_y * c;
            } else if (msg->notice_timer < 8) {
                /* the last 8 frames: fades out, flattening and widening */
                alpha = (f32)msg->notice_timer * 0.125f;
                sprite.alpha = alpha;
                sprite.scale_y = sprite.scale_y * alpha;
                sprite.scale_x = sprite.scale_x * (3.0f - 1.5f * alpha);
            }
            sprite_put(&sprite);
            no_notice = FALSE;
        }
        if (no_notice) {
            if (msg->ex_time_b != 0) {
                race_msg_draw_final_lap(msg, player);
            } else if (msg->ex_time_a != 0) {
                if (msg->ex_time_a == RACE_MSG_TIMER_WAIT) {
                    if (game_is_own_scene_or_replay()) {
                        sound_se_play(0xA9061600);
                    }
                    msg->ex_time_a = 120;
                }
                sprite = g_font_sprite_default;
                sprite.x = sprite_viewport_x(320.0f);
                sprite.y = sprite_viewport_y(150.0f);
                sprite.z = 0.001f;
                sprite.id = BITMAP_ID(0x94, 0x0B);
                sprite.flags = SPRITE_FLAG_VERTEX_FUNC | RACE_MSG_SPRITE_CENTER;
                sprite.vertex_func = race_msg_sprite_scissor;
                sprite.vertex_param = (f32)player;
                sprite.scale_x = sprite.scale_x * (0.9f * ((camera_get_view_num() == 1) ? 1.0f : 0.8f));
                sprite.scale_y = sprite.scale_y * (0.9f * ((camera_get_view_num() == 1) ? 1.0f : 0.8f));
                if (camera_get_view_num() > 1) {
                    sprite.scale_x *= 0.8f;
                    sprite.scale_y *= 0.8f;
                }
                if (msg->ex_time_a > 90) {
                    s = mathutil_sin((s16)((120 - msg->ex_time_a) * 0x444));
                    sprite.color_add.b = sprite.color_add.g = sprite.color_add.r = (u8)(s32)(255.0f * s);
                } else if (msg->ex_time_a < 8) {
                    alpha = (f32)msg->ex_time_a * 0.125f;
                    sprite.alpha = alpha;
                    sprite.scale_y = sprite.scale_y * alpha;
                    sprite.scale_x = sprite.scale_x * (3.0f - 1.5f * alpha);
                }
                sprite_put(&sprite);
            }
        }
    }
    if (msg->lap_timer != 0 && (g_enemy_ctrl_work.screen_flags[player] & 0x01000000u)) {
        /* the lap time: fades in over 15 frames, stays, fades out over the last 15 */
        if (msg->lap_timer > 75) {
            t = (f32)(90 - msg->lap_timer) / 15.0f;
            alpha = 0.5f * t;
        } else if (msg->lap_timer < 15) {
            t = (f32)msg->lap_timer / 15.0f;
            alpha = 0.5f * t;
        } else {
            alpha = 0.5f;
            t = 1.0f;
        }
        font_print_set_font(10);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        scale_y = (camera_get_view_num() == 1) ? 1.0f : 0.8f;
        font_print_set_scale(t * ((camera_get_view_num() == 1) ? 1.0f : 0.8f), scale_y);
        font_print_set_alpha(alpha);
        pos_y = sprite_viewport_y(300.0f);
        font_print_set_pos(sprite_viewport_x(320.0f), pos_y);
        time = msg->lap_time;
        font_printf("%02d<%02d=%03d", (s32)((time >> 20) & 0xFF), (s32)((time >> 12) & 0xFF), (s32)(time & 0xFFF));
    }
    if (msg->gap_timer != 0 && (g_enemy_ctrl_work.screen_flags[player] & 0x00400000u)) {
        race_msg_draw_gap(msg);
    } else {
        msg->flags &= ~(RACE_MSG_FLAG_LAP_GAP | RACE_MSG_FLAG_LEAD_GAP);
    }
    t = (f32)msg->lap_timer / 15.0f;
    if (t > 1.0f) {
        t = 1.0f;
    }
    msg->progress = (f32)msg->lap - t;
    font_print_set_fit_viewport(0);
}

/* The messages of a player. */
/* @orig main_rel 0x0015F618 */
RaceMsg* race_msg_get(s32 player) { return &s_race_msg[player]; }
