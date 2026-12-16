/* "!pilot" of input scripts (main.cpp): a development helper that steers player 1's machine itself, for scenarios
 * that need a player who really drives (the computer drivers of the original's debug keys cannot be told where to
 * go). It reads the race (the machine, its place on the course, the story mode's capsules) and only decides the
 * controls; it never changes the game's state. main.cpp injects what it decides on controller 1 and prints every
 * change as an input script line ("[pilot] FRAME A stick X 0"), so that a scenario can contain the recorded drive
 * instead of the pilot (tests/scenarios/story_chapter1_clear.txt was made this way): played back, the same controls
 * at the same frames give the same race (virtual time is deterministic).
 *
 * What it does: hold A (accelerate) and steer towards the nearest capsule ahead that was not collected yet (story
 * chapter 1, phys.c PHYS_KIND_FLAG0); without one in reach it steers back towards the middle of the course. Steering is
 * a proportional controller on the angle between the machine's nose and the target. "!pilot-hunt": the target is the
 * nearest computer machine, which it spin-attacks when it is close (scenarios of knock-outs, tests/scenarios/
 * gp_ko_bonus.txt). FZGX_PILOT_MAXSPEED=KMH: no throttle above that speed (a drive that touches no wall). */
#include "game.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/phys.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define DEV_PILOT_PI 3.14159265358979f
/* capsules further ahead than this (course units) are not aimed at */
#define DEV_PILOT_REACH 600.0f
/* look-ahead distance when the pilot steers back to the middle of the course */
#define DEV_PILOT_LOOKAHEAD 250.0f
/* stick X per radian of angle to the target, and the stick's range */
#define DEV_PILOT_GAIN 260.0f
#define DEV_PILOT_STICK_MAX 100
/* the stick moves in steps of this size (fewer script lines) */
#define DEV_PILOT_STICK_STEP 4

/* Calibration and diagnostics: FZGX_PILOT_LOG=1 prints the pilot's view of every frame. */
static s32 s_dev_pilot_log = -1;
/* player 1's machine when he last drove (diagnostics while the computer drives it) */
static s32 s_dev_pilot_last_car = -1;
/* the course following: stick X per radian, look-ahead distance (FZGX_PILOT_TRACK=GAIN,LOOKAHEAD) */
static f32 s_dev_pilot_track_gain = DEV_PILOT_GAIN;
static f32 s_dev_pilot_lookahead = DEV_PILOT_LOOKAHEAD;
/* the capsule being aimed at (-1: none) */
static s32 s_dev_pilot_target = -1;
/* "!pilot-hunt": aim at the nearest computer machine ahead instead of capsules and spin-attack it when it is close
 * (main.cpp); frames left of the current spin attack (Z held with the stick out) and of the pause after it */
static s32 s_dev_pilot_hunt = 0;
/* FZGX_PILOT_MAXSPEED (tuning): above this speed (km/h) the pilot lets go of A; 0: never */
static f32 s_dev_pilot_max_speed = 0.0f;
static s32 s_dev_pilot_spin = 0;
static s32 s_dev_pilot_spin_dir = 1;
/* a computer machine nearer than this (course units) is spin-attacked; machines further ahead are not hunted */
#define DEV_PILOT_HUNT_REACH 250.0f
/* the spin range (course units), the frames of a spin attack and of the pause after it
 * (FZGX_PILOT_HUNT=RANGE,SPIN,PAUSE for tuning) */
static f32 s_dev_pilot_spin_range = 6.0f;
static s32 s_dev_pilot_spin_frames = 5;
static s32 s_dev_pilot_spin_pause = 15;
/* "!pilot-snake" (time attack scenarios of the staff ghosts, docs/STATUS.md "Unlock conditions"): the pilot snakes (the
 * technique of "Hidden features and techniques": L + stick left and R + stick right alternating every frame on top of
 * his steering) while he steers less than s_dev_pilot_snake_max_steer and drives faster than
 * s_dev_pilot_snake_min_speed, and boosts (Y) from the second lap on while the energy is above
 * s_dev_pilot_boost_energy (0: never) and he steers less than that; FZGX_PILOT_SNAKE=AMOUNT,MAXSTEER,MINSPEED,ENERGY
 * tunes it */
static s32 s_dev_pilot_snake = 0;
static s32 s_dev_pilot_snake_amount = 90;
static s32 s_dev_pilot_snake_max_steer = 40;
static f32 s_dev_pilot_snake_min_speed = 800.0f;
static f32 s_dev_pilot_boost_energy = 0.0f;
/* FZGX_PILOT_BOOST=ENERGY,MAXSTEER,LAP: boosts without snaking (also with "!pilot"), from lap LAP (0-based) on */
static s32 s_dev_pilot_boost_max_steer = 40;
static s32 s_dev_pilot_boost_lap = 1;

