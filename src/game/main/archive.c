/* archive.c - funcdb unit "archive" of main.rel: archive.c (archives in main memory, files, textures
 * and models taken from the current archive) followed by sel_static.c (the machine set-up screen
 * before a race) and the scripted computer drivers, see archive.h. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/archive.h"
#include "main/_prolog.h"
#include "main/burner.h"
#include "main/car.h"
#include "main/load.h"
#include "main/relocation.h"
#include "main/som.h"
#include "dol/arc.h"
#include "dol/mathutil.h"
#include "dol/avfile.h"
#include "dol/main_data.h"
#include "dol/osalloc.h"
#include "dol/util.h"
#include "main/alloc.h"
#include "main/sound.h"
#include "dol/avload.h"
#include "main/mdlload.h"
#include "main/spline.h"
#include "main/bg_aur.h"
#include "main/phys.h"
#include "main/enemy_ctrl.h"
#include "main/game_c.h"
#include "main/screen_effect.h"
#include "main/sel_static.h"
/* clang-format on */

/* ================================================================================================
 * archive.c
 * ============================================================================================= */

/* s_archive_saved_heap (initial value -1): a heap handle stored by the game
 * around machine loads (archive_set_saved_heap); nothing in the program reads it. The second word
 * of the dtk object (also -1) is never referenced. */
static s32 s_archive_saved_heap = -1;

/* s_archive_current: the current slot (ArchiveSetCurrent, ArchiveAllocARC). */
static s32 s_archive_current;
/* s_archive_enabled: non-zero: files, textures and models come from the current
 * archive instead of the disc. */
static s32 s_archive_enabled;
/* s_archive_disc_fallback: non-zero: in archive mode, change the disc directory
 * too, and load textures/models missing from the archive from the disc. */
static s32 s_archive_disc_fallback;
/* s_archive_slots (dtk object 0x1B34 bytes together with s_archive_lz_header). */
static ArchiveSlot s_archive_slots[ARCHIVE_SLOT_NUM];
/* s_archive_lz_header (s_archive_slots + 0x1B14): the header of a .lz file. */
static _Alignas(32) u8 s_archive_lz_header[32];

/* Little-endian word of the .lz header (lwbrx). */
static inline u32 archive_read_le_u32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void* archive_read(LoadFile* file, BOOL is_lz, BOOL alloc_high);

/* Data of archive slot `id` (NULL for -1). */
/* @orig main_rel 0x0012A290 */
void* archive_get_data(s32 id) {
    if (id == -1) {
        return NULL;
    }
    return s_archive_slots[id].data;
}

/* Turns archive mode on or off. */
/* @orig main_rel 0x0012A2B8 */
void archive_set_enabled(s32 enabled) { s_archive_enabled = enabled; }

/* Turns the disc fallback of archive mode on or off. */
/* @orig main_rel 0x0012A2C4 */
void archive_set_disc_fallback(s32 enabled) { s_archive_disc_fallback = enabled; }

/* Makes archive slot `id` the current one (the archive_* reads and directory changes use it); panics when
 * the slot is not used. */
/* @orig main_rel 0x0012A2D0 */
void ArchiveSetCurrent(s32 id) {
    if (s_archive_slots[id].used == 1) {
        s_archive_current = id;
    } else {
        GAME_PANIC_AT("archive.c", 93, "ArchiveSetCurrent: id is not used.\n");
    }
}

/* ArchiveAllocARC without alloc_high. */
/* @orig main_rel 0x0012A32C */
s32 archive_alloc(const char* path) { return ArchiveAllocARC(path, FALSE); }

/* Loads the archive `path` (.arc, or .arc.lz which is decompressed) into the first free slot,
 * which becomes the current one, and returns the slot. */
/* @orig main_rel 0x0012A350 */
s32 ArchiveAllocARC(const char* path, BOOL alloc_high) {
    LoadFile file;
    s32 i;
    s32 len;
    BOOL is_lz;
    void* data;

    for (i = 0; i < ARCHIVE_SLOT_NUM; i++) {
        if (s_archive_slots[i].used == 0) {
            s_archive_current = i;
            break;
        }
    }
    if (i == ARCHIVE_SLOT_NUM) {
        GAME_PANIC_AT("archive.c", 127, "ArchiveAllocARC: Work is full.\n");
    }
    if (load_open(path, &file) == TRUE) {
        len = (s32)strlen(path);
        if (len >= 3 && strncmp(path + len - 3, ".lz", 3) == 0) {
            is_lz = TRUE;
        } else {
            is_lz = FALSE;
        }
        data = archive_read(&file, is_lz, alloc_high);
        if (!ARCInitHandle(data, &s_archive_slots[s_archive_current].handle)) {
            GAME_PANIC_AT("archive.c", 148, "ArchiveAllocARC: Bad archive format.\n");
        }
    } else {
        /* port: the original passes nothing for the %s */
        OSPanic("archive.c", 151, "ArchiveAllocARC: %s doesn't exist.\n", path);
    }
    s_archive_slots[s_archive_current].used = 1;
    return s_archive_current;
}

/* Reads the open archive file into a new block of g_main_heap, the data of the current slot. A .lz
 * file starts with a 32-byte header holding its compressed and decompressed sizes (little-endian);
 * it is decompressed (main_rel 0x12FD4) after the file was closed. With `alloc_high` a block of the
 * same size is allocated first and freed again, so that the archive lies above it. Returns the
 * data, NULL if the .lz file cannot be closed. */
/* @orig main_rel 0x0012A4B0 */
static void* archive_read(LoadFile* file, BOOL is_lz, BOOL alloc_high) {
    u32 size;
    void* tmp;

    if (is_lz) {
        if (load_read(file, s_archive_lz_header, sizeof(s_archive_lz_header), 0) < 0) {
            GAME_PANIC_AT("archive.c", 185, "archive_read: Can't get .lz header.\n");
        }
        (void)archive_read_le_u32(&s_archive_lz_header[0]); /* compressed size, read but not used */
        size = (archive_read_le_u32(&s_archive_lz_header[4]) + 31) & ~31u;
        if (alloc_high) {
            tmp = alloc_malloc(g_main_heap, size, "archive.c", 193);
            s_archive_slots[s_archive_current].data = alloc_malloc(g_main_heap, size, "archive.c", 194);
            alloc_free(g_main_heap, tmp, "archive.c", 195);
        } else {
            s_archive_slots[s_archive_current].data = alloc_malloc(g_main_heap, size, "archive.c", 197);
        }
        if (!load_close(file)) {
            GAME_PANIC_AT("archive.c", 210, "archive_read: Can't close .lz file.\n");
            return NULL;
        }
        som_load_open(file, s_archive_slots[s_archive_current].data);
        DCFlushRange(s_archive_slots[s_archive_current].data, size);
    } else {
        size = (load_get_length(file) + 31) & ~31u;
        s_archive_slots[s_archive_current].data = alloc_malloc(g_main_heap, (size + 31) & ~31u, "archive.c", 242);
        if (load_read(file, s_archive_slots[s_archive_current].data, size, 0) < 0) {
            GAME_PANIC_AT("archive.c", 245, "archive_read: Can't read .arc file.\n");
        }
        load_close(file);
    }
    return s_archive_slots[s_archive_current].data;
}

/* Address of the file `name` in the current archive, NULL if it is not there (inlined in the
 * functions below). */
/* @orig main_rel 0x0012A6D8 */
void* archive_get_file_addr(const char* name) {
    ARCFileInfo info;

    if (ARCOpen(&s_archive_slots[s_archive_current].handle, name, &info)) {
        return ARCGetStartAddrInMem(&info);
    }
    return NULL;
}

/* Frees the data of archive slot `id` (g_main_heap) and marks the slot unused; panics when it is already free. */
/* @orig main_rel 0x0012A734 */
void ArchiveFreeARC(s32 id) {
    if (s_archive_slots[id].used == 1) {
        alloc_free(g_main_heap, s_archive_slots[id].data, "archive.c", 325);
        s_archive_slots[id].used = 0;
    } else {
        GAME_PANIC_AT("archive.c", 329, "ArchiveFreeARC: Current work is already freed.\n");
    }
}

/* Copies `size` bytes of the file `path` of the current archive to `dst` (archive mode, FALSE if the
 * file is not there), or reads the whole disc file (rounded up to 32 bytes) to `dst`. */
/* @orig main_rel 0x0012A7C4 */
BOOL archive_read_file(const char* path, void* dst, u32 size) {
    LoadFile file;
    void* src;

    if (s_archive_enabled) {
        src = archive_get_file_addr(path);
        if (src == NULL) {
            return FALSE;
        }
        mem_copy_fast(dst, src, size);
    } else if (load_open(path, &file)) {
        load_read(&file, dst, (load_get_length(&file) + 31) & ~31u, 0);
        load_close(&file);
    }
    return TRUE;
}

/* Archive mode: *out = the file `path` in the current archive (FALSE if it is not there). Otherwise
 * reads the disc file into a new block of g_main_heap (*out). */
/* @orig main_rel 0x0012A8A4 */
BOOL archive_alloc_read(const char* path, void** out) {
    LoadFile file;
    u32 size;

    if (s_archive_enabled) {
        *out = archive_get_file_addr(path);
        if (*out == NULL) {
            return FALSE;
        }
    } else if (load_open(path, &file)) {
        size = (load_get_length(&file) + 31) & ~31u;
        *out = alloc_malloc(g_main_heap, size, "archive.c", 392);
        load_read(&file, *out, size, 0);
        load_close(&file);
    } else {
        GAME_PANIC_AT("archive.c", 396, "alloc_read : Can't open3.");
    }
    return TRUE;
}

/* archive_alloc_read that returns FALSE instead of stopping when the disc file does not exist. */
/* @orig main_rel 0x0012A9BC */
BOOL archive_alloc_read_try(const char* path, void** out) {
    LoadFile file;
    u32 size;
    BOOL result = TRUE;

    if (s_archive_enabled) {
        *out = archive_get_file_addr(path);
        if (*out == NULL) {
            result = FALSE;
        }
    } else if (load_open(path, &file)) {
        size = (load_get_length(&file) + 31) & ~31u;
        *out = alloc_malloc(g_main_heap, size, "archive.c", 428);
        load_read(&file, *out, size, 0);
        load_close(&file);
    } else {
        result = FALSE;
    }
    return result;
}

/* port: the length of the file `path` that archive_alloc_read / archive_alloc_read_try read: from the current
 * archive in archive mode, from the disc otherwise; 0 when it is not there. The native loaders that convert a
 * file into native structures need it (main/mta_file.h); the console has no counterpart. */
u32 archive_get_read_length(const char* path) {
    ARCFileInfo info;
    LoadFile file;
    u32 length = 0;

    if (s_archive_enabled) {
        if (ARCOpen(&s_archive_slots[s_archive_current].handle, path, &info)) {
            length = ARCGetLength(&info);
        }
    } else if (load_open(path, &file)) {
        length = load_get_length(&file);
        load_close(&file);
    }
    return length;
}

/* Length of the file `name` of the current archive (stops if it is not there; inlined in
 * archive_load_tpl_ex / archive_load_model_ex). */
/* @orig main_rel 0x0012AAC8 */
u32 archive_get_file_length(const char* name) {
    ARCFileInfo info;

    if (!ARCOpen(&s_archive_slots[s_archive_current].handle, name, &info)) {
        GAME_PANIC_AT("archive.c", 446, "archive_open_start_addr: Can't ARCOpen.");
    }
    return ARCGetLength(&info);
}

/* Changes the directory of the current archive (archive mode; also of the disc with the disc
 * fallback) or of the disc. */
