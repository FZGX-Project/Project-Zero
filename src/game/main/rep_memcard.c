/* rep_memcard.c - the replay memory card menu, the TV caption player of the interview and the arcade course
 * tables (main.rel); see rep_memcard.h. */
/* Subsystem document: docs/game/saves.md */
/* clang-format off */
#include "game.h"
#include "main/rep_memcard.h"
#include "main/_prolog.h"
#include "main/memcard.h"
#include "main/bitmap.h"
#include "main/ranking.h"
#include "main/font.h"
#include "main/spline.h"
#include "main/driver.h"
#include "dol/osalloc.h"
#include "dol/util.h"
#include "interview/interview.h"
/* clang-format on */

#define REP_MEMCARD_FILE "rep_memcard.c"

/* The bitmap heap the menu loads its bitmaps into (the machine names of the replay entries). */
#define REP_MEMCARD_BITMAP_HEAP 2

/* Priority level of "RepMemcardEvent". */
#define REP_MEMCARD_EVENT_LEVEL 18

static void rep_memcard_event(void* arg);
static void rep_memcard_state_init(void);
static void rep_memcard_state_wait(void);
static void rep_memcard_state_action_init(void);
static void rep_memcard_state_action(void);
static void rep_memcard_state_finish(void);
static void tv_caption_step(void);
static const char* tv_caption_command(const char* p);

/* ---- .rodata 0xD5B8-0xD8C7: the arcade course tables (read only by the sel module) ------------------- */

/* 0xD5B8 */
const u8 g_ax_course_laps[AX_COURSE_NUM][6] = {
    {8, 10, 15, 20, 30, 40}, {6, 8, 10, 15, 20, 30}, {4, 6, 8, 10, 15, 20},
    {3, 5, 7, 9, 10, 15},    {3, 5, 7, 9, 10, 15},   {3, 5, 7, 9, 10, 15},
};
/* 0xD5DC */
const AxCourseTimes g_ax_course_times[AX_COURSE_NUM][AX_COURSE_TIMES_NUM] = {
    {
        {{70, 75, 125, 175, 275, 375, 22, 0, 0, 0, 2}},
        {{70, 75, 125, 175, 275, 375, 21, 0, 0, 0, 2}},
        {{70, 75, 125, 175, 275, 375, 20, 0, 0, 0, 2}},
        {{70, 75, 125, 175, 275, 375, 19, 0, 0, 0, 2}},
        {{70, 75, 125, 175, 275, 375, 18, 0, 0, 0, 2}},
    },
    {
        {{70, 85, 100, 150, 200, 300, 25, 0, 0, 0, 2}},
        {{70, 85, 100, 150, 200, 300, 24, 0, 0, 0, 2}},
        {{70, 85, 100, 150, 200, 300, 23, 0, 0, 0, 2}},
        {{70, 85, 100, 150, 200, 300, 22, 0, 0, 0, 2}},
        {{70, 85, 100, 150, 200, 300, 20, 0, 0, 0, 2}},
    },
    {
        {{60, 70, 90, 100, 120, 150, 44, 0, 0, 0, 2}},
        {{60, 70, 90, 100, 120, 150, 42, 0, 0, 0, 2}},
        {{60, 70, 90, 100, 120, 150, 40, 0, 0, 0, 2}},
        {{60, 70, 90, 100, 120, 150, 38, 0, 0, 0, 2}},
        {{60, 70, 90, 100, 120, 150, 36, 0, 0, 0, 2}},
    },
    {
        {{60, 85, 110, 135, 150, 215, 30, 21, 0, 0, 3}},
        {{60, 85, 110, 135, 150, 215, 29, 20, 0, 0, 3}},
        {{60, 85, 110, 135, 150, 215, 28, 19, 0, 0, 3}},
        {{60, 85, 110, 135, 150, 215, 27, 18, 0, 0, 3}},
        {{60, 85, 110, 135, 150, 215, 26, 17, 0, 0, 3}},
    },
    {
        {{60, 120, 165, 210, 235, 350, 28, 30, 25, 0, 4}},
        {{60, 120, 165, 210, 235, 350, 27, 29, 24, 0, 4}},
        {{60, 120, 165, 210, 235, 350, 26, 28, 23, 0, 4}},
        {{60, 120, 165, 210, 235, 350, 25, 27, 22, 0, 4}},
        {{60, 120, 165, 210, 235, 350, 24, 26, 21, 0, 4}},
    },
    {
        {{60, 131, 191, 251, 281, 431, 34, 34, 28, 0, 5}},
        {{60, 131, 191, 251, 281, 431, 33, 33, 27, 0, 5}},
        {{60, 131, 191, 251, 281, 431, 32, 32, 26, 0, 5}},
        {{60, 131, 191, 251, 281, 431, 31, 31, 25, 0, 5}},
        {{60, 131, 191, 251, 281, 431, 30, 30, 24, 0, 5}},
    },
};
/* 0xD870 */
const u32 g_ax_course_target_times[AX_COURSE_NUM] = {0x20C000, 0x219000, 0x21C000, 0x21A000, 0x32A000, 0x40D000};
/* 0xD888 */
const u32 g_ax_course_booster_points[AX_COURSE_NUM][2] = {{30, 10}, {25, 10}, {15, 10}, {15, 10}, {20, 10}, {25, 10}};
/* 0xD8B8 */
const u16 g_ax_course_top_speed_bases[8] = {1700, 1600, 1600, 1500, 1500, 0, 0, 0};

