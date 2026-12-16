/* customize.h - customize.c, the garage module (fze.customize.rel, "CUSTOMIZE" of the main menu): the module glue
 * (entry points, driver hooks, scene table), the memory card load / save of the garage data, the top menu, the
 * garage, the F-Zero machine choice and the menus of the module.
 *
 * The module runs one submode ("scene") at a time (SMD_CUST_TOP .. SMD_CUST_ITEM_SHOP, main/_prolog.h; s_scenes in
 * customize.c, indexed by g_game_submode - SMD_CUST_TOP). It starts with SMD_CUST_MENU (garage, emblem, shop); B
 * there leaves the module (customize_frame). The garage first loads the garage data (SMD_CUST_MEMCARD_LOAD), then
 * shows the four garage slots (SMD_CUST_GARAGE); a changed machine is saved by SMD_CUST_MEMCARD_SAVE, which keeps
 * showing the scene that asked for the save (CUSTOMIZE_FLAG_* in CustomizeWork.flags) and calls the "saved" callback
 * of that scene once the save worked (s_saved_func in customize.c).
 *
 * Source file: the string "customize.c" (the file name of its allocations, .data 0x11DC). Its text runs from 0x0
 * to 0xBD97 (0xBD98.. is emb_memcard.c: its functions use the .data from 0x1958 on, which ends with the string
 * "emb_memcard.c", and the .bss from 0x7ED58 on; 0xC400.. is emb_paste_editor.c), its .data from 0x0 to 0x1957 and
 * its .bss from 0x0 to 0x7ED57. Some of its .bss objects are used mostly by toolkit.c's display functions
 * (g_customize_garage_state, g_customize_edit, g_customize_work, g_customize_shop_cursor, g_customize_color_variant,
 * g_customize_views, g_customize_tickets, the shop lists and the pilot list); they lie inside customize.c's .bss
 * block, so customize.c defines them.
 * Declares the module's work records (CustomizeWork, CustomizeEdit, CustomizeGarageState, ...) and customize.c's
 * functions; used by the module's other files (toolkit.c, emblem.c, emb_paste_editor.c) and the module table
 * (dol/modules.c); how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_CUSTOMIZE_CUSTOMIZE_H
#define FZGX_CUSTOMIZE_CUSTOMIZE_H

#define UNIT_customize_customize

#include "game.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/bg_aur.h"
#include "main/car.h"
#include "main/sel_static_disp.h"
#include "main/spline.h"
#include "customize/emb_paste_editor.h" /* the scene functions of SMD_CUST_PASTE and the prolog / epilog hooks */

/* Languages of the text tables (g_language): 0 English .. 5 Japanese (only English and Japanese are filled in). */
#define CUSTOMIZE_LANG_NUM 6
#define CUSTOMIZE_LANG_JAPANESE 5

/* Machines of the garage (the garage data file holds one CustomMachine per slot). */
#define CUSTOMIZE_MACHINE_NUM 4
/* Scenes of the module (SMD_CUST_TOP .. SMD_CUST_ITEM_SHOP). */
#define CUSTOMIZE_SCENE_NUM (SMD_CUST_BOTTOM - SMD_CUST_TOP)
/* Machines that have their own sprite category (bitmap_load_ctgr), indexed by machine id. */
#define CUSTOMIZE_MACHINE_CTGR_NUM SEL_MACHINE_NUM
/* The machine map of the F-Zero machine choice (MachineMapCell rows x columns) and its machine lists. */
#define CUSTOMIZE_MAP_ROWS 7
#define CUSTOMIZE_MAP_COLS 7
#define CUSTOMIZE_MAP_LIST_NUM 42
/* Rows of the machine map shown at a time. */
#define CUSTOMIZE_MAP_VISIBLE_ROWS 3
/* Parts the sel tables describe (SelPartInfo records, main_rel 0x14E9E4 / 0x14F014). */
#define CUSTOMIZE_PART_INFO_NUM 75

