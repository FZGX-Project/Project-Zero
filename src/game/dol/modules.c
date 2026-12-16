/* modules.c - table of the relocatable modules linked into the executable, and the fresh data of each module on
 * every load (see modules.h, module_sections.h). */
/* Subsystem document: docs/game/program.md */
/* clang-format off */
#include "game.h"
#include "dol/modules.h"
#include "title/title.h"
#include "sel/sel.h"
#include "profile/profile.h"
#include "option/_prolog.h"
#include "customize/customize.h"
#include "car_colchg/car_colchg.h"
#include "movie/movie.h"
#include "replay/_prolog.h"
#include "interview/interview.h"
#include "story/story_mode.h"
#include "pilotpoint/pilotpoint.h"
#include "winning/winning.h"
#include "main/_prolog.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* The statics of each module                                                                     */
/* ---------------------------------------------------------------------------------------------- */

/* The statics of a module (the sections module_sections.h puts them in) and the copy of their initial values. */
struct GameModuleData {
    u8* data; /* initialised statics: [data, data_end) */
    u8* data_end;
    u8* bss; /* zero-initialised statics: [bss, bss_end) */
    u8* bss_end;
    u8* initial; /* the initial values of [data, data_end), copied at program start */
};

#if defined(FZGX_MODULE_SECTIONS) && defined(_WIN32)
/* PE/COFF: the linker merges the grouped sections .data$<x> into .data in the order of <x> (.bss$<x> into .bss), so
 * a marker variable in .data$fzm_<module>_a comes right before the module's statics (.data$fzm_<module>_m) and one
 * in .data$fzm_<module>_z right after them. The markers are part of the range (restoring them changes nothing).
 * They are external symbols: an internal one that is never written could be turned into a constant and moved to
 * the read-only data. */
