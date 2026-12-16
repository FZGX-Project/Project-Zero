/* face.h - face.c of main.rel: the pilot faces of the race HUD. For the first six placings (one per
 * player with players_only) face.c loads the pilot's face model ("<pilot>_face.gma", model "KAO") and
 * textures ("<pilot>_face.tpl", or a colour variant "<pilot>_face_cv<n>.tpl") into a heap of its own,
 * renders each face every frame into a free corner of the EFB (512, 352, 128 x 128) and copies it into a
 * 64 x 64 RGB5A3 texture per slot (event "FaceDisp"); the race HUD (enemy_ctrl.c) draws those
 * textures. The event "Face" follows the placings: a slot takes a new placing 20 frames after it
 * changed, frees the pilot that dropped out of the first six and loads the one that came in.
 *
 * The code after face.c (main_rel 0xD2FC0-0xD3214, the debug window loader: "fze.window.rel" and its
 * hooks) is kept in face.c too (funcdb unit "face"); it has its own string pool, so it probably was a
 * source file of its own. */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_MAIN_FACE_H
#define FZGX_MAIN_FACE_H

#define UNIT_main_rel_face

#include "game.h"
#include "dol/avload.h"

/* Number of face slots (the first six placings). */
#define FACE_SLOT_NUM 6

/* FaceSlot.flags */
#define FACE_SLOT_FLAG_NO_FACE 0x80000000u  /* the pilot's face files could not be loaded */
#define FACE_SLOT_FLAG_40000000 0x40000000u /* cleared by face_init; nothing in main.rel sets it */

/* FaceSlot.car: no machine */
#define FACE_SLOT_NO_CAR 0xFF

/* One face of the HUD (FaceWork.slots). */
typedef struct FaceSlot {
    /* 0x00 */ u32 flags;   /* FACE_SLOT_FLAG_* */
    /* 0x04 */ u32 car;     /* index of the machine whose pilot is shown (FACE_SLOT_NO_CAR: none) */
    /* 0x08 */ s32 machine; /* sel_machine_get_base of that machine (see face_update) */
    /* 0x0C */ u8 unused_0C[4]; /* not used by the game */
    /* 0x10 */ u32 rank;        /* the placing shown (0: first); FACE_SLOT_NUM or more: the slot is not shown */
    /* 0x14 */ u32 next_rank;   /* the machine's placing now (face_get_rank); rank takes it over once rank_timer
                                   runs out */
    /* 0x18 */ s32 racer;       /* players_only: the player (index of the machine); else game.c 0x3F440 of the
                                   placing (-1: none); the HUD (enemy_ctrl.c 0xC8294) tests it */
    /* 0x1C */ u32 rank_timer;  /* frames left until rank takes next_rank (20 while they are equal) */
    /* 0x20 */ Vec eye;         /* where the camera looks at the face from (face_disp; the origin is the target) */
    /* 0x2C */ Vec eye_work;    /* eye before it is copied (face_slot_update_eye moves it) */
    /* 0x38 */ u32 shake_timer; /* set to 10 while the machine flashes during the race (CAR_FLAG_WALL_HIT |
                                   CAR_FLAG_CAR_HIT): the camera shakes and the face blinks */
    /* 0x3C */ u32 lead_timer;  /* 70 when the machine takes the lead during the race; the face nods meanwhile */
    /* 0x40 */ u8 unused_40[0x20]; /* not used by the game */
    /* 0x60 */ void* tex; /* the 64 x 64 GX_TF_RGB5A3 texture the face is rendered into */
} FaceSlot;               /* size = 0x64 (console) */

/* face.c's state (s_face, which dtk splits into s_face .. lbl_1_bss_7ACE8). */
typedef struct FaceWork {
    /* 0x00 */ FaceSlot* slots; /* FACE_SLOT_NUM slots */
    /* 0x04 */ Gma** gmas;      /* per machine: the pilot's face model (NULL: not loaded) */
    /* 0x08 */ Tpl** tpls;      /* per machine: the pilot's face textures (NULL: not loaded) */
    /* 0x0C */ u8 car_count;    /* car_get_num() at face_init */
    /* 0x0D */ u8 slot_count;   /* slots in use (face_setup) */
    /* 0x0E */ u8 pad_0E[2];
    /* 0x10 */ s32 players_only; /* one face per player (the first four machines, ranked among themselves);
                                    face_init clears it and nothing in main.rel sets it */
} FaceWork;                      /* size = 0x14 */

/* A hook of the debug window module (fze.window.rel). */
typedef void (*DebugWindowFunc)(void);

/* The hooks the debug window module sets (.bss 0x7AD00-0x7AD47: main.rel only reads the four words
 * below; 0x7AD0C-0x7AD23 and 0x7AD28-0x7AD47 are not referenced by main.rel). NULL: not set. The module
 * is not on the disc, so they stay NULL. */
extern DebugWindowFunc g_debug_window_draw_func;      /* called at the end of the frame's 2D drawing */
extern DebugWindowFunc g_debug_window_draw_late_func; /* called right after g_debug_window_draw_func */
extern DebugWindowFunc g_debug_window_frame_func;     /* called at the start of every frame */
extern DebugWindowFunc g_debug_window_mode_func;      /* called when the game mode changes */

void face_heap_create(void);
void face_heap_destroy(void);
void face_init(void);
void face_preload(const s8* color_masks);
void face_setup(void);
void face_exit(void);
void face_update(void* arg);
void face_disp(void* arg);
FaceSlot* face_get_slot(s32 index);
s32 face_is_players_only(void);
u8 face_get_slot_count(void);
FaceSlot* face_find_slot_by_rank(u32 rank);
s32 face_get_heap(void);

void debug_window_init(void);
void debug_window_draw(void);
void debug_window_draw_late(void);
void debug_window_frame_begin(void);
void debug_window_mode_change(void);

#endif