/* ---- .data 0x49A18-0x49AD7 ------------------------------------------------------------------------- */

/* 0x49A18: the state functions, indexed by REP_MEMCARD_*. */
static void (*const s_state_funcs[REP_MEMCARD_STATE_NUM])(void) = {
    rep_memcard_state_init, rep_memcard_state_wait, rep_memcard_state_action_init, rep_memcard_state_action,
    rep_memcard_state_finish,
};
/* 0x49A94 (the strings at 0x49A2C-0x49A93) */
const char* const g_rep_memcard_state_names[REP_MEMCARD_STATE_NUM] = {
    "REP_MEMCARD_INIT", "REP_MEMCARD_WAIT", "REP_MEMCARD_ACTION_INIT", "REP_MEMCARD_ACTION", "REP_MEMCARD_FINISH",
};
/* 0x49AA8: id of "RepMemcardEvent" (-1: none). */
static s32 s_event_id = -1;
/* 0x49AAC: the previous state (written, never read; global so that the port compiles without warnings). */
s32 g_rep_memcard_state_prev = REP_MEMCARD_NONE;
/* 0x49AB0: the current state. */
static s32 s_state = REP_MEMCARD_NONE;
/* 0x49AB4: the state requested for the next run of the event (-1: none). */
static s32 s_state_next = REP_MEMCARD_NONE;

/* ---- .bss 0x8ED90-0x8EF1F -------------------------------------------------------------------------- */

/* 0x8ED90: the kept replay (g_main_heap): the stream of the race just run, or the replay just loaded. */
static void* s_replay;
/* 0x8ED94: its size in bytes. */
static u32 s_replay_size;
/* 0x8ED98: a buffer the ACTION state frees when set; nothing sets it (rep_memcard_init clears it). */
static void* s_action_buffer;
/* 0x8ED9C: the event list of "RepMemcardEvent". */
static struct EventList* s_event_list;
/* 0x8EDA0: the player left the browser without choosing an entry. */
static u8 s_cancelled;
/* 0x8EDA4: the file browser (0x48 bytes, 4 bytes unused behind it). */
static MemcardBrowser s_browser;
/* 0x8EDF0: the TV caption player. */
static TvCaption s_caption;

/* ---- the replay memory card menu ------------------------------------------------------------------- */

/* game.c, replay_mode.c: adds the replay memory card menu's event ("RepMemcardEvent") to `list`, with no state
 * and no kept replay, and sets up the memory card lists. */
/* @orig main_rel 0x00154708 */
void rep_memcard_init(struct EventList* list) {
    s_event_list = list;
    s_event_id = -1;
    event_set_list(list);
    s_event_id = event_add("RepMemcardEvent", rep_memcard_event, NULL, REP_MEMCARD_EVENT_LEVEL);
    g_rep_memcard_state_prev = REP_MEMCARD_NONE;
    s_state = REP_MEMCARD_NONE;
    s_state_next = REP_MEMCARD_NONE;
    s_cancelled = 0;
    s_action_buffer = NULL;
    s_replay = NULL;
    s_replay_size = 0;
    memcard_lists_init();
}

