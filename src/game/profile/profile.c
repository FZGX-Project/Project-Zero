/* profile.c - the profile module (fze.profile.rel, source file "profile.c", the file name of its allocations):
 * the character list of the pilots (SMD_PROFILE_MENU), a pilot's page with biography, machine data, the rotating
 * machine and the pilot models (SMD_DRIVER_PROFILE), the machine viewer (SMD_MACHINE_PROFILE) and the pilot's
 * ending movie (SMD_MOVIE_PROFILE, handed to the movie mode). Entry point: profile_prolog (module table), which
 * installs the driver hooks profile_frame, profile_run_tasks and profile_scene_start; the submodes are in
 * s_scenes. The state that outlives the module is g_profile_work (ProfileWork, main/game_c.h); the biographies and
 * machine texts are read from the player's fze.profile.rel at start (dol/disc_texts.h), the declarations are in
 * profile/profile.h. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "profile/profile.h"
#include "dol/disc_texts.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/archive.h"
#include "main/bitmap.h"
#include "main/car.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/relocation.h"
#include "main/reset.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sound effects (sound_se_play). */
#define PROFILE_SE_CURSOR 0xA9010000u /* cursor moved, colour changed */
#define PROFILE_SE_DECIDE 0xA9010100u
#define PROFILE_SE_CANCEL 0xA9010200u

/* Frames of the screen fades. */
#define PROFILE_FADE_FRAMES 15

/* Number of pilot models a pilot has: itself and its extra models (sel_machine_get_variant). */
#define PROFILE_VIEW_NUM 2

/* Event lists (EVENT_LIST_SIZE) and lights (light_set_limits). */
#define PROFILE_TASK_NUM 0x20

/* FontSprite.flags of the module's sprites (anchor: font.h SPRITE_ALIGN, and mirroring). */
#define PROFILE_SPRITE_CENTERED SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_CENTER)
#define PROFILE_SPRITE_BOTTOM SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_END) /* centred, bottom edge at y */

/* Sprites. */
#define PROFILE_BMP_ARROW BITMAP_ID(BITMAP_CTGR_PRO, 0)     /* the scroll arrows (two halves) */
#define PROFILE_BMP_TITLE_BAR BITMAP_ID(BITMAP_CTGR_PRO, 1) /* behind "CHARACTER LIST" */
#define PROFILE_BMP_NAME_BAR BITMAP_ID(BITMAP_CTGR_PRO, 5)  /* the bar behind the pilot's name */
#define PROFILE_BMP_PANEL BITMAP_ID(BITMAP_CTGR_PRO, 6)     /* the frame of the text panels */
#define PROFILE_BMP_LIST_SIDE BITMAP_ID(BITMAP_CTGR_GAR, 0x00)
#define PROFILE_BMP_LIST_BAND BITMAP_ID(BITMAP_CTGR_GAR, 0x0D)
#define PROFILE_BMP_LIST_FRAME BITMAP_ID(BITMAP_CTGR_GAR, 0x19)    /* a quarter of a list entry's frame */
#define PROFILE_BMP_LIST_DIGITS BITMAP_ID(BITMAP_CTGR_GAR, 0x1A)   /* the digits 0-9 of the pilot numbers */
#define PROFILE_BMP_DATA_PANEL BITMAP_ID(0, 0x0C)                  /* the machine data panel */
#define PROFILE_BMP_LINE BITMAP_ID(0, 0x12)                        /* the line under "CHARACTER LIST" */

/* Rows of s_texts. */
enum {
    PROFILE_TXT_NO,
    PROFILE_TXT_NAME,
    PROFILE_TXT_CHARACTER_LIST,
    PROFILE_TXT_SELECT_PILOT,
    PROFILE_TXT_PILOT_DATA,
    PROFILE_TXT_MACHINE,
    PROFILE_TXT_MACHINE_INTRO,
    PROFILE_TXT_VIEW_MOVIE,
    PROFILE_TXT_ROTATION,
    PROFILE_TXT_ZOOM,
    PROFILE_TXT_BACK,
    PROFILE_TXT_MADE_BY,
    PROFILE_TXT_ENGINE,
    PROFILE_TXT_WEIGHT,
    PROFILE_TXT_BODY,
    PROFILE_TXT_BOOST,
    PROFILE_TXT_GRIP,
    PROFILE_TXT_NUM
};

/* Models with a machine icon (s_machine_icons): the 41 machines and 3 more models. */
#define PROFILE_ICON_MODEL_NUM 44

/* The scissor box of the biography text (x, y, width, height on the screen). */
typedef struct ProfileScissor {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 w;
    /* 0x6 */ s16 h;
} ProfileScissor; /* size = 0x8 */

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0: the biographies and machine texts (ProfileTextData, 0x82B00 bytes).
 * port: not part of the program; the application copies them from the player's fze.profile.rel into
 * g_disc_texts_profile before the game starts (dol/disc_texts.h). */
_Static_assert(sizeof(ProfileTextData) == DISC_TEXTS_PROFILE_SIZE, "ProfileTextData");

/* .data 0x82B00: the event ids of the display task of the scene and of the pilot model tasks
 * ("RobExec"), -1: none. */
static s32 s_disp_task = -1;
static s32 s_car_task = -1;
static s32 s_rob_tasks[PROFILE_VIEW_NUM] = {-1, -1};

/* .data 0x82B34: the idle motions the pilot models cycle through. */
static const char* const s_wait_motions[8] = {
    "SEL_WAIT", "SEL_WAIT", "SEL_WAIT", "SEL_WAIT_01", "SEL_WAIT", "SEL_WAIT", "SEL_WAIT", "SEL_WAIT_02",
};

/* .data 0x82B54: the bitmap category of each pilot's pictures (loaded while its page is shown). */
static const s32 s_pilot_ctgrs[PROFILE_PILOT_NUM] = {
    0x4A, 0x54, 0x38, 0x3E, 0x37, 0x55, 0x30, 0x35, 0x3A, 0x40, 0x44, 0x50, 0x33, 0x2E,
    0x31, 0x4F, 0x39, 0x3D, 0x4C, 0x3F, 0x48, 0x52, 0x45, 0x53, 0x3C, 0x56, 0x43, 0x42,
    0x32, 0x2F, 0x34, 0x36, 0x4D, 0x46, 0x41, 0x51, 0x4E, 0x47, 0x3B, 0x4B, 0x49,
};

/* .data 0x82BF8 */
static const char s_file_name[] = "profile.c";