/* @orig main_rel 0x0012AB38 */
void archive_change_dir(const char* path) {
    if (s_archive_enabled) {
        ARCChangeDir(&s_archive_slots[s_archive_current].handle, path);
        if (s_archive_disc_fallback) {
            avfile_change_dir(path);
        }
    } else {
        avfile_change_dir(path);
    }
}

/* Frees a block of archive_alloc_read (nothing to do in archive mode, where it lies in the
 * archive). */
/* @orig main_rel 0x0012ABB4 */
void archive_free(void* ptr) {
    if (!s_archive_enabled) {
        alloc_free(g_main_heap, ptr, "archive.c", 480);
    }
}

/* archive_load_tpl_ex without a copy. */
/* @orig main_rel 0x0012AC00 */
void* archive_load_tpl(const char* name) { return archive_load_tpl_ex(name, NULL, NULL); }

/* Loads the texture file (TPL) `name`: in archive mode from the current archive (with `copy` and
 * `size`, from a copy in a new block of g_main_heap: *copy, *size), from the disc otherwise or (with
 * the disc fallback) when it is not in the archive. Returns the texture, NULL if not found. */
/* @orig main_rel 0x0012AC28 */
void* archive_load_tpl_ex(const char* name, void** copy, u32* size) {
    void* addr;
    void* src;

    if (s_archive_enabled) {
        addr = archive_get_file_addr(name);
        src = addr;
        if (addr != NULL) {
            if (copy != NULL && size != NULL) {
                *size = archive_get_file_length(name);
                if (*size != 0) {
                    *copy = alloc_calloc(g_main_heap, *size, "archive.c", 508);
                    mem_copy_fast(*copy, addr, *size);
                    src = *copy;
                }
                return mdlload_tpl_from_data(src, NULL);
            }
            return mdlload_tpl_from_data(addr, NULL);
        }
        if (s_archive_disc_fallback) {
            return mdlload_tpl(name);
        }
        return NULL;
    }
    return mdlload_tpl(name);
}

/* archive_load_model_ex without a copy. */
/* @orig main_rel 0x0012ADA0 */
void* archive_load_model(const char* name, Tpl* tpl) { return archive_load_model_ex(name, tpl, NULL, NULL); }

/* archive_load_tpl_ex for a model file (`tpl`: the textures for the model loader). */
/* @orig main_rel 0x0012ADC8 */
void* archive_load_model_ex(const char* name, Tpl* tpl, void** copy, u32* size) {
    void* addr;
    void* src;

    if (s_archive_enabled) {
        addr = archive_get_file_addr(name);
        src = addr;
        if (addr != NULL) {
            if (copy != NULL && size != NULL) {
                *size = archive_get_file_length(name);
                if (*size != 0) {
                    *copy = alloc_calloc(g_main_heap, *size, "archive.c", 554);
                    mem_copy_fast(*copy, addr, *size);
                    src = *copy;
                }
                return mdlload_gma_from_data(src, NULL, tpl);
            }
            return mdlload_gma_from_data(addr, NULL, tpl);
        }
        if (s_archive_disc_fallback) {
            return mdlload_gma(name, tpl);
        }
        return NULL;
    }
    return mdlload_gma(name, tpl);
}

/* Stores a heap handle and returns the previous one. */
/* @orig main_rel 0x0012AF50 */
s32 archive_set_saved_heap(s32 heap) {
    s32 old = s_archive_saved_heap;

    s_archive_saved_heap = heap;
    return old;
}

/* Clears the stored heap handle (-1) and returns it. */
/* @orig main_rel 0x0012AF64 */
s32 archive_clear_saved_heap(void) {
    s32 old = s_archive_saved_heap;

    s_archive_saved_heap = -1;
    return old;
}

/* ================================================================================================
 * sel_static.c (funcdb unit "archive" too)
 *
 * This file's .data also holds a copy of a table of 45 link state names ("NON", "MASTER RECV", ...,
 * "PAUSE", "ERROR"; lbl_1_data_407C8 .. lbl_1_data_409C0 and the pointer table after them) that a
 * shared header gives every source file including it; nothing in this file uses it.
 * ============================================================================================= */

/* Range of RaceSetup.slider. */
#define SEL_SLIDER_MAX 100

/* s_sel_wait_names (lbl_1_data_407BC): names of the waits passed to sel_static 0x12D404 / 0x12E0B8. */
static const char* s_sel_wait_names[3] = {"SEL_WAIT", "SEL_WAIT_01", "SEL_WAIT_02"};

/* s_sel_part_colors: the part colours of each custom machine record in each of the
 * colour variants (sel_init_part_colors). */
static GXColor s_sel_part_colors[PAD_MAX_CONTROLLERS][SEL_COLOR_NUM][SEL_PART_NUM][SEL_PART_COLOR_NUM];

/* g_race_setup */
RaceSetup g_race_setup;

static void sel_update_color_choice(s16 player, RaceSetup* setup, SelWait* waits);
static s32 sel_machine_setup_players(SelCar* cars, SelRob* robs, RaceSetup* setup, SelWait* waits, s32 no_load_wait);
static void sel_load_machine_models(SelMachineModel* models, s16 model_shift, s16 shift);
static void sel_machine_disp_set(SelMachineDisp* disp, CustomMachine* machines, s16 shift);

/* A colour packed as 0xRRGGBBAA (the part colour table of bg_aur 0x151BE8). */
static inline GXColor sel_color_from_u32(u32 value) {
    GXColor color;

    color.r = (u8)(value >> 24);
    color.g = (u8)(value >> 16);
    color.b = (u8)(value >> 8);
    color.a = (u8)value;
    return color;
}

/* Base machine (0..40) of `machine`: machines below SEL_MACHINE_NUM are their own base; a custom
 * machine is looked up by its id in the custom machine table (sel_get_custom_machines): 9 records, or, when
 * that table is game.c's per-player records, the ids 50..53 and 54..57 (records 0..3) or a look-up
 * in those 4 records. SEL_MACHINE_DEFAULT when not found. (Inlined in sel_machine_get_base,
 * sel_machine_get_model, sel_machine_get_kind and sel_machine_get_variant.) */
static inline s16 sel_resolve_base_machine(s16 machine) {
    CustomMachine* table;
    s16 i;

    if (machine < SEL_MACHINE_NUM) {
        return machine;
    }
    table = sel_get_custom_machines();
    if (table == NULL) {
        return SEL_MACHINE_DEFAULT;
    }
    if (table != (CustomMachine*)game_get_custom_machines()) {
        for (i = 0; i < 9; i++) {
            if (machine == table[i].id) {
                return table[i].base_machine;
            }
        }
        return SEL_MACHINE_DEFAULT;
    }
    if (machine >= 50 && machine <= 53) {
        return table[machine - 50].base_machine;
    }
    if (machine >= 54 && machine <= 57) {
        return table[machine - 54].base_machine;
    }
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        if (machine == table[i].id) {
            return table[i].base_machine;
        }
    }
    return SEL_MACHINE_DEFAULT;
}

/* Clamps a slider value to 0..SEL_SLIDER_MAX. */
static inline u8 sel_clamp_slider(s32 value) {
    if (value < 0) {
        return 0;
    }
    if (value > SEL_SLIDER_MAX) {
        return SEL_SLIDER_MAX;
    }
    return (u8)value;
}

/* Next colour variant after stepping to `next` (wraps around 0..3). */
static inline s16 sel_wrap_color(s16 next) {
    if (next > 3) {
        return 0;
    }
    if (next < 0) {
        return 3;
    }
    return next;
}

/* Builds s_sel_part_colors from the part colours of game.c's custom machine records: variant j
 * adds a tint to the red, green and blue of the record's colour (each wrapping at 256). */
/* @orig main_rel 0x0012AF7C */
void sel_init_part_colors(void) {
    GXColor tint[SEL_COLOR_NUM] = {
        {0x00, 0x00, 0x00, 0xFF},
        {0x80, 0x20, 0xC0, 0xFF},
        {0xC0, 0x80, 0x20, 0xFF},
        {0x20, 0x80, 0xC0, 0xFF},
    };
    CustomMachine* machines;
    GXColor src;
    s16 i;
    s16 j;
    s16 k;
    s16 m;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        for (j = 0; j < SEL_COLOR_NUM; j++) {
            for (k = 0; k < SEL_PART_NUM; k++) {
                for (m = 0; m < SEL_PART_COLOR_NUM; m++) {
                    machines = game_get_custom_machines();
                    src = machines[i].parts[k].color[m];
                    s_sel_part_colors[i][j][k][m].r = (u8)(tint[j].r + src.r);
                    s_sel_part_colors[i][j][k][m].g = (u8)(tint[j].g + src.g);
                    s_sel_part_colors[i][j][k][m].b = (u8)(tint[j].b + src.b);
                    s_sel_part_colors[i][j][k][m].a = src.a;
                }
            }
        }
    }
}

/* Sets up the machine set-up screen: clears the task ids and waits, creates the views, loads the
 * chosen machines' models, sets up their displays, starts the car and pilot tasks (sel_static
 * 0x12D404) and the display task "SelS_MachineConfigDisp" (*disp_task_id). */
/* @orig main_rel 0x0012B120 */
void sel_machine_setup_init(SelMachineSetup* setup, void* car_tasks, void* disp_tasks, s32* car_task_ids,
                            s32* rob_task_ids, s32* disp_task_id) {
    s16 i;
    s16 views;
    u32 flags;
    u32 height;
    s32 width;

    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        car_task_ids[i] = -1;
        rob_task_ids[i * 2] = -1;
        rob_task_ids[i * 2 + 1] = -1;
        sel_wait_clear(&setup->waits[i]);
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        flags = g_race_setup.flags;
        views = 4;
        if (flags & RACE_SETUP_FLAG_ONE_PLAYER) {
            views = 1;
        } else if (flags & RACE_SETUP_FLAG_TWO_PLAYERS) {
            views = 2;
        }
        if (flags & RACE_SETUP_FLAG_AX) {
            height = (u32)(480.0f / (f32)views);
            width = video_get_fb_width() / views;
            sel_views_init(setup->views, views, (u16)width, (u16)height);
            sel_views_init(&setup->views[1], 3, (u16)(video_get_fb_width() / 4), 120);
        } else if (views == 4) {
            sel_views_init(setup->views, views, 160, 120);
        } else if (views == 2) {
            sel_views_init(setup->views, views, 416, 192);
        } else {
            sel_views_init(setup->views, views, 560, 400);
        }
        if (views == 4) {
            sel_views_init(setup->views2, views, 160, 140);
        } else if (views == 2) {
            sel_views_init(setup->views2, views, 416, 192);
        } else {
            sel_views_init(setup->views2, views, 640, 396);
        }
        sel_load_machine_models(setup->models, setup->model_shift, setup->disp_shift);
        sel_machine_disp_set(setup->disp, sel_get_custom_machines(), setup->disp_shift);
        sel_robs_create(setup->cars, setup->robs, setup->gma_mask, car_tasks, car_task_ids, rob_task_ids,
                    setup->car_task_priority, setup->color_mask, setup->load_from_archives, s_sel_wait_names, 3);
    }
    event_set_list(disp_tasks);
    *disp_task_id = event_add("SelS_MachineConfigDisp", sel_machine_config_disp, setup, setup->disp_task_priority);
    sel_timer_set(480);
    g_race_setup.help_icons_on = 1;
}

/* One frame of the machine set-up screen; returns 1 when enough players are ready, -1 when a
 * player went back, 0 otherwise. The task arguments are not used (same arguments as
 * sel_machine_setup_init). */
