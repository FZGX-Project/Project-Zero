/* steering.h - steering wheel library above the SDK's SI steering functions (main.dol
 * 0x8006AA20-0x8006B92B, original file name unknown): four wheel channels that are opened by
 * handle, read every SI poll, calibrated (the travel of the wheel, pedals and paddles widens as the
 * values are seen; dead zones at both ends) into PadInputRecord, plus the entry points of the force
 * feedback effects (dol/steer_force.h).
 * Natively no wheel is ever connected (include/dolphin/si.h), so steer_open fails and steer_read
 * reports every port as empty, exactly like the console library without a wheel.
 * Declares PadInputRecord, SteerCalibration, SteerChannel and steering.c's functions; dol/main_data.h includes it;
 * used by steering.c, steer_force.c and main.rel's ranking.c and reset.c. Wheels natively: docs/INPUT_AND_SAVES.md
 * "PAD and SI". */
/* Subsystem document: docs/game/machines.md */
#ifndef FZGX_DOL_STEERING_H
#define FZGX_DOL_STEERING_H

#define UNIT_main_steering

#include "game.h"
#include "dolphin/si.h"
#include "dol/steer_force.h"

#define STEER_CHANNELS 4

/* A wheel handle (steer_open). port: the console handle is the address of the wheel's
 * SteerChannel, kept by the game in an s32; natively it is the channel number + 1. 0 and -1 are
 * invalid (-1: no wheel), as on the console. */
typedef s32 SteerHandle;
/* The handle of a closed channel (SteerChannel.handle), also kept by the callers while no wheel is open. */
#define STEER_HANDLE_NONE (-1)

/* One controller's input as kept by the wheel library: the
 * calibrated wheel state that steer_read copies out (main.rel _prolog.c pad_read reads it for
 * steering wheels, SI_GC_STEERING), and the layout of the calibration tables. */
typedef struct PadInputRecord {
    /* 0x00 */ u16 button;  /* PAD_BUTTON_* */
    /* 0x02 */ u8 flags;    /* PAD_INPUT_FLAG_* (SISteeringStatus.misc) */
    /* 0x03 */ s8 steering; /* wheel position (becomes PADStatus.stickX) */
    /* 0x04 */ u8 gas;      /* gas pedal 0..255 (PADStatus.analogA, scaled to 0..100) */
    /* 0x05 */ u8 brake;    /* brake pedal 0..255 (PADStatus.analogB, scaled to 0..100) */
    /* 0x06 */ s8 pedals;   /* (gas - brake) / 2 */
    /* 0x07 */ u8 left;     /* left paddle (PADStatus.triggerLeft) */
    /* 0x08 */ u8 right;    /* right paddle (PADStatus.triggerRight) */
    /* 0x09 */ s8 err;      /* -1 (PAD_ERR_NO_CONTROLLER): no controller in this port */
} PadInputRecord;           /* size = 0xA */
/* PadInputRecord.flags: the wheel has pedals (gas and brake are valid). */
#define PAD_INPUT_FLAG_PEDALS 0x08

/* Calibration of a wheel: the lowest and highest values seen of each axis (indexed like
 * PadInputRecord), the dead zones, and the previous raw state. */
typedef struct SteerCalibration {
    /* 0x00 */ PadInputRecord min;
    /* 0x0A */ PadInputRecord max;
    /* 0x14 */ PadInputRecord dead;
    /* 0x1E */ SISteeringStatus prev;
    /* 0x28 */ s32 pedal_hold; /* frames the pedals still read 0 after the pedal flag changed */
} SteerCalibration;            /* size = 0x2C */

/* SteerChannel.flags */
#define STEER_FLAG_OPEN 0x80 /* opened by steer_open */
#define STEER_FLAG_LOST 0x40 /* the wheel stopped answering: closed at the next steer_read / open */

/* A wheel channel (main.dol s_steer, four of them). */
typedef struct SteerChannel {
    /* 0x00 */ s32 chan;
    /* 0x04 */ u8 flags; /* STEER_FLAG_* (bit fields on the console) */
    /* 0x05 */ u8 pad_05[3];
    /* 0x08 */ SteerHandle handle;     /* -1: closed */
    /* 0x0C */ SISteeringStatus status; /* raw state (SIReadSteering) */
    /* 0x16 */ u8 pad_16[2];
    /* 0x18 */ SteerCalibration calib;
    /* 0x44 */ PadInputRecord out; /* calibrated state (steer_read) */
    /* 0x4E */ u8 pad_4E[2];
    /* 0x50 */ SteerForce force;
} SteerChannel; /* size = 0x1248 (console) */

void steer_init(void);
void steer_shutdown(void);
s32 steer_open(s32 chan, SteerHandle* out);
s32 steer_close(SteerHandle handle);
s32 steer_read(PadInputRecord* out);
s32 steer_effect_create(SteerHandle handle, s32* out_id, const SteerEffectParams* params);
s32 steer_effect_set(s32 id, const SteerEffectParams* params);
s32 steer_effect_start(s32 id);
s32 steer_effect_stop(s32 id);
s32 steer_effect_destroy(s32 id);

#endif
