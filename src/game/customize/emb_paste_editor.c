/* emb_paste_editor.c - the emblem paste editor of the garage module (fze.customize.rel, SMD_CUST_PASTE): pastes
 * emblems onto the emblem slots of a garage machine. See customize/emb_paste_editor.h. */
/* Subsystem document: docs/game/menus.md */
#include "game.h"
#include "customize/emb_paste_editor.h"
#include "customize/customize.h"
#include "customize/toolkit.h"
#include "dol/avdisp_mat.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bg_aur.h"
#include "main/bg_cas.h"
#include "main/bitmap.h"
#include "main/camera.h"
#include "main/car.h"
#include "main/custom_memcard.h"
#include "main/font.h"
#include "main/light.h"
#include "main/load.h"
#include "main/memcard.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* EmbPasteState.step: the step the editor runs (one bit; s_steps[ppc_cntlzw(step)]). */
#define EMB_PASTE_STEP_LOAD 0x80000000u      /* 0: lists the emblems of the memory cards ("Loading Emblem...") */
#define EMB_PASTE_STEP_SLOT 0x40000000u      /* 1: choose an emblem slot of the machine */
#define EMB_PASTE_STEP_REMOVE 0x20000000u    /* 2: "Remove Emblem?" */
#define EMB_PASTE_STEP_PART 0x10000000u      /* 3: choose the part of the machine ("Select Parts.") */
#define EMB_PASTE_STEP_EMBLEM 0x08000000u    /* 4: choose the emblem ("Select an Emblem.") */
#define EMB_PASTE_STEP_OVERWRITE 0x04000000u /* 5: the slot holds an emblem: replace it? */
#define EMB_PASTE_STEP_APPLY 0x02000000u     /* 6: place the emblem with the projector ("Apply Emblem.") */
#define EMB_PASTE_STEP_VIEW 0x01000000u      /* 7: Z: look at the machine (no texts) */
#define EMB_PASTE_STEP_EXIT 0x00800000u      /* 8: the editor ends ("Completing processing...") */
#define EMB_PASTE_STEP_SAVE 0x00400000u      /* 9: save the garage data? ("Confirming save...") */
#define EMB_PASTE_STEP_NUM 10

/* The emblem slots of the machine, as CUSTOM_EMBLEM_NUM. */
#define EMB_PASTE_SLOT_NUM 4

/* The emblem lists (s_paste_lists): the emblems of the memory card in slot A and in slot B, the sample emblems. */
#define EMB_PASTE_LIST_CARD_A 0
#define EMB_PASTE_LIST_CARD_B 1
#define EMB_PASTE_LIST_SAMPLES 2
#define EMB_PASTE_LIST_NUM 3
/* Entries of a memory card list (as MEMCARD_LIST_SIZE) and the fewest a list shows. */
#define EMB_PASTE_CARD_LIST_MAX 128
#define EMB_PASTE_LIST_MIN 9
/* Entries of the sample list: the emblems of ./emblem/sample.bin and the pilot emblems of ./emblem/chara.bin (the
 * size of its pointer array allows 240). */
#define EMB_PASTE_SAMPLE_MAX 238
#define EMB_PASTE_SAMPLE_ARRAY 240
#define EMB_PASTE_SAMPLE_USED_BYTES 0x100

/* The pilots whose emblems end ./emblem/chara.bin (as emblem.c: the last three are unlocked with them). */
#define EMB_PASTE_PILOT_EXTRA_A 21
#define EMB_PASTE_PILOT_EXTRA_B 33

/* The machines with more than one emblem model (CustomMachine.emblem_part_count > 1; FIRE STINGRAY and RAINBOW
 * PHOENIX). */
#define EMB_PASTE_MACHINE_STINGRAY 4
#define EMB_PASTE_MACHINE_PHOENIX 40

/* s_paste_bounds: the machines (0..40; 41, 42: the second and third model of RAINBOW PHOENIX, 43: the second model of
 * FIRE STINGRAY), then the parts of the custom machines (EMB_PASTE_BOUNDS_PARTS + part id). */
#define EMB_PASTE_BOUNDS_MACHINE_NUM 44
#define EMB_PASTE_BOUNDS_STINGRAY_2 43
#define EMB_PASTE_BOUNDS_PARTS EMB_PASTE_BOUNDS_MACHINE_NUM
#define EMB_PASTE_BOUNDS_PART_NUM 75

/* SelCustomView.flags: the view is set up (CUSTOMIZE_VIEW_FLAG_SET_UP of customize.c). */
#define EMB_PASTE_VIEW_FLAG_SET_UP 0x20000000u

/* The music of the editor (the garage music of customize.c). */
#define EMB_PASTE_BGM 8

/* The level of the drawing event. */
#define EMB_PASTE_EVENT_LEVEL 6

/* EmbPasteModels.exit_mode: the question EMB_PASTE_STEP_SAVE asks. */
#define EMB_PASTE_EXIT_SAVE 1        /* Y: "Saving current changes. Is this OK?" (then the slot choice) */
#define EMB_PASTE_EXIT_SAVE_RETURN 2 /* B with changes: save and return to the garage? (NO: EMB_PASTE_EXIT_DISCARD) */
#define EMB_PASTE_EXIT_DISCARD 3     /* return without saving? */
#define EMB_PASTE_EXIT_NO_CHANGES 4  /* B without changes: the editor ends at once */

/* The sound of the cursor and of A / B (sound_se_play). */
#define EMB_PASTE_SE_CURSOR 0xA9010000u
#define EMB_PASTE_SE_OK 0xA9010100u
#define EMB_PASTE_SE_CANCEL 0xA9010200u
#define EMB_PASTE_SE_CHOICE 0xA9011300u /* the YES / NO cursor of the save question */

/* EmbPasteState.frame (the slide-in of the panels, the camera transitions) is kept in this range. */
#define EMB_PASTE_FRAME_MIN (-15)
#define EMB_PASTE_FRAME_MAX 30
/* EmbPasteState.window (the opening of the question window) runs from 0 to this. */
#define EMB_PASTE_WINDOW_MAX 10

/* ---------------------------------------------------------------------------------------------- */
/* Types                                                                                          */
/* ---------------------------------------------------------------------------------------------- */

/* The machine the editor works on and its models (customize .bss 0x7EDC0; dtk splits it into 0x7EDC0 / 0x7EDCC). */
typedef struct EmbPasteModels {
    /* 0x00 */ CustomMachine* garage; /* the garage machines (emb_paste_set_machine) */
    /* 0x04 */ u8 unused_04[4];       /* not used by the game */
    /* 0x08 */ SelMachineDisp* disps;    /* the part models of a machine built from parts (NULL otherwise) */
    /* 0x0C */ SelMachineModel* model;   /* the display model of the machine */
    /* 0x10 */ CarEmblemSet* emblem_set; /* its emblem models (car_emblem_load) */
    /* 0x14 */ u8 save_started;          /* EMB_PASTE_STEP_SAVE: the save of the garage data has been started */
    /* 0x15 */ u8 save_running;          /* ... custom_memcard_main has run */
    /* 0x16 */ u8 exit_mode; /* EMB_PASTE_STEP_SAVE: the question asked (EMB_PASTE_EXIT_*), 0: none (the save) */
    /* 0x17 */ u8 pad_17;
} EmbPasteModels; /* size = 0x18 (console) */

/* The state of the editor (customize .bss 0x7EDD8). */
typedef struct EmbPasteState {
    /* 0x00 */ struct EventList* events_main; /* the module's event lists (emb_paste_set_events) */
    /* 0x04 */ struct EventList* events_disp;
    /* 0x08 */ u8 unused_08[2]; /* not used by the game */
    /* 0x0A */ s16 disp_event; /* "emblem_paste_disp" (-1: none) */
    /* 0x0C */ u32 step;       /* EMB_PASTE_STEP_* */
    /* 0x10 */ u32 prev_step;  /* the step before (EMB_PASTE_STEP_VIEW and EMB_PASTE_STEP_REMOVE return to it) */
    /* 0x14 */ u8 chan;        /* the controller port that controls the editor */
    /* 0x15 */ u8 slot;        /* the emblem slot worked on (0..EMB_PASTE_SLOT_NUM - 1) */
    /* 0x16 */ u8 pad_16[2];
    /* 0x18 */ s32 yes;        /* the YES / NO cursor of the questions (1: YES) */
    /* 0x1C */ s16 part;       /* the part of the machine the emblem goes on */
    /* 0x1E */ u8 list_first;  /* the first entry of the emblem list shown (9 are shown) */
    /* 0x1F */ u8 list_cursor; /* the cursor in the emblem list (0..8, from list_first) */
    /* 0x20 */ u8 arrow_left;  /* the pulse of the scroll arrows (0..10, restarted when the list scrolls) */
    /* 0x21 */ u8 arrow_right;
    /* 0x22 */ s16 window; /* the question window opens with it (0..EMB_PASTE_WINDOW_MAX) */
    /* 0x24 */ s16 frame;  /* the panels slide in with it (EMB_PASTE_FRAME_MIN..EMB_PASTE_FRAME_MAX) */
    /* 0x26 */ S16Vec rot; /* the rotation of the machine (x, y; CustomEmblem.rot) */
    /* 0x2C */ s32 changed[EMB_PASTE_SLOT_NUM]; /* the slot was changed since the last save */
    /* 0x3C */ u8 list;                         /* the emblem list shown (EMB_PASTE_LIST_*) */
    /* 0x3D */ u8 pad_3D[3];
    /* 0x40 */ s32 unk_40;    /* cleared by emb_paste_init, never read */
    /* 0x44 */ s16 archive;   /* the archive slot of the machine's model (car_model_load_from_archive) */
    /* 0x46 */ u8 machine;    /* the garage slot edited */
    /* 0x47 */ u8 card_slot;  /* the memory card slot of the garage data */
    /* 0x48 */ s16 move_hold; /* frames the C stick has moved the projector (it moves faster after 20 / 40) */
    /* 0x4A */ s16 unk_4A;    /* cleared by emb_paste_init, never read */
    /* 0x4C */ s16 turn_hold; /* frames the control stick has turned the machine (faster after 40) */
    /* 0x4E */ s16 tilt_hold; /* frames the control stick has tilted the machine (faster after 40) */
    /* 0x50 */ u8 size_hold;  /* frames X / Y have been held (EMB_PASTE_STEP_APPLY: the size changes faster) */
    /* 0x51 */ u8 zoom_hold;  /* frames the analog L / R have zoomed (not used otherwise) */
    /* 0x52 */ u8 unused_52[0x68 - 0x52]; /* not used by the game */
} EmbPasteState; /* size = 0x68 (console) */

/* An emblem list (s_paste_lists). */
typedef struct EmbPasteList {
    /* 0x0 */ u16 count; /* the entries shown (at least EMB_PASTE_LIST_MIN for the memory cards) */
    /* 0x2 */ u8 pad_2[2];
    /* 0x4 */ u8* used;    /* per entry: an emblem is there */
    /* 0x8 */ u8** images; /* per entry: the emblem image (EMBLEM_IMAGE_BYTES), NULL: none */
} EmbPasteList;            /* size = 0xC (console) */

/* Where an emblem can be placed on a machine or part (s_paste_bounds). */
typedef struct EmbPasteBounds {
    /* 0x00 */ f32 fade_scale;  /* CustomEmblem.fade_scale of an emblem placed there */
    /* 0x04 */ f32 fade_offset; /* CustomEmblem.fade_offset */
    /* 0x08 */ Vec min;         /* the box the projector stays in (emb_paste_camera_control) */
    /* 0x14 */ Vec max;
} EmbPasteBounds; /* size = 0x20 */

/* A step of the editor (s_steps). */
typedef struct EmbPasteStepEntry {
    /* 0x0 */ u32 id;
    /* 0x4 */ const char* name; /* "" */
    /* 0x8 */ void (*func)(void);
} EmbPasteStepEntry; /* size = 0xC (console) */

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x1A40: the submode the editor ends to (-1: not chosen yet; emb_paste_step_exit). */
static s16 s_paste_next_submode = -1;