void dev_pilot_set_snake(s32 on) { s_dev_pilot_snake = on; }

/* Getting unstuck: slower than DEV_PILOT_STUCK_SPEED km/h for DEV_PILOT_STUCK_FRAMES frames (after being faster than
 * twice that in this race) makes the pilot follow the course without capsules for DEV_PILOT_UNSTUCK_FRAMES frames. */
#define DEV_PILOT_STUCK_SPEED 150.0f
#define DEV_PILOT_STUCK_FRAMES 30
#define DEV_PILOT_UNSTUCK_FRAMES 90
static s32 s_dev_pilot_was_fast = 0;
static s32 s_dev_pilot_slow = 0;
static s32 s_dev_pilot_unstuck = 0;
/* FZGX_PILOT_CAPSULE_ANGLE=RADIANS: capsules further than this from the course's direction are not aimed at (0: any;
 * a capsule on another part of the course, behind a wall) */
static f32 s_dev_pilot_capsule_angle = 0.0f;

void dev_pilot_set_hunt(s32 on) {
    s_dev_pilot_hunt = on;
    s_dev_pilot_spin = 0;
}

static s32 dev_pilot_player_car(void) {
    Car* cars = car_get_cars_debug();
    s32 num = *car_debug_ptr_num();
    s32 i;

    /* a race with laps, or a practice run without a lap count (the race running: SMD_GAME_RACE) */
    if (cars == NULL || (game_get_laps() == 0 && !(g_game_mode == MD_GAME && g_game_race_state == SMD_GAME_RACE))) {
        return -1;
    }
    /* in the game mode only from the countdown on: the machines of a cup's next race exist from its course intro on,
     * and A and the stick held there would skip the course intro and move the balance slider of the machine
     * settings (game.c's race state: SMD_GAME_COURSE_INTRO, SMD_GAME_CUSTOMIZE, SMD_GAME_COURSE_VIEW) */
    if (g_game_mode == MD_GAME && g_game_race_state != SMD_GAME_RACE_START && g_game_race_state != SMD_GAME_RACE) {
        return -1;
    }
    for (i = 0; i < num; i++) {
      if (cars[i].player == 0) {
        return i;
      }
    }
    return -1;
}

/* `d` in the machine's frame (Car.orientation: its columns are the machine's axes). */
static void dev_pilot_to_local(const Car* car, const Vec* d, Vec* out) {
  out->x = car->orientation[0][0] * d->x + car->orientation[1][0] * d->y + car->orientation[2][0] * d->z;
  out->y = car->orientation[0][1] * d->x + car->orientation[1][1] * d->y + car->orientation[2][1] * d->z;
  out->z = car->orientation[0][2] * d->x + car->orientation[1][2] * d->y + car->orientation[2][2] * d->z;
}

/* The stick X for player 1 this frame; DEV_PILOT_NO_RACE (main.cpp leaves the controller alone) when player 1
 * does not drive a machine. The value can instead be DEV_PILOT_SPIN (hold Z: a spin attack of "!pilot-hunt") and / or
 * DEV_PILOT_IDLE (no A: FZGX_PILOT_MAXSPEED) or-ed with the stick X + 128. */
