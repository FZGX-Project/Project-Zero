/* steer_force.h - force feedback of the steering wheels (main.dol 0x8006B92C-0x8006CCC7, original file
 * name unknown): one SteerForce object per wheel (inside SteerChannel, dol/steering.h) with up to 64
 * effects, created / changed / started / stopped / destroyed through the steer_effect_* functions of
 * steering.c by effect id ((wheel channel << 16) | (serial << 8) | slot).
 * The effects follow the classic force feedback model (DirectInput / USB PID): constant force, ramp,
 * five periodic waves with an attack / fade envelope, and spring / damper conditions. Every SI poll
 * steer_force_update measures the wheel's speed, updates each playing effect, sums them and sends the
 * resulting level to the wheel's motor (SIControlSteering) when it changed.
 * The function database puts these functions in unit "?"; tools/decomp/unit_overrides.csv maps them
 * here.
 * Declares the effect records (SteerEnvelope .. SteerEffectParams) and SteerForce; used by steer_force.c, steering.c
 * (and steering.h) and main.rel's ranking.h. Wheels natively: docs/INPUT_AND_SAVES.md "PAD and SI". */
/* Subsystem document: docs/game/machines.md */
#ifndef FZGX_DOL_STEER_FORCE_H
#define FZGX_DOL_STEER_FORCE_H

#define UNIT_main_steer_force

#include "game.h"

#define STEER_FORCE_EFFECTS 64

/* Results of the wheel library (steering.c steer_open .. steer_effect_destroy and the steer_force_* functions):
 * STEER_OK or one of the errors; the game only tests for a negative result. */
#define STEER_OK 0
#define STEER_ERR_INVALID (-2)      /* a bad argument, no such effect, an unknown effect type, a closed or lost wheel */
#define STEER_ERR_ALREADY_OPEN (-3) /* steer_open: the wheel is open already (*out gets its handle) */
#define STEER_ERR_NO_WHEEL (-4)     /* steer_open: no wheel answered */
#define STEER_ERR_NO_EFFECT (-5)    /* steer_effect_create: all STEER_FORCE_EFFECTS effects of the wheel are in use */

/* An effect id that names no effect (*out_id of a failed steer_force_create_effect). */
#define STEER_EFFECT_ID_NONE (-1)

/* SIControlSteering commands: motor off, and drive the motor with a level. */
#define STEER_CONTROL_MOTOR_OFF 0x400
#define STEER_CONTROL_FORCE 0x600

/* Slot of an effect id. */
#define STEER_EFFECT_SLOT(id) ((u32)(id) & (STEER_FORCE_EFFECTS - 1))

/* SteerEffectParams.type / SteerEffect.type */
#define STEER_EFFECT_CONSTANT 0 /* SteerConstant */
#define STEER_EFFECT_RAMP 1     /* SteerRamp */
#define STEER_EFFECT_SINE 2     /* SteerPeriodic ... */
#define STEER_EFFECT_SQUARE 3
#define STEER_EFFECT_TRIANGLE 4
#define STEER_EFFECT_SAW_UP 5
#define STEER_EFFECT_SAW_DOWN 6 /* ... SteerPeriodic */
#define STEER_EFFECT_SPRING 7   /* SteerCondition: force against the wheel position */
#define STEER_EFFECT_DAMPER 8   /* SteerCondition: force against the wheel speed */
#define STEER_EFFECT_TYPES 9

/* SteerEffectParams.duration: plays until stopped. */
#define STEER_DURATION_INFINITE 0xFFFFFFFFu

/* SteerEffect.flags */
#define STEER_EFFECT_PLAYING 0x01 /* started (steer_effect_play) and not stopped or finished */
#define STEER_EFFECT_UPDATED 0x02 /* updated at least once since it was started */
#define STEER_EFFECT_FORCE 0x04   /* a force (types 0-6): summed separately and shaped by g_steer_force_curve */
#define STEER_EFFECT_KIND_CONSTANT 0x10
#define STEER_EFFECT_KIND_RAMP 0x20
#define STEER_EFFECT_KIND_PERIODIC 0x40
#define STEER_EFFECT_KIND_CONDITION 0x80

