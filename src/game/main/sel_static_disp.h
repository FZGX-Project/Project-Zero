/* sel_static_disp.h - sel_static_disp.c of main.rel: the drawing helpers of the selection screens that
 * stay in main.rel, the race result screens and the part tables. */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_MAIN_SEL_STATIC_DISP_H
#define FZGX_MAIN_SEL_STATIC_DISP_H
#define UNIT_main_rel_sel_static_disp

#include "game.h"
#include "main/_prolog.h"        /* CarParam, CARDATA_MACHINE_NUM */
#include "main/bg_cas.h"         /* EmblemProj (SelCustomView.projs) */
#include "main/font.h"           /* FontSprite, FontVertex (sprite vertex functions) */
#include "main/custom_memcard.h" /* SelMachineViewArg */

/* Entries of g_sel_sorted_table (main_rel 0x14FCE4 copies a constant table of this size, sorts it
 * with qsort and copies the first entries out). */
#define SEL_SORTED_TABLE_NUM 77

/* A part's record as sel_get_part_info copies it out (from the part table s_sel_part_infos, .rodata 0x9CDC,
 * with the weight of the part's parameter record). */
typedef struct SelPartInfo {
    /* 0x0 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        struct {
            s16 id;   /* the part id (bodies 0..24, cockpits 25..49, boosters 50..74) */
            s16 kind; /* 0 body, 1 cockpit, 2 booster (the customize module sorts the parts by it) */
        };
    };
    /* 0x4 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        f32 weight; /* the part's weight (sel_disp_machine_weight adds them up; sel_get_part_info takes it
                       from the part's CarParam) */
    };
    /* 0x8 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        s16 grade_class; /* class 0..9: sel_get_parts_grades makes the grade grade_class / 2 + 1 of it;
                            sound.c: grade_class >> 1 selects the engine noise of a custom machine */
    };
    /* 0xA */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        s16 price; /* in tickets (the customize module's parts shop); 99 for the parts unlocked at the start */
    };
    /* 0xC */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        u32 flags;   /* the part's SEL_PART_FLAG_* (the same values as sel_get_part_flags) */
    };
} SelPartInfo; /* size = 0x10 */

/* g_sel_part_info_compares (.data 0x45214): qsort comparisons of SelPartInfo records (by kind, price up / down,
 * grade class up / down, weight up / down; ties by id). Nothing in the game references the table. */
#define SEL_PART_INFO_COMPARE_NUM 7
extern int (*const g_sel_part_info_compares[SEL_PART_INFO_COMPARE_NUM])(const void* a, const void* b);

/* Slots of g_sel_slots. */
#define SEL_SLOT_NUM 20

/* Characters of a machine name in a slot of g_sel_slots (with the NUL). */
#define SEL_SLOT_NAME_LEN 0x40

/* One slot of g_sel_slots: a machine name sel_get_parts_machine_name made of the names of its three parts (a ring
 * buffer of the last SEL_SLOT_NUM names; main.rel main_init_sel_tables frees them at start-up).
 * The console object (.bss 0x8E7E4, 0x5A4 bytes) starts with the index of the slot written next (s16, then 2
 * bytes of padding) and the slots follow at 0x8E7E8: here the index is sel_static_disp.c's file-static
 * s_sel_name_cache_next and g_sel_slots are the slots alone. */
typedef struct SelSlot {
    /* 0x00 */ s16 language; /* the language the name was made in */
    /* 0x02 */ u8 pad_02[2];
    /* 0x04 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        u32 key;    /* SEL_PART_COMBO_KEY of the parts; -1: free */
    };
    /* 0x08 */ char name[SEL_SLOT_NAME_LEN];
} SelSlot; /* size = 0x48 */

/* g_sel_sorted_table (g_sel_sorted_table): filled at start-up by main_rel 0x14FCE4. */
extern s32 g_sel_sorted_table[SEL_SORTED_TABLE_NUM];
/* g_sel_slots (g_sel_slots) */
extern SelSlot g_sel_slots[SEL_SLOT_NUM];

/* A machine made of three parts to show (main_rel 0x14D728 loads the models of the parts into a
 * SelMachineDisp). */
typedef struct SelPartsSpec {
    /* 0x0 */ s16 parts[3]; /* part ids (-1: none) */
    /* 0x6 */ u8 pad_06[2];
    /* 0x8 */ u32 variant_mask; /* bit n: load the models of colour variant n (n < 4) */
} SelPartsSpec;                 /* size = 0xC */

/* The models of a machine of parts are a SelMachineDisp (main/archive.h): sel_machine_disp_load fills it,
 * sel_machine_disp_unload frees the models, sel_machine_disp_draw_body / _cockpit / _booster and
 * sel_machine_disp_draw draw them. */

/* An entry of the part lists sel_machine_disps_load loads (16 bytes; the last word is not used). */
typedef struct SelPartsSpecEntry {
    /* 0x0 */ SelPartsSpec spec;
    /* 0xC */ u8 unused_0C[4];
} SelPartsSpecEntry; /* size = 0x10 */

/* sel_get_random_machine: the machines it picks from (0 .. SEL_RANDOM_MACHINE_NUM - 1, except 2, 4, 5 and 6). */
#define SEL_RANDOM_MACHINE_NUM 30

/* The file names of the parts ("BDY01".."BST25", s_sel_part_file_names): characters with the NUL. */
#define SEL_PART_FILE_NAME_LEN 6

struct SelMachineModel;

/* Hooks of a SelCustomView (bg_cas 0xFD324, 0xFDC00, 0xFD27C). */
struct SelCustomView;
struct EmblemProj;
typedef s32 (*SelCustomViewReadyFunc)(struct SelCustomView* view);
typedef void (*SelCustomViewDepthFunc)(struct SelCustomView* view, struct EmblemProj* proj);
typedef void (*SelCustomViewDrawFunc)(struct SelCustomView* view, struct EmblemProj* proj);
/* SelCustomView.skip_draw: non-NULL and returning non-zero: bg_cas 0xFCFA4 draws no emblems (called
 * without arguments; every user stores NULL). */