/* CustomizeWork.flags */
#define CUSTOMIZE_FLAG_FIRST_LOAD 0x80000000u /* set by the prolog: the first garage load of the module has not ended */
#define CUSTOMIZE_FLAG_SAVE_PARTS 0x40000000u /* the save shows the machine customize (SMD_CUST_PARTS_CUST) */
#define CUSTOMIZE_FLAG_SAVE_COLCH 0x20000000u /* ... the colour change (SMD_CUST_COLCH_MENU) */
#define CUSTOMIZE_FLAG_SAVE_FZCAR 0x10000000u /* ... the F-Zero machine choice (SMD_CUST_FZCAR_SEL) */
#define CUSTOMIZE_FLAG_SAVE_PASTE 0x08000000u /* ... the emblem paste editor (SMD_CUST_PASTE) */
#define CUSTOMIZE_FLAG_SAVE_GARAGE 0x04000000u /* ... the garage (SMD_CUST_GARAGE) */
#define CUSTOMIZE_FLAG_GARAGE_KEEP 0x02000000u /* the garage resumes after the save with its models kept */
#define CUSTOMIZE_FLAG_SAVE_SHOP 0x01000000u   /* ... the shop top (SMD_CUST_SHOP_TOP) */
#define CUSTOMIZE_FLAG_NO_BLOCK 0x00000002u    /* a running transition does not hold the scenes */
/* The flags customize_release_saved_scene keeps. */
#define CUSTOMIZE_FLAG_KEEP_MASK 0x02FFFFFFu

/* CustomizeWork.trans.flags (RaceSetupTrans: a counter run once per frame by customize_trans_update, started by
 * customize_trans_start). */
#define CUSTOMIZE_TRANS_ACTIVE 0x80000000u
#define CUSTOMIZE_TRANS_GARAGE_TURN 0x40000000u /* the garage turns to another slot */
#define CUSTOMIZE_TRANS_GARAGE_IN 0x20000000u   /* the garage enters a slot's menu */
#define CUSTOMIZE_TRANS_GARAGE_OUT 0x10000000u  /* the garage leaves a slot's menu */
#define CUSTOMIZE_TRANS_LIST_SCROLL 0x08000000u /* the list of a shop scrolls by a row */
#define CUSTOMIZE_TRANS_PILOT_PREV 0x02000000u  /* the pilot choice turns to the previous pilot */
#define CUSTOMIZE_TRANS_PILOT_NEXT 0x04000000u  /* ... to the next one */
#define CUSTOMIZE_TRANS_PILOT_IN 0x01000000u    /* the machine customize enters / leaves the pilot choice */
#define CUSTOMIZE_TRANS_MAP_SCROLL 0x00800000u  /* the machine map scrolls by a row */
#define CUSTOMIZE_TRANS_NO_BLOCK 0x00000001u    /* the scenes do not wait for it */

/* The garage levels (CustomizeWork.garage_level). */
#define CUSTOMIZE_GARAGE_SLOTS 0 /* choosing a slot (left / right turn the garage) */
#define CUSTOMIZE_GARAGE_MENU 1  /* the menu of the chosen slot */

/* One submode of the module: its name (not used by the code) and functions. */
typedef struct CustomizeScene {
    /* 0x00 */ char name[0x20];
    /* 0x20 */ void (*init)(void);
    /* 0x24 */ void (*update)(void);
    /* 0x28 */ void (*exit)(void);
} CustomizeScene; /* size = 0x2C */

/* An entry of a debug menu of the module (customize_debug_menu): its text position in 24-pixel cells, the
 * submode it opens and its (Japanese) name. A submode of -1 ends the list. */
typedef struct CustomizeDebugMenuItem {
    /* 0x00 */ u8 col;
    /* 0x01 */ u8 row;
    /* 0x02 */ s16 submode;
    /* 0x04 */ char name[0x20];
} CustomizeDebugMenuItem; /* size = 0x24 */

