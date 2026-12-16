/* Serial interface queries the game makes (controller type, steering wheel library).
 * Natively there is no serial bus: every connected port reports a standard GameCube controller,
 * and the steering-wheel library always reports "no wheel connected". */
#ifndef DOLPHIN_SI_H
#define DOLPHIN_SI_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define SI_MAX_CHAN 4

/* SIProbe results (SIGetType bit layout). */
#define SI_ERROR_UNDER_RUN 0x0001u
#define SI_ERROR_OVER_RUN 0x0002u
#define SI_ERROR_COLLISION 0x0004u
#define SI_ERROR_NO_RESPONSE 0x0008u
#define SI_ERROR_WRST 0x0010u
#define SI_ERROR_RDST 0x0020u
#define SI_ERROR_BUSY 0x0080u

#define SI_TYPE_MASK 0x18000000u
#define SI_TYPE_N64 0x00000000u
#define SI_TYPE_GC 0x08000000u
#define SI_GC_WIRELESS 0x80000000u
#define SI_GC_NOMOTOR 0x20000000u
#define SI_GC_STANDARD 0x01000000u
#define SI_WIRELESS_STATE 0x02000000u
#define SI_WIRELESS_FIX_ID 0x00100000u

#define SI_GC_CONTROLLER (SI_TYPE_GC | SI_GC_STANDARD)                                /* 0x09000000 */
#define SI_GC_RECEIVER (SI_TYPE_GC | SI_GC_WIRELESS)                                  /* 0x88000000 */
#define SI_GC_WAVEBIRD \
    (SI_TYPE_GC | SI_GC_WIRELESS | SI_GC_STANDARD | SI_WIRELESS_STATE | SI_WIRELESS_FIX_ID) /* 0x8B100000 */
#define SI_GC_KEYBOARD (SI_TYPE_GC | 0x00200000u)                                     /* 0x08200000 */
#define SI_GC_STEERING SI_TYPE_GC                                                     /* 0x08000000 */

/* main.dol 0x80013158. Connected ports: SI_GC_CONTROLLER; others: SI_ERROR_NO_RESPONSE. */
u32 SIProbe(s32 chan);

/* ---- steering wheel library (main.dol 0x80013428..0x80013A88) ----------------------------------
 * Names are ours (the library has no symbols in this game; see tools/decomp/names/dol_sdk.csv).
 * The game polls SIProbe for SI_GC_STEERING and only then drives these; natively no wheel is ever
 * reported, so they behave exactly like the console library with every channel empty. */

#define SI_STEERING_ERR_NONE 0
#define SI_STEERING_ERR_NO_CONTROLLER (-1)
#define SI_STEERING_ERR_BUSY (-2)
#define SI_STEERING_ERR_TRANSFER (-3)

/* Layout written by SIReadSteering (0x800137C4): 10 bytes, err at offset 8. */
typedef struct SISteeringStatus {
    u16 button;
    u8 misc;
    s8 steering;
    u8 gas;
    u8 brake;
    u8 left;
    u8 right;
    s8 err;
    u8 padding;
} SISteeringStatus;

typedef void (*SISteeringCallback)(s32 chan, s32 result);
typedef void (*SISteeringPollCallback)(void);

/* 0x80013428: starts a wheel reset on `chan`. Returns 0 (started) or SI_STEERING_ERR_BUSY while a
 * reset is pending; `callback(chan, result)` runs at completion (natively: at the next safe point
 * with SI_STEERING_ERR_NO_CONTROLLER). */
s32 SIResetSteeringAsync(s32 chan, SISteeringCallback callback);
/* 0x800137C4: latest wheel state; returns (and stores in status->err when status != NULL) the
 * channel's error code. Natively always SI_STEERING_ERR_NO_CONTROLLER; other fields untouched. */
s32 SIReadSteering(s32 chan, SISteeringStatus* status);
/* 0x80013994: installs the per-poll callback, returns the previous one. Natively stored only:
 * with no wheel attached the game's callback has nothing to do. */
SISteeringPollCallback SISetSteeringCallback(SISteeringPollCallback callback);
/* 0x800139E8: force feedback / control (control & 0x600, level clamped to -128..127); no-op
 * without a wheel. */
void SIControlSteering(s32 chan, u32 control, s32 level);

DOLPHIN_EXTERN_C_END

#endif