/* @orig main_rel 0x0012B3BC */
s32 sel_machine_setup_update(SelMachineSetup* setup, void* car_tasks, void* disp_tasks, s32* car_task_ids,
                             s32* rob_task_ids, s32* disp_task_id, s32 no_load_wait) {
    (void)car_tasks;
    (void)disp_tasks;
    (void)car_task_ids;
    (void)rob_task_ids;
    (void)disp_task_id;
    return sel_machine_setup_players(setup->cars, setup->robs, &g_race_setup, setup->waits, no_load_wait);
}

/* Ends the machine set-up screen: kills the display task and the car and pilot tasks (sel_static
 * 0x12DAEC), frees the textures of the colours not chosen and the views. */
/* @orig main_rel 0x0012B3F8 */
void sel_machine_setup_exit(SelMachineSetup* setup, void* car_tasks, void* disp_tasks, s32* car_task_ids,
                            s32* rob_task_ids, s32* disp_task_id) {
    s16 views;
    u32 flags;

    if (*disp_task_id != -1) {
        event_set_list(disp_tasks);
        event_kill(*disp_task_id);
        *disp_task_id = -1;
    }
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        views = 4;
        sel_robs_free(setup->cars, setup->robs, setup->gma_mask, car_tasks, car_task_ids, rob_task_ids,
                      setup->load_from_archives);
        sel_free_unused_textures(setup->models);
        flags = g_race_setup.flags;
        if (flags & RACE_SETUP_FLAG_ONE_PLAYER) {
            views = 1;
        } else if (flags & RACE_SETUP_FLAG_TWO_PLAYERS) {
            views = 2;
        }
        if (flags & RACE_SETUP_FLAG_AX) {
            sel_views_free(setup->views2, 4);
        } else {
            sel_views_free(setup->views2, views);
        }
        sel_views_free(setup->views, views);
    }
}

/* Sets the part colours of game.c's custom machine record `record` from the part colour table
 * (bg_aur 0x151BE8) in colour variant `variant` (modulo 4). */
/* @orig main_rel 0x0012B4EC */
void sel_set_custom_part_colors(s16 record, s16 variant) {
    CustomMachine* machine = &((CustomMachine*)game_get_custom_machines())[record];
    u8 base = (u8)(variant % SEL_COLOR_NUM);
    s16 k;
    s16 m;

    for (k = 0; k < SEL_PART_NUM; k++) {
        for (m = 0; m < SEL_PART_COLOR_NUM; m++) {
            machine->parts[k].color[m] = sel_color_from_u32(machine_color_get_default(machine->parts[k].color_id, (s16)(base + m)));
        }
    }
}

/* Sets the part colours of game.c's custom machine record `record` from s_sel_part_colors in colour
 * variant `variant` (modulo 4). */
/* @orig main_rel 0x0012B5B4 */
void sel_apply_part_colors(s16 record, s16 variant) {
    CustomMachine* machines = game_get_custom_machines();
    s16 k;

    for (k = 0; k < SEL_PART_NUM; k++) {
        machines[record].parts[k].color[0] = s_sel_part_colors[record][(s16)(variant % SEL_COLOR_NUM)][k][0];
    }
}

/* Colour choice of `player`: the C stick (with RACE_SETUP_FLAG_AX) or the analog L/R triggers
 * step through the 4 colour variants. With RACE_SETUP_FLAG_DIFFERENT_COLORS, a colour that a decided player
 * of the same machine has is replaced by the first free one. Custom machines get their part colours
 * for the colour. */
/* @orig main_rel 0x0012B664 */
static void sel_update_color_choice(s16 player, RaceSetup* setup, SelWait* waits) {
    s16 color;
    s16 prev;
    s16 i;
    s16 q;
    s16 state;
    u32 taken = 0;
    u32 bit;

    if (setup->flags & RACE_SETUP_FLAG_STORY_SETUP) {
        return;
    }
    /* port: the original keeps a stale register value when no colour bit is set; start at 0 */
    color = 0;
    PORT_NOTE("colour starts at 0 when the player has no colour bit");
    if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
        for (i = 0; i <= 3; i++) {
            if (setup->players[player].color_bit & (1 << i)) {
                color = i;
            }
        }
        if (g_pad_buttons[player].stick_pressed & PAD_SUBSTICK_LEFT) {
            color = sel_wrap_color(color + 1);
            sound_se_play(SEL_SE_CURSOR);
        } else if (g_pad_buttons[player].stick_pressed & PAD_SUBSTICK_RIGHT) {
            color = sel_wrap_color(color - 1);
            sound_se_play(SEL_SE_CURSOR);
        }
    } else {
        for (i = 0; i <= 3; i++) {
            if (setup->players[player].color_bit & (1 << i)) {
                color = i;
            }
        }
        prev = color;
        /* stick_repeat: stick bits (auto-repeated) */
        if (g_pad_buttons[player].stick_repeat & PAD_TRIGGER_L_ANALOG) {
            color = sel_wrap_color(color + 1);
        }
        if (g_pad_buttons[player].stick_repeat & PAD_TRIGGER_R_ANALOG) {
            color = sel_wrap_color(color - 1);
        }
        if (color != prev) {
            sound_se_play(SEL_SE_CURSOR);
        }
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_DIFFERENT_COLORS) {
        for (i = 0; i <= 3; i++) {
            bit = 1 << i;
            for (q = 0; q < PAD_MAX_CONTROLLERS; q++) {
                if (q == player) {
                    continue;
                }
                /* port: the only caller passes &waits[player], so the original reads waits[player + q],
                 * past the 4 waits for player + q >= 4 (into the SelCar objects that follow them in
                 * game.c's work block). Those are taken as "choosing" here. */
                state = (q < PAD_MAX_CONTROLLERS - player) ? waits[q].state : SEL_WAIT_CHOOSING;
                if (state == SEL_WAIT_READY || state == SEL_WAIT_DECIDED) {
                    if (setup->players[q].machine == setup->players[player].machine &&
                        setup->players[q].color_bit == bit) {
                        taken |= bit;
                    }
                }
            }
        }
        if (taken & (1u << color)) {
            for (i = 0; i <= 3; i++) {
                if (!(taken & (1u << i))) {
                    color = i;
                    break;
                }
            }
        }
    }
    if (setup->players[player].machine == SEL_MACHINE_COLOR_TABLE) {
        sel_set_custom_part_colors((s16)car_get_main_player(), color);
    } else if (setup->players[player].machine > SEL_MACHINE_NUM - 1) {
        if (setup->flags & RACE_SETUP_FLAG_AX) {
            sel_apply_part_colors((s16)car_get_main_player(), color);
        } else {
            sel_apply_part_colors(player, color);
        }
    }
    setup->players[player].color_bit = (u8)(1 << color);
}

/* The players of the machine set-up screen: B goes back (-1 from the choosing state of a player
 * allowed to, or back to choosing), the stick / D-pad move the player's slider, the colour choice,
 * A decides and then confirms (ready once the disc loads are done unless `no_load_wait`). Returns 1
 * when setup->player_count players are ready, -1 when one went back, 0 otherwise (also while
 * main_rel 0x4C10 returns non-zero). */
/* @orig main_rel 0x0012BB18 */
static s32 sel_machine_setup_players(SelCar* cars, SelRob* robs, RaceSetup* setup, SelWait* waits, s32 no_load_wait) {
    s16 ready = 0;
    s16 p;
    s16 machine;
    s8 step;
    s8 stick;
    s32 stick_abs;
    SelWait* wait;
    PadButtons* pad;

    if (fade_is_active() != 0) {
        return 0;
    }
    for (p = 0; p < PAD_MAX_CONTROLLERS; p++) {
        machine = setup->players[p].machine;
        if (machine == -1) {
            continue;
        }
        wait = &waits[p];
        pad = &g_pad_buttons[p];
        if (wait->state == SEL_WAIT_CHOOSING) {
            if (((setup->cancel_mask >> (31 - p)) & 1) && (pad->pressed & PAD_BUTTON_B) &&
                (!(g_race_setup.flags & RACE_SETUP_FLAG_AX) || (g_race_setup.flags & RACE_SETUP_FLAG_AX_MAY_CANCEL))) {
                if (g_game_mode == MD_SEL) {
                    sound_se_play(SEL_SE_CANCEL);
                }
                return -1;
            }
            sel_play_wait_motion(p, machine, &cars[p], &robs[p], 1, s_sel_wait_names, 3);
        } else {
            g_race_setup.help_icons_on = 0;
            if ((pad->pressed & PAD_BUTTON_B) &&
                (!(g_race_setup.flags & RACE_SETUP_FLAG_AX) || (g_race_setup.flags & RACE_SETUP_FLAG_AX_MAY_CANCEL))) {
                sel_play_wait_motion(p, machine, &cars[p], &robs[p], 0, s_sel_wait_names, 3);
                sel_wait_clear(wait);
                sound_se_play(SEL_SE_CANCEL);
                sel_set_player_event(p, RACE_SETUP_EVENT_SETUP_BACK, 0);
            } else if (wait->state == SEL_WAIT_READY) {
                if (no_load_wait != 0 || !load_is_loading()) {
                    ready++;
                }
                continue;
            } else if (wait->state == SEL_WAIT_DECIDED) {
                if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
                    if ((pad->pressed & PAD_BUTTON_A) && (no_load_wait != 0 || !load_is_loading())) {
                        wait->state = SEL_WAIT_READY;
                    }
                } else if (pad->pressed & PAD_BUTTON_A) {
                    wait->state = SEL_WAIT_READY;
                }
                if (wait->state == SEL_WAIT_READY) {
                    ready++;
                }
                continue;
            }
        }

        /* the slider: the control stick (faster the further it is pushed), or one step with the
         * left/right bits (0x1 / 0x2) of stick_repeat (stick bits) and repeat (buttons) */
        stick = g_pad_analog[p].stick_x;
        stick_abs = abs(stick);
        if (stick_abs == 72) {
            step = (stick >= 0) ? 3 : -3;
        } else if (stick_abs > 60) {
            step = (stick >= 0) ? 2 : -2;
        } else if (stick_abs > 40) {
            step = (stick >= 0) ? 1 : -1;
        } else if (pad->stick_repeat & PAD_STICK_LEFT) {
            step = -1;
        } else if (pad->stick_repeat & PAD_STICK_RIGHT) {
            step = 1;
        } else {
            step = 0;
        }
        g_race_setup.slider[p] = sel_clamp_slider(setup->slider[p] + step);
        if (pad->repeat & PAD_BUTTON_LEFT) {
            g_race_setup.slider[p] = sel_clamp_slider(g_race_setup.slider[p] - 1);
        }
        if (pad->repeat & PAD_BUTTON_RIGHT) {
            g_race_setup.slider[p] = sel_clamp_slider(g_race_setup.slider[p] + 1);
        }
        sound_slider_update(g_race_setup.slider[p], p);
        sel_update_color_choice(p, setup, wait);
        if ((pad->pressed & PAD_BUTTON_A) || sel_timer_is_off() != 0) {
            if (wait->state == SEL_WAIT_CHOOSING) {
                sel_timer_set(0);
                wait->state = SEL_WAIT_DECIDED;
                sel_play_decide_motion(p, machine, &cars[p], &robs[p], wait);
                sel_set_player_event(p, RACE_SETUP_EVENT_SETUP_DECIDED, 1);
                if ((u8)ax_link_is_host() != 0 || (u8)ax_link_is_client() == 0) {
                    sound_se_play(SEL_SE_DECIDE);
                }
            }
        }
    }
    if (ready >= setup->player_count) {
        sel_stamp_ready();
        return 1;
    }
    return 0;
}

