/* steer_force.c - force feedback of the steering wheels (main.dol 0x8006B92C-0x8006CCC7; see
 * steer_force.h). */
/* Subsystem document: docs/game/machines.md */
/* clang-format off */
#include "game.h"
#include "dol/steer_force.h"
#include "dol/msl_math.h"
#include "dol/steering.h"
/* clang-format on */

/* 1.0 in the 20.12 fixed point of wheel positions, speeds and filter weights. */
#define STEER_FIXED_ONE 0x1000

/* Entries of the wave tables: a quarter cycle (a cycle has 256 steps). */
#define STEER_WAVE_QUARTER 64
/* Amplitude of the wave tables. */
#define STEER_WAVE_ONE 0x400

/* The wheel speed is measured over this many ms. */
#define STEER_VELOCITY_WINDOW 16

/* g_steer_force_curve: see steer_force.h. */
u8 g_steer_force_curve[129];

/* s_steer_force_curve_ready: g_steer_force_curve is built. */
static s32 s_steer_force_curve_ready;
/* s_steer_force_next_slot: where steer_force_alloc_id starts looking for a free slot (shared by all
 * wheels). */
static u32 s_steer_force_next_slot;
/* s_steer_force_serial: bits 8-15 of the effect ids. Nothing changes it, so it is always 0. */
static u32 s_steer_force_serial;
/* s_steer_wave_tables_ready: s_steer_sine_table and s_steer_ramp_table are built. */
static s32 s_steer_wave_tables_ready;

/* s_steer_sine_table: 1024 * sin(i * pi / 128), a quarter cycle of the sine wave (steer_effect_clear
 * builds it once). */
static s16 s_steer_sine_table[STEER_WAVE_QUARTER];
/* s_steer_ramp_table: i * 1024 / 63, a quarter cycle of the triangle wave (built with the sine). */
static s16 s_steer_ramp_table[STEER_WAVE_QUARTER];
/* s_steer_velocity_weights: s_steer_velocity_weights_f in fixed point (steer_motion_init). */
static s32 s_steer_velocity_weights[STEER_VELOCITY_TAPS];

/* s_steer_velocity_weights_f (.data, main.dol 0x801327F8: the first 10 words of the object dtk calls
 * lbl_801327F8; the rest of it is mathutil.c's s_sin_table): a symmetric low-pass filter whose
 * weights add up to 1. */
static const f32 s_steer_velocity_weights_f[STEER_VELOCITY_TAPS] = {
    0.0995469242f, 0.0998378024f, 0.100064509f, 0.100226693f,  0.100324109f,
    0.100324109f,  0.100226693f,  0.100064509f, 0.0998378024f, 0.0995469242f,
};

static void steer_force_build_curve(void);
static s32 steer_force_alloc_id(SteerForce* force);
static void steer_effect_clear(SteerEffect* effect);
static s32 steer_effect_set_params(SteerEffect* effect, const SteerEffectParams* params);
static s32 steer_effect_play(SteerEffect* effect);
static s32 steer_effect_halt(SteerEffect* effect);
static s32 steer_effect_envelope(const SteerEffect* effect, const SteerEnvelope* env, s32 level);
static void steer_effect_project(s32 level, u8 direction, s32* out);
static s32 steer_effect_spring(const SteerEffect* effect, const SteerCondition* cond);
static s32 steer_effect_damper(const SteerEffect* effect, const SteerCondition* cond);
static void steer_motion_init(SteerMotion* motion, SteerForce* owner);

/* port: a signed 32-bit division as the Gekko's divw computes it: a zero divisor (or INT_MIN / -1)
 * gives -1 for a negative dividend and 0 otherwise instead of trapping. Only a ramp with a duration
 * of 0 divides by zero. */
static s32 steer_divw(s32 a, s32 b) {
    if (b == 0 || ((u32)a == 0x80000000u && b == -1)) {
        return a < 0 ? -1 : 0;
    }
    return a / b;
}