/* .data 0x82C1C: the submodes of the module (index: g_game_submode - SMD_PROFILE_TOP). */
static const ProfileScene s_scenes[SMD_PROFILE_BOTTOM - SMD_PROFILE_TOP + 1] = {
    {"SMD_PROFILE_TOP", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_PROFILE_MENU", profile_menu_init, profile_menu_update, profile_menu_exit},
    {"SMD_DRIVER_PROFILE", profile_driver_init, profile_driver_update, profile_driver_exit},
    {"SMD_MACHINE_PROFILE", profile_machine_init, profile_machine_update, profile_machine_exit},
    {"SMD_MOVIE_PROFILE", profile_movie_init, profile_movie_update, profile_movie_exit},
    {"SMD_PROFILE_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
};

/* .data 0x82F28: the texts of the screens per language. */
static const char* const s_texts[PROFILE_TXT_NUM][PROFILE_LANG_NUM] = {
    {"NO.", "", "", "", "", "NO."},
    {"NAME", "", "", "", "", "NAME"},
    {"CHARACTER LIST", "", "", "", "", "CHARACTER LIST"},
    {"Select a Pilot to View. ", "", "", "", "",
     /* "見たいパイロットを選んでください。" */
     "\x8C\xA9\x82\xBD\x82\xA2\x83p\x83"
     "C\x83\x8D\x83"
     "b\x83g\x82\xF0\x91I\x82\xF1\x82\xC5\x82\xAD\x82\xBE\x82\xB3"
     "\x82\xA2\x81"
     "B"},
    {"PILOT DATA", "", "", "", "", "PILOT DATA"},
    {"MACHINE", "", "", "", "", "MACHINE"},
    {"Machine Introductions", "", "", "", "", "\x83}\x83V\x83\x93\x8F\xD0\x89\xEE" /* マシン紹介 */},
    {"View Movie", "", "", "", "", "\x83\x80\x81[\x83r\x81[\x82\xF0\x8C\xA9\x82\xE9" /* ムービーを見る */},
    {"Rotation", "", "", "", "", "\x89\xF1\x93]" /* 回転 */},
    {"Zoom", "", "", "", "", "\x83Y\x81[\x83\x80" /* ズーム */},
    {"Back", "", "", "", "", "\x96\xDF\x82\xE9" /* 戻る */},
    {"Made By", "", "", "", "", "\x90\xBB\x8D\xEC" /* 製作 */},
    {"Engine", "", "", "", "", "\x83G\x83\x93\x83W\x83\x93" /* エンジン */},
    {"Weight", "", "", "", "",
     "\x91\x8D\x8F"
     "d\x97\xCA" /* 総重量 */},
    {"Body Strength", "", "", "", "",
     "\x83{\x83"
     "f\x83"
     "B\x90\xAB\x94\\" /* ボディ性能 */},
    {"Boost Strength", "", "", "", "", "\x83u\x81[\x83X\x83g\x90\xAB\x94\\" /* ブースト性能 */},
    {"Grip Strength", "", "", "", "",
     "\x83O\x83\x8A\x83"
     "b\x83v\x90\xAB\x94\\" /* グリップ性能 */},
};

/* .data 0x830C0: the machine icon of each model (sel_machine_get_model) per colour variant. */
static const u32 s_machine_icons[PROFILE_ICON_MODEL_NUM][SEL_COLOR_NUM] = {
    {BITMAP_ID(0x65, 0), BITMAP_ID(0x65, 1), BITMAP_ID(0x65, 2), BITMAP_ID(0x65, 3)},
    {BITMAP_ID(0x6D, 0), BITMAP_ID(0x6D, 1), BITMAP_ID(0x6D, 2), BITMAP_ID(0x6D, 3)},
    {BITMAP_ID(0x80, 0), BITMAP_ID(0x80, 1), BITMAP_ID(0x80, 2), BITMAP_ID(0x80, 3)},
    {BITMAP_ID(0x58, 0), BITMAP_ID(0x58, 1), BITMAP_ID(0x58, 2), BITMAP_ID(0x58, 3)},
    {BITMAP_ID(0x69, 0), BITMAP_ID(0x69, 1), BITMAP_ID(0x69, 2), BITMAP_ID(0x69, 3)},
    {BITMAP_ID(0x75, 0), BITMAP_ID(0x75, 1), BITMAP_ID(0x75, 2), BITMAP_ID(0x75, 3)},
    {BITMAP_ID(0x64, 0), BITMAP_ID(0x64, 1), BITMAP_ID(0x64, 2), BITMAP_ID(0x64, 3)},
    {BITMAP_ID(0x74, 0), BITMAP_ID(0x74, 1), BITMAP_ID(0x74, 2), BITMAP_ID(0x74, 3)},
    {BITMAP_ID(0x63, 0), BITMAP_ID(0x63, 1), BITMAP_ID(0x63, 2), BITMAP_ID(0x63, 3)},
    {BITMAP_ID(0x6C, 0), BITMAP_ID(0x6C, 1), BITMAP_ID(0x6C, 2), BITMAP_ID(0x6C, 3)},
    {BITMAP_ID(0x5A, 0), BITMAP_ID(0x5A, 1), BITMAP_ID(0x5A, 2), BITMAP_ID(0x5A, 3)},
    {BITMAP_ID(0x6E, 0), BITMAP_ID(0x6E, 1), BITMAP_ID(0x6E, 2), BITMAP_ID(0x6E, 3)},
    {BITMAP_ID(0x82, 0), BITMAP_ID(0x82, 1), BITMAP_ID(0x82, 2), BITMAP_ID(0x82, 3)},
    {BITMAP_ID(0x6B, 0), BITMAP_ID(0x6B, 1), BITMAP_ID(0x6B, 2), BITMAP_ID(0x6B, 3)},
    {BITMAP_ID(0x79, 0), BITMAP_ID(0x79, 1), BITMAP_ID(0x79, 2), BITMAP_ID(0x79, 3)},
    {BITMAP_ID(0x68, 0), BITMAP_ID(0x68, 1), BITMAP_ID(0x68, 2), BITMAP_ID(0x68, 3)},
    {BITMAP_ID(0x6A, 0), BITMAP_ID(0x6A, 1), BITMAP_ID(0x6A, 2), BITMAP_ID(0x6A, 3)},
    {BITMAP_ID(0x59, 0), BITMAP_ID(0x59, 1), BITMAP_ID(0x59, 2), BITMAP_ID(0x59, 3)},
    {BITMAP_ID(0x6F, 0), BITMAP_ID(0x6F, 1), BITMAP_ID(0x6F, 2), BITMAP_ID(0x6F, 3)},
    {BITMAP_ID(0x57, 0), BITMAP_ID(0x57, 1), BITMAP_ID(0x57, 2), BITMAP_ID(0x57, 3)},
    {BITMAP_ID(0x72, 0), BITMAP_ID(0x72, 1), BITMAP_ID(0x72, 2), BITMAP_ID(0x72, 3)},
    {BITMAP_ID(0x7E, 0), BITMAP_ID(0x7E, 1), BITMAP_ID(0x7E, 2), BITMAP_ID(0x7E, 3)},
    {BITMAP_ID(0x73, 0), BITMAP_ID(0x73, 1), BITMAP_ID(0x73, 2), BITMAP_ID(0x73, 3)},
    {BITMAP_ID(0x71, 0), BITMAP_ID(0x71, 1), BITMAP_ID(0x71, 2), BITMAP_ID(0x71, 3)},
    {BITMAP_ID(0x5B, 0), BITMAP_ID(0x5B, 1), BITMAP_ID(0x5B, 2), BITMAP_ID(0x5B, 3)},
    {BITMAP_ID(0x81, 0), BITMAP_ID(0x81, 1), BITMAP_ID(0x81, 2), BITMAP_ID(0x81, 3)},
    {BITMAP_ID(0x62, 0), BITMAP_ID(0x62, 1), BITMAP_ID(0x62, 2), BITMAP_ID(0x62, 3)},
    {BITMAP_ID(0x7A, 0), BITMAP_ID(0x7A, 1), BITMAP_ID(0x7A, 2), BITMAP_ID(0x7A, 3)},
    {BITMAP_ID(0x5D, 0), BITMAP_ID(0x5D, 1), BITMAP_ID(0x5D, 2), BITMAP_ID(0x5D, 3)},
    {BITMAP_ID(0x7C, 0), BITMAP_ID(0x7C, 1), BITMAP_ID(0x7C, 2), BITMAP_ID(0x7C, 3)},
    {BITMAP_ID(0x5C, 0), BITMAP_ID(0x5C, 1), BITMAP_ID(0x5C, 2), BITMAP_ID(0x5C, 3)},
    {BITMAP_ID(0x61, 0), BITMAP_ID(0x61, 1), BITMAP_ID(0x61, 2), BITMAP_ID(0x61, 3)},
    {BITMAP_ID(0x60, 0), BITMAP_ID(0x60, 1), BITMAP_ID(0x60, 2), BITMAP_ID(0x60, 3)},
    {BITMAP_ID(0x5E, 0), BITMAP_ID(0x5E, 1), BITMAP_ID(0x5E, 2), BITMAP_ID(0x5E, 3)},
    {BITMAP_ID(0x7F, 0), BITMAP_ID(0x7F, 1), BITMAP_ID(0x7F, 2), BITMAP_ID(0x7F, 3)},
    {BITMAP_ID(0x5F, 0), BITMAP_ID(0x5F, 1), BITMAP_ID(0x5F, 2), BITMAP_ID(0x5F, 3)},
    {BITMAP_ID(0x77, 0), BITMAP_ID(0x77, 1), BITMAP_ID(0x77, 2), BITMAP_ID(0x77, 3)},
    {BITMAP_ID(0x70, 0), BITMAP_ID(0x70, 1), BITMAP_ID(0x70, 2), BITMAP_ID(0x70, 3)},
    {BITMAP_ID(0x76, 0), BITMAP_ID(0x76, 1), BITMAP_ID(0x76, 2), BITMAP_ID(0x76, 3)},
    {BITMAP_ID(0x78, 0), BITMAP_ID(0x78, 1), BITMAP_ID(0x78, 2), BITMAP_ID(0x78, 3)},
    {BITMAP_ID(0x7D, 0), BITMAP_ID(0x7D, 1), BITMAP_ID(0x7D, 2), BITMAP_ID(0x7D, 3)},
    {BITMAP_ID(0x67, 0), BITMAP_ID(0x67, 1), BITMAP_ID(0x67, 2), BITMAP_ID(0x67, 3)},
    {BITMAP_ID(0x7B, 0), BITMAP_ID(0x7B, 1), BITMAP_ID(0x7B, 2), BITMAP_ID(0x7B, 3)},
    {BITMAP_ID(0x66, 0), BITMAP_ID(0x66, 1), BITMAP_ID(0x66, 2), BITMAP_ID(0x66, 3)},
};

/* .data 0x83380: the machine name logo of each pilot's machine (first image of its s_pilot_ctgrs
 * category, shown in the MACHINE panel). */
static const u32 s_machine_logos[PROFILE_PILOT_NUM] = {
    BITMAP_ID(0x4A, 0), BITMAP_ID(0x54, 0), BITMAP_ID(0x38, 0), BITMAP_ID(0x3E, 0), BITMAP_ID(0x37, 0),
    BITMAP_ID(0x55, 0), BITMAP_ID(0x30, 0), BITMAP_ID(0x35, 0), BITMAP_ID(0x3A, 0), BITMAP_ID(0x40, 0),
    BITMAP_ID(0x44, 0), BITMAP_ID(0x50, 0), BITMAP_ID(0x33, 0), BITMAP_ID(0x2E, 0), BITMAP_ID(0x31, 0),
    BITMAP_ID(0x4F, 0), BITMAP_ID(0x39, 0), BITMAP_ID(0x3D, 0), BITMAP_ID(0x4C, 0), BITMAP_ID(0x3F, 0),
    BITMAP_ID(0x48, 0), BITMAP_ID(0x52, 0), BITMAP_ID(0x45, 0), BITMAP_ID(0x53, 0), BITMAP_ID(0x3C, 0),
    BITMAP_ID(0x56, 0), BITMAP_ID(0x43, 0), BITMAP_ID(0x42, 0), BITMAP_ID(0x32, 0), BITMAP_ID(0x2F, 0),
    BITMAP_ID(0x34, 0), BITMAP_ID(0x36, 0), BITMAP_ID(0x4D, 0), BITMAP_ID(0x46, 0), BITMAP_ID(0x41, 0),
    BITMAP_ID(0x51, 0), BITMAP_ID(0x4E, 0), BITMAP_ID(0x47, 0), BITMAP_ID(0x3B, 0), BITMAP_ID(0x4B, 0),
    BITMAP_ID(0x49, 0),
};

/* The bitmap categories of the machine icons of the 41 machines (the categories of
 * s_machine_icons[0..40]), loaded and freed one by one by the prolog and the epilog.
 * port: the original makes one call per category with the number as an immediate. */
static const s32 s_icon_ctgrs[PROFILE_PILOT_NUM] = {
    0x65, 0x6D, 0x80, 0x58, 0x69, 0x75, 0x64, 0x74, 0x63, 0x6C, 0x5A, 0x6E, 0x82, 0x6B,
    0x79, 0x68, 0x6A, 0x59, 0x6F, 0x57, 0x72, 0x7E, 0x73, 0x71, 0x5B, 0x81, 0x62, 0x7A,
    0x5D, 0x7C, 0x5C, 0x61, 0x60, 0x5E, 0x7F, 0x5F, 0x77, 0x70, 0x76, 0x78, 0x7D,
};

/* .bss 0x0: the light work buffer of the module. */
static void* s_light_work;
/* .bss 0x4: the biography of each pilot (g_disc_texts_profile.bios[i]). */
static const ProfileBio* s_pilot_bios[PROFILE_PILOT_NUM];
/* .bss 0xA8: the machine texts of each pilot (g_disc_texts_profile.machines[i]). */
static const ProfileMachineText* s_machine_texts[PROFILE_PILOT_NUM];
/* .bss 0x14C / 0x150: the two event lists of the module. */
static EventList* s_tasks;
static EventList* s_tasks2;
/* .bss 0x154: the views the machine and the pilot are rendered in. */
static CarView s_views[PROFILE_VIEW_NUM];
/* .bss 0x21C: the submode to go to once the closing fade is over, -1: none. */
static s32 s_next_submode;
/* .bss 0x220: the machine models (the one of the pilot shown is loaded). */
static SelMachineModel s_machine_models[PROFILE_PILOT_NUM];
/* .bss 0xB060: the unlocked pilots in list order (PROFILE_PILOT_FIRST first) and their number. */
static s16 s_pilot_order[PROFILE_PILOT_NUM];
static s16 s_pilot_count;
/* .bss 0xB0B4: only ever cleared. */
s32 g_profile_unk_B0B4;
/* .bss 0xB0B8: the biographies word-wrapped for the text box (font_wrap_text). */
static ProfileBio s_bio_wrapped[PROFILE_PILOT_NUM];
/* .bss 0x860B8: the number of lines of the biography shown. */
static s16 s_bio_lines;
/* .bss 0x860C0 */
static ProfileScissor s_scissor;

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* Clamps to [0, 1]. */
static inline f32 profile_clamp01(f32 x) {
    if (x < 0.0f) {
        return 0.0f;
    }
    if (x > 1.0f) {
        return 1.0f;
    }
    return x;
}

/* Phases of the running animation: profile_anim_in goes from 0 to 1 during its first half,
 * profile_anim_out during its second half. */
static inline f32 profile_anim_in(void) {
    f32 half = (f32)g_profile_work.anim_end * 0.5f;

    return profile_clamp01((f32)g_profile_work.anim_time / half);
}

/* The second phase: 0 until the halfway point, then up to 1 at anim_end. */
static inline f32 profile_anim_out(void) {
    f32 half = (f32)g_profile_work.anim_end * 0.5f;

    return profile_clamp01(((f32)g_profile_work.anim_time - half) / half);
}

/* Starts a screen animation (PROFILE_ANIM_* `flags`) whose time goes from 0 by `step` to `end`. */
static inline void profile_anim_start(u32 flags, s16 step, s16 end) {
    g_profile_work.anim_flags = 0;
    g_profile_work.anim_flags |= PROFILE_ANIM_ACTIVE;
    g_profile_work.anim_flags |= flags;
    g_profile_work.anim_step = step;
    g_profile_work.anim_time = 0;
    g_profile_work.anim_end = end;
}

/* The number shown for a pilot: PROFILE_PILOT_FIRST is 00, the pilots before it count from 01. */
static inline s32 profile_pilot_number(s16 pilot) {
    if (pilot == PROFILE_PILOT_FIRST) {
        return 0;
    }
    if (pilot < PROFILE_PILOT_FIRST) {
        return pilot + 1;
    }
    return pilot;
}

/* The model set of a machine that the profile module shows.
 * port: the original indexes SelMachineModel.gmas with ProfileWork.model_size (0x80000000), whose
 * 32-bit product with the entry size wraps to 0; done explicitly here. */
static inline s32 profile_gma_slot(void) { return (s32)((u32)(g_profile_work.model_size * 12u) / 12u); }

/* The "DrawOrdSys" task: the 2D ordering table of font.c.
 * port: main_rel 0x545B8 is declared without the event argument; called through this wrapper. */
static void profile_draw_order_task(void* arg) {
    (void)arg;
    sprite_order_draw();
}

/* ---------------------------------------------------------------------------------------------- */
/* Module                                                                                         */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the driver hooks; the state is cleared (or kept with PROFILE_FLAG_KEEP, which
 * reopens the pilot's page); the task lists, lights, sounds, bitmaps and views. */
/* @orig profile 0x00000000 */
void profile_prolog(void) {
    s32 i;

    g_driver_module_frame = profile_frame;
    g_driver_module_tasks = profile_run_tasks;
    g_driver_scene_start = profile_scene_start;
    g_game_next_submode = SMD_PROFILE_MENU;
    if (!(g_profile_work.flags & PROFILE_FLAG_KEEP)) {
        mem_set_fast(&g_profile_work, 0, sizeof(g_profile_work));
        g_profile_work.player = g_race_setup.main_port;
        g_profile_work.language = (s16)g_language;
        g_profile_work.pilot = -1;
    } else {
        g_profile_work.flags &= ~PROFILE_FLAG_KEEP;
        g_game_next_submode = SMD_DRIVER_PROFILE;
    }
    for (i = 0; i < PROFILE_PILOT_NUM; i++) {
        s_pilot_bios[i] = &g_disc_texts_profile.bios[i];
    }
    for (i = 0; i < PROFILE_PILOT_NUM; i++) {
        s_machine_texts[i] = &g_disc_texts_profile.machines[i];
    }
    g_profile_work.load_state = PROFILE_LOAD_NONE;
    g_profile_work.model_size = 0x80000000u;
    g_profile_work.model_mask = 0xF0000000u;
    g_profile_work.load_call = -1;
    g_profile_work.load_func = profile_load_done;
    g_profile_work.load_arg = NULL;
    g_profile_work.pilot_car.load_slot = -1;
    g_profile_work.variant_cars[0].load_slot = -1;
    g_profile_work.variant_cars[1].load_slot = -1;
    fade_stop();
    screen2d_set_fade_alpha(0.0f);
    /* port: the console allocates 0x9BC bytes, EVENT_LIST_SIZE(0x20) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(PROFILE_TASK_NUM), s_file_name, 162);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(PROFILE_TASK_NUM), s_file_name, 163);
    event_init(s_tasks, PROFILE_TASK_NUM);
    event_init(s_tasks2, PROFILE_TASK_NUM);
    event_set_list(s_tasks);
    event_set_list(s_tasks2);
    event_add("DrawOrdSys", profile_draw_order_task, NULL, 14);
    s_light_work = alloc_malloc(g_main_heap, light_set_limits(0x20, 0x20, 0x40), s_file_name, 171);
    light_init(s_light_work);
    event_set_list(s_tasks2);
    event_add("LightMain", light_reset, s_light_work, 2);
    sound_open();
    for (i = 0; i < PROFILE_PILOT_NUM; i++) {
        bitmap_load_ctgr(s_icon_ctgrs[i]);
    }
    bitmap_load_ctgr(BITMAP_CTGR_SEL);
    bitmap_load_ctgr(BITMAP_CTGR_GAR);
    bitmap_load_ctgr(BITMAP_CTGR_PRO);
    game_load_extra_gma(1);
    for (i = 0; i < PROFILE_VIEW_NUM; i++) {
        car_view_init(&s_views[i], video_get_fb_width(), 480);
        car_view_alloc_tex(&s_views[i]);
    }
    profile_init_nop();
}

/* Module end: views, models, bitmaps, sounds and tasks are released, then the pending loads are
 * cancelled and waited for. */
/* @orig profile 0x000006E4 */
void profile_epilog(void) {
    s32 i;

    for (i = 0; i < PROFILE_VIEW_NUM; i++) {
        car_view_free_tex(&s_views[i]);
    }
    game_free_extra_gma(1);
    bitmap_unload_ctgr(BITMAP_CTGR_PRO);
    bitmap_unload_ctgr(BITMAP_CTGR_GAR);
    bitmap_unload_ctgr(BITMAP_CTGR_SEL);
    for (i = 0; i < PROFILE_PILOT_NUM; i++) {
        bitmap_unload_ctgr(s_icon_ctgrs[i]);
    }
    sound_close();
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    alloc_free(g_main_heap, s_light_work, s_file_name, 218);
    load_cancel_all();
    while (load_is_loading()) {
        load_update();
        pad_update();
        reset_check();
        VIWaitForRetrace();
    }
}

/* Driver hook: starts the scene g_game_submode (its update and exit functions go to the driver). */
/* @orig profile 0x00000910 */
void profile_scene_start(void) {
    const ProfileScene* scene = &s_scenes[g_game_submode - SMD_PROFILE_TOP];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* Driver hook, every frame: runs the screen animation; once nothing runs, leaves the module for
 * the menu or the movie mode when asked to. */
/* @orig profile 0x0000096C */
void profile_frame(void) {
    profile_anim_update();
    if (profile_is_busy()) {
        return;
    }
    if (fade_is_active()) {
        return;
    }
    if (g_profile_work.flags & PROFILE_FLAG_TO_SEL) {
        g_profile_work.flags &= ~PROFILE_FLAG_TO_SEL;
        g_game_next_mode = MD_SEL;
    } else if (g_profile_work.flags & PROFILE_FLAG_TO_MOVIE) {
        g_profile_work.flags &= ~PROFILE_FLAG_TO_MOVIE;
        g_game_next_mode = MD_MOVIE;
    }
}

/* Driver hook: runs the module's task lists. */
/* @orig profile 0x000009EC */
void profile_run_tasks(void) {
    event_set_list(s_tasks);
    event_run();
    debug_set_event_flag();
    event_set_list(s_tasks2);
    event_run();
}

/* Empty; called at the end of the module start (profile_prolog). */
/* @orig profile 0x00000A34 */
void profile_init_nop(void) {}

/* Whether input has to wait: a blocking screen animation or a fade runs. */
/* @orig profile 0x00000A38 */
BOOL profile_is_busy(void) {
    if (s_next_submode == -1) {
        fade_is_active(); /* the result is not used (as in the original) */
    }
    if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && !(g_profile_work.anim_flags & PROFILE_ANIM_NO_WAIT) &&
        !(g_profile_work.flags & PROFILE_FLAG_NO_WAIT)) {
        return TRUE;
    }
    return fade_is_active() != 0;
}

/* Advances the screen animation; it ends when its time reaches the end. */
/* @orig profile 0x00000AA8 */
void profile_anim_update(void) {
    ProfileWork* work = &g_profile_work;

    if (!(work->anim_flags & PROFILE_ANIM_ACTIVE)) {
        return;
    }
    work->anim_time += work->anim_step;
    if ((work->anim_step > 0 && work->anim_time >= work->anim_end) ||
        (work->anim_step < 0 && work->anim_time <= work->anim_end)) {
        work->anim_flags = 0;
    }
}

/* Load-request callback (load_func): the pilot model archives requested before it have loaded. */
/* @orig profile 0x00000B10 */
void profile_load_done(void* arg) {
    (void)arg;
    g_profile_work.load_state = PROFILE_LOAD_LOADED;
}

/* SMD_PROFILE_MENU: the character list. Lists the unlocked pilots (PROFILE_PILOT_FIRST first). */
/* @orig profile 0x00000B24 */
void profile_menu_init(void) {
    s16 count;
    s16 i;

    event_set_list(s_tasks2);
    fade_start(1, PROFILE_FADE_FRAMES, s_tasks2);
    g_profile_unk_B0B4 = 0;
    s_disp_task = event_add("ProfileMenuDisp", profile_menu_draw, NULL, 8);
    s_next_submode = -1;
    count = 0;
    if (progress_is_pilot_unlocked(PROFILE_PILOT_FIRST)) {
        s_pilot_order[count++] = PROFILE_PILOT_FIRST;
    }
    for (i = 0; i < PROFILE_PILOT_NUM; i++) {
        if (i != PROFILE_PILOT_FIRST && progress_is_pilot_unlocked(i)) {
            s_pilot_order[count++] = i;
        }
    }
    s_pilot_count = count;
    if (g_profile_work.pilot == -1) {
        g_profile_work.pilot = PROFILE_PILOT_DEFAULT;
    }
    profile_anim_start(PROFILE_ANIM_OPEN, 1, PROFILE_FADE_FRAMES);
    g_profile_work.color = 0;
    sound_bgm_play(g_sound_streams->adxt[0], 32);
}

/* SMD_PROFILE_MENU, every frame: A fades out to the pilot's page (SMD_DRIVER_PROFILE), B fades out
 * and leaves the module for the menu. */
/* @orig profile 0x00000CAC */
void profile_menu_update(void) {
    s16 result;

    /* Wait while a blocking screen animation or a fade runs. */
    if (profile_is_busy()) {
        return;
    }
    /* A scene was chosen and the fade has ended: switch to it. */
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    result = profile_menu_input();
    /* A or B: fade out. */
    if (result != 0) {
        fade_start(0, PROFILE_FADE_FRAMES, s_tasks2);
        g_profile_unk_B0B4 = 0;
    }
    /* B: leave for the menu once nothing runs. */
    if (result == -1) {
        g_profile_work.flags |= PROFILE_FLAG_TO_SEL;
    }
    /* A: the pilot's page next. */
    if (result == 1) {
        s_next_submode = SMD_DRIVER_PROFILE;
    }
}

/* End of SMD_PROFILE_MENU: removes the list's display event (ProfileMenuDisp) if it is still there. */
/* @orig profile 0x00000DC8 */
void profile_menu_exit(void) {
    if (s_disp_task != -1) {
        event_set_list(s_tasks2);
        event_kill(s_disp_task);
        s_disp_task = -1;
    }
}

/* The list: left / right move to the previous / next unlocked pilot; B leaves (-1), A opens the
 * pilot's page (1). */
/* @orig profile 0x00000E20 */
s16 profile_menu_input(void) {
    PadButtons* pad = &g_pad_buttons[g_profile_work.player];
    s16 dir = 0;
    s16 index;
    s16 i;
    s32 next;

    if ((pad->repeat & PAD_BUTTON_LEFT) || (pad->stick_repeat & PAD_STICK_LEFT)) {
        dir = -1;
    }
    if ((pad->repeat & PAD_BUTTON_RIGHT) || (pad->stick_repeat & PAD_STICK_RIGHT)) {
        dir++;
    }
    if (dir != 0) {
        sound_se_play(PROFILE_SE_CURSOR);
        if (dir < 0) {
            profile_anim_start(PROFILE_ANIM_LEFT | PROFILE_ANIM_NO_WAIT, dir, (s16)(dir * 5));
        } else {
            profile_anim_start(PROFILE_ANIM_RIGHT | PROFILE_ANIM_NO_WAIT, dir, (s16)(dir * 5));
        }
        index = 0; /* port: unset in the original if the pilot is not listed (it always is) */
        for (i = 0; i < PROFILE_PILOT_NUM; i++) {
            if (g_profile_work.pilot == s_pilot_order[i]) {
                index = i;
                break;
            }
        }
        do {
            next = index + dir;
            if (next > s_pilot_count - 1) {
                next = 0;
            } else if (next < 0) {
                next = s_pilot_count - 1;
            }
            index = (s16)next;
        } while (!progress_is_pilot_unlocked(s_pilot_order[index]));
        g_profile_work.pilot = s_pilot_order[index];
    }
    if (pad->pressed & PAD_BUTTON_B) {
        sound_se_play(PROFILE_SE_CANCEL);
        return -1;
    }
    if (pad->pressed & PAD_BUTTON_A) {
        sound_se_play(PROFILE_SE_DECIDE);
        return 1;
    }
    return 0;
}

/* SMD_DRIVER_PROFILE: a pilot's page. Word-wraps the biography for the text box, starts loading the
 * pilot models (profile_driver_update creates them), loads the machine model and the portraits and
 * starts the pilot's music (not when coming back from the machine viewer). */
/* @orig profile 0x00001038 */
void profile_driver_init(void) {
    char text[PROFILE_BIO_SIZE];
    CarModelParams params;
    SelMachineModel* model;
    s16 pilot;
    s16 kind;
    s16 i;

    /* Set up the text box font for the biography. */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.625f, 0.625f);
    switch (g_profile_work.language) {
        case PROFILE_LANG_ENGLISH:
            font_print_set_space_scale(0.5f);
            break;
        case PROFILE_LANG_JAPANESE:
            break;
    }
    /* Wrap the biography to 0xE4 pixels: with word wrap except in Japanese (kinsoku rules on in both). */
    if (g_profile_work.language == PROFILE_LANG_JAPANESE) {
        font_wrap_text(0, 0, 1, 0xE4, text, s_pilot_bios[g_profile_work.pilot]->text[g_profile_work.language]);
    } else {
        font_wrap_text(1, 0, 1, 0xE4, text, s_pilot_bios[g_profile_work.pilot]->text[g_profile_work.language]);
    }
    /* Store the wrapped biography and count its lines. */
    strcpy(s_bio_wrapped[g_profile_work.pilot].text[g_profile_work.language], text);
    g_profile_work.bio_line = 0;
    s_bio_lines = (s16)font_get_line_count(s_bio_wrapped[g_profile_work.pilot].text[g_profile_work.language]);

    /* Cancel the pending model loads, then request the pilot's model archives. */
    pilot = g_profile_work.pilot;
    kind = (s16)sel_machine_get_kind(pilot);
    if (g_profile_work.pilot_car.load_slot != -1) {
        load_cancel_request(g_profile_work.pilot_car.load_slot);
    }
    for (i = 0; i < PROFILE_VIEW_NUM; i++) {
        if (g_profile_work.variant_cars[i].load_slot != -1) {
            load_cancel_request(g_profile_work.variant_cars[i].load_slot);
        }
    }
    if (g_profile_work.load_call != -1) {
        load_cancel_request(g_profile_work.load_call);
    }
    g_profile_work.load_state = PROFILE_LOAD_NONE;
    g_profile_work.pilot_car.arc_path = sel_rob_arc_path(sel_machine_get_model(pilot), (s32)g_profile_work.model_size);
    g_profile_work.pilot_car.load_slot = (s16)load_request_file(g_profile_work.pilot_car.arc_path, 1);
    for (i = 0; i < kind; i++) {
        g_profile_work.variant_cars[i].arc_path =
            sel_rob_arc_path((s16)sel_machine_get_variant(pilot, i), (s32)g_profile_work.model_size);
        g_profile_work.variant_cars[i].load_slot = (s16)load_request_file(g_profile_work.variant_cars[i].arc_path, 1);
    }
    g_profile_work.load_state = PROFILE_LOAD_LOADING;
    /* profile_load_done (load_func) runs once these archives have loaded. */
    g_profile_work.load_call = (s16)load_request_call(g_profile_work.load_func, g_profile_work.load_arg);

    /* Fade in and add the page's display event. */
    event_set_list(s_tasks2);
    fade_start(1, PROFILE_FADE_FRAMES, s_tasks2);
    g_profile_unk_B0B4 = 0;
    s_disp_task = event_add("DriverProfileDisp", profile_driver_draw, NULL, 8);
    pilot = g_profile_work.pilot;
    s_next_submode = -1;
    /* Load the machine model for the pilot. */
    model = &s_machine_models[pilot];
    model->archive = car_model_load_from_archive(pilot, 0, 0, model);
    mem_set_fast(&params, 0, sizeof(params));
    params.machine = pilot;
    params.gma_mask = 0;
    params.color_mask = 15;
    params.player = pilot;
    archive_change_dir("vehicle/");
    car_model_load(&params, model);
    archive_change_dir("..");
    /* Give the machine model the textures of the chosen colour, then load the pilot's bitmaps. */
    avload_gma_init_textures(s_machine_models[g_profile_work.pilot].gmas[profile_gma_slot()].gma,
                             s_machine_models[g_profile_work.pilot].tex[g_profile_work.color]);
    car_gma_bind_common_tex(s_machine_models[g_profile_work.pilot].gmas[profile_gma_slot()].gma);
    bitmap_load_ctgr(s_pilot_ctgrs[g_profile_work.pilot]);

    /* Start the open animation and set the view cameras. */
    profile_anim_start(PROFILE_ANIM_OPEN, 1, PROFILE_FADE_FRAMES);
    g_profile_work.eye.x = 0.5f;
    g_profile_work.eye.y = -4.5f;
    g_profile_work.eye.z = -17.5f;
    g_profile_work.at.x = 0.5f;
    g_profile_work.at.y = 0.0f;
    g_profile_work.at.z = 0.0f;
    g_profile_work.rot_x = 330;
    g_profile_work.rot_y = 330;
    g_profile_work.pilot_eye.x = 0.0f;
    g_profile_work.pilot_eye.y = 0.5f;
    g_profile_work.pilot_eye.z = -2.9f;
    g_profile_work.pilot_at.x = 0.0f;
    g_profile_work.pilot_at.y = 0.5f;
    g_profile_work.pilot_at.z = 0.0f;
    s_views[1].fovy = 30.0f;
    /* Play the pilot's music unless coming back from the machine viewer. */
    if (g_game_prev_submode != SMD_MACHINE_PROFILE) {
        sound_bgm_play_pilot((u8)g_profile_work.pilot);
    }
}

/* Once the pilot archives are loaded (and two seconds have passed) creates the pilot models with
 * their "RobExec" tasks; then the page's input: B back to the list, X the machine viewer, Y the
 * pilot's ending movie (the movie mode with the script "BMPnn_0300", "movie/ending/<code>"). */
/* @orig profile 0x000014D4 */
void profile_driver_update(void) {
    s16 pilot = g_profile_work.pilot;
    s16 result;
    s32 motion;
    s16 i;

    /* Once the archives are in and two seconds have passed, build the pilot and variant models (wait
     * motion, "RobExec" tasks). */
    if (g_profile_work.load_state == PROFILE_LOAD_LOADED && (u32)g_submode_frame_count >= 120) {
        rob_create(&g_profile_work.pilot_car.car, sel_machine_get_model(pilot), g_profile_work.model_size,
                   g_profile_work.model_mask);
        motion = mot_name_list_find(g_profile_work.pilot_car.car.anim.motion->motions, s_wait_motions[0]);
        rob_anim_set(&g_profile_work.pilot_car.car, &g_profile_work.pilot_car.car.anim, (u16)motion);
        event_set_list(s_tasks);
        s_car_task = event_add("RobExec", rob_update, &g_profile_work.pilot_car.car, 8);
        for (i = 0; i < (s16)sel_machine_get_kind(pilot); i++) {
            rob_create(&g_profile_work.variant_cars[i].car, (s16)sel_machine_get_variant(pilot, i),
                       g_profile_work.model_size, g_profile_work.model_mask);
            rob_anim_set(&g_profile_work.variant_cars[i].car, &g_profile_work.variant_cars[i].car.anim, (u16)motion);
            event_set_list(s_tasks);
            s_rob_tasks[i] = event_add("RobExec", rob_update, &g_profile_work.variant_cars[i].car, 8);
        }
        profile_anim_start(PROFILE_ANIM_PILOT | PROFILE_ANIM_NO_WAIT, 1, 120);
        g_profile_work.load_state = PROFILE_LOAD_CREATED;
    }
    /* Wait while a blocking screen animation or a fade runs. */
    if (profile_is_busy()) {
        return;
    }
    /* A scene was chosen and the fade has ended: switch to it. */
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    result = profile_driver_input();
    /* B, X or Y: fade out with the closing animation. */
    if (result != 0) {
        fade_start(0, PROFILE_FADE_FRAMES, s_tasks2);
        profile_anim_start(PROFILE_ANIM_CLOSE, 1, PROFILE_FADE_FRAMES);
        g_profile_unk_B0B4 = 0;
    }
    if (result == -1) {
        s_next_submode = SMD_PROFILE_MENU;
    }
    if (result == 1) {
        s_next_submode = SMD_MACHINE_PROFILE;
    } else if (result == 2) {
        /* Y: set up the pilot's ending movie for the movie mode. */
        sprintf(g_movie_script[0], "BMP%02d_0300", profile_pilot_number(g_profile_work.pilot));
        sprintf(g_movie_script[1], "movie/ending/%s", g_pilot_codes[profile_pilot_number(g_profile_work.pilot)]);
        strcpy(g_movie_script[2], "end");
        g_main_state.movie_language = (u8)g_language;
        g_main_state.movie_ruby = 1;
        g_main_state.movie_background = 0;
        g_main_state.movie_mode = 0;
        g_main_state.movie_width = 640;
        g_main_state.movie_height = 336;
        g_main_state.movie_x = 0;
        g_main_state.movie_y = 0;
        g_main_state.movie_scale_x = 1.0f;
        g_main_state.movie_scale_y = 1.0f;
        g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_A | MAIN_MOVIE_SKIP_B | MAIN_MOVIE_SKIP_START;
        g_main_state.movie_overlay = 0;
        g_main_state.movie_pad = -1;
        g_main_state.movie_volume = -1;
        g_main_state.movie_skip_button = 0;
        g_main_state.movie_width = 320;
        g_main_state.movie_height = 240;
        g_main_state.movie_skip_buttons = MAIN_MOVIE_SKIP_B;
        g_main_state.movie_background = 1;
        g_profile_work.flags |= PROFILE_FLAG_TO_MOVIE;
    }
}

/* Removes the pilot models and their tasks, the portraits and the machine model. */
/* @orig profile 0x000018CC */
void profile_driver_exit(void) {
    s16 pilot;
    s16 i;

    if (s_disp_task != -1) {
        event_set_list(s_tasks2);
        event_kill(s_disp_task);
        s_disp_task = -1;
    }
    pilot = g_profile_work.pilot;
    if (g_profile_work.load_state == PROFILE_LOAD_CREATED) {
        rob_free(&g_profile_work.pilot_car.car);
        if (s_car_task != -1) {
            event_set_list(s_tasks);
            event_kill(s_car_task);
            s_car_task = -1;
        }
        for (i = 0; i < (s16)sel_machine_get_kind(pilot); i++) {
            rob_free(&g_profile_work.variant_cars[i].car);
            if (s_rob_tasks[i] != -1) {
                event_set_list(s_tasks);
                event_kill(s_rob_tasks[i]);
                s_rob_tasks[i] = -1;
            }
        }
        g_profile_work.load_state = PROFILE_LOAD_NONE;
    }
    bitmap_unload_ctgr(s_pilot_ctgrs[g_profile_work.pilot]);
    car_model_free_archive((s16)s_machine_models[g_profile_work.pilot].archive, &s_machine_models[g_profile_work.pilot]);
}

/* The page: B back (-1), X the machine viewer (1), Y the ending movie when unlocked (2); the analog L
 * / R triggers change the colour variant, up / down scroll the biography; the pilot models cycle
 * through their idle motions. */
/* @orig profile 0x00001A24 */
s16 profile_driver_input(void) {
    PadButtons* pad = &g_pad_buttons[g_profile_work.player];
    s16 dir = 0;
    s16 old_line;
    s16 max_line;
    s32 value;
    s32 motion;
    s16 i;

    if (pad->pressed & PAD_BUTTON_B) {
        sound_se_play(PROFILE_SE_CANCEL);
        return -1;
    }
    if (pad->pressed & PAD_BUTTON_X) {
        sound_se_play(PROFILE_SE_DECIDE);
        return 1;
    }
    if ((pad->pressed & PAD_BUTTON_Y) && progress_is_ending_movie_unlocked(g_profile_work.pilot) == 1) {
        sound_se_play(PROFILE_SE_DECIDE);
        return 2;
    }
    /* L / R (analog): the next / previous colour, wrapping around. */
    if (pad->stick_repeat & PAD_TRIGGER_L_ANALOG) {
        dir = 1;
    }
    if (pad->stick_repeat & PAD_TRIGGER_R_ANALOG) {
        dir--;
    }
    value = g_profile_work.color + dir;
    if (value > SEL_COLOR_NUM - 1) {
        value = 0;
    } else if (value < 0) {
        value = SEL_COLOR_NUM - 1;
    }
    g_profile_work.color = (s16)value;
    if (dir != 0) {
        sound_se_play(PROFILE_SE_CURSOR);
    }
    /* Up / down scroll the biography by one line (only when it has more than 10 lines; at most to its
     * line count - 10). */
    old_line = g_profile_work.bio_line;
    max_line = (s16)(s_bio_lines - 10);
    if (max_line > 0) {
        dir = 0;
        if ((pad->repeat & PAD_BUTTON_DOWN) || (pad->stick_repeat & PAD_STICK_DOWN)) {
            dir = 1;
        }
        if ((pad->repeat & PAD_BUTTON_UP) || (pad->stick_repeat & PAD_STICK_UP)) {
            dir--;
        }
        value = g_profile_work.bio_line + dir;
        if (value < 0) {
            value = 0;
        } else if (value > max_line) {
            value = max_line;
        }
        g_profile_work.bio_line = (s16)value;
    } else {
        g_profile_work.bio_line = 0;
    }
    /* A line change plays the cursor sound and, if no screen animation runs, starts the scroll animation. */
    if (old_line != g_profile_work.bio_line) {
        if (!(g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE)) {
            profile_anim_start(PROFILE_ANIM_SCROLL | PROFILE_ANIM_NO_WAIT, dir, (s16)(dir * 5));
        }
        sound_se_play(PROFILE_SE_CURSOR);
    }
    /* When the pilot model's motion has ended, all pilot models start the next of the 8 wait motions. */
    if (g_profile_work.load_state == PROFILE_LOAD_CREATED && rob_anim_is_done(&g_profile_work.pilot_car.car.anim)) {
        motion =
            mot_name_list_find(g_profile_work.pilot_car.car.anim.motion->motions, s_wait_motions[g_profile_work.wait_step]);
        rob_anim_set(&g_profile_work.pilot_car.car, &g_profile_work.pilot_car.car.anim, (u16)motion);
        for (i = 0; i < (s16)sel_machine_get_kind(g_profile_work.pilot); i++) {
            rob_anim_set(&g_profile_work.variant_cars[i].car, &g_profile_work.variant_cars[i].car.anim, (u16)motion);
        }
        g_profile_work.wait_step++;
        g_profile_work.wait_step &= 7;
    }
    return 0;
}

/* SMD_MACHINE_PROFILE: the machine viewer (the machine model alone, rotated and zoomed with the
 * sticks). */
/* @orig profile 0x00001D18 */
void profile_machine_init(void) {
    CarModelParams params;
    SelMachineModel* model;
    s16 pilot;

    event_set_list(s_tasks2);
    fade_start(1, PROFILE_FADE_FRAMES, s_tasks2);
    g_profile_unk_B0B4 = 0;
    s_disp_task = event_add("MachineProfileDisp", profile_machine_draw, NULL, 8);
    pilot = g_profile_work.pilot;
    s_next_submode = -1;
    g_profile_work.eye.x = 0.0f;
    g_profile_work.eye.y = 0.8784314f;
    g_profile_work.eye.z = -11.0f;
    g_profile_work.at.x = 0.0f;
    g_profile_work.at.y = 0.8784314f;
    g_profile_work.at.z = 0.0f;
    g_profile_work.rot_x = 330;
    g_profile_work.rot_y = 330;
    model = &s_machine_models[pilot];
    model->archive = car_model_load_from_archive(pilot, 0, 0, model);
    mem_set_fast(&params, 0, sizeof(params));
    params.machine = pilot;
    params.gma_mask = 0;
    params.color_mask = 15;
    params.player = pilot;
    archive_change_dir("vehicle/");
    car_model_load(&params, model);
    archive_change_dir("..");
    avload_gma_init_textures(s_machine_models[g_profile_work.pilot].gmas[profile_gma_slot()].gma,
                             s_machine_models[g_profile_work.pilot].tex[g_profile_work.color]);
    car_gma_bind_common_tex(s_machine_models[g_profile_work.pilot].gmas[profile_gma_slot()].gma);
    bitmap_load_ctgr(s_pilot_ctgrs[g_profile_work.pilot]);
    profile_anim_start(PROFILE_ANIM_OPEN, 1, PROFILE_FADE_FRAMES);
    g_profile_work.hide_text = 0;
}

/* SMD_MACHINE_PROFILE, every frame: B fades out (with the closing animation) back to the pilot's page
 * (SMD_DRIVER_PROFILE). */
/* @orig profile 0x00001F1C */
void profile_machine_update(void) {
    s16 result;

    /* Wait while a blocking screen animation or a fade runs. */
    if (profile_is_busy()) {
        return;
    }
    /* A scene was chosen and the fade has ended: switch to it. */
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    result = profile_machine_input();
    /* B (the only non-zero result): fade out with the closing animation. */
    if (result != 0) {
        fade_start(0, PROFILE_FADE_FRAMES, s_tasks2);
        profile_anim_start(PROFILE_ANIM_CLOSE, 1, PROFILE_FADE_FRAMES);
        g_profile_unk_B0B4 = 0;
    }
    /* Back to the pilot's page after the fade. */
    if (result == -1) {
        s_next_submode = SMD_DRIVER_PROFILE;
    }
}

/* End of SMD_MACHINE_PROFILE: removes the display event, unloads the pilot's bitmaps and frees the
 * machine model that profile_machine_init loaded. */
/* @orig profile 0x00002054 */
void profile_machine_exit(void) {
    if (s_disp_task != -1) {
        event_set_list(s_tasks2);
        event_kill(s_disp_task);
        s_disp_task = -1;
    }
    bitmap_unload_ctgr(s_pilot_ctgrs[g_profile_work.pilot]);
    car_model_free_archive((s16)s_machine_models[g_profile_work.pilot].archive, &s_machine_models[g_profile_work.pilot]);
}

/* The viewer: the control stick rotates the machine (degrees, wrapping at 0 / 360), the C stick
 * zooms, Z hides the texts, the analog L / R triggers change the colour variant, B goes back
 * (-1). */
/* @orig profile 0x000020F4 */
s16 profile_machine_input(void) {
    s16 dir = 0;
    s16 player = g_profile_work.player;
    s32 value;
    f32 z;

    value = g_profile_work.rot_y + g_pad_analog[player].stick_x / 20;
    if (value > 360) {
        value = 0;
    } else if (value < 0) {
        value = 360;
    }
    g_profile_work.rot_y = (s16)value;
    value = g_profile_work.rot_x + g_pad_analog[player].stick_y / 20;
    if (value > 360) {
        value = 0;
    } else if (value < 0) {
        value = 360;
    }
    g_profile_work.rot_x = (s16)value;
    z = g_profile_work.eye.z + g_pad_analog_f[player].substick_y * 0.5f;
    if (z < -30.0f) {
        z = -30.0f;
    } else if (z > -6.0f) {
        z = -6.0f;
    }
    g_profile_work.eye.z = z;
    if (g_pad_buttons[player].pressed & PAD_TRIGGER_Z) {
        sound_se_play(PROFILE_SE_CURSOR);
        g_profile_work.hide_text = (g_profile_work.hide_text != 1);
    }
    if (g_pad_buttons[player].stick_repeat & PAD_TRIGGER_L_ANALOG) {
        dir = 1;
    }
    if (g_pad_buttons[player].stick_repeat & PAD_TRIGGER_R_ANALOG) {
        dir--;
    }
    if (dir != 0) {
        value = g_profile_work.color + dir;
        if (value > SEL_COLOR_NUM - 1) {
            value = 0;
        } else if (value < 0) {
            value = SEL_COLOR_NUM - 1;
        }
        g_profile_work.color = (s16)value;
        sound_se_play(PROFILE_SE_CURSOR);
    }
    if (g_pad_buttons[player].pressed & PAD_BUTTON_B) {
        sound_se_play(PROFILE_SE_CANCEL);
        return -1;
    }
    return 0;
}

/* SMD_MOVIE_PROFILE: an information screen left with B. */
/* @orig profile 0x00002328 */
void profile_movie_init(void) {
    event_set_list(s_tasks2);
    fade_start(1, PROFILE_FADE_FRAMES, s_tasks2);
    g_profile_unk_B0B4 = 0;
    s_disp_task = event_add("MovieProfileDisp", profile_movie_draw, NULL, 8);
    s_next_submode = -1;
}

/* SMD_MOVIE_PROFILE, every frame: B fades out back to the pilot's page (SMD_DRIVER_PROFILE). */
/* @orig profile 0x000023A8 */
void profile_movie_update(void) {
    s16 result;

    /* Wait while a blocking screen animation or a fade runs. */
    if (profile_is_busy()) {
        return;
    }
    /* A scene was chosen and the fade has ended: switch to it. */
    if (s_next_submode != -1) {
        g_game_next_submode = (s16)s_next_submode;
        s_next_submode = -1;
        return;
    }
    result = profile_movie_input();
    /* B (the only non-zero result): fade out. */
    if (result != 0) {
        fade_start(0, PROFILE_FADE_FRAMES, s_tasks2);
        g_profile_unk_B0B4 = 0;
    }
    /* Back to the pilot's page after the fade. */
    if (result == -1) {
        s_next_submode = SMD_DRIVER_PROFILE;
    }
}

/* End of SMD_MOVIE_PROFILE: removes the display event (MovieProfileDisp) if it is still there. */
/* @orig profile 0x000024A4 */
void profile_movie_exit(void) {
    if (s_disp_task != -1) {
        event_set_list(s_tasks2);
        event_kill(s_disp_task);
        s_disp_task = -1;
    }
}

/* B: back (-1). */
/* @orig profile 0x000024FC */
s16 profile_movie_input(void) { return (g_pad_buttons[g_profile_work.player].pressed & PAD_BUTTON_B) ? -1 : 0; }

/* Vertex callback of the biography text and its arrows: limits the drawing to the text box. */
/* @orig profile 0x00002528 */
void profile_set_scissor(FontSprite* sprite, FontVertex* vertices) {
    (void)sprite;
    (void)vertices;
    gxutil_set_scissor(s_scissor.x, s_scissor.y, s_scissor.w, s_scissor.h);
}

/* ---------------------------------------------------------------------------------------------- */
/* Drawing                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* The bar at the top of a pilot's page: the pilot's name (and the Japanese name), the number and
 * the "♪" of the music (pushed right by 94 / 110 pixels on a wide screen). */
/* @orig profile 0x00002560 */
void profile_draw_name(s16 pilot) {
    FontSprite sprite;
    GXColor color;
    s16 shift = 0;
    s16 bar_shift = 0;
    s32 x;
    f32 width;

    /* On a wide screen the bar grows to both sides and the texts move outward (the name left, the number
     * and the note right). */
    if (prog_is_wide_screen()) {
        shift = 94;
        bar_shift = 110;
    }
    /* The bar in three parts of PROFILE_BMP_NAME_BAR: the first 8 columns stretched, columns 8-31, and
     * columns 32-39 stretched 20 times. */
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_NAME_BAR;
    sprite.x = (f32)-bar_shift;
    sprite.y = 20.0f;
    sprite.z = 10.0f;
    sprite.alpha = 0.6f;
    sprite_set_sub_image(&sprite, sprite.id, 0, 0, 8, (s16)bitmap_get_height(sprite.id));
    sprite.scale_x *= (456.0f + (f32)(bar_shift * 2)) * 0.125f;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_NAME_BAR;
    sprite.x = (f32)(bar_shift + 456);
    sprite.y = 20.0f;
    sprite.z = 10.0f;
    sprite.alpha = 0.6f;
    sprite_set_sub_image(&sprite, sprite.id, 8, 0, 24, (s16)bitmap_get_height(sprite.id));
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_NAME_BAR;
    sprite.x = (f32)(bar_shift + 480);
    sprite.y = 20.0f;
    sprite.z = 10.0f;
    sprite.alpha = 0.6f;
    sprite_set_sub_image(&sprite, sprite.id, 32, 0, 8, (s16)bitmap_get_height(sprite.id));
    sprite.scale_x *= 20.0f;
    sprite_put(&sprite);

    /* The pilot's name, large and slanted, in uppercase. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(1.4444444f, 1.4444444f);
    font_print_set_uppercase();
    font_print_set_alpha(1.0f);
    font_print_set_pos((f32)(24 - shift), 46.0f);
    /* Non-Japanese names sit a little lower. */
    if (g_profile_work.language != PROFILE_LANG_JAPANESE) {
        font_print_set_pos((f32)(24 - shift), 52.0f);
    }
    /* Pilot 9 is printed without forced uppercase. */
    if (pilot == 9) {
        font_print_clear_uppercase();
    }
    font_printf(g_pilot_names[sel_machine_get_model(pilot)]);
    /* In Japanese, the Japanese name in small print below it. */
    if (g_profile_work.language == PROFILE_LANG_JAPANESE) {
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_alpha(1.0f);
        font_print_set_pos((f32)(24 - shift), 71.0f);
        font_printf(g_pilot_names_jp[sel_machine_get_model(pilot)]);
    }

    /* The number label and the pilot's number in yellow. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(1.0f, 1.0f);
    font_print_set_uppercase();
    font_print_set_alpha(1.0f);
    font_print_set_z(5.0f);
    font_print_set_pos((f32)(shift + 616), 22.0f);
    color = (GXColor){0xFF, 0xFF, 0x00, 0x00};
    font_print_set_color(color);
    font_print_set_align(2);
    font_printf("%s%02d", s_texts[PROFILE_TXT_NO][g_profile_work.language], profile_pilot_number(pilot));

    /* The name again, small with a shadow, right-aligned. */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_shadow();
    font_print_set_alpha(1.0f);
    font_print_set_z(5.0f);
    x = shift + 624;
    font_print_set_pos((f32)x, 98.0f);
    font_print_set_align(2);
    switch (g_profile_work.language) {
        case PROFILE_LANG_JAPANESE:
            font_printf(g_pilot_names_jp[sel_machine_get_model(pilot)]);
            width = font_get_text_width(g_pilot_names_jp[sel_machine_get_model(pilot)]);
            font_print_set_pos((f32)x - width, 93.38824f);
            break;
        case PROFILE_LANG_ENGLISH:
        default:
            font_printf(g_pilot_names[sel_machine_get_model(pilot)]);
            width = font_get_text_width(g_pilot_names[sel_machine_get_model(pilot)]);
            font_print_set_pos((f32)x - width, 93.38824f);
            break;
    }
    /* The music note to the left of the name. */
    font_print_set_scale(0.76862746f, 0.76862746f);
    font_print("\x81\xF4" /* "♪" */);
}

/* The header of the character list: "NO." and "NAME" over the number and name of the pilot at the
 * cursor, in a panel that unfolds with the screen. */
/* @orig profile 0x00002B68 */
void profile_draw_list_header(s16 pilot) {
    FontSprite sprite;
    GXColor color;
    s32 height;
    f32 alpha;
    f32 in;
    f32 out;

    /* The panel's height and the number and name's opacity follow the open / close animation. */
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        in = profile_anim_in();
        out = profile_anim_out();
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            alpha = out;
            height = (s32)(32.0f + 28.0f * in);
        } else if (g_profile_work.anim_flags & PROFILE_ANIM_CLOSE) {
            alpha = 1.0f - in;
            height = (s32)(32.0f + 28.0f * (1.0f - out));
        } else {
            alpha = 1.0f;
            height = 60;
        }
    } else {
        height = 60;
        alpha = 1.0f;
    }
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_PANEL;
    sprite.x = 69.0f;
    sprite.y = 338.0f;
    sprite.z = 10.0f;
    sprite.alpha = 0.6f;
    sprite_put_frame_ex(&sprite, 504.0f, (f32)(s16)height, 5.0f, 5.0f, 24.0f, 8.0f);

    /* The "NO." and "NAME" labels in yellow. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(0.7777778f, 0.7777778f);
    font_print_set_uppercase();
    color = (GXColor){0xFF, 0xFF, 0x00, 0x00};
    font_print_set_color(color);
    font_print_set_pos(79.0f, 343.0f);
    font_print_set_z(5.0f);
    font_printf(s_texts[PROFILE_TXT_NO][g_profile_work.language]);
    font_print_set_pos(155.0f, 343.0f);
    font_printf(s_texts[PROFILE_TXT_NAME][g_profile_work.language]);

    /* The pilot's number and name; pilot 9 prints its name without uppercase. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(1.4444444f, 1.4444444f);
    font_print_set_uppercase();
    font_print_set_alpha(alpha);
    font_print_set_pos(79.0f, 365.0f);
    font_printf("%02d", profile_pilot_number(pilot));
    font_print_set_pos(155.0f, 365.0f);
    if (pilot == 9) {
        font_print_clear_uppercase();
    }
    font_printf(g_pilot_names[sel_machine_get_model(pilot)]);
}

/* The MACHINE panel at (x, y): its title and the logo of the machine's name (with the Japanese
 * language also the machine name as text). */
/* @orig profile 0x00002EEC */
void profile_draw_title(s16 pilot, s16 x, s16 y) {
    char name[0x40];
    FontSprite sprite;
    GXColor color;
    s32 height;
    f32 alpha;
    f32 in;
    f32 out;

    /* The panel's height and the logo's opacity follow the open / close animation. */
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        in = profile_anim_in();
        out = profile_anim_out();
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            alpha = out;
            height = (s32)(32.0f + 44.0f * in);
        } else if (g_profile_work.anim_flags & PROFILE_ANIM_CLOSE) {
            alpha = 1.0f - in;
            height = (s32)(32.0f + 44.0f * (1.0f - out));
        } else {
            alpha = 1.0f;
            height = 76;
        }
    } else {
        height = 76;
        alpha = 1.0f;
    }
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_PANEL;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = 1.0f;
    sprite.alpha = 0.6f;
    sprite_put_frame_ex(&sprite, 248.0f, (f32)(s16)height, 5.0f, 5.0f, 24.0f, 8.0f);

    /* The machine title in yellow, slanted. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(0.7777778f, 0.7777778f);
    font_print_set_uppercase();
    font_print_set_alpha(1.0f);
    font_print_set_pos((f32)(x + 10), (f32)(y + 5));
    color = (GXColor){0xFF, 0xFF, 0x00, 0x00};
    font_print_set_color(color);
    font_print_set_z(0.5f);
    font_printf(s_texts[PROFILE_TXT_MACHINE][g_profile_work.language]);

    /* The machine's logo, centred; 6 pixels lower when no Japanese name goes under it. */
    sprite = g_font_sprite_default;
    sprite.id = s_machine_logos[pilot];
    sprite.x = (f32)(x + 124);
    sprite.y = (f32)(y + 41);
    if (g_profile_work.language != PROFILE_LANG_JAPANESE) {
        sprite.y = sprite.y + 6.0f;
    }
    sprite.alpha = alpha;
    sprite.z = 0.5f;
    sprite.flags = PROFILE_SPRITE_CENTERED;
    sprite_put(&sprite);
    /* Japanese shows the machine name as text under the logo. */
    if (g_profile_work.language == PROFILE_LANG_JAPANESE) {
        font_print_reset();
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
        font_print_set_style(2);
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_align(9);
        font_print_set_pos((f32)(x + 124), (f32)(y + 64));
        font_print_set_alpha(alpha);
        font_print_set_z(0.5f);
        font_printf(car_get_display_name(pilot, g_profile_work.language, name));
    }
}