/* .data 0x1A70 (the table at 0x1AB4) */
static const char* const s_text_save_query[CUSTOMIZE_LANG_NUM] = {
    "Saving current changes.\n Is this OK? ",
    "",
    "",
    "",
    "",
    /* 現[げん]在[ざい]の変[へん]更[こう]をセーブします。\nよろしいですか? */
    ("\x8C\xBB[\x82\xB0\x82\xF1]\x8D\xDD[\x82\xB4\x82\xA2]\x82\xCC\x95\xCF[\x82\xD6\x82\xF1]\x8DX[\x82\xB1\x82\xA4]"
     "\x82\xF0\x83Z\x81[\x83u\x82\xB5\x82\xDC\x82\xB7\x81"
     "B\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0x1B24 (the table at 0x1B9C) */
static const char* const s_text_save_return_query[CUSTOMIZE_LANG_NUM] = {
    "Pasted objects have changed.\n Preparing to save and return to the Garage.\nIs this OK? ",
    "",
    "",
    "",
    "",
    /* 貼[は]り付[つ]けが変[へん]更[こう]されています。\nセーブして前[まえ]の画[が]面[めん]に戻[もど]ります。\n
     * よろしいですか? */
    ("\x93\\[\x82\xCD]\x82\xE8\x95t[\x82\xC2]\x82\xAF\x82\xAA\x95\xCF[\x82\xD6\x82\xF1]\x8DX[\x82\xB1\x82\xA4]\x82\xB3"
     "\x82\xEA\x82\xC4\x82\xA2\x82\xDC\x82\xB7\x81"
     "B\n\x83Z\x81[\x83u\x82\xB5\x82\xC4\x91O[\x82\xDC\x82\xA6]\x82\xCC\x89\xE6[\x82\xAA]\x96\xCA[\x82\xDF\x82\xF1]\x82"
     "\xC9\x96\xDF[\x82\xE0\x82\xC7]\x82\xE8\x82\xDC\x82\xB7\x81"
     "B\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0x1C04 (the table at 0x1C4C) */
static const char* const s_text_discard_query[CUSTOMIZE_LANG_NUM] = {
    "Returning to the previous screen\n without saving current changes.\n Is this OK? ",
    "",
    "",
    "",
    "",
    /* セーブせずに前[まえ]の画[が]面[めん]に戻[もど]ります。\nよろしいですか? */
    ("\x83Z\x81[\x83u\x82\xB9\x82\xB8\x82\xC9\x91O[\x82\xDC\x82\xA6]\x82\xCC\x89\xE6[\x82\xAA]\x96\xCA["
     "\x82\xDF\x82\xF1]"
     "\x82\xC9\x96\xDF[\x82\xE0\x82\xC7]\x82\xE8\x82\xDC\x82\xB7\x81"
     "B\n\x82\xE6\x82\xEB\x82\xB5\x82\xA2\x82\xC5\x82\xB7\x82\xA9?"),
};

/* .data 0x1C70 (the table at 0x1C80): the parts of a machine built from parts. */
static const char* const s_text_body_parts[CUSTOMIZE_LANG_NUM] = {
    "Body Parts",
    "",
    "",
    "",
    "",
    /* ボディパーツ */
    ("\x83{\x83"
     "f\x83"
     "B\x83p\x81[\x83"
     "c"),
};

/* .data 0x1CA8 (the table at 0x1CBC) */
static const char* const s_text_cockpit_parts[CUSTOMIZE_LANG_NUM] = {
    "Cockpit Parts",
    "",
    "",
    "",
    "",
    /* コクビットパーツ (sic) */
    ("\x83R\x83N\x83r\x83"
     "b\x83g\x83p\x81[\x83"
     "c"),
};

/* .data 0x1CE4 (the table at 0x1CF8) */
static const char* const s_text_booster_parts[CUSTOMIZE_LANG_NUM] = {
    "Booster Parts",
    "",
    "",
    "",
    "",
    /* ブースターパーツ */
    ("\x83u\x81[\x83X\x83^\x81[\x83p\x81[\x83"
     "c"),
};

/* .data 0x1D24 (the table at 0x1D44): the models of FIRE STINGRAY. */
static const char* const s_text_stingray_body[CUSTOMIZE_LANG_NUM] = {
    "Fire Stingray Body",
    "",
    "",
    "",
    "",
    /* ファイアスティングレイのボディ */
    ("\x83t\x83@\x83"
     "C\x83"
     "A\x83X\x83"
     "e\x83"
     "B\x83\x93\x83O\x83\x8C\x83"
     "C\x82\xCC\x83{\x83"
     "f\x83"
     "B"),
};

/* .data 0x1D74 (the table at 0x1D94) */
static const char* const s_text_stingray_parts[CUSTOMIZE_LANG_NUM] = {
    "Fire Stingray Parts 1",
    "",
    "",
    "",
    "",
    /* ファイアスティングレイのパーツ */
    ("\x83t\x83@\x83"
     "C\x83"
     "A\x83X\x83"
     "e\x83"
     "B\x83\x93\x83O\x83\x8C\x83"
     "C\x82\xCC\x83p\x81[\x83"
     "c"),
};

/* .data 0x1DC4 (the table at 0x1DE4): the models of RAINBOW PHOENIX. */
static const char* const s_text_phoenix_body[CUSTOMIZE_LANG_NUM] = {
    "Rainbow Phoenix Body",
    "",
    "",
    "",
    "",
    /* レインボーフェニックスのボディ */
    ("\x83\x8C\x83"
     "C\x83\x93\x83{\x81[\x83t\x83"
     "F\x83j\x83"
     "b\x83N\x83X\x82\xCC\x83{\x83"
     "f\x83"
     "B"),
};

/* .data 0x1E14 (the table at 0x1E38) */
static const char* const s_text_phoenix_parts_1[CUSTOMIZE_LANG_NUM] = {
    "Rainbow Phoenix Parts 1",
    "",
    "",
    "",
    "",
    /* レインボーフェニックスのパーツ１ */
    ("\x83\x8C\x83"
     "C\x83\x93\x83{\x81[\x83t\x83"
     "F\x83j\x83"
     "b\x83N\x83X\x82\xCC\x83p\x81[\x83"
     "c\x82P"),
};

/* .data 0x1E68 (the table at 0x1E8C) */
static const char* const s_text_phoenix_parts_2[CUSTOMIZE_LANG_NUM] = {
    "Rainbow Phoenix Parts 2",
    "",
    "",
    "",
    "",
    /* レインボーフェニックスのパーツ２ */
    ("\x83\x8C\x83"
     "C\x83\x93\x83{\x81[\x83t\x83"
     "F\x83j\x83"
     "b\x83N\x83X\x82\xCC\x83p\x81[\x83"
     "c\x82Q"),
};

/* .data 0x1EA4..0x1EEB (the table at 0x1EBC): the answers of the questions ([0] NO, [1] YES). */
static const char* const s_text_no_yes[2][CUSTOMIZE_LANG_NUM] = {
    /* いいえ */
    {"NO", "", "", "", "", "\x82\xA2\x82\xA2\x82\xA6"},
    /* はい */
    {"YES", "", "", "", "", "\x82\xCD\x82\xA2"},
};

/* .data 0x1EEC (machines) and 0x246C (parts): where an emblem can be placed (one array here: emb_paste_init indexes the
 * machine part with a part id, which on the console reads on into the part entries). */
static const EmbPasteBounds s_paste_bounds[EMB_PASTE_BOUNDS_MACHINE_NUM + EMB_PASTE_BOUNDS_PART_NUM] = {
    {0.5f, 0.4f, {-2.5f, -1.0f, -3.0f}, {2.5f, 2.0f, 3.5f}},   /* 0 */
    {0.6f, 0.4f, {-1.6f, -0.8f, -2.7f}, {1.6f, 1.6f, 2.4f}},   /* 1 */
    {0.6f, 0.4f, {-1.8f, -0.8f, -2.7f}, {1.8f, 1.6f, 2.7f}},   /* 2 */
    {0.5f, 0.42f, {-1.8f, -0.8f, -3.0f}, {1.8f, 1.6f, 3.0f}},  /* 3 */
    {0.5f, 0.25f, {-1.8f, -0.8f, -2.6f}, {1.8f, 1.6f, 3.0f}},  /* 4 */
    {0.6f, 0.42f, {-2.5f, -0.8f, -2.6f}, {2.5f, 2.0f, 2.6f}},  /* 5 */
    {0.65f, 0.5f, {-1.8f, -0.8f, -2.6f}, {1.8f, 2.0f, 2.6f}},  /* 6 */
    {0.6f, 0.4f, {-1.8f, -0.8f, -2.6f}, {1.8f, 1.6f, 2.6f}},   /* 7 */
    {0.5f, 0.4f, {-1.8f, -0.8f, -2.6f}, {1.8f, 2.0f, 2.6f}},   /* 8 */
    {0.5f, 0.5f, {-2.0f, -0.8f, -2.8f}, {2.0f, 2.2f, 2.8f}},   /* 9 */
    {0.6f, 0.4f, {-2.0f, -0.8f, -2.8f}, {2.0f, 2.2f, 2.8f}},   /* 10 */
    {0.5f, 0.45f, {-2.0f, -0.8f, -2.2f}, {2.0f, 2.0f, 2.8f}},  /* 11 */
    {0.5f, 0.5f, {-1.8f, -0.8f, -2.8f}, {1.8f, 2.5f, 3.2f}},   /* 12 */
    {0.6f, 0.4f, {-1.8f, -0.8f, -2.8f}, {1.8f, 1.8f, 2.8f}},   /* 13 */
    {0.6f, 0.35f, {-1.8f, -0.8f, -2.8f}, {1.8f, 1.8f, 2.8f}},  /* 14 */
    {0.6f, 0.35f, {-1.8f, -0.8f, -2.8f}, {1.8f, 1.6f, 2.8f}},  /* 15 */
    {0.5f, 0.5f, {-1.8f, -0.8f, -2.7f}, {1.8f, 1.6f, 2.7f}},   /* 16 */
    {0.5f, 0.5f, {-1.8f, -0.8f, -2.7f}, {1.8f, 1.6f, 3.0f}},   /* 17 */
    {0.5f, 0.38f, {-1.8f, -0.8f, -2.7f}, {1.8f, 2.3f, 3.0f}},  /* 18 */
    {0.65f, 0.48f, {-1.8f, -0.8f, -2.7f}, {1.8f, 2.2f, 3.0f}}, /* 19 */
    {0.5f, 0.5f, {-1.8f, -0.8f, -2.7f}, {1.8f, 2.2f, 3.0f}},   /* 20 */
    {0.6f, 0.4f, {-1.8f, -0.8f, -2.7f}, {1.8f, 2.0f, 3.0f}},   /* 21 */
    {0.5f, 0.14f, {-1.8f, -0.8f, -2.7f}, {1.8f, 1.8f, 3.0f}},  /* 22 */
    {0.6f, 0.5f, {-2.0f, -0.8f, -2.7f}, {2.0f, 2.4f, 3.0f}},   /* 23 */
    {0.5f, 0.2f, {-2.0f, -0.8f, -2.7f}, {2.0f, 2.0f, 3.0f}},   /* 24 */
    {0.5f, 0.3f, {-2.0f, -0.8f, -2.7f}, {2.0f, 2.0f, 2.7f}},   /* 25 */
    {0.5f, 0.35f, {-2.0f, -0.8f, -2.7f}, {2.0f, 2.0f, 2.7f}},  /* 26 */
    {0.5f, 0.35f, {-2.0f, -0.8f, -2.7f}, {2.0f, 2.0f, 2.7f}},  /* 27 */
    {0.5f, 0.3f, {-2.0f, -0.8f, -2.7f}, {2.0f, 2.2f, 3.0f}},   /* 28 */
    {0.6f, 0.3f, {-2.3f, -0.8f, -3.3f}, {2.3f, 2.8f, 3.0f}},   /* 29 */
    {0.6f, 0.3f, {-2.3f, -0.8f, -3.0f}, {2.3f, 2.3f, 3.0f}},   /* 30 */
    {0.5f, 0.15f, {-2.3f, -0.8f, -2.5f}, {2.4f, 2.3f, 2.8f}},  /* 31 */
    {0.6f, 0.2f, {-1.9f, -0.8f, -2.5f}, {1.9f, 2.8f, 3.3f}},   /* 32 */
    {0.4f, 0.15f, {-2.5f, -0.8f, -2.9f}, {2.5f, 2.3f, 3.3f}},  /* 33 */
    {0.5f, 0.2f, {-2.5f, -0.8f, -2.9f}, {2.5f, 2.3f, 3.3f}},   /* 34 */
    {0.5f, 0.15f, {-1.6f, -0.8f, -1.8f}, {1.6f, 1.8f, 2.0f}},  /* 35 */
    {0.5f, 0.3f, {-2.0f, -0.8f, -2.5f}, {2.0f, 2.0f, 2.5f}},   /* 36 */
    {0.5f, 0.35f, {-2.0f, -0.8f, -2.3f}, {2.0f, 2.2f, 2.4f}},  /* 37 */
    {0.5f, 0.5f, {-2.0f, -0.8f, -3.0f}, {2.0f, 2.2f, 3.2f}},   /* 38 */
    {0.5f, 0.4f, {-2.0f, -0.8f, -2.9f}, {2.0f, 2.5f, 2.8f}},   /* 39 */
    {0.65f, 0.3f, {-2.5f, -0.8f, -3.0f}, {2.5f, 2.2f, 2.8f}},  /* 40 */
    {0.5f, 0.5f, {-0.8f, -1.0f, -2.0f}, {1.9f, 0.8f, 1.0f}},   /* 41 */
    {0.5f, 0.5f, {-1.9f, -1.0f, -2.0f}, {0.8f, 0.8f, 1.0f}},   /* 42 */
    {0.5f, 0.5f, {-0.5f, -0.8f, -1.8f}, {0.5f, 1.8f, 0.9f}},   /* 43 */
    {0.5f, 0.34f, {-2.3f, -0.7f, -2.0f}, {2.3f, 1.9f, 1.5f}},  /* part 0 */
    {0.5f, 0.4f, {-2.6f, -0.7f, -1.5f}, {2.6f, 1.3f, 2.3f}},   /* part 1 */
    {0.5f, 0.5f, {-2.3f, -1.0f, -2.3f}, {2.3f, 2.0f, 2.3f}},   /* part 2 */
    {0.5f, 0.5f, {-1.4f, -1.0f, -2.3f}, {1.4f, 1.5f, 2.6f}},   /* part 3 */
    {0.5f, 0.3f, {-2.0f, -0.8f, -2.0f}, {2.0f, 1.2f, 2.6f}},   /* part 4 */
    {0.5f, 0.3f, {-2.5f, -0.9f, -2.2f}, {2.5f, 1.8f, 2.0f}},   /* part 5 */
    {0.5f, 0.3f, {-2.1f, -1.1f, -1.4f}, {2.1f, 2.1f, 2.5f}},   /* part 6 */
    {0.45f, 0.5f, {-2.3f, -1.0f, -2.5f}, {2.3f, 2.0f, 2.5f}},  /* part 7 */
    {0.5f, 0.3f, {-2.0f, -0.8f, -2.3f}, {2.0f, 1.5f, 2.7f}},   /* part 8 */
    {0.5f, 0.2f, {-2.8f, -0.5f, -1.8f}, {2.6f, 1.5f, 1.8f}},   /* part 9 */
    {0.5f, 0.1f, {-2.8f, -0.8f, -1.7f}, {2.8f, 1.7f, 2.3f}},   /* part 10 */
    {0.5f, 0.25f, {-2.0f, -0.8f, -2.5f}, {2.0f, 1.5f, 2.5f}},  /* part 11 */
    {0.5f, 0.2f, {-2.0f, -0.8f, -1.8f}, {1.8f, 1.8f, 2.3f}},   /* part 12 */
    {0.5f, 0.25f, {-2.5f, -0.7f, -2.3f}, {2.5f, 2.0f, 2.8f}},  /* part 13 */
    {0.5f, 0.25f, {-2.4f, -0.9f, -2.8f}, {2.4f, 1.6f, 2.8f}},  /* part 14 */
    {0.5f, 0.2f, {-1.5f, -1.2f, -2.4f}, {1.5f, 2.5f, 2.4f}},   /* part 15 */
    {0.5f, 0.2f, {-1.9f, -0.7f, -2.0f}, {1.9f, 2.2f, 4.0f}},   /* part 16 */
    {0.5f, 0.2f, {-2.1f, -0.7f, -2.0f}, {2.1f, 1.8f, 3.0f}},   /* part 17 */
    {0.5f, 0.1f, {-1.7f, -0.5f, -2.4f}, {1.7f, 2.5f, 3.0f}},   /* part 18 */
    {0.5f, 0.36f, {-2.0f, -0.8f, -1.5f}, {2.0f, 1.9f, 2.8f}},  /* part 19 */
    {0.5f, 0.15f, {-2.0f, -0.8f, -2.5f}, {2.0f, 1.9f, 2.2f}},  /* part 20 */
    {0.5f, 0.2f, {-2.4f, -0.9f, -2.4f}, {2.4f, 2.0f, 2.4f}},   /* part 21 */
    {0.5f, 0.2f, {-2.2f, -1.0f, -1.8f}, {2.2f, 2.0f, 2.7f}},   /* part 22 */
    {0.5f, 0.15f, {-3.1f, -0.7f, -2.2f}, {3.1f, 2.0f, 3.9f}},  /* part 23 */
    {0.5f, 0.3f, {-3.1f, -0.6f, -2.0f}, {3.1f, 2.0f, 2.6f}},   /* part 24 */
    {0.5f, 0.4f, {-1.3f, -0.7f, -1.4f}, {1.3f, 1.5f, 1.4f}},   /* part 25 */
    {0.8f, 0.01f, {-1.3f, -0.7f, -1.5f}, {1.3f, 1.3f, 1.5f}},  /* part 26 */
    {0.5f, 0.5f, {-1.4f, -0.9f, -2.0f}, {1.4f, 1.5f, 2.5f}},   /* part 27 */
    {0.5f, 0.2f, {-1.4f, -1.0f, -1.5f}, {1.4f, 1.5f, 1.5f}},   /* part 28 */
    {0.5f, 0.3f, {-1.5f, -0.8f, -1.5f}, {1.5f, 1.6f, 1.5f}},   /* part 29 */
    {0.5f, 0.3f, {-1.3f, -0.4f, -1.5f}, {1.3f, 1.3f, 1.6f}},   /* part 30 */
    {0.5f, 0.3f, {-2.1f, -0.8f, -1.3f}, {2.1f, 1.1f, 1.5f}},   /* part 31 */
    {0.6f, 0.4f, {-1.5f, -1.0f, -1.6f}, {1.5f, 1.5f, 1.6f}},   /* part 32 */
    {0.5f, 0.3f, {-2.7f, -0.9f, -1.8f}, {2.7f, 1.4f, 1.6f}},   /* part 33 */
    {0.5f, 0.2f, {-2.0f, -0.8f, -1.6f}, {2.0f, 1.5f, 1.6f}},   /* part 34 */
    {0.5f, 0.1f, {-2.0f, -0.8f, -1.6f}, {2.0f, 2.0f, 2.2f}},   /* part 35 */
    {0.5f, 0.25f, {-2.4f, -0.8f, -1.6f}, {2.4f, 1.4f, 1.6f}},  /* part 36 */
    {0.5f, 0.45f, {-1.7f, -0.9f, -1.7f}, {1.7f, 1.6f, 3.0f}},  /* part 37 */
    {0.5f, 0.25f, {-1.7f, -0.9f, -1.6f}, {1.6f, 1.4f, 1.6f}},  /* part 38 */
    {0.5f, 0.25f, {-1.4f, -0.8f, -1.6f}, {1.4f, 1.4f, 2.0f}},  /* part 39 */
    {0.5f, 0.2f, {-1.4f, -0.8f, -1.6f}, {1.4f, 1.2f, 1.6f}},   /* part 40 */
    {0.5f, 0.2f, {-1.4f, -0.8f, -1.6f}, {1.4f, 1.2f, 1.6f}},   /* part 41 */
    {0.5f, 0.2f, {-1.9f, -0.8f, -1.6f}, {1.9f, 1.4f, 1.6f}},   /* part 42 */
    {0.5f, 0.3f, {-1.7f, -0.8f, -1.6f}, {1.7f, 1.4f, 1.9f}},   /* part 43 */
    {0.5f, 0.25f, {-1.9f, -0.8f, -1.6f}, {1.9f, 1.6f, 1.6f}},  /* part 44 */
    {0.5f, 0.3f, {-1.4f, -0.8f, -1.6f}, {1.4f, 1.5f, 1.6f}},   /* part 45 */
    {0.5f, 0.2f, {-1.4f, -0.8f, -1.6f}, {1.4f, 2.0f, 1.6f}},   /* part 46 */
    {0.5f, 0.2f, {-1.4f, -0.8f, -1.6f}, {1.4f, 1.7f, 1.6f}},   /* part 47 */
    {0.5f, 0.3f, {-1.6f, -0.8f, -1.6f}, {1.6f, 1.7f, 1.6f}},   /* part 48 */
    {0.5f, 0.34f, {-1.5f, -0.8f, -1.6f}, {1.5f, 1.7f, 1.6f}},  /* part 49 */
    {0.5f, 0.5f, {-1.8f, -0.7f, -1.5f}, {1.8f, 0.8f, 0.9f}},   /* part 50 */
    {0.5f, 0.45f, {-1.3f, -1.0f, -0.8f}, {1.3f, 1.2f, 0.8f}},  /* part 51 */
    {0.5f, 0.45f, {-1.4f, -1.0f, -1.6f}, {1.4f, 1.5f, 0.7f}},  /* part 52 */
    {0.5f, 0.3f, {-1.4f, -1.5f, -1.6f}, {1.4f, 1.5f, 0.6f}},   /* part 53 */
    {0.5f, 0.4f, {-1.2f, -0.9f, -1.5f}, {1.2f, 1.5f, 0.9f}},   /* part 54 */
    {0.5f, 0.3f, {-1.3f, -1.1f, -1.4f}, {1.3f, 1.1f, 0.8f}},   /* part 55 */
    {0.5f, 0.3f, {-1.5f, -0.8f, -1.3f}, {1.5f, 1.1f, 1.5f}},   /* part 56 */
    {0.6f, 0.4f, {-1.4f, -1.3f, -2.4f}, {1.4f, 1.3f, 1.0f}},   /* part 57 */
    {0.5f, 0.2f, {-1.6f, -1.4f, -0.8f}, {1.6f, 1.6f, 1.5f}},   /* part 58 */
    {0.5f, 0.2f, {-1.7f, -1.2f, -1.2f}, {1.7f, 1.2f, 0.8f}},   /* part 59 */
    {0.5f, 0.1f, {-2.1f, -0.8f, -2.0f}, {2.1f, 1.5f, 0.8f}},   /* part 60 */
    {0.5f, 0.25f, {-1.8f, -1.1f, -1.8f}, {1.8f, 1.8f, 0.9f}},  /* part 61 */
    {0.5f, 0.3f, {-1.9f, -1.1f, -1.7f}, {1.9f, 1.1f, 0.8f}},   /* part 62 */
    {0.5f, 0.45f, {-2.2f, -1.3f, -1.8f}, {2.2f, 1.1f, 0.7f}},  /* part 63 */
    {0.5f, 0.2f, {-1.2f, -0.8f, -2.5f}, {1.2f, 1.6f, 0.9f}},   /* part 64 */
    {0.5f, 0.2f, {-2.2f, -1.2f, -2.0f}, {2.2f, 1.0f, 0.8f}},   /* part 65 */
    {0.5f, 0.2f, {-2.2f, -1.2f, -1.6f}, {2.2f, 1.1f, 0.8f}},   /* part 66 */
    {0.5f, 0.3f, {-2.2f, -1.2f, -1.6f}, {2.2f, 1.1f, 0.8f}},   /* part 67 */
    {0.5f, 0.3f, {-1.6f, -1.5f, -2.0f}, {1.6f, 1.1f, 0.8f}},   /* part 68 */
    {0.5f, 0.25f, {-1.6f, -1.1f, -1.9f}, {1.6f, 1.1f, 0.8f}},  /* part 69 */
    {0.5f, 0.3f, {-2.0f, -1.1f, -1.5f}, {2.0f, 1.4f, 0.8f}},   /* part 70 */
    {0.5f, 0.2f, {-1.5f, -1.2f, -1.5f}, {1.5f, 2.1f, 0.8f}},   /* part 71 */
    {0.5f, 0.2f, {-1.6f, -1.4f, -1.5f}, {1.6f, 1.3f, 0.8f}},   /* part 72 */
    {0.5f, 0.15f, {-1.9f, -1.2f, -2.0f}, {1.9f, 1.2f, 1.0f}},  /* part 73 */
    {0.5f, 0.34f, {-1.9f, -1.0f, -1.7f}, {1.9f, 1.0f, 0.7f}},  /* part 74 */
};

/* .data 0x2DCC..0x2F77 (the table at 0x2F78): the text of each step (emb_paste_get_step_text). */
static const char* const s_text_steps[EMB_PASTE_STEP_NUM][CUSTOMIZE_LANG_NUM] = {
    /* エンブレムをロード中です。 */
    {"Loading Emblem...", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x83\x8D\x81[\x83h\x92\x86\x82\xC5\x82\xB7\x81"
     "B"},
    /* エンブレムを登録する場所を選択してください。 */
    {"Select a Place to Register the Emblem. ", "", "", "", "",
     ("\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x93o\x98^"
      "\x82\xB7\x82\xE9\x8F\xEA\x8F\x8A\x82\xF0\x91I\x91\xF0\x82\xB5"
      "\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
      "B")},
    /* エンブレムをはがしますか？ */
    {"Remove Emblem?", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x82\xCD\x82\xAA\x82\xB5\x82\xDC\x82\xB7\x82\xA9\x81H"},
    /* パーツを選択してください。 */
    {"Select Parts. ", "", "", "", "",
     "\x83p\x81[\x83"
     "c\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* エンブレムを選択してください。 */
    {"Select an Emblem. ", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x91I\x91\xF0\x82\xB5\x82\xC4\x82\xAD\x82\xBE\x82\xB3\x82\xA2\x81"
     "B"},
    /* 上書き確認中です。 */
    {"", "", "", "", "",
     "\x8F\xE3\x8F\x91\x82\xAB\x8Am\x94"
     "F\x92\x86\x82\xC5\x82\xB7\x81"
     "B"},
    /* エンブレムを貼り付けます。 */
    {"Apply Emblem. ", "", "", "", "",
     "\x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xF0\x93\\\x82\xE8\x95t\x82\xAF\x82\xDC\x82\xB7\x81"
     "B"},
    {"", "", "", "", "", ""},
    /* 終了処理中です。 */
    {"Completing processing...", "", "", "", "",
     "\x8FI\x97\xB9\x8F\x88\x97\x9D\x92\x86\x82\xC5\x82\xB7\x81"
     "B"},
    /* セーブ確認中です。 */
    {"Confirming save...", "", "", "", "",
     "\x83Z\x81[\x83u\x8Am\x94"
     "F\x92\x86\x82\xC5\x82\xB7\x81"
     "B"},
};

/* The rows of the help line of the placement (s_text_help). */
#define EMB_PASTE_HELP_ROTATE 0
#define EMB_PASTE_HELP_CAMERA 1
#define EMB_PASTE_HELP_ZOOM 2
#define EMB_PASTE_HELP_PREVIEW 3
#define EMB_PASTE_HELP_SIZE 4
#define EMB_PASTE_HELP_PASTE 5
#define EMB_PASTE_HELP_PEEL 6
#define EMB_PASTE_HELP_NUM 7

/* .data 0x3068..0x318B (the table at 0x318C): the help line of the placement (the leading characters are button
 * glyphs of the font). */
static const char* const s_text_help[EMB_PASTE_HELP_NUM][CUSTOMIZE_LANG_NUM] = {
    /* 車[くるま]の回[かい]転[てん] */
    {"\x83\xAD Rotate Machine", "", "", "", "",
     "\x83\xAD \x8E\xD4[\x82\xAD\x82\xE9\x82\xDC]\x82\xCC\x89\xF1[\x82\xA9\x82\xA2]\x93][\x82\xC4\x82\xF1]"},
    /* カメラの移[い]動[どう] */
    {"\x83\xA6 Move Camera", "", "", "", "",
     "\x83\xA6 \x83J\x83\x81\x83\x89\x82\xCC\x88\xDA[\x82\xA2]\x93\xAE[\x82\xC7\x82\xA4]"},
    /* ズーム */
    {"\x83\xA1\x83\xAF Zoom", "", "", "", "", "\x83\xA1\x83\xAF \x83Y\x81[\x83\x80"},
    /* プレビュー */
    {"\x83\xA4 Preview", "", "", "", "", "\x83\xA4 \x83v\x83\x8C\x83r\x83\x85\x81["},
    /* エンブレムの拡[かく]大[だい]・縮[しゅく ]小[ しょう] */
    {"\x83\xB2\x83\xB4 Increase/Reduce Emblem Size", "", "", "", "",
     ("\x83\xB2\x83\xB4 \x83G\x83\x93\x83u\x83\x8C\x83\x80\x82\xCC\x8Ag[\x82\xA9\x82\xAD]\x91\xE5[\x82\xBE\x82\xA2]\x81"
      "E\x8Fk[\x82\xB5\x82\xE3\x82\xAD ]\x8F\xAC[ \x82\xB5\x82\xE5\x82\xA4]")},
    /* 貼[は]る */
    {"\x83\x9F Paste", "", "", "", "", "\x83\x9F \x93\\[\x82\xCD]\x82\xE9"},
    /* はがす */
    {"\x83\x9F Peel off", "", "", "", "", "\x83\x9F \x82\xCD\x82\xAA\x82\xB7"},
};

/* .data 0x3234: the steps (EMB_PASTE_STEP_*, in bit order). */
static const EmbPasteStepEntry s_steps[EMB_PASTE_STEP_NUM] = {
    {0, "", emb_paste_step_load},      {1, "", emb_paste_step_slot},  {2, "", emb_paste_step_remove},
    {3, "", emb_paste_step_part},      {4, "", emb_paste_step_emblem}, {5, "", emb_paste_step_overwrite},
    {6, "", emb_paste_step_apply},     {7, "", emb_paste_step_view},  {8, "", emb_paste_step_exit},
    {9, "", emb_paste_step_save},
};

/* .data 0x32DC: the file name of the allocations. */
static const char s_file_name[] = "emb_paste_editor.c";

/* .data 0x32F0: the listing of the emblems of the memory card in slot A / B (0: start it, 1: wait for it, 2: done). */
static u8 s_paste_card_steps[2] = {0, 0};

/* .data 0x32F4 (the table at 0x3308): the sample emblems, per language. */
static const char* const s_paste_sample_paths[CUSTOMIZE_LANG_NUM] = {
    "./emblem/sample.bin", "./emblem/sample.bin", "./emblem/sample.bin",
    "./emblem/sample.bin", "./emblem/sample.bin", "./emblem/sample.bin",
};

/* .data 0x3320 (the table at 0x3334): the pilot emblems, per language. */
static const char* const s_paste_chara_paths[CUSTOMIZE_LANG_NUM] = {
    "./emblem/chara.bin", "./emblem/chara.bin", "./emblem/chara.bin",
    "./emblem/chara.bin", "./emblem/chara.bin", "./emblem/chara.bin",
};

/* .bss 0x7EDC0 */
static EmbPasteModels s_paste_models;
/* .bss 0x7EDD8 */
static EmbPasteState s_paste;
/* .bss 0x7EE40: the machine being edited (a copy of the garage machine). */
static CustomMachine s_paste_machine;
/* .bss 0x87000: the emblem lists (EMB_PASTE_LIST_*). */
static EmbPasteList s_paste_lists[EMB_PASTE_LIST_NUM];
/* .bss 0x87040: the machine as it was before the slot was changed (its emblems are restored from it). */
static CustomMachine s_paste_backup;
/* .bss 0x8F200: the emblem projections of the machine. */
static SelCustomView s_paste_view;
/* .bss 0x9F640: the camera of the scene. */
static CameraState s_paste_camera;
/* .bss 0x9F664: memcard_lists_init has been called (emb_paste_step_load). */
static u8 s_paste_lists_ready;
/* .bss 0x9F665: memcard_lists_free has been called (emb_paste_step_load). */
static u8 s_paste_lists_freed;
/* .bss 0x9F668: a fade (0..1) restarted when the slot cursor moves. */
static f32 s_paste_slot_fade;
/* .bss 0x9F66C: s_paste_camera while EMB_PASTE_STEP_VIEW runs. */
static CameraState s_paste_camera_saved;
/* .bss 0x9F690: the projector of the emblem (eye, at: CustomEmblem.eye / at). */
static CameraState s_paste_projector;
/* .bss 0x9F6B4: the YES / NO cursor of the save question (customize_paste_draw_yes_no). */
static u8 s_paste_save_choice;
/* .bss 0x9F6C4: the step after the save of the garage data (EMB_PASTE_STEP_SLOT or EMB_PASTE_STEP_EXIT). */
static u32 s_paste_after_save;
/* (.bss 0x9F6C8 and 0x9F6D4 are two Vecs the scene exit sets and nothing reads; emb_paste_exit leaves them out.) */
/* .bss 0x9F6B8: back from EMB_PASTE_STEP_VIEW to EMB_PASTE_STEP_APPLY: how far the projector has glided back (0..1). */
static f32 s_paste_view_return;
/* .bss 0x9F6BC: EmbPasteState.rot while EMB_PASTE_STEP_VIEW runs. */
static S16Vec s_paste_rot_saved;

/* ---------------------------------------------------------------------------------------------- */
/* Drawing                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* min(max(v, lo), hi) as the editor computes it. */
#define EMB_PASTE_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

/* FontSprite.flags anchors. */
#define EMB_PASTE_SPRITE_TOP_LEFT (1u | (1u << SPRITE_FLAG_ALIGN_Y_SHIFT))
#define EMB_PASTE_SPRITE_CENTERED (2u | (2u << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* The x offset of the panels: they slide in from the left over frames 5..15. */
#define EMB_PASTE_SLIDE(scale, offset) ((s16)((scale) * (f32)EMB_PASTE_CLAMP(s_paste.frame - 5, 0, 10) - (offset)))

/* The emblem slots panel (top left): the four slots with their emblems and the cursor on EmbPasteState.slot (half
 * transparent outside the slot choice). The panel slides in, then the emblems grow and spin in (frames 15..25). */
/* @orig customize 0x0000C400 */
void emb_paste_draw_slots(void) {
    FontSprite sprite;
    CustomEmblem* emblem;
    s32 left;
    s32 right;
    s16 x;
    s16 grow;
    s16 cursor_left;
    s16 cursor_right;
    f32 scale;
    f32 scale_y;
    u8 i;

    if (prog_is_wide_screen()) {
        x = EMB_PASTE_SLIDE(50.0f, 500.0f);
        grow = (s16)EMB_PASTE_CLAMP(s_paste.frame - 15, 0, 10);
    } else {
        x = EMB_PASTE_SLIDE(31.2f, 312.0f);
        grow = (s16)EMB_PASTE_CLAMP(s_paste.frame - 15, 0, 10);
    }

    /* the frame: two mirrored halves, top, middle (stretched) and bottom */
    left = x + 169;
    if (left >= 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x24);
        sprite.x = (f32)(x + 25);
        sprite.y = 68.0f;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x24), 0, 0, 144, 28);
        sprite_put(&sprite);
    }
    right = x + 313;
    if (right >= 0) {
        sprite = g_font_sprite_default;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x24);
        sprite.x = (f32)left;
        sprite.y = 68.0f;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_U;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x24), 0, 0, 144, 28);
        sprite_put(&sprite);
    }
    if (left >= 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x24);
        sprite.x = (f32)(x + 25);
        sprite.y = 96.0f;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x24), 0, 29, 144, 2);
        sprite.scale_y = 1.36f;
        sprite_put(&sprite);
    }
    if (right >= 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x24);
        sprite.x = (f32)left;
        sprite.y = 96.0f;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_U;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x24), 0, 29, 144, 2);
        sprite.scale_y = 1.36f;
        sprite_put(&sprite);
    }
    if (left >= 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x24);
        sprite.x = (f32)(x + 25);
        sprite.y = 161.0f;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x24), 0, 32, 144, 12);
        sprite_put(&sprite);
    }
    if (right >= 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x24);
        sprite.x = (f32)left;
        sprite.y = 161.0f;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_U;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x24), 0, 32, 144, 12);
        sprite_put(&sprite);
    }

    /* the slots: the emblem (or the empty slot image) */
    scale = 1.015625f * (f32)grow;
    scale_y = scale / 10.0f;
    for (i = 0; i < EMB_PASTE_SLOT_NUM; i++) {
        sprite = g_font_sprite_default;
        if (prog_is_wide_screen() && i == 0) {
            sprite.x = (f32)(i * 69 + 65);
        } else {
            sprite.x = (f32)(i * 69 + 66);
        }
        sprite.y = 129.0f;
        sprite.z = 15.0f;
        sprite.flags = EMB_PASTE_SPRITE_CENTERED;
        if (prog_is_wide_screen()) {
            sprite.scale_x = (f32)grow / 10.0f; /* (the same for every slot) */
        } else {
            sprite.scale_x = scale / 10.0f;
        }
        sprite.scale_y = scale_y;
        sprite.rot_z = (s16)(s32)((f32)(grow * 0xFFFF) / 10.0f); /* (up to 0xFFFF: through s32 as fctiwz + sth) */
        if (sprite.scale_x != 0.0f && scale_y != 0.0f) {
            emblem = &s_paste_machine.emblems[i];
            if (emblem->flags & CUSTOM_EMBLEM_FLAG_USED) {
                sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_IMAGE_SIZE, EMBLEM_IMAGE_SIZE, emblem->image);
            } else {
                sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x16);
                sprite.scale_x = sprite.scale_y = (f32)grow / 10.0f;
                sprite_put(&sprite);
            }
        }
    }

    /* the cursor: four mirrored corners */
    cursor_left = (s16)(s_paste.slot * 69 + 21);
    cursor_right = (s16)(s_paste.slot * 69 + 77);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0B);
    left = cursor_left + x;
    if (left + bitmap_get_width(BITMAP_ID(BITMAP_CTGR_GAR, 0x0B)) >= 0) {
        sprite.y = 86.0f;
        sprite.z = 10.0f;
        sprite.x = (f32)left;
        if (!(s_paste.step & EMB_PASTE_STEP_SLOT)) {
            sprite.alpha = 0.5f;
        }
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
    }
    right = cursor_right + x;
    if (right + bitmap_get_width(BITMAP_ID(BITMAP_CTGR_GAR, 0x0B)) >= 0) {
        sprite.y = 86.0f;
        sprite.z = 10.0f;
        sprite.x = (f32)right;
        if (!(s_paste.step & EMB_PASTE_STEP_SLOT)) {
            sprite.alpha = 0.5f;
        }
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
    }
    if (left + bitmap_get_width(BITMAP_ID(BITMAP_CTGR_GAR, 0x0B)) >= 0) {
        sprite.y = 139.0f;
        sprite.z = 10.0f;
        sprite.x = (f32)left;
        if (!(s_paste.step & EMB_PASTE_STEP_SLOT)) {
            sprite.alpha = 0.5f;
        }
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_V;
        sprite_put(&sprite);
    }
    if (right + bitmap_get_width(BITMAP_ID(BITMAP_CTGR_GAR, 0x0B)) >= 0) {
        sprite.y = 139.0f;
        sprite.z = 10.0f;
        sprite.x = (f32)right;
        if (!(s_paste.step & EMB_PASTE_STEP_SLOT)) {
            sprite.alpha = 0.5f;
        }
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
    }

    /* the title */
    left = x + 38;
    if (left + bitmap_get_width(BITMAP_ID(BITMAP_CTGR_GAR, 0x14)) >= 0) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x14);
        sprite.x = (f32)left;
        sprite.y = 75.0f;
        sprite.z = 10.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
    }
}

