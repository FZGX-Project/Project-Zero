/* shadowmap.c - the machines' shadows (main.rel 0x5672C-0x57710): every racer has a 64 x 64 intensity
 * texture of its silhouette (rendered into the corner of the frame buffer and copied out before the frame,
 * car_shadow_prerender), a matrix that flattens a quad under the machine onto the ground plane
 * (car_shadow_calc) and a 2D-ordered draw of that quad with the texture (car_shadow_draw /
 * car_shadow_sprite_draw). The record type (CarShadow) lives in car.h: car.c allocates the array. */
/* Subsystem document: docs/game/courses.md */
#ifndef FZGX_MAIN_SHADOWMAP_H
#define FZGX_MAIN_SHADOWMAP_H

#define UNIT_main_rel_shadowmap

#include "game.h"
#include "main/car.h"
#include "main/font.h"

/* Size in texels of a shadow texture (the 128 x 128 frame buffer corner it is rendered into is box-filtered
 * down to it). */
#define CAR_SHADOW_TEX_SIZE 64
/* The shadow quad spans -CAR_SHADOW_HALF_SIZE..CAR_SHADOW_HALF_SIZE in the shadow's frame (the orthographic
 * projection of the texture covers the same square). */
#define CAR_SHADOW_HALF_SIZE 3.0f

/* The draw of one shadow quad in the 2D ordering table (sprite_work_alloc; car_shadow_draw fills it,
 * car_shadow_sprite_draw draws it). */
typedef struct CarShadowSprite {
    /* 0x00 */ FontOrderNode node; /* draw = car_shadow_sprite_draw */
    /* 0x08 */ Vec corners[4];     /* the quad in view space */
    /* 0x38 */ GXTexObj* tex_obj;  /* CarShadow.tex_obj */
    /* 0x3C */ GXColor color;      /* the shadow colour; alpha scaled by CarShadow.alpha */
    /* 0x40 */ GXCompare z_func;   /* GX_LEQUAL (quad pulled 3 units towards the eye) or GX_ALWAYS (near the eye) */
} CarShadowSprite;                 /* size = 0x44 (console) */

void car_shadows_init(CarShadow* shadows, s8 count);
/* port (0.4.0, car.c car_port_shadows_redraw): the shadow textures of the `count` records drawn again at the next
 * CarShadowPreRend; car_port_shadows_redrawn() counts the ones drawn again so (development: the statistics line
 * "shadows drawn again: N" and the shadow quality tests). Not in the original. */
void car_shadows_port_redraw(CarShadow* shadows, s8 count);
u32 car_port_shadows_redrawn(void);
void car_shadows_free(CarShadow* shadows, s8 count);
void car_shadow_bind(CarShadow* shadow, struct Car* car, struct SelMachineModel* model);
/* "CarShadowPreRend" event (arg: the CarShadow): renders the shadow texture. */
void car_shadow_prerender(void* arg);
/* "CarShadowCalc" event (arg: the CarShadow): visibility, alpha and quad matrix of the frame. */
void car_shadow_calc(void* arg);
void car_shadow_sprite_draw(FontOrderNode* node);
/* Queues the shadow quad of a machine in the 2D ordering table with this colour (car_disp_event). */
void car_shadow_draw(CarShadow* shadow, const GXColor* color);

#endif