/* The PILOT DATA panel: the word-wrapped biography, clipped to the panel (profile_set_scissor),
 * scrolled by ProfileWork.bio_line with a smooth step, and the pulsing arrows when there is more
 * text above or below. */
/* @orig profile 0x00003340 */
void profile_draw_bio(s16 pilot) {
    FontSprite sprite;
    GXColor color;
    f32 scroll_y = (f32)(g_profile_work.bio_line * -22);
    f32 screen_scale;
    f32 scroll_t;
    f32 alpha;
    f32 pulse;
    f32 half;
    f32 in;
    f32 out;
    s16 shift = 0;
    s32 height;
    s32 x;

    /* On a wide screen the panel and its texts move 94 pixels left. */
    if (prog_is_wide_screen()) {
        shift = 94;
    }
    /* The clip box of the text; only its top is scaled to the XFB height. */
    screen_scale = (f32)video_get_xfb_height() / 480.0f;
    s_scissor.h = 206;
    s_scissor.w = 520;
    s_scissor.x = 0;
    s_scissor.y = (s16)(s32)(142.0f * screen_scale);
    /* Smooth the biography scroll while the scroll animation runs. */
    if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && (g_profile_work.anim_flags & PROFILE_ANIM_SCROLL)) {
        scroll_t = profile_clamp01((f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end);
        if (g_profile_work.anim_end > 0) {
            scroll_y = (f32)((g_profile_work.bio_line - 1) * -22) - 22.0f * scroll_t;
        } else {
            scroll_y = 22.0f * scroll_t + (f32)((g_profile_work.bio_line + 1) * -22);
        }
    } else {
        scroll_t = 1.0f;
    }
    /* The panel's height and the biography's opacity follow the open / close animation. */
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            half = (f32)g_profile_work.anim_end * 0.5f;
            in = profile_clamp01((f32)g_profile_work.anim_time / half);
            height = (s32)(32.0f + 236.0f * in);
            alpha = profile_clamp01(((f32)g_profile_work.anim_time - half) / half);
        } else if (g_profile_work.anim_flags & PROFILE_ANIM_CLOSE) {
            half = (f32)g_profile_work.anim_end * 0.5f;
            out = profile_clamp01(((f32)g_profile_work.anim_time - half) / half);
            height = (s32)(32.0f + 236.0f * (1.0f - out));
            alpha = 1.0f - profile_clamp01((f32)g_profile_work.anim_time / half);
        } else {
            alpha = 1.0f;
            height = 268;
        }
    } else {
        height = 268;
        alpha = 1.0f;
    }
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_PANEL;
    sprite.x = (f32)(24 - shift);
    sprite.y = 102.0f;
    sprite.z = 1.0f;
    sprite.alpha = 0.6f;
    sprite_put_frame_ex(&sprite, 248.0f, (f32)(s16)height, 5.0f, 5.0f, 24.0f, 8.0f);

    /* The PILOT DATA heading in yellow, slanted, in the current language. */
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(0.7777778f, 0.7777778f);
    font_print_set_uppercase();
    font_print_set_alpha(1.0f);
    x = 34 - shift;
    font_print_set_pos((f32)x, 107.0f);
    color = (GXColor){0xFF, 0xFF, 0x00, 0x00};
    font_print_set_color(color);
    font_print_set_z(0.5f);
    font_printf(s_texts[PROFILE_TXT_PILOT_DATA][g_profile_work.language]);

    /* The wrapped biography, clipped to the panel and scrolled by bio_line. */
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.625f, 0.625f);
    /* English: spaces at half width. */
    switch (g_profile_work.language) {
        case PROFILE_LANG_ENGLISH:
            font_print_set_space_scale(0.5f);
            break;
        case PROFILE_LANG_JAPANESE:
            break;
    }
    font_print_set_pos((f32)x, 141.0f + scroll_y);
    font_print_set_alpha(alpha);
    font_print_set_z(0.5f);
    font_print_set_vertex_func(profile_set_scissor);
    font_print_set_gap(0.0f, 7.0f);
    font_print(s_bio_wrapped[pilot].text[g_profile_work.language]);

    /* The upper arrow when there are lines above the shown part. */
    if (g_profile_work.bio_line != 0) {
        pulse = mathutil_sin((s16)(s32)(182.04445f * (180.0f * scroll_t)));
        if (g_profile_work.anim_end > 0) {
            pulse = 0.0f;
        }
        sprite = g_font_sprite_default;
        sprite.id = PROFILE_BMP_ARROW;
        sprite.x = (f32)(144 - shift);
        sprite.y = 134.0f;
        sprite.z = 0.1f;
        sprite.alpha = profile_clamp01(alpha - 0.5f * pulse);
        sprite.flags = PROFILE_SPRITE_CENTERED;
        sprite.scale_x *= 0.7529412f + 0.3f * pulse;
        sprite.scale_y *= 0.7529412f + 0.3f * pulse;
        sprite_set_sub_image(&sprite, sprite.id, 0, 0, 20, (s16)bitmap_get_height(sprite.id));
        sprite_put(&sprite);
    }
    /* The lower arrow when there are lines below the shown part. */
    if (s_bio_lines - 10 - g_profile_work.bio_line > 0) {
        pulse = mathutil_sin((s16)(s32)(182.04445f * (180.0f * scroll_t)));
        if (g_profile_work.anim_end < 0) {
            pulse = 0.0f;
        }
        sprite = g_font_sprite_default;
        sprite.id = PROFILE_BMP_ARROW;
        sprite.x = (f32)(144 - shift);
        sprite.y = 360.0f;
        sprite.z = 0.1f;
        sprite.alpha = profile_clamp01(alpha - 0.5f * pulse);
        sprite.flags = PROFILE_SPRITE_CENTERED;
        sprite.scale_x *= 0.7529412f + 0.3f * pulse;
        sprite.scale_y *= 0.7529412f + 0.3f * pulse;
        sprite_set_sub_image(&sprite, sprite.id, 20, 0, 20, (s16)bitmap_get_height(sprite.id));
        sprite_put(&sprite);
    }
}