/* The state of the module shared by its scenes (customize.c .bss 0xF0). */
typedef struct CustomizeWork {
    /* 0x00 */ u32 flags;        /* CUSTOMIZE_FLAG_* */
    /* 0x04 */ s16 menu_cursor;  /* the top menu: 0 garage, 1 emblem, 2 shop */
    /* 0x06 */ s16 chan;         /* the controller port that controls the module (0) */
    /* 0x08 */ s16 machine;      /* the garage slot worked on (0..CUSTOMIZE_MACHINE_NUM-1) */
    /* 0x0A */ s16 language;     /* g_language when the module started */
    /* 0x0C */ s16 garage_level; /* CUSTOMIZE_GARAGE_* */
    /* 0x0E */ s16 garage_cursor[11]; /* the cursor of each garage level ([CUSTOMIZE_GARAGE_MENU]: the slot menu) */
    /* 0x24 */ RaceSetupTrans trans;  /* the camera / screen transition (CUSTOMIZE_TRANS_*) */
} CustomizeWork;                      /* size = 0x30 */

/* Entries of a CustomizePartList (at most 25 parts of a kind and the -1 that ends the list). */
#define CUSTOMIZE_PART_LIST_MAX 26

/* The parts of one kind (body, cockpit, booster) the parts shop sells or the machine customize offers
 * (customize_build_part_lists); ids[count] is -1. */
typedef struct CustomizePartList {
    /* 0x00 */ s16 count;
    /* 0x02 */ s16 ids[CUSTOMIZE_PART_LIST_MAX];
} CustomizePartList; /* size = 0x36 */

/* The machine edit state (customize.c .bss 0x20, mostly used by toolkit.c). */
typedef struct CustomizeEdit {
    /* 0x00 */ CustomMachinePart parts[SEL_PART_NUM]; /* the edited machine's parts (customize_edit_load_machine) */
    /* 0x18 */ s16 part_kind; /* the kind of part worked on (0 body, 1 cockpit, 2 booster; the machine customize
                                 also CUSTOMIZE_PART_KIND_PILOT) */
    s16 part_index[SEL_PART_NUM]; /* 0x1A: the index of each chosen part among the parts of its kind
                                     (main_rel 0x14F118) */
    CustomizePartList part_lists[SEL_PART_NUM]; /* 0x20: by kind (SelPartInfo.kind) */
    /* 0xC2 */ s16 cursor;     /* the cursor in the list of the item shop / parts shop */
    /* 0xC4 */ s16 map_scroll; /* minus the first machine map row shown (rows -map_scroll ..
                                  -map_scroll + CUSTOMIZE_MAP_VISIBLE_ROWS - 1, customize_get_visible_rows) */
    /* 0xC6 */ s16 color_index[SEL_PART_NUM]; /* the colour of each part the colour change edits
                                                 (< SEL_PART_COLOR_NUM) */
    s16 color_component; /* 0xCC: the component edited (0 red, 1 green, 2 blue) */
    s16 pilot;           /* 0xCE: the pilot of a machine built from parts (CustomMachine.base_machine) */
} CustomizeEdit; /* size = 0xD0 */

/* CustomizeEdit.part_kind of the pilot choice of the machine customize. */
#define CUSTOMIZE_PART_KIND_PILOT 3

/* State of the garage scene (customize.c .bss 0x18). */
typedef struct CustomizeGarageState {
    /* 0x0 */ s16 frames;      /* frames in the garage scene (counts up to 10) */
    /* 0x2 */ u8 discard_query;   /* "Return to previous screen without saving changes. OK?" is shown */
    /* 0x3 */ u8 save_back_query; /* "... Save and return to the previous screen. OK?" is shown */
    /* 0x4 */ u8 save_stay_query; /* "Save current changes. OK?" is shown */
    /* 0x5 */ u8 clear_query;     /* the "Clearing registration. OK?" question is shown */
    /* 0x6 */ u8 pad_6[2];
} CustomizeGarageState; /* size = 0x8 */

/* The garage data (customize.c .bss 0x140): what the garage file on the memory card holds (MEMCARD_FILE_GARAGE,
 * sizeof(machines) bytes) and a pointer that follows it. */