/* The parts panel (left, under the slots panel): for a machine built from parts its three parts and their names, for
 * FIRE STINGRAY and RAINBOW PHOENIX their emblem models; the cursor (pulsing while the part is chosen) on
 * EmbPasteState.part. `language` is not used (g_language is read). */
/* @orig customize 0x0000CE94 */
void emb_paste_draw_parts(s16 language) {
    FontSprite sprite;
    char name[0x100];
    GXColor yellow = {0xFF, 0xFF, 0x00, 0x00};
    GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    s32 text_x;
    s32 frame_x;
    s16 x;
    s16 dy;

    (void)language;
    if (prog_is_wide_screen()) {
        x = EMB_PASTE_SLIDE(50.0f, 500.0f);
    } else {
        x = EMB_PASTE_SLIDE(31.2f, 312.0f);
    }

    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x18);
    sprite.x = (f32)(x + 38);
    sprite.y = 185.0f;
    sprite.z = 15.0f;
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = 0x0C;
    sprite.x = (f32)(x + 30);
    sprite.y = 180.0f;
    sprite.z = 20.0f;
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite_put_frame_ex(&sprite, 276.0f, 116.0f, 7.0f, 7.0f, 7.0f, 7.0f);

    sprite = g_font_sprite_default;
    frame_x = x + 32;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x21);
    sprite.x = (f32)frame_x;
    sprite.y = 205.0f;
    sprite.z = 15.0f;
    sprite_set_sub_image(&sprite, 0x0C, 7, 22, 2, 2);
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite.scale_x = 11.4f;
    sprite_put(&sprite);

    /* the cursor on the part */
    if (s_paste_models.garage[s_paste.machine].emblem_part_count > 1 &&
        ((s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) ||
         (s_paste.step & (EMB_PASTE_STEP_PART | EMB_PASTE_STEP_EMBLEM)))) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1E);
        sprite.x = (f32)frame_x;
        sprite.y = (f32)(s_paste.part * 25 + 214);
        sprite.z = 15.0f;
        sprite.alpha = 0.5f;
        if (s_paste.step & EMB_PASTE_STEP_PART) {
            sprite.color.r =
                (u8)(40.0f + 40.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
            sprite.color.g =
                (u8)(80.0f + 80.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
            sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
            sprite.color.b =
                (u8)(80.0f + 80.0f * mathutil_sin((s16)(s32)(65536.0f * (f32)((u32)g_frame_counter % 60) / 60.0f)));
        } else {
            sprite.color.r = 0x50;
            sprite.color.g = 0xA0;
            sprite.color.b = 0xA0;
            sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        }
        sprite_put_frame(&sprite, 274.0f, 20.0f, 0.0f, 0.0f);
    }

    /* the texts */
    font_print_reset();
    font_print_set_color(yellow);
    font_print_set_align(0);
    font_print_set_z(10.0f);
    if (s_paste_models.garage[s_paste.machine].id >= SEL_MACHINE_NUM) {
        /* built from parts: the kinds and the names of its parts */
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            dy = -2;
            font_print_set_space_scale(0.5f);
            font_print_add_flags(0x80000000);
            font_print_set_scale(0.5833333f, 0.5833333f);
        } else {
            dy = 0;
            font_print_set_scale(0.5f, 0.5f);
        }
        text_x = x + 40;
        font_print_set_pos((f32)text_x, (f32)(dy + 219));
        font_printf("%s\n", s_text_body_parts[g_language]);
        font_print_set_pos((f32)text_x, (f32)(dy + 244));
        font_printf("%s\n", s_text_cockpit_parts[g_language]);
        font_print_set_pos((f32)text_x, (f32)(dy + 269));
        font_printf("%s\n", s_text_booster_parts[g_language]);
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            font_print_set_scale(0.5416667f, 0.5416667f);
        } else {
            font_print_set_scale(0.4583333f, 0.4583333f);
        }
        sel_get_part_name_first(s_paste_machine.parts[0].part_id, name, (s16)g_language);
        text_x = x + 158;
        font_print_set_pos((f32)text_x, (f32)(dy + 220));
        font_printf("%s\n", name);
        font_print_set_pos((f32)text_x, (f32)(dy + 245));
        sel_get_part_name_first(s_paste_machine.parts[1].part_id, name, (s16)g_language);
        font_printf("%s\n", name);
        font_print_set_pos((f32)text_x, (f32)(dy + 270));
        sel_get_part_name_first(s_paste_machine.parts[2].part_id, name, (s16)g_language);
        font_printf("%s\n", name);
    } else {
        if (g_language != CUSTOMIZE_LANG_JAPANESE) {
            dy = -2;
            font_print_set_space_scale(0.5f);
            font_print_add_flags(0x80000000);
            font_print_set_scale(0.5833333f, 0.5833333f);
        } else {
            dy = 0;
            font_print_set_scale(0.5f, 0.5f);
        }
        /* the machines with more than one emblem model */
        if (s_paste_machine.emblem_part_count >= 2) {
            font_print_set_color(yellow);
            if (s_paste_machine.base_machine == EMB_PASTE_MACHINE_STINGRAY) {
                text_x = x + 40;
                font_print_set_pos((f32)text_x, (f32)(dy + 219));
                font_printf("%s\n", s_text_stingray_body[g_language]);
                font_print_set_pos((f32)text_x, (f32)(dy + 244));
                font_printf("%s\n", s_text_stingray_parts[g_language]);
            }
            if (s_paste_machine.base_machine == EMB_PASTE_MACHINE_PHOENIX) {
                text_x = x + 40;
                font_print_set_pos((f32)text_x, (f32)(dy + 219));
                font_printf("%s\n", s_text_phoenix_body[g_language]);
                font_print_set_pos((f32)text_x, (f32)(dy + 244));
                font_printf("%s\n", s_text_phoenix_parts_1[g_language]);
                font_print_set_pos((f32)text_x, (f32)(dy + 269));
                font_printf("%s\n", s_text_phoenix_parts_2[g_language]);
            }
        }
    }
    font_print_set_color(white);
}