/* The letter code of a grade 0..5 for main_rel 0x14EE00 (other values keep `prev`, as the original
 * leaves its variable unchanged). */
static inline s16 profile_grade_code(s32 grade, s16 prev) {
    switch (grade) {
        case 0:
            return 1;
        case 1:
            return 1;
        case 2:
            return 3;
        case 3:
            return 5;
        case 4:
            return 7;
        case 5:
            return 9;
    }
    return prev;
}

/* The machine data panel, right-aligned to x with its bottom at y: maker, engine, weight and the
 * body / boost / grip grades. */
/* @orig profile 0x00003BCC */
void profile_draw_machine_data(s16 pilot, s16 x, s16 y) {
    char grade_text[0x20];
    FontSprite sprite;
    GXColor color;
    const ProfileMachineText* texts;
    s16 shift = 0;
    s16 code;
    s32 height;
    f32 w;
    f32 label_w;
    f32 value_w;
    f32 width;
    f32 alpha;
    f32 half;
    f32 in;
    f32 out;
    f32 left;
    f32 top;

    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    /* Measure the longest label so the label column fits. */
    w = font_get_text_width(s_texts[PROFILE_TXT_ENGINE][g_profile_work.language]);
    if (font_get_text_width(s_texts[PROFILE_TXT_MADE_BY][g_profile_work.language]) > w) {
        label_w = font_get_text_width(s_texts[PROFILE_TXT_MADE_BY][g_profile_work.language]);
    } else {
        label_w = font_get_text_width(s_texts[PROFILE_TXT_ENGINE][g_profile_work.language]);
    }
    if (label_w <= font_get_text_width(s_texts[PROFILE_TXT_WEIGHT][g_profile_work.language])) {
        label_w = font_get_text_width(s_texts[PROFILE_TXT_WEIGHT][g_profile_work.language]);
    }
    if (label_w <= font_get_text_width(s_texts[PROFILE_TXT_BODY][g_profile_work.language])) {
        label_w = font_get_text_width(s_texts[PROFILE_TXT_BODY][g_profile_work.language]);
    }
    if (label_w <= font_get_text_width(s_texts[PROFILE_TXT_BOOST][g_profile_work.language])) {
        label_w = font_get_text_width(s_texts[PROFILE_TXT_BOOST][g_profile_work.language]);
    }
    if (label_w <= font_get_text_width(s_texts[PROFILE_TXT_GRIP][g_profile_work.language])) {
        label_w = font_get_text_width(s_texts[PROFILE_TXT_GRIP][g_profile_work.language]);
    }
    /* The value column fits the longest of maker, engine and "1000kg". */
    w = font_get_text_width(s_machine_texts[pilot]->engine[g_profile_work.language]);
    if (font_get_text_width(s_machine_texts[pilot]->maker[g_profile_work.language]) > w) {
        value_w = font_get_text_width(s_machine_texts[pilot]->maker[g_profile_work.language]);
    } else {
        value_w = font_get_text_width(s_machine_texts[pilot]->engine[g_profile_work.language]);
    }
    if (value_w <= font_get_text_width("1000kg")) {
        value_w = font_get_text_width("1000kg");
    }
    /* Shift the panel right on wide screens. */
    if (prog_is_wide_screen()) {
        shift = 94;
    }
    /* The panel width from the widest label and value. */
    width = 10.0f + (10.0f + (19.0f + (label_w + value_w)));
    /* The panel height and the text opacity follow the open / close animation. */
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            /* Opening: the panel grows and the text fades in. */
            half = (f32)g_profile_work.anim_end * 0.5f;
            in = profile_clamp01((f32)g_profile_work.anim_time / half);
            height = (s32)(17.0f + 75.0f * in);
            alpha = profile_clamp01(((f32)g_profile_work.anim_time - half) / half);
        } else if (g_profile_work.anim_flags & PROFILE_ANIM_CLOSE) {
            /* Closing: the panel shrinks and the text fades out. */
            half = (f32)g_profile_work.anim_end * 0.5f;
            out = profile_clamp01(((f32)g_profile_work.anim_time - half) / half);
            height = (s32)(17.0f + 75.0f * (1.0f - out));
            alpha = 1.0f - profile_clamp01((f32)g_profile_work.anim_time / half);
        } else {
            height = (s32)92.0f;
            alpha = 1.0f;
        }
    } else {
        height = (s32)92.0f;
        alpha = 1.0f;
    }
    sprite = g_font_sprite_default;
    left = (f32)x - width;
    top = (f32)y - 92.0f;
    sprite.id = PROFILE_BMP_DATA_PANEL;
    sprite.x = (f32)shift + left;
    sprite.y = top;
    sprite.z = 10.0f;
    sprite_put_frame(&sprite, width, (f32)(s16)height, 8.0f, 8.0f);

    font_print_set_alpha(alpha);
    top = 10.0f + top;
    left = 10.0f + left;
    font_print_set_pos((f32)shift + left, top);
    /* Left column: the row labels. */
    font_printf("%s\n", s_texts[PROFILE_TXT_MADE_BY][g_profile_work.language]);
    font_printf("%s\n", s_texts[PROFILE_TXT_ENGINE][g_profile_work.language]);
    font_printf("%s\n", s_texts[PROFILE_TXT_WEIGHT][g_profile_work.language]);
    font_printf("%s\n", s_texts[PROFILE_TXT_BODY][g_profile_work.language]);
    font_printf("%s\n", s_texts[PROFILE_TXT_BOOST][g_profile_work.language]);
    font_printf("%s\n", s_texts[PROFILE_TXT_GRIP][g_profile_work.language]);
    /* Right column: the machine's maker, engine and weight. */
    font_print_set_pos((f32)shift + (19.0f + (label_w + left)), top);
    texts = s_machine_texts[pilot];
    font_printf("%s\n", texts->maker[g_profile_work.language]);
    font_printf("%s\n", texts->engine[g_profile_work.language]);
    font_printf("%4dkg\n", (s16)(s32)g_sel_machine_params[pilot].stats[CAR_PARAM_WEIGHT]);
    /* Grade letters in yellow. */
    color = (GXColor){0xFF, 0xFF, 0x00, 0x00};
    font_print_set_color(color);
    /* The body, boost and grip grades as letters (A..E). */
    code = 0; /* port: unset in the original before the first grade (the data has only 0..5) */
    code = profile_grade_code(g_sel_machine_grades[pilot][SEL_GRADE_BODY], code);
    font_printf("%s\n", sel_get_grade_name(code, grade_text, g_profile_work.language));
    code = profile_grade_code(g_sel_machine_grades[pilot][SEL_GRADE_BOOST], code);
    font_printf("%s\n", sel_get_grade_name(code, grade_text, g_profile_work.language));
    code = profile_grade_code(g_sel_machine_grades[pilot][SEL_GRADE_GRIP], code);
    font_printf("%s\n", sel_get_grade_name(code, grade_text, g_profile_work.language));
}