/* "RepMemcardEvent": carries out a requested state change, then runs the current state. */
/* @orig main_rel 0x00154798 */
static void rep_memcard_event(void* arg) {
    s32 next;

    (void)arg;
    next = s_state_next;
    if (next >= 0) {
        s_state_next = REP_MEMCARD_NONE;
        g_rep_memcard_state_prev = s_state;
        s_state = next;
    }
    if (s_state >= 0) {
        s_state_funcs[s_state]();
    }
}

/* game.c, replay_mode.c: ends the replay memory card menu: frees the memory card lists and the kept replay,
 * and kills its event. */
/* @orig main_rel 0x001547FC */
void rep_memcard_exit(void) {
    memcard_lists_free();
    if (s_replay != NULL) {
        alloc_free(g_main_heap, s_replay, REP_MEMCARD_FILE, 115);
        s_replay = NULL;
        s_replay_size = 0;
    }
    g_rep_memcard_state_prev = REP_MEMCARD_NONE;
    s_state = REP_MEMCARD_NONE;
    s_state_next = REP_MEMCARD_NONE;
    if (s_event_id != -1) {
        event_set_list(s_event_list);
        event_kill(s_event_id);
        s_event_list = NULL;
        s_event_id = -1;
    }
}

/* REP_MEMCARD_INIT: replays only; after a race SAVE and ERASE, in the replay mode LOAD and ERASE. */
/* @orig main_rel 0x001548A8 */
static void rep_memcard_state_init(void) {
    memcard_lists_init();
    memcard_browser_init(&s_browser);
    s_browser.types = 1u << MEMCARD_FILE_REPLAY;
    if (g_game_mode == MD_REPLAY) {
        s_browser.actions = MEMCARD_ACTION_LOAD | MEMCARD_ACTION_ERASE;
    } else {
        s_browser.actions = MEMCARD_ACTION_SAVE | MEMCARD_ACTION_ERASE;
    }
    if (g_game_mode != MD_GAME) {
        bitmap_heap_create(REP_MEMCARD_BITMAP_HEAP);
        bitmap_pool_open(BITMAP_POOL_CARNAME, 0);
    }
    s_state_next = REP_MEMCARD_WAIT;
}

/* REP_MEMCARD_WAIT */
/* @orig main_rel 0x00154930 */
static void rep_memcard_state_wait(void) {
    s8 result = (s8)memcard_browser_update(&s_browser);

    if (result == 0) {
        /* an entry was chosen */
        s_state_next = REP_MEMCARD_ACTION_INIT;
    } else if (result == 1) {
        /* cancelled */
        s_state_next = REP_MEMCARD_FINISH;
        s_cancelled = 1;
        bitmap_pool_close(BITMAP_POOL_CARNAME);
        bitmap_heap_destroy(REP_MEMCARD_BITMAP_HEAP);
    } else {
        memcard_browser_draw(&s_browser);
    }
}

/* REP_MEMCARD_ACTION_INIT: the kept replay is the data to save. */
/* @orig main_rel 0x001549B8 */
static void rep_memcard_state_action_init(void) {
    s_browser.data = s_replay;
    s_browser.data_size = s_replay_size;
    s_browser.type = MEMCARD_FILE_REPLAY;
    memcard_browser_action_start(&s_browser);
    s_state_next = REP_MEMCARD_ACTION;
}

/* REP_MEMCARD_ACTION: once the card is idle: after SAVE the menu ends; after LOAD the loaded replay replaces
 * the kept one and the menu ends; after ERASE back to the browser. */
