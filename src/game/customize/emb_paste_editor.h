/* emb_paste_editor.h - emb_paste_editor.c of the garage module (fze.customize.rel): the emblem paste editor
 * (SMD_CUST_PASTE, "Emblem" of a garage slot's menu). It pastes emblems (the 64x64 images of the memory card and the
 * sample emblems) onto the four emblem slots of a garage machine: choose a slot, the part of the machine, the emblem,
 * then place it with the projector camera; the changed machine is saved with the garage data.
 *
 * Source file: the string "emb_paste_editor.c" (the file name of its allocations, .data 0x32DC). Its text runs from
 * 0xC400 to 0x1304B (0x1304C.. is emblem.c; the functions at 0x1307C..0x130C7 funcdb puts here are emblem.c's, see
 * customize/emblem.h), its .data from 0x1A40 to 0x335F, its .rodata (two float pools and two Vec initializers) from
 * 0x288 to 0x4DF and its .bss from 0x7EDC0 to 0xA1767.
 *
 * The editor runs one step at a time (EmbPasteState.step, a single EMB_PASTE_STEP_* bit; the step functions of
 * s_steps are indexed by ppc_cntlzw(step)).
 * Declares emb_paste_editor.c's functions; customize.h includes it, so the module's files see it. The module:
 * customize/customize.h; how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CUSTOMIZE_EMB_PASTE_EDITOR_H
#define FZGX_CUSTOMIZE_EMB_PASTE_EDITOR_H

#define UNIT_customize_emb_paste_editor

#include "game.h"

struct CustomEmblem;    /* main/archive.h */
struct CustomMachine;   /* main/archive.h */
struct EventList;       /* main/_prolog.h */
struct SelMachineModel; /* main/archive.h */

/* ---- functions ---- */

/* The drawing of the editor (emb_paste_disp is its "emblem_paste_disp" event). */
void emb_paste_draw_slots(void);
void emb_paste_draw_parts(s16 language);
void emb_paste_draw_list(void);
void emb_paste_draw_machine(void);
void emb_paste_disp(void* arg);
void emb_paste_draw_apply_panel(void);
void emb_paste_light(void);
/* The number of used emblem slots of `emblems` (CUSTOM_EMBLEM_NUM). */
s16 emb_paste_count_emblems(struct CustomEmblem* emblems);

/* The steps (EMB_PASTE_STEP_*, emb_paste_editor.c). */
void emb_paste_step_load(void);
void emb_paste_step_slot(void);
void emb_paste_step_part(void);
void emb_paste_step_remove(void);
void emb_paste_step_emblem(void);
void emb_paste_step_overwrite(void);
void emb_paste_step_apply(void);
void emb_paste_step_save(void);
void emb_paste_step_exit(void);
void emb_paste_step_view(void);

/* Nonzero when an emblem slot was changed since the last save. */
s32 emb_paste_is_changed(void);
/* Forgets the changes of the emblem slots. */
void emb_paste_clear_changed(void);
/* The other emblem slots (not `slot`) of `backups` (CUSTOM_EMBLEM_NUM): copied from `emblems` when their emblem is
 * on part `part`, cleared otherwise. */
void emb_paste_sync_part_emblems(s16 slot, s16 part, struct CustomEmblem* emblems, struct CustomEmblem* backups);
/* The camera controls of the placement. */
void emb_paste_camera_control(void);

/* Called by the module prolog: the event lists of the module. */
void emb_paste_set_events(struct EventList* events_main, struct EventList* events_disp);
/* Called by the module epilog. */
void emb_paste_clear_events(void);
/* Called when the garage scene ends: the memory card slot of the garage data, the garage slot to edit and the
 * garage machines. */
void emb_paste_set_machine(u8 card_slot, u8 machine, struct CustomMachine* garage);

/* The text of step `step` (one EMB_PASTE_STEP_* bit) in `language`. */
const char* emb_paste_get_step_text(s32 language, u32 step);

/* SMD_CUST_PASTE: the scene (customize.c's scene table). */
void emb_paste_init(void);
void emb_paste_update(void);
void emb_paste_exit(void);

/* The box (s_paste_bounds) an emblem projector on part `part` of `model` stays in. */
void emb_paste_get_bounds(struct SelMachineModel* model, u8 part, Vec* min, Vec* max);

/* The fade (EmbPasteBounds.fade_scale / fade_offset) of an emblem placed on part `part` of machine `id` (with
 * SEL_MACHINE_MODEL_FLAG_PARTS in `model_flags`: on the part with id `id`). */
void emb_paste_get_fade(u32 model_flags, u8 part, u8 id, f32* fade_scale, f32* fade_offset);

#endif
