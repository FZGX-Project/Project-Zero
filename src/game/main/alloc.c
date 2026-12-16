/* alloc.c - delayed-free countdown, screen fade, debug word / flags and DIP switch tables (main.rel).
 * The heap / allocation wrappers of this source file (main_rel 0x4404-0x48E8, alloc_use_game_heap ..
 * alloc_ext_mem_bottom) are attributed to alloc by tools/decomp/unit_overrides.csv, but their code,
 * data and declarations are still in _prolog.c / _prolog.h (see alloc.h). */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "main/alloc.h"
#include "main/_prolog.h"
#include "main/game_c.h"
#include "main/replay.h"
#include "dol/screen2d.h"
/* clang-format on */

/* ------------------------------------------------------------------------------------------------
 * Screen fade
 * --------------------------------------------------------------------------------------------- */

/* FadeCtrl.flags */
#define FADE_FLAG_ACTIVE 0x01 /* the fade_ctrl event runs */
#define FADE_FLAG_IN 0x02     /* towards clear (fade_start with fade_in != 0) */
#define FADE_FLAG_OUT 0x04    /* towards covered */

/* Overlay level of FadeCtrl.start_level that means fully covered (1.0f). */
#define FADE_LEVEL_MAX 0xFFFF

/* State of the screen fade; also the argument of its "fade_ctrl" event. */
typedef struct FadeCtrl {
    /* 0x00 */ u8 frames;        /* length of the fade */
    /* 0x01 */ u8 counter;       /* frames done */
    /* 0x02 */ u8 step;          /* added to counter per update (always 1) */
    /* 0x03 */ u8 flags;         /* FADE_FLAG_* */
    /* 0x04 */ u16 start_level;  /* overlay level the fade started from (0..FADE_LEVEL_MAX); the
                                    level it ended at once it is over */
    /* 0x06 */ s16 event_id;     /* the fade_ctrl event, -1: none */
    /* 0x08 */ GXColor color;    /* overlay colour of this fade */
    /* 0x0C */ EventList* list;  /* event list the fade_ctrl event runs in */
} FadeCtrl;                      /* size = 0x10 (console) */

/* s_fade_next_color (s_fade_next_color): colour set by fade_set_color, taken over by the fade when the
 * screen becomes fully clear. */
static GXColor s_fade_next_color = {0x00, 0x00, 0x00, 0xFF};

/* s_fade (s_fade) */
static FadeCtrl s_fade = {0, 0, 0, 0, 0, -1, {0x00, 0x00, 0x00, 0xFF}, NULL};

/* ------------------------------------------------------------------------------------------------
 * Debug word, debug flags
 * --------------------------------------------------------------------------------------------- */

/* s_debug_word (s_debug_word): the word kept in the debug memory card file; nothing else in the
 * retail program reads it (probably the DIP switch word of the debug build). */
static u32 s_debug_word;

/* g_debug_flags (g_debug_flags): see alloc.h. */
u32 g_debug_flags;

/* s_debug_timer (s_debug_timer, an 8-byte object of which only the first word is used): counted
 * down by debug_frame_update; never set in the retail program. */
static u32 s_debug_timer;

/* s_debug_word_card (s_debug_word_card, 0x20-byte object on the console because of its 32-byte
 * alignment): the debug word last read from / written to the card. */
static u32 s_debug_word_card;

/* g_alloc_check (g_alloc_check): see alloc.h. */
u32 g_alloc_check[2];

/* ------------------------------------------------------------------------------------------------
 * DIP switch tables (.data 0x2CF8-0x32A7; unused by code)
 * --------------------------------------------------------------------------------------------- */