/* a * b / c, rounded by adding c / 2 with the sign of a (the rounding the original uses everywhere),
 * with the console's 32-bit wrap-around. */
static s32 steer_muldiv(s32 a, s32 b, s32 c) {
    s32 half = c / 2;

    if (a < 0) {
        half = -half;
    }
    return steer_divw((s32)((u32)a * (u32)b + (u32)half), c);
}

/* Returns x limited to [lo, hi]; used for effect parameters and effect levels of the wheel force
 * feedback. */
static s32 steer_clamp(s32 x, s32 lo, s32 hi) {
    if (x < lo) {
        x = lo;
    }
    if (x > hi) {
        x = hi;
    }
    return x;
}

/* A parameter level limited to 255 (the original clamps the 8-bit parameters too). */
static s32 steer_limit_level(s32 x) { return x > 255 ? 255 : x; }

/* Degrees (any value, modulo 360) to 1/256 turns. */
static u16 steer_degrees_to_steps(u16 degrees) { return (u16)((((s32)degrees % 360) << 8) / 360); }

/* A full-cycle wave from a quarter-cycle table: step 0..255 (inlined by the original). */
static s32 steer_wave(const s16* table, u32 step) {
    if (step < 0x40) {
        return table[step];
    }
    if (step < 0x80) {
        return table[0x7F - step];
    }
    if (step < 0xC0) {
        return -table[step - 0x80];
    }
    return -table[0xFF - step];
}

/* Initialises the force object of a wheel (no effects); builds the curve table the first time. */
/* @orig main 0x8006B92C */
void steer_force_init(SteerForce* force) {
    s32 i;

    steer_motion_init(&force->motion, force);
    force->gain = 0xFF;
    for (i = 0; i < STEER_FORCE_EFFECTS; i++) {
        force->effects[i] = NULL;
    }
    if (s_steer_force_curve_ready == 0) {
        steer_force_build_curve();
        s_steer_force_curve_ready = 1;
    }
}

/* g_steer_force_curve[i] = 128 * (i / 128)^(2/3) + 0.5, truncated (the original also handles
 * negative i, which the loop never reaches). */
/* @orig main 0x8006B99C */
static void steer_force_build_curve(void) {
    s32 i;
    u8* out = g_steer_force_curve;
    f32 value;

    for (i = 0; i < 129; i++) {
        if (i < 0) {
            value = ppc_fnmadds(128.0f, (f32)msl_pow((f32)-i * (1.0f / 128.0f), 2.0f / 3.0f), 0.5f);
        } else {
            value = ppc_fmadds(128.0f, (f32)msl_pow((f32)i * (1.0f / 128.0f), 2.0f / 3.0f), 0.5f);
        }
        *out = (u8)(s32)value;
        out++;
    }
}

/* Creates an effect: allocates its id (*out_id, -1 when none is free: returns -5), clears it and sets
 * its parameters (an unknown type gives *out_id = -1 and -2; the slot is registered either way, as
 * on the console). */
/* @orig main 0x8006BA74 */
s32 steer_force_create_effect(SteerForce* force, s32* out_id, const SteerEffectParams* params) {
    s32 result = STEER_OK;
    SteerEffect* effect;
    u32 slot;
    s32 type;

    *out_id = steer_force_alloc_id(force);
    if (*out_id == STEER_EFFECT_ID_NONE) {
        return STEER_ERR_NO_EFFECT;
    }
    effect = &force->pool[STEER_EFFECT_SLOT(*out_id)];
    slot = STEER_EFFECT_SLOT(*out_id);
    type = params->type;
    if (type < STEER_EFFECT_TYPES && type >= 0) {
        steer_effect_clear(effect);
        effect->force = force;
        steer_effect_set_params(effect, params);
    } else {
        *out_id = STEER_EFFECT_ID_NONE;
        result = STEER_ERR_INVALID;
    }
    if (effect != NULL) {
        force->effects[slot] = effect;
    }
    return result;
}