/* Sets up `num` views of width x height and allocates their textures (nothing with
 * RACE_SETUP_FLAG_NO_MODELS). */
/* @orig main_rel 0x0012BF7C */
void sel_views_init(CarView* views, s16 num, u16 width, u16 height) {
    s16 i;

    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        for (i = 0; i < num; i++) {
            car_view_init(&views[i], width, height);
            car_view_alloc_tex(&views[i]);
        }
    }
}

/* Frees the textures of `num` views. */
/* @orig main_rel 0x0012C000 */
void sel_views_free(CarView* views, s16 num) {
    s16 i;

    for (i = 0; i < num; i++) {
        car_view_free_tex(&views[i]);
    }
}

/* While the wait is active: polls it, and once the poll returns 1 deactivates it and returns what
 * its done callback returns; otherwise counts the frame and returns 0. */
/* @orig main_rel 0x0012C060 */
s32 sel_wait_update(SelWait* wait) {
    if (wait->active == 0) {
        return 0;
    }
    if ((u8)wait->poll(wait, wait->poll_arg) == 1) {
        wait->active = 0;
        wait->frames = 0;
        return wait->done(wait, wait->done_arg);
    }
    wait->frames++;
    return 0;
}

/* archive.c, game.c, sel.c: resets a player's wait on the machine set-up screen (no poll or done function,
 * not active, 0 frames, SEL_WAIT_CHOOSING). */
/* @orig main_rel 0x0012C0EC */
void sel_wait_clear(SelWait* wait) {
    wait->done_arg = NULL;
    wait->done = NULL;
    wait->poll_arg = NULL;
    wait->poll = NULL;
    wait->active = 0;
    wait->frames = 0;
    wait->state = SEL_WAIT_CHOOSING;
}

/* Loads the display models of the machines the players chose (from the machine's archive when it
 * has one), then (unless RACE_SETUP_FLAG_STORY_SETUP) the models of the machines shown besides them:
 * those of valid custom machines' base machines, and with RACE_SETUP_FLAG_AX the first
 * player's machine and its custom base machine, those of players 2..4 and the machines 2 and 4..6. */
/* @orig main_rel 0x0012C110 */
static void sel_load_machine_models(SelMachineModel* models, s16 model_shift, s16 shift) {
    CarModelParams params;
    CustomMachine* machines;
    u32 model_bit;
    u32 bit;
    s16 m;
    s16 q;
    s16 found;
    SelMachineModel* model;

    machines = sel_get_custom_machines();
    model_bit = 1u << model_shift;
    bit = 1u << shift;
    /* Load the models of the machines chosen by the players. */
    for (m = 0; m < SEL_MACHINE_NUM; m++) {
        found = -1;
        for (q = 0; q < PAD_MAX_CONTROLLERS; q++) {
            if (g_race_setup.players[q].machine == m) {
                found = m;
                break;
            }
        }
        if (found != -1) {
            /* Load the chosen machine's model, using its archive slot when it has one. */
            car_model_params_init((s8)found, &params);
            params.color_mask = 0;
            params.color_mask |= (u8)model_bit;
            model = &models[found];
            params.gma_mask = bit;
            if (model->archive != -1) {
                ArchiveSetCurrent(model->archive);
                archive_set_enabled(1);
            }
            archive_change_dir("vehicle/");
            if (g_car_common_tpl == NULL) {
                g_car_common_tpl = archive_load_tpl("carcmntex.tpl");
            }
            car_model_load(&params, model);
            archive_change_dir("..");
            archive_set_enabled(0);
        }
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP) {
        return;
    }
    /* Load the extra display models shown besides the chosen machines. */
    for (m = 0; m < SEL_MACHINE_NUM; m++) {
        found = -1;
        if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
            /* AX mode: player 1's machine, its custom base machine, players 2..4, and machines 2 and 4..6. */
            if (g_race_setup.players[0].machine == m) {
                found = m;
            }
            if (g_race_setup.players[0].machine > SEL_MACHINE_NUM - 1) {
                if ((machines[car_get_main_player()].flags & CUSTOM_MACHINE_FLAG_VALID) &&
                    !(machines[car_get_main_player()].flags & CUSTOM_MACHINE_FLAG_PARTS) &&
                    m == machines[car_get_main_player()].base_machine) {
                    found = m;
                }
            }
            for (q = 1; q < PAD_MAX_CONTROLLERS; q++) {
                if (g_race_setup.players[q].machine == m || (m >= 4 && m <= 6) || m == 2) {
                    found = m;
                    break;
                }
            }
        } else {
            /* Normal set-up: chosen machines and valid custom base machines. */
            for (q = 0; q < PAD_MAX_CONTROLLERS; q++) {
                if (g_race_setup.players[q].machine == m) {
                    found = m;
                    break;
                }
                if (g_race_setup.players[q].machine > SEL_MACHINE_NUM - 1 &&
                    (machines[q].flags & CUSTOM_MACHINE_FLAG_VALID) &&
                    !(machines[q].flags & CUSTOM_MACHINE_FLAG_PARTS) && m == machines[q].base_machine) {
                    found = m;
                    break;
                }
            }
        }
        if (found != -1) {
            car_model_params_init((s8)found, &params);
            params.color_mask = 0;
            params.color_mask |= (u8)(1u << model_shift);
            params.color_mask |= (u8)(1u << (model_shift + 1));
            params.color_mask |= (u8)(1u << (model_shift + 2));
            params.color_mask |= (u8)(1u << (model_shift + 3));
            params.gma_mask = 0;
            archive_change_dir("vehicle/");
            car_model_load(&params, &models[found]);
            archive_change_dir("..");
        }
    }
}

/* Sets up the machine displays of the valid custom machines that have CUSTOM_MACHINE_FLAG_PARTS
 * (bit `shift`; nothing with RACE_SETUP_FLAG_STORY_SETUP). */
/* @orig main_rel 0x0012C47C */
static void sel_machine_disp_set(SelMachineDisp* disp, CustomMachine* machines, s16 shift) {
    u32 bit;
    s16 i;

    if (!(g_race_setup.flags & RACE_SETUP_FLAG_STORY_SETUP)) {
        bit = 1u << shift;
        for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
            if ((machines[i].flags & CUSTOM_MACHINE_FLAG_VALID) && (machines[i].flags & CUSTOM_MACHINE_FLAG_PARTS)) {
                sel_machine_disp_load_custom(&machines[i], &disp[i], bit);
            }
        }
    }
}

/* Frees the textures of the colour variants not shown by each loaded machine model (inlined in
 * sel_machine_models_clear). */
/* @orig main_rel 0x0012C524 */
void sel_free_unused_textures(SelMachineModel* models) {
    s16 i;
    s16 k;

    for (i = 0; i < SEL_MACHINE_NUM; i++, models++) {
        if (models->machine >= 0 && models->machine <= SEL_MACHINE_NUM - 1) {
            for (k = 0; k < SEL_COLOR_NUM; k++) {
                if (models->color % SEL_COLOR_NUM != k && models->tex[k] != NULL) {
                    avload_free_tpl(models->tex[k]);
                    models->tex[k] = NULL;
                }
            }
        }
    }
}

/* sel_free_unused_textures, then clears all the machine models. */
/* @orig main_rel 0x0012C5E4 */
void sel_machine_models_clear(SelMachineModel* models) {
    sel_free_unused_textures(models);
    mem_set_fast(models, 0, sizeof(SelMachineModel) * SEL_MACHINE_NUM);
}

/* Frees 9 machine displays. */
/* @orig main_rel 0x0012C6BC */
void sel_machine_disp_free(SelMachineDisp* disp) {
    s16 i;

    for (i = 0; i < 9; i++) {
        sel_machine_disp_unload(&disp[i]);
    }
}

/* Machine whose model is `model` (sel_machine_get_model): the variant models 0x29 and 0x2A/0x2B
 * give their machines SEL_MACHINE_VARIANT_A / _B; -1 if there is none. */
/* @orig main_rel 0x0012C710 */
s16 sel_find_machine_by_model(s32 model) {
    s16 i;

    switch (model) {
        case SEL_MACHINE_VARIANT_A:
        case 0x29:
            return SEL_MACHINE_VARIANT_A;
        case SEL_MACHINE_VARIANT_B:
        case 0x2A:
        case 0x2B:
            return SEL_MACHINE_VARIANT_B;
    }
    for (i = 0; i < SEL_MACHINE_NUM; i++) {
        if (model == sel_machine_get_model(i)) {
            return i;
        }
    }
    return -1;
}

/* Base machine of `machine` (see sel_resolve_base_machine). */
/* @orig main_rel 0x0012C7B8 */
s16 sel_machine_get_base(s16 machine) { return sel_resolve_base_machine(machine); }

/* Model of `machine`: that of its base machine (1 for a negative id). */
/* @orig main_rel 0x0012C930 */
s16 sel_machine_get_model(s16 machine) {
    const s32 models[SEL_MACHINE_NUM] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,
                                         14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
                                         28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40};

    if (machine < 0) {
        return 1;
    }
    return (s16)models[sel_resolve_base_machine(machine)];
}

/* 1 if the base machine of `machine` is SEL_MACHINE_VARIANT_A, 2 if it is SEL_MACHINE_VARIANT_B,
 * 0 otherwise. */
/* @orig main_rel 0x0012CB04 */
s32 sel_machine_get_kind(s16 machine) {
    switch (sel_resolve_base_machine(machine)) {
        case SEL_MACHINE_VARIANT_A:
            return 1;
        case SEL_MACHINE_VARIANT_B:
            return 2;
    }
    return 0;
}

/* Variant model `index` of the base machine of `machine`: 0x29 for SEL_MACHINE_VARIANT_A (index
 * 0), 0x2A / 0x2B for SEL_MACHINE_VARIANT_B (index 0 / 1), -1 otherwise. */
/* @orig main_rel 0x0012CCB0 */
s32 sel_machine_get_variant(s16 machine, s16 index) {
    switch (sel_resolve_base_machine(machine)) {
        case SEL_MACHINE_VARIANT_A:
            if (index == 0) {
                return 0x29;
            }
            return -1;
        case SEL_MACHINE_VARIANT_B:
            switch (index) {
                case 0:
                    return 0x2A;
                case 1:
                    return 0x2B;
            }
            return -1;
    }
    return -1;
}

/* ------------------------------------------------------------------------------------------------
 * sel_static.c, continued (main_rel 0x12CEA8-0x12F4A8; sel_static 0x12D354-0x12E0B8 lie between, in
 * funcdb unit "sel_static")
 * --------------------------------------------------------------------------------------------- */

/* Arguments of the "decide" wait of a player (sel_play_decide_motion, sel_decide_motion_done). */
typedef struct SelDecideArg {
    /* 0x0 */ SelCar* car;
    /* 0x4 */ SelRob* rob;
} SelDecideArg; /* size = 0x8 */

/* The idle motions: names[] index sequences of sel_play_wait_motion (s_sel_wait_order with
 * RACE_SETUP_FLAG_AX clear, s_sel_wait_order_short with it set; local copies in the original). */
static const u8 s_sel_wait_order[8] = {0, 0, 0, 1, 0, 0, 0, 2};
static const u8 s_sel_wait_order_short[3] = {1, 0, 2};

/* s_sel_wait_step: position of each player in the idle motion sequence; starts
 * at the player number so that the players do not move in step. */
static u32 s_sel_wait_step[PAD_MAX_CONTROLLERS] = {0, 1, 2, 3};