#define DEV_PILOT_NO_RACE 0x7FFF
#define DEV_PILOT_SPIN 0x10000
#define DEV_PILOT_IDLE 0x20000
#define DEV_PILOT_L 0x40000     /* "!pilot-snake": L held too */
#define DEV_PILOT_R 0x80000     /* "!pilot-snake": R held too */
#define DEV_PILOT_BOOST 0x100000 /* "!pilot-snake": Y pressed (a boost) */
s32 dev_pilot_frame(long frame) {
    s32 index = dev_pilot_player_car();
    Car* car;
    CarCourse* course;
    s16 count;
    s16 i;
    s32 best = -1;
    f32 best_ahead = DEV_PILOT_REACH;
    Vec best_local = {0.0f, 0.0f, 0.0f};
    f32 angle;
    f32 yaw;
    f32 stick;
    s32 out;

    if (s_dev_pilot_log < 0) {
        const char* env = getenv("FZGX_PILOT_LOG");
        s_dev_pilot_log = (env != NULL && env[0] == '1') ? 1 : 0;
        env = getenv("FZGX_PILOT_TRACK"); /* "GAIN,LOOKAHEAD" of the course following (tuning) */
        if (env != NULL) {
            sscanf(env, "%f,%f", &s_dev_pilot_track_gain, &s_dev_pilot_lookahead);
        }
        env = getenv("FZGX_PILOT_MAXSPEED"); /* km/h: the pilot lets go of A above it (a calmer drive) */
        if (env != NULL) {
            s_dev_pilot_max_speed = (f32)atof(env);
        }
        env = getenv("FZGX_PILOT_CAPSULE_ANGLE");
        if (env != NULL) {
            s_dev_pilot_capsule_angle = (f32)atof(env);
        }
        env = getenv("FZGX_PILOT_SNAKE");
        if (env != NULL) {
            sscanf(env, "%d,%d,%f,%f", &s_dev_pilot_snake_amount, &s_dev_pilot_snake_max_steer,
                   &s_dev_pilot_snake_min_speed, &s_dev_pilot_boost_energy);
        }
        env = getenv("FZGX_PILOT_BOOST");
        if (env != NULL) {
            sscanf(env, "%f,%d,%d", &s_dev_pilot_boost_energy, &s_dev_pilot_boost_max_steer, &s_dev_pilot_boost_lap);
        }
        env = getenv("FZGX_PILOT_HUNT");
        if (env != NULL) {
            sscanf(env, "%f,%d,%d", &s_dev_pilot_spin_range, &s_dev_pilot_spin_frames, &s_dev_pilot_spin_pause);
        }
    }
    if (index < 0) {
        s_dev_pilot_target = -1;
        s_dev_pilot_was_fast = 0;
        s_dev_pilot_slow = 0;
        s_dev_pilot_unstuck = 0;
        if (s_dev_pilot_log && s_dev_pilot_last_car >= 0 && car_get_cars_debug() != NULL && game_get_laps() != 0 &&
            s_dev_pilot_last_car < *car_debug_ptr_num()) {
            /* the computer drives player 1's machine (debug keys): where it is, to time the hand-back */
            printf("[pilot-log] %ld computer lap %d distance %.0f of %.0f\n", frame, car_get_lap(s_dev_pilot_last_car),
                   car_get_lap_distance(s_dev_pilot_last_car), car_get_lap_length(s_dev_pilot_last_car));
        }
        return DEV_PILOT_NO_RACE;
    }
    s_dev_pilot_last_car = index;
    car = car_get(index);
    course = car_get_course(index);
    yaw = (f32)(s16)course->angle * (2.0f * DEV_PILOT_PI / 65536.0f);
    /* stuck (slower than DEV_PILOT_STUCK_SPEED for DEV_PILOT_STUCK_FRAMES after he was fast, e.g. against a wall while
     * aiming at a capsule behind it): follow the course without capsules for DEV_PILOT_UNSTUCK_FRAMES */
    if (car->speed > 2.0f * DEV_PILOT_STUCK_SPEED) {
        s_dev_pilot_was_fast = 1;
    }
    if (s_dev_pilot_unstuck > 0) {
        s_dev_pilot_unstuck--;
    } else if (s_dev_pilot_was_fast && car->speed < DEV_PILOT_STUCK_SPEED) {
        if (++s_dev_pilot_slow > DEV_PILOT_STUCK_FRAMES) {
            s_dev_pilot_unstuck = DEV_PILOT_UNSTUCK_FRAMES;
            s_dev_pilot_slow = 0;
            s_dev_pilot_target = -1;
        }
    } else {
        s_dev_pilot_slow = 0;
    }
    count = s_dev_pilot_unstuck > 0 ? 0 : phys_get_count(PHYS_KIND_FLAG0);
    for (i = 0; i < count; i++) {
        PhysObj* obj = phys_get_obj(PHYS_KIND_FLAG0, i);
        Vec d;
        Vec local;
        f32 ahead;

        if (obj == NULL || phys_obj_test_flags(obj, PHYS_FLAG_GET)) {
            continue;
        }
        d.x = obj->pos.x - car->pos.x;
        d.y = obj->pos.y - car->pos.y;
        d.z = obj->pos.z - car->pos.z;
        dev_pilot_to_local(car, &d, &local);
        ahead = -local.z; /* the machine's nose points along -z */
        if (i == s_dev_pilot_target && ahead > 0.0f && ahead < DEV_PILOT_REACH) {
            /* stay with the capsule chosen before (two side by side: one now, the other in a later lap) */
            best = i;
            best_ahead = ahead;
            best_local = local;
            break;
        }
        if (ahead > 5.0f && ahead < best_ahead && fabsf(local.x) < ahead + 30.0f &&
            (s_dev_pilot_capsule_angle <= 0.0f || fabsf(atan2f(local.x, ahead) - yaw) < s_dev_pilot_capsule_angle)) {
            best = i;
            best_ahead = ahead;
            best_local = local;
        }
    }
    s_dev_pilot_target = best; /* (the chosen one was collected or passed: the nearest one ahead) */
    if (s_dev_pilot_hunt) {
        /* the nearest computer machine still racing, ahead or beside (it is the target while no capsule is) */
        Car* cars = car_get_cars_debug();
        s32 num = *car_debug_ptr_num();
        s32 k;
        f32 nearest = DEV_PILOT_HUNT_REACH;
        s32 rival = -1;
        Vec rival_local = {0.0f, 0.0f, 0.0f};

        for (k = 0; k < num; k++) {
            Vec d;
            Vec local;
            f32 dist;

            if (k == index || !(cars[k].flags & CAR_FLAG_CPU) || (cars[k].flags & CAR_FLAG_OUT_OF_RACE)) {
                continue;
            }
            d.x = cars[k].pos.x - car->pos.x;
            d.y = cars[k].pos.y - car->pos.y;
            d.z = cars[k].pos.z - car->pos.z;
            dev_pilot_to_local(car, &d, &local);
            dist = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
            if (-local.z > -s_dev_pilot_spin_range && dist < nearest) {
                nearest = dist;
                rival = k;
                rival_local = local;
            }
        }
        if (s_dev_pilot_spin > 0) {
            s_dev_pilot_spin--;
        }
        if (rival >= 0 && nearest < s_dev_pilot_spin_range && s_dev_pilot_spin == 0) {
            s_dev_pilot_spin = s_dev_pilot_spin_frames + s_dev_pilot_spin_pause;
            s_dev_pilot_spin_dir = rival_local.x < 0.0f ? -1 : 1;
        }
        if (s_dev_pilot_spin > s_dev_pilot_spin_pause) {
            /* Z with the stick thrown out towards the rival (car.c car_input_strafe_ramp: both strafes and a quick
             * steering move) */
            return DEV_PILOT_SPIN | (s_dev_pilot_spin_dir * DEV_PILOT_STICK_MAX + 128);
        }
        if (best < 0 && rival >= 0) {
            best = rival;
            best_ahead = -rival_local.z > 1.0f ? -rival_local.z : 1.0f;
            best_local = rival_local;
        }
    }
    if (best >= 0) {
        angle = atan2f(best_local.x, best_ahead);
    } else {
        angle = atan2f(-course->lateral, s_dev_pilot_lookahead) + yaw; /* yaw < 0: the nose points right */
    }
    stick = (best >= 0 ? DEV_PILOT_GAIN : s_dev_pilot_track_gain) * angle;
    if (stick > DEV_PILOT_STICK_MAX) {
        stick = DEV_PILOT_STICK_MAX;
    } else if (stick < -DEV_PILOT_STICK_MAX) {
        stick = -DEV_PILOT_STICK_MAX;
    }
    out = (s32)(stick / DEV_PILOT_STICK_STEP) * DEV_PILOT_STICK_STEP;
    if (s_dev_pilot_log) {
      printf(
          "[pilot-log] %ld lap %d distance %.0f lat %.1f width %.1f yaw %.3f speed %.0f cap %d (%.1f %.1f %.1f) "
          "left %d stick %d\n",
          frame, car_get_lap(index), car_get_lap_distance(index), course->lateral, course->surface_width, yaw,
          car->speed, best, best_local.x, best_local.y, best_local.z, phys_get_remaining_count(PHYS_KIND_FLAG0), out);
    }
    {
        s32 flags = 0;
        s32 steer = out;
        s32 abs_steer = steer < 0 ? -steer : steer;

        /* boosts (FZGX_PILOT_BOOST, or the 4th value of FZGX_PILOT_SNAKE): Y every 8 frames while the energy is above
         * the limit and he steers little, from lap s_dev_pilot_boost_lap (0-based) on */
        if (s_dev_pilot_boost_energy > 0.0f && car_get_lap(index) >= s_dev_pilot_boost_lap &&
            car->energy > s_dev_pilot_boost_energy && abs_steer < s_dev_pilot_boost_max_steer && (frame & 7) == 0) {
          flags |= DEV_PILOT_BOOST;
        }
        if (s_dev_pilot_snake != 0 && best < 0 && car->speed > s_dev_pilot_snake_min_speed &&
            abs_steer < s_dev_pilot_snake_max_steer) {
            if (frame & 1) {
                flags |= DEV_PILOT_R;
                steer += s_dev_pilot_snake_amount;
            } else {
                flags |= DEV_PILOT_L;
                steer -= s_dev_pilot_snake_amount;
            }
            steer = steer > 127 ? 127 : (steer < -127 ? -127 : steer);
        }
        if (flags != 0) {
            return flags | (steer + 128);
        }
    }
    if (s_dev_pilot_max_speed > 0.0f && car->speed > s_dev_pilot_max_speed) {
        return DEV_PILOT_IDLE | (out + 128); /* FZGX_PILOT_MAXSPEED: no throttle above it */
    }
    return out;
}