/* Changes the parameters of an effect. Returns 0, or -2 (no such effect or an unknown type). */
/* @orig main 0x8006BB30 */
s32 steer_force_set_effect(SteerForce* force, u32 id, const SteerEffectParams* params) {
    SteerEffect* effect = force->effects[STEER_EFFECT_SLOT(id)];
    s32 result = STEER_ERR_INVALID;

    if (effect != NULL) {
        result = steer_effect_set_params(effect, params);
    }
    return result;
}

/* Frees an effect's slot (it is not stopped: a freed effect is simply no longer updated). Returns 0,
 * or -2 when the slot is free. */
/* @orig main 0x8006BB74 */
s32 steer_force_destroy_effect(SteerForce* force, u32 id) {
    u32 slot = STEER_EFFECT_SLOT(id);

    if (force->effects[slot] == NULL) {
        return STEER_ERR_INVALID;
    }
    force->effects[slot] = NULL;
    return STEER_OK;
}

/* Starts an effect. Returns 0, or -2 when there is no such effect. */
/* @orig main 0x8006BB9C */
s32 steer_force_start_effect(SteerForce* force, u32 id) {
    SteerEffect* effect = force->effects[STEER_EFFECT_SLOT(id)];
    s32 result = STEER_ERR_INVALID;

    if (effect != NULL) {
        result = steer_effect_play(effect);
    }
    return result;
}

/* Stops an effect. Returns 0, or -2 when there is no such effect. */
/* @orig main 0x8006BBDC */
s32 steer_force_stop_effect(SteerForce* force, u32 id) {
    SteerEffect* effect = force->effects[STEER_EFFECT_SLOT(id)];
    s32 result = STEER_ERR_INVALID;

    if (effect != NULL) {
        result = steer_effect_halt(effect);
    }
    return result;
}

/* A wheel was opened (steer_open): full gain, no effects. Returns 0. */
/* @orig main 0x8006BC1C */
s32 steer_force_open(SteerForce* force, struct SteerChannel* channel) {
    s32 i;

    force->gain = 0xFF;
    for (i = 0; i < STEER_FORCE_EFFECTS; i++) {
        force->effects[i] = NULL;
    }
    force->channel = channel;
    return STEER_OK;
}

/* A wheel was closed: forgets all its effects. Returns 0. */
/* @orig main 0x8006BC50 */
s32 steer_force_close(SteerForce* force) {
    s32 i;

    for (i = 0; i < STEER_FORCE_EFFECTS; i++) {
        if (force->effects[i] != NULL) {
            force->effects[i] = NULL;
        }
    }
    return STEER_OK;
}

/* Finds a free slot, starting after the last one handed out (by any wheel), and returns the id of an
 * effect in it, or -1 when all 64 are in use. */
/* @orig main 0x8006BC84 */
static s32 steer_force_alloc_id(SteerForce* force) {
    u32 start = s_steer_force_next_slot;
    s32 id = STEER_EFFECT_ID_NONE;
    u32 i;

    for (i = 0; i < STEER_FORCE_EFFECTS; i++) {
        u32 slot = STEER_EFFECT_SLOT(i + start);

        if (force->effects[slot] == NULL) {
            s_steer_force_next_slot = slot + 1;
            s_steer_force_next_slot = STEER_EFFECT_SLOT(s_steer_force_next_slot);
            id = (s32)(((u32)force->channel->chan << 16) | ((s_steer_force_serial & 0xFF) << 8) | slot);
            break;
        }
    }
    return id;
}