/* The emblems shown at a time in the emblem list. */
#define EMB_PASTE_LIST_SHOWN 9

/* The emblem list panel (bottom): the tabs of the lists (the memory card in slot A, in slot B, the samples), the
 * emblems from EmbPasteState.list_first on with the cursor (while the emblem is chosen) and the scroll arrows. The
 * panel slides in from the right (frames 0..15), then the emblems spin in (frames 15..30). */
/* @orig customize 0x0000D9A0 */
void emb_paste_draw_list(void) {
    FontSprite sprite;
    EmbPasteList* list;
    u8* image;
    f32 left_x;
    f32 right_x;
    f32 pulse;
    s16 x;
    s16 grow;
    s16 i;
    u8 col;

    if (prog_is_wide_screen()) {
        x = (s16)(-30.0f + (750.0f - 48.0f * (f32)EMB_PASTE_CLAMP(s_paste.frame, 0, 15)));
        grow = (s16)EMB_PASTE_CLAMP(s_paste.frame - 15, 0, 15);
    } else {
        x = (s16)(660.0f - 44.0f * (f32)EMB_PASTE_CLAMP(s_paste.frame, 0, 15));
        grow = (s16)EMB_PASTE_CLAMP(s_paste.frame - 15, 0, 15);
    }

    /* the frame: two mirrored halves, top, middle (stretched) and bottom */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x25);
    left_x = 24.0f + (f32)x;
    sprite.y = 302.0f;
    sprite.z = 70.0f;
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite.x = left_x;
    sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x25), 0, 0, 296, 28);
    sprite_put(&sprite);
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    right_x = 320.0f + (f32)x;
    sprite.x = right_x;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.y = 330.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x25);
    sprite.z = 70.0f;
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite.x = left_x;
    sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x25), 0, 28, 296, 8);
    sprite.scale_y = 1.27f;
    sprite_put(&sprite);
    sprite.x = right_x;
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.y = 390.0f;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x25);
    sprite.z = 70.0f;
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite.x = left_x;
    sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_GAR, 0x25), 0, 36, 296, 12);
    sprite_put(&sprite);
    sprite.x = right_x;
    sprite.flags |= SPRITE_FLAG_FLIP_U;
    sprite_put(&sprite);

    /* the title */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x15);
    sprite.x = (f32)(x + 38);
    sprite.y = 308.0f;
    sprite.z = 60.0f;
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    /* the tabs of the lists (the one shown opaque) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1C);
    sprite.x = (f32)(x + 405);
    sprite.y = 308.0f;
    sprite.z = 60.0f;
    if (s_paste.list == EMB_PASTE_LIST_CARD_A) {
        sprite.alpha = 1.0f;
    } else {
        sprite.alpha = 0.5f;
    }
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 510);
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1D);
    sprite.y = 308.0f;
    sprite.z = 60.0f;
    if (s_paste.list == EMB_PASTE_LIST_CARD_B) {
        sprite.alpha = 1.0f;
    } else {
        sprite.alpha = 0.5f;
    }
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.x = (f32)(x + 300);
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1B);
    sprite.y = 308.0f;
    sprite.z = 60.0f;
    if (s_paste.list == EMB_PASTE_LIST_SAMPLES) {
        sprite.alpha = 1.0f;
    } else {
        sprite.alpha = 0.5f;
    }
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite_put(&sprite);

    /* the cursor: four mirrored corners */
    if (s_paste.step & EMB_PASTE_STEP_EMBLEM) {
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0B);
        sprite.y = 320.0f;
        sprite.z = 60.0f;
        sprite.x = (f32)(s_paste.list_cursor * 62 + x + 31);
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite.x = (f32)(s_paste.list_cursor * 62 + x + 80);
        sprite_put(&sprite);
        sprite.y = 368.0f;
        sprite.z = 60.0f;
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT | SPRITE_FLAG_FLIP_V;
        sprite.x = (f32)(s_paste.list_cursor * 62 + x + 31);
        sprite_put(&sprite);
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite.x = (f32)(s_paste.list_cursor * 62 + x + 80);
        sprite_put(&sprite);
    }

    /* the scroll arrows (they pulse once when the list scrolls) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x01);
    sprite.x = (f32)(x + 30);
    sprite.y = 360.0f;
    sprite.z = 30.0f;
    sprite.flags = EMB_PASTE_SPRITE_CENTERED;
    if (s_paste.list_first != 0) {
        pulse = 0.4f * mathutil_sin((s16)(s32)(32768.0f * ((f32)s_paste.arrow_left / 10.0f)));
        sprite.scale_x = sprite.scale_y = 1.0f + pulse;
        sprite.alpha = 1.0f - pulse;
        sprite_put(&sprite);
        if (s_paste.arrow_left < 10) {
            s_paste.arrow_left++;
        }
    }
    if (s_paste.list_first + EMB_PASTE_LIST_SHOWN < s_paste_lists[s_paste.list].count) {
        pulse = 0.4f * mathutil_sin((s16)(s32)(32768.0f * ((f32)s_paste.arrow_right / 10.0f)));
        sprite.scale_x = sprite.scale_y = 1.0f + pulse;
        sprite.alpha = 1.0f - pulse;
        sprite.x = (f32)(x + 610);
        sprite.flags |= SPRITE_FLAG_FLIP_U;
        sprite_put(&sprite);
        if (s_paste.arrow_right < 10) {
            s_paste.arrow_right++;
        }
    }

    /* the emblems shown (an empty cell where the list has none) */
    for (i = s_paste.list_first; i < s_paste.list_first + EMB_PASTE_LIST_SHOWN; i++) {
        sprite = g_font_sprite_default;
        col = (u8)(i - s_paste.list_first);
        sprite.y = 360.0f;
        sprite.z = 30.0f;
        sprite.flags = EMB_PASTE_SPRITE_CENTERED;
        sprite.x = (f32)(col * 62 + x + 72);
        if (prog_is_wide_screen()) {
            sprite.scale_x = 0.90625f * (f32)EMB_PASTE_CLAMP(grow - col, 0, 15) / (f32)EMB_PASTE_CLAMP(15 - col, 0, 15);
        } else {
            sprite.scale_x =
                0.921875f * (f32)EMB_PASTE_CLAMP(grow - col, 0, 15) / (f32)EMB_PASTE_CLAMP(15 - col, 0, 15);
        }
        list = &s_paste_lists[s_paste.list];
        sprite.rot_z = (s16)(s32)((f32)((grow - col) * 0xFFFF) / (f32)(15 - col));
        sprite.scale_y = 0.9375f * (f32)EMB_PASTE_CLAMP(grow - col, 0, 15) / (f32)EMB_PASTE_CLAMP(15 - col, 0, 15);
        if (list->images == NULL || (image = list->images[i]) == NULL || !list->used[i]) {
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x17);
            sprite_put(&sprite);
        } else {
            sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_IMAGE_SIZE, EMBLEM_IMAGE_SIZE, image);
        }
    }
}

/* Draws the machine: its display model (with the body drawn again when it carries emblems and the emblem goes on the
 * body), or the part models of a machine built from parts. */
/* @orig customize 0x0000E5D4 */
void emb_paste_draw_machine(void) {
    SelMachineModel model; /* 32-byte aligned on the console; set up but not used */

    if (s_paste_models.garage[s_paste.machine].id < SEL_MACHINE_NUM) {
        car_model_draw(s_paste_models.model, 0, s_paste_models.model, 0, 1, 1.0f);
        if (emb_paste_count_emblems(s_paste_machine.emblems) != 0 && s_paste.part == 0) {
            car_model_draw_body(s_paste_models.model, 0, 1.0f);
        }
    } else {
        mem_set_fast(&model, 0, sizeof(model));
        model.flags |= SEL_MACHINE_MODEL_FLAG_PARTS;
        model.custom = s_paste_models.disps;
        model.emblem_set = s_paste_models.emblem_set;
        model.model_slot = 0;
        machine_color_set_custom(&s_paste_machine);
        sel_machine_disp_draw(s_paste_models.disps, 0, 1.0f);
    }
}

/* "emblem_paste_disp": the drawing of the editor. The machine with its emblems (seen from the projector while the
 * emblem is placed, else turning in front of the camera), the texts of the step, the panels (slots, parts, emblem
 * list, help) and the "Remove Emblem?" window. */
/* @orig customize 0x0000E6F8 */
void emb_paste_disp(void* arg) {
    Mtx44 proj;
    Mtx saved;
    FontSprite sprite;
    CameraState cam;
    Vec zero_pos = {0.0f, 0.0f, 0.0f};
    Vec eye_start;
    Vec eye_end;
    S16Vec param;
    S16Vec rot;
    Vec* cockpit_pos;
    Vec* booster_pos;
    CustomEmblem* backup;
    SelMachineModel* model;
    u32 help;
    f32 width;
    f32 height;
    s16 part;

    (void)arg;
    /* port: the console loads `saved` (uninitialised there) in the last branch below, where it was not set */
    memset(saved, 0, sizeof(saved));
    C_MTXPerspective(proj, 55.0f, prog_get_aspect(), 0.1f, 90000.0f);
    gxutil_set_projection(proj, GX_PERSPECTIVE);
    emb_paste_light();

    /* the projections of the emblems: the emblem of the slot as it was (while it is placed), or as it is */
    if (((s_paste.step & EMB_PASTE_STEP_APPLY) && s_paste.frame <= EMB_PASTE_FRAME_MIN) ||
        ((s_paste.prev_step & EMB_PASTE_STEP_VIEW) && (s_paste.step & EMB_PASTE_STEP_APPLY))) {
        emblem_view_setup(&s_paste_backup, &s_paste_view);
        s_paste_view.draw_part = emblem_draw_part_no_offset;
    } else {
        backup = &s_paste_backup.emblems[s_paste.slot];
        if (0.0f != backup->half_width && 0.0f != backup->half_height) {
            s_paste_machine.emblems[s_paste.slot].half_width = backup->half_width;
            s_paste_machine.emblems[s_paste.slot].half_height = backup->half_height;
        }
        emblem_view_setup(&s_paste_machine, &s_paste_view);
        s_paste_view.draw_part = emblem_draw_part;
    }

    sel_disp_bg(0);
    if (!(s_paste.step & EMB_PASTE_STEP_VIEW)) {
        sel_disp_frame();
        if (s_paste.step & EMB_PASTE_STEP_SLOT) {
            help = 0x28000000;
            if (emb_paste_is_changed()) {
                help |= 0x00100000;
            }
            if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
                help |= 0x00020000;
            }
            sel_disp_help(help);
        } else if (s_paste.step & EMB_PASTE_STEP_APPLY) {
            sel_disp_help(0x20000000);
        } else if (s_paste.step & EMB_PASTE_STEP_EMBLEM) {
            sel_disp_help(0x28040000);
        } else {
            sel_disp_help(0x28000000);
        }
        sel_disp_title_bar_full(emb_paste_get_step_text(g_language, s_paste.step));
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x0C);
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite.x = 95.0f;
        sprite.y = 17.0f;
        sprite.z = 10.0f;
        sprite_put(&sprite);
    }

    /* the machine */
    if (s_paste.frame <= EMB_PASTE_FRAME_MIN || (s_paste.step & EMB_PASTE_STEP_VIEW) ||
        (s_paste.step & EMB_PASTE_STEP_APPLY)) {
        param.x = 0;
        param.y = 0;
        param.z = 0;
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            param.y = s_paste_machine.emblems[s_paste.slot].rot_y;
        }
        camera_state_load_view(&s_paste_camera);
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_rotate_x(s_paste.rot.x);
        mathutil_mtxA_rotate_y(s_paste.rot.y);
        gxutil_load_mtxa();
        mathutil_mtxA_to_mtx(saved);
        if (s_paste.step & EMB_PASTE_STEP_APPLY) {
            if (s_paste.frame <= EMB_PASTE_FRAME_MIN || (s_paste.prev_step & EMB_PASTE_STEP_VIEW)) {
                /* placing: only the part the emblem goes on, then the projections and the preview of the emblem */
                s_paste_models.model->model_slot = 0;
                model = s_paste_models.model;
                if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
                    cockpit_pos = NULL;
                    booster_pos = NULL;
                    switch (s_paste.part) {
                        case 0:
                            sel_machine_disp_draw_body(model->custom, &cockpit_pos, &booster_pos, 0, 1.0f);
                            break;
                        case 1:
                            sel_machine_disp_draw_cockpit(model->custom, &zero_pos, 0, 1.0f);
                            break;
                        case 2:
                            sel_machine_disp_draw_booster(model->custom, &zero_pos, 0, 1.0f);
                            break;
                    }
                } else {
                    part = s_paste.part;
                    if (part == 0) {
                        car_model_draw_body(model, 0, 1.0f);
                    } else if ((s8)model->machine == EMB_PASTE_MACHINE_STINGRAY) {
                        objput_draw_model_sorted(model->gmas[0].part_models[part]);
                    } else if ((s8)model->machine == EMB_PASTE_MACHINE_PHOENIX) {
                        objput_draw_model_sorted(model->gmas[0].part_models[part + 2]);
                    }
                }
                mathutil_mtxA_from_mtx(saved);
                gxutil_load_mtxa();
                emblem_draw_view(&s_paste_view);
                if (!(s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED)) {
                    /* port: the console leaves cam.flags and cam.fovy uninitialised */
                    memset(&cam, 0, sizeof(cam));
                    cam.eye.x = 0.0f;
                    cam.eye.y = 0.0f;
                    cam.eye.z = 5.0f;
                    cam.at.x = 0.0f;
                    cam.at.y = 0.0f;
                    cam.at.z = 0.0f;
                    cam.roll = 0;
                    camera_state_load_view(&cam);
                    gxutil_load_mtxa();
                    emblem_draw_preview(&s_paste_backup.emblems[s_paste.slot], 5.0f / s_paste_camera.eye.z);
                }
            } else {
                /* the camera flies to the projector */
                rot = param;
                eye_end.x = 0.0f;
                eye_end.y = 2.5f;
                eye_end.z = -15.0f;
                eye_start.x = 0.0f;
                eye_start.y = 5.0f;
                eye_start.z = -15.0f;
                cdisp_paste_view_render(&s_paste_machine, &s_paste_view, &eye_start, &eye_end, &rot, (f32)s_paste.frame,
                                        10.0f);
            }
        } else if (s_paste.frame - 15 >= 0 && !(s_paste.step & EMB_PASTE_STEP_APPLY)) {
            rot = param;
            eye_end.x = 0.0f;
            eye_end.y = 2.5f;
            eye_end.z = -15.0f;
            eye_start.x = 0.0f;
            eye_start.y = 5.0f;
            eye_start.z = -15.0f;
            cdisp_paste_view_render(&s_paste_machine, &s_paste_view, &eye_start, &eye_end, &rot,
                                    (f32)(s_paste.frame - 15), 10.0f);
        } else {
            emb_paste_draw_machine();
            mathutil_mtxA_from_mtx(saved);
            gxutil_load_mtxa();
            emblem_draw_view(&s_paste_view);
        }
    } else {
        param.x = 0;
        param.y = 0;
        param.z = 0;
        mathutil_mtxA_from_mtx(saved);
        gxutil_load_mtxa();
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            param.y = s_paste_machine.emblems[s_paste.slot].rot_y;
        }
        rot = param;
        eye_end.x = 0.0f;
        eye_end.y = 2.5f;
        eye_end.z = -15.0f;
        eye_start.x = 0.0f;
        eye_start.y = 5.0f;
        eye_start.z = -15.0f;
        cdisp_paste_view_render(&s_paste_machine, &s_paste_view, &eye_start, &eye_end, &rot, (f32)s_paste.frame, 10.0f);
    }

    /* the panels */
    if (!(s_paste.step & EMB_PASTE_STEP_LOAD)) {
        emb_paste_draw_slots();
        if (s_paste_models.garage[s_paste.machine].flags & CUSTOM_MACHINE_FLAG_PARTS) {
            emb_paste_draw_parts((s16)g_language);
        } else if (s_paste_models.garage[s_paste.machine].base_machine == EMB_PASTE_MACHINE_STINGRAY ||
                   s_paste_models.garage[s_paste.machine].base_machine == EMB_PASTE_MACHINE_PHOENIX) {
            emb_paste_draw_parts((s16)g_language);
        }
        emb_paste_draw_list();
        emb_paste_draw_apply_panel();

        /* the "Remove Emblem?" window */
        if (s_paste.window > 0) {
            sprite = g_font_sprite_default;
            sprite.id = 0x0C;
            sprite.x = 320.0f;
            sprite.y = 240.0f;
            sprite.z = 5.0f;
            sprite.flags = EMB_PASTE_SPRITE_CENTERED;
            if (s_paste.window < 0) {
                height = 0.0f;
            } else if ((f32)s_paste.window > 10.0f) {
                height = 10.0f;
            } else {
                height = (f32)s_paste.window;
            }
            if (s_paste.window < 0) {
                width = 0.0f;
            } else if ((f32)s_paste.window > 10.0f) {
                width = 10.0f;
            } else {
                width = (f32)s_paste.window;
            }
            sprite_put_frame_tiled(&sprite, 7, 7, (s32)(31.2f * width), (s32)(6.1f * height));
            if (s_paste.window == EMB_PASTE_WINDOW_MAX) {
                font_print_set_scale(0.8f, 0.8f);
                font_print_set_align(9);
                font_print_set_pos(320.0f, 228.0f);
                font_printf("%s\n", emb_paste_get_step_text(g_language, EMB_PASTE_STEP_REMOVE));
                font_print_set_pos(320.0f, 252.0f);
                font_print_set_align(9);
                font_print_set_z(0.1f);
                /* the answer under the cursor in yellow */
                font_printf("%s%s%s    %s%s%s\n", s_paste.yes ? "/bcfff200/" : "/bcffffff/",
                            s_text_no_yes[1][g_language], "/bcffffff/", s_paste.yes ? "/bcffffff/" : "/bcfff200/",
                            s_text_no_yes[0][g_language], "/bcffffff/");
            }
        }
    }
}