/* The course lists (s_sel_cup_courses, _82B4 and _8338: three identical local copies in
 * sel_cup_get_course, sel_cup_find_course and sel_cup_count_courses). */
static const s16 s_sel_cup_courses[SEL_CUP_NUM][SEL_CUP_COURSE_NUM] = {
    {-1, -1, -1, -1, -1, -1},
    {0x01, 0x10, 0x1A, 0x08, 0x05, -1},
    {0x0E, 0x07, 0x0B, 0x0D, 0x03, -1},
    {0x0F, 0x0A, 0x1D, 0x09, 0x1B, -1},
    {0x18, 0x19, 0x11, 0x15, 0x1C, -1},
    {0x1F, 0x20, 0x21, 0x22, 0x23, 0x24},
    {0x24, 0x1F, 0x20, 0x21, 0x22, 0x23},
    {0x52, 0x36, 0x37, 0x38, 0x39, 0x3A},
    {0x51, 0x55, 0x56, 0x57, 0x58, 0x59},
    {0x01, 0x08, 0x07, 0x05, -1, -1},
    {0x10, -1, -1, -1, -1, -1},
};

/* s_sel_rob_arc_path: the path built by sel_rob_arc_path. */
static char s_sel_rob_arc_path[128];

/* s_sel_decide_args */
static SelDecideArg s_sel_decide_args[PAD_MAX_CONTROLLERS];

/* s_sel_custom_machines: the custom machine table (sel_set_custom_machines). */
static CustomMachine* s_sel_custom_machines;

/* g_sel_bgm_alt_a, g_sel_bgm_alt_b; this file's code addresses
 * them relative to its own .bss (s_sel_part_colors + 0x310), so they are sel_static.c's. */
u8 g_sel_bgm_alt_a;
u8 g_sel_bgm_alt_b;

/* Sets up (`load` != 0: registers with sels_rob_arc_alloc and loads, car 0x8F198) or resets (car
 * 0x8F45C) the extra model objects of `machine` in `rob` (one per sel_machine_get_variant; `mask` and
 * `mask2` are passed on). */
/* @orig main_rel 0x0012CEA8 */
void sel_rob_init(s16 machine, SelRob* rob, u32 mask, u32 mask2, s32 load) {
    s16 i;
    s16 model;

    for (i = 0; i < sel_machine_get_kind(machine); i++) {
        model = (s16)sel_machine_get_variant(machine, i);
        if (model != -1) {
            if (load != 0) {
                sels_rob_arc_alloc(model, mask, &rob->variants[i]);
                rob_create(&rob->variants[i], model, mask, mask2);
            } else {
                rob_create_from_disc(&rob->variants[i], model, mask, mask2);
            }
        }
    }
}

/* Path of the pilot archive of model `model` for the machine set-up screen,
 * "/chara/arc/<pilot>_sel[_3000|_1000|_500].arc.lz" (`size`: SEL_ROB_ARC_*, other values: no
 * suffix), in a static buffer. */
/* @orig main_rel 0x0012D254 */
char* sel_rob_arc_path(s32 model, s32 size) {
    const char* name = g_pilot_file_names[model];

    strcpy(s_sel_rob_arc_path, "/chara/arc/");
    strcat(s_sel_rob_arc_path, name);
    strcat(s_sel_rob_arc_path, "_sel");
    switch (size) {
        case SEL_ROB_ARC_DETAIL_HIGH:
            strcat(s_sel_rob_arc_path, "_3000");
            break;
        case SEL_ROB_ARC_DETAIL_MEDIUM:
            strcat(s_sel_rob_arc_path, "_1000");
            break;
        case SEL_ROB_ARC_DETAIL_LOW:
            strcat(s_sel_rob_arc_path, "_500");
            break;
    }
    strcat(s_sel_rob_arc_path, ".arc.lz");
    return s_sel_rob_arc_path;
}

/* Starts an idle motion on `player`'s machine `car` and its extra models in `rob` (nothing for no
 * machine, no car or with RACE_SETUP_FLAG_NO_MODELS; with `when_ended` == 1 only once the current
 * motion has ended). With `name_num` 1 the motion is names[0]; otherwise names[] is stepped through
 * an index sequence (skipping names the model has no motion for). */
/* @orig main_rel 0x0012E0B8 */
void sel_play_wait_motion(s16 player, s16 machine, SelCar* car, SelRob* rob, s32 when_ended, const char** names,
                          u8 name_num) {
    s32 motion;
    s16 i;

    if (machine == -1) {
        return;
    }
    if (car == NULL) {
        return;
    }
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return;
    }
    if (when_ended == 1 && rob_anim_is_done(&car->anim) == 0) {
        return;
    }
    if (name_num == 1) {
        motion = mot_name_list_find(car->anim.motion->motions, names[0]);
    } else {
        do {
            if (g_race_setup.flags & RACE_SETUP_FLAG_AX) {
                motion =
                    mot_name_list_find(car->anim.motion->motions, names[s_sel_wait_order_short[s_sel_wait_step[player] % 3]]);
                if (++s_sel_wait_step[player] > 3) {
                    s_sel_wait_step[player] = 0;
                }
            } else {
                motion = mot_name_list_find(car->anim.motion->motions, names[s_sel_wait_order[s_sel_wait_step[player] & 7]]);
                if (++s_sel_wait_step[player] > 8) {
                    s_sel_wait_step[player] = 0;
                }
            }
        } while (motion == -1);
    }
    rob_anim_set(car, &car->anim, (u16)motion);
    car->flags &= ~SEL_CAR_FLAG_NO_UPDATE;
    for (i = 0; i < sel_machine_get_kind(machine); i++) {
        rob_anim_set(&rob->variants[i], &rob->variants[i].anim, (u16)motion);
        rob->variants[i].flags &= ~SEL_CAR_FLAG_NO_UPDATE;
    }
}

/* Poll of the "decide" wait: 1 once the car's motion has ended (at once with
 * RACE_SETUP_FLAG_NO_MODELS). */
/* @orig main_rel 0x0012E424 */
static u8 sel_decide_motion_poll(SelWait* wait, void* arg) {
    SelCar* car = arg;

    (void)wait;
    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        return 1;
    }
    return (u8)rob_anim_is_done(&car->anim);
}

/* End of the "decide" wait: the player is ready (state 2). In MD_GAME the car and its extra models
 * get SEL_CAR_FLAG_NO_UPDATE, otherwise they start the "SEL_END" motion. */
/* @orig main_rel 0x0012E468 */
static s32 sel_decide_motion_done(SelWait* wait, void* arg) {
    SelDecideArg* decide = arg;
    s32 motion;
    s16 i;

    if (g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS) {
        wait->state = SEL_WAIT_READY;
    } else {
        wait->state = SEL_WAIT_READY;
        if (g_game_mode == MD_GAME) {
            decide->car->flags |= SEL_CAR_FLAG_NO_UPDATE;
            for (i = 0; i < sel_machine_get_kind(sel_find_machine_by_model(decide->car->model)); i++) {
                decide->rob->variants[i].flags |= SEL_CAR_FLAG_NO_UPDATE;
            }
        } else {
            motion = mot_name_list_find(decide->car->anim.motion->motions, "SEL_END");
            rob_anim_set(decide->car, &decide->car->anim, (u16)motion);
            for (i = 0; i < sel_machine_get_kind(sel_find_machine_by_model(decide->car->model)); i++) {
                rob_anim_set(&decide->rob->variants[i], &decide->rob->variants[i].anim, (u16)motion);
            }
        }
    }
    return 0;
}

/* `player` decided: starts the "SEL_DEC" motion on the car and its extra models (unless
 * RACE_SETUP_FLAG_NO_MODELS) and sets up `wait` to make the player ready once it has ended. */
/* @orig main_rel 0x0012ECA8 */
void sel_play_decide_motion(s16 player, s16 machine, SelCar* car, SelRob* rob, SelWait* wait) {
    s16 i;

    if (!(g_race_setup.flags & RACE_SETUP_FLAG_NO_MODELS)) {
        rob_anim_set_by_name(car, &car->anim, "SEL_DEC");
        car->anim.motion->flags |= 1;
        for (i = 0; i < sel_machine_get_kind(machine); i++) {
            rob_anim_set_by_name(&rob->variants[i], &rob->variants[i].anim, "SEL_DEC");
            rob->variants[i].anim.motion->flags |= 1;
        }
    }
    s_sel_decide_args[player].car = car;
    s_sel_decide_args[player].rob = rob;
    wait->poll = sel_decide_motion_poll;
    wait->poll_arg = car;
    wait->done = sel_decide_motion_done;
    wait->done_arg = &s_sel_decide_args[player];
    wait->active = 1;
    wait->frames = 0;
}

/* Course `index` of course list `cup`. */
/* @orig main_rel 0x0012EF24 */
s16 sel_cup_get_course(s16 cup, s16 index) { return s_sel_cup_courses[cup][index]; }

/* The first course list and position holding `course` (-1, -1 if none does). */
/* @orig main_rel 0x0012EF80 */
void sel_cup_find_course(s16 course, s16* cup, s16* index) {
    s16 i;
    s16 j;

    *cup = -1;
    *index = -1;
    for (i = 0; i < SEL_CUP_NUM; i++) {
        for (j = 0; j < SEL_CUP_COURSE_NUM; j++) {
            if (course == s_sel_cup_courses[i][j]) {
                *cup = i;
                *index = j;
                return;
            }
        }
    }
}

/* Number of courses of list `cup`; for the AX cup the number of its courses unlocked (spline
 * 0xF89E4). */
/* @orig main_rel 0x0012F028 */
s16 sel_cup_count_courses(s16 cup) {
    s16 count = 0;
    s16 i;

    if (cup == SEL_CUP_AX) {
        for (i = 0; i < SEL_CUP_COURSE_NUM; i++) {
            if (progress_is_ax_course_unlocked((u8)i) != 0) {
                count++;
            }
        }
    } else {
        for (i = 0; i < SEL_CUP_COURSE_NUM; i++) {
            if (s_sel_cup_courses[cup][i] != -1) {
                count++;
            }
        }
    }
    return count;
}

/* Sets the custom machine table (game.c's per-player records, or another table of 9). */
/* @orig main_rel 0x0012F10C */
void sel_set_custom_machines(CustomMachine* machines) { s_sel_custom_machines = machines; }

/* The custom machine table (sel_set_custom_machines); archive.c, custom_memcard.c, sel_static_disp.c and
 * sel.c read it. */
/* @orig main_rel 0x0012F118 */
CustomMachine* sel_get_custom_machines(void) { return s_sel_custom_machines; }

/* sel.c: notes the frame (g_frame_counter) in RaceSetup.player_frame of `player`. */
/* @orig main_rel 0x0012F128 */
void sel_stamp_player(s16 player) { g_race_setup.player_frame[player] = g_frame_counter; }

/* archive.c, sel.c: notes that `player` pressed A (arg 1) or B (arg 0) on screen `event`
 * (RACE_SETUP_EVENT_*), and the frame. */
/* @orig main_rel 0x0012F150 */
void sel_set_player_event(s16 player, s32 event, s32 arg) {
    g_race_setup.event_frame[player] = g_frame_counter;
    g_race_setup.event[player] = event;
    g_race_setup.event_arg[player] = arg;
}

/* archive.c, sel.c: notes the frame (g_frame_counter) in RaceSetup.ready_frame. */
/* @orig main_rel 0x0012F17C */
void sel_stamp_ready(void) { g_race_setup.ready_frame = g_frame_counter; }