/* Number of wheel speed samples the velocity filter averages, and of wheel moves kept to measure the
 * speed (over the last 16 ms). */
#define STEER_VELOCITY_TAPS 10
#define STEER_MOTION_HISTORY 16

struct SteerChannel;
struct SteerForce;

/* Attack and fade of a constant or periodic effect: the level goes linearly from attack_level to the
 * effect's level during the first attack_time ms, and from it to fade_level during the last fade_time
 * ms of the duration. */
typedef struct SteerEnvelope {
    /* 0x0 */ u32 attack_time; /* ms */
    /* 0x4 */ u32 fade_time;   /* ms */
    /* 0x8 */ u8 attack_level; /* 0..255 */
    /* 0x9 */ u8 fade_level;   /* 0..255 */
    /* 0xA */ u8 pad_A[2];
} SteerEnvelope; /* size = 0xC */

/* Directions: in SteerEffectParams in degrees (any value, taken modulo 360); in SteerEffect in 1/256
 * turns. The wheel feels level * sin(direction): 90 degrees (64) pushes with the full level, 0 and 180
 * degrees not at all. The structures below are SteerEffectData, at offset 0x0C of SteerEffectParams /
 * SteerEffect; their offset comments are relative to themselves. */

/* STEER_EFFECT_CONSTANT */
typedef struct SteerConstant {
    /* 0x00 */ s16 level; /* -255..255 */
    /* 0x02 */ u16 direction;
    /* 0x04 */ SteerEnvelope envelope;
} SteerConstant; /* size = 0x10 */

/* STEER_EFFECT_RAMP: the level goes linearly from start to end over the duration. */
typedef struct SteerRamp {
    /* 0x00 */ s16 start; /* -255..255 */
    /* 0x02 */ s16 end;   /* -255..255 */
    /* 0x04 */ u16 direction;
} SteerRamp; /* size = 0x6 */

/* STEER_EFFECT_SINE .. STEER_EFFECT_SAW_DOWN: offset + magnitude * wave(phase). */
typedef struct SteerPeriodic {
    /* 0x00 */ u8 magnitude; /* 0..255 */
    /* 0x01 */ u8 pad_01;
    /* 0x02 */ u16 direction;
    /* 0x04 */ u16 period; /* ms, at least 2 */
    /* 0x06 */ u16 phase;  /* start of the wave: degrees in the parameters, 1/256 cycles in the effect
                            * (forced to 64, a quarter cycle, when the period is below 4 ms) */
    /* 0x08 */ s16 offset; /* -255..255 */
    /* 0x0A */ u8 pad_0A[2];
    /* 0x0C */ SteerEnvelope envelope;
} SteerPeriodic; /* size = 0x18 */

/* STEER_EFFECT_SPRING / STEER_EFFECT_DAMPER: outside the dead band around `center` the force grows with
 * the distance from the band (spring) or with the wheel speed (damper), with separate coefficient and
 * saturation on each side. */
typedef struct SteerCondition {
    /* 0x00 */ s8 center;           /* wheel position */
    /* 0x01 */ u8 dead_band;        /* width of the band around center */
    /* 0x02 */ u8 neg_saturation;   /* largest force on the negative side (the effect keeps half the parameter) */
    /* 0x03 */ u8 pos_saturation;   /* same on the positive side */
    /* 0x04 */ s16 neg_coefficient; /* -255..255 */
    /* 0x06 */ s16 pos_coefficient; /* -255..255 */
} SteerCondition;                   /* size = 0x8 */

/* The type-specific part of an effect (SteerEffectParams / SteerEffect offset 0x0C). */
typedef union SteerEffectData {
    SteerConstant constant;
    SteerRamp ramp;
    SteerPeriodic periodic;
    SteerCondition condition;
} SteerEffectData; /* size = 0x18 */

/* Parameters of an effect (steer_effect_create / steer_effect_set). */
typedef struct SteerEffectParams {
    /* 0x00 */ u8 type; /* STEER_EFFECT_*, other values are rejected */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ u32 duration; /* ms after the delay, or STEER_DURATION_INFINITE */
    /* 0x08 */ u32 delay;    /* ms between the start and the first output */
    /* 0x0C */ SteerEffectData data;
} SteerEffectParams; /* size = 0x24 */

