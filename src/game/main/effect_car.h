/* effect_car.h - effect_car.c of main.rel: the effects of the machines. Every machine has one kind-1 effect
 * (EFFECT_KIND_CAR: effect_car_init / _update / _draw / _free, spawned by car.c with Effect.owner_or_work = its Car)
 * whose update spawns the machine's particles every frame: boost flames and arcs, scrape and landing sparks,
 * low-energy smoke, course specific splashes, attack and recovery effects; and four kind-4 effects
 * (EFFECT_KIND_CAR_HIT, one per Car.wall_corners record) that spark when the machine collides. car.c and stcoli.c
 * call the collision effects directly. */
/* Subsystem document: docs/game/effects.md */
#ifndef FZGX_MAIN_EFFECT_CAR_H
#define FZGX_MAIN_EFFECT_CAR_H

#define UNIT_main_rel_effect_car

#include "game.h"
#include "main/effect.h"

/* Effect.flags of the kind-1 effect (edge detection of machine states). */
/* Set while the machine has neither CAR_FLAG_SPIN_ATTACK nor CAR_FLAG_SIDE_ATTACK: the first frame of an
 * attack spawns the attack blurs (effect_car_attack_blur). */
#define EFFECT_CAR_FLAG_ATTACK_READY 0x00002000u
/* Set while the machine's CAR_FLAG3_PIT (car_get_flags3) is clear: the first frame it is set spawns the
 * glow and flares that hold on to the machine while the bit stays set (effect_car_hold_glow / _flares). */
#define EFFECT_CAR_FLAG_HOLD_READY 0x00040000u

/* Effect.hit_flags of a kind-4 effect. */
#define EFFECT_CAR_HIT_ARCS 0x1  /* spawn arcs from the collision point this frame */
#define EFFECT_CAR_HIT_BURST 0x2 /* 3..4 arcs instead of 1 (the first frame of a new collision) */

/* Size of the work block of a kind-1 effect (Effect.model_or_work, allocated by effect_car_init): the blur trails
 * of the two attack blurs (kind 28, Effect.owner_or_work of both; EFFECT_BLUR_NUM Vec per screen, two times four
 * screens: 0x300 bytes, the same natively). */
#define EFFECT_CAR_WORK_SIZE (2 * 4 * EFFECT_BLUR_NUM * sizeof(Vec))

/* ---- effect_car.c (main_rel 0x680F8-0x72647) ---- */

void effect_car_init(Effect* effect);
void effect_car_free(Effect* effect);
void effect_car_update(Effect* effect);
void effect_car_draw(Effect* effect);
void effect_car_collide(s8 index_a, s8 index_b);
void effect_car_bomb_hit(s16 car_index, const Vec* pos, Vec* normal, f32 strength);
void effect_car_hit_init(Effect* effect);
void effect_car_hit_update(Effect* effect);
void effect_car_boost_arcs(Effect* effect, const Vec* up);
void effect_car_scrape_sparks(Effect* effect, const Vec* side);
void effect_car_land_sparks(Effect* effect, const Vec* side);
void effect_car_boost_flame(Effect* effect);
void effect_car_damage_smoke(Effect* effect, const Vec* up, f32 energy);
void effect_car_spawn_sparks(Effect* src, Vec* dir, f32 strength, f32 spread);
void effect_car_hold_flares(Effect* effect, const Vec* up, f32 energy);
void effect_car_hold_glow(Effect* effect, f32 energy);
void effect_car_orbit_arc(Effect* src, const Vec* up, f32 strength);
void effect_car_leaves(Effect* effect, const Vec* up, u8 max_count);
void effect_car_hit_flash(const Vec* pos, const Vec* vel, f32 strength);
void effect_car_boost_warp(Effect* effect, const Vec* dir, u8 mode, f32 a3);
void effect_car_water_spray(Effect* effect, const Vec* side);
void effect_car_water_mist(Effect* effect, const Vec* up);
void effect_car_attack_blur(Effect* effect);
void effect_car_wreck(Effect* effect, Vec* up);
void effect_car_explode_check(Effect* effect, Vec* up);
void effect_car_explode(Effect* effect, Vec* up);
void effect_car_spark_burst(Effect* effect, Vec* dir, f32 strength, f32 spread);
void effect_car_bomb_glows(Effect* effect, const Vec* up, s32 life);
void effect_car_debris(Effect* effect, Vec* dir, u8 count, u8 pool_b);
void effect_car_smoke(Effect* effect, const Vec* up, s32 thin_out, f32 size, f32 grow);
void effect_car_fire(Effect* effect, const Vec* up, u32 life, f32 size);
void effect_car_flame_puff(Effect* effect, const Vec* up, s32 life, f32 size);
void effect_car_fireballs(Effect* effect, Vec* up);
void effect_car_ufo(Effect* effect, const Vec* up, u16 timer);
void effect_car_ufo_arcs(Effect* effect, const Vec* up);
s16 effect_car_spawn_ufo(Effect* effect);
void effect_car_dirt(Effect* effect);

#endif