typedef struct CustomizeGarage {
    /* 0x00000 */ CustomMachine machines[CUSTOMIZE_MACHINE_NUM];
    /* 0x20700 */ void* emblem_images; /* the image list the prolog hands to the emblem editor (emblem_set_context:
                                          its sample and memory card images until the editor sets its own); never set,
                                          so NULL */
} CustomizeGarage; /* size = 0x20704 (console) */

/* CustomizeCard.state: the steps of the garage load (customize_card_load_update). */
enum CustomizeCardState {
    CUSTOMIZE_CARD_START = 0,               /* clears the garage data, slot A */
    CUSTOMIZE_CARD_SELECT_SLOT = 1,         /* which slot (if both have a card), mounts it */
    CUSTOMIZE_CARD_CHECK = 2,               /* -> CUSTOMIZE_CARD_CHECK_SPACE */
    CUSTOMIZE_CARD_CHECK_SPACE = 3,         /* is there a garage file / room for one */
    CUSTOMIZE_CARD_CHECK_FILE_WAIT = 4,     /* waits for the card, -> CUSTOMIZE_CARD_CHECK_FILE (not entered) */
    CUSTOMIZE_CARD_CHECK_FILE = 5,          /* load the file, or ask to create one */
    CUSTOMIZE_CARD_NO_CARD_START = 6,       /* "No Memory Card was detected." */
    CUSTOMIZE_CARD_NO_CARD = 7,             /* then the garage without a card */
    CUSTOMIZE_CARD_LOAD_START = 8,          /* loads the garage file */
    CUSTOMIZE_CARD_LOAD_WAIT = 9,           /* error: start over */
    CUSTOMIZE_CARD_LOAD_DONE = 10,          /* -> the garage */
    CUSTOMIZE_CARD_NO_FILE_WAIT = 11,       /* -> CUSTOMIZE_CARD_NO_FILE */
    CUSTOMIZE_CARD_NO_FILE = 12,            /* room for a garage file? */
    CUSTOMIZE_CARD_CREATE_QUERY_START = 13, /* "There is no Garage Data ... create ...?" (cursor on YES) */
    CUSTOMIZE_CARD_CREATE_QUERY = 14,
    CUSTOMIZE_CARD_NO_SPACE_START = 15,     /* "There is not enough free space ..." (cursor on NO) */
    CUSTOMIZE_CARD_NO_SPACE = 16,           /* "Garage Data cannot be saved. Continue without saving?" */
    CUSTOMIZE_CARD_WITHOUT_SAVE = 17,       /* "Garage Data was not created.", then the garage without a card */
    CUSTOMIZE_CARD_CREATE_START = 18,       /* creates the garage file */
    CUSTOMIZE_CARD_CREATE_WAIT = 19,        /* done: the garage; error: start over */
    CUSTOMIZE_CARD_CREATE_DECLINED_START = 20,
    CUSTOMIZE_CARD_CREATE_DECLINED = 21,    /* "Garage Data was not created.", then the garage */
    CUSTOMIZE_CARD_INSERT_START = 22,
    CUSTOMIZE_CARD_INSERT = 23,             /* "Please insert a functional Memory Card ..." (A: retry, B: cancel) */
    CUSTOMIZE_CARD_CANCELED = 24,           /* "Cancel Memory Card operations." */
    CUSTOMIZE_CARD_NOT_LOADED = 25,         /* "Garage Data was not loaded." (A: the garage without a card) */
    CUSTOMIZE_CARD_BROKEN_START = 26,       /* the card is broken / wrongly encoded (cursor on NO) */
    CUSTOMIZE_CARD_BROKEN = 27,             /* "Continue without saving?" */
    CUSTOMIZE_CARD_WRONG_DEVICE_START = 28, /* the slot holds something else than a memory card */
    CUSTOMIZE_CARD_WRONG_DEVICE = 29,       /* A: continue without saving, Y: try again */
    CUSTOMIZE_CARD_STATE_NUM
};

/* Memory card slots (CustomizeCard.slot). */
#define CUSTOMIZE_CARD_SLOT_A 0
#define CUSTOMIZE_CARD_SLOT_B 1
#define CUSTOMIZE_CARD_SLOT_NONE 2 /* the garage is used without a memory card */
#define CUSTOMIZE_CARD_SLOT_NUM 2