/* Clears an effect; builds the wave tables the first time. */
/* @orig main 0x8006BCF8 */
static void steer_effect_clear(SteerEffect* effect) {
    s32 i;

    memset(effect, 0, sizeof(*effect));
    if (s_steer_wave_tables_ready == 0) {
        for (i = 0; i < STEER_WAVE_QUARTER; i++) {
            s_steer_sine_table[i] = (s16)(s32)(1024.0f * (f32)msl_sin(3.14159274f * (f32)i * 0.0078125f));
            s_steer_ramp_table[i] = (s16)((i * STEER_WAVE_ONE) / 63);
        }
        s_steer_wave_tables_ready = 1;
    }
}

/* Copies the parameters into an effect: levels clamped to -255..255, directions and phases converted
 * from degrees to 1/256 turns, condition saturations halved, and the dead band precomputed. The kind
 * flags are only ever added. Returns 0, or -2 for an unknown type. */
/* @orig main 0x8006BE0C */
static s32 steer_effect_set_params(SteerEffect* effect, const SteerEffectParams* params) {
    s32 result = STEER_OK;
    s32 type = params->type;

    effect->type = (u8)type;
    effect->duration = params->duration;
    effect->delay = params->delay;
    switch (type) {
        case STEER_EFFECT_CONSTANT: {
            const SteerConstant* in = &params->data.constant;
            SteerConstant* out = &effect->data.constant;

            effect->flags |= STEER_EFFECT_FORCE | STEER_EFFECT_KIND_CONSTANT;
            out->level = (s16)steer_clamp(in->level, -255, 255);
            out->direction = steer_degrees_to_steps(in->direction);
            out->envelope.attack_time = in->envelope.attack_time;
            out->envelope.fade_time = in->envelope.fade_time;
            out->envelope.attack_level = (u8)steer_limit_level(in->envelope.attack_level);
            out->envelope.fade_level = (u8)steer_limit_level(in->envelope.fade_level);
            break;
        }
        case STEER_EFFECT_RAMP: {
            const SteerRamp* in = &params->data.ramp;
            SteerRamp* out = &effect->data.ramp;

            effect->flags |= STEER_EFFECT_FORCE | STEER_EFFECT_KIND_RAMP;
            out->start = (s16)steer_clamp(in->start, -255, 255);
            out->end = (s16)steer_clamp(in->end, -255, 255);
            out->direction = steer_degrees_to_steps(in->direction);
            break;
        }
        case STEER_EFFECT_SINE:
        case STEER_EFFECT_SQUARE:
        case STEER_EFFECT_TRIANGLE:
        case STEER_EFFECT_SAW_UP:
        case STEER_EFFECT_SAW_DOWN: {
            const SteerPeriodic* in = &params->data.periodic;
            SteerPeriodic* out = &effect->data.periodic;

            effect->flags |= STEER_EFFECT_FORCE | STEER_EFFECT_KIND_PERIODIC;
            out->magnitude = (u8)steer_limit_level(in->magnitude);
            out->direction = steer_degrees_to_steps(in->direction);
            out->period = in->period < 2 ? 2 : in->period;
            out->phase = steer_degrees_to_steps(in->phase);
            out->offset = (s16)steer_clamp(in->offset, -255, 255);
            out->envelope.attack_time = in->envelope.attack_time;
            out->envelope.fade_time = in->envelope.fade_time;
            out->envelope.attack_level = (u8)steer_limit_level(in->envelope.attack_level);
            out->envelope.fade_level = (u8)steer_limit_level(in->envelope.fade_level);
            if (out->period < 4) {
                out->phase = 0x40;
            }
            break;
        }
        case STEER_EFFECT_SPRING:
        case STEER_EFFECT_DAMPER: {
            const SteerCondition* in = &params->data.condition;
            SteerCondition* out = &effect->data.condition;

            effect->flags |= STEER_EFFECT_KIND_CONDITION;
            out->center = in->center;
            out->dead_band = in->dead_band;
            out->pos_coefficient = (s16)steer_clamp(in->pos_coefficient, -255, 255);
            out->neg_coefficient = (s16)steer_clamp(in->neg_coefficient, -255, 255);
            out->neg_saturation = (u8)(in->neg_saturation >> 1);
            out->pos_saturation = (u8)(in->pos_saturation >> 1);
            /* port: << 12 written as * STEER_FIXED_ONE (the values can be negative) */
            effect->band_lo = (out->center - (out->dead_band >> 1)) * STEER_FIXED_ONE;
            effect->band_hi = (out->center + (out->dead_band >> 1)) * STEER_FIXED_ONE;
            break;
        }
        default:
            result = STEER_ERR_INVALID;
            break;
    }
    return result;
}