/* @orig main_rel 0x00154A08 */
static void rep_memcard_state_action(void) {
    void* copy;

    if (memcard_get_busy() != 0) {
        return;
    }
    if (s_action_buffer != NULL) {
        alloc_free(g_main_heap, s_action_buffer, REP_MEMCARD_FILE, 205);
    }
    if (s_browser.action == MEMCARD_ACTION_SAVE) {
        memcard_lists_free();
        memcard_browser_exit();
        s_state_next = REP_MEMCARD_FINISH;
    } else if (s_browser.action == MEMCARD_ACTION_LOAD) {
        /* (s_replay is not cleared here: if nothing was loaded it is left dangling; in the replay mode it is
         * NULL at this point, rep_memcard_init cleared it) */
        if (s_replay != NULL) {
            alloc_free(g_main_heap, s_replay, REP_MEMCARD_FILE, 218);
        }
        if (s_browser.data_size != 0) {
            copy = alloc_calloc(g_main_heap, s_browser.data_size, REP_MEMCARD_FILE, 223);
            mem_copy_fast(copy, s_browser.data, s_browser.data_size);
            memcard_lists_free();
            if (s_browser.data != NULL) {
                alloc_free(g_main_heap, s_browser.data, REP_MEMCARD_FILE, 233);
                s_browser.data = NULL;
            }
            s_replay = alloc_calloc(g_main_heap, s_browser.data_size, REP_MEMCARD_FILE, 238);
            s_replay_size = s_browser.data_size;
            s_browser.data_size = 0;
            mem_copy_fast(s_replay, copy, s_replay_size);
            alloc_free(g_main_heap, copy, REP_MEMCARD_FILE, 249);
        }
        s_state_next = REP_MEMCARD_FINISH;
        memcard_browser_exit();
    } else if (s_browser.action == MEMCARD_ACTION_ERASE) {
        memcard_browser_action_end(&s_browser);
        s_state_next = REP_MEMCARD_WAIT;
    }
}

/* REP_MEMCARD_FINISH: a loaded replay stays kept for rep_memcard_take_replay. */
/* @orig main_rel 0x00154BE4 */
static void rep_memcard_state_finish(void) {
    if ((u8)s_browser.action != MEMCARD_ACTION_LOAD && s_replay != NULL) {
        alloc_free(g_main_heap, s_replay, REP_MEMCARD_FILE, 269);
        s_replay = NULL;
        s_replay_size = 0;
    }
    memcard_lists_free();
    bitmap_pool_close(BITMAP_POOL_CARNAME);
    bitmap_heap_destroy(REP_MEMCARD_BITMAP_HEAP);
    g_rep_memcard_state_prev = REP_MEMCARD_NONE;
    s_state = REP_MEMCARD_NONE;
    s_state_next = REP_MEMCARD_NONE;
}

/* game.c, replay_mode.c: 1 while the replay memory card menu runs or a state change is pending, 0 once it
 * reached REP_MEMCARD_FINISH. */
/* @orig main_rel 0x00154C84 */
s32 rep_memcard_is_busy(void) {
    /* A FINISH state is treated as done, so the menu is not busy. */
    if (s_state == REP_MEMCARD_FINISH) {
        return 0;
    }
    /* Otherwise busy while a state is active or one is queued. */
    if (s_state != REP_MEMCARD_NONE || s_state_next != REP_MEMCARD_NONE) {
        return 1;
    }
    return 0;
}

/* game.c, replay_mode.c: the state the event switches to at its next run (both pass 0, REP_MEMCARD_INIT,
 * which starts the menu). */
/* @orig main_rel 0x00154CC4 */
void rep_memcard_set_state(s32 state) {
    s_state_next = state;
}

/* replay.c (once the stream of the race is written): keeps a copy of the `size` bytes at src as the kept
 * replay, replacing the old one. */
/* @orig main_rel 0x00154CD0 */
void rep_memcard_set_replay(const void* src, u32 size) {
    if (s_replay != NULL) {
        alloc_free(g_main_heap, s_replay, REP_MEMCARD_FILE, 303);
        s_replay = NULL;
        s_replay_size = 0;
    }
    s_replay = alloc_calloc(g_main_heap, size, REP_MEMCARD_FILE, 307);
    mem_copy_fast(s_replay, src, size);
    s_replay_size = size;
}

/* replay_mode.c: copies the kept replay to dst and frees it; 0 when there is none or dst is NULL, else 1. */
/* @orig main_rel 0x00154D84 */
s32 rep_memcard_take_replay(void* dst) {
    if (s_replay == NULL) {
        return 0;
    }
    if (dst == NULL) {
        return 0;
    }
    mem_copy_fast(dst, s_replay, s_replay_size);
    alloc_free(g_main_heap, s_replay, REP_MEMCARD_FILE, 319);
    s_replay = NULL;
    s_replay_size = 0;
    return 1;
}