/* One entry of the character list at (x, y) and depth z: its frame (four mirrored quarters), the
 * machine icon in the colour variant shown, the two-digit number and the name (its special
 * characters mapped to the glyphs of font 9, squeezed to 70 pixels), all clipped to the list. */
/* @orig profile 0x00004490 */
void profile_draw_list_entry(s16 pilot, s16 x, s16 y, s16 z, f32 alpha, f32 scale, f32 icon_scale) {
    char name[0x40];
    FontSprite sprite;
    GXColor color;
    char* out;
    s32 number;
    s16 digit;
    s16 i;
    u32 c;
    f32 digit_y;
    f32 squeeze;

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LIST_FRAME;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_END);
    sprite.vertex_func = profile_set_scissor;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LIST_FRAME;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_U | SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_END);
    sprite.vertex_func = profile_set_scissor;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LIST_FRAME;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_V | SPRITE_ALIGN(SPRITE_ALIGN_END, SPRITE_ALIGN_START);
    sprite.vertex_func = profile_set_scissor;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LIST_FRAME;
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_FLAG_FLIP_U | SPRITE_FLAG_FLIP_V |
                   SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_START);
    sprite.vertex_func = profile_set_scissor;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.scale_x *= 0.75f;
    sprite.scale_y *= 0.75f;
    sprite.id = s_machine_icons[sel_machine_get_model(pilot)][g_profile_work.color];
    sprite.x = (f32)x;
    sprite.y = (f32)y;
    sprite.z = (f32)(z - 1);
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | PROFILE_SPRITE_CENTERED;
    sprite.vertex_func = profile_set_scissor;
    sprite.scale_x *= icon_scale;
    sprite.scale_y *= icon_scale;
    sprite_put(&sprite);

    number = profile_pilot_number(pilot);
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LIST_DIGITS;
    sprite.x = (f32)x - 37.0f * scale;
    digit_y = (f32)y - 74.0f * scale;
    sprite.y = digit_y;
    sprite.z = (f32)z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_START);
    sprite.vertex_func = profile_set_scissor;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite_grid_set(0, 0, 12, 16, 10, 1);
    digit = (s16)(number / 10);
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(digit % 10), (s16)(digit / 10));
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LIST_DIGITS;
    sprite.x = (f32)x - 26.0f * scale;
    sprite.y = digit_y;
    sprite.z = (f32)z;
    sprite.alpha = alpha;
    sprite.flags = SPRITE_FLAG_VERTEX_FUNC | SPRITE_ALIGN(SPRITE_ALIGN_START, SPRITE_ALIGN_START);
    sprite.vertex_func = profile_set_scissor;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x *= scale;
    sprite.scale_y *= scale;
    sprite_grid_set(0, 0, 12, 16, 10, 1);
    digit = (s16)(number % 10);
    sprite_set_grid_cell(&sprite, sprite.id, (s16)(digit % 10), (s16)(digit / 10));
    sprite_put(&sprite);

    font_print_reset();
    font_print_set_font(9);
    font_print_set_align(1);
    font_print_set_pos((f32)x, (f32)y + 63.0f * scale);
    font_print_set_z((f32)z);
    font_print_set_uppercase();
    font_print_set_alpha(alpha);
    color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    font_print_set_color(color);
    font_print_set_vertex_func(profile_set_scissor);
    out = name;
    for (i = 0; (u32)i < strlen(g_pilot_names[sel_machine_get_model(pilot)]); i++) {
        c = (u8)g_pilot_names[sel_machine_get_model(pilot)][i];
        if (c == '&') {
            *out = '_';
        } else if (c == 0x8145u) {
            /* "・" written as a character constant: a single byte never matches (as in the original) */
            *out = '^';
        } else if (c == '-') {
            *out = '\\';
        } else if (c == '.') {
            *out = '[';
        } else {
            *out = (char)c;
        }
        out++;
    }
    name[i] = '\0';
    if (70.0f / font_get_line_width(name) >= 1.0f) {
        squeeze = 1.0f;
    } else {
        squeeze = 70.0f / font_get_line_width(name);
    }
    font_print_set_scale(squeeze, 1.0f);
    font_printf("%s\n", name);
}

