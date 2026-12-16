/* reset.c - the console reset (main.rel): reset button / pad combination watch and the restart. */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "main/reset.h"
#include "dol/main.h"
#include "dol/steering.h"
#include "dol/main_data.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/sound.h"
#include "main/spline.h"
/* clang-format on */

/* Bytes of the OS save region (the area OSResetSystem keeps intact for the restarted game). */
#define RESET_SAVE_REGION_SIZE 0x20

/* Reset state (s_reset). */
typedef struct ResetState {
    /* 0x00 */ u8 requested;   /* a reset was asked for (reset_watch_input, reset_now) */
    /* 0x01 */ u8 unk_01;      /* also starts the reset in reset_check; never set in this game */
    /* 0x02 */ u8 in_progress; /* the restart has begun (the screen is black) */
    /* 0x04 */ BOOL (*confirm)(void); /* when set, the reset only goes on if it returns non-zero;
                                         never set in this game */
    /* 0x08 */ u8 reset_code;     /* RESET_CODE_*, for OSResetSystem */
    /* 0x09 */ u8 button_pressed; /* the reset button went down (cleared when the request is dropped) */
    /* 0x0A */ u8 hold_frames;    /* reads the pad combination was held for; 0xFF after the button */
} ResetState; /* size = 0x10 (console) */

static ResetState s_reset;

/* port: the console keeps 0x80700000-0x8070001F (main memory) across the reset; a static buffer of
 * the program plays that role (its address is passed to OSSetSaveRegion). */
static u8 s_reset_save_region[RESET_SAVE_REGION_SIZE];

/* The restart itself (inlined into reset_check and reset_now): waits until no memory card write
 * is running, blanks the screen, shuts down memory card, steering wheel, sound and video, keeps
 * g_reboot_flags in the save region and restarts the game. */
static inline void reset_perform(void) {
    if (memcard_is_writing() != 0 || s_reset.in_progress != 0) {
        return;
    }
    s_reset.in_progress = 1;
    VIWaitForRetrace();
    VISetBlack(TRUE);
    if (s_reset.confirm != NULL && s_reset.confirm() == 0) {
        return;
    }
    memcard_reset_recover();
    rumble_stop_all();
    steer_shutdown();
    sound_close();
    sound_quit();
    av_set_gp_timeout_func(NULL);
    av_wait_draw_done();
    av_swap_buffers();
    OSSetSaveRegion(s_reset_save_region, s_reset_save_region + sizeof(s_reset_save_region));
    memset(s_reset_save_region, 0, sizeof(s_reset_save_region));
    memcpy(s_reset_save_region, g_reboot_flags, sizeof(g_reboot_flags));
    s_reset.requested = 0;
    OSResetSystem(OS_RESET_RESTART, s_reset.reset_code, FALSE);
    GAME_PANIC_AT("reset.c", 118, "NANDEYANEN!?\n");
}

/* Restarts the game if a reset was requested. Polled by the main loop and by long waits. */
/* @orig main_rel 0x000D3214 */
void reset_check(void) {
    if (s_reset.requested != 0 || s_reset.unk_01 != 0) {
        reset_perform();
    }
}

/* Called with the four pads after every pad read: a press and release of the reset button, or
 * RESET_PAD_BUTTONS held on one port for more than RESET_HOLD_FRAMES reads, requests a reset. While
 * the progressive-scan prompt is shown (and no disc error screen waits) the request restarts the
 * prompt instead. */
/* @orig main_rel 0x000D332C */
void reset_watch_input(const PADStatus* status) {
    s32 i;

    if (s_reset.button_pressed == 1 && !OSGetResetSwitchState()) {
        s_reset.hold_frames = 0xFF;
        s_reset.reset_code = RESET_CODE_BUTTON;
    } else {
        s_reset.reset_code = RESET_CODE_PAD;
    }
    if (OSGetResetSwitchState()) {
        s_reset.button_pressed = 1;
    }
    if (s_reset.hold_frames > RESET_HOLD_FRAMES) {
        s_reset.requested = 1;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if ((status[i].button & RESET_PAD_BUTTONS) == RESET_PAD_BUTTONS) {
            s_reset.hold_frames++;
            break;
        }
    }
    if (i == PAD_MAX_CONTROLLERS) {
        s_reset.hold_frames = 0;
    }
    if (s_reset.requested != 0 && prog_prompt_is_shown() && !dvderr_is_in_wait_func()) {
        s_reset.requested = 0;
        s_reset.button_pressed = 0;
        s_reset.hold_frames = 0;
        if (!prog_prompt_is_restarting()) {
            prog_prompt_restart();
        }
    }
}

/* Requests a reset and restarts the game at once (if no memory card write is running). */
/* @orig main_rel 0x000D3474 */
void reset_now(void) {
    s_reset.requested = 1;
    reset_perform();
}

/* Non-zero while a reset is requested (pad reads and sound stop then). */
/* @orig main_rel 0x000D357C */
u8 reset_is_requested(void) { return s_reset.requested; }