/* Starts an effect from the beginning (its delay first). Returns 0. */
/* @orig main 0x8006C134 */
static s32 steer_effect_play(SteerEffect* effect) {
    effect->flags |= STEER_EFFECT_PLAYING;
    effect->flags &= ~STEER_EFFECT_UPDATED;
    effect->elapsed = 0;
    effect->delay_left = effect->delay;
    if (effect->flags & STEER_EFFECT_KIND_PERIODIC) {
        effect->phase = (u32)effect->data.periodic.phase << 16;
    }
    return STEER_OK;
}

/* Stops an effect. Returns 0. */
/* @orig main 0x8006C17C */
static s32 steer_effect_halt(SteerEffect* effect) {
    effect->flags &= ~STEER_EFFECT_PLAYING;
    return STEER_OK;
}

/* Advances an effect by dt ms and computes its force on the wheel axis (effect->level; 0 while it is
 * stopped or delayed). An effect ends once its duration has passed, but not before it was updated
 * once. Returns 1, or 0 for an effect without a kind (level unchanged). */
/* @orig main 0x8006C190 */
static s32 steer_effect_update(SteerEffect* effect, u32 dt) {
    s32 level;

    if (effect->flags & STEER_EFFECT_PLAYING) {
        if (effect->delay_left != 0) {
            effect->delay_left -= dt;
            if ((s32)effect->delay_left < 0) {
                effect->delay_left = 0;
            }
        } else {
            effect->elapsed += dt;
            if (effect->duration != STEER_DURATION_INFINITE && effect->duration < effect->elapsed &&
                (effect->flags & STEER_EFFECT_UPDATED)) {
                effect->flags &= ~STEER_EFFECT_PLAYING;
            }
        }
    }
    effect->flags |= STEER_EFFECT_UPDATED;
    if (!((effect->flags & STEER_EFFECT_PLAYING) && effect->delay_left == 0)) {
        effect->level = 0;
        return 1;
    }

    if (effect->flags & STEER_EFFECT_KIND_CONSTANT) {
        level = steer_effect_envelope(effect, &effect->data.constant.envelope, effect->data.constant.level);
        steer_effect_project(level, (u8)effect->data.constant.direction, &effect->level);
    } else if (effect->flags & STEER_EFFECT_KIND_RAMP) {
        s32 start = effect->data.ramp.start;

        level = start + steer_muldiv(effect->data.ramp.end - start, (s32)effect->elapsed, (s32)effect->duration);
        steer_effect_project(level, (u8)effect->data.ramp.direction, &effect->level);
    } else if (effect->flags & STEER_EFFECT_KIND_PERIODIC) {
        u32 period = effect->data.periodic.period;
        s16 magnitude;
        s32 wave;

        /* port: the Gekko's divwu gives 0 for a zero divisor (a period of 0 is only possible when the
         * parameters of a condition were set over a periodic effect) */
        effect->phase += period != 0 ? (dt << 24) / period : 0;
        if (effect->phase >= 0x1000000) {
            effect->phase -= effect->phase & 0xFF000000;
        }
        magnitude =
            (s16)steer_effect_envelope(effect, &effect->data.periodic.envelope, effect->data.periodic.magnitude);
        switch (effect->type) {
            case STEER_EFFECT_SINE:
                wave = steer_wave(s_steer_sine_table, (effect->phase >> 16) & 0xFF);
                break;
            case STEER_EFFECT_SQUARE:
                wave = -STEER_WAVE_ONE;
                if ((effect->phase >> 16) < 0x80) {
                    wave = STEER_WAVE_ONE;
                }
                break;
            case STEER_EFFECT_TRIANGLE:
                wave = steer_wave(s_steer_ramp_table, (effect->phase >> 16) & 0xFF);
                break;
            case STEER_EFFECT_SAW_UP:
                wave = s_steer_ramp_table[(effect->phase >> 18) & 0x3F];
                break;
            case STEER_EFFECT_SAW_DOWN:
                wave = s_steer_ramp_table[(0xFF - ((effect->phase >> 16) & 0xFF)) >> 2];
                break;
            default:
                wave = 0;
                break;
        }
        level = steer_muldiv(wave, magnitude, STEER_WAVE_ONE) + effect->data.periodic.offset;
        steer_effect_project(level, (u8)effect->data.periodic.direction, &effect->level);
    } else if (effect->flags & STEER_EFFECT_KIND_CONDITION) {
        switch (effect->type) {
            case STEER_EFFECT_SPRING:
                effect->level = steer_effect_spring(effect, &effect->data.condition);
                break;
            case STEER_EFFECT_DAMPER:
                effect->level = steer_effect_damper(effect, &effect->data.condition);
                if (effect->level == 0) {
                    effect->level = effect->level + 1; /* a resting damper outputs 1, not 0 */
                }
                break;
            default:
                effect->level = 0;
                break;
        }
    } else {
        return 0;
    }
    return 1;
}

