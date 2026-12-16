/* pilotpoint.h - the pilot points module (fze.pilotpoint.rel, source file "pilotpoint.c"): after a race the
 * pilot points won are counted up per category (SMD_PP_RESULT_POINT, "result_point"); once enough points are
 * collected the player picks a custom machine part in the garage (SMD_PP_GARAGE), else the module goes on to
 * the password (SMD_PP_PASSWORD), the memory card (SMD_PP_MACHINE_GET / SMD_PP_MEMCARD) or the game over
 * screen (SMD_PP_GAMEOVER). The scenes are listed in s_scenes (pilotpoint.c).
 * Declares the scene, score and garage records (PilotPoint*) and pilotpoint.c's functions; used by pilotpoint.c and
 * the module table (dol/modules.c); how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_PILOTPOINT_PILOTPOINT_H
#define FZGX_PILOTPOINT_PILOTPOINT_H

#define UNIT_pilotpoint_pilotpoint

#include "game.h"

struct SelCar;

/* Languages of the text tables (g_language): 0 English, 1..4 the European languages, 5 Japanese. */
#define PILOTPOINT_LANG_NUM 6

/* One submode of the module (SMD_PP_PREPARE .. SMD_PP_DEST, s_scenes). */
typedef struct PilotPointScene {
    /* 0x00 */ const char* name;
    /* 0x04 */ void (*init)(void);
    /* 0x08 */ void (*update)(void);
    /* 0x0C */ void (*exit)(void);
} PilotPointScene; /* size = 0x10 */

/* The point categories of the result screen (s_scores, s_score_labels). */
#define PP_SCORE_PLACE 0
#define PP_SCORE_DESTROY 1
#define PP_SCORE_TOTAL_TIME 2
#define PP_SCORE_RANK_IN 3 /* time attack: the rank of the new record in the course ranking */
#define PP_SCORE_SAFE_DRIVING 4
#define PP_SCORE_BOOSTER 5
#define PP_SCORE_MAX_SPEED 6
#define PP_SCORE_CHAMPION 7
#define PP_SCORE_TARGET_TIME 8
#define PP_SCORE_STAFF_GHOST 9 /* time attack: the staff ghost was beaten */
#define PP_SCORE_SPECIAL 10
#define PP_SCORE_TOTAL 11       /* the sum of the rows above, moved into PP_SCORE_CURRENT */
#define PP_SCORE_CURRENT 12     /* "CURRENT PILOT POINTS" */
#define PP_SCORE_UNTIL_PARTS 13 /* "UNTIL GET PARTS": the points still needed for the next parts */
#define PP_SCORE_NUM 14

/* A text of the result screen: the text per language at a position (y 0: the row of the category). */
typedef struct PilotPointLabel {
    /* 0x00 */ const char* const* texts; /* [PILOTPOINT_LANG_NUM] */
    /* 0x04 */ s32 x;                    /* -1: not shown */
    /* 0x08 */ s32 y;                    /* 0: the current row (s_result_row_y); -1: not shown */
    /* 0x0C */ f32 scale_x;
    /* 0x10 */ f32 scale_y;
} PilotPointLabel; /* size = 0x14 */

/* The points of a category (s_scores): `pending` points are moved into `points` by `step` per frame. */
typedef struct PilotPointScore {
    /* 0x00 */ s32 points;  /* the number shown */
    /* 0x04 */ s32 pending; /* points still to be added to `points` (and to the total) */
    /* 0x08 */ s32 step;    /* points added per frame */
    /* 0x0C */ s32 x;       /* position of the number */
    /* 0x10 */ s32 y;       /* 0: the current row (s_result_row_y) */
    /* 0x14 */ f32 scale_x;
    /* 0x18 */ f32 scale_y;
} PilotPointScore; /* size = 0x1C */

/* PilotPointScoreDef.modes: the race kinds a category is shown for (pilotpoint_result_mode_mask). */
#define PP_MODE_AX_RACE 0x1 /* RaceSetup.mode == RACE_SETUP_MODE_AX_RACE */
#define PP_MODE_OTHER 0x2   /* any other race kind */