/* The "ProfileMenuDisp" task: the character list. The clip box of the list, the background bands
 * (pulsing while the list moves), the entry of the pilot at the cursor and up to three neighbours
 * on each side (one when fewer than five pilots are unlocked) sliding and fading with the cursor and
 * the opening animation, the title and the header of the pilot at the cursor. */
/* @orig profile 0x00004E90 */
void profile_menu_draw(void* arg) {
    FontSprite sprite;
    GXColor color;
    f32 screen_scale;
    f32 t;
    f32 pulse;
    f32 grow;
    f32 center_alpha;
    f32 center_scale;
    f32 center_icon;
    f32 pos;
    f32 x_off;
    f32 alpha;
    f32 scale;
    f32 icon;
    s16 slide; /* sign-extended from 16 bits at every use in the original */
    s32 next;
    s16 pilot;
    s16 index;
    s16 n;
    s16 i;

    (void)arg;
    screen_scale = (f32)video_get_xfb_height() / 480.0f;
    if (prog_is_wide_screen()) {
        s_scissor.w = 373;
        if (progress_count_unlocked_pilots() < 5) {
            s_scissor.w = 220;
        }
    } else {
        s_scissor.w = 520;
        if (progress_count_unlocked_pilots() < 5) {
            s_scissor.w = 290;
        }
    }
    s_scissor.h = 201;
    s_scissor.y = (s16)(s32)((216.0f - (f32)s_scissor.h * 0.5f) * screen_scale);
    s_scissor.x = (s16)(s32)(320.0f - (f32)s_scissor.w * 0.5f);

    if (!(g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) || !(g_profile_work.anim_flags & PROFILE_ANIM_OPEN)) {
        sprite = g_font_sprite_default;
        sprite.id = PROFILE_BMP_LIST_BAND;
        sprite.x = 320.0f;
        sprite.y = 122.0f;
        sprite.z = 200.0f;
        sprite.flags = SPRITE_FLAG_FLIP_V | PROFILE_SPRITE_CENTERED;
        sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) &&
            (g_profile_work.anim_flags & (PROFILE_ANIM_RIGHT | PROFILE_ANIM_LEFT))) {
            pulse = mathutil_sin(
                (s16)(s32)(182.04445f * (180.0f * ((f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end))));
            grow = 1.0f + 0.5f * pulse;
            sprite.alpha = 1.0f - 0.5f * pulse;
            sprite.scale_x *= grow;
            sprite.scale_y *= grow;
        }
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = PROFILE_BMP_LIST_BAND;
        sprite.x = 320.0f;
        sprite.y = 304.0f;
        sprite.z = 200.0f;
        sprite.flags = PROFILE_SPRITE_CENTERED;
        sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) &&
            (g_profile_work.anim_flags & (PROFILE_ANIM_RIGHT | PROFILE_ANIM_LEFT))) {
            pulse = mathutil_sin(
                (s16)(s32)(182.04445f * (180.0f * ((f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end))));
            grow = 1.0f + 0.5f * pulse;
            sprite.alpha = 1.0f - 0.5f * pulse;
            sprite.scale_x *= grow;
            sprite.scale_y *= grow;
        }
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = PROFILE_BMP_LIST_SIDE;
        sprite.x = 40.0f;
        sprite.y = 216.0f;
        sprite.z = 200.0f;
        sprite.flags = SPRITE_FLAG_FLIP_U | PROFILE_SPRITE_CENTERED;
        sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) &&
            (g_profile_work.anim_flags & (PROFILE_ANIM_RIGHT | PROFILE_ANIM_LEFT))) {
            pulse = mathutil_sin(
                (s16)(s32)(182.04445f * (180.0f * ((f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end))));
            grow = 1.0f + 0.3f * pulse;
            sprite.alpha = 1.0f - 0.5f * pulse;
            sprite.scale_x *= grow;
            sprite.scale_y *= grow;
        }
        sprite_put(&sprite);

        sprite = g_font_sprite_default;
        sprite.id = PROFILE_BMP_LIST_SIDE;
        sprite.x = 600.0f;
        sprite.y = 216.0f;
        sprite.z = 200.0f;
        sprite.flags = PROFILE_SPRITE_CENTERED;
        sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) &&
            (g_profile_work.anim_flags & (PROFILE_ANIM_RIGHT | PROFILE_ANIM_LEFT))) {
            pulse = mathutil_sin(
                (s16)(s32)(182.04445f * (180.0f * ((f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end))));
            grow = 1.0f + 0.3f * pulse;
            sprite.alpha = 1.0f - 0.5f * pulse;
            sprite.scale_x *= grow;
            sprite.scale_y *= grow;
        }
        sprite_put(&sprite);
    }

    /* the entry at the cursor (while the list moves: the one it moves away from, see below) */
    center_scale = 1.0f;
    slide = 0;
    center_icon = 1.0f;
    center_alpha = 1.0f;
    index = 0;                    /* port: unset in the original if the pilot is not listed (it always is) */
    pilot = g_profile_work.pilot; /* port: unset in the original during other animations (none runs here) */
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            center_alpha *= t;
            pilot = g_profile_work.pilot;
        } else if (g_profile_work.anim_flags & (PROFILE_ANIM_RIGHT | PROFILE_ANIM_LEFT)) {
            center_scale -= 0.100000024f * t;
            center_alpha -= 0.5f * t;
            center_icon -= 0.33999997f * t;
            for (i = 0; i < PROFILE_PILOT_NUM; i++) {
                if (g_profile_work.pilot == s_pilot_order[i]) {
                    index = i;
                    break;
                }
            }
            /* the neighbour the list moves away from (the result is not used: the entries below are
             * placed around the pilot at the cursor again, as in the original) */
            if (g_profile_work.anim_flags & PROFILE_ANIM_RIGHT) {
                pilot = g_profile_work.pilot;
                slide = (s16)(s32)(-102.0f * t);
                do {
                    next = index - 1;
                    if (next > s_pilot_count - 1) {
                        next = 0;
                    } else if (next < 0) {
                        next = s_pilot_count - 1;
                    }
                    index = (s16)next;
                } while (!progress_is_pilot_unlocked(s_pilot_order[index]));
            } else if (g_profile_work.anim_flags & PROFILE_ANIM_LEFT) {
                pilot = g_profile_work.pilot;
                slide = (s16)(s32)(102.0f * t);
                do {
                    next = index + 1;
                    if (next > s_pilot_count - 1) {
                        next = 0;
                    } else if (next < 0) {
                        next = s_pilot_count - 1;
                    }
                    index = (s16)next;
                } while (!progress_is_pilot_unlocked(s_pilot_order[index]));
            }
        }
    } else {
        pilot = g_profile_work.pilot;
    }
    pos = 0.0f;
    for (i = 0; i < PROFILE_PILOT_NUM; i++) {
        if (pilot == s_pilot_order[i]) {
            index = i;
            break;
        }
    }
    profile_draw_list_entry(pilot, (s16)(s32)(320.0f + (f32)slide), 216, 200, center_alpha, center_scale, center_icon);

    /* the neighbours on the left */
    pos -= 1.0f;
    scale = 0.9f;
    alpha = 0.5f;
    x_off = 102.0f * pos;
    icon = 0.66f;
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            x_off *= t;
            alpha *= t;
        } else if (g_profile_work.anim_flags & PROFILE_ANIM_LEFT) {
            alpha += 0.5f * t;
            scale += 0.100000024f * t;
            icon += 0.33999997f * t;
        }
    }
    n = (s16)(index - 1);
    if (n < 0) {
        n = (s16)(n + s_pilot_count);
    }
    profile_draw_list_entry(s_pilot_order[n], (s16)(s32)((320.0f + x_off) + (f32)slide), 216, 210, alpha, scale, icon);
    if (progress_count_unlocked_pilots() >= 5) {
        pos -= 1.0f;
        alpha = 0.5f;
        icon = 0.66f;
        x_off = 102.0f * pos;
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && (g_profile_work.anim_flags & PROFILE_ANIM_OPEN)) {
            t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
            x_off *= t;
            alpha *= t;
        }
        n = (s16)(index - 2);
        if (n < 0) {
            n = (s16)(n + s_pilot_count);
        }
        profile_draw_list_entry(s_pilot_order[n], (s16)(s32)((320.0f + x_off) + (f32)slide), 216, 220, alpha, 0.9f,
                                0.66f);
        pos -= 1.0f;
        x_off = 102.0f * pos;
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && (g_profile_work.anim_flags & PROFILE_ANIM_OPEN)) {
            t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
            x_off *= t;
            alpha *= t;
        }
        n = (s16)(index - 3);
        if (n < 0) {
            n = (s16)(n + s_pilot_count);
        }
        profile_draw_list_entry(s_pilot_order[n], (s16)(s32)((320.0f + x_off) + (f32)slide), 216, 220, alpha, 0.9f,
                                0.66f);
    }

    /* the neighbours on the right (icon keeps its value from the left side unless the list moves
     * right, as in the original) */
    pos = 1.0f;
    scale = 0.9f;
    alpha = 0.5f;
    x_off = 102.0f;
    if (g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) {
        t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
        if (g_profile_work.anim_flags & PROFILE_ANIM_OPEN) {
            x_off *= t;
            alpha *= t;
        } else if (g_profile_work.anim_flags & PROFILE_ANIM_RIGHT) {
            alpha += 0.5f * t;
            scale += 0.100000024f * t;
            icon = 0.66f + 0.33999997f * t;
        }
    }
    n = (s16)(index + 1);
    if (n > s_pilot_count - 1) {
        n = (s16)(n - s_pilot_count);
    }
    profile_draw_list_entry(s_pilot_order[n], (s16)(s32)((320.0f + x_off) + (f32)slide), 216, 210, alpha, scale, icon);
    if (progress_count_unlocked_pilots() >= 5) {
        pos += 1.0f;
        alpha = 0.5f;
        x_off = 102.0f * pos;
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && (g_profile_work.anim_flags & PROFILE_ANIM_OPEN)) {
            t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
            x_off *= t;
            alpha *= t;
        }
        n = (s16)(index + 2);
        if (n > s_pilot_count - 1) {
            n = (s16)(n - s_pilot_count);
        }
        profile_draw_list_entry(s_pilot_order[n], (s16)(s32)((320.0f + x_off) + (f32)slide), 216, 220, alpha, 0.9f,
                                0.66f);
        pos += 1.0f;
        x_off = 102.0f * pos;
        if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && (g_profile_work.anim_flags & PROFILE_ANIM_OPEN)) {
            t = (f32)g_profile_work.anim_time / (f32)g_profile_work.anim_end;
            x_off *= t;
            alpha *= t;
        }
        n = (s16)(index + 3);
        if (n > s_pilot_count - 1) {
            n = (s16)(n - s_pilot_count);
        }
        profile_draw_list_entry(s_pilot_order[n], (s16)(s32)((320.0f + x_off) + (f32)slide), 216, 220, alpha, 0.9f,
                                0.66f);
    }

    sel_disp_title_bar_full(s_texts[PROFILE_TXT_SELECT_PILOT][g_profile_work.language]);
    font_print_reset();
    font_print_set_font(5);
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_vertex_func(sprite_vtx_slant);
    font_print_set_vertex_param(5.0f);
    font_print_set_scale(0.8888889f, 0.8888889f);
    font_print_set_uppercase();
    font_print_set_pos(69.0f, 79.0f);
    color = (GXColor){0x00, 0xFF, 0xFF, 0x00}; /* cyan (.rodata 0x190), unlike the yellow headings of the pages */
    font_print_set_color(color);
    font_print_set_alpha(1.0f);
    font_printf(s_texts[PROFILE_TXT_CHARACTER_LIST][g_profile_work.language]);
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_LINE;
    sprite.x = 69.0f;
    sprite.y = 95.0f;
    sprite.z = 10.0f;
    sprite.color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
    sprite.scale_x = 504.0f / (f32)bitmap_get_width(PROFILE_BMP_LINE);
    sprite.alpha = 0.6f;
    sprite.scale_y = 2.0f / (f32)bitmap_get_height(sprite.id);
    sprite_put(&sprite);
    sel_disp_bg(1);
    sel_disp_frame();
    sel_disp_help(0x28000000);
    sprite = g_font_sprite_default;
    sprite.id = PROFILE_BMP_TITLE_BAR;
    sprite.x = 47.0f;
    sprite.y = 16.0f;
    sprite.z = 10.0f;
    sprite_put(&sprite);
    profile_draw_list_header(g_profile_work.pilot);
}