/* replay_mode.c: nonzero when the player left the card browser without choosing an entry. */
/* @orig main_rel 0x00154E24 */
u8 rep_memcard_is_cancelled(void) {
    return s_cancelled;
}

/* memcard.c, replay_mode.c: the kept replay, and its size in bytes in *size. */
/* @orig main_rel 0x00154E34 */
void* rep_memcard_get_replay(s32* size) {
    *size = (s32)s_replay_size;
    return s_replay;
}

/* ---- the TV caption player ------------------------------------------------------------------------- */

/* interview.c: resets the caption player (position (80, 385), scale 1, line gap 0.5, a character every
 * 2 frames); not English until the interview says otherwise. */
/* @orig main_rel 0x00154E4C */
void tv_caption_init(void) {
    memset(&s_caption, 0, sizeof(s_caption));
    s_caption.talk = NULL;
    s_caption.scale = 1.0f;
    s_caption.speed = 2;
    /* clear the flag bit that nothing else uses */
    s_caption.flags &= ~TV_CAPTION_FLAG_00000002;
    s_caption.text = NULL;
    s_caption.x = 80;
    s_caption.y = 385;
    s_caption.line_gap = 0.5f;
    tv_caption_set_not_english();
}

/* interview.c: starts the caption script of `talk` from its first character, with the shown text cleared. */
/* @orig main_rel 0x00154ED0 */
void tv_caption_start(struct InterviewTalk* talk) {
    tv_caption_clear();
    s_caption.talk = talk;
    s_caption.text = talk->text;
    s_caption.frame = 0;
    s_caption.wait = 0;
}

/* interview.c, tv_caption_start, tv_caption_command ("\l"): clears the shown caption text. */
/* @orig main_rel 0x00154F1C */
void tv_caption_clear(void) {
    s_caption.pos = 0;
    s_caption.column = 0;
    s_caption.line = 0;
    memset(s_caption.buf, 0, sizeof(s_caption.buf));
    s_caption.buf[0] = '\0';
}

/* interview.c: the caption text position (font_print_set_pos). */
/* @orig main_rel 0x00154F74 */
void tv_caption_set_pos(s32 x, s32 y) {
    s_caption.x = x;
    s_caption.y = y;
}

/* interview.c: the caption line gap, as a part of the line height. */
/* @orig main_rel 0x00154F88 */
void tv_caption_set_line_gap(f32 line_gap) {
    s_caption.line_gap = line_gap;
}

/* interview.c: frames per caption character. */
/* @orig main_rel 0x00154F98 */
void tv_caption_set_speed(s32 frames_per_char) {
    s_caption.speed = frames_per_char;
}

/* tv_caption_init, interview.c (languages other than English): sets TV_CAPTION_FLAG_NOT_ENGLISH;
 * nothing reads it. */
/* @orig main_rel 0x00154FA8 */
void tv_caption_set_not_english(void) {
    s_caption.flags |= TV_CAPTION_FLAG_NOT_ENGLISH;
}

/* interview.c (English): clears TV_CAPTION_FLAG_NOT_ENGLISH; nothing reads it. */
/* @orig main_rel 0x00154FC0 */
void tv_caption_clear_not_english(void) {
    s_caption.flags &= ~TV_CAPTION_FLAG_NOT_ENGLISH;
}

/* Counts the frame, adds a character every `speed` frames once the wait is over and prints the text (the
 * caller sets the font state up; the text is the format of font_printf_ruby). */
/* @orig main_rel 0x00154FD8 */
void tv_caption_update(void) {
    f32 height;
    s32 lines;

    if (!(s_caption.flags & TV_CAPTION_FLAG_PAUSED)) {
        s_caption.frame++;
        if (s_caption.wait != 0) {
            s_caption.wait--;
        }
    }
    if (s_caption.wait <= 0 && s_caption.frame % s_caption.speed == 0) {
        tv_caption_step();
    }
    font_print_set_pos((f32)s_caption.x, (f32)s_caption.y);
    font_print_set_scale(s_caption.scale, s_caption.scale);
    font_print_set_shadow();
    height = font_get_text_height(s_caption.buf);
    lines = font_get_line_count(s_caption.buf);
    font_print_set_gap(0.0f, height / (f32)lines * s_caption.line_gap);
    if (progress_get_captions() != 0) {
        font_printf_ruby(s_caption.buf);
    }
    font_print_clear_shadow();
}