/* gap_04_00002ECC_data (the strings lbl_1_data_2CF8 .. lbl_1_data_2EC0) */
const char* const g_dip_switch_names[DIP_SWITCH_NUM] = {
    "DIP_DEBUG",       "DIP_DISP",        "DIP_PERF",        "DIP_NO_PERF",    "DIP_DISP_COLI",
    "DIP_DISP_LAP",    "DIP_CARID_DISP",  "DIP_EN_LINE",     "DIP_LINE_DISP",  "DIP_NO_RACE_SEQ",
    "DIP_NO_DEAD",     "DIP_NO_DAMAGE",   "DIP_AUTODRIVE",   "DIP_NO_BG",      "DIP_NO_SCREFC",
    "DIP_EFFECT_MAX",  "DIP_CPU_MAX",     "DIP_EMBLEM_USE",  "DIP_NO_DISP_IMM", "DIP_NO_EFFECT",
    "DIP_FONT_OFF",    "DIP_SPR_OFF",     "DIP_CAR_LOD",     "DIP_CAR_NODISP", "DIP_CAR_MAXSIZE",
    "DIP_MIPMAP_DISP", "DIP_MASK_MIPMAP", "DIP_PHYS_DEBUG",  "DIP_PHYS_NODISP", "DIP_SEL_DEVELOP",
    "DIP_CAM_CTRL",    "DIP_FOR_PUB",
};

/* .data 0x3224 (inside lbl_1_data_3210; the strings lbl_1_data_2F4C .. lbl_1_data_3210), Shift-JIS */
const char* const g_dip_switch_descs[DIP_SWITCH_NUM] = {
    /* デバッグを有効にする */
    "\x83" "f\x83o\x83" "b\x83O\x82\xF0\x97L\x8C\xF8\x82\xC9\x82\xB7\x82\xE9",
    /* デバッグ表示を行う */
    "\x83" "f\x83o\x83" "b\x83O\x95\\\x8E\xA6\x82\xF0\x8Ds\x82\xA4",
    /* パフォーマンスモニタ常に表示 */
    "\x83p\x83t\x83H\x81[\x83}\x83\x93\x83X\x83\x82\x83j\x83^\x8F\xED\x82\xC9\x95\\\x8E\xA6",
    /* パフォーマンスモニタ非表示 */
    "\x83p\x83t\x83H\x81[\x83}\x83\x93\x83X\x83\x82\x83j\x83^\x94\xF1\x95\\\x8E\xA6",
    /* コリジョンを表示する */
    "\x83R\x83\x8A\x83W\x83\x87\x83\x93\x82\xF0\x95\\\x8E\xA6\x82\xB7\x82\xE9",
    /* 順位とタイム表示 */
    "\x8F\x87\x88\xCA\x82\xC6\x83^\x83" "C\x83\x80\x95\\\x8E\xA6",
    /* 車番号表示 */
    "\x8E\xD4\x94\xD4\x8D\x86\x95\\\x8E\xA6",
    /* 敵車走行ラインを取得 */
    "\x93G\x8E\xD4\x91\x96\x8Ds\x83\x89\x83" "C\x83\x93\x82\xF0\x8E\xE6\x93\xBE",
    /* 敵車走行ラインを表示 */
    "\x93G\x8E\xD4\x91\x96\x8Ds\x83\x89\x83" "C\x83\x93\x82\xF0\x95\\\x8E\xA6",
    /* レースのシーケンスを行わない */
    "\x83\x8C\x81[\x83X\x82\xCC\x83V\x81[\x83P\x83\x93\x83X\x82\xF0\x8Ds\x82\xED\x82\xC8\x82\xA2",
    /* リタイアしない */
    "\x83\x8A\x83^\x83" "C\x83" "A\x82\xB5\x82\xC8\x82\xA2",
    /* 車体はダメージを受けない */
    "\x8E\xD4\x91\xCC\x82\xCD\x83_\x83\x81\x81[\x83W\x82\xF0\x8E\xF3\x82\xAF\x82\xC8\x82\xA2",
    /* 1P以外の車を自動操縦 */
    "1P\x88\xC8\x8AO\x82\xCC\x8E\xD4\x82\xF0\x8E\xA9\x93\xAE\x91\x80\x8F" "c",
    /* バックグラウンド非表示 */
    "\x83o\x83" "b\x83N\x83O\x83\x89\x83" "E\x83\x93\x83h\x94\xF1\x95\\\x8E\xA6",
    /* スクリーンエフェクトＯＦＦ */
    "\x83X\x83N\x83\x8A\x81[\x83\x93\x83G\x83t\x83" "F\x83N\x83g\x82n\x82" "e\x82" "e",
    /* エフェクトＭＡＸ */
    "\x83G\x83t\x83" "F\x83N\x83g\x82l\x82`\x82w",
    /* ＣＰＵ ＭＡＸ */
    "\x82" "b\x82o\x82t \x82l\x82`\x82w",
    /* 常にエンブレムの負荷をかける */
    "\x8F\xED\x82\xC9\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xCC\x95\x89\x89\xD7\x82\xF0\x82\xA9\x82\xAF\x82\xE9",
    /* 半とう明のみ表示(Debugのみ) */
    "\x94\xBC\x82\xC6\x82\xA4\x96\xBE\x82\xCC\x82\xDD\x95\\\x8E\xA6(Debug\x82\xCC\x82\xDD)",
    /* エフェクトＯＦＦ */
    "\x83G\x83t\x83" "F\x83N\x83g\x82n\x82" "e\x82" "e",
    /* ARAMフォント非表示 */
    "ARAM\x83t\x83H\x83\x93\x83g\x94\xF1\x95\\\x8E\xA6",
    /* スプライト非表示 */
    "\x83X\x83v\x83\x89\x83" "C\x83g\x94\xF1\x95\\\x8E\xA6",
    /* くるまLOD */
    "\x82\xAD\x82\xE9\x82\xDCLOD",
    /* くるま非表示 */
    "\x82\xAD\x82\xE9\x82\xDC\x94\xF1\x95\\\x8E\xA6",
    /* くるま最悪の組合せでLoad */
    "\x82\xAD\x82\xE9\x82\xDC\x8D\xC5\x88\xAB\x82\xCC\x91g\x8D\x87\x82\xB9\x82\xC5Load",
    /* MIPMAPを表示 */
    "MIPMAP\x82\xF0\x95\\\x8E\xA6",
    /* MIPMAP最上位をマスクする */
    "MIPMAP\x8D\xC5\x8F\xE3\x88\xCA\x82\xF0\x83}\x83X\x83N\x82\xB7\x82\xE9",
    /* 物理デバッグ */
    "\x95\xA8\x97\x9D\x83" "f\x83o\x83" "b\x83O",
    /* 物理オブジェ非表示 */
    "\x95\xA8\x97\x9D\x83I\x83u\x83W\x83" "F\x94\xF1\x95\\\x8E\xA6",
    /* 開発中のセレクタに行きます */
    "\x8AJ\x94\xAD\x92\x86\x82\xCC\x83Z\x83\x8C\x83N\x83^\x82\xC9\x8Ds\x82\xAB\x82\xDC\x82\xB7",
    /* CAMコントロール from 2P Pad */
    "CAM\x83R\x83\x93\x83g\x83\x8D\x81[\x83\x8B from 2P Pad",
    /* パブ用DIP（汎用） */
    "\x83p\x83u\x97pDIP\x81i\x94\xC4\x97p\x81j",
};