/* The spare matrix of the mathutil block (g_mtxa + 0x60 on the console). */
static inline MtxPtr profile_spare_mtx(void) { return (MtxPtr)(void*)mathutil_scratch()->spare_mtx; }

/* View callback of the pilot's page: the machine, turning by itself (one degree per frame) and
 * tilted by ProfileWork.rot_x. */
/* @orig profile 0x00005F18 */
s32 profile_driver_view_draw(void* arg) {
    ProfileWork* work = arg;

    mathutil_mtxA_from_lookat_roll(&work->eye, &work->at, 0);
    mathutil_mtxA_to_mtxB();
    light_load_single(&g_light_menu_desc);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_x((s16)(s32)(182.04445f * (f32)work->rot_x));
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)((u32)g_frame_counter % 360u)));
    mathutil_mtxA_scale_s(2.0f);
    mathutil_mtxA_to_mtx(profile_spare_mtx());
    mathutil_mtxA_from_mtxB_mult_mtx(profile_spare_mtx());
    gxutil_load_mtxa();
    car_model_draw(&s_machine_models[work->pilot], 0, &s_machine_models[work->pilot], 0, (u8)g_profile_work.color, 1.0f);
    return 0;
}

/* View callback of the pilot: the pilot model and its extra models at the origin, in the colour
 * variant shown. */
