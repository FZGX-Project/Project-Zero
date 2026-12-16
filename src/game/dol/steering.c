/* steering.c - steering wheel library above the SDK's SI steering functions (main.dol
 * 0x8006AA20-0x8006B92B; see steering.h). */
/* Subsystem document: docs/game/machines.md */
/* clang-format off */
#include "game.h"
#include "dol/steering.h"
#include "dol/steer_force.h"
/* clang-format on */

/* s_steer: the four wheel channels. */
static SteerChannel s_steer[STEER_CHANNELS];

/* s_steer_initialized: steer_init ran (steer_shutdown clears it). */
static s32 s_steer_initialized;

/* port: handles are the channel number + 1 (see SteerHandle). */
#define STEER_HANDLE(chan) ((SteerHandle)((chan) + 1))

/* The channel of a handle that is neither 0 nor -1. port: the console dereferences the handle (an
 * address); natively a handle that names no channel gives NULL. */
static SteerChannel* steer_channel_of(SteerHandle handle) {
    if (handle < 1 || handle > STEER_CHANNELS) {
        return NULL;
    }
    return &s_steer[handle - 1];
}

/* (a - b) / 2 rounded toward zero, clamped to -128..127 (the "pedals" axis). */
static s8 steer_half_diff(u8 a, u8 b) {
    s32 x = ((s32)a - (s32)b) / 2;

    if (x < -128) {
        x = -128;
    } else if (x > 127) {
        x = 127;
    }
    return (s8)x;
}

/* Scales a raw axis value to 0..255 between the lowest and highest values seen so far (widened to
 * include it) less a dead zone at each end. */
static u8 steer_axis(u8 value, u8* lo, u8* hi, u8 dead) {
    s32 min = *lo;
    s32 max = *hi;
    s32 range;
    s32 x;

    if (value < min) {
        *lo = value;
        min = value;
    }
    if (value > max) {
        *hi = value;
        max = value;
    }
    range = (max - min) - dead * 2;
    if (range == 0) {
        range = 1;
    }
    x = ((value - (min + dead)) * 255) / range;
    if (x < 0) {
        x = 0;
    }
    if (x > 255) {
        x = 255;
    }
    return (u8)x;
}

/* The part of steer_close after its handle checks (inlined by the original in steer_read and the
 * effect functions). */
static void steer_channel_close(SteerChannel* ch) {
    ch->flags &= ~STEER_FLAG_OPEN;
    ch->flags &= ~STEER_FLAG_LOST;
    steer_force_close(&ch->force);
    ch->handle = STEER_HANDLE_NONE;
}

/* SIResetSteeringAsync callback: a failed reset marks the port empty. */
/* @orig main 0x8006AA20 */
static void steer_reset_done(s32 chan, s32 result) {
    if (result != SI_STEERING_ERR_NONE) {
        s_steer[chan].out.err = PAD_ERR_NO_CONTROLLER;
    }
}

/* Gas and brake: after the pedal flag changed (pedals plugged in or out) the calibration starts over
 * and the pedals read 0 for 64 polls; without pedals they read 0. */
/* @orig main 0x8006AA44 */
static void steer_calibrate_pedals(PadInputRecord* out, const SISteeringStatus* raw, SteerCalibration* cal) {
    if ((raw->misc ^ cal->prev.misc) & PAD_INPUT_FLAG_PEDALS) {
        cal->pedal_hold = 64;
        cal->min.gas = 80;
        cal->min.brake = 80;
        cal->min.pedals = steer_half_diff(cal->min.gas, cal->min.brake);
        cal->max.gas = 176;
        cal->max.brake = 176;
        cal->max.pedals = steer_half_diff(cal->max.gas, cal->max.brake);
        cal->dead.gas = 10;
        cal->dead.brake = 10;
    }
    if (cal->pedal_hold > 0) {
        cal->pedal_hold--;
        out->brake = 0;
        out->gas = 0;
        out->pedals = 0;
        return;
    }
    if (raw->misc & PAD_INPUT_FLAG_PEDALS) {
        out->gas = steer_axis(raw->gas, &cal->min.gas, &cal->max.gas, cal->dead.gas);
        out->brake = steer_axis(raw->brake, &cal->min.brake, &cal->max.brake, cal->dead.brake);
        out->pedals = steer_half_diff(out->gas, out->brake);
    } else {
        out->brake = 0;
        out->gas = 0;
        out->pedals = 0;
    }
}

/* The paddles: near the top of their travel the digital click decides (a new click also lowers the
 * calibrated top to the current value less the dead zone). */