/* The envelope applied to a level: during the attack the magnitude goes from attack_level to |level|,
 * during the fade (the last fade_time ms of a finite duration) from |level| to fade_level; the sign of
 * level is kept. */
/* @orig main 0x8006C570 */
static s32 steer_effect_envelope(const SteerEffect* effect, const SteerEnvelope* env, s32 level) {
    u32 elapsed = effect->elapsed;
    s32 magnitude = level < 0 ? -level : level;
    u32 negative = (u32)level >> 31;
    s32 result = magnitude;

    if (elapsed < env->attack_time) {
        result = env->attack_level + steer_muldiv((s32)elapsed, magnitude - env->attack_level, (s32)env->attack_time);
    } else if (effect->duration != STEER_DURATION_INFINITE) {
        u32 fade_start = effect->duration - env->fade_time;

        if (elapsed > fade_start) {
            if (elapsed < effect->duration) {
                result = magnitude +
                         steer_muldiv((s32)(elapsed - fade_start), env->fade_level - magnitude, (s32)env->fade_time);
            } else {
                result = env->fade_level;
            }
        }
    }
    if (negative != 0) {
        result = -result;
    }
    return result;
}

/* The part of a force of `level` (-255..255) in `direction` (1/256 turns) that acts on the wheel:
 * *out = -level * sin(direction) scaled to -127..127. */
/* @orig main 0x8006C634 */
static void steer_effect_project(s32 level, u8 direction, s32* out) {
    s32 sine = steer_wave(s_steer_sine_table, direction);

    *out = -steer_muldiv(level * sine, 127, 255 * STEER_WAVE_ONE);
}

/* Spring: a force against the distance of the wheel from the dead band, limited to the saturation of
 * that side. */
/* @orig main 0x8006C6E8 */
static s32 steer_effect_spring(const SteerEffect* effect, const SteerCondition* cond) {
    s32 pos = effect->force->motion.pos_fixed;
    s32 force;

    if (pos < effect->band_lo) {
        force = ((pos - effect->band_lo) * cond->neg_coefficient) / 0x20000;
        if (force < -cond->neg_saturation) {
            force = -cond->neg_saturation;
        }
        if (force > cond->neg_saturation) {
            force = cond->neg_saturation;
        }
        return -force;
    }
    if (pos > effect->band_hi) {
        force = ((pos - effect->band_hi) * cond->pos_coefficient) / 0x20000;
        if (force < -cond->pos_saturation) {
            force = -cond->pos_saturation;
        }
        if (force > cond->pos_saturation) {
            force = cond->pos_saturation;
        }
        return -force;
    }
    return 0;
}