/* The memory card state of the module (customize.c .bss 0x2437C): the garage load (customize_card_load_update)
 * and the save (customize_card_save_*). */
typedef struct CustomizeCard {
    /* 0x00 */ u8 slot;          /* CUSTOMIZE_CARD_SLOT_* */
    /* 0x01 */ u8 state;         /* CustomizeCardState */
    /* 0x02 */ u8 prev_state;    /* state of the last frame */
    /* 0x03 */ u8 pad_03;
    /* 0x04 */ s32 state_frames; /* frames since the state was entered */
    /* 0x08 */ s32 attempts;     /* times the load started over (CUSTOMIZE_CARD_START) */
    /* 0x0C */ u8 file_found;    /* memcard_get_space_info: the card holds a garage file */
    /* 0x0D */ u8 pad_0D[3];
    /* 0x10 */ s32 free_blocks;
    /* 0x14 */ s32 free_files;
    /* 0x18 */ s32 result;       /* memcard_mount_check / memcard_get_last_result (CARD_RESULT_*) */
    /* 0x1C */ u8 choice;        /* the YES / NO cursor (0: YES) */
    /* 0x1D */ u8 pad_1D[3];
    /* 0x20 */ s32 timer;        /* frames left of a message */
    /* 0x24 */ s32 save_started; /* the save scene has started a save */
    /* 0x28 */ u8 save_game;     /* ... of the game data (customize_card_save_update) */
    /* 0x29 */ u8 pad_29[3];
} CustomizeCard; /* size = 0x2C */

/* A function the save scene calls once the save worked, with s_saved_arg (customize_machine_set_stock, ...). */
typedef s32 (*CustomizeSavedFunc)(const s16* machine);

/* ---- globals of customize.c ---- */

/* g_customize_garage_state */
extern CustomizeGarageState g_customize_garage_state;
/* g_customize_edit */
extern CustomizeEdit g_customize_edit;
/* g_customize_work */
extern CustomizeWork g_customize_work;
/* g_customize_garage */
extern CustomizeGarage g_customize_garage;
/* The cursor of the shop top (0 car shop, 1 parts shop, 2 item shop: CUSTOMIZE_SHOP_* of customize.c); cleared by the
 * prolog, drawn by toolkit.c's cdisp_shop_top_draw. */
extern s16 g_customize_shop_cursor;
/* The colour variant of the part models the module loads (its bit of variant_mask) and draws (the colour argument of
 * sel_machine_disp_draw and friends): always 1, set by the prolog. */
extern s32 g_customize_color_variant;
/* g_customize_models: the display models of all machines (SEL_MACHINE_NUM), allocated by the
 * prolog. */
extern SelMachineModel* g_customize_models;
/* g_customize_garage_models: the display models of the garage machines. */
extern SelMachineModel g_customize_garage_models[CUSTOMIZE_MACHINE_NUM];
/* g_customize_garage_disps: the part models of the garage machines built from parts. */
extern SelMachineDisp g_customize_garage_disps[CUSTOMIZE_MACHINE_NUM];
/* g_customize_views: the machine views of the module. */
extern CarView g_customize_views[CUSTOMIZE_MACHINE_NUM];
/* g_customize_tickets: the ticket count the shops show (toolkit.c cdisp_draw_tickets: it
 * follows GameProgress.tickets, jumping up at once and counting down by one a frame). */
extern u32 g_customize_tickets;
/* g_customize_unk_243A8: cleared whenever a scene of customize.c fades in or out (customize.c
 * does not read it). */