/* A row of the result screen, in display order (s_score_defs). */
typedef struct PilotPointScoreDef {
    /* 0x00 */ s32 score;        /* PP_SCORE_* */
    /* 0x04 */ s32 hide_if_zero; /* the row is left out while the category has no points */
    /* 0x08 */ u8 modes;         /* PP_MODE_* */
    /* 0x09 */ u8 pad_09[3];
    /* 0x0C */ s32 unused_0C;     /* 25 in the rows of the point categories; not used by the game */
    /* 0x10 */ s32 label_frames;  /* fade-in of the label */
    /* 0x14 */ s32 points_frames; /* fade-in of the number; the points are counted up in points_frames - 1 frames */
    /* 0x18 */ s32 wait_frames;   /* pause before the next row */
} PilotPointScoreDef;             /* size = 0x1C */

/* The texts of the module per language (pilotpoint_get_text(text, language), .data 0x6C8). */
#define PP_TEXT_SELECT 0        /* "You have the required Pilot Points. Please select the parts or the pilot. " */
#define PP_TEXT_EXCHANGE 1      /* "You can exchange your Pilot Points for parts items. ..." */
#define PP_TEXT_PILOT_POINTS 2  /* "PILOT POINTS" */
#define PP_TEXT_BODY_PARTS 3    /* "BODY PARTS" */
#define PP_TEXT_COCKPIT_PARTS 4 /* "COCKPIT PARTS" */
#define PP_TEXT_BOOST_PARTS 5   /* "BOOST PARTS" */
#define PP_TEXT_BODY 6          /* "BODY" */
#define PP_TEXT_COCKPIT 7       /* "COCKPIT" */
#define PP_TEXT_BOOST 8         /* "BOOST" */
#define PP_TEXT_GRIP 9          /* "GRIP" */
#define PP_TEXT_PILOT 10        /* "PILOT" */
#define PP_TEXT_WEIGHT 11       /* "Weight" */
#define PP_TEXT_EXIT 12         /* "EXIT" */
#define PP_TEXT_NUM 13

/* ---- garage ----------------------------------------------------------------------------------------- */

/* PilotPointGarageItem.flags */
#define PP_GARAGE_ITEM_TAKEN 0x01u   /* cannot be picked (its group has a chosen item) */
#define PP_GARAGE_ITEM_GROUPED 0x02u /* belongs to the group of the item before it */
#define PP_GARAGE_ITEM_EXIT 0x04u    /* the EXIT item */
#define PP_GARAGE_ITEM_PART 0x08u    /* a part offered (bodies, then cockpits, then boosters) */
#define PP_GARAGE_ITEM_MACHINE 0x10u /* a machine (pilot) offered */
#define PP_GARAGE_ITEM_LAST 0x20u    /* the last part of its kind */
#define PP_GARAGE_ITEM_CHOSEN 0x40u  /* picked by the player */
/* Items of the garage (PilotPointGarage.items). */
#define PP_GARAGE_ITEM_NUM 8
/* Rows of the garage's part lists: the AX machine's part (row 0) and the parts offered (per kind). */
#define PP_GARAGE_ROW_NUM 3

/* An item of the garage: a part or a machine the player can win. */
typedef struct PilotPointGarageItem {
    /* 0x0 */ s16 id; /* the part / machine; -1: none */
    /* 0x2 */ u8 pad_2[2];
    /* 0x4 */ u32 flags; /* PP_GARAGE_ITEM_* */
} PilotPointGarageItem;  /* size = 0x8 */

/* PilotPointGarage.flags */
#define PP_GARAGE_FLAG_ON_EXIT 0x80000000u        /* the cursor is on EXIT */
#define PP_GARAGE_FLAG_PART_CHOSEN 0x40000000u    /* the last item chosen is a part */
#define PP_GARAGE_FLAG_MACHINE_CHOSEN 0x20000000u /* the last item chosen is a machine */

/* The garage (s_garage). */
typedef struct PilotPointGarage {
    /* 0x00 */ u32 flags;
    /* 0x04 */ s16 cursor;        /* the item under the cursor */
    /* 0x06 */ s16 return_cursor; /* the cursor before it went to EXIT (up goes back to it) */
    /* 0x08 */ PilotPointGarageItem items[PP_GARAGE_ITEM_NUM];
    /* 0x48 */ s32 choice_frame; /* g_frame_counter when an item was chosen */
    /* 0x4C */ s32 state;        /* pilotpoint_garage_set_state (15): frames the frame of the last choice blinks */
} PilotPointGarage;              /* size = 0x50 */