/* Moves the next character of the script (two bytes for a Shift-JIS character, a whole "[...]" group at
 * once) into the buffer, or carries out a "\" command. No bounds check on the buffer (as on the console). */
/* @orig main_rel 0x00155120 */
static void tv_caption_step(void) {
    const char* text = s_caption.text;
    u8 c = (u8)text[0];
    u8 c2;

    if (c == '\0') {
        return;
    }
    switch (c) {
        case '\n':
            s_caption.text = text + 1;
            s_caption.column++;
            s_caption.buf[s_caption.pos] = '\n';
            break;
        case '\\':
            s_caption.text = tv_caption_command(text + 1);
            break;
        case '[':
            print_locate(20, 20);
            while ((c = (u8)*s_caption.text) != ']') {
                if (!(c & 0x80)) {
                    s_caption.text++;
                    s_caption.column++;
                    s_caption.buf[s_caption.pos] = (char)c;
                } else {
                    c2 = (u8)s_caption.text[1];
                    s_caption.text += 2;
                    s_caption.column += 2;
                    s_caption.buf[s_caption.pos] = (char)c;
                    s_caption.buf[s_caption.pos + 1] = (char)c2;
                }
                s_caption.pos = s_caption.line * TV_CAPTION_LINE_LEN + s_caption.column;
            }
            s_caption.text++;
            s_caption.column++;
            s_caption.buf[s_caption.pos] = (char)c;
            s_caption.pos = s_caption.line * TV_CAPTION_LINE_LEN + s_caption.column;
            break;
        default:
            if (!(c & 0x80)) {
                s_caption.text++;
                s_caption.column++;
                s_caption.buf[s_caption.pos] = (char)c;
            } else {
                c2 = (u8)s_caption.text[1];
                s_caption.text += 2;
                s_caption.column += 2;
                s_caption.buf[s_caption.pos] = (char)c;
                s_caption.buf[s_caption.pos + 1] = (char)c2;
            }
            break;
    }
    s_caption.pos = s_caption.line * TV_CAPTION_LINE_LEN + s_caption.column;
}

/* Skips the number of a command ("\s", "\t", "\w"): digits and dots. */
static const char* tv_caption_skip_number(const char* p) {
    while ((*(const u8*)p >= '0' && *(const u8*)p <= '9') || *(const u8*)p == '.') {
        p++;
    }
    return p;
}

/* Carries out the command at `p` (behind the "\"); returns the script position behind it. */
/* @orig main_rel 0x0015530C */
static const char* tv_caption_command(const char* p) {
    f32 value;
    s32 frame;
    s32 number;

    switch ((u8)*p) {
        case 'l':
            /* clear (tv_caption_clear inlined) */
            p++;
            tv_caption_clear();
            break;
        case 'w':
            /* wait <seconds> */
            p++;
            value = (f32)atof(p);
            p = tv_caption_skip_number(p);
            s_caption.wait = (s16)(s32)(60.0f * value);
            break;
        case 't':
            /* wait until frame <n> of the talk */
            p++;
            frame = atoi(p);
            p = tv_caption_skip_number(p);
            frame -= s_caption.frame;
            if (frame < 0) {
                s_caption.wait = 0;
            } else {
                s_caption.wait = frame;
            }
            break;
        case 'p':
            /* a number is read and not used */
            number = 0;
            p++;
            while (*(const u8*)p >= '0' && *(const u8*)p <= '9') {
                if (number != 0) {
                    number *= 10;
                }
                number = *(const u8*)p + number - '0';
                p++;
            }
            (void)number;
            break;
        case 's':
            /* text scale <scale> */
            p++;
            value = (f32)atof(p);
            p = tv_caption_skip_number(p);
            s_caption.scale = value;
            break;
        default:
            p++;
            break;
    }
    return p;
}