/* Damper: a force against the wheel speed, limited to the saturation of the side it turns to. */
/* @orig main 0x8006C788 */
static s32 steer_effect_damper(const SteerEffect* effect, const SteerCondition* cond) {
    s32 velocity = effect->force->motion.velocity;
    s32 coefficient;
    s32 saturation;
    s32 force;

    if (velocity < 0) {
        coefficient = -cond->neg_coefficient;
        saturation = cond->neg_saturation;
    } else {
        coefficient = -cond->pos_coefficient;
        saturation = cond->pos_saturation;
    }
    /* velocity * coefficient * 20 / 0xFF000 with the console's 32-bit wrap-around */
    force = (s32)((u32)velocity * (u32)coefficient * 20u) / 0xFF000;
    if (force < -saturation) {
        force = -saturation;
    }
    if (force > saturation) {
        force = saturation;
    }
    return force;
}

/* Resets the movement tracking of a wheel and loads the speed filter. */
/* @orig main 0x8006C7E8 */
static void steer_motion_init(SteerMotion* motion, SteerForce* owner) {
    /* port: the console copies a one-element local {0x1000} and reads the stack past it for taps 1-9;
     * all ten are overwritten below, so the missing taps are 0 here. */
    s32 identity[STEER_VELOCITY_TAPS] = {STEER_FIXED_ONE};
    s32 i;

    motion->time = 0;
    motion->vel_index = 0;
    motion->history_index = 0;
    for (i = 0; i < STEER_MOTION_HISTORY; i++) {
        motion->dpos_history[i] = 0;
        motion->dt_history[i] = 0;
    }
    motion->owner = owner;
    motion->output = 0;
    motion->pos_fixed = 0;
    motion->pos = 0;
    motion->velocity = 0;
    motion->time = OSTicksToMilliseconds(OSGetTick());
    for (i = 0; i < STEER_VELOCITY_TAPS; i++) {
        motion->weights[i] = identity[i];
        motion->vel_history[i] = 0;
    }
    motion->vel_index = 0;
    for (i = 0; i < STEER_VELOCITY_TAPS; i++) {
        s_steer_velocity_weights[i] = (s32)(4096.0f * s_steer_velocity_weights_f[i]);
    }
    for (i = 0; i < STEER_VELOCITY_TAPS; i++) {
        motion->weights[i] = s_steer_velocity_weights[i];
        motion->vel_history[i] = 0;
    }
    motion->vel_index = 0;
}

/* Runs the force feedback of a wheel (every SI poll, steer_poll): measures the wheel speed over the
 * last 16 ms and filters it, updates every playing effect, sums the forces (shaped by
 * g_steer_force_curve) and the conditions, applies the gain and sends the level (-128..128) to the
 * wheel when it changed. Returns the level. */