/* @orig main 0x8006AC44 */
static void steer_calibrate_paddles(PadInputRecord* out, const SISteeringStatus* raw, SteerCalibration* cal) {
    s32 x;

    if (raw->left > cal->max.left - cal->dead.left * 2) {
        if ((raw->button ^ cal->prev.button) & PAD_TRIGGER_L) {
            x = raw->left - cal->dead.left;
            cal->max.left = (u8)(x < 0 ? 0 : x);
            out->left = 0xFF;
        } else if (raw->button & PAD_TRIGGER_L) {
            out->left = 0xFF;
        } else {
            out->left = steer_axis(raw->left, &cal->min.left, &cal->max.left, cal->dead.left);
        }
    } else {
        out->left = steer_axis(raw->left, &cal->min.left, &cal->max.left, cal->dead.left);
    }

    if (raw->right > cal->max.right - cal->dead.right * 2) {
        if ((raw->button ^ cal->prev.button) & PAD_TRIGGER_R) {
            x = raw->right - cal->dead.right;
            cal->max.right = (u8)(x < 0 ? 0 : x);
            out->right = 0xFF;
        } else if (raw->button & PAD_TRIGGER_R) {
            out->right = 0xFF;
        } else {
            out->right = steer_axis(raw->right, &cal->min.right, &cal->max.right, cal->dead.right);
        }
    } else {
        out->right = steer_axis(raw->right, &cal->min.right, &cal->max.right, cal->dead.right);
    }
}

/* Converts a raw wheel state into the calibrated record (wheel -128..127 around the middle of its
 * travel, pedals and paddles 0..255) and remembers it as the previous state. */
/* @orig main 0x8006AE90 */
static void steer_calibrate(PadInputRecord* out, const SISteeringStatus* raw, SteerCalibration* cal) {
    s32 value = raw->steering;
    s32 lo = cal->min.steering;
    s32 hi = cal->max.steering;
    s32 dead = cal->dead.steering;
    s32 range;
    s32 x;

    if (value < lo) {
        cal->min.steering = raw->steering;
        lo = value;
    }
    if (value > hi) {
        hi = raw->steering;
        cal->max.steering = raw->steering;
    }
    range = (hi - lo) - dead * 2;
    if (range == 0) {
        range = 1;
    }
    x = ((value - (lo + dead)) * 255) / range - 127;
    if (x < -128) {
        x = -128;
    }
    if (x > 127) {
        x = 127;
    }
    out->steering = (s8)x;
    steer_calibrate_pedals(out, raw, cal);
    steer_calibrate_paddles(out, raw, cal);
    out->button = raw->button;
    out->flags = raw->misc;
    cal->prev = *raw;
    out->err = PAD_ERR_NONE;
}

/* SI poll callback (SISetSteeringCallback): reads and calibrates every open wheel and runs its force
 * feedback; a wheel that stopped answering is marked lost. */
/* @orig main 0x8006AF94 */
static void steer_poll(void) {
    s32 chan;
    SteerChannel* ch;

    for (chan = 0; chan < STEER_CHANNELS; chan++) {
        ch = &s_steer[chan];
        if (!(ch->flags & STEER_FLAG_OPEN)) {
            continue;
        }
        SIReadSteering(chan, &ch->status);
        switch (ch->status.err) {
            case SI_STEERING_ERR_NONE:
                steer_calibrate(&ch->out, &ch->status, &ch->calib);
                steer_force_update(&ch->force);
                break;
            case SI_STEERING_ERR_NO_CONTROLLER:
                ch->out.err = PAD_ERR_NO_CONTROLLER;
                ch->flags |= STEER_FLAG_LOST;
                break;
            default:
                break;
        }
    }
}

/* Puts a channel into its closed state with the default calibration. */
/* @orig main 0x8006B048 */
static void steer_channel_init(SteerChannel* ch, s32 chan) {
    ch->chan = chan;
    ch->flags &= ~STEER_FLAG_OPEN;
    ch->flags &= ~STEER_FLAG_LOST;
    ch->handle = STEER_HANDLE_NONE;
    ch->status.button = 0;
    ch->status.misc = 0;
    ch->status.steering = 0;
    ch->status.gas = 0x80;
    ch->status.brake = 0x80;
    ch->status.left = 0x80;
    ch->status.right = 0x80;
    ch->status.err = SI_STEERING_ERR_NO_CONTROLLER;
    ch->calib.min.steering = -64;
    ch->calib.min.left = 80;
    ch->calib.min.right = 80;
    ch->calib.max.steering = 64;
    ch->calib.max.left = 176;
    ch->calib.max.right = 176;
    ch->calib.dead.steering = 6;
    ch->calib.dead.left = 12;
    ch->calib.dead.right = 12;
    ch->calib.min.gas = 80;
    ch->calib.min.brake = 80;
    ch->calib.min.pedals = steer_half_diff(ch->calib.min.gas, ch->calib.min.brake);
    ch->calib.max.gas = 176;
    ch->calib.max.brake = 176;
    ch->calib.max.pedals = steer_half_diff(ch->calib.max.gas, ch->calib.max.brake);
    ch->calib.dead.gas = 10;
    ch->calib.dead.brake = 10;
    steer_calibrate(&ch->out, &ch->status, &ch->calib);
}