static void fade_clear(void);
static f32 fade_calc_level(const FadeCtrl* fade);
static void fade_kill(void* arg, s32 reason);
static void fade_ctrl(void* arg);

/* ------------------------------------------------------------------------------------------------
 * Functions
 * --------------------------------------------------------------------------------------------- */

/* Counts down the delayed frees (alloc_free_delayed) once per pass of the main loop and frees each block
 * whose count reaches 0. Caller: main_prolog. */
/* @orig main_rel 0x00004928 */
void alloc_free_delayed_update(void) {
    FreeDelayEntry* entry;
    s32 i;

    entry = g_free_delay_list;
    for (i = FREE_DELAY_NUM; i > 0; i--, entry++) {
        if (entry->ptr != NULL) {
            if (--entry->frames == 0) {
                alloc_free(entry->heap, entry->ptr, "alloc.c", 347); /* (inlined in the original) */
                entry->ptr = NULL;
            }
        }
    }
}

/* Sets the overlay colour the fade takes over when the screen next becomes fully clear (fade_clear). */
/* @orig main_rel 0x000049F0 */
void fade_set_color(const GXColor* color) {
    s_fade_next_color = *color;
}

/* Starts a fade of the screen overlay over frames frames: a fade in (fade_in != 0) towards clear, else out
 * towards covered, run by a "fade_ctrl" event added to list. With a fade_ctrl event still there (fade_stop
 * first) the new fade starts from the level it has reached, else from covered (in) or clear (out). */