typedef s32 (*SelCustomViewSkipFunc)(void);

/* SelCustomView.flags (bit 0x20000000 is set by car.c 0x82C70, the customize and interview modules;
 * bg_cas.c does not test it). ONE_PLAYER: a racer's view (car.c 0x82C70), the emblems of one player's
 * machine are drawn per frame, in turn. */
#define SEL_CUSTOM_VIEW_FLAG_HIDDEN 0x80000000u /* the emblems are not drawn */
#define SEL_CUSTOM_VIEW_FLAG_ONE_PLAYER 0x40000000u

/* The view of a player's custom machine on the selection screens: main_rel 0x13F848 allocates one
 * per player (0x10440 bytes), 0x13F8B0 returns it, 0x13F8C4 frees them; the sel module fills it and
 * hands it to bg_cas 0xFD844 with the machine's record. car.c 0x82C70 sets one up per racer, the
 * customize and interview modules their own. The emblems are projected with projs (bg_cas.h). */
typedef struct SelCustomView {
    /* 0x00000 */ struct SelMachineModel* model; /* main_rel 0x13F9DC: the player's display model */
    /* 0x00004 */ u8 proj_num;                   /* number of emblem slots used (projs): 4 */
    /* 0x00005 */ u8 pad_00005[3];
    /* 0x00008 */ f32 unk_00008; /* set by car.c 0x82C70 and the interview module, not read by bg_cas.c */
    /* 0x0000C */ u32 flags;     /* SEL_CUSTOM_VIEW_FLAG_* */
    /* 0x00010 */ u8 unused_00010[0x10];
    /* 0x00020 */ EmblemProj projs[EMBLEM_PROJ_NUM]; /* one per emblem of the machine */
    /* 0x10420 */ SelCustomViewSkipFunc skip_draw;   /* NULL */
    /* 0x10424 */ SelCustomViewReadyFunc is_ready;   /* bg_cas 0xFD324 */
    /* 0x10428 */ SelCustomViewDepthFunc draw_depth; /* bg_cas 0xFDC00 */
    /* 0x1042C */ SelCustomViewDrawFunc draw_part;   /* bg_cas 0xFD27C */
    /* 0x10430 */ u8 unused_10430[0x10];
} SelCustomView; /* size = 0x10440 (console) */

/* g_sel_half_size_views (.bss 0x8CA28): the machine and pilot views of the selection screens are rendered at half
 * size (car.c: RGB5A3, box filtered) and drawn twice as big. The sel module's frame hook clears it every frame and
 * nothing sets it. */
extern u8 g_sel_half_size_views;

/* g_sel_result_screen (.bss 0x8E51D): the result screen to show (SEL_RESULT_*; read by game.c, stcoli.c,
 * background.c; the title module's ranking display passes it to main_rel 0x14A1AC). */
extern u8 g_sel_result_screen;

/* Entries of g_pilot_names (as CAR_PILOT_FILE_NAME_NUM: the 41 pilots and the 4 extra models). */
#define SEL_PILOT_NAME_NUM 45

/* g_pilot_names (g_pilot_names): the display names of the pilots per model id ("MIGHTY GAZELLE",
 * "JODY SUMMER", ...); live_camera.c titles their themes with them. */
extern char* g_pilot_names[SEL_PILOT_NAME_NUM];

/* g_pilot_short_names (g_pilot_short_names): short upper-case names per model id ("GAZELLE", ...); the
 * interview module's debug menu prints them. */
extern char* g_pilot_short_names[SEL_PILOT_NAME_NUM];

/* g_pilot_names_jp (g_pilot_names_jp): the same names in Japanese (Shift-JIS), shown with the
 * Japanese language (profile module, pilotpoint, interview, customize). */
extern char* g_pilot_names_jp[SEL_PILOT_NAME_NUM];

/* Records of g_sel_machine_params: the 41 machines, then empty records (the dtk object is 0x2060
 * bytes). */
#define SEL_MACHINE_PARAM_NUM 46

/* g_sel_machine_params (g_sel_machine_params): parameter records of the machines in the CarParam layout
 * (name, then the weight in unk_04[0], ...), program data of sel_static_disp.c; the profile module
 * shows the weight. */
extern CarParam g_sel_machine_params[SEL_MACHINE_PARAM_NUM];

/* Indexes of g_sel_machine_grades[machine]. */
#define SEL_GRADE_BODY 0
#define SEL_GRADE_BOOST 1
#define SEL_GRADE_GRIP 2
#define SEL_GRADE_NUM 3

/* g_sel_machine_grades (g_sel_machine_grades): the body / boost / grip grade of each machine (0..5;
 * shown as letters, see main_rel 0x14EE00). */
extern s32 g_sel_machine_grades[CARDATA_MACHINE_NUM][SEL_GRADE_NUM];

/* g_sel_machine_view_y (g_sel_machine_view_y, 0x54 bytes): per machine, a vertical offset (pixels) of
 * its model view on the screen (the profile module adds it to the y of the machine picture). */
extern const s16 g_sel_machine_view_y[CARDATA_MACHINE_NUM];

/* The key of a part combination in g_sel_sorted_table (body 0..24, cockpit 25..49, booster 50..74). */
#define SEL_PART_COMBO_KEY(body, cockpit, booster) (((body) << 10) | (((cockpit) - 25) << 5) | ((booster) - 50))

/* sel_get_part_flags (spline.c's progress uses them at the start of a new game). */
/* the parts the pilot points garage (pilotpoint.c, its part_mask) picks from; shop code 0 adds them with the F-Zero AX
 * pilots (progress_add_ax_garage_parts; code 1 the others, progress_add_non_ax_garage_parts) */