/* The number of items of the garage (s_garage_counts). */
typedef struct PilotPointGarageCounts {
    /* 0x00 */ s16 per_kind;      /* parts offered per kind (body, cockpit, booster) */
    /* 0x02 */ s16 machines;      /* machines offered */
    /* 0x04 */ s16 per_kind_rows; /* per_kind + 1: rows of the part lists (row 0: the AX machine's part) */
    /* 0x06 */ s16 machine_rows;  /* machines + 1 */
    /* 0x08 */ u8 unused_08[0x18]; /* not used by the game */
} PilotPointGarageCounts; /* size = 0x20 */

/* Settings of the garage (s_garage_config). */
typedef struct PilotPointGarageConfig {
    /* 0x00 */ u32 part_mask;    /* the part list of sel_get_part_of_kind_flags / sel_get_random_part (0x80000000) */
    /* 0x04 */ s16 unused_04;    /* 30; not used by the game */
    /* 0x06 */ s16 disp_color;   /* colour of the parts drawn (sel_machine_disp_draw_*): 1 */
    /* 0x08 */ u32 variant_mask; /* SelPartsSpec.variant_mask of the parts loaded */
    /* 0x0C */ u32 unused_0C;    /* 0x00010000; not used by the game */
    /* 0x10 */ u32 rob_mask;   /* third argument of rob_create (the pilot models) */
    /* 0x14 */ u32 color_mask; /* fourth argument of rob_create: 0x80000000 >> the colour variant */
} PilotPointGarageConfig;      /* size = 0x18 */

/* The camera of the garage's previews (s_preview_cam). */
typedef struct PilotPointPreviewCam {
    /* 0x00 */ u8 unused_00[4]; /* not used by the game */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at;
    /* 0x1C */ u8 unused_1C[8]; /* not used by the game */
} PilotPointPreviewCam; /* size = 0x24 */

/* A scissor box (gxutil_set_scissor) in XFB pixels (s_scissor_machine, s_scissor_preview). */
typedef struct PilotPointScissor {
    /* 0x0 */ s16 left;
    /* 0x2 */ s16 top;
    /* 0x4 */ s16 width;
    /* 0x6 */ s16 height;
} PilotPointScissor; /* size = 0x8 */

/* The messages of the memory card screens (s_memcard_texts). */
#define PP_MEMCARD_TEXT_NO_FILE 2      /* "This Memory Card can not be used. There is no F-ZERO GX game data." */
#define PP_MEMCARD_TEXT_BROKEN 3       /* "This Memory Card can not be used. ..." (broken) */
#define PP_MEMCARD_TEXT_ENCODING 4     /* "This Memory Card can not be used. ..." (other character code) */
#define PP_MEMCARD_TEXT_IO_ERROR 5     /* "This Memory Card can not be used. ..." (I/O error) */
#define PP_MEMCARD_TEXT_WRONG_DEVICE 6 /* "This Memory Card can not be used. ..." (not a memory card) */
#define PP_MEMCARD_TEXT_OTHER_CARD 8   /* "Wrong Memory Card. ..." */
#define PP_MEMCARD_TEXT_CANCELED 9     /* "Canceled" */
#define PP_MEMCARD_TEXT_NO_CARD 11     /* "There is no Memory Card. Please insert the original Memory Card ..." */
#define PP_MEMCARD_TEXT_SAVING 12      /* "Now saving." */
#define PP_MEMCARD_TEXT_SAVED 13       /* "Finished saving in the Memory card." */
#define PP_MEMCARD_TEXT_SAVE_FAILED 14 /* "Failed to save in the Memory Card." */
#define PP_MEMCARD_TEXT_NUM 29

/* ---- machine get ------------------------------------------------------------------------------------ */

/* PilotPointReward.type: what a row of the machine get screen (s_rewards) shows. */
#define PP_REWARD_COURSE 0  /* a course (id; name from g_course_names) */
#define PP_REWARD_MACHINE 1 /* a machine (id 31 .. 40) */
#define PP_REWARD_BODY 2    /* a body part made available (id: the part) */
#define PP_REWARD_COCKPIT 3 /* a cockpit part made available */
#define PP_REWARD_BOOSTER 4 /* a booster part made available */
#define PP_REWARD_BGM 5     /* "Special BGM" */
#define PP_REWARD_TICKETS 6 /* "F-ZERO Tickets": 20 tickets are added */
#define PP_REWARD_END (-1)
/* Rows of s_rewards. */
#define PP_REWARD_NUM 54