/* The panel of the placement (bottom, slides in while the emblem is placed: frames 0..-15): the tab of the list the
 * emblem came from, the emblem being placed and the help line of the controls. */
/* @orig customize 0x0000F044 */
void emb_paste_draw_apply_panel(void) {
    FontSprite sprite;
    s32 emblem_x;
    s16 x;

    /* x: the horizontal offset of the panel, -930 (off screen) at frame 0 and 0 at frame EMB_PASTE_FRAME_MIN. */
    x = (s16) - (EMB_PASTE_CLAMP(s_paste.frame, EMB_PASTE_FRAME_MIN, 0) * 62 + 930);

    /* The frame around the emblem. */
    sprite = g_font_sprite_default;
    emblem_x = x + 82;
    sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x27);
    sprite.y = 354.0f;
    sprite.x = (f32)emblem_x;
    sprite.z = 30.0f;
    sprite.flags = EMB_PASTE_SPRITE_CENTERED;
    sprite_put_frame_tiled(&sprite, 7, 0, 104, 104);

    /* The tab of the list the emblem came from. */
    if (s_paste.list < EMB_PASTE_LIST_NUM) {
        sprite = g_font_sprite_default;
        if (s_paste.list == EMB_PASTE_LIST_CARD_A) {
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1C);
        } else if (s_paste.list == EMB_PASTE_LIST_CARD_B) {
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1D);
        } else if (s_paste.list == EMB_PASTE_LIST_SAMPLES) {
            sprite.id = BITMAP_ID(BITMAP_CTGR_GAR, 0x1B);
        }
        sprite.y = 310.0f;
        sprite.z = 20.0f;
        sprite.x = (f32)(x + 38);
        sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
        sprite_put(&sprite);
    }

    /* The emblem being placed, in the placement and view steps. */
    if (s_paste.step & (EMB_PASTE_STEP_APPLY | EMB_PASTE_STEP_VIEW)) {
        sprite = g_font_sprite_default;
        sprite.y = 360.0f;
        sprite.x = (f32)emblem_x;
        sprite.z = 20.0f;
        sprite.flags = EMB_PASTE_SPRITE_CENTERED;
        sprite.scale_x = 0.90625f;
        sprite.scale_y = 0.9375f;
        sprite_put_pixels(&sprite, GX_TF_RGB5A3, EMBLEM_IMAGE_SIZE, EMBLEM_IMAGE_SIZE,
                          s_paste_backup.emblems[s_paste.slot].image);
    }

    /* the help line */
    sprite = g_font_sprite_default;
    sprite.id = 0x0C;
    sprite.y = 365.0f;
    sprite.x = (f32)(x + 375);
    sprite.z = 30.0f;
    sprite.flags = EMB_PASTE_SPRITE_CENTERED;
    sprite_put_frame_tiled(&sprite, 7, 7, 468, 74);

    sprite = g_font_sprite_default;
    sprite.y = 365.0f;
    sprite.id = 0x0C;
    sprite.z = 20.0f;
    sprite.x = 143.0f + (f32)x;
    sprite_set_sub_image(&sprite, 0x0C, 7, 22, 2, 2);
    sprite.flags = EMB_PASTE_SPRITE_TOP_LEFT;
    sprite.scale_x = 19.2999f;
    sprite_put(&sprite);

    /* Japanese: the proportional font, its own positions and scales. */
    if (g_language == CUSTOMIZE_LANG_JAPANESE) {
        font_set_proportional(1);
        font_print_set_z(0.01f);
        font_print_set_align(8);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.75f, 0.75f);
        font_print_set_pos((f32)(x + 178), 351.0f);
        font_print(s_text_help[EMB_PASTE_HELP_ROTATE][g_language]);
        font_print_set_pos((f32)(x + 312), 351.0f);
        font_print(s_text_help[EMB_PASTE_HELP_CAMERA][g_language]);
        font_print_set_pos((f32)(x + 492), 387.0f);
        font_print(s_text_help[EMB_PASTE_HELP_ZOOM][g_language]);
        font_print_set_pos((f32)(x + 362), 387.0f);
        font_print(s_text_help[EMB_PASTE_HELP_PREVIEW][g_language]);
        font_print_set_pos((f32)(x + 158), 387.0f);
        font_print_set_scale(0.6f, 0.7f);
        font_print(s_text_help[EMB_PASTE_HELP_SIZE][g_language]);
        font_print_set_pos((f32)(x + 481), 351.0f);
        font_print_set_scale(0.75f, 0.75f);
        /* PEEL if the slot holds an emblem (CUSTOM_EMBLEM_FLAG_USED), else PASTE. */
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            font_print(s_text_help[EMB_PASTE_HELP_PEEL][g_language]);
        } else {
            font_print(s_text_help[EMB_PASTE_HELP_PASTE][g_language]);
        }
        font_set_proportional(0);
    } else {
        /* The other languages. */
        font_print_set_z(0.01f);
        font_print_set_align(8);
        font_print_add_flags(0x80000000);
        font_print_set_space_scale(0.5f);
        font_print_set_scale(0.6f, 0.6f);
        font_print_set_pos((f32)(x + 163), 348.0f);
        font_print(s_text_help[EMB_PASTE_HELP_ROTATE][g_language]);
        font_print_set_pos((f32)(x + 340), 348.0f);
        font_print(s_text_help[EMB_PASTE_HELP_CAMERA][g_language]);
        font_print_set_pos((f32)(x + 521), 384.0f);
        font_print(s_text_help[EMB_PASTE_HELP_ZOOM][g_language]);
        font_print_set_pos((f32)(x + 432), 384.0f);
        font_print(s_text_help[EMB_PASTE_HELP_PREVIEW][g_language]);
        font_print_set_pos((f32)(x + 150), 384.0f);
        font_print(s_text_help[EMB_PASTE_HELP_SIZE][g_language]);
        font_print_set_pos((f32)(x + 500), 348.0f);
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            font_print(s_text_help[EMB_PASTE_HELP_PEEL][g_language]);
        } else {
            font_print(s_text_help[EMB_PASTE_HELP_PASTE][g_language]);
        }
    }
}

/* The light of the scene: one white light at (200, 200, 200) transformed by matrix B (the view), ambient 0.6. */
/* @orig customize 0x0000F878 */
void emb_paste_light(void) {
    GXColor white = {0xFF, 0xFF, 0xFF, 0xFF};
    GXLightObj light_obj;
    Vec pos;

    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point_xyz(&pos, 200.0f, 200.0f, 200.0f);
    light_add_spec(&pos);
    GXInitLightPos(&light_obj, pos.x, pos.y, pos.z);
    GXInitLightDir(&light_obj, pos.x, pos.y, pos.z);
    GXInitLightSpot(&light_obj, 0.0f, GX_SP_OFF);
    GXInitLightColor(&light_obj, white);
    GXInitLightDistAttn(&light_obj, 0.0f, 0.0f, GX_DA_OFF);
    light_add_obj(&light_obj, 1);
    light_create_set(1);
    avdisp_set_ambient(0.6f, 0.6f, 0.6f);
}

/* The number of used emblem slots of `emblems` (CUSTOM_EMBLEM_NUM). */
/* @orig customize 0x0000F948 */
s16 emb_paste_count_emblems(CustomEmblem* emblems) {
    s16 count;
    s16 i;

    count = 0;
    for (i = 0; i < CUSTOM_EMBLEM_NUM; i++, emblems++) {
        if (emblems->flags & CUSTOM_EMBLEM_FLAG_USED) {
            count++;
        }
    }
    return count;
}

/* ---------------------------------------------------------------------------------------------- */
/* The steps                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Copies the emblems the listing of the memory card `chan` (MEMMODE_LIST_AND_LOAD) found into `list` (the same code
 * twice in emb_paste_step_load, for slot A and slot B) and counts them in `count`. */
#define EMB_PASTE_COPY_CARD_LIST(chan, list, count)                                                    \
    do {                                                                                               \
        MemcardListItem* item_;                                                                        \
        u8 i_;                                                                                         \
        (count) = 0;                                                                                   \
        for (i_ = 0; i_ < EMB_PASTE_CARD_LIST_MAX; i_++) {                                             \
            item_ = &g_memcard_lists[chan][i_];                                                        \
            if (item_->length == 0 || item_->data == NULL) {                                           \
                (list)->images[i_] = NULL;                                                             \
            } else {                                                                                   \
                (list)->images[i_] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 1563); \
                mem_copy_fast((list)->images[i_], item_->data, EMBLEM_IMAGE_BYTES);                    \
                (list)->used[i_] = 1;                                                                  \
                (count)++;                                                                             \
            }                                                                                          \
        }                                                                                              \
    } while (0)

/* EMB_PASTE_STEP_LOAD: lists the emblem files of the memory cards in slot A and slot B (each list keeps at least
 * EMB_PASTE_LIST_MIN entries), then starts the slot choice. */
/* @orig customize 0x0000F984 */
void emb_paste_step_load(void) {
    u8 step;
    u8 count;

    /* First call: set up the memory card lists, nothing else this frame. */
    if (s_paste_lists_ready == 0) {
        memcard_lists_init();
        s_paste_lists_ready = 1;
        return;
    }
    if (memcard_get_busy() != 0) {
        return;
    }
    /* Slot A: request the list of its emblem files, then copy it. */
    if (s_paste_card_steps[0] < 2) {
        if (memcard_has_card(0)) {
            if (s_paste_card_steps[0] == 0) {
                memcard_list_request(0, 1 << MEMCARD_FILE_EMBLEM);
                step = 1;
                s_paste_card_steps[0] = step;
            } else if (memcard_is_done() && s_paste_card_steps[0] == 1) {
                /* The list keeps EMB_PASTE_LIST_MIN to EMB_PASTE_CARD_LIST_MAX entries. */
                EMB_PASTE_COPY_CARD_LIST(0, &s_paste_lists[EMB_PASTE_LIST_CARD_A], count);
                s_paste_lists[EMB_PASTE_LIST_CARD_A].count =
                    count < EMB_PASTE_LIST_MIN ? EMB_PASTE_LIST_MIN
                                               : (count > EMB_PASTE_CARD_LIST_MAX ? EMB_PASTE_CARD_LIST_MAX : count);
                step = 2;
                s_paste_card_steps[0] = step;
            } else {
                s_paste_lists[EMB_PASTE_LIST_CARD_A].count = EMB_PASTE_LIST_MIN;
                step = 2;
            }
        } else {
            step = 2;
        }
        s_paste_card_steps[0] = step;
    /* Slot B the same way. */
    } else if (s_paste_card_steps[1] < 2) {
        if (memcard_has_card(1)) {
            if (s_paste_card_steps[1] == 0) {
                memcard_list_request(1, 1 << MEMCARD_FILE_EMBLEM);
                step = 1;
                s_paste_card_steps[1] = step;
            } else if (memcard_is_done() && s_paste_card_steps[1] == 1) {
                /* The list keeps EMB_PASTE_LIST_MIN to EMB_PASTE_CARD_LIST_MAX entries. */
                EMB_PASTE_COPY_CARD_LIST(1, &s_paste_lists[EMB_PASTE_LIST_CARD_B], count);
                s_paste_card_steps[1] = 2;
                s_paste_lists[EMB_PASTE_LIST_CARD_B].count =
                    count < EMB_PASTE_LIST_MIN ? EMB_PASTE_LIST_MIN
                                               : (count > EMB_PASTE_CARD_LIST_MAX ? EMB_PASTE_CARD_LIST_MAX : count);
                step = 2;
            } else {
                s_paste_lists[EMB_PASTE_LIST_CARD_B].count = EMB_PASTE_LIST_MIN;
                step = 2;
            }
        } else {
            step = 2;
        }
        s_paste_card_steps[1] = step;
    } else if (s_paste_lists_freed == 0) {
        /* Both slots done: the memory card lists are freed. */
        memcard_lists_free();
        s_paste_lists_freed = 1;
    } else {
        /* Then the slot choice (EMB_PASTE_STEP_SLOT) starts and the emblem is shown. */
        s_paste_card_steps[1] = 0;
        s_paste_card_steps[0] = 0;
        s_paste.step = EMB_PASTE_STEP_SLOT;
        s_paste_lists_ready = 0;
        s_paste_lists_freed = 0;
        emblem_show();
    }
}

/* EMB_PASTE_STEP_SLOT: choose the emblem slot (left / right). A: the emblem of a used slot is placed again
 * (EMB_PASTE_STEP_APPLY, from its projector), an empty slot takes a new emblem (EMB_PASTE_STEP_PART first on the
 * machines with more than one emblem model, else EMB_PASTE_STEP_EMBLEM). Y (with changes) and B end the editor through
 * EMB_PASTE_STEP_SAVE, X asks "Remove Emblem?" and removes the emblem once answered YES, Z looks at the machine
 * (EMB_PASTE_STEP_VIEW). */