#define SEL_PART_FLAG_AX_GARAGE 0x80000000u
#define SEL_PART_FLAG_UNLOCKED_AT_START 0x40000000u /* progress_unlock_default_parts */
#define SEL_PART_FLAG_IN_SHOP_AT_START 0x20000000u  /* progress_add_default_parts (not marked new) */
/* left out by both progress_add_parts_* and by the pilot points garage's random parts (sel_get_random_part) */
#define SEL_PART_FLAG_EXCLUDED 0x10000000u
#define SEL_PART_FLAG_VALUE_MASK 0x0FFFFFFFu        /* boosters: SEL_PART_NAME_FLAG_* */

/* The low flags of a booster (sel_get_part_flags): how sel_get_parts_machine_name makes the name of a machine of
 * parts that has no name of its own ("<front> <back><suffix>"). */
#define SEL_PART_NAME_FLAG_COCKPIT_FIRST 0x01u  /* front: the cockpit's first word, back: the body's second word
                                                   (else front: the body's first word, back: the cockpit's second) */
#define SEL_PART_NAME_FLAG_SUFFIX 0x02u         /* suffix: the booster's third word ("-GT" of "Triangle -GT -GT") */
#define SEL_PART_NAME_FLAG_BOOSTER_SECOND 0x04u /* the booster's words come from the second half of its name (the
                                                   words are made but not used) */
#define SEL_PART_NAME_FLAG_BODY_SECOND 0x08u    /* the body's words come from the second half of its name */
#define SEL_PART_NAME_FLAG_COCKPIT_SECOND 0x10u /* the cockpit's words come from the second half of its name */

/* Kinds of the parts (SelPartInfo.kind, sel_get_part_kind). */
#define SEL_PART_KIND_BODY 0
#define SEL_PART_KIND_COCKPIT 1
#define SEL_PART_KIND_BOOSTER 2
#define SEL_PART_KIND_NUM 3

/* Grade classes 0..9 (SelPartInfo.grade_class, sel_get_grade_name). */
#define SEL_GRADE_CLASS_NUM 10

/* The race result screens (g_sel_result_screen, sel_result_update). */
#define SEL_RESULT_TIME 0
#define SEL_RESULT_GP_RANK 1
#define SEL_RESULT_GP_TOTAL 2
#define SEL_RESULT_VS_RANK 3
#define SEL_RESULT_VS_TOTAL 4
#define SEL_RESULT_TM_RANK 5
#define SEL_RESULT_TM_INPUT 6
#define SEL_RESULT_PRACTICE 7
#define SEL_RESULT_TO_MENU 8
#define SEL_RESULT_MISSION 9
#define SEL_RESULT_NONE 10
#define SEL_RESULT_NUM 11

/* Languages of the texts of this unit (g_language 0..5; 5: Japanese). */
#define SEL_LANG_NUM 6

/* sel_get_label */
#define SEL_LABEL_CONTROLLER_LOST       \
    0 /* "Controller %d is disconnected \
" */
#define SEL_LABEL_SET_UP_MACHINE 1
#define SEL_LABEL_STICK_SETTINGS 2
#define SEL_LABEL_ENTER 3
#define SEL_LABEL_CANCEL 4
#define SEL_LABEL_CHANGE_COLOR 5
#define SEL_LABEL_RETURN 6
#define SEL_LABEL_DELETE 7
#define SEL_LABEL_LOAD_GHOST 8
#define SEL_LABEL_SELECT_GHOST 9
#define SEL_LABEL_PEN_SIZE 10
#define SEL_LABEL_ROTATE 11
#define SEL_LABEL_INVERT 12
#define SEL_LABEL_HELP 13
#define SEL_LABEL_SAVE 14
#define SEL_LABEL_LOAD_GARAGE 15
#define SEL_LABEL_SELECT_SLOT 16
#define SEL_LABEL_PEEL_OFF 17
#define SEL_LABEL_DIFFICULTY 18
#define SEL_LABEL_NEXT_COURSE 19 /* "The Next Course is %s." */
#define SEL_LABEL_NUM 20

/* sel_disp_help: the entries of the help bar, left to right. */
#define SEL_HELP_CHANGE_COLOR 0x80000000u
#define SEL_HELP_CANCEL 0x40000000u
#define SEL_HELP_RETURN 0x20000000u
#define SEL_HELP_DELETE 0x10000000u
#define SEL_HELP_ENTER 0x08000000u
#define SEL_HELP_PEN_SIZE 0x04000000u
#define SEL_HELP_ROTATE 0x02000000u
#define SEL_HELP_INVERT 0x01000000u
#define SEL_HELP_LOAD_GHOST 0x00800000u
#define SEL_HELP_SELECT_GHOST 0x00400000u
#define SEL_HELP_HELP 0x00200000u
#define SEL_HELP_SAVE 0x00100000u
#define SEL_HELP_LOAD_GARAGE 0x00080000u
#define SEL_HELP_SELECT_SLOT 0x00040000u
#define SEL_HELP_PEEL_OFF 0x00020000u

/* Entries of the custom machine views and machine display models (one per player). */
#define SEL_VIEW_NUM 8

/* sel_name_filter: characters of a name, ignored symbols (of them the first SEL_NAME_SYMBOL_CHECKED are
 * tested) and forbidden words. */
#define SEL_NAME_LEN 8
#define SEL_NAME_SYMBOL_NUM 40
#define SEL_NAME_SYMBOL_CHECKED 36
#define SEL_NAME_WORD_EN_NUM 130
#define SEL_NAME_WORD_JP_NUM 145

/* g_sel_result_toggle: flipped by Z on controller 1 while a race result screen runs (the result
 * screens and the sel module read it). */
extern u8 g_sel_result_toggle;
/* g_sel_result_check_record: set to 1 by sel_result_reset (read by the tm_rank screen, main_rel 0x14BFB8). */
extern s32 g_sel_result_check_record;
/* g_sel_result_start_frame: g_frame_counter_b when the current result screen started (the screens time
 * their animations from it). */