#define FZM_PRAGMA_(x) _Pragma(#x)
#define FZM_PRAGMA(x) FZM_PRAGMA_(x)
#define MODULE_DATA(mod)                                                                                \
    FZM_PRAGMA(clang section data = ".data$fzm_" #mod "_a" bss = ".bss$fzm_" #mod "_a")                 \
    u8 fzm_##mod##_data_a = 1;                                                                          \
    u8 fzm_##mod##_bss_a;                                                                               \
    FZM_PRAGMA(clang section data = ".data$fzm_" #mod "_z" bss = ".bss$fzm_" #mod "_z")                 \
    u8 fzm_##mod##_data_z = 1;                                                                          \
    u8 fzm_##mod##_bss_z;                                                                               \
    FZM_PRAGMA(clang section data = "" bss = "")                                                        \
    static GameModuleData s_data_##mod = {&fzm_##mod##_data_a, &fzm_##mod##_data_z, &fzm_##mod##_bss_a, \
                                          &fzm_##mod##_bss_z, NULL};
#elif defined(FZGX_MODULE_SECTIONS) && defined(__APPLE__)
/* Mach-O: the linker defines section$start$<segment>$<section> and section$end$<segment>$<section> (not tested
 * yet). */
#define MODULE_DATA(mod)                                                                                       \
    extern u8 fzm_##mod##_data_start[] __asm("section$start$__DATA$fzmd_" #mod);                               \
    extern u8 fzm_##mod##_data_end[] __asm("section$end$__DATA$fzmd_" #mod);                                   \
    extern u8 fzm_##mod##_bss_start[] __asm("section$start$__DATA$fzmb_" #mod);                                \
    extern u8 fzm_##mod##_bss_end[] __asm("section$end$__DATA$fzmb_" #mod);                                    \
    static GameModuleData s_data_##mod = {fzm_##mod##_data_start, fzm_##mod##_data_end, fzm_##mod##_bss_start, \
                                          fzm_##mod##_bss_end, NULL};
#elif defined(FZGX_MODULE_SECTIONS)
/* ELF: the linker defines __start_<section> and __stop_<section> for every output section whose name is a C
 * identifier; weak, because a module without .data or .bss has no such section (the symbols are then 0). */
#define MODULE_DATA(mod)                                                                                              \
    extern u8 __start_fzm_##mod##_data[] __attribute__((weak));                                                       \
    extern u8 __stop_fzm_##mod##_data[] __attribute__((weak));                                                        \
    extern u8 __start_fzm_##mod##_bss[] __attribute__((weak));                                                        \
    extern u8 __stop_fzm_##mod##_bss[] __attribute__((weak));                                                         \
    static GameModuleData s_data_##mod = {__start_fzm_##mod##_data, __stop_fzm_##mod##_data, __start_fzm_##mod##_bss, \
                                          __stop_fzm_##mod##_bss, NULL};
#else
/* A compiler without #pragma clang section: the modules keep their statics between two loads. */
#define MODULE_DATA(mod) static GameModuleData s_data_##mod = {NULL, NULL, NULL, NULL, NULL};
#endif

/* clang-format off */
MODULE_DATA(title)
MODULE_DATA(sel)
MODULE_DATA(option)
MODULE_DATA(customize)
MODULE_DATA(car_colchg)
MODULE_DATA(movie)
MODULE_DATA(story)
MODULE_DATA(replay)
MODULE_DATA(pilotpoint)
MODULE_DATA(winning)
MODULE_DATA(profile)
MODULE_DATA(interview)
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* The module table                                                                               */
/* ---------------------------------------------------------------------------------------------- */

/* port: a module's _prolog/_epilog is called without arguments (through OSModuleHeader.prolog/epilog);
 * every entry point is declared without parameters, so the cast changes nothing. */
#define MODULE_ENTRY(fn) ((void (*)(void))(fn))

/* fze.movie_module.rel, the CRI Sofdec library: its _prolog stores the library's entry points in main.rel's table
 * (main/_prolog.h, g_mwply_*), through which the movie module calls it. Natively the library is the port's player
 * (include/cri/cri_mwsfd.h); this prolog stores its entry points the same way. */
static void movie_module_prolog(void) {
    g_mwply_fx_cnv_frm_y84c44 = mwPlyFxCnvFrmY84C44;
    g_mwply_get_total_frm = mwPlyGetTotalFrm;
    g_mwply_rel_cur_frm = mwPlyRelCurFrm;
    g_mwply_get_cur_frm = mwPlyGetCurFrm;
    g_mwply_create_sofdec = mwPlyCreateSofdec;
    g_mwply_calc_work_cprm_sfd = mwPlyCalcWorkCprmSfd;
    g_mwply_finish_sfd_fx = mwPlyFinishSfdFx;
    g_mwply_init_sfd_fx = mwPlyInitSfdFx;
}

static const GameModule s_modules[] = {
    {"fze.title.rel", MODULE_ENTRY(title_prolog), MODULE_ENTRY(title_epilog), &s_data_title},
    {"fze.sel.rel", MODULE_ENTRY(sel_prolog), MODULE_ENTRY(sel_epilog), &s_data_sel},
    {"fze.option.rel", MODULE_ENTRY(option_prolog), MODULE_ENTRY(option_epilog), &s_data_option},
    {"fze.customize.rel", MODULE_ENTRY(customize_prolog), MODULE_ENTRY(customize_epilog), &s_data_customize},
    {"fze.car_colchg.rel", MODULE_ENTRY(car_colchg_prolog), MODULE_ENTRY(car_colchg_epilog), &s_data_car_colchg},
    {"fze.movie.rel", MODULE_ENTRY(movie_prolog), MODULE_ENTRY(movie_epilog), &s_data_movie},
    {"fze.story.rel", MODULE_ENTRY(story_prolog), MODULE_ENTRY(story_epilog), &s_data_story},
    {"fze.replay.rel", MODULE_ENTRY(replay_prolog), MODULE_ENTRY(replay_epilog), &s_data_replay},
    {"fze.pilotpoint.rel", MODULE_ENTRY(pilotpoint_prolog), MODULE_ENTRY(pilotpoint_epilog), &s_data_pilotpoint},
    {"fze.winning.rel", MODULE_ENTRY(winning_prolog), MODULE_ENTRY(winning_epilog), &s_data_winning},
    {"fze.profile.rel", MODULE_ENTRY(profile_prolog), MODULE_ENTRY(profile_epilog), &s_data_profile},
    {"fze.interview.rel", MODULE_ENTRY(interview_prolog), MODULE_ENTRY(interview_epilog), &s_data_interview},
    /* The CRI Sofdec/ADX library, loaded by the movie module: the port's own movie player (include/cri); its
     * prolog installs the entry points, it has no statics of the game. */
    {"fze.movie_module.rel", movie_module_prolog, NULL, NULL},
    /* Not on the disc (development modules named in main.rel's module list): "fze.advertise.rel",
     * "fze.test.rel", "fze.acsetup.rel", "fze.testmode.rel". */
};

/* Finds the module table entry for a disc file name such as "fze.title.rel"; NULL when it is not in the table. */
const GameModule* modules_find(const char* file_name) {
    size_t i;

    for (i = 0; i < sizeof(s_modules) / sizeof(s_modules[0]); i++) {
        if (strcmp(s_modules[i].file_name, file_name) == 0) {
            return &s_modules[i];
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------------------------------------- */
/* Fresh data on every load                                                                       */
/* ---------------------------------------------------------------------------------------------- */

#if defined(FZGX_MODULE_SECTIONS)
/* The address of a section boundary, hidden from the optimizer: the compiler must not reason about the size of
 * the marker objects (on COFF one byte) when the range is copied. */
static u8* module_boundary(u8* p) {
    __asm__("" : "+r"(p));
    return p;
}
#endif

/* Fills range with the module's .data and .bss bounds; all NULL unless the build has FZGX_MODULE_SECTIONS. */
void modules_get_range(const GameModule* module, GameModuleRange* range) {
    range->data = NULL;
    range->data_end = NULL;
    range->bss = NULL;
    range->bss_end = NULL;
#if defined(FZGX_MODULE_SECTIONS)
    if (module != NULL && module->data != NULL) {
        range->data = module_boundary(module->data->data);
        range->data_end = module_boundary(module->data->data_end);
        range->bss = module_boundary(module->data->bss);
        range->bss_end = module_boundary(module->data->bss_end);
        /* Keep each end at or after its start. */
        if (range->data_end < range->data) {
            range->data_end = range->data;
        }
        if (range->bss_end < range->bss) {
            range->bss_end = range->bss;
        }
    }
#endif
}

/* Copies the initial values of every module's .data (once; at program start, before any game code ran). */
static void modules_save_initial_data(void) {
    size_t i;

    for (i = 0; i < sizeof(s_modules) / sizeof(s_modules[0]); i++) {
        GameModuleData* data = s_modules[i].data;
        GameModuleRange range;
        size_t size;

        if (data == NULL || data->initial != NULL) {
            continue;
        }
        modules_get_range(&s_modules[i], &range);
        size = (size_t)(range.data_end - range.data);
        if (size != 0) {
            data->initial = malloc(size);
            if (data->initial == NULL) {
                OSPanic("modules.c", 197, "no memory for the initial data of %s\n", s_modules[i].file_name);
            }
            memcpy(data->initial, range.data, size);
        }
    }
}

#if defined(FZGX_MODULE_SECTIONS)
__attribute__((constructor)) static void modules_init_data(void) { modules_save_initial_data(); }
#endif

static void (*s_modules_load_observer)(const char* file_name);

/* Sets the function modules_fresh_data calls with the file name of each module it refreshes
 * (diag_game_install uses it for the diagnostics log). */
void modules_set_load_observer(void (*observer)(const char* file_name)) { s_modules_load_observer = observer; }

/* Gives a module's statics their values from the disc again when the module is loaded (relocation.c, face.c). */
void modules_fresh_data(const GameModule* module) {
    GameModuleRange range;

    /* Let the load observer know which module is being refreshed. */
    if (module != NULL && s_modules_load_observer != NULL) {
        s_modules_load_observer(module->file_name);
    }
    if (module == NULL || module->data == NULL) {
        return;
    }
#if defined(FZGX_MODULE_SECTIONS)
    /* Re-copy the saved initial .data and zero the .bss for this module. */
    modules_save_initial_data(); /* normally done at program start already */
    modules_get_range(module, &range);
    if (range.data_end != range.data) {
        memcpy(range.data, module->data->initial, (size_t)(range.data_end - range.data));
    }
    if (range.bss_end != range.bss) {
        memset(range.bss, 0, (size_t)(range.bss_end - range.bss));
    }
#else
    /* Without the section bounds the statics stay as they are; say so once. */
    {
        static BOOL s_reported;

        (void)range;
        if (!s_reported) {
            s_reported = TRUE;
            OSReport("modules: built without FZGX_MODULE_SECTIONS, %s keeps its statics from the last load\n",
                     module->file_name);
        }
    }
#endif
}