/* Clears the frame stamps and events. */
/* @orig main_rel 0x0012F194 */
void sel_clear_stamps(void) {
    s32 i;

    g_race_setup.ready_frame = 0;
    for (i = 0; i < PAD_MAX_CONTROLLERS; i++) {
        g_race_setup.event_frame[i] = 0;
        g_race_setup.event[i] = 0;
        g_race_setup.event_arg[i] = 0;
        g_race_setup.player_frame[i] = 0;
    }
}

/* Starts the countdown of the set-up screen (only with RACE_SETUP_FLAG_AX; 0: off). */
/* @orig main_rel 0x0012F1E8 */
void sel_timer_set(s32 frames) {
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        return;
    }
    if (frames == 0) {
        g_race_setup.timer = -1;
    } else {
        g_race_setup.timer = frames;
    }
    g_race_setup.timer_stopped = 0;
}

/* TRUE if the countdown is off (-1; FALSE without RACE_SETUP_FLAG_AX). */
/* @orig main_rel 0x0012F228 */
BOOL sel_timer_is_off(void) {
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        return FALSE;
    }
    return g_race_setup.timer == -1;
}

/* Frames left of the countdown, -1 if it is off (or without RACE_SETUP_FLAG_AX). */
/* @orig main_rel 0x0012F258 */
s32 sel_timer_get(void) {
    if (!(g_race_setup.flags & RACE_SETUP_FLAG_AX)) {
        return -1;
    }
    if (g_race_setup.timer < 0) {
        return -1;
    }
    return g_race_setup.timer;
}

/* Sets up the screen effect of course *course (screen_effect 0x7B2E8) and adds the event
 * "SelS_MiniStageDisp" (sel_static_disp 0x13C1A0, argument `course`) to `events` (*event_id). */
/* @orig main_rel 0x0012F28C */
void sel_mini_stage_start(EventList* events, s32* event_id, s32 level, u8* course) {
    stage_load_sel(*course);
    event_set_list(events);
    *event_id = event_add("SelS_MiniStageDisp", sel_mini_stage_disp, course, level);
}

/* Empty; game_course_intro_update calls it. */
/* @orig main_rel 0x0012F308 */
void sel_mini_stage_nop(void) {}

/* Kills the "SelS_MiniStageDisp" event (if any) and ends the screen effect (screen_effect 0x7B4C0). */
/* @orig main_rel 0x0012F30C */
void sel_mini_stage_stop(EventList* events, s32* event_id) {
    if (*event_id != -1) {
        event_set_list(events);
        event_kill(*event_id);
        *event_id = -1;
    }
    stage_free_sel();
}

/* Course choice: on a course of venue 1 or 0x11 (once unlocked, spline 0xF8CF0(0)) Z toggles
 * g_sel_bgm_alt_a, on venue 4 (spline 0xF8CF0(1)) g_sel_bgm_alt_b; on other courses they are
 * cleared. */
/* @orig main_rel 0x0012F358 */
void sel_update_bgm_alt(s16 course) {
    if ((g_course_venue[course] == 1 || g_course_venue[course] == 0x11) && progress_is_bgm_unlocked(0) != 0) {
        if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_TRIGGER_Z) {
            g_sel_bgm_alt_a = (g_sel_bgm_alt_a != 1);
            if (g_sel_bgm_alt_a) {
                sound_se_play(SEL_SE_DECIDE);
            } else {
                sound_se_play(SEL_SE_CURSOR);
            }
        }
    } else {
        g_sel_bgm_alt_a = 0;
    }
    if (g_course_venue[course] == 4 && progress_is_bgm_unlocked(1) != 0) {
        if (g_pad_buttons[g_race_setup.main_port].pressed & PAD_TRIGGER_Z) {
            g_sel_bgm_alt_b = (g_sel_bgm_alt_b != 1);
            if (g_sel_bgm_alt_b) {
                sound_se_play(SEL_SE_DECIDE);
            } else {
                sound_se_play(SEL_SE_CURSOR);
            }
        }
    } else {
        g_sel_bgm_alt_b = 0;
    }
}

/* ================================================================================================
 * Scripted computer drivers (main_rel 0x12F4A8-0x130EE8, called by enemy_ctrl 0xC4ABC for the
 * driving modes CarCpu.mode 1..0x24; see archive.h)
 * ============================================================================================= */

/* Number of machines of a race (and of s_cpu_script_grid). */
#define CPU_SCRIPT_CAR_NUM 30

/* Object kind passed to phys 0xE5430 / 0xE54A8: the obstacles avoided in modes 5..8. */
#define CPU_SCRIPT_OBSTACLE_KIND 2

/* Position of a machine in the formation of modes 0xF..0x13. */
typedef struct CpuScriptSlot {
    /* 0x0 */ f32 lateral;  /* lateral offset */
    /* 0x4 */ f32 distance; /* distance (slot 0: the leader) */
} CpuScriptSlot;            /* size = 0x8 */

/* s_cpu_script_grid: the formation slot of each machine. */
static const CpuScriptSlot s_cpu_script_grid[CPU_SCRIPT_CAR_NUM] = {
    {0.0f, 800.0f},  {0.0f, 510.0f},   {0.0f, 520.0f},  {-5.0f, 525.0f},  {5.0f, 525.0f},  {-10.0f, 530.0f},
    {10.0f, 530.0f}, {-15.0f, 535.0f}, {15.0f, 535.0f}, {-8.0f, 580.0f},  {8.0f, 580.0f},  {-12.0f, 580.0f},
    {12.0f, 580.0f}, {-5.0f, 620.0f},  {5.0f, 620.0f},  {-12.0f, 630.0f}, {12.0f, 630.0f}, {-5.0f, 630.0f},
    {5.0f, 630.0f},  {-12.0f, 635.0f}, {12.0f, 635.0f}, {0.0f, 635.0f},   {0.0f, 645.0f},  {-10.0f, 690.0f},
    {10.0f, 690.0f}, {-5.0f, 690.0f},  {5.0f, 690.0f},  {-5.0f, 730.0f},  {0.0f, 730.0f},  {5.0f, 730.0f},
};

/* `x` limited to lo..hi (written out inline in the original). */
static inline f32 cpu_script_clamp(f32 x, f32 lo, f32 hi) { return (x < lo) ? lo : ((x > hi) ? hi : x); }

/* The game's random number generator (the seed is main.dol's g_rand_seed; inlined). */
static inline s32 cpu_script_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (s32)((g_rand_seed >> 16) & 0x7FFF);
}

/* The hand-written mathutil routines of main.dol used here: mathutil_sqrt is the square root of
 * its argument (0 for zero, denormal and negative input), mathutil_vec_dot_normalized_safe the
 * cosine of the angle between two vectors, dot(a, b) / sqrt(|a|^2 |b|^2). */

static void cpu_script_steer(CarCpu* cpu, CarCourse* course);

/* Scripted driving of computer machine `car` in CarCpu.mode 1..0x21 (called by enemy_ctrl 0xC4ABC,
 * which several modes call back for its own driving and then scale). `level` (g_race_mode.level)
 * makes some modes faster. Modes 0xF..0x13 keep a formation behind machine 0 (s_cpu_script_grid). */