extern u32 g_sel_result_start_frame;
/* g_sel_arrow_left_flash_frame, g_sel_arrow_right_flash_frame (.bss 0x8E55C, 0x8E560): g_frame_counter when
 * the left / right course arrow of the record scene last flashed; the arrow grows and lights up for 10
 * frames after it (sel module sel_record_disp_course). Nothing in the game writes them (they stay 0). */
extern u32 g_sel_arrow_left_flash_frame;
extern u32 g_sel_arrow_right_flash_frame;

/* sels_disp_tatebou / sels_disp_tatebou_kagi: the layouts (style 0 or 1; the game stops on others). */
#define SEL_TATEBOU_STYLE_NUM 2

/* sel_disp_balance_slider: the layouts (0: the large panel bmp_9B image 3 without a caption, 1 / 2: the
 * panels bmp_9D images 1 / 2 with "BALANCE"). */
#define SEL_BALANCE_SLIDER_STYLE_NUM 3

void sels_disp_tatebou(s32 x, s32 y, u8 style);
void sels_disp_tatebou_kagi(s32 x, s32 y, u8 style);
void sel_disp_bar_horizontal(s32 x, s32 y);
void sel_disp_bottom_marks(void);
void sel_disp_side_brackets(void);
void sel_disp_side_brackets_center(void);
void sel_disp_bg(s32 with_frame);
void sel_disp_bg_short(s32 with_frame);
void sel_disp_bg_ex(s32 with_frame, s32 short_rows);
void sel_disp_header_plate(void);
void sel_disp_frame(void);
void sel_disp_machine_panel(s32 with_sides, s32 alt, s32 with_edges, f32 t);
void sel_disp_machine_icon(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 player, s32 hide, f32 scale_x,
                           f32 scale_y);
void sel_disp_parts_icon(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 body, s16 cockpit, s16 booster,
                         f32 scale_x, f32 scale_y, f32 z);
void sel_disp_parts_name(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 body, s16 cockpit, s16 booster,
                         f32 scale_x, f32 scale_y, f32 z);
void sel_disp_machine_icon_ex(s16 x, s16 y, u32 flags, s16 machine, s16 language, s16 player, s32 hide, f32 scale_x,
                              f32 scale_y, f32 z);
void sel_disp_machine_name(s16 x, s16 y, s32 align, s16 machine, s16 language, s16 player, s32 unknown, f32 scale_x,
                           f32 scale_y);
void sel_disp_machine_weight(s16 player, s32 unknown, s32 with_bar);
void sel_disp_weight_value(s32 value, s32 x, s32 y, s8 align, FontSpriteVertexFunc vertex_func, f32 z, f32 size,
                           f32 alpha);
void sel_disp_machine_grades(s16 machine, s16 player, s32 unknown, f32 x, f32 y, f32 grade_x, f32 scale_x, f32 scale_y);
void sel_disp_grades_row(s32 x, s32 y, s16 machine, s16 player);
void sel_get_machine_grades(s16 machine, u8* body, u8* boost, u8* grip, s16 player);
void sel_get_base_machine_grades(s16 machine, u8* body, u8* boost, u8* grip);
void sel_get_parts_grades(s16 machine, u8* body, u8* boost, u8* grip, s16 player);
void sel_disp_balance_slider_0(s32 x, s32 y, s32 unused, s32 player);
void sel_disp_balance_slider_1(s32 x, s32 y, s32 unused, s32 player);
void sel_disp_balance_slider_2(s32 x, s32 y, s32 unused, s32 player);
void sel_disp_balance_slider(s32 style, s32 x, s32 y, s32 unused, s32 player);
void sel_disp_title(const char* text);
void sel_disp_title_bar_full(const char* text);
void sel_disp_title_bar(const char* text, s32 narrow);
void sel_disp_player_panel(s32 x, s32 y, s32 player);
void sel_disp_player_panel_multi(s32 x, s32 y, s32 player);
void sel_disp_panel_mark(s32 x, s32 y);
void sel_accel_graph_vertex_func(FontSprite* sprite, FontVertex* vertices);
void sel_disp_accel_graph(s32 x, s32 y, s32 w, s32 h, s16 machine, s16 player, f32 t);
s32 sel_player_is_decided(s16 player);
void sel_disp_link_machine_views(SelMachineViewArg* arg);
void sel_disp_machine_view(SelMachineViewArg* arg);
void sel_disp_car_view(SelMachineViewArg* arg);
void sel_disp_machine_views(SelMachineViewArg* arg);
void sel_disp_machine_views_multi(SelMachineViewArg* arg);
void sel_disp_car_views(SelMachineViewArg* arg);
void sel_disp_car_views_multi(SelMachineViewArg* arg);
void sel_disp_pilot_name(s16 x, s16 y, s32 align, s16 machine, s32 unknown, f32 scale_x, f32 scale_y);
void sel_disp_pilot_name_jp_nolimit(s16 x, s16 y, s32 align, s16 machine, s16 language, s32 unknown, f32 scale_x,
                                    f32 scale_y);
void sel_disp_pilot_name_jp(s16 x, s16 y, s32 align, s16 machine, s16 language, s32 unknown, s32 width, f32 scale_x,
                            f32 scale_y);
void sel_disp_help(u32 buttons);
s32 sel_disp_help_text(s32 draw, s32 x, s32 y, s32 size, const char* text);
void sel_disp_help_icons(u32 buttons, s32 alt);
s32 sel_disp_help_icon(s32 draw, s32 x, s32 y, u8 icon);
void sel_model_color_dim(void);
void sel_model_color_reset(void);
void sel_mini_stage_disp(void* arg);
void sel_disp_timer(void);
const char* sel_get_label(s16 label, s16 language);
void sel_custom_views_clear(void);
void sel_custom_views_free(void);
void sel_machine_model_slots_clear(void);
void sel_machine_model_slots_free(void);
/* The rows of the race settings menu (RaceSetup.settings_row): sel_disp_race_settings draws them, sel.c's
 * settings menus step the value of the row the cursor is on. Mode 0 (VS Battle) and mode 1 (Practice) leave rows
 * out (sel_race_setting_is_off_vs / _practice). */