/* @orig main_rel 0x00004A00 */
void fade_start(s32 fade_in, u8 frames, EventList* list) {
    EventList* prev;

    if (s_fade.event_id != -1) {
        /* continue from the level the running fade has reached */
        fade_stop();
        s_fade.start_level = (u16)(s32)(65535.0f * fade_calc_level(&s_fade));
    } else if (fade_in != 0) {
        s_fade.start_level = FADE_LEVEL_MAX;
    } else {
        s_fade.start_level = 0;
    }
    s_fade.flags = 0;

    /* no frames: the end level at once, no event */
    if (frames == 0) {
        if (fade_in != 0) {
            fade_clear();
        } else {
            screen2d_set_fade_alpha(1.0f);
        }
        return;
    }

    /* a fade in from below 0x100 or a fade out from above 0xFF00 also ends at once */
    if (fade_in != 0) {
        s_fade.flags |= FADE_FLAG_IN;
        if (s_fade.start_level < 0x100) {
            fade_clear();
            s_fade.start_level = 0;
            return;
        }
    } else {
        s_fade.flags |= FADE_FLAG_OUT;
        if (s_fade.start_level > 0xFF00) {
            screen2d_set_fade_alpha(1.0f);
            s_fade.start_level = FADE_LEVEL_MAX;
            return;
        }
    }

    /* the fade_ctrl event sets the overlay and advances the fade; fade_kill is its kill function */
    s_fade.flags |= FADE_FLAG_ACTIVE;
    s_fade.counter = 0;
    s_fade.step = 1;
    s_fade.frames = frames;
    s_fade.list = list;
    prev = event_set_list(list);
    s_fade.event_id = (s16)event_add("fade_ctrl", fade_ctrl, &s_fade, 0);
    event_set_kill_func(s_fade.event_id, fade_kill);
    event_set_list(prev);
}

/* While a fade runs (FADE_FLAG_ACTIVE), kills its fade_ctrl event in the fade's list: fade_kill then
 * puts the overlay at the fade's end level. */
/* @orig main_rel 0x00004BB0 */
void fade_stop(void) {
    EventList* prev;

    if (s_fade.flags & FADE_FLAG_ACTIVE) {
        prev = event_set_list(s_fade.list);
        event_kill(s_fade.event_id);
        event_set_list(prev);
    }
}

/* Non-zero (FADE_FLAG_ACTIVE) while a fade runs. */
/* @orig main_rel 0x00004C10 */
s32 fade_is_active(void) {
    return s_fade.flags & FADE_FLAG_ACTIVE;
}

/* Frames done / frames of the running fade, limited to 0 .. 1; -1 when no fade runs. */
/* @orig main_rel 0x00004C24 */
f32 fade_get_progress(void) {
    f32 progress;

    if (!(s_fade.flags & FADE_FLAG_ACTIVE)) {
        return -1.0f;
    }
    progress = (f32)s_fade.counter / (f32)s_fade.frames;
    if (progress < 0.0f) {
        return 0.0f;
    }
    if (progress > 1.0f) {
        return 1.0f;
    }
    return progress;
}

/* 1 when the last fade_start was a fade in with frames != 0 (FADE_FLAG_IN), else 0. */
/* @orig main_rel 0x00004CAC */
s32 fade_is_fade_in(void) {
    return (s_fade.flags >> 1) & 1;
}

/* Clears FADE_FLAG_ACTIVE: the fade counts as over; its fade_ctrl event is not killed here. */
/* @orig main_rel 0x00004CC0 */
void fade_end(void) {
    s_fade.flags &= ~FADE_FLAG_ACTIVE;
}

/* Clears the overlay and takes over the colour of fade_set_color. */
/* @orig main_rel 0x00004CD8 */
static void fade_clear(void) {
    screen2d_set_fade_alpha(0.0f);
    s_fade.color = s_fade_next_color;
}