/* @orig main_rel 0x0012F4A8 */
void cpu_script_drive(Car* car) {
    s8 level = g_race_mode.level;
    CarCourse* course = car_get_course(car->index);
    CarCpu* cpu = car->cpu;
    Car* car0 = car_get(0);
    CarCourse* lead = car_get_course(0);

    switch (cpu->mode) {
        /* Mode 1: brakes on the centre line. */
        case 1:
            cpu->brake = 1.0f;
            cpu->accel = 0.0f;
            cpu->target = 0.0f;
            cpu_script_steer(cpu, course);
            break;

        /* Mode 2: accelerator 0.5 on the centre line. */
        case 2:
            cpu->brake = 0.0f;
            cpu->accel = 0.5f;
            cpu->target = 0.0f;
            cpu_script_steer(cpu, course);
            break;

        /* Mode 3: accelerator 0.3. Within 40 of machine 0 and not hit: far left or right (bit 1 of its index); else one
         * of four lines near the centre (index % 4). */
        case 3: {
            BOOL in_range = fabsf(lead->distance - course->distance) < 40.0f;

            cpu->brake = 0.0f;
            if (in_range && !(car->flags & (CAR_FLAG_WALL_HIT | CAR_FLAG_CAR_HIT))) {
                cpu->accel = 0.3f;
                cpu->target = -0.42f + 0.84f * (f32)((car->index >> 1) & 1);
            } else {
                cpu->accel = 0.3f;
                cpu->target = -0.225f + 0.15f * (f32)(car->index % 4);
            }
            cpu_script_steer(cpu, course);
            break;
        }

        /* Mode 4: its own driving (enemy_control_main with CAR_CPU_FLAG_SCRIPT_DRIVE cleared, CAR_CPU_FLAG_NO_BOOST) at
         * 0.35 of its accelerator, without boost. */
        case 4:
            cpu->flags &= ~1u;
            cpu->flags |= 0x10;
            enemy_control_main(car);
            cpu->flags &= ~0x10u;
            cpu->accel = cpu->accel * 0.35f;
            car->flags &= ~(CAR_FLAG_BOOSTING | CAR_FLAG_ACTION_Y);
            cpu->flags |= 1;
            break;

        case 5:
        case 6:
        case 7:
        case 8: {
            /* drive along the course, steering around the obstacles near the point the machine reaches
             * in 1/43.2 of its speed (km/h) */
            f32 look = 0.0231481474f * car->speed;
            f32 lat = course->lateral / course->half_width;
            f32 lead_lat = lead->lateral / lead->half_width;
            Vec ahead;
            Vec target;
            Vec ofs;
            Vec obj_pos;
            Vec d;
            Vec side;
            const Vec* vel;
            const Vec* pos;
            void* obj;
            f32 probe_y;
            f32 dy;
            f32 dist2;
            f32 scale;
            f32 radius;
            f32 cos_side;
            f32 len2;
            u8 avoided = 0;
            s32 i;

            /* `target` is the probe point; the accelerator starts at 1, the line at -0.1. */
            ahead.x = course->forward.x * look;
            ahead.y = course->forward.y * look;
            ahead.z = course->forward.z * look;
            cpu->brake = 0.0f;
            target.x = car->pos.x + ahead.x;
            target.y = car->pos.y + ahead.y;
            target.z = car->pos.z + ahead.z;
            cpu->accel = 1.0f;
            probe_y = 1e-05f + target.y;
            cpu->margin = 0.0f;
            dy = probe_y - target.y;
            cpu->target = -0.1f;
            /* Every obstacle (the physics objects of CPU_SCRIPT_OBSTACLE_KIND). */
            for (i = 0; i < phys_get_count(CPU_SCRIPT_OBSTACLE_KIND); i++) {
                /* Where the obstacle is after two more steps of its velocity, against the probe point. */
                obj = phys_get_obj(CPU_SCRIPT_OBSTACLE_KIND, (s16)i);
                vel = phys_obj_get_vel(obj);
                ofs.x = vel->x * 2.0f;
                ofs.y = vel->y * 2.0f;
                ofs.z = vel->z * 2.0f;
                pos = phys_obj_get_pos(obj);
                obj_pos.x = pos->x + ofs.x;
                obj_pos.y = pos->y + ofs.y;
                obj_pos.z = pos->z + ofs.z;
                /* the height is taken as the probe's */
                obj_pos.y = probe_y;
                dist2 = ppc_len2(obj_pos.x - target.x, dy, obj_pos.z - target.z);
                scale = phys_obj_get_scale(obj)->x;
                radius = 10.0f + phys_obj_get_radius(obj) * scale;
                /* Closer than its scaled radius plus 10: the machine steers around it. */
                if (dist2 < radius * radius) {
                    /* side: across the course (up x forward); the sign of cos_side tells on which side of the probe
                     * the obstacle is. */
                    d.x = obj_pos.x - target.x;
                    d.y = obj_pos.y - target.y;
                    d.z = obj_pos.z - target.z;
                    side.x = ppc_fnmsubs(course->up.z, course->forward.y, course->up.y * course->forward.z);
                    side.y = ppc_fnmsubs(course->up.x, course->forward.z, course->up.z * course->forward.x);
                    side.z = ppc_fnmsubs(course->up.y, course->forward.x, course->up.x * course->forward.y);
                    cos_side = mathutil_vec_dot_normalized_safe(&side, &d);
                    len2 = ppc_len2(d.x, d.y, d.z);
                    radius -= mathutil_sqrt(len2 * (1.0f - cos_side * cos_side / len2));
                    /* choose the side of the obstacle to pass on */
                    /* (the original computes and stores the target twice) */
                    if (cos_side < 0.0f) {
                        cpu->target = course->lateral / course->half_width - radius / course->half_width;
                    } else {
                        cpu->target = course->lateral / course->half_width + radius / course->half_width;
                    }
                    if (cos_side < 0.0f) {
                        cpu->target = course->lateral / course->half_width - radius / course->half_width;
                    } else {
                        cpu->target = course->lateral / course->half_width + radius / course->half_width;
                    }
                    /* An obstacle was avoided; the accelerator is 1 plus 0.05 per mode above 5. */
                    avoided = 1;
                    cpu->accel = 1.0f + 0.05f * (f32)(cpu->mode - 5);
                }
            }
            switch (cpu->mode) {
                case 5:
                    /* Mode 5: CAR_FLAG_ACTION_Y in the first 3000 of the course while below 1000 km/h with no
                     * obstacle, or while machine 0 is not 50 behind; in the first 1000 it keeps its lateral
                     * position. Then mode 6's spin attack test; its accelerator is 0.8 plus 0.05 per level. */
                    if ((car->speed < 1000.0f && !avoided) || lead->distance > course->distance - 50.0f) {
                        if (course->distance < 3000.0f) {
                            car->flags |= CAR_FLAG_ACTION_Y;
                        }
                    }
                    if (course->distance < 1000.0f) {
                        cpu->target = course->lateral / course->half_width;
                    }
                    /* fallthrough */
                case 6:
                    if (fabsf(lat - lead_lat) < 0.15f &&
                        course->distance - lead->distance < 20.0f * (f32)((s32)((car0->flags >> 5) & 1) + 1) &&
                        !avoided && course->distance > 5.0f + lead->distance && !(car->flags & CAR_FLAG_BOOSTING) &&
                        level == 0 && (car0->flags & (CAR_FLAG_SPIN_ATTACK | CAR_FLAG_SIDE_ATTACK))) {
                        car->flags |= CAR_FLAG_SPIN_ATTACK;
                    }
                    if (cpu->mode == 5) {
                        cpu->accel = 0.8f + 0.05f * (f32)level;
                    } else if ((!avoided && fabsf(course->lateral / course->half_width) < 0.4f) ||
                               (car0->flags & (CAR_FLAG_SPIN_ATTACK | CAR_FLAG_BOOSTING | CAR_FLAG_SIDE_ATTACK))) {
                        if (car->speed > 600.0f && lead->distance < course->distance) {
                            cpu->accel = 0.5f;
                        } else if (!avoided) {
                            cpu->accel = 1.0f;
                            car->flags |= CAR_FLAG_ACTION_Y;
                        } else {
                            cpu->accel = 0.5f;
                            if (car->speed > 600.0f) {
                                cpu->brake = 1.0f;
                            }
                        }
                    } else {
                        cpu->accel = 0.6f;
                    }
                    break;
                case 7:
                case 8:
                    /* Modes 7 and 8: the highest accelerator (1.3). */
                    cpu->accel = 1.3f;
                    break;
            }
            cpu->target = cpu_script_clamp(cpu->target, -0.48f, 0.48f);
            cpu_script_steer(cpu, course);
            break;
        }

        /* Modes 9..14: its own driving (enemy_control_main) with the margin 0 and a larger accelerator. Mode 12 adds
         * CAR_CPU_FLAG_NO_OVERTAKE, mode 13 also NO_PIT, mode 14 also NO_BOOST. */
        case 9:
        case 10:
        case 11:
        case 12:
        case 13:
        case 14: {
            f32 saved = cpu->margin;

            cpu->brake = 0.0f;
            cpu->flags &= ~1u;
            switch (cpu->mode) {
                case 14:
                    cpu->flags |= 0x10;
                    /* fallthrough */
                case 13:
                    cpu->flags |= 0x8;
                    /* fallthrough */
                case 12:
                    cpu->flags |= 0x4;
                    break;
            }
            cpu->margin = 0.0f;
            enemy_control_main(car);
            /* x1.5, x1.75, x2 in modes 9, 10, 11; x1.2 in modes 12..14. */
            if (cpu->mode == 9) {
                cpu->accel = cpu->accel * 1.5f;
            } else if (cpu->mode == 10) {
                cpu->accel = cpu->accel * 1.75f;
            } else if (cpu->mode == 11) {
                cpu->accel = cpu->accel * 2.0f;
            } else {
                cpu->accel = cpu->accel * 1.2f;
            }
            /* At most 1.3; the margin and the flags go back. */
            cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
            cpu->margin = saved;
            cpu->flags |= 1;
            cpu->flags &= ~4u;
            cpu->flags &= ~8u;
            cpu->flags &= ~0x10u;
            break;
        }

        case 15:
        case 16:
        case 17: {
            /* the formation behind machine 0 (slot 0); `crowd` shrinks with every machine that has
             * flag 0x880 */
            f32 crowd = 1.0f;
            CarCourse* second;
            f32 grid_ofs;
            s32 i;

            /* crowd: 1/60 less for every machine without input or off the course. */
            for (i = 0; i < CPU_SCRIPT_CAR_NUM; i++) {
                if (car_get_flags(i) & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE)) {
                    crowd -= 0.0166666675f;
                }
            }
            /* The target: machine 0's lateral position (within +-0.125) plus this machine's slot. */
            second = car_get_course(1);
            cpu->target = lead->lateral / lead->half_width;
            grid_ofs = s_cpu_script_grid[car->index].lateral / course->half_width;
            cpu->target = cpu_script_clamp(cpu->target, -0.125f, 0.125f);
            cpu->target = cpu->target + grid_ofs;
            /* The machine's yaw against the course beyond 0x400 moves the target by 0.1 (+ for 0x400..0x8000, - for
             * 0x8000..0xFC00). */
            if (course->angle > 0x400 && course->angle < 0x8000) {
                cpu->target = cpu->target + 0.1f;
            } else if (course->angle > 0x8000 && course->angle < 0xFC00) {
                cpu->target = cpu->target - 0.1f;
            }
            /* Mode 17: the target times 2.5. */
            if (cpu->mode == 17) {
                cpu->target = cpu->target * 2.5f;
            }
            grid_ofs = 0.1f * grid_ofs;
            cpu->target = cpu_script_clamp(cpu->target, -0.45f + grid_ofs, 0.45f + grid_ofs);
            cpu->brake = 0.0f;
            /* Machine 1, and every machine outside mode 15: 1.3 while machine 0 boosts, 0.6 when further ahead of
             * machine 0 than twice the gap of slots 0 and 1 (times crowd), else 0.8. */
            if (car->index == 1 || cpu->mode != 15) {
                if (car0->flags & CAR_FLAG_BOOSTING) {
                    cpu->accel = 1.3f;
                } else if (course->distance - lead->distance >
                           crowd * (2.0f * (s_cpu_script_grid[0].distance - s_cpu_script_grid[1].distance))) {
                    cpu->accel = 0.6f;
                } else {
                    cpu->accel = 0.8f;
                }
            } else if (car_get_flags(1) & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE)) {
                /* Mode 15 with machine 1 out (no input or off the course): 1.3, and machine 0's line within 5 of it. */
                cpu->accel = 1.3f;
                if ((f32)abs((s32)(lead->distance - course->distance)) < 5.0f) {
                    cpu->target = lead->lateral / lead->half_width;
                }
            } else {
                /* Mode 15 otherwise: from the distance to its slot behind machine 1 (a fifth of it). */
                cpu->accel = ((second->distance - course->distance) -
                              (s_cpu_script_grid[car->index].distance - s_cpu_script_grid[1].distance)) /
                             5.0f;
            }
            if (cpu->accel > 1.3) {
                cpu->accel = 1.3f;
            } else if (cpu->accel < 0.0f) {
                cpu->accel = 0.0f;
                /* (brakes with -0: the accel was cleared first) */
                cpu->brake = 100.0f * -cpu->accel;
            }
            /* CAR_FLAG_ACTION_Y while machine 1 is less than the gap of slots 0 and 1 (times crowd) ahead of machine
             * 0. */
            if (second->distance - lead->distance <
                crowd * (s_cpu_script_grid[0].distance - s_cpu_script_grid[1].distance)) {
                car->flags |= CAR_FLAG_ACTION_Y;
            }
            cpu_script_steer(cpu, course);
            break;
        }

        case 18:
        case 19: {
            CarCourse* second = car_get_course(1);
            f32 grid_ofs;
            f32 limit;

            /* Modes 18 and 19: machine 0's lateral position; the accelerator is the distance to a point 10 ahead of
             * machine 0 (at most 1.3). */
            cpu->target = lead->lateral / lead->half_width;
            grid_ofs = s_cpu_script_grid[car->index].lateral / course->half_width;
            cpu->brake = 0.0f;
            cpu->accel = (10.0f + lead->distance) - course->distance;
            if (cpu->accel > 1.3) {
                cpu->accel = 1.3f;
            } else if (cpu->accel < 0.0f) {
                /* Mode 19 beyond that point: 0.8 (a spin attack within 0.05 of it), braking above 800 km/h. */
                if (cpu->mode == 19) {
                    if (cpu->accel > -0.05f) {
                        car->flags |= CAR_FLAG_SPIN_ATTACK;
                    }
                    cpu->accel = 0.8f;
                    if (car->speed > 800.0f) {
                        cpu->brake = 1.0f;
                    }
                } else {
                    /* Mode 18 beyond that point: no accelerator when above 600 km/h and faster than 0.95 of machine
                     * 0; else, within 0.1 of the point, a spin attack by chance (more often with the level); else
                     * 0.8. */
                    limit = 0.95f * car_get_speed(0);
                    if (car_get_speed(car->index) > limit && car_get_speed(car->index) > 600.0f) {
                        cpu->accel = 0.0f;
                        cpu->brake = 100.0f * -cpu->accel;
                    } else if (cpu->accel > -0.1f && (cpu_script_rand() & 7) < level * 2 + 1) {
                        car->flags |= CAR_FLAG_SPIN_ATTACK;
                    } else {
                        cpu->accel = 0.8f;
                    }
                }
                /* Below 500 km/h always 0.8. */
                if (car_get_speed(car->index) < 500.0f) {
                    cpu->accel = 0.8f;
                }
            }
            /* Mode 18 ahead of machine 1: 0.5, braking above 500 km/h. */
            if (cpu->mode == 18 && course->distance > second->distance) {
                cpu->accel = 0.5f;
                if (car->speed > 500.0f) {
                    cpu->brake = 1.0f;
                }
            }
            /* The slot's offset only when more than 10 from machine 0. */
            if (fabsf(course->distance - lead->distance) > 10.0f) {
                cpu->target = cpu->target + grid_ofs;
            }
            cpu->target = cpu_script_clamp(cpu->target, -0.4f, 0.4f);
            cpu_script_steer(cpu, course);
            break;
        }

        /* Mode 20: within 120 (40 less per level) of machine 0 and not hit: far left or right at 0.6, braking above
         * 500 km/h; else one of four lines near the centre at 1.0 (0.5 when more than 1000 away). */
        case 20: {
            f32 gap = fabsf(lead->distance - course->distance);
            BOOL in_range = gap < 120.0f - 40.0f * (f32)level;
            BOOL far_away = gap > 1000.0f;

            cpu->brake = 0.0f;
            if (in_range && !(car->flags & (CAR_FLAG_WALL_HIT | CAR_FLAG_CAR_HIT))) {
                if (car->speed > 500.0f) {
                    cpu->brake = 0.5f;
                }
                cpu->accel = 0.6f;
                cpu->target = -0.38f + 0.76f * (f32)((car->index >> 1) & 1);
            } else {
                cpu->target = -0.225f + 0.15f * (f32)(car->index % 4);
                if (far_away) {
                    cpu->accel = 0.5f;
                } else {
                    cpu->accel = 1.0f;
                }
            }
            cpu_script_steer(cpu, course);
            break;
        }

        /* Modes 21..23: its own driving (enemy_control_main) without boost; Car.machine is the machine's index for the
         * call. */
        case 21:
        case 22:
        case 23: {
            s16 saved = car->machine;

            cpu->flags &= ~1u;
            cpu->flags |= 0x10;
            car->machine = car->index;
            enemy_control_main(car);
            car->machine = saved;
            cpu->flags &= ~0x10u;
            car->flags &= ~(CAR_FLAG_BOOSTING | CAR_FLAG_ACTION_Y);
            cpu->flags |= 1;
            break;
        }

        /* Mode 24: to the far left or right (bit 1 of its index) at 0.25; it brakes once further than 0.35 from the
         * centre. */
        case 24:
            if (fabsf(course->lateral / course->half_width) < 0.35f) {
                cpu->accel = 0.25f;
            } else {
                cpu->brake = 1.0f;
                cpu->accel = 0.0f;
            }
            cpu->target = -0.38f + 0.76f * (f32)((car->index >> 1) & 1);
            cpu_script_steer(cpu, course);
            break;

        /* Modes 25..28: its own driving (margin 0, CAR_CPU_FLAG_KEEP_LINE cleared); the accelerator times 1.00 / 1.01
         * / 1.02 / 1.03 plus 0.02 per level, at most 1.3. */
        case 25: {
            f32 saved = cpu->margin;

            cpu->flags &= ~1u;
            cpu->flags &= ~0x08000000u;
            cpu->margin = 0.0f;
            enemy_control_main(car);
            cpu->accel = cpu->accel * (1.0 + 0.02 * level);
            cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
            cpu->margin = saved;
            cpu->flags |= 1;
            break;
        }

        case 26: {
            f32 saved = cpu->margin;

            cpu->flags &= ~1u;
            cpu->flags &= ~0x08000000u;
            cpu->margin = 0.0f;
            enemy_control_main(car);
            cpu->accel = cpu->accel * (1.01f + 0.02 * level);
            cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
            cpu->margin = saved;
            cpu->flags |= 1;
            break;
        }

        case 27: {
            f32 saved = cpu->margin;

            /* Mode 27 only: 1.05 more while machine 0 is not 100 behind. */
            cpu->flags &= ~1u;
            cpu->flags &= ~0x08000000u;
            cpu->margin = 0.0f;
            enemy_control_main(car);
            cpu->accel = cpu->accel * (1.02f + 0.02 * level);
            if (lead->distance > course->distance - 100.0f) {
                cpu->accel = cpu->accel * 1.05f;
            }
            cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
            cpu->margin = saved;
            cpu->flags |= 1;
            break;
        }

        case 28: {
            f32 saved = cpu->margin;

            cpu->flags &= ~1u;
            cpu->flags &= ~0x08000000u;
            cpu->margin = 0.0f;
            enemy_control_main(car);
            cpu->accel = cpu->accel * (1.03f + 0.02 * level);
            cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
            cpu->margin = saved;
            cpu->flags |= 1;
            break;
        }

        /* Mode 29: attacks machine 0 from close by. */
        case 29: {
            BOOL behind = lead->distance > course->distance;
            f32 gap = fabsf(lead->distance - course->distance);
            BOOL within50 = gap < 50.0f;
            BOOL within25 = gap < 25.0f;

            /* Further away (25 behind it, 50 ahead of it): its own driving, the accelerator times 1.1 plus 0.05 per
             * level. */
            cpu->brake = 0.0f;
            if ((behind && !within25) || (!behind && !within50)) {
                f32 saved = cpu->margin;

                cpu->flags &= ~1u;
                cpu->margin = 0.0f;
                enemy_control_main(car);
                cpu->accel = cpu->accel * (1.1f + 0.05 * level);
                cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
                cpu->margin = saved;
                cpu->flags |= 1;
                break;
            }
            /* Close: a spin attack on machine 0's line (from behind at 1.3, from 25..50 ahead at 0.8); within 25
             * ahead it goes to the other side at 1.3. */
            if (car->flags & CAR_FLAG_SPIN_ATTACK) {
                cpu->accel = 1.3f;
                cpu->target = lead->lateral / lead->half_width;
            } else if (behind) {
                car->flags |= CAR_FLAG_SPIN_ATTACK;
                cpu->accel = 1.3f;
                cpu->target = lead->lateral / lead->half_width;
            } else if (within50 && !within25) {
                car->flags |= CAR_FLAG_SPIN_ATTACK;
                cpu->accel = 0.8f;
                cpu->target = lead->lateral / lead->half_width;
            } else {
                cpu->accel = 1.3f;
                cpu->target = -2.0f * lead->lateral / lead->half_width;
            }
            /* The machine's yaw against the course beyond 0x400 moves the target by 0.1 (+ for 0x400..0x8000, - for
             * 0x8000..0xFC00). */
            if (course->angle > 0x400 && course->angle < 0x8000) {
                cpu->target = cpu->target + 0.1f;
            } else if (course->angle > 0x8000 && course->angle < 0xFC00) {
                cpu->target = cpu->target - 0.1f;
            }
            cpu->target = cpu_script_clamp(cpu->target, -0.45f, 0.45f);
            cpu_script_steer(cpu, course);
            break;
        }

        /* Modes 30..33: its own driving without overtaking or pit stops, with Car.machine 6 and the margin 0 for the
         * call. */
        case 30:
        case 31:
        case 32:
        case 33: {
            BOOL ahead = lead->distance > course->distance - 5.0f;
            f32 saved = cpu->margin;
            s16 saved_machine = car->machine;
            f32 gap = fabsf(lead->distance - course->distance);
            BOOL within10 = gap < 10.0f;
            BOOL within5 = gap < 5.0f;

            cpu->brake = 0.0f;
            cpu->flags &= ~1u;
            cpu->flags |= 0xC;
            car->machine = 6;
            cpu->margin = 0.0f;
            enemy_control_main(car);
            car->machine = saved_machine;
            /* x2 in modes 30 and 33 (33 also sets CAR_CPU_FLAG_NO_BOOST), x1.5 in mode 31, x0.8 and brakes above 800
             * km/h in mode 32. */
            switch (cpu->mode) {
                case 33:
                    cpu->flags |= 0x10;
                    /* fallthrough */
                case 30:
                    cpu->accel = cpu->accel * 2.0f;
                    break;
                case 31:
                    cpu->accel = cpu->accel * 1.5f;
                    break;
                case 32:
                    cpu->accel = cpu->accel * 0.8f;
                    if (car->speed > 800.0f) {
                        cpu->brake = 1.0f;
                    }
                    break;
            }
            cpu->accel = (cpu->accel < 1.3) ? cpu->accel : 1.3;
            cpu->margin = saved;
            cpu->flags |= 1;
            /* Within 5 of machine 0: CAR_FLAG_BOOSTING. Within 10 (not mode 33): machine 0's line, with a boost and
             * a side attack when machine 0 is not 5 behind, else a spin attack. */
            if (within5) {
                car->flags |= CAR_FLAG_BOOSTING;
            } else if (within10 && cpu->mode != 33) {
                cpu->target = lead->lateral / lead->half_width;
                if (ahead) {
                    car->flags |= CAR_FLAG_BOOSTING | CAR_FLAG_SIDE_ATTACK;
                } else {
                    car->flags |= CAR_FLAG_SPIN_ATTACK;
                }
                cpu->target = cpu_script_clamp(cpu->target, -0.45f, 0.45f);
                cpu_script_steer(cpu, course);
            }
            /* No boost below 50 energy. */
            if (car->energy < 50.0f) {
                car->flags &= ~CAR_FLAG_BOOSTING;
            }
            break;
        }
    }
}