#define SEL_RACE_SETTING_LAPS 0     /* RaceSetup.vs_laps (mode 1: practice_laps, 0: free run) */
#define SEL_RACE_SETTING_HANDICAP 1 /* RaceSetup.vs_handicap_on */
#define SEL_RACE_SETTING_RESTORE 2  /* RaceSetup.vs_restore_on (mode 1: practice_restore_on) */
#define SEL_RACE_SETTING_CPU 3      /* RaceSetup.vs_with_cpu: with / without */
#define SEL_RACE_SETTING_CPU_NUM 4  /* RaceSetup.practice_cpu_count */
#define SEL_RACE_SETTING_CLASS 5    /* RaceSetup.race_class */
#define SEL_RACE_SETTING_MONITOR 6  /* RaceSetup.vs_monitor_shows_map: the fourth monitor shows the camera / map */
#define SEL_RACE_SETTING_SPLIT 7    /* RaceSetup.vs_split_is_vertical: split screen horizontal / vertical */
#define SEL_RACE_SETTING_OK 8
#define SEL_RACE_SETTING_NUM 9

void sel_disp_race_settings(s16 x, s16 y, s16 w, s16 h, s32 mode, f32 z);
void sel_disp_window(s16 x, s16 y, s16 w, s16 h, s32 flags, f32 z, f32 alpha);
void sel_disp_cup_emblems(s16 cup, s32 x, s32 y);
void sel_disp_cup_glow(u8 cup, s32 x, s32 y, s32 z, f32 scale);
void sel_disp_cup_glow_ex(u8 cup, s32 x, s32 y, s32 z, f32 scale, f32 alpha);
void sel_disp_course_name(s16 course);
void sel_disp_course_frame(s32 x, s32 y);
void sel_disp_course_difficulty(s16 course);
void sel_disp_bgm_alt(u8 course);
u8 sel_get_player_slot(u8 player);
u8 sel_get_slot_player(u8 slot);
void sel_result_reset(void);
void sel_result_update(void);
s32 sel_name_filter(char* name);
u32 sel_get_part_flags(s16 part);
struct SelMachineDisp; /* main/archive.h (which includes this header through car.h) */
struct CarModelParams; /* main/car.h */
struct CustomMachine;  /* main/archive.h */
void sel_machine_disp_unload(struct SelMachineDisp* disp);
void sel_model_params_set_parts(struct CarModelParams* params, struct CustomMachine* custom);
void sel_init_part_combo_keys(s32* dst, s16 count);
int sel_compare_s32(const void* a, const void* b);
void sel_sort_s32(s32* values, s16 count);

void sel_disp_course_info(u8 course);
void sel_disp_course_preview(u8 course, s32 highlight, s32 story);
void sel_disp_rail(s32 x, s32 y, s32 w, s32 alt);
void sel_disp_data_backdrop(void);
void sel_disp_memcard_slots(void);
void sel_disp_memcard_slot_lights(void);
void sel_disp_ax_record_panel(s32 x, s32 y);
void sel_disp_ax_record(s32 x, s32 y, u32 frame_id, s32 dy);
void sel_disp_license_header(void);
void sel_disp_machine_shape_of(s16 x, s16 y, s16 machine, s16 player, s32 hide);
void sel_get_machine_param(s16 machine, s16 player, CarParam* out);
/* port: the original takes the GXColor by value (CodeWarrior passes a pointer to a copy). */
void sel_disp_machine_shape(s16 x, s16 y, s16 z, const CarParam* param, u32 id, GXColor color,
                            FontSpriteVertexFunc vertex_func, f32 alpha);
char* sel_get_weight_class_name(s16 language, char* buf, f32 weight);
void sel_custom_view_alloc(u8 player);
SelCustomView* sel_custom_view_get(u8 player);
void sel_machine_model_slot_alloc(u8 player);
struct SelMachineModel* sel_machine_model_slot_get(u8 player);
s32 sel_race_setting_is_off_vs(s16 row);
s32 sel_race_setting_is_off_practice(s16 row);
void sel_disp_course_list_frame(s32 x, s32 y);

/* ---- the race information of the "time" result screen (sel_result_disp_time) ---- */

/* A frame panel of the race information (sel_disp_info_panel). marks_x / marks_y are pairs of positions
 * near the edges (x: 26..35 and w - 38..w - 29; y similar) that the callers fill in but nothing draws. */
typedef struct SelInfoPanel {
    /* 0x00 */ s32 x;
    /* 0x04 */ s32 y;
    /* 0x08 */ s32 w;
    /* 0x0C */ s32 h;
    /* 0x10 */ s32 inner_w; /* the inner area, centred in the frame */
    /* 0x14 */ s32 inner_h;
    /* 0x18 */ const s32* marks_x;
    /* 0x1C */ s32 marks_x_num;
    /* 0x20 */ const s32* marks_y;
    /* 0x24 */ s32 marks_y_num;
} SelInfoPanel; /* size = 0x28 (console) */

/* Where a face is drawn by enemy_ctrl.c main_rel 0xC8294 (sel_time_disp_faces passes an array of them). */
typedef struct SelHudFaceSlot {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ f32 size;
    /* 0x8 */ s16 frame_x;
    /* 0xA */ s16 frame_y;
} SelHudFaceSlot; /* size = 0xC */

#define SEL_HUD_FACE_SLOT_NUM 6

/* ---- the ranking tables (sel_ranking_disp) ---- */

/* sel_ranking_disp kinds (the result screens pass their SEL_RESULT_* - 1, practice 7; the sel module's
 * record list 6, the title module's attract ranking 10). */