/* @orig customize 0x0000FD30 */
void emb_paste_step_slot(void) {
    CustomEmblem* emblem;
    s16 count;
    s16 i;
    u8 old;
    f32 fade;

    s_paste_slot_fade += 0.01f;
    if (g_pad_buttons[s_paste.chan].pressed & PAD_TRIGGER_Z) {
        s_paste.prev_step = s_paste.step;
        s_paste.step = EMB_PASTE_STEP_VIEW;
        s_paste_camera_saved = s_paste_camera;
    }
    if ((g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_LEFT) ||
        (g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_LEFT)) {
        old = s_paste.slot;
        s_paste.slot = (u8)EMB_PASTE_CLAMP(old - 1, 0, EMB_PASTE_SLOT_NUM - 1);
        if (old != s_paste.slot) {
            s_paste_slot_fade = 0.01f;
            sound_se_play(EMB_PASTE_SE_CURSOR);
        }
    }
    if ((g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_RIGHT) ||
        (g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_RIGHT)) {
        old = s_paste.slot;
        s_paste.slot = (u8)EMB_PASTE_CLAMP(old + 1, 0, EMB_PASTE_SLOT_NUM - 1);
        if (old != s_paste.slot) {
            s_paste_slot_fade = 0.05f;
            sound_se_play(EMB_PASTE_SE_CURSOR);
        }
    }
    fade = s_paste_slot_fade;
    if (fade < 0.0f) {
        fade = 0.0f;
    } else if (fade > 1.0f) {
        fade = 1.0f;
    }
    s_paste_slot_fade = fade;

    if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
        s_paste.part = s_paste_machine.emblems[s_paste.slot].part;
    }

    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) {
        sound_se_play(EMB_PASTE_SE_OK);
        mem_set_fast(&s_paste_backup, 0, sizeof(s_paste_backup.emblems)); /* (from the start of the machine) */
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            /* place the emblem of the slot again */
            mem_copy_fast(&s_paste_backup.emblems[s_paste.slot], &s_paste_machine.emblems[s_paste.slot],
                          sizeof(CustomEmblem));
            s_paste.step = EMB_PASTE_STEP_APPLY;
            s_paste.prev_step = 0;
            emb_paste_sync_part_emblems(s_paste.slot, s_paste.part, s_paste_machine.emblems, s_paste_backup.emblems);
            emblem = &s_paste_backup.emblems[s_paste.slot];
            s_paste_projector.eye = emblem->eye;
            s_paste_projector.at = emblem->at;
            s_paste.rot = emblem->rot;
        } else if (s_paste_models.garage[s_paste.machine].emblem_part_count > 1) {
            s_paste.step = EMB_PASTE_STEP_PART;
        } else {
            s_paste.step = EMB_PASTE_STEP_EMBLEM;
            emblem = &s_paste_backup.emblems[s_paste.slot];
            emb_paste_get_fade(0, (u8)s_paste.part, (u8)s_paste_models.model->machine, &emblem->fade_scale,
                       &emblem->fade_offset);
        }
    }

    if ((g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_Y) && emb_paste_is_changed()) {
        sound_se_play(EMB_PASTE_SE_CANCEL);
        s_paste_save_choice = 1;
        s_paste.step = EMB_PASTE_STEP_SAVE;
        s_paste_models.exit_mode = EMB_PASTE_EXIT_SAVE;
    }

    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_B) {
        sound_se_play(EMB_PASTE_SE_CANCEL);
        s_paste_save_choice = 1;
        s_paste.step = EMB_PASTE_STEP_SAVE;
        if (emb_paste_is_changed()) {
            s_paste_models.exit_mode = EMB_PASTE_EXIT_SAVE_RETURN;
        } else {
            s_paste_models.exit_mode = EMB_PASTE_EXIT_NO_CHANGES;
        }
    }

    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_X) {
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            if ((s_paste.prev_step & EMB_PASTE_STEP_REMOVE) && s_paste.yes != 0) {
                /* answered YES: remove the emblem (the count still includes it) */
                count = 0;
                for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
                    if (s_paste_machine.emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) {
                        count++;
                    }
                }
                s_paste_machine.emblem_count = (u8)count;
                sound_se_play(EMB_PASTE_SE_CURSOR);
                mem_set_fast(&s_paste_machine.emblems[s_paste.slot], 0, sizeof(CustomEmblem));
                mem_set_fast(&s_paste_backup.emblems[s_paste.slot], 0, sizeof(CustomEmblem));
                emblem_views_init(&s_paste_view, 1);
                s_paste.changed[s_paste.slot] = 1;
            } else {
                s_paste.prev_step = s_paste.step;
                s_paste.step = EMB_PASTE_STEP_REMOVE;
            }
        }
        s_paste.yes = 0;
    }
}

/* EMB_PASTE_STEP_PART: choose the part of the machine the emblem goes on (up / down, wrapping; machines with more
 * than one emblem model). A: EMB_PASTE_STEP_EMBLEM with the fade of that part, B: back to the slot choice, Z: look at
 * the machine. */
/* @orig customize 0x00010260 */
void emb_paste_step_part(void) {
    CustomEmblem* emblem;
    s16 part;
    s32 last;

    if (g_pad_buttons[s_paste.chan].pressed & PAD_TRIGGER_Z) {
        s_paste.prev_step = s_paste.step;
        s_paste.step = EMB_PASTE_STEP_VIEW;
    }
    if ((g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_UP) ||
        (g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_UP)) {
        s_paste.part =
            (s16)((s_paste.part + s_paste_machine.emblem_part_count - 1) % s_paste_machine.emblem_part_count);
        sound_se_play(EMB_PASTE_SE_CURSOR);
    }
    if ((g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_DOWN) ||
        (g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_DOWN)) {
        s_paste.part = (s16)((s_paste.part + 1) % s_paste_machine.emblem_part_count);
        sound_se_play(EMB_PASTE_SE_CURSOR);
    }
    part = s_paste.part;
    last = s_paste_machine.emblem_part_count - 1;
    if (part > last) {
        part = 0;
    } else if (part < 0) {
        part = (s16)last;
    }
    s_paste.part = part;

    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) {
        sound_se_play(EMB_PASTE_SE_OK);
        s_paste.step = EMB_PASTE_STEP_EMBLEM;
        emblem = &s_paste_backup.emblems[s_paste.slot];
        if (s_paste_models.model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
            /* (5 has no SEL_MACHINE_MODEL_FLAG_PARTS: the part id indexes the machine entries) */
            emb_paste_get_fade(5, (u8)s_paste.part, s_paste_models.garage[s_paste.machine].parts[s_paste.part].part_id,
                       &emblem->fade_scale, &emblem->fade_offset);
        } else {
            emb_paste_get_fade(0, (u8)s_paste.part, s_paste_models.model->machine, &emblem->fade_scale,
                               &emblem->fade_offset);
        }
    }
    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_B) {
        sound_se_play(EMB_PASTE_SE_CANCEL);
        s_paste.step = EMB_PASTE_STEP_SLOT;
    }
}

/* EMB_PASTE_STEP_REMOVE: "Remove Emblem?" (left: YES, right: NO). A on YES removes the emblem of the slot; A on NO
 * and B go back to the slot choice. */
/* @orig customize 0x000104C4 */
void emb_paste_step_remove(void) {
    u16 pressed;

    if ((g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_LEFT) ||
        (g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_LEFT)) {
        if (s_paste.yes == 0) {
            sound_se_play(EMB_PASTE_SE_CURSOR);
        }
        s_paste.yes = 1;
    }
    if ((g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_RIGHT) ||
        (g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_RIGHT)) {
        if (s_paste.yes == 1) {
            sound_se_play(EMB_PASTE_SE_CURSOR);
        }
        s_paste.yes = 0;
    }
    pressed = g_pad_buttons[s_paste.chan].pressed;
    if ((pressed & PAD_BUTTON_B) || ((pressed & PAD_BUTTON_A) && s_paste.yes == 0)) {
        if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) {
            sound_se_play(EMB_PASTE_SE_OK);
        } else {
            sound_se_play(EMB_PASTE_SE_CANCEL);
        }
        s_paste.yes = 0;
        s_paste.step = EMB_PASTE_STEP_SLOT;
    }
    if ((g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) && s_paste.yes != 0) {
        sound_se_play(EMB_PASTE_SE_OK);
        if (s_paste_machine.emblems[s_paste.slot].flags & CUSTOM_EMBLEM_FLAG_USED) {
            s_paste.changed[s_paste.slot] = 1;
        }
        mem_set_fast(&s_paste_machine.emblems[s_paste.slot], 0, sizeof(CustomEmblem));
        mem_set_fast(&s_paste_backup.emblems[s_paste.slot], 0, sizeof(CustomEmblem));
        s_paste.yes = 0;
        s_paste.prev_step = s_paste.step;
        s_paste.step = EMB_PASTE_STEP_SLOT;
    }
}

/* EMB_PASTE_STEP_EMBLEM: choose the emblem in the lists (left / right move the cursor and scroll, the analog L / R
 * switch the list). A on an emblem puts it in the slot (on the part chosen, facing the camera) and starts its
 * placement (EMB_PASTE_STEP_APPLY); B goes back (to the part choice on a machine built from parts); Z looks at the
 * machine. */
/* @orig customize 0x000106FC */
void emb_paste_step_emblem(void) {
    EmbPasteList* list;
    CustomEmblem* emblem;
    s32 first;
    s32 index;

    /* keep the cursor inside the list (after a switch to a shorter list) */
    list = &s_paste_lists[s_paste.list];
    if (s_paste.list_cursor + (s_paste.list_first + 1) > list->count) {
        first = s_paste.list_first - 1;
        if (first < 0) {
            first = 0;
        } else if (first > list->count - 1) {
            first = list->count - 1;
        }
        s_paste.list_first = (u8)first;
    }

    /* Z looks at the machine and remembers the step to go back to. */
    if (g_pad_buttons[s_paste.chan].pressed & PAD_TRIGGER_Z) {
        s_paste.prev_step = s_paste.step;
        s_paste.step = EMB_PASTE_STEP_VIEW;
    }
    /* Left: the cursor one entry left, or at the first shown entry the list scrolls back. */
    if ((g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_LEFT) ||
        (g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_LEFT)) {
        if (s_paste.list_cursor == 0) {
            if (s_paste.list_first != 0) {
                s_paste.arrow_right = 10;
                s_paste.arrow_left = 0;
                s_paste.list_first = s_paste.list_first - 1;
                sound_se_play(EMB_PASTE_SE_CURSOR);
            }
        } else {
            s_paste.list_cursor = s_paste.list_cursor - 1;
            sound_se_play(EMB_PASTE_SE_CURSOR);
        }
    }
    /* Right: the cursor one entry right, or at the last shown entry the list scrolls on (if more entries follow). */
    if ((g_pad_buttons[s_paste.chan].repeat & PAD_BUTTON_RIGHT) ||
        (g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_RIGHT)) {
        if (s_paste.list_cursor > EMB_PASTE_LIST_SHOWN - 2) {
            if (s_paste.list_first + EMB_PASTE_LIST_SHOWN < s_paste_lists[s_paste.list].count) {
                s_paste.arrow_left = 10;
                s_paste.arrow_right = 0;
                s_paste.list_first = s_paste.list_first + 1;
                sound_se_play(EMB_PASTE_SE_CURSOR);
            }
        } else {
            s_paste.list_cursor = s_paste.list_cursor + 1;
            sound_se_play(EMB_PASTE_SE_CURSOR);
        }
    }
    /* Analog L / R switch the emblem list. */
    if (g_pad_buttons[s_paste.chan].stick_repeat & PAD_TRIGGER_L_ANALOG) {
        s_paste.list = (u8)((s_paste.list + 2) % EMB_PASTE_LIST_NUM);
        sound_se_play(EMB_PASTE_SE_CURSOR);
    }
    if (g_pad_buttons[s_paste.chan].stick_repeat & PAD_TRIGGER_R_ANALOG) {
        s_paste.list = (u8)((s_paste.list + 1) % EMB_PASTE_LIST_NUM);
        sound_se_play(EMB_PASTE_SE_CURSOR);
    }

    /* A puts the chosen emblem in the slot and starts the placement (EMB_PASTE_STEP_APPLY). */
    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) {
        list = &s_paste_lists[s_paste.list];
        index = s_paste.list_first + s_paste.list_cursor;
        /* Only a used entry with an image can be taken. */
        if (list->images != NULL && list->images[index] != NULL && list->used[index] != 0) {
            sound_se_play(EMB_PASTE_SE_OK);
            emblem = &s_paste_backup.emblems[s_paste.slot];
            /* The machine's rotation starts at (0x3FFF, 0) and the emblem takes it; the slot is marked used. */
            s_paste.rot.x = 0x3FFF;
            s_paste.rot.y = 0;
            emblem->flags |= CUSTOM_EMBLEM_FLAG_USED;
            emblem->rot = s_paste.rot;
            /* The camera and the projector look from 5 units in front at the origin. */
            s_paste_camera.eye.x = 0.0f;
            emblem->half_height = 0.35f;
            s_paste_camera.eye.y = 0.0f;
            emblem->half_width = 0.35f;
            s_paste_camera.eye.z = 5.0f;
            emblem->eye = s_paste_camera.eye;
            s_paste_camera.at.x = 0.0f;
            s_paste_camera.at.y = 0.0f;
            s_paste_camera.at.z = 0.0f;
            emblem->at = s_paste_camera.at;
            s_paste.prev_step = 0;
            s_paste.step = EMB_PASTE_STEP_APPLY;
            s_paste_projector.eye.x = 0.0f;
            s_paste_projector.eye.y = 0.0f;
            s_paste_projector.eye.z = 5.0f;
            s_paste_projector.at.x = 0.0f;
            s_paste_projector.at.y = 0.0f;
            s_paste_projector.at.z = 0.0f;
            /* The emblem takes the chosen image on the chosen part; the other slots of the backup keep only the
             * emblems on that part. */
            emblem->part = s_paste.part;
            mem_copy_fast(emblem->image, list->images[s_paste.list_first + s_paste.list_cursor], EMBLEM_IMAGE_BYTES);
            emb_paste_sync_part_emblems(s_paste.slot, s_paste.part, s_paste_machine.emblems, s_paste_backup.emblems);
        }
    }
    /* B goes back: to the part choice on a machine built from parts, else to the slot choice. */
    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_B) {
        sound_se_play(EMB_PASTE_SE_CANCEL);
        if (s_paste_machine.flags & CUSTOM_MACHINE_FLAG_PARTS) {
            s_paste.step = EMB_PASTE_STEP_PART;
        } else {
            s_paste.step = EMB_PASTE_STEP_SLOT;
        }
    }
}

/* EMB_PASTE_STEP_OVERWRITE (the step is never entered): left / right move the YES / NO cursor; A on NO and B forget
 * the change of the slot; nothing leaves the step. */
/* @orig customize 0x00010B68 */
void emb_paste_step_overwrite(void) {
    u16 pressed;

    if (g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_LEFT) {
        s_paste.yes = 1;
        sound_se_play(EMB_PASTE_SE_CURSOR);
    }
    if (g_pad_buttons[s_paste.chan].stick_repeat & PAD_STICK_RIGHT) {
        s_paste.yes = 0;
        sound_se_play(EMB_PASTE_SE_CURSOR);
    }
    pressed = g_pad_buttons[s_paste.chan].pressed;
    if ((pressed & PAD_BUTTON_B) || ((pressed & PAD_BUTTON_A) && s_paste.yes == 0)) {
        if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) {
            sound_se_play(EMB_PASTE_SE_OK);
        } else {
            sound_se_play(EMB_PASTE_SE_CANCEL);
        }
        s_paste.changed[s_paste.slot] = 0;
    } else if ((g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) && s_paste.yes != 0) {
        sound_se_play(EMB_PASTE_SE_OK);
    }
}

/* The fewest and the most an emblem's half size can be (EMB_PASTE_STEP_APPLY, X / Y). */
#define EMB_PASTE_HALF_SIZE_MIN 0.05f
#define EMB_PASTE_HALF_SIZE_MAX 0.35f

/* EMB_PASTE_STEP_APPLY: place the emblem with the projector (emb_paste_camera_control: the camera controls, X / Y: the
 * size; the size grows faster while X / Y are held). A pastes the emblem onto the machine, or peels off the emblem of a
 * used slot; B cancels (the emblem of a used slot is restored); Z looks at the machine. Coming back from
 * EMB_PASTE_STEP_VIEW the projector and the rotation glide back to where they were. */
/* @orig customize 0x00010CB8 */
void emb_paste_step_apply(void) {
    CustomEmblem* emblem;
    CustomEmblem* backup;
    CustomEmblem* garage_emblem;
    s16 count;
    s16 i;
    s16 dir;
    u8 used;
    f32 t;
    f32 delta;
    f32 size;

    emblem = &s_paste_machine.emblems[s_paste.slot];
    backup = &s_paste_backup.emblems[s_paste.slot];
    used = (u8)((emblem->flags & CUSTOM_EMBLEM_FLAG_USED) != 0);

    if ((s_paste.prev_step & EMB_PASTE_STEP_VIEW) && s_paste_view_return < 1.0f) {
        /* back from the view: glide back to the camera and rotation of before */
        t = s_paste_view_return;
        s_paste_camera.eye.z = s_paste_camera.eye.z + t * (s_paste_camera_saved.eye.z - s_paste_camera.eye.z);
        s_paste.rot.x = (s16)(s32)((f32)s_paste.rot.x + t * (f32)(s_paste_rot_saved.x - s_paste.rot.x));
        s_paste.rot.y = (s16)(s32)((f32)s_paste.rot.y + t * (f32)(s_paste_rot_saved.y - s_paste.rot.y));
        mathutil_vec_lerp(t, &s_paste_projector.eye, &s_paste_camera_saved.eye, &s_paste_projector.eye);
        mathutil_vec_lerp(s_paste_view_return, &s_paste_projector.at, &s_paste_camera_saved.at, &s_paste_projector.at);
        t = 0.1f + s_paste_view_return;
        s_paste_camera.eye.x = s_paste_projector.eye.x;
        s_paste_camera.eye.y = s_paste_projector.eye.y;
        s_paste_camera.eye.z = s_paste_camera.eye.z;
        s_paste_camera.at.x = s_paste_projector.at.x;
        s_paste_camera.at.y = s_paste_projector.at.y;
        s_paste_camera.at.z = s_paste_projector.at.z;
        if (t < 0.0f) {
            t = 0.0f;
        } else if (t > 1.0f) {
            t = 1.0f;
        }
        s_paste_view_return = t;
        return;
    }

    if (g_pad_buttons[s_paste.chan].pressed & PAD_TRIGGER_Z) {
        s_paste_view_return = 0.0f;
        s_paste.prev_step = s_paste.step;
        s_paste.step = EMB_PASTE_STEP_VIEW;
        s_paste_camera_saved = s_paste_camera;
        s_paste_rot_saved = s_paste.rot;
        return;
    }

    emb_paste_camera_control();

    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_A) {
        sound_se_play(EMB_PASTE_SE_OK);
        if (used) {
            /* peel off */
            mem_set_fast(emblem, 0, sizeof(CustomEmblem));
            count = 0;
            for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
                if (s_paste_machine.emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) {
                    count++;
                }
            }
            s_paste_machine.emblem_count = (u8)count;
        } else {
            /* paste */
            emblem->flags = CUSTOM_EMBLEM_FLAG_USED;
            mem_copy_fast(emblem, backup, sizeof(CustomEmblem));
            count = 0;
            for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
                if (s_paste_machine.emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) {
                    count++;
                }
            }
            s_paste_machine.emblem_count = (u8)count;
        }
    }

    if (g_pad_buttons[s_paste.chan].pressed & PAD_BUTTON_B) {
        garage_emblem = &s_paste_models.garage[s_paste.machine].emblems[s_paste.slot];
        sound_se_play(EMB_PASTE_SE_CANCEL);
        if (used) {
            /* restore the emblem of the slot */
            mem_set_fast(emblem, 0, sizeof(CustomEmblem));
            s_paste.changed[s_paste.slot] = 0;
            mem_copy_fast(emblem, backup, sizeof(CustomEmblem));
            s_paste.step = EMB_PASTE_STEP_SLOT;
            emblem->flags |= CUSTOM_EMBLEM_FLAG_USED;
            s_paste.changed[s_paste.slot] = 1;
            count = 0;
            for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
                if (s_paste_machine.emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) {
                    count++;
                }
            }
            s_paste_machine.emblem_count = (u8)count;
        } else {
            mem_set_fast(backup, 0, sizeof(CustomEmblem));
            mem_set_fast(emblem, 0, sizeof(CustomEmblem));
            if (garage_emblem->flags & CUSTOM_EMBLEM_FLAG_USED) {
                s_paste.changed[s_paste.slot] = 1;
                s_paste.step = EMB_PASTE_STEP_SLOT;
            } else {
                s_paste.changed[s_paste.slot] = 0;
                s_paste.step = EMB_PASTE_STEP_EMBLEM;
            }
            camera_state_load_view(&s_paste_projector);
        }
        return;
    }

    /* the size: X larger, Y smaller */
    dir = 0;
    if (g_pad_buttons[s_paste.chan].held & PAD_BUTTON_X) {
        dir = 1;
    }
    if (g_pad_buttons[s_paste.chan].held & PAD_BUTTON_Y) {
        dir = -1;
    }
    if (dir != 0) {
        s_paste.size_hold = (u8)EMB_PASTE_CLAMP((s16)s_paste.size_hold + 1, 0, 255);
    } else {
        s_paste.size_hold = 0;
    }
    delta = 0.0f;
    delta += 0.0005f * (f32)dir;
    if (s_paste.size_hold >= 15) {
        delta += 0.002f * (f32)dir;
    }
    if (s_paste.size_hold >= 30) {
        delta += 0.005f * (f32)dir;
    }
    size = backup->half_width + delta;
    if (size < EMB_PASTE_HALF_SIZE_MIN) {
        size = EMB_PASTE_HALF_SIZE_MIN;
    } else if (size > EMB_PASTE_HALF_SIZE_MAX) {
        size = EMB_PASTE_HALF_SIZE_MAX;
    }
    backup->half_width = size;
    size = backup->half_height + delta;
    if (size < EMB_PASTE_HALF_SIZE_MIN) {
        size = EMB_PASTE_HALF_SIZE_MIN;
    } else if (size > EMB_PASTE_HALF_SIZE_MAX) {
        size = EMB_PASTE_HALF_SIZE_MAX;
    }
    backup->half_height = size;

    /* a new emblem follows the projector */
    if (!used) {
        backup = &s_paste_backup.emblems[s_paste.slot];
        backup->rot = s_paste.rot;
        backup->eye = s_paste_projector.eye;
        backup->at = s_paste_projector.at;
        camera_state_load_view(&s_paste_camera);
    }
}