/* An effect (pool of 64 per wheel). */
typedef struct SteerEffect {
    /* 0x00 */ u8 type; /* SteerEffectParams.type */
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ u32 duration;             /* SteerEffectParams.duration */
    /* 0x08 */ u32 delay;                /* SteerEffectParams.delay */
    /* 0x0C */ SteerEffectData data;     /* clamped / converted copy of the parameters */
    /* 0x24 */ struct SteerForce* force; /* the wheel's force object */
    /* 0x28 */ u32 flags;                /* STEER_EFFECT_* */
    /* 0x2C */ u32 elapsed;              /* ms played since the delay ran out */
    /* 0x30 */ u32 delay_left;           /* ms of delay left */
    /* 0x34 */ s32 level;                /* force on the wheel axis computed by the last update */
    union {
        /* 0x38 */ u32 phase; /* periodic: phase accumulator, (phase >> 16) & 0xFF = 1/256 cycles */
        struct {
            /* 0x38 */ s32 band_lo; /* condition: the dead band in wheel position << 12 */
            /* 0x3C */ s32 band_hi;
        };
    };
} SteerEffect; /* size = 0x40 (console) */

/* Wheel movement tracking and the last output of a wheel (the first part of SteerForce). */
typedef struct SteerMotion {
    /* 0x00 */ struct SteerForce* owner;               /* the SteerForce this is part of */
    /* 0x04 */ u32 time;                               /* time of the last update in ms (OSGetTick) */
    /* 0x08 */ s32 pos;                                /* wheel position (PadInputRecord.steering of the channel) */
    /* 0x0C */ s32 pos_fixed;                          /* pos << 12 */
    /* 0x10 */ s32 weights[STEER_VELOCITY_TAPS];       /* FIR filter of the speed, 1.0 = 0x1000 */
    /* 0x38 */ s32 vel_history[STEER_VELOCITY_TAPS];   /* speeds of the last updates (ring buffer) */
    /* 0x60 */ s32 vel_index;                          /* next (= oldest) entry of vel_history */
    /* 0x64 */ s32 velocity;                           /* filtered wheel speed: position change per 16 ms, << 12 */
    /* 0x68 */ s32 dpos_history[STEER_MOTION_HISTORY]; /* position change of each update */
    /* 0xA8 */ u32 dt_history[STEER_MOTION_HISTORY];   /* ms between updates */
    /* 0xE8 */ s32 history_index;                      /* latest entry of the histories (filled backwards) */
    /* 0xEC */ s32 output;                             /* last level sent to the wheel, -128..128 */
} SteerMotion;                                         /* size = 0xF0 (console) */

/* The force feedback of one wheel (SteerChannel.force). */
typedef struct SteerForce {
    /* 0x0000 */ SteerMotion motion;
    /* 0x00F0 */ struct SteerChannel* channel;              /* the wheel (set when it is opened) */
    /* 0x00F4 */ SteerEffect* effects[STEER_FORCE_EFFECTS]; /* by STEER_EFFECT_SLOT(id), NULL: free */
    /* 0x01F4 */ SteerEffect pool[STEER_FORCE_EFFECTS];
    /* 0x11F4 */ s32 gain; /* 0..255, scales every effect below 255; this file only ever sets 0xFF */
} SteerForce;              /* size = 0x11F8 (console) */

/* g_steer_force_curve: 128 * (i / 128)^(2/3) rounded, i = 0..128 (steer_force_init builds it once);
 * shapes the sum of the forces before it is sent to the wheel. */
extern u8 g_steer_force_curve[129];

void steer_force_init(SteerForce* force);
s32 steer_force_create_effect(SteerForce* force, s32* out_id, const SteerEffectParams* params);
s32 steer_force_set_effect(SteerForce* force, u32 id, const SteerEffectParams* params);
s32 steer_force_destroy_effect(SteerForce* force, u32 id);
s32 steer_force_start_effect(SteerForce* force, u32 id);
s32 steer_force_stop_effect(SteerForce* force, u32 id);
s32 steer_force_open(SteerForce* force, struct SteerChannel* channel);
s32 steer_force_close(SteerForce* force);
s32 steer_force_update(SteerForce* force);

#endif