/* Overlay level (0 clear .. 1 covered) of the fade at its current frame. */
/* @orig main_rel 0x00004D14 */
static f32 fade_calc_level(const FadeCtrl* fade) {
    f32 start;
    f32 t;
    u8 frames;

    start = (f32)fade->start_level / 65535.0f;
    /* as in the original: a 60-frame fade reaches its end level after 15 frames (it still lasts 61
     * updates, see fade_ctrl) */
    frames = (fade->frames == 60) ? 15 : fade->frames;
    if (fade->counter > frames) {
        t = 1.0f;
    } else {
        t = (f32)fade->counter / (f32)frames;
    }
    if (fade->flags & FADE_FLAG_IN) {
        return start * (1.0f - t);
    }
    return start + (1.0f - start) * t;
}

/* Kill function of the fade_ctrl event: puts the overlay at the end level of the fade. */
/* @orig main_rel 0x00004DE0 */
static void fade_kill(void* arg, s32 reason) {
    FadeCtrl* fade = arg;

    if (reason == EVENT_KILL_REASON_KILL) {
        fade->flags &= ~FADE_FLAG_ACTIVE;
        if (fade->flags & FADE_FLAG_IN) {
            fade_clear(); /* (inlined in the original) */
        } else {
            screen2d_set_fade_alpha(1.0f);
        }
        fade->event_id = -1;
    }
}

/* The "fade_ctrl" event: sets the overlay for the current frame and advances the fade. */
/* @orig main_rel 0x00004E60 */
static void fade_ctrl(void* arg) {
    FadeCtrl* fade = arg;
    f32 level;

    level = fade_calc_level(fade); /* (inlined in the original) */
    if (0.0f == level) {
        fade_clear(); /* (inlined in the original) */
    } else {
        screen2d_set_fade_color(fade->color);
        screen2d_set_fade_alpha(level);
    }

    fade->counter += fade->step;
    if (fade->counter > fade->frames) {
        fade->flags &= ~FADE_FLAG_ACTIVE;
    }
    if (!(fade->flags & FADE_FLAG_ACTIVE)) {
        fade->event_id = -1;
        fade->start_level = (u16)(s32)(65535.0f * level);
        event_end_self();
    }
}

/* Clears the debug word kept in the debug memory card file. Callers: title_epilog, title_memcard_init,
 * title_prog_update. */
/* @orig main_rel 0x00004FEC */
void debug_word_clear(void) {
    s_debug_word = 0;
}

/* Clears the masks 0x20000000, 0x08000000 and 0xC0000000 of g_debug_flags, counts s_debug_timer down while
 * it is non-zero and, while game_has_replay(), sets g_replay_pad_work.redo_last_frame to whether the game
 * settings have GAME_SETTINGS_FLAG_PAUSED. Caller: main_prolog, once per pass of its main loop. */
/* @orig main_rel 0x00004FFC */
void debug_frame_update(void) {
    GameSettings settings;

    /* three bit-field members cleared one after the other in the original */
    g_debug_flags &= ~0x20000000u;
    g_debug_flags &= ~0x08000000u;
    g_debug_flags &= ~0xC0000000u;
    if (s_debug_timer != 0) {
        s_debug_timer--;
    }
    if (game_has_replay() != 0) {
        game_get_settings(&settings);
        if (settings.flags & 2) {
            g_replay_pad_work.redo_last_frame = 1;
        } else {
            g_replay_pad_work.redo_last_frame = 0;
        }
    }
}

/* Puts the debug word into g_alloc_check[0] for the card; returns 1 and remembers it when it differs from
 * the word last read from / written to the card, else 0. Caller: title_memcard_update. */
/* @orig main_rel 0x0000509C */
s32 debug_word_save_prepare(void) {
    g_alloc_check[0] = s_debug_word;
    if (memcmp(&s_debug_word_card, g_alloc_check, sizeof(u32)) == 0) {
        return 0;
    }
    s_debug_word_card = g_alloc_check[0];
    return 1;
}

/* Takes the word read from the card (g_alloc_check[0]) as the debug word and as the card's word.
 * Caller: title_memcard_update. */
/* @orig main_rel 0x00005104 */
void debug_word_load_apply(void) {
    s_debug_word = g_alloc_check[0];
    s_debug_word_card = g_alloc_check[0];
}