/* EMB_PASTE_STEP_SAVE: asks the question of EmbPasteModels.exit_mode (left: YES, right: NO; B answers NO), then saves
 * the emblems into the garage machine and the garage data onto the memory card (custom_memcard), restoring the garage
 * machine when the save failed; then the slot choice or EMB_PASTE_STEP_EXIT. */
/* @orig customize 0x000113AC */
void emb_paste_step_save(void) {
    PadButtons* pad;
    s16 count;
    s16 i;
    s16 chan;
    u8 j;
    u32 next;

    if (custom_memcard_is_busy()) {
        return;
    }
    /* A question is pending (EmbPasteModels.exit_mode). */
    if (s_paste_models.exit_mode != 0) {
        chan = g_customize_work.chan;
        /* Nothing changed: no question, the editor ends (EMB_PASTE_STEP_EXIT). */
        if (s_paste_models.exit_mode == EMB_PASTE_EXIT_NO_CHANGES) {
            s_paste_models.exit_mode = 0;
            s_paste.step |= EMB_PASTE_STEP_EXIT;
            return;
        }
        pad = &g_pad_buttons[chan];
        if ((pad->repeat & PAD_BUTTON_LEFT) || (g_pad_buttons[chan].stick_repeat & PAD_STICK_LEFT)) {
            s_paste_save_choice = 0;
            sound_se_play(EMB_PASTE_SE_CHOICE);
        }
        if ((pad->repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons[chan].stick_repeat & PAD_STICK_RIGHT)) {
            s_paste_save_choice = 1;
            sound_se_play(EMB_PASTE_SE_CHOICE);
        }
        if (g_pad_buttons[chan].pressed & PAD_BUTTON_B) {
            s_paste_save_choice = 1;
        }
        if ((g_pad_buttons[chan].pressed & PAD_BUTTON_A) || (g_pad_buttons[chan].pressed & PAD_BUTTON_B)) {
            /* Save: YES saves, then the slot choice; NO goes straight to the slot choice. */
            if (s_paste_models.exit_mode == EMB_PASTE_EXIT_SAVE) {
                if (s_paste_save_choice == 0) {
                    sound_se_play(EMB_PASTE_SE_OK);
                    s_paste_after_save = EMB_PASTE_STEP_SLOT;
                } else {
                    sound_se_play(EMB_PASTE_SE_CANCEL);
                    s_paste.step = EMB_PASTE_STEP_SLOT;
                }
                s_paste_models.exit_mode = 0;
            /* Save and return: YES saves, then the editor ends; NO asks the discard question next. */
            } else if (s_paste_models.exit_mode == EMB_PASTE_EXIT_SAVE_RETURN) {
                if (s_paste_save_choice == 0) {
                    sound_se_play(EMB_PASTE_SE_OK);
                    s_paste_after_save = EMB_PASTE_STEP_EXIT;
                    s_paste_models.exit_mode = 0;
                } else {
                    sound_se_play(EMB_PASTE_SE_CANCEL);
                    s_paste_models.exit_mode = EMB_PASTE_EXIT_DISCARD;
                }
            /* Discard: YES ends the editor, NO goes back to the slot choice. */
            } else if (s_paste_models.exit_mode == EMB_PASTE_EXIT_DISCARD) {
                if (s_paste_save_choice == 0) {
                    sound_se_play(EMB_PASTE_SE_OK);
                    s_paste.step |= EMB_PASTE_STEP_EXIT;
                } else {
                    sound_se_play(EMB_PASTE_SE_CANCEL);
                    s_paste.step = EMB_PASTE_STEP_SLOT;
                }
                s_paste_models.exit_mode = 0;
            }
        } else {
            customize_draw_message_window();
            customize_paste_draw_yes_no(&s_paste_save_choice);
            if (s_paste_models.exit_mode == EMB_PASTE_EXIT_SAVE) {
                customize_print_card_text(220, s_text_save_query[g_language]);
            } else if (s_paste_models.exit_mode == EMB_PASTE_EXIT_SAVE_RETURN) {
                customize_print_card_text(220, s_text_save_return_query[g_language]);
            } else if (s_paste_models.exit_mode == EMB_PASTE_EXIT_DISCARD) {
                customize_print_card_text(220, s_text_discard_query[g_language]);
            }
        }
        return;
    }

    /* the save */
    /* First frame: back up the garage machine (restored if the save fails), copy the emblems and the used-emblem count
     * into it, start the garage save. */
    if (s_paste_models.save_started == 0) {
        mem_copy_fast(&s_paste_backup, &s_paste_models.garage[s_paste.machine], sizeof(CustomMachine));
        count = 0;
        for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
            if (s_paste_machine.emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) {
                count++;
            }
        }
        s_paste_models.garage[s_paste.machine].emblem_count = (u8)count;
        s_paste_machine.emblem_count = (u8)count;
        for (j = 0; j < CUSTOM_EMBLEM_NUM; j++) {
            mem_copy_fast(&s_paste_models.garage[s_paste.machine].emblems[j], &s_paste_machine.emblems[j],
                          sizeof(CustomEmblem));
        }
        custom_memcard_init(s_paste.events_main, s_paste.events_disp);
        custom_memcard_save_garage(s_paste_models.garage, s_paste.card_slot);
        s_paste_models.save_started = 1;
    /* The save is done: the garage machine is restored on a failure, else the changes are forgotten. */
    } else if (s_paste_models.save_running != 0) {
        if (memcard_last_failed()) {
            mem_copy_fast(&s_paste_models.garage[s_paste.machine], &s_paste_backup, sizeof(CustomMachine));
        } else {
            emb_paste_clear_changed();
        }
        custom_memcard_exit();
        next = s_paste_after_save;
        s_paste_models.save_started = 0;
        s_paste_models.save_running = 0;
        if (next == EMB_PASTE_STEP_EXIT) {
            s_paste.step |= EMB_PASTE_STEP_EXIT;
        } else {
            s_paste.step = next;
        }
    } else {
        custom_memcard_main(NULL);
        s_paste_models.save_running = 1;
    }
}

/* EMB_PASTE_STEP_EXIT: the editor ends. At frame 15 (EmbPasteState.frame counts down) the screen fades out; at frame
 * 0 the emblems are hidden and, from the next frame on, the drawing event is removed and the garage
 * (SMD_CUST_GARAGE) follows. */
/* @orig customize 0x0001180C */
void emb_paste_step_exit(void) {
    if (s_paste.frame == 15) {
        fade_start(0, 15, s_paste.events_disp);
    } else if (s_paste.frame == 0) {
        emblem_hide();
        if (s_paste_next_submode != -1) {
            event_set_list(s_paste.events_disp);
            event_kill(s_paste.disp_event);
            s_paste.disp_event = -1;
            g_game_next_submode = s_paste_next_submode;
            s_paste_next_submode = -1;
        } else {
            s_paste_next_submode = SMD_CUST_GARAGE;
        }
    }
}

/* EMB_PASTE_STEP_VIEW: look at the machine with the camera controls (emb_paste_camera_control); Z or B go back to the
 * step before. */
/* @orig customize 0x000118BC */
void emb_paste_step_view(void) {
    u16 pressed;

    emb_paste_camera_control();
    pressed = g_pad_buttons[s_paste.chan].pressed;
    if ((pressed & PAD_TRIGGER_Z) || (pressed & PAD_BUTTON_B)) {
        sound_se_play(EMB_PASTE_SE_CANCEL);
        s_paste.step = s_paste.prev_step;
        s_paste.prev_step = EMB_PASTE_STEP_VIEW;
    }
}

/* Nonzero when an emblem slot was changed since the last save. */
/* @orig customize 0x00011930 */
s32 emb_paste_is_changed(void) {
    u8 i;

    for (i = 0; i < EMB_PASTE_SLOT_NUM; i++) {
        if (s_paste.changed[i] != 0) {
            return 1;
        }
    }
    return 0;
}

/* Forgets the changes of the emblem slots. */
/* @orig customize 0x00011974 */
void emb_paste_clear_changed(void) {
    s_paste.changed[0] = 0;
    s_paste.changed[1] = 0;
    s_paste.changed[2] = 0;
    s_paste.changed[3] = 0;
}

/* The other emblem slots (not `slot`) of `backups`: copied from `emblems` when their emblem is on part `part`, cleared
 * when they are on another part (so the projection of the part shows only its emblems). */
/* @orig customize 0x00011994 */
void emb_paste_sync_part_emblems(s16 slot, s16 part, CustomEmblem* emblems, CustomEmblem* backups) {
    u8 i;

    for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
        if (slot == i) {
            continue;
        }
        if (part == emblems[i].part) {
            if (emblems[i].flags & CUSTOM_EMBLEM_FLAG_USED) {
                mem_copy_fast(&backups[i], &emblems[i], sizeof(CustomEmblem));
            }
        } else {
            mem_set_fast(&backups[i], 0, sizeof(CustomEmblem));
        }
    }
}

/* The camera controls of the placement and of the view: the control stick turns (x) and tilts (y, 2048..16383) the
 * machine, the analog L / R zoom (camera distance 4.5..7 while placing, 4.5..10 in the view), the C stick moves the
 * projector (and the camera) over the part, inside its box (emb_paste_get_bounds). */
/* @orig customize 0x00011A38 */
void emb_paste_camera_control(void) {
    PadAnalogF* pad;
    Vec move;
    Vec pos;
    Vec min;
    Vec max;
    f32 tilt;
    f32 turn;
    f32 rot_x;
    f32 zoom;
    f32 zoom_speed;
    f32 speed;
    f32 z;
    f32 v;

    turn = 0.0f;
    tilt = 0.0f;
    pad = &g_pad_analog_f[s_paste.chan];
    if (fabsf(pad->stick_y) >= 0.75) {
        if (s_paste.tilt_hold > 40) {
            tilt = 256.0f * pad->stick_y;
        } else {
            tilt = 128.0f * pad->stick_y;
        }
        s_paste.tilt_hold++;
    } else {
        s_paste.tilt_hold = 0;
    }
    if (fabsf(pad->stick_x) >= 0.75) {
        if (s_paste.turn_hold > 40) {
            turn = 512.0f * pad->stick_x;
        } else {
            turn = 256.0f * pad->stick_x;
        }
        s_paste.turn_hold++;
    } else {
        s_paste.turn_hold = 0;
    }
    rot_x = (f32)s_paste.rot.x + tilt;
    if (rot_x < 2048.0f) {
        rot_x = 2048.0f;
    } else if (rot_x > 16383.0f) {
        rot_x = 16383.0f;
    }
    zoom = g_pad_analog_f[s_paste.chan].trigger_l - g_pad_analog_f[s_paste.chan].trigger_r;
    s_paste.rot.x = (s16)(s32)rot_x;
    s_paste.rot.y = (s16)(s32)((f32)s_paste.rot.y + turn);
    if (0.0f != zoom) {
        s_paste.zoom_hold = (u8)EMB_PASTE_CLAMP(s_paste.zoom_hold + 1, 0, 255);
    } else {
        s_paste.zoom_hold = 0;
    }
    zoom_speed = 0.0f;
    zoom_speed += 0.1f;
    if (s_paste.step & EMB_PASTE_STEP_APPLY) {
        z = s_paste_camera.eye.z + zoom * zoom_speed;
        if (z < 4.5f) {
            z = 4.5f;
        } else if (z > 7.0f) {
            z = 7.0f;
        }
        s_paste_camera.eye.z = z;
    } else if (s_paste.step & EMB_PASTE_STEP_VIEW) {
        z = s_paste_camera.eye.z + zoom * zoom_speed;
        if (z < 4.5f) {
            z = 4.5f;
        } else if (z > 10.0f) {
            z = 10.0f;
        }
        s_paste_camera.eye.z = z;
    }

    /* the C stick moves the projector */
    speed = 0.0f;
    move.x = 0.0f;
    move.y = 0.0f;
    move.z = 0.0f;
    /* (the .rodata double 0x3FB99999A0000000 = (double)0.1f) */
    if (fabsf(g_pad_analog_f[s_paste.chan].substick_x) <= 0.10000000149011612 &&
        fabsf(g_pad_analog_f[s_paste.chan].substick_y) <= 0.10000000149011612) {
        s_paste.move_hold = 0;
    } else {
        s_paste.move_hold++;
    }
    if (s_paste.move_hold != 0) {
        if (s_paste.move_hold > 40) {
            speed = 0.05f;
        } else if (s_paste.move_hold > 20) {
            speed = 0.025f;
        } else {
            speed = 0.01f;
        }
    }
    v = g_pad_analog_f[s_paste.chan].substick_x;
    if (fabsf(v) >= 0.5) {
        move.x = v;
    }
    v = g_pad_analog_f[s_paste.chan].substick_y;
    if (fabsf(v) >= 0.5) {
        move.y = v;
    }
    pos.x = fmaf(move.x, speed, s_paste_projector.at.x);
    pos.y = fmaf(move.y, speed, s_paste_projector.at.y);
    pos.z = fmaf(move.z, speed, s_paste_projector.at.z);

    /* into the space of the turned machine, clamped to the box of the part, and back */
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_y(s_paste.rot.y);
    mathutil_mtxA_rotate_x(s_paste.rot.x);
    gxutil_load_mtxa();
    mathutil_mtxA_tf_point(&pos, &pos);
    emb_paste_get_bounds(s_paste_models.model, (u8)s_paste.part, &min, &max);
    if (pos.z < min.z) {
        pos.z = min.z;
    } else if (pos.z > max.z) {
        pos.z = max.z;
    }
    if (pos.y < min.y) {
        pos.y = min.y;
    } else if (pos.y > max.y) {
        pos.y = max.y;
    }
    if (pos.x < min.x) {
        pos.x = min.x;
    } else if (pos.x > max.x) {
        pos.x = max.x;
    }
    mathutil_mtxA_rigid_inv_tf_point(&pos, &pos);
    pos.z = 0.0f;
    mem_copy_fast(&s_paste_camera.at, &pos, sizeof(Vec));
    mem_copy_fast(&s_paste_projector.at, &pos, sizeof(Vec));
    s_paste_camera.eye.x = pos.x;
    s_paste_camera.eye.y = pos.y;
    s_paste_projector.eye.x = pos.x;
    s_paste_projector.eye.y = pos.y;
    s_paste_projector.eye.z = 5.0f;
}

/* ---------------------------------------------------------------------------------------------- */
/* The module hooks and the scene                                                                */
/* ---------------------------------------------------------------------------------------------- */

/* Called by the module prolog: the event lists of the module. */
/* @orig customize 0x00011F60 */
void emb_paste_set_events(struct EventList* events_main, struct EventList* events_disp) {
    s_paste.events_disp = events_disp;
    s_paste.events_main = events_main;
    emblem_views_init(&s_paste_view, 1);
}

/* Called by the module epilog. */
/* @orig customize 0x00011FA0 */
void emb_paste_clear_events(void) {
    s_paste.events_main = NULL;
    s_paste.events_disp = NULL;
}

/* Called when the garage scene ends: the memory card slot of the garage data, the garage slot to edit and the
 * garage machines. */
/* @orig customize 0x00011FB4 */
void emb_paste_set_machine(u8 card_slot, u8 machine, struct CustomMachine* garage) {
    s_paste_models.garage = garage;
    s_paste.card_slot = card_slot;
    s_paste.machine = machine;
}

/* The text of step `step` (one EMB_PASTE_STEP_* bit) in `language`. */
/* @orig customize 0x00011FD0 */
const char* emb_paste_get_step_text(s32 language, u32 step) { return s_text_steps[ppc_cntlzw(step)][language]; }