/* Initialises the library once (called at boot by main.dol boot_init_pad): every channel, a reset of
 * every SI port and the poll callback. */
/* @orig main 0x8006B188 */
void steer_init(void) {
    s32 chan;
    SteerChannel* ch;

    if (s_steer_initialized != 0) {
        return;
    }
    for (chan = 0; chan < STEER_CHANNELS; chan++) {
        ch = &s_steer[chan];
        steer_force_init(&ch->force);
        steer_channel_init(ch, chan);
        SIResetSteeringAsync(chan, steer_reset_done);
        SIReadSteering(chan, &ch->status);
    }
    SISetSteeringCallback(steer_poll);
    s_steer_initialized = 1;
}

/* Closes every wheel and stops its force feedback (main.rel reset code). */
/* @orig main 0x8006B224 */
void steer_shutdown(void) {
    s32 chan;

    if (s_steer_initialized == 0) {
        return;
    }
    for (chan = 0; chan < STEER_CHANNELS; chan++) {
        steer_close(STEER_HANDLE(chan));
        SIControlSteering(chan, STEER_CONTROL_MOTOR_OFF, 0);
    }
    s_steer_initialized = 0;
}

/* Opens the wheel on port `chan`: *out receives its handle. Returns 0, -2 (bad arguments), -3 (already
 * open: *out is its handle) or -4 (no wheel answered). */
/* @orig main 0x8006B294 */
s32 steer_open(s32 chan, SteerHandle* out) {
    SteerChannel* ch;

    if (chan >= STEER_CHANNELS || chan < 0) {
        return STEER_ERR_INVALID;
    }
    if (out == NULL) {
        return STEER_ERR_INVALID;
    }
    ch = &s_steer[chan];
    if (ch->flags & STEER_FLAG_LOST) {
        steer_close(STEER_HANDLE(chan));
    }
    if (ch->flags & STEER_FLAG_OPEN) {
        *out = ch->handle;
        return STEER_ERR_ALREADY_OPEN;
    }
    if (SIResetSteeringAsync(chan, steer_reset_done) == SI_STEERING_ERR_NO_CONTROLLER) {
        return STEER_ERR_NO_WHEEL;
    }
    steer_channel_init(ch, chan);
    SIReadSteering(chan, &ch->status);
    switch (ch->status.err) {
        case SI_STEERING_ERR_NONE:
            steer_calibrate(&ch->out, &ch->status, &ch->calib);
            break;
        case SI_STEERING_ERR_NO_CONTROLLER:
            ch->out.err = PAD_ERR_NO_CONTROLLER;
            return STEER_ERR_NO_WHEEL;
        default:
            break;
    }
    ch->out.err = PAD_ERR_NONE;
    *out = STEER_HANDLE(chan);
    ch->chan = chan;
    ch->handle = *out;
    steer_force_open(&ch->force, ch);
    ch->flags |= STEER_FLAG_OPEN;
    return STEER_OK;
}

/* Closes a wheel (stops its effects). Returns 0, or -2 for an invalid handle or a closed wheel. */
/* @orig main 0x8006B3F0 */
s32 steer_close(SteerHandle handle) {
    SteerChannel* ch;

    if (handle == 0 || handle == STEER_HANDLE_NONE) {
        return STEER_ERR_INVALID;
    }
    ch = steer_channel_of(handle);
    if (ch == NULL) {
        return STEER_ERR_INVALID; /* port: see steer_channel_of */
    }
    if (!(ch->flags & STEER_FLAG_OPEN)) {
        return STEER_ERR_INVALID;
    }
    steer_channel_close(ch);
    return STEER_OK;
}

/* Copies the calibrated state of the four ports to out[4] (err -1: no open wheel); lost wheels are
 * closed first. */