/* A row of the machine get screen. */
typedef struct PilotPointReward {
    /* 0x0 */ s16 type; /* PP_REWARD_* */
    /* 0x2 */ u8 id;
    /* 0x3 */ u8 pad_3;
    /* 0x4 */ u16 bitmap; /* BITMAP_ID of the picture */
} PilotPointReward;       /* size = 0x6 */

/* ---- functions ------------------------------------------------------------------------------------ */

void pilotpoint_prolog(void);
void pilotpoint_epilog(void);
void pilotpoint_run_tasks(void);
void pilotpoint_count_down(void);
void pilotpoint_scene_start(void);
void pilotpoint_prepare_init(void);
void pilotpoint_prepare_update(void);
void pilotpoint_prepare_exit(void);
void pilotpoint_result_init(void);
void pilotpoint_result_update(void);
void pilotpoint_result_exit(void);
void pilotpoint_garage_setup(void);
void pilotpoint_garage_apply_choice(void);
void pilotpoint_garage_load_models(void);
void pilotpoint_garage_set_state(s32 state);
void pilotpoint_garage_get_rows(s16* body, s16* cockpit, s16* booster);
void pilotpoint_garage_get_unchosen_kinds(s16* body, s16* cockpit, s16* booster);
s16 pilotpoint_garage_get_chosen_parts(s16* out);
s16 pilotpoint_garage_get_parts(s16* out);
s16 pilotpoint_garage_get_chosen_machines(s16* out);
s16 pilotpoint_garage_get_machines(s16* out);
struct SelCar* pilotpoint_garage_get_machine_rob(void);
struct SelCar* pilotpoint_garage_get_rob(void);
s32 pilotpoint_garage_input(void);
s32 pilotpoint_garage_draw_part(void* arg);
s32 pilotpoint_garage_draw_machine(void* arg);
s32 pilotpoint_garage_draw_preview(void* arg);
s32 pilotpoint_garage_draw_pilot(void* arg);
void pilotpoint_draw_cursor(s16 x, s16 y, s16 z, s32 wide);
void pilotpoint_garage_draw_texts(s16 x, s16 y);
void pilotpoint_garage_draw_items(s16 x, s16 y);
void pilotpoint_garage_draw_pilot_view(void);
void pilotpoint_garage_draw_stats(s16 x, s16 y);
void pilotpoint_garage_draw(void* arg);
void pilotpoint_garage_init(void);
void pilotpoint_garage_update(void);
void pilotpoint_garage_exit(void);
void pilotpoint_draw_countdown(s16 x, s16 y, s16 frames);
void pilotpoint_machine_get_init(void);
void pilotpoint_machine_get_update(void);
void pilotpoint_machine_get_exit(void);
void pilotpoint_memcard_init(void);
void pilotpoint_memcard_update(void);
void pilotpoint_memcard_exit(void);
void pilotpoint_memcard_draw(void* arg);
void pilotpoint_password_init(void);
void pilotpoint_password_update(void);
void pilotpoint_password_exit(void);
void pilotpoint_password_draw(void);
void pilotpoint_gameover_init(void);
void pilotpoint_gameover_update(void);
void pilotpoint_gameover_exit(void);
void pilotpoint_dest_init(void);
void pilotpoint_dest_update(void);
void pilotpoint_dest_exit(void);
void pilotpoint_result_draw_label(const PilotPointLabel* label, f32 alpha);
void pilotpoint_result_draw_points(PilotPointScore* score, f32 alpha);
void pilotpoint_result_notice_rank_up(s32 frames);

void pilotpoint_result_notice_parts(s32 frames);     /* the notice "You have the required Pilot Points!" */
void pilotpoint_result_notice_title_new(s32 frames); /* the notice "Promoted to Pilot Title!" */
void pilotpoint_result_notice_title_up(s32 frames);  /* the notice "Pilot Title upgraded!" */
void pilotpoint_result_init_empty(void);
u8 pilotpoint_get_player(void); /* the racer index of the player (GameSettings.results) */
const char* pilotpoint_get_text(s16 text, s16 language); /* the text PP_TEXT_* in a language */
void pilotpoint_draw_card_notes(f32 alpha);
u8 pilotpoint_has_password(void); /* 0: the game over screen follows instead of the password */

#endif /* FZGX_PILOTPOINT_PILOTPOINT_H */