extern s32 g_customize_unk_243A8;
/* g_customize_machine_map: the machine map of the F-Zero machine choice. */
extern MachineMapCell g_customize_machine_map[CUSTOMIZE_MAP_ROWS][CUSTOMIZE_MAP_COLS];
/* g_customize_emblem_views: the emblem views of the garage machines. */
extern SelCustomView g_customize_emblem_views[CUSTOMIZE_MACHINE_NUM];
/* g_customize_part_infos: the part records of the sel tables (main_rel 0x14E9E4). */
extern SelPartInfo g_customize_part_infos[CUSTOMIZE_PART_INFO_NUM];
/* g_customize_machine_order: two orders of the machines (ids, -1: empty); [1] fills the machine
 * map of the F-Zero machine choice. */
extern s16 g_customize_machine_order[2][CUSTOMIZE_MAP_LIST_NUM];
/* g_customize_fzcar_machine: the machine under the cursor of the F-Zero machine choice (-1:
 * none yet). */
extern s16 g_customize_fzcar_machine;

/* Machines whose part models g_customize_part_disps holds (machine i: body i, cockpit 25 + i, booster 50 + i). */
#define CUSTOMIZE_PART_DISP_NUM 25
/* g_customize_part_disps (.bss 0x6DE20, 0xFD40 bytes on the console): the part models of
 * the parts shop and the machine customize (main_rel 0x14D994 loads them). */
extern SelMachineDisp g_customize_part_disps[CUSTOMIZE_PART_DISP_NUM];
/* g_customize_shop_items: the items the item shop offers (the available ones). */
extern ShopItem g_customize_shop_items[SHOP_ITEM_NUM];
/* g_customize_shop_item_count */
extern s16 g_customize_shop_item_count;
/* g_customize_shop_parts: the records of the parts the parts shop sells, by kind. */
extern SelPartInfo g_customize_shop_parts[CUSTOMIZE_PART_INFO_NUM];
/* g_customize_shop_part_count */
extern s16 g_customize_shop_part_count;

/* g_customize_pilot_unlocked_count: the pilots unlocked when the machine
 * customize started. */
extern s16 g_customize_pilot_unlocked_count;
/* g_customize_pilots: the unlocked pilots the machine customize offers (pilot 30 first). */
extern s16 g_customize_pilots[SEL_MACHINE_NUM];
/* g_customize_pilot_count */
extern s16 g_customize_pilot_count;
/* g_customize_query_shown: the machine customize shows one of its questions. */
extern s32 g_customize_query_shown;

/* ---- functions ---- */

/* Copies the parts of garage slot `machine` into g_customize_edit (parts, part_index, pilot). A machine that is not
 * built from parts, an empty slot, a part that is not of its kind or (check_unlocked) a part that is not unlocked
 * yet gives the first unlocked part of each kind in its default colour; pilot: the slot's base_machine, else
 * CUSTOMIZE_PILOT_DEFAULT (also when check_unlocked and the pilot is not selectable). */
#define CUSTOMIZE_PILOT_DEFAULT 6
void customize_edit_load_machine(s16 machine, s32 check_unlocked);

/* Module entry points (called through the module table, see dol/modules.c). */
void customize_prolog(void);
void customize_epilog(void);

/* Hooks the module installs in main.rel's driver. */
void customize_frame(void);
void customize_run_tasks(void);
void customize_scene_start(void);

/* "Saved" callbacks of the save scene (CustomizeSavedFunc). */
s32 customize_machine_set_stock(const s16* machine);
s32 customize_machine_set_parts(const s16* machine);
s32 customize_machine_clear(const s16* machine);

/* Text helpers. */
void customize_str_replace(char* dst, const char* src, const char* find, const char* replace);
void customize_draw_card_message(const char* text);
void customize_draw_yes_no(const u8* choice);
void customize_draw_slot_choice(const u8* slot);
void customize_draw_message_window(void);
void customize_print_card_text(s32 y, const char* text);
void customize_paste_draw_yes_no(const u8* choice);

/* SMD_CUST_MEMCARD_LOAD: the garage load. */
void customize_card_load_init(void);
void customize_card_load_update(void);
void customize_card_load_exit(void);
void customize_release_saved_scene(void);
/* SMD_CUST_MEMCARD_SAVE: the save of the garage data or of the game data. */
void customize_card_save_init(void);
void customize_card_save_update(void);
void customize_card_save_exit(void);