/* @orig main 0x8006B470 */
s32 steer_read(PadInputRecord* out) {
    s32 chan;
    SteerChannel* ch;

    if (out == NULL) {
        return STEER_ERR_INVALID;
    }
    for (chan = 0; chan < STEER_CHANNELS; chan++) {
        ch = &s_steer[chan];
        /* the inlined steer_close: its handle checks always pass for a channel */
        if ((ch->flags & STEER_FLAG_LOST) && (ch->flags & STEER_FLAG_OPEN)) {
            steer_channel_close(ch);
        }
        if (ch->flags & STEER_FLAG_OPEN) {
            out[chan] = ch->out;
        } else {
            out[chan].err = PAD_ERR_NO_CONTROLLER;
        }
    }
    return STEER_OK;
}

/* Creates a force feedback effect on a wheel; *out_id receives its id (-1 on failure). Returns 0, -2
 * (bad arguments, closed or lost wheel) or -5 (no free effect). */
/* @orig main 0x8006B55C */
s32 steer_effect_create(SteerHandle handle, s32* out_id, const SteerEffectParams* params) {
    SteerChannel* ch;

    if (handle == 0 || handle == STEER_HANDLE_NONE) {
        return STEER_ERR_INVALID;
    }
    ch = steer_channel_of(handle);
    if (ch == NULL) {
        return STEER_ERR_INVALID; /* port: see steer_channel_of */
    }
    if (!(ch->flags & STEER_FLAG_OPEN)) {
        return STEER_ERR_INVALID;
    }
    if (out_id == NULL) {
        return STEER_ERR_INVALID;
    }
    if (params == NULL) {
        return STEER_ERR_INVALID;
    }
    if (ch->flags & STEER_FLAG_LOST) {
        steer_channel_close(ch); /* the inlined steer_close */
        return STEER_ERR_INVALID;
    }
    return steer_force_create_effect(&ch->force, out_id, params);
}

/* The open channel of an effect id, NULL (-2 for the caller) when the id names no channel or the
 * wheel is closed or lost (a lost wheel is closed). */
static SteerChannel* steer_effect_channel(s32 id) {
    u32 chan = (u32)id >> 16;
    SteerChannel* ch;

    if (chan >= STEER_CHANNELS) {
        return NULL;
    }
    ch = &s_steer[chan];
    if (!(ch->flags & STEER_FLAG_OPEN)) {
        return NULL;
    }
    return ch;
}

/* Changes the parameters of an effect. Returns 0 or -2. */
/* @orig main 0x8006B628 */
s32 steer_effect_set(s32 id, const SteerEffectParams* params) {
    SteerChannel* ch = steer_effect_channel(id);

    if (ch == NULL) {
        return STEER_ERR_INVALID;
    }
    if (params == NULL) {
        return STEER_ERR_INVALID;
    }
    if (ch->flags & STEER_FLAG_LOST) {
        steer_channel_close(ch); /* the inlined steer_close */
        return STEER_ERR_INVALID;
    }
    return steer_force_set_effect(&ch->force, (u32)id, (void*)params);
}

/* Starts an effect. Returns 0 or -2. */
/* @orig main 0x8006B6F8 */
s32 steer_effect_start(s32 id) {
    SteerChannel* ch = steer_effect_channel(id);

    if (ch == NULL) {
        return STEER_ERR_INVALID;
    }
    if (ch->flags & STEER_FLAG_LOST) {
        steer_channel_close(ch); /* the inlined steer_close */
        return STEER_ERR_INVALID;
    }
    return steer_force_start_effect(&ch->force, (u32)id);
}

/* Stops an effect. Returns 0 or -2. */
/* @orig main 0x8006B7B4 */
s32 steer_effect_stop(s32 id) {
    SteerChannel* ch = steer_effect_channel(id);

    if (ch == NULL) {
        return STEER_ERR_INVALID;
    }
    if (ch->flags & STEER_FLAG_LOST) {
        steer_channel_close(ch); /* the inlined steer_close */
        return STEER_ERR_INVALID;
    }
    return steer_force_stop_effect(&ch->force, (u32)id);
}

/* Frees an effect. Returns 0 or -2. */
/* @orig main 0x8006B870 */
s32 steer_effect_destroy(s32 id) {
    SteerChannel* ch = steer_effect_channel(id);

    if (ch == NULL) {
        return STEER_ERR_INVALID;
    }
    if (ch->flags & STEER_FLAG_LOST) {
        steer_channel_close(ch); /* the inlined steer_close */
        return STEER_ERR_INVALID;
    }
    return steer_force_destroy_effect(&ch->force, (u32)id);
}