/* @orig profile 0x0000607C */
s32 profile_pilot_view_draw(void* arg) {
    ProfileWork* work = arg;
    Vec origin = {0.0f, 0.0f, 0.0f};
    s16 i;

    mathutil_mtxA_from_lookat_roll(&work->pilot_eye, &work->pilot_at, 0);
    mathutil_mtxA_to_mtxB();
    light_load_single(&g_light_menu_desc);
    mathutil_mtxA_from_translate(&origin);
    mathutil_mtxA_to_mtx(profile_spare_mtx());
    mathutil_mtxA_from_mtxB_mult_mtx(profile_spare_mtx());
    gxutil_load_mtxa();
    work->pilot_car.car.pos.x = 0.0f;
    work->pilot_car.car.pos.y = 0.0f;
    work->pilot_car.car.pos.z = 0.0f;
    rob_set_color(&work->pilot_car.car, (u8)g_profile_work.color);
    rob_draw(&work->pilot_car.car);
    for (i = 0; i < (s16)sel_machine_get_kind(work->pilot); i++) {
        work->variant_cars[i].car.pos.x = 0.0f;
        work->variant_cars[i].car.pos.y = 0.0f;
        work->variant_cars[i].car.pos.z = 0.0f;
        rob_set_color(&work->variant_cars[i].car, (u8)g_profile_work.color);
        rob_draw(&work->variant_cars[i].car);
    }
    return 0;
}

/* The pilot in the lower right corner: rendered into its view once the models exist (fading in
 * over the machine icon the first time), else the machine icon. */
/* @orig profile 0x000061D4 */
void profile_draw_pilot(void) {
    FontSprite sprite;
    f32 alpha;

    if ((g_profile_work.anim_flags & PROFILE_ANIM_ACTIVE) && (g_profile_work.anim_flags & PROFILE_ANIM_PILOT)) {
        alpha = profile_clamp01((f32)g_profile_work.anim_time / ((f32)g_profile_work.anim_end * 0.5f));
        sprite = g_font_sprite_default;
        sprite.x = 440.0f;
        sprite.y = 484.0f;
        sprite.z = 3.0f;
        sprite.alpha = alpha;
        sprite.flags = PROFILE_SPRITE_BOTTOM;
        car_view_render_sprite(&s_views[1], &sprite, profile_pilot_view_draw, &g_profile_work);
        sprite = g_font_sprite_default;
        sprite.id = s_machine_icons[sel_machine_get_model(g_profile_work.pilot)][g_profile_work.color];
        sprite.x = 440.0f;
        sprite.y = 456.0f;
        sprite.z = 2.0f;
        sprite.alpha = 1.0f - alpha;
        sprite.flags = PROFILE_SPRITE_BOTTOM;
        sprite.scale_x *= 1.6f;
        sprite.scale_y *= 1.6f;
        sprite_put(&sprite);
    } else if (g_profile_work.load_state == PROFILE_LOAD_CREATED) {
        sprite = g_font_sprite_default;
        sprite.x = 440.0f;
        sprite.y = 484.0f;
        sprite.z = 3.0f;
        sprite.alpha = 1.0f;
        sprite.flags = PROFILE_SPRITE_BOTTOM;
        car_view_render_sprite(&s_views[1], &sprite, profile_pilot_view_draw, &g_profile_work);
    } else {
        sprite = g_font_sprite_default;
        sprite.id = s_machine_icons[sel_machine_get_model(g_profile_work.pilot)][g_profile_work.color];
        sprite.x = 440.0f;
        sprite.y = 456.0f;
        sprite.z = 2.0f;
        sprite.alpha = 1.0f;
        sprite.flags = PROFILE_SPRITE_BOTTOM;
        sprite.scale_x *= 1.6f;
        sprite.scale_y *= 1.6f;
        sprite_put(&sprite);
    }
}

/* The "DriverProfileDisp" task: a pilot's page (the machine view, the pilot, the name bar, the
 * button help "Machine Introductions" / "View Movie", the MACHINE panel and the biography). */
/* @orig profile 0x00006508 */
void profile_driver_draw(void* arg) {
    FontSprite sprite;
    f32 width;
    s16 x;
    s16 icon_x;

    (void)arg;
    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 240.0f + (f32)g_sel_machine_view_y[g_profile_work.pilot];
    sprite.z = 300.0f;
    sprite.flags = PROFILE_SPRITE_CENTERED;
    car_view_render_sprite(&s_views[0], &sprite, profile_driver_view_draw, &g_profile_work);
    profile_draw_pilot();
    sel_disp_bg(0);
    profile_draw_name(g_profile_work.pilot);
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_align(8);
    font_print_set_alpha(1.0f);
    font_print_set_scale(0.5f, 0.5f);
    width = font_get_text_width(s_texts[PROFILE_TXT_VIEW_MOVIE][g_profile_work.language]);
    if (font_get_text_width(s_texts[PROFILE_TXT_MACHINE_INTRO][g_profile_work.language]) > width) {
        width = font_get_text_width(s_texts[PROFILE_TXT_MACHINE_INTRO][g_profile_work.language]);
    } else {
        width = font_get_text_width(s_texts[PROFILE_TXT_VIEW_MOVIE][g_profile_work.language]);
    }
    x = (s16)(629 - (s32)width);
    if (prog_is_wide_screen()) {
        x = (s16)(x + 94);
    }
    icon_x = (s16)(x - 20);
    font_print_set_pos((f32)icon_x, 56.0f);
    font_print_set_z(5.0f);
    font_print_set_scale(0.6666667f, 0.6666667f);
    font_printf("c0x83b4"); /* the X button */
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_pos((f32)x, 56.0f);
    font_printf(s_texts[PROFILE_TXT_MACHINE_INTRO][g_profile_work.language]);
    if (progress_is_ending_movie_unlocked(g_profile_work.pilot) == 1) {
        font_print_set_pos((f32)icon_x, 74.0f);
        font_print_set_scale(0.6666667f, 0.6666667f);
        font_printf("c0x83b2"); /* the Y button */
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_pos((f32)x, 74.0f);
        font_printf(s_texts[PROFILE_TXT_VIEW_MOVIE][g_profile_work.language]);
    }
    if (prog_is_wide_screen()) {
        profile_draw_title(g_profile_work.pilot, -70, 380);
    } else {
        profile_draw_title(g_profile_work.pilot, 24, 380);
    }
    profile_draw_bio(g_profile_work.pilot);
}

/* Height of a machine model's origin above its floor (machine viewer). */
/* @orig profile 0x00006834 */
f32 profile_machine_scale(s16 pilot) {
    f32 value;

    /* Per pilot (the pilot's machine), in twentieths: the result is value * 0.05;
     * profile_machine_view_draw lowers the machine by it. */
    switch (pilot) {
        case 0:
            value = 8.0f;
            break;
        case 1:
            value = 8.0f;
            break;
        case 2:
            value = 9.0f;
            break;
        case 3:
            value = 9.0f;
            break;
        case 4:
            value = 10.0f;
            break;
        case 5:
            value = 11.0f;
            break;
        case 6:
            value = 8.0f;
            break;
        case 7:
            value = 10.0f;
            break;
        case 8:
            value = 14.0f;
            break;
        case 9:
            value = 11.0f;
            break;
        case 10:
            value = 12.0f;
            break;
        case 11:
            value = 10.0f;
            break;
        case 12:
            value = 15.0f;
            break;
        case 13:
            value = 8.0f;
            break;
        case 14:
            value = 11.0f;
            break;
        case 15:
            value = 8.0f;
            break;
        case 16:
            value = 10.0f;
            break;
        case 17:
            value = 9.0f;
            break;
        case 18:
            value = 16.0f;
            break;
        case 19:
            value = 14.0f;
            break;
        case 20:
            value = 14.0f;
            break;
        case 21:
            value = 7.0f;
            break;
        case 22:
            value = 8.0f;
            break;
        case 23:
            value = 11.0f;
            break;
        case 24:
            value = 7.0f;
            break;
        case 25:
            value = 12.0f;
            break;
        case 26:
            value = 9.0f;
            break;
        case 27:
            value = 11.0f;
            break;
        case 28:
            value = 12.0f;
            break;
        case 29:
            value = 14.0f;
            break;
        case 30:
            value = 13.0f;
            break;
        case 31:
            value = 13.0f;
            break;
        case 32:
            value = 22.0f;
            break;
        case 33:
            value = 14.0f;
            break;
        case 34:
            value = 11.0f;
            break;
        case 35:
            value = 8.0f;
            break;
        case 36:
            value = 10.0f;
            break;
        case 37:
            value = 12.0f;
            break;
        case 38:
            value = 10.0f;
            break;
        case 39:
            value = 18.0f;
            break;
        case 40:
            value = 13.0f;
            break;
        /* Any other number: 0. */
        default:
            value = 0.0f;
            break;
    }
    return 0.05f * value;
}

/* View callback of the machine viewer: the machine rotated by ProfileWork.rot_x / rot_y, lowered by
 * profile_machine_scale. */
/* @orig profile 0x000069B8 */
s32 profile_machine_view_draw(void* arg) {
    ProfileWork* work = arg;
    Vec offset = {0.0f, 0.0f, 0.0f};

    offset.y = -profile_machine_scale(work->pilot);
    mathutil_mtxA_from_lookat_roll(&work->eye, &work->at, 0);
    mathutil_mtxA_to_mtxB();
    light_load_single(&g_light_menu_desc);
    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_x((s16)(s32)(182.04445f * (f32)work->rot_x));
    mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * (f32)work->rot_y));
    mathutil_mtxA_translate(&offset);
    mathutil_mtxA_scale_s(2.0f);
    mathutil_mtxA_to_mtx(profile_spare_mtx());
    mathutil_mtxA_from_mtxB_mult_mtx(profile_spare_mtx());
    gxutil_load_mtxa();
    car_model_draw(&s_machine_models[work->pilot], 0, &s_machine_models[work->pilot], 0, (u8)g_profile_work.color, 1.0f);
    return 0;
}

/* The "MachineProfileDisp" task: the machine viewer (the machine view, the texts unless hidden, and
 * the button help). */
/* @orig profile 0x00006B24 */
void profile_machine_draw(void* arg) {
    FontSprite sprite;

    (void)arg;
    sprite = g_font_sprite_default;
    sprite.x = 320.0f;
    sprite.y = 240.0f;
    sprite.z = 300.0f;
    if (prog_is_wide_screen()) {
        sprite.scale_x *= 1.34f;
        sprite.scale_y *= 1.34f;
    }
    sprite.flags = PROFILE_SPRITE_CENTERED;
    car_view_render_sprite(&s_views[0], &sprite, profile_machine_view_draw, &g_profile_work);
    sel_disp_bg(0);
    if (g_profile_work.hide_text == 0) {
        profile_draw_name(g_profile_work.pilot);
        if (prog_is_wide_screen()) {
            profile_draw_title(g_profile_work.pilot, -70, 102);
        } else {
            profile_draw_title(g_profile_work.pilot, 24, 102);
        }
        profile_draw_machine_data(g_profile_work.pilot, 616, 439);
    }
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_align(16);
    if (prog_is_wide_screen()) {
        font_print_set_pos(-70.0f, 456.0f);
    } else {
        font_print_set_pos(24.0f, 456.0f);
    }
    /* the control stick, the C stick and the B button */
    font_printf("c0x83ad %s c0x83a6 %s c0x83a0 %s", s_texts[PROFILE_TXT_ROTATION][g_profile_work.language],
               s_texts[PROFILE_TXT_ZOOM][g_profile_work.language], s_texts[PROFILE_TXT_BACK][g_profile_work.language]);
}

/* The "MovieProfileDisp" task. */
/* @orig profile 0x00006CD8 */
void profile_movie_draw(void* arg) {
    (void)arg;
    font_print_reset();
    font_print_add_flags(FONT_PRINT_FLAG_KERN);
    font_print_set_style(2);
    font_print_set_scale(1.0f, 1.0f);
    font_print_set_pos(320.0f, 240.0f);
    /* "ムービープロフィール" */
    font_printf(
        "\x83\x80\x81[\x83r\x81[\x83v\x83\x8D\x83t\x83"
        "B\x81[\x83\x8B\n");
    sel_disp_bg(0);
}