/* @orig main 0x8006C92C */
s32 steer_force_update(SteerForce* force) {
    SteerMotion* motion = &force->motion;
    s32 force_sum = 0;
    s32 condition_sum = 0;
    u32 now;
    u32 dt;
    s32 prev_pos;
    s32 index;
    s32 count;
    s32 sum_dpos;
    u32 sum_dt;
    s32 velocity;
    s32 gain;
    s32 level;
    s32 output;
    u32 slot;

    /* time since the last update, then read the wheel position */
    now = OSTicksToMilliseconds(OSGetTick());
    dt = now - motion->time;
    motion->time = now;
    prev_pos = motion->pos;
    motion->pos = motion->owner->channel->out.steering;
    motion->pos_fixed = motion->pos * STEER_FIXED_ONE;
    /* record this move in the history ring buffer (newest first) */
    motion->history_index--;
    if (motion->history_index < 0) {
        motion->history_index = STEER_MOTION_HISTORY - 1;
    }
    motion->dpos_history[motion->history_index] = motion->pos - prev_pos;
    motion->dt_history[motion->history_index] = dt;

    /* position change over the last STEER_VELOCITY_WINDOW ms (the oldest move counted in part) */
    /* walk the history from the newest move to older ones */
    sum_dpos = 0;
    sum_dt = 0;
    index = motion->history_index;
    for (count = 0; count < STEER_MOTION_HISTORY && sum_dt < STEER_VELOCITY_WINDOW; count++) {
        sum_dpos += motion->dpos_history[index];
        sum_dt += motion->dt_history[index];
        index++;
        if (index == STEER_MOTION_HISTORY) {
            index = 0;
        }
    }
    /* count only the part of the oldest move that falls inside the window */
    if (sum_dt > STEER_VELOCITY_WINDOW) {
        index--;
        if (index < 0) {
            index = STEER_MOTION_HISTORY - 1;
        }
        sum_dpos -= steer_muldiv((s32)(sum_dt - STEER_VELOCITY_WINDOW), motion->dpos_history[index],
                                 (s32)motion->dt_history[index]);
    }

    /* the filtered speed: the last STEER_VELOCITY_TAPS speeds, oldest first, times weights[9..0] */
    motion->vel_history[motion->vel_index++] = sum_dpos;
    if (motion->vel_index > STEER_VELOCITY_TAPS - 1) {
        motion->vel_index = 0;
    }
    /* weighted sum of the stored speeds (the FIR filter) */
    velocity = 0;
    for (count = 0; count < STEER_VELOCITY_TAPS; count++) {
        s32 sample = motion->vel_history[motion->vel_index++];

        velocity += sample * motion->weights[STEER_VELOCITY_TAPS - 1 - count];
        if (motion->vel_index > STEER_VELOCITY_TAPS - 1) {
            motion->vel_index = 0;
        }
    }
    motion->velocity = velocity;

    /* update every playing effect; force effects and condition effects are summed apart */
    for (slot = 0; slot < STEER_FORCE_EFFECTS; slot++) {
        SteerEffect* effect = motion->owner->effects[slot];
        s32 is_force;

        if (effect == NULL || !(effect->flags & STEER_EFFECT_PLAYING)) {
            continue;
        }
        steer_effect_update(effect, dt);
        if ((effect->flags & STEER_EFFECT_PLAYING) && effect->delay_left == 0) {
            level = steer_clamp(effect->level, -127, 127);
            is_force = effect->flags & STEER_EFFECT_FORCE;
        } else {
            level = 0;
            is_force = 0;
        }
        if (is_force) {
            force_sum += level;
        } else {
            condition_sum += level;
        }
    }

    /* shape the force sum with g_steer_force_curve, apply the gain and add the conditions */
    gain = motion->owner->gain;
    level = force_sum;
    if (level > 128) {
        level = 128;
    }
    if (level < -128) {
        level = -128;
    }
    if (level < 0) {
        level = -g_steer_force_curve[-level];
    } else {
        level = g_steer_force_curve[level];
    }
    if (gain < 255) {
        level = steer_muldiv(level, gain, 255);
        condition_sum = steer_muldiv(condition_sum, gain, 255);
    }
    output = level + condition_sum;
    if (output > 128) {
        output = 128;
    }
    if (output < -128) {
        output = -128;
    }
    /* send the level only when it changes */
    if (motion->output != output) {
        motion->output = output;
        if (output == 0) {
            SIControlSteering(motion->owner->channel->chan, STEER_CONTROL_MOTOR_OFF, 0);
        } else {
            SIControlSteering(motion->owner->channel->chan, STEER_CONTROL_FORCE, output);
        }
    }
    return output;
}