/* SMD_CUST_PASTE init: copies the garage machine, loads its model (or the models of its parts) and emblem models,
 * sets up its emblem projections, the camera, the memory card lists and the sample list (./emblem/sample.bin, then
 * the pilot emblems of ./emblem/chara.bin whose pilot is unlocked), starts the drawing event and the music. */
/* @orig customize 0x00011FF0 */
void emb_paste_init(void) {
    LoadFile sample_file;
    LoadFile chara_file;
    u8 sample_buf[EMBLEM_IMAGE_BYTES]; /* 32-byte aligned on the console (DVD read buffer) */
    u8 chara_buf[EMBLEM_IMAGE_BYTES];  /* (the same) */
    SelPartsSpecEntry entry;
    Vec eye = {0.0f, 0.0f, 5.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    CustomMachine* garage;
    CustomEmblem* emblem;
    EmbPasteList* list;
    u32 length;
    u32 end;
    u32 base;
    u32 count;
    u32 k;
    u8 i;
    u8 j;
    s8 set_mask;

    fade_start(1, 15, s_paste.events_disp);
    sound_bgm_change(g_sound_streams->adxt[0], EMB_PASTE_BGM);
    mem_copy_fast(&s_paste_machine, &s_paste_models.garage[s_paste.machine], sizeof(CustomMachine));
    mem_copy_fast(&s_paste_backup, &s_paste_models.garage[s_paste.machine], sizeof(CustomMachine));
    s_paste_camera.eye = eye;
    s_paste_projector.at = at;
    s_paste_camera.at = at;
    s_paste_projector.eye.x = 0.0f;
    s_paste_projector.eye.y = 0.0f;
    s_paste_projector.eye.z = 5.0f;
    s_paste_projector.roll = 0;
    camera_state_load_view(&s_paste_projector);

    s_paste.step = 0;
    s_paste.prev_step = 0;
    s_paste.rot = s_paste_machine.emblems[0].rot;
    s_paste.chan = 0;
    s_paste.frame = -1;
    s_paste.window = 0;
    s_paste.slot = 0;
    s_paste.yes = 0;
    s_paste.part = 0;
    s_paste.list_cursor = 4;
    s_paste.disp_event = -1;
    s_paste.list_first = 0;
    s_paste.unk_40 = 0;
    s_paste.step = EMB_PASTE_STEP_LOAD;
    s_paste.arrow_right = 10;
    s_paste.arrow_left = 10;
    s_paste.list = EMB_PASTE_LIST_SAMPLES;
    s_paste.move_hold = 0;
    s_paste.unk_4A = 0;
    s_paste.turn_hold = 0;
    s_paste.tilt_hold = 0;
    s_paste.size_hold = 0;
    s_paste.zoom_hold = 0;
    s_paste.changed[0] = 0;
    s_paste.changed[1] = 0;
    s_paste.changed[2] = 0;
    s_paste.changed[3] = 0;
    event_set_list(s_paste.events_disp);
    s_paste.disp_event = (s16)event_add("emblem_paste_disp", emb_paste_disp, NULL, EMB_PASTE_EVENT_LEVEL);

    /* the models */
    s_paste_models.model = alloc_malloc(g_main_heap, sizeof(SelMachineModel), s_file_name, 2619);
    mem_set_fast(s_paste_models.model, 0, sizeof(SelMachineModel));
    garage = &s_paste_models.garage[s_paste.machine];
    if (!(garage->flags & CUSTOM_MACHINE_FLAG_PARTS)) {
        /* a stock machine: its model; FIRE STINGRAY has 2 emblem models, RAINBOW PHOENIX 3 */
        s_paste.archive = car_model_load_from_archive(garage->id, 0, 0, s_paste_models.model);
        set_mask = 1;
        if (s_paste_models.garage[s_paste.machine].base_machine == EMB_PASTE_MACHINE_STINGRAY) {
            s_paste_models.garage[s_paste.machine].emblem_part_count = 2;
            s_paste_machine.emblem_part_count = 2;
        } else if (s_paste_models.garage[s_paste.machine].base_machine == EMB_PASTE_MACHINE_PHOENIX) {
            s_paste_models.garage[s_paste.machine].emblem_part_count = 3;
            s_paste_machine.emblem_part_count = 3;
        } else {
            s_paste_models.garage[s_paste.machine].emblem_part_count = 1;
            s_paste_machine.emblem_part_count = 1;
        }
        for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
            garage = &s_paste_models.garage[s_paste.machine];
            emblem = &garage->emblems[i];
            emb_paste_get_fade(0, (u8)emblem->part, garage->base_machine, &emblem->fade_scale, &emblem->fade_offset);
            s_paste_machine.emblems[i].fade_scale = s_paste_models.garage[s_paste.machine].emblems[i].fade_scale;
            s_paste_machine.emblems[i].fade_offset = s_paste_models.garage[s_paste.machine].emblems[i].fade_offset;
            s_paste_backup.emblems[i].fade_scale = s_paste_models.garage[s_paste.machine].emblems[i].fade_scale;
            s_paste_backup.emblems[i].fade_offset = s_paste_models.garage[s_paste.machine].emblems[i].fade_offset;
        }
    } else {
        /* a machine built from parts: the models of its parts */
        s_paste_models.disps = alloc_malloc(g_main_heap, sizeof(SelMachineDisp), s_file_name, 2655);
        mem_set_fast(s_paste_models.disps, 0, sizeof(SelMachineDisp));
        mem_set_fast(&entry, 0, sizeof(entry));
        garage = &s_paste_models.garage[s_paste.machine];
        set_mask = 1;
        entry.spec.parts[0] = garage->parts[0].part_id;
        entry.spec.parts[1] = garage->parts[1].part_id;
        entry.spec.parts[2] = garage->parts[2].part_id;
        entry.spec.variant_mask = 1;
        sel_machine_disps_load(&entry, s_paste_models.disps, 1);
        s_paste_models.model->custom = s_paste_models.disps;
        s_paste_models.model->flags |= SEL_MACHINE_MODEL_FLAG_PARTS;
        for (i = 0; i < CUSTOM_EMBLEM_NUM; i++) {
            garage = &s_paste_models.garage[s_paste.machine];
            emblem = &garage->emblems[i];
            /* (5 has no SEL_MACHINE_MODEL_FLAG_PARTS: the part id indexes the machine entries) */
            emb_paste_get_fade(5, (u8)emblem->part, garage->parts[emblem->part].part_id, &emblem->fade_scale,
                       &emblem->fade_offset);
        }
    }
    s_paste_models.emblem_set = car_emblem_load(&s_paste_models.garage[s_paste.machine], set_mask);
    s_paste_models.model->emblem_set = s_paste_models.emblem_set;

    /* the emblem projections */
    s_paste_view.proj_num = EMBLEM_PROJ_NUM;
    s_paste_view.model = s_paste_models.model;
    s_paste_view.is_ready = emblem_view_is_ready;
    s_paste_view.draw_depth = emblem_draw_depth_model;
    s_paste_view.draw_part = emblem_draw_part;
    s_paste_view.skip_draw = NULL;
    s_paste_view.flags = EMB_PASTE_VIEW_FLAG_SET_UP;

    /* the memory card lists (filled by EMB_PASTE_STEP_LOAD) */
    for (i = 0; i < 2; i++) {
        list = &s_paste_lists[i];
        list->images = alloc_malloc(g_main_heap, EMB_PASTE_CARD_LIST_MAX * sizeof(u8*), s_file_name, 2695);
        list->used = alloc_malloc(g_main_heap, EMB_PASTE_CARD_LIST_MAX, s_file_name, 2696);
        for (j = 0; j < EMB_PASTE_CARD_LIST_MAX; j++) {
            list->images[j] = NULL;
        }
        list->count = EMB_PASTE_LIST_MIN;
    }

    /* the sample emblems */
    if (load_open(s_paste_sample_paths[g_language], &sample_file)) {
        length = load_get_length(&sample_file);
        list = &s_paste_lists[EMB_PASTE_LIST_SAMPLES];
        list->count = (u16)(length / EMBLEM_IMAGE_BYTES);
        if (length != 0) {
            list->used = alloc_malloc(g_main_heap, EMB_PASTE_SAMPLE_USED_BYTES, s_file_name, 2723);
            mem_set_fast(list->used, 0, EMB_PASTE_SAMPLE_MAX);
            list->images = alloc_malloc(g_main_heap, EMB_PASTE_SAMPLE_ARRAY * sizeof(u8*), s_file_name, 2725);
            for (i = 0; i < list->count; i++) {
                if (i < list->count) {
                    list->used[i] = 1;
                    list->images[i] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 2731);
                    mem_set_fast(list->images[i], 0, EMBLEM_IMAGE_BYTES);
                    load_read(&sample_file, sample_buf, EMBLEM_IMAGE_BYTES, ((i << 13) + 31) & ~31);
                    mem_copy_fast(list->images[i], sample_buf, EMBLEM_IMAGE_BYTES);
                } else {
                    list->used[i] = 0;
                    list->images[i] = NULL;
                }
            }
        }
        load_close(&sample_file);
    }

    /* the pilot emblems (the last three come with the pilots EMB_PASTE_PILOT_EXTRA_A, _B, _B) */
    if (load_open(s_paste_chara_paths[g_language], &chara_file)) {
        list = &s_paste_lists[EMB_PASTE_LIST_SAMPLES];
        base = list->count;
        count = base;
        length = load_get_length(&chara_file);
        if (length != 0) {
            end = base + (length >> 13);
            for (i = (u8)base; (k = i) < end; i++) {
                if ((k == end - 3 && progress_is_pilot_unlocked(EMB_PASTE_PILOT_EXTRA_A)) ||
                    (k == end - 2 && progress_is_pilot_unlocked(EMB_PASTE_PILOT_EXTRA_B)) ||
                    (k == end - 1 && progress_is_pilot_unlocked(EMB_PASTE_PILOT_EXTRA_B)) ||
                    progress_is_pilot_unlocked((s16)(k - base))) {
                    list->used[count] = 1;
                    list->images[count] = alloc_malloc(g_main_heap, EMBLEM_IMAGE_BYTES, s_file_name, 2787);
                    mem_set_fast(list->images[count], 0, EMBLEM_IMAGE_BYTES);
                    load_read(&chara_file, chara_buf, EMBLEM_IMAGE_BYTES, (((k - base) << 13) + 31) & ~31);
                    mem_copy_fast(list->images[count], chara_buf, EMBLEM_IMAGE_BYTES);
                    count++;
                }
            }
            /* (cleared from the end of the file's emblems on, not from the last one kept) */
            for (; i < EMB_PASTE_SAMPLE_MAX; i++) {
                list->images[i] = NULL;
                list->used[i] = 0;
            }
            list->count = (u16)count;
        }
        load_close(&chara_file);
    }
    s_paste_models.exit_mode = 0;
}

/* SMD_CUST_PASTE update: runs the step, then moves EmbPasteState.frame (the panels, the camera transitions) and
 * EmbPasteState.window (the "Remove Emblem?" window) toward where the step wants them. */
/* @orig customize 0x00012910 */
void emb_paste_update(void) {
    s_steps[ppc_cntlzw(s_paste.step)].func();
    if (s_paste.step & EMB_PASTE_STEP_LOAD) {
        return;
    }
    if (s_paste.step & EMB_PASTE_STEP_APPLY) {
        s_paste.frame = (s16)EMB_PASTE_CLAMP(s_paste.frame - 1, EMB_PASTE_FRAME_MIN, EMB_PASTE_FRAME_MAX);
    } else if (s_paste.step & EMB_PASTE_STEP_VIEW) {
        if (s_paste.prev_step & EMB_PASTE_STEP_APPLY) {
            s_paste.frame = (s16)EMB_PASTE_CLAMP(s_paste.frame + 1, EMB_PASTE_FRAME_MIN, 0);
        } else {
            s_paste.frame = (s16)EMB_PASTE_CLAMP(s_paste.frame - 1, 0, EMB_PASTE_FRAME_MAX);
        }
    } else if (s_paste.step & EMB_PASTE_STEP_SAVE) {
        /* (also while EMB_PASTE_STEP_EXIT, which is added to EMB_PASTE_STEP_SAVE) */
        s_paste.frame = (s16)EMB_PASTE_CLAMP(s_paste.frame - 1, 0, EMB_PASTE_FRAME_MAX);
    } else if (!(s_paste.step & EMB_PASTE_STEP_EXIT)) {
        s_paste.frame = (s16)EMB_PASTE_CLAMP(s_paste.frame + 1, EMB_PASTE_FRAME_MIN, EMB_PASTE_FRAME_MAX);
    }
    if (s_paste.step & EMB_PASTE_STEP_SLOT) {
        s_paste.window = (s16)EMB_PASTE_CLAMP(s_paste.window - 1, 0, EMB_PASTE_WINDOW_MAX);
    } else if (s_paste.step & EMB_PASTE_STEP_REMOVE) {
        s_paste.window = (s16)EMB_PASTE_CLAMP(s_paste.window + 1, 0, EMB_PASTE_WINDOW_MAX);
    }
}

/* SMD_CUST_PASTE exit: resets the projections and the camera, frees the models, removes the drawing event, frees the
 * emblem lists and hides the emblems. */
/* @orig customize 0x00012B14 */
void emb_paste_exit(void) {
    Vec eye = {0.0f, 0.0f, 5.0f};
    Vec at = {0.0f, 0.0f, 0.0f};
    EmbPasteList* list;
    u8 i;
    u8 j;

    emblem_views_init(&s_paste_view, 1);
    /* (the console also stores eye and at into two .bss Vecs that nothing reads, 0x9F6C8 / 0x9F6D4) */
    s_paste_projector.eye = eye;
    s_paste_camera.eye = eye;
    s_paste_projector.at = at;
    s_paste_camera.at = at;
    s_paste_camera.roll = 0;
    camera_state_load_view(&s_paste_camera);

    if (s_paste_models.model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        sel_machine_disps_unload(s_paste_models.model->custom, 1);
        car_emblem_free(s_paste_models.model);
        alloc_free(g_main_heap, s_paste_models.model->custom, s_file_name, 2886);
        alloc_free(g_main_heap, s_paste_models.model, s_file_name, 2887);
    } else {
        car_emblem_free(s_paste_models.model);
        car_model_free_archive(s_paste.archive, s_paste_models.model);
        alloc_free(g_main_heap, s_paste_models.model, s_file_name, 2893);
    }

    if (s_paste.disp_event != -1) {
        event_set_list(s_paste.events_disp);
        event_kill(s_paste.disp_event);
        s_paste.disp_event = -1;
    }

    /* the memory card lists */
    for (i = 0; i < 2; i++) {
        list = &s_paste_lists[i];
        alloc_free(g_main_heap, list->used, s_file_name, 2906);
        for (j = 0; j < list->count; j++) {
            if (list->images[j] != NULL) {
                alloc_free(g_main_heap, list->images[j], s_file_name, 2911);
                list->images[j] = NULL;
            }
        }
        alloc_free(g_main_heap, list->images, s_file_name, 2915);
        list->used = NULL;
        list->images = NULL;
    }

    /* the sample list */
    list = &s_paste_lists[EMB_PASTE_LIST_SAMPLES];
    for (j = 0; j < EMB_PASTE_SAMPLE_MAX; j++) {
        if (list->images[j] != NULL && list->used[j] != 0) {
            alloc_free(g_main_heap, list->images[j], s_file_name, 2924);
        }
        list->images[j] = NULL;
    }
    alloc_free(g_main_heap, list->images, s_file_name, 2929);
    alloc_free(g_main_heap, list->used, s_file_name, 2930);
    list->used = NULL;
    list->images = NULL;
    s_paste_models.model = NULL;
    s_paste_models.disps = NULL;
    s_paste_models.emblem_set = NULL;
    emblem_hide();
}

/* The box (s_paste_bounds) the projector of an emblem on part `part` of `model` stays in. */
/* @orig customize 0x00012E4C */
void emb_paste_get_bounds(SelMachineModel* model, u8 part, Vec* min, Vec* max) {
    const EmbPasteBounds* bounds;
    u8 machine;

    if (model->flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        bounds = &s_paste_bounds[EMB_PASTE_BOUNDS_PARTS + (u8)model->custom->records[part].part_id];
        *min = bounds->min;
        *max = bounds->max;
        return;
    }
    machine = (u8)model->machine;
    if (machine == EMB_PASTE_MACHINE_STINGRAY) {
        if (part != 0) {
            bounds = &s_paste_bounds[EMB_PASTE_BOUNDS_STINGRAY_2];
            *min = bounds->min;
            *max = bounds->max;
            return;
        }
        bounds = &s_paste_bounds[machine];
        *min = bounds->min;
        *max = bounds->max;
        return;
    }
    if (machine == EMB_PASTE_MACHINE_PHOENIX) {
        bounds = &s_paste_bounds[EMB_PASTE_MACHINE_PHOENIX + part];
        *min = bounds->min;
        *max = bounds->max;
        return;
    }
    bounds = &s_paste_bounds[machine];
    *min = bounds->min;
    *max = bounds->max;
}

/* The fade (EmbPasteBounds.fade_scale / fade_offset) of an emblem on part `part` of machine `id`; with
 * SEL_MACHINE_MODEL_FLAG_PARTS in `model_flags`, of an emblem on the part with id `id`. */
/* @orig customize 0x00012FD4 */
void emb_paste_get_fade(u32 model_flags, u8 part, u8 id, f32* fade_scale, f32* fade_offset) {
    const EmbPasteBounds* bounds;

    if (model_flags & SEL_MACHINE_MODEL_FLAG_PARTS) {
        bounds = &s_paste_bounds[EMB_PASTE_BOUNDS_PARTS + id];
        *fade_scale = bounds->fade_scale;
        *fade_offset = bounds->fade_offset;
        return;
    }
    if (id == EMB_PASTE_MACHINE_STINGRAY) {
        id = EMB_PASTE_BOUNDS_STINGRAY_2;
    } else if (id == EMB_PASTE_MACHINE_PHOENIX) {
        id = (u8)(part + EMB_PASTE_MACHINE_PHOENIX);
    }
    bounds = &s_paste_bounds[id];
    *fade_scale = bounds->fade_scale;
    *fade_offset = bounds->fade_offset;
}