void customize_debug_menu(s16 max, const CustomizeDebugMenuItem* items, s16 cancel_submode);

/* SMD_CUST_MENU: the top menu. */
void customize_menu_init(void);
void customize_menu_update(void);
void customize_menu_exit(void);

/* SMD_CUST_FZCAR_SEL: the F-Zero machine choice (a garage slot becomes a stock machine). */
void customize_fzcar_load(void);
void customize_fzcar_init(void);
s16 customize_fzcar_input(void);
void customize_fzcar_update(void);
void customize_fzcar_unload(void);
void customize_fzcar_exit(void);

/* SMD_CUST_GARAGE: the four garage slots. */
void customize_garage_load_models(void);
void customize_garage_init(void);
s16 customize_garage_input(void);
void customize_garage_update(void);
void customize_garage_free_models(void);
void customize_garage_exit(void);

/* SMD_CUST_GARAGE_MENU: a debug menu of the garage. */
void customize_garage_menu_init(void);
void customize_garage_menu_update(void);
void customize_garage_menu_exit(void);

/* The camera of the module, the models of the garage slots and of the F-Zero machine choice. */
void customize_camera_init(Vec* eye, Vec* at);
void customize_garage_load_model(s16 slot);
void customize_garage_free_model(s16 slot);
void customize_fzcar_load_models(void);
void customize_fzcar_free_models(void);

/* SMD_CUST_SHOP_TOP: the shop top (and its secret codes). */
void customize_shop_top_init(void);
void customize_shop_top_update(void);
void customize_shop_top_exit(void);
void customize_shop_apply_code(u16 code);
void customize_shop_check_codes(void);

/* SMD_CUST_ITEM_SHOP: the item shop. */
void customize_item_shop_init(void);
s16 customize_item_shop_input(void);
void customize_item_shop_update(void);
void customize_item_shop_exit(void);

/* SMD_CUST_SHOP_MENU: the parts shop. */
void customize_sort_part_infos(void);
void customize_parts_shop_init(void);
s16 customize_parts_shop_input(void);
void customize_parts_shop_update(void);
void customize_parts_shop_exit(void);

/* SMD_CUST_MACHINE_NAME, SMD_CUST_PILOT_SEL: unfinished scenes. */
void customize_machine_name_init(void);
void customize_machine_name_update(void);
void customize_machine_name_exit(void);
void customize_pilot_sel_init(void);
void customize_pilot_sel_update(void);
void customize_pilot_sel_exit(void);

/* Part lists, list rows, pilot sprites, the part models of the machine customize. */
void customize_build_part_lists(s32 shop);
void customize_get_visible_rows(s16* first_row, s16* last_row, s32 rows);
void customize_load_pilot_ctgrs(void);
void customize_unload_pilot_ctgrs(void);
void customize_parts_load(void);

/* SMD_CUST_PARTS_CUST: the machine customize (parts and pilot of a machine built from parts). */
void customize_parts_cust_init(void);
s32 customize_machine_changed(s16 slot);
s16 customize_parts_cust_input(void);
void customize_parts_cust_update(void);
void customize_parts_unload(void);
void customize_parts_cust_exit(void);

/* SMD_CUST_COLCH_MENU: the colour change of a machine built from parts. */
void customize_colch_load(void);
void customize_colch_init(void);
s16 customize_colch_input(void);
void customize_colch_update(void);
void customize_colch_unload(void);
void customize_colch_exit(void);

/* SMD_CUST_CAR_SHOP_MENU: the car shop (machines of the machine map whose pilots can be bought). */
void customize_car_shop_init(void);
s16 customize_car_shop_input(void);
void customize_car_shop_update(void);
void customize_car_shop_exit(void);

/* The emblems of the machine customize (its model of the garage slot worked on), the transition counter. */
void customize_drop_emblems_on_changed_parts(CustomMachine* machine, CustomMachine* backup);
void customize_edit_model_create(void);
void customize_edit_model_free(void);
void customize_trans_start(s16 step, s16 pos, s16 end, u32 flags);
void customize_trans_update(void);

#endif