#define SEL_RANKING_GP_RACE 0
#define SEL_RANKING_GP_TOTAL 1
#define SEL_RANKING_VS_RACE 2
#define SEL_RANKING_VS_TOTAL 3
#define SEL_RANKING_TIME_ATTACK 4
#define SEL_RANKING_TIME_ATTACK_INPUT 5 /* the new record's name is being entered */
#define SEL_RANKING_RECORDS 6
#define SEL_RANKING_PRACTICE 7
#define SEL_RANKING_VS_RACE_LIST 8 /* no caller passes it: the race, list and versus groups of the kinds count it */
#define SEL_RANKING_RECORDS_LIST 9 /* no caller passes it: the records and list groups (like SEL_RANKING_DEMO) */
#define SEL_RANKING_DEMO 10
#define SEL_RANKING_KIND_NUM 11

/* Races per cup in the rows (GAME_RACER_RACE_NUM of main/game_c.h, which this header cannot include). */
#define SEL_RANKING_RACE_NUM 5

/* Entries of the time attack record list of the ranking tables (s_sel_rank_entries). */
#define SEL_RANK_ENTRY_NUM 10

/* What the row functions of sel_ranking_disp get: the table layout and the row being drawn (copied
 * from GameSettings.results or from the record list). sel_ranking_disp clears it once. */
typedef struct SelRankingWork {
    /* 0x00 */ s32 top;           /* y of the first row */
    /* 0x04 */ s32 row_h;         /* row height */
    /* 0x08 */ s32 rows_before;   /* rows drawn above the first visible one */
    /* 0x0C */ s32 rows_after;    /* rows drawn below the last visible one */
    /* 0x10 */ s32 arrow_up_dy;   /* offsets of the scroll arrows */
    /* 0x14 */ s32 arrow_down_dy;
    /* 0x18 */ f32 scroll;        /* first visible row (the fraction scrolls the rows) */
    /* 0x1C */ f32 arrow_scroll;  /* first visible row for the scroll arrows */
    /* 0x20 */ s32 row;           /* place shown (0: first) */
    /* 0x24 */ s32 face;          /* pilot face icon */
    /* 0x28 */ const char* name;  /* record list: the record's name */
    /* 0x2C */ const char* racer_name; /* race tables: GameRacerResult.name */
    /* 0x30 */ u32 time;          /* PROGRESS_TIME format */
    /* 0x34 */ u8 course;
    /* 0x35 */ u8 machine;
    /* 0x36 */ u8 energy;         /* record list: ProgressRecordEntry.slider (0..100, a gauge) */
    /* 0x37 */ u8 parts[3];       /* record list: the parts of a custom machine (ProgressRecordEntry.parts) */
    /* 0x3A */ u8 pad_3A[2];
    /* 0x3C */ u32 lap_time;      /* record list: best lap (PROGRESS_TIME format) */
    /* 0x40 */ u16 speed;         /* record list: maximum speed */
    /* 0x42 */ u16 weighted_score[SEL_RANKING_RACE_NUM]; /* GameRacerResult.weighted_score */
    /* 0x4C */ s32 racer;         /* race tables: index of GameSettings.results */
    /* 0x50 */ u8 pad_50[4];
    /* 0x54 */ u16 points;
    /* 0x56 */ u8 race_points[SEL_RANKING_RACE_NUM];
    /* 0x5B */ u8 pad_5B;
    /* 0x5C */ s32 placing;       /* GameRacerResult.placing of the race (GAME_RACER_PLACING_*) */
    /* 0x60 */ u8 prev_rank;
    /* 0x61 */ u8 rank;
    /* 0x62 */ u16 wins;
    /* 0x64 */ s32 y;             /* y of the row */
    /* 0x68 */ s32 x_shift;       /* 0 or 10 (tables without the race / record columns) */
    /* 0x6C */ s32 slide_x;       /* the rows slide in from the right (0x22B .. 0) */
    /* 0x70 */ s32 left_x;        /* x of the left part of the row */
    /* 0x74 */ s32 right_x;       /* x of the right part of the row */
    /* 0x78 */ s32 frame;         /* frames since the result screen started */
    /* 0x7C */ FontSprite sprites[3]; /* s_sel_ranking_sprites: clipped to the left part, the right part, the rows */
} SelRankingWork; /* size = 0x184 (console) */

void sel_result_disp(void);
void sel_result_disp_time(void);
void sel_time_disp_course(s32 x, s32 y, u8 screen);
void sel_time_disp_mode_plate(s32 x, s32 y, u8 screen);
void sel_time_disp_machine(s32 x, s32 y, u8 screen);
void sel_time_disp_rank(s32 x, s32 y, u8 screen);
void sel_time_disp_marks(s32 x, s32 y, u8 screen);
void sel_time_disp_laps(s32 x, s32 y, u8 screen);
/* port: the original takes the GXColor by value (CodeWarrior passes a pointer to a copy). */
void sel_time_disp_lap_time(s32 x, s32 y, u8 screen, u8 min, u8 sec, u16 msec, GXColor color);
void sel_time_disp_speed(s32 x, s32 y, u8 screen);
void sel_time_disp_faces(s32 x, s32 y, u8 screen);
void sel_disp_info_panel(const SelInfoPanel* panel);
void sel_result_disp_gp_rank(void);
void sel_result_disp_gp_total(void);
/* course: NULL (the course of g_game_settings) or a pointer whose first byte is the course (the sel module
 * passes &g_sel_record_course, the title module its OperationRanking). */