/* Steering of the scripted drivers: CarCpu.steer from the distance of the target to the machine's
 * lateral position (x10, limited to -1..1), CarCpu.heading from the machine's angle to the course
 * (smoothed with flag 0x2). (Inlined in cpu_script_follow.) */
/* @orig main_rel 0x00130B8C */
static void cpu_script_steer(CarCpu* cpu, CarCourse* course) {
    f32 heading;
    u16 angle;

    cpu->steer = 10.0f * (cpu->target - course->lateral / course->half_width);
    cpu->steer = cpu_script_clamp(cpu->steer, -1.0f, 1.0f);
    angle = course->angle;
    if (angle <= 0x8000) {
        heading = (f32)angle / 2048.0f;
    } else if (angle > 0x8000) {
        heading = -(f32)(0x10000 - angle) / 2048.0f;
    } else {
        heading = 0.0f;
    }
    if (cpu->flags & 2) {
        cpu->heading = cpu->heading + 0.2f * (heading - cpu->heading);
    } else {
        cpu->heading = heading;
    }
}

/* Modes 0x22..0x24 (called by enemy_ctrl 0xC4ABC): cruise at half throttle; in 0x23 / 0x24 keep 3
 * behind machine 0, offset to one side of the course. */
/* @orig main_rel 0x00130C84 */
void cpu_script_follow(Car* car) {
    CarCourse* course = car_get_course(car->index);
    CarCourse* lead = car_get_course(0);
    CarCpu* cpu = car->cpu;
    f32 offset;

    /* port: the original leaves `offset` uninitialised in other modes (only 0x22..0x24 call this) */
    offset = 0.0f;
    PORT_NOTE("offset 0 outside modes 0x22..0x24");
    cpu->target = 0.0f;
    switch (cpu->mode) {
        case 0x22:
            offset = 0.0f;
            break;
        case 0x23:
            offset = 4.0f / course->surface_width;
            break;
        case 0x24:
            offset = -4.0f / course->surface_width;
            break;
    }
    cpu->target = cpu->target + offset;
    cpu->brake = 0.0f;
    cpu->accel = 0.5f;
    car->start_boost_charge = 0.0f;
    if (cpu->mode >= 0x23 && cpu->mode < 0x25) {
        cpu->accel = ((lead->distance - 3.0f) - course->distance) * 0.25f;
        if (cpu->accel > 0.52f) {
            cpu->accel = 0.52f;
        }
        if (cpu->accel < 0.45f) {
            cpu->accel = 0.45f;
        }
    }
    if (cpu->accel > 1.3) {
        cpu->accel = 1.3f;
    } else if (cpu->accel < 0.0f) {
        cpu->accel = 0.0f;
        cpu->brake = 100.0f * -cpu->accel;
    }
    cpu_script_steer(cpu, course);
}