void sel_ranking_disp(s32 kind, const void* course);
s32 sel_ranking_row_is_marked(s32 kind, SelRankingWork* work);
void sel_ranking_disp_header(s32 kind, SelRankingWork* work);
void sel_ranking_disp_title(s32 kind, u8 course);
void sel_ranking_disp_row_frame(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_number(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_icon(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_player(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_machine(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_name(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_points(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_energy(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_time(s32 kind, SelRankingWork* work);
void sel_ranking_disp_row_wins(s32 kind, SelRankingWork* work);
void sel_ranking_disp_records_header(s32 kind, SelRankingWork* work);
void sel_ranking_disp_arrows(s32 kind, u8 rows, s32 row_h, s32 top, s32 up_dy, s32 down_dy, f32 scroll);
void sel_ranking_vertex_shift(FontSprite* sprite, FontVertex* vertices);
void sel_ranking_vertex_split(FontSprite* sprite, FontVertex* vertices);
void sel_ranking_vertex_clip_left(FontSprite* sprite, FontVertex* vertices);
void sel_ranking_vertex_clip_right(FontSprite* sprite, FontVertex* vertices);
void sel_ranking_vertex_clip_rows(FontSprite* sprite, FontVertex* vertices);
void sel_set_scissor_screen(u32 x, u32 y, u32 w, u32 h);
void sel_result_disp_tm_rank(void);
void sel_result_disp_tm_input(void);
void sel_result_disp_vs_rank(void);
void sel_result_disp_vs_total(void);
void sel_result_disp_practice(void);
void sel_result_disp_to_menu(void);
void sel_result_disp_mission(void);
void sel_result_disp_none(void);
s32 sel_result_get_rank(s32 player);

/* ---- the race result screens (s_sel_result_screens: init / update / exit per SEL_RESULT_*) ---- */

/* Rows of the ranking tables on the result screens (at most; MD_SEL and the time attack tables show 4). */
#define SEL_RANKING_ROWS_MAX 6
#define SEL_RANKING_ROWS_SHORT 4
/* Frames of a result screen (from g_sel_result_start_frame): the rows start scrolling to the player's row
 * after SEL_RESULT_SCROLL_DELAY, follow the cursor (up / down) after SEL_RESULT_FOLLOW_DELAY, A leaves the
 * screen after SEL_RESULT_ACCEPT_DELAY (earlier it only speeds the scrolling up); a table shown before
 * starts at SEL_RESULT_SEEN_SKIP. */
#define SEL_RESULT_SCROLL_DELAY 30
#define SEL_RESULT_FOLLOW_DELAY 180
#define SEL_RESULT_ACCEPT_DELAY 195
#define SEL_RESULT_SEEN_SKIP 190

void sel_result_clear_scroll(void);
void sel_ranking_set_rows(u8 screen);
void sel_ranking_scroll_update(u8 entry_num, s32 smooth, u32 start_delay, u32 follow_delay, s32 unused, s32 total);
void sel_result_none_init(void);
void sel_result_none_update(void);
void sel_result_none_exit(void);
void sel_result_time_init(void);
void sel_result_time_update(void);
void sel_result_time_exit(void);
void sel_result_gp_rank_init(void);
void sel_result_gp_rank_update(void);
void sel_result_gp_rank_exit(void);
void sel_result_gp_total_init(void);
void sel_result_gp_total_update(void);
void sel_result_gp_total_exit(void);
void sel_result_vs_rank_init(void);
void sel_result_vs_rank_update(void);
void sel_result_vs_rank_exit(void);
void sel_result_vs_total_init(void);
void sel_result_vs_total_update(void);
void sel_result_vs_total_exit(void);
void sel_result_tm_rank_init(void);
void sel_result_tm_rank_update(void);
void sel_result_tm_rank_exit(void);
void sel_result_tm_input_init(void);
void sel_result_tm_input_update(void);
void sel_result_tm_input_exit(void);
void sel_result_practice_init(void);
void sel_result_practice_update(void);
void sel_result_practice_exit(void);
void sel_result_to_menu_init(void);
void sel_result_to_menu_update(void);
void sel_result_to_menu_exit(void);
void sel_result_mission_init(void);
void sel_result_mission_update(void);
void sel_result_mission_exit(void);
void sel_result_scroll_fast(void);
void sel_name_entry_update(void);

/* ---- the models of the custom parts (SelMachineDisp, main/archive.h) ---- */

s16 sel_get_random_part(s16 kind, u32 want_flags, u32 reject_flags);
s16 sel_get_random_machine(void);
void sel_machine_disp_load(const SelPartsSpec* spec, struct SelMachineDisp* disp);
void sel_machine_disps_load(const SelPartsSpecEntry* entries, struct SelMachineDisp* disps, s16 count);
void sel_machine_disps_load_catalogue(struct SelMachineDisp* disps, u32 variant_mask, s32 with_common_tex);
void sel_machine_disp_load_custom(const struct CustomMachine* machine, struct SelMachineDisp* disp, u32 variant_mask);
void sel_machine_disps_unload(struct SelMachineDisp* disps, s16 count);
Vec* sel_machine_disp_get_cockpit_pos(struct SelMachineDisp* disp);
Vec* sel_machine_disp_get_booster_pos(struct SelMachineDisp* disp);
/* The body is drawn with the current matrix A; *cockpit_pos / *booster_pos get where the cockpit and the booster
 * go (pass them to the _cockpit / _booster functions; they are only set when a body is drawn). */
void sel_machine_disp_draw_body(struct SelMachineDisp* disp, Vec** cockpit_pos, Vec** booster_pos, s16 color,
                                f32 alpha);
void sel_machine_disp_draw_body_opaque(struct SelMachineDisp* disp, Vec** cockpit_pos, Vec** booster_pos, s16 color,
                                       f32 alpha);
void sel_machine_disp_draw_body_ex(struct SelMachineDisp* disp, Vec** cockpit_pos, Vec** booster_pos, s16 color,
                                   s32 opaque, f32 alpha);
/* The cockpit / booster: matrix A translated by pos (nothing when pos is NULL). */
void sel_machine_disp_draw_cockpit(struct SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha);
void sel_machine_disp_draw_cockpit_opaque(struct SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha);
void sel_machine_disp_draw_cockpit_ex(struct SelMachineDisp* disp, const Vec* pos, s16 color, s32 opaque, f32 alpha);
void sel_machine_disp_draw_booster(struct SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha);
void sel_machine_disp_draw_booster_opaque(struct SelMachineDisp* disp, const Vec* pos, s16 color, f32 alpha);
void sel_machine_disp_draw_booster_ex(struct SelMachineDisp* disp, const Vec* pos, s16 color, s32 opaque, f32 alpha);
void sel_machine_disp_draw(struct SelMachineDisp* disp, s16 color, f32 alpha);
void sel_machine_disp_draw_direct(struct SelMachineDisp* disp, s16 color, f32 alpha);
int sel_part_info_compare_kind(const void* a, const void* b);
int sel_part_info_compare_price(const void* a, const void* b);
int sel_part_info_compare_price_desc(const void* a, const void* b);
int sel_part_info_compare_class(const void* a, const void* b);
int sel_part_info_compare_class_desc(const void* a, const void* b);
int sel_part_info_compare_weight(const void* a, const void* b);
int sel_part_info_compare_weight_desc(const void* a, const void* b);
void sel_get_part_info(s16 part, SelPartInfo* out);
/* The two halves of a part's name ("Brave Eagle" / "Strike Condor") in language, written to buf (returned). */
char* sel_get_part_name_first(s16 part, char* buf, s16 language);
char* sel_get_part_name_second(s16 part, char* buf, s16 language);

/* The time attack record list of a course (the sel module's record screen, the title module's attract
 * ranking): course points at the course byte (u8; the title module passes its OperationRanking, whose first
 * byte is the course). */
void sel_ranking_records_init(void);
void sel_ranking_records_update(void* course, s16 pad);
void sel_ranking_records_select_course(u8* course, u8 port);
void sel_ranking_records_exit(void);
void sel_ranking_records_reload(u8* course);
void sel_ranking_records_input(s16 pad, u8* course, s32 sortable);

/* ---- the parts: names, kinds, parameter records, models ---- */

struct CarEmblemSet; /* main/car.h */

/* The third word of a part's name in language ("-GT" of "Triangle -GT -GT"; for a name of one word the name), written
 * to buf. Returns buf. */
char* sel_get_part_name_third(s16 part, char* buf, s16 language);
/* The letter of a grade class ("A".."E"; classes 2n and 2n + 1 give the same letter) in language, written to buf.
 * Returns buf. */
char* sel_get_grade_name(s16 grade, char* buf, s16 language);
/* The name of a part kind (SEL_PART_KIND_*: "Body", "CockPit", "Boost") in language, written to buf. Returns buf. */
char* sel_get_part_kind_name(s16 kind, char* buf, s16 language);
/* The weight of a machine of parts (the sum of the weights of the three parts). */
s16 sel_get_parts_weight(s16 body, s16 cockpit, s16 booster);
/* The number of parts (PROGRESS_PART_NUM). */
s16 sel_get_part_num(void);
/* The number of parts of a kind (SEL_PART_KIND_*). */
s16 sel_get_part_kind_num(s16 kind);
/* Part n of a kind (in id order), -1 if the kind has fewer parts. */
s16 sel_get_part_of_kind(s16 kind, s16 n);
/* The position of part among the parts of kind (sel_get_part_of_kind), -1 if it is not of that kind. */
s16 sel_get_part_index_in_kind(s16 part, s16 kind);
/* The same counting only the parts whose flags (sel_get_part_flags) have a bit of mask. */
s16 sel_get_part_index_in_kind_flags(s16 part, s16 kind, u32 mask);
/* Part n of a kind counting only the parts whose flags have a bit of mask, -1 if there are fewer. */
s16 sel_get_part_of_kind_flags(s16 n, s16 kind, u32 mask);
/* The kind of a part (SEL_PART_KIND_*). */
s16 sel_get_part_kind(s16 part);
/* Queues the files of the parts of spec (all three must be parts) for loading (load_request_file): the textures,
 * the models of the colour variants of spec->variant_mask and the .fmi file of each part. */
void sel_machine_disp_request_files(const SelPartsSpec* spec);
/* The parameter record of a part (&g_car_part_params[kind][position of the part in its kind]; the console returns
 * its address in the page-table mapped cardata.lz). */
CarParam* sel_get_part_param(s16 part);
/* The parameter record of a machine of parts (out): the sums of the parts' values, some from the body or the
 * cockpit alone, the name "Customize". Returns out. */
CarParam* sel_get_parts_param(s16 body, s16 cockpit, s16 booster, CarParam* out);
/* The parameter record of player's custom machine of parts (from its three parts). */
void sel_get_custom_machine_param(s16 player, CarParam* out);
/* Word `index` of str (words separated by the characters of delim, strtok) copied to out; the whole str when it has
 * fewer words. Returns out. */
char* sel_get_word(const char* str, const char* delim, s16 index, char* out);
/* The number of words of str (strtok with delim). */
s16 sel_count_words(const char* str, const char* delim);
/* The name of the part combination (body, cockpit, booster) in language, written to buf: a named combination
 * (g_sel_sorted_table), else a name made of the parts' names (SEL_PART_NAME_FLAG_* of the booster; the last
 * SEL_SLOT_NUM such names are kept in g_sel_slots). Returns buf. */
char* sel_get_parts_machine_name(s16 body, s16 cockpit, s16 booster, char* buf, s16 language);
/* Loads the emblem models of the parts (sets[i]: parts[i]) of the model slots of mask (bit n: CarEmblemSet.models[n],
 * those not loaded yet; "parts_<name>_emb.gma", "parts_<name>_0<n + 1>emb.gma" from vehicle_parts/). Returns sets. */
struct CarEmblemSet* sel_parts_emblems_load(struct CarEmblemSet* sets, const s16* parts, s16 mask);
/* Frees the emblem models and textures of the SEL_PART_NUM sets of sel_parts_emblems_load. */
void sel_parts_emblems_free(struct CarEmblemSet* sets);

#endif
