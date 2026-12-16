/* face.c - the pilot faces of the race HUD (main.rel 0xD123C-0xD2FBF), see face.h; followed by the debug
 * window loader (0xD2FC0-0xD3213).
 *
 * face.c's .data starts with a copy of the table of 45 link state names ("NON", "MASTER RECV", ...,
 * "ERROR"; lbl_1_data_3D670 .. lbl_1_data_3D868 and the pointer table gap_04_0003D86E_data) that a shared
 * header gives every source file including it (see _prolog.c g_link_state_names); nothing in this file
 * uses it. The code addresses this file's strings relative to its start. */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "main/face.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/modules.h"
#include "dol/msl_stdlib.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/burner.h"
#include "main/car.h"
#include "main/effect.h"
#include "main/font.h"
#include "main/load.h"
#include "main/relocation.h"
#include "main/camera.h"
#include "main/game_c.h"
/* clang-format on */

/* Machines that get no face: retired / out of the race (CAR_FLAG_NON_RACER | CAR_FLAG_OFF_COURSE |
 * CAR_FLAG_NO_INPUT). */
#define FACE_CAR_OUT_FLAGS (CAR_FLAG_NON_RACER | CAR_FLAG_OFF_COURSE | CAR_FLAG_NO_INPUT)
/* The machine flashes (it was hit): the face shakes while the race runs (SMD_GAME_RACE). */
#define FACE_CAR_FLASH_FLAGS (CAR_FLAG_CAR_HIT | CAR_FLAG_WALL_HIT)

/* Frames a new placing must last before a slot shows it. */
#define FACE_RANK_DELAY 20
/* FaceSlot.lead_timer when the machine takes the lead, FaceSlot.shake_timer when it flashes. */
#define FACE_LEAD_FRAMES 70
#define FACE_SHAKE_FRAMES 10

/* Distance of the camera from the face (FaceSlot.eye_work.z at rest). */
#define FACE_EYE_Z 1.8f

/* The EFB area the faces are rendered in, and the texture they are copied to (half the size). */
#define FACE_EFB_X 512
#define FACE_EFB_Y 352
#define FACE_EFB_SIZE 128
#define FACE_TEX_SIZE 64

/* Bytes of face.c's heap. */
#define FACE_HEAP_SIZE 0x40000

/* The name of the face model in a pilot's face GMA. */
#define FACE_MODEL_NAME "KAO"

/* .data */
static s32 s_face_heap = -1;      /* s_face_heap: face.c's heap (-1: none; face_heap_create) */
static s32 s_face_prev_heap = -1; /* s_face_prev_heap: the current heap before face_heap_push */

/* .bss */
static FaceWork s_face;          /* s_face (.. lbl_1_bss_7ACE8) */
static u32 s_face_heap_size;     /* s_face_heap_size */
static void* s_face_heap_mem;    /* s_face_heap_mem (8 bytes; the second word is not used): the heap's block */
static RelModule s_debug_window; /* s_debug_window: the debug window module */

DebugWindowFunc g_debug_window_draw_func;      /* g_debug_window_draw_func */
DebugWindowFunc g_debug_window_draw_late_func; /* g_debug_window_draw_late_func */
DebugWindowFunc g_debug_window_frame_func;     /* g_debug_window_frame_func */
DebugWindowFunc g_debug_window_mode_func;      /* g_debug_window_mode_func */

static void face_heap_push(void);
static void face_heap_pop(void);
static u8 face_get_rank(u8 car);
static void debug_window_load(const char* file_name, RelModule* mod);

/* Frees the face textures and model of machine `car` (inlined wherever a slot gives up its pilot). */
static inline void face_free_pilot(FaceWork* work, u32 car) {
    u8 index = (u8)car;

    if (work->tpls[index] != NULL) {
        avload_free_tpl(work->tpls[index]);
        work->tpls[index] = NULL;
    }
    if (work->gmas[index] != NULL) {
        avload_free_gma(work->gmas[index]);
        work->gmas[index] = NULL;
    }
}

/* The raw 32-bit word of a float field (the face shake hashes the bits of the machine's momentum).
 * port: the console loads the fields as words. */
static inline u32 face_word(const void* field) {
    u32 word;

    memcpy(&word, field, sizeof(word));
    return word;
}

/* Loads the face textures and model of the pilot of machine `car` from the "chara" folder (the colour
 * variant of the machine's colour if there is one; the story mode's special faces in chapters 3, 4 and
 * 5) into the blocks FaceWork.tpls[car] / gmas[car] (allocated here unless a block is still there).
 * FALSE if a file is missing. */
/* @orig main_rel 0x000D123C */
static BOOL face_load_pilot(u8 car) {
    LoadFile file;
    char path[0x80];
    u8 machine;
    struct SelMachineModel* model;
    const char* pilot;
    u8 color;
    u32 size;
    Tpl* tpl;
    u8* data;
    Gma* gma;

    /* port: zeroed; the console closes the file after a failed open too, and load_close then reads an
     * unset LoadFile.in_aram */
    memset(&file, 0, sizeof(file));
    avfile_change_dir("chara");
    machine = (u8)sel_machine_get_base(car_get_machine((s8)car));
    model = car_model_get((s8)car);
    pilot = g_pilot_file_names[sel_machine_get_model(machine)];
    color = (u8)model->color % 4;
    if (color != 0 && color != 4) {
        sprintf(path, "%s_face_cv%d.tpl", pilot, color);
        if (!load_open(path, &file)) {
            sprintf(path, "%s_face.tpl", pilot);
            OSReport("Can't open face color valiation! type:%2d col:%2d\n", machine, color);
        }
        load_close(&file);
    } else {
        sprintf(path, "%s_face.tpl", pilot);
    }
    if (g_game_mode == MD_STORY) {
        switch (g_race_mode.kind) {
            case 3:
                if (machine == 6) {
                    sprintf(path, "falcon_face_st3.tpl");
                }
                break;
            case 5:
                if (machine == 6) {
                    sprintf(path, "falcon_face_st5.tpl");
                }
                break;
            case 4:
                if (machine == 23 && color != 0) {
                    switch (car % 5) {
                        case 0:
                            sprintf(path, "michael_face_st4_1.tpl");
                            break;
                        case 1:
                            sprintf(path, "michael_face_st4_2.tpl");
                            break;
                        case 2:
                            sprintf(path, "michael_face_st4_3.tpl");
                            break;
                        case 3:
                            sprintf(path, "michael_face_st4_4.tpl");
                            break;
                        default:
                            sprintf(path, "michael_face_st4_5.tpl");
                            break;
                    }
                }
                break;
        }
    }
    if (!load_open(path, &file)) {
        avfile_change_dir("..");
        return FALSE;
    }
    size = load_get_length(&file);
    tpl = s_face.tpls[car];
    if (tpl == NULL) {
        /* port: room for the native Tpl header in front of the file (0x20 bytes on the console) */
        tpl = alloc_malloc(g_main_heap, ((size + 0x1F) & ~0x1Fu) + AVLOAD_TPL_HEAD_SIZE, "face.c", 210);
    }
    /* the file starts at the first 32-byte boundary after the header (console: (tpl + 0x3F) & ~0x1F) */
    data = (u8*)tpl + ((((uintptr_t)tpl + AVLOAD_TPL_HEAD_SIZE + 0x1F) & ~(uintptr_t)0x1F) - (uintptr_t)tpl);
    DCInvalidateRange(data, size);
    load_read(&file, data, (s32)size, 0);
    /* (avload_tpl_from_data, inlined; the header is part of the block: freed with it) */
    tpl->count = read_be_u32(((const TplFile*)(const void*)data)->count);
    tpl->descs = ((TplFile*)(void*)data)->descs;
    tpl->file = data;
    tpl->flags = 0;
    s_face.tpls[car] = tpl;

    sprintf(path, "%s_face.gma", pilot);
    if (g_game_mode == MD_STORY) {
        switch (g_race_mode.kind) {
            case 3:
                if (machine == 6) {
                    sprintf(path, "falcon_face_st3.gma");
                }
                break;
            case 5:
                if (machine == 6) {
                    sprintf(path, "falcon_face_st5.gma");
                }
                break;
            case 4:
                if (machine == 23 && color != 0) {
                    switch (car % 5) {
                        case 0:
                            sprintf(path, "michael_face_st4_1.gma");
                            break;
                        case 1:
                            sprintf(path, "michael_face_st4_2.gma");
                            break;
                        case 2:
                            sprintf(path, "michael_face_st4_3.gma");
                            break;
                        case 3:
                            sprintf(path, "michael_face_st4_4.gma");
                            break;
                        default:
                            sprintf(path, "michael_face_st4_5.gma");
                            break;
                    }
                }
                break;
        }
    }
    if (!load_open(path, &file)) {
        avfile_change_dir("..");
        return FALSE;
    }
    size = load_get_length(&file);
    gma = s_face.gmas[car];
    if (gma == NULL) {
        /* port: room for the native Gma header in front of the file (0x20 bytes on the console) */
        gma = alloc_malloc(g_main_heap, ((size + 0x1F) & ~0x1Fu) + AVLOAD_GMA_HEAD_SIZE, "face.c", 289);
    }
    data = (u8*)gma + AVLOAD_GMA_HEAD_SIZE;
    DCInvalidateRange(data, size);
    load_read(&file, data, (s32)size, 0);
    avload_gma_from_data(data, gma, s_face.tpls[car]);
    /* the header is the start of the model's block: freed with it */
    gma->flags &= ~GMA_FLAG_CALLER_HEADER;
    s_face.gmas[car] = gma;
    avfile_change_dir("..");
    return TRUE;
}

/* Creates face.c's heap (FACE_HEAP_SIZE bytes of the main heap). */
/* @orig main_rel 0x000D1780 */
void face_heap_create(void) {
    s_face_heap_size = FACE_HEAP_SIZE;
    s_face_heap_mem = alloc_malloc(g_main_heap, FACE_HEAP_SIZE, "face.c", 330);
    s_face_heap = heap_create_sub(s_face_heap_mem, (u8*)s_face_heap_mem + s_face_heap_size);
}

/* Destroys face.c's heap and gives its block back to the main heap. */
/* @orig main_rel 0x000D17E8 */
void face_heap_destroy(void) {
    heap_destroy(s_face_heap);
    alloc_free(g_main_heap, s_face_heap_mem, "face.c", 338);
    s_face_heap = -1;
}

/* Allocates the slots, the per-machine face tables and the slots' face textures in face.c's heap. */
/* @orig main_rel 0x000D1848 */
void face_init(void) {
    FaceWork* work = &s_face;
    const Vec eye_start = {0.0f, 0.0f, FACE_EYE_Z};
    u32 tex_size;
    FaceSlot* slot;
    s32 i;

    face_heap_push();
    work->slots = alloc_calloc(g_main_heap, FACE_SLOT_NUM * sizeof(FaceSlot), "face.c", 351);
    work->players_only = 0;
    work->car_count = car_get_num();
    work->gmas = alloc_calloc(g_main_heap, work->car_count * sizeof(Gma*), "face.c", 371);
    work->tpls = alloc_calloc(g_main_heap, work->car_count * sizeof(Tpl*), "face.c", 372);
    tex_size = GXGetTexBufferSize(FACE_TEX_SIZE, FACE_TEX_SIZE, GX_TF_RGB5A3, GX_FALSE, 0);
    slot = work->slots;
    for (i = 0; i < FACE_SLOT_NUM; i++, slot++) {
        slot->eye_work = eye_start;
        slot->rank_timer = 0;
        slot->car = FACE_SLOT_NO_CAR;
        slot->flags &= ~FACE_SLOT_FLAG_NO_FACE;
        slot->flags &= ~FACE_SLOT_FLAG_40000000;
        slot->tex = alloc_malloc(g_main_heap, tex_size, "face.c", 394);
        memset(slot->tex, 0, 4);
    }
    face_heap_pop();
}

/* Queues the loads of the face archives ("face_gma.arc", "face_tpl.arc") and of the colour variant
 * textures of every machine's pilot (`color_masks`: per machine, the colour as a bit 1 << colour), and in
 * the story mode the special faces of the chapter. */
/* @orig main_rel 0x000D19B8 */
void face_preload(const s8* color_masks) {
    char path[0x80];
    char cv_path[0x80];
    s32 i;
    const char* pilot;
    u8 color;

    avfile_change_dir("chara");
    load_request_file("face_gma.arc", LOAD_REQ_ARCHIVE);
    load_request_file("face_tpl.arc", LOAD_REQ_ARCHIVE);
    for (i = 0; i < (s8)car_get_num(); i++, color_masks++) {
        pilot = g_pilot_file_names[sel_machine_get_model((s8)sel_machine_get_base(car_get_machine((s8)i)))];
        car_model_get((s8)i);
        color = (u8)(31 - ppc_cntlzw((u32)(s32)*color_masks)) % 4;
        if (color != 0 && color != 4) {
            sprintf(cv_path, "%s_face_cv%d.tpl", pilot, color);
            load_request_file(cv_path, LOAD_REQ_FILE);
        }
    }
    if (g_game_mode == MD_STORY) {
        switch (g_race_mode.kind) {
            case 3:
                sprintf(path, "falcon_face_st3.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "falcon_face_st3.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                break;
            case 5:
                sprintf(path, "falcon_face_st5.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "falcon_face_st5.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                break;
            case 4:
                sprintf(path, "michael_face_st4_1.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_1.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_2.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_2.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_3.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_3.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_4.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_4.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_5.gma");
                load_request_file(path, LOAD_REQ_FILE);
                sprintf(path, "michael_face_st4_5.tpl");
                load_request_file(path, LOAD_REQ_FILE);
                break;
        }
    }
    avfile_change_dir("..");
}

/* At the start of a race: counts the slots (the machines still racing, at most FACE_SLOT_NUM; with
 * players_only the first four machines), frees the pilots of the slots and gives each slot the pilot of
 * the machine at its placing. */
/* @orig main_rel 0x000D1C94 */
void face_setup(void) {
    FaceWork* work = &s_face;
    FaceSlot* slot;
    u32 i;
    u32 j;
    u8 rank;

    /* Nothing without face.c's heap (s_face_heap -1); the loading runs on that heap (face_heap_push / _pop). */
    if (s_face_heap == -1) {
        return;
    }
    face_heap_push();
    if (work->players_only != 0) {
        work->slot_count = work->car_count;
        if (work->slot_count > 4) {
            work->slot_count = 4;
        }
    } else {
        work->slot_count = 0;
        for (i = 0; i < work->car_count; i++) {
            if (!(car_get_flags((s32)i) & FACE_CAR_OUT_FLAGS)) {
                work->slot_count++;
            }
        }
        if (work->slot_count > FACE_SLOT_NUM) {
            work->slot_count = FACE_SLOT_NUM;
        }
    }

    /* The slots give up the pilots they had. */
    for (slot = work->slots, i = 0; i < work->slot_count; i++, slot++) {
        if (slot == NULL) {
            face_heap_pop();
            return;
        }
        if (slot->car != FACE_SLOT_NO_CAR) {
            face_free_pilot(work, slot->car);
        }
    }

    /* players_only: slot i gets machine i. Otherwise each machine whose placing (face_get_rank) is below
     * slot_count takes the next slot, as racer game_get_player_at_rank(placing). A slot whose pilot cannot be
     * loaded gets FACE_SLOT_FLAG_NO_FACE. */
    j = 0;
    if (work->players_only != 0) {
        slot = work->slots;
        for (i = 0; i < work->slot_count; i++) {
            rank = face_get_rank((u8)i);
            if (slot == NULL) {
                face_heap_pop();
                return;
            }
            if (j <= (u32)(work->slot_count - 1)) {
                slot->rank = rank;
                slot->next_rank = rank;
                slot->racer = (s32)i;
                slot->car = i;
                slot->machine = sel_machine_get_base(car_get_machine((s8)i));
                slot->lead_timer = 0;
                slot->shake_timer = 0;
                slot->rank_timer = FACE_RANK_DELAY;
                if (face_load_pilot((u8)slot->car)) {
                    slot->flags &= ~FACE_SLOT_FLAG_NO_FACE;
                } else {
                    slot->flags |= FACE_SLOT_FLAG_NO_FACE;
                }
                j++;
                slot++;
            }
        }
    } else {
        slot = work->slots;
        for (i = 0; i < work->car_count; i++) {
            rank = face_get_rank((u8)i);
            if (slot == NULL) {
                face_heap_pop();
                return;
            }
            if (rank <= work->slot_count - 1 && j <= (u32)(work->slot_count - 1)) {
                slot->rank = rank;
                slot->next_rank = rank;
                slot->racer = game_get_player_at_rank(rank);
                slot->car = i;
                slot->machine = sel_machine_get_base(car_get_machine((s8)i));
                slot->lead_timer = 0;
                slot->shake_timer = 0;
                slot->rank_timer = FACE_RANK_DELAY;
                if (face_load_pilot((u8)slot->car)) {
                    slot->flags &= ~FACE_SLOT_FLAG_NO_FACE;
                } else {
                    slot->flags |= FACE_SLOT_FLAG_NO_FACE;
                }
                j++;
                slot++;
            }
        }
    }
    face_heap_pop();
}

/* At the end of a race: frees the slots' textures and pilots, the per-machine tables and the slots. */
/* @orig main_rel 0x000D1F88 */
void face_exit(void) {
    FaceWork* work = &s_face;
    FaceSlot* slot;
    s32 i;

    if (s_face_heap == -1) {
        return;
    }
    face_heap_push();
    for (i = 0, slot = work->slots; i < FACE_SLOT_NUM; i++, slot++) {
        if (slot->tex != NULL) {
            alloc_free(g_main_heap, slot->tex, "face.c", 625);
            slot->tex = NULL;
        }
        if (i < work->slot_count) {
            face_free_pilot(work, slot->car);
        }
    }
    if (work->gmas != NULL) {
        alloc_free(g_main_heap, work->gmas, "face.c", 631);
        work->gmas = NULL;
    }
    if (work->tpls != NULL) {
        alloc_free(g_main_heap, work->tpls, "face.c", 632);
        work->tpls = NULL;
    }
    if (work->slots != NULL) {
        alloc_free(g_main_heap, work->slots, "face.c", 635);
        work->slots = NULL;
    }
    face_heap_pop();
}

/* Moves the camera of a slot's face: back to its rest position, nodding while lead_timer runs (it is only
 * set during the race), or shaking randomly (decreasing with shake_timer) while shake_timer runs; eye takes
 * the result. */
/* @orig main_rel 0x000D2110 */
static void face_slot_update_eye(FaceSlot* slot) {
    Vec nod = {0.0f, 0.0f, 0.0f};
    f32 strength;
    f32 x;
    f32 y;
    f32 z;

    if (slot->lead_timer != 0) {
        if (slot->lead_timer > 35 && slot->lead_timer < 40) {
            nod.y = 0.08f;
        }
        if (slot->lead_timer > 25 && slot->lead_timer < 30) {
            nod.y = 0.08f;
        }
        if (slot->lead_timer < 20) {
            nod.y = 0.08f;
        }
    }
    slot->eye_work.x += nod.x;
    slot->eye_work.y -= nod.y;
    slot->eye_work.z -= nod.z;
    if (slot->lead_timer != 0) {
        slot->eye_work.x += 0.1 * -slot->eye_work.x;
        slot->eye_work.y += 0.1 * -slot->eye_work.y;
        slot->eye_work.z += 0.1 * (FACE_EYE_Z - slot->eye_work.z);
    } else if (slot->shake_timer != 0) {
        strength = (f32)slot->shake_timer / 10.0f;
        x = 0.5 * (strength * ((u16)effect_rand() / 32767.0f - 0.5));
        y = strength * ((u16)effect_rand() / 32767.0f - 0.5);
        z = FACE_EYE_Z + strength * ((u16)effect_rand() / 32767.0f - 0.5);
        slot->eye_work.x += 0.2 * (x - slot->eye_work.x);
        slot->eye_work.y += 0.2 * (y - slot->eye_work.y);
        slot->eye_work.z += 0.2 * (z - slot->eye_work.z);
    } else {
        slot->eye_work.x += 0.1 * -slot->eye_work.x;
        slot->eye_work.y += 0.1 * -slot->eye_work.y;
        slot->eye_work.z += 0.1 * (FACE_EYE_Z - slot->eye_work.z);
    }
    slot->eye = slot->eye_work;
}

/* Event "Face" (game.c): follows the placings. A slot whose placing changed takes it over after
 * FACE_RANK_DELAY frames; then every slot does, the pilots that left the first six are freed and each
 * machine that came into them gets a free slot and its pilot loaded. Single screen only. */
/* @orig main_rel 0x000D2404 */
void face_update(void* arg) {
    FaceWork* work = &s_face;
    FaceSlot* slot;
    FaceSlot* other;
    FaceSlot* free_slot;
    u8 i;
    u8 j;
    u8 car;
    u8 k;
    u8 rank;
    BOOL missing;
    BOOL vacant;

    (void)arg;
    if (camera_get_view_num() > 1) {
        return;
    }
    if (s_face_heap == -1) {
        return;
    }
    face_heap_push();
    /* next_rank: the placing of each slot's machine now. */
    for (slot = work->slots, i = 0; i < work->slot_count; i++, slot++) {
        slot->next_rank = face_get_rank((u8)slot->car);
    }
    /* Per slot: the lead and shake timers count down (shake_timer is set to FACE_SHAKE_FRAMES while the machine
     * flashes in SMD_GAME_RACE); rank_timer counts down while the placing differs and is reset otherwise. */
    for (slot = work->slots, i = 0; i < work->slot_count; i++, slot++) {
        face_slot_update_eye(slot);
        if (slot->lead_timer != 0) {
            slot->lead_timer--;
        }
        if (slot->shake_timer != 0) {
            slot->shake_timer--;
        }
        if ((car_get_flags((s32)slot->car) & FACE_CAR_FLASH_FLAGS) && game_get_race_state() == SMD_GAME_RACE) {
            slot->shake_timer = FACE_SHAKE_FRAMES;
        }
        if (slot->rank != slot->next_rank) {
            slot->rank_timer--;
        } else {
            slot->rank_timer = FACE_RANK_DELAY;
        }
        if (slot->rank_timer != 0) {
            continue;
        }
        /* rank_timer reached 0: every slot takes its new placing; lead_timer becomes FACE_LEAD_FRAMES for a slot
         * that moves into first place in SMD_GAME_RACE and 0 for the others. */
        for (other = work->slots, j = 0; j < work->slot_count; j++, other++) {
            if (work->players_only == 0 && other->rank < FACE_SLOT_NUM && other->next_rank >= FACE_SLOT_NUM) {
                face_free_pilot(work, other->car);
            }
            if (other->rank != 0 && other->next_rank == 0 && game_get_race_state() == SMD_GAME_RACE) {
                other->lead_timer = FACE_LEAD_FRAMES;
            } else {
                other->lead_timer = 0;
            }
            other->rank = other->next_rank;
            if (work->players_only != 0) {
                other->racer = (s32)other->car;
            } else {
                other->racer = game_get_player_at_rank((u8)other->next_rank);
            }
        }
        if (work->players_only != 0) {
            continue;
        }
        /* Each machine in the first FACE_SLOT_NUM placings that no slot with a placing under FACE_SLOT_NUM holds
         * takes the first slot whose placing is FACE_SLOT_NUM or more, if there is one. */
        for (car = 0; car < work->car_count; car++) {
            rank = face_get_rank(car);
            if (rank >= FACE_SLOT_NUM) {
                continue;
            }
            missing = TRUE;
            for (other = work->slots, k = 0; k < work->slot_count; k++, other++) {
                if (other->rank < FACE_SLOT_NUM && missing && car == other->car) {
                    missing = FALSE;
                }
            }
            if (!missing) {
                continue;
            }
            vacant = TRUE;
            for (free_slot = work->slots, k = 0; k < work->slot_count; k++, free_slot++) {
                if (free_slot->rank >= FACE_SLOT_NUM && vacant) {
                    free_slot->rank = rank;
                    free_slot->next_rank = rank;
                    free_slot->car = car;
                    /* (the machine of slot index i, not of `car`: as in the original) */
                    free_slot->machine = sel_machine_get_base(car_get_machine((s8)i));
                    if (work->players_only != 0) {
                        free_slot->racer = car;
                    } else {
                        free_slot->racer = game_get_player_at_rank((u8)free_slot->next_rank);
                    }
                    if (face_load_pilot(car)) {
                        free_slot->flags &= ~FACE_SLOT_FLAG_NO_FACE;
                    } else {
                        free_slot->flags |= FACE_SLOT_FLAG_NO_FACE;
                    }
                    if (free_slot->next_rank == 0) {
                        free_slot->lead_timer = FACE_LEAD_FRAMES;
                    } else {
                        free_slot->lead_timer = 0;
                    }
                    vacant = FALSE;
                }
            }
        }
    }
    face_heap_pop();
}

/* Event "FaceDisp" (game.c): renders the face of each shown slot into the EFB corner FACE_EFB_X,
 * FACE_EFB_Y (FACE_EFB_SIZE square, cleared first) and copies it into the slot's texture at half size;
 * restores matrix B, the viewport, the scissor box and the projection afterwards. Single screen only. */
/* @orig main_rel 0x000D27B8 */
void face_disp(void* arg) {
    FaceWork* work = &s_face;
    Mtx saved_mtxb;
    Mtx44 proj;
    Mtx view;
    f32 viewport[6];
    f32 projection[7];
    Vec at;
    u32 scissor_left;
    u32 scissor_top;
    u32 scissor_wd;
    u32 scissor_ht;
    GXColor clear;
    FaceSlot* slot;
    s32 i;
    Gma* gma;
    GmaModel* model;
    MathutilScratch* scratch;
    Car* car_obj;
    u32 car;
    u32 hash;
    u16 hash_x;
    u16 hash_y;
    f32 energy;
    s32 period;
    f32 blink;
    f32 amplitude;
    f32 shake_x;
    f32 shake_y;

    (void)arg;
    if (camera_get_view_num() > 1) {
        return;
    }
    if (s_face_heap == -1) {
        return;
    }
    face_heap_push();
    mathutil_mtx_copy(mathutil_scratch()->mtxb, saved_mtxb);
    GXGetViewportv(viewport);
    GXGetScissor(&scissor_left, &scissor_top, &scissor_wd, &scissor_ht);
    GXGetProjectionv(projection);
    view_frustum_save();
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    C_MTXPerspective(proj, 5.0f, 1.0f, 0.1f, 90000.0f);
    gxutil_set_projection(proj, GX_PERSPECTIVE);
    GXSetViewport(512.0f, 352.0f, 128.0f, 128.0f, 0.0f, 1.0f);
    gxutil_set_scissor(FACE_EFB_X, FACE_EFB_Y, FACE_EFB_SIZE, FACE_EFB_SIZE);
    for (slot = work->slots, i = 0; i < work->slot_count; i++, slot++) {
        if (slot->rank >= FACE_SLOT_NUM) {
            continue;
        }
        if (game_get_race_state() == SMD_GAME_RACE_RESULT) {
            slot->lead_timer = 0;
            slot->shake_timer = 0;
        }
        at = (Vec){0.0f, 0.0f, 0.0f};
        mathutil_mtxA_from_lookat(&slot->eye, &at);
        mathutil_mtxA_to_mtx(mathutil_scratch()->mtxb);
        if (slot->shake_timer != 0 && game_get_race_state() == SMD_GAME_RACE) {
            if (slot->shake_timer % 3 == 0) {
                objput_set_color_add_rgba(0.5f, 0.5f, 0.5f, 0.5f);
            } else {
                objput_set_color_add_rgba(0.1f, 0.1f, 0.1f, 0.5f);
            }
        } else {
            objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
        }
        /* below 25 (the machine glows red, car.h Car.energy) the face blinks red, faster below 15 */
        energy = car_get_energy((s32)slot->car);
        if (energy < 25.0f && game_get_race_state() == SMD_GAME_RACE) {
            period = 30;
            if (energy < 15.0f) {
                period = 15;
            }
            blink = (f32)((u32)g_frame_counter % (u32)period) / (f32)period;
            if (blink < 0.1f) {
                blink = 0.1f;
            } else if (blink > 1.0f) {
                blink = 1.0f;
            }
            avdisp_set_ambient(1.0f, blink, blink);
        } else {
            avdisp_set_ambient(1.0f, 1.0f, 1.0f);
        }
        gma = work->gmas[slot->car];
        mathutil_mtxA_from_identity();
        /* clear the EFB corner: copy it into the texture with clearing */
        gxutil_set_tex_copy_src(FACE_EFB_X, FACE_EFB_Y, FACE_EFB_SIZE, FACE_EFB_SIZE);
        gxutil_set_tex_copy_dst((u16)(FACE_EFB_SIZE * 0.5), (u16)(FACE_EFB_SIZE * 0.5), GX_TF_RGB5A3, GX_TRUE);
        clear = (GXColor){0, 0, 0, 0};
        gxutil_set_copy_clear(clear, 0x00FFFFFF);
        GXCopyTex(slot->tex, GX_TRUE);
        screen_apply_clear_color();
        if (gma != NULL) {
            car = slot->car;
            avdisp_get_mtx_ptrs();
            mathutil_mtxA_to_mtx(view);
            model = avload_find_model(gma, FACE_MODEL_NAME);
            if (model != NULL) {
                mathutil_mtxA_from_mtxB_mult_mtx(view);
                mathutil_mtxA_rotate_x(-0x4000);
                mathutil_mtxA_rotate_z(-0x4000);
                /* move the model 0.02 back along its local z axis */
                scratch = mathutil_scratch();
                scratch->mtxa[0][3] = ppc_fmadds(scratch->mtxa[0][2], -0.02f, scratch->mtxa[0][3]);
                scratch->mtxa[1][3] = ppc_fmadds(scratch->mtxa[1][2], -0.02f, scratch->mtxa[1][3]);
                scratch->mtxa[2][3] = ppc_fmadds(scratch->mtxa[2][2], -0.02f, scratch->mtxa[2][3]);
                if (game_get_race_state() == SMD_GAME_RACE) {
                    car_obj = car_get((s32)car);
                    if (car_obj->spin_attack_turn != 0) {
                        if (car_obj->spin_attack_dir != 0) {
                            mathutil_mtxA_rotate_z((s16)-car_obj->spin_attack_turn);
                        } else {
                            mathutil_mtxA_rotate_z((s16)car_obj->spin_attack_turn);
                        }
                    }
                    /* a pseudo-random tilt from the bits of the machine's momentum */
                    hash = face_word(&car_obj->momentum.z) ^
                           (face_word(&car_obj->momentum.x) ^ face_word(&car_obj->momentum.y));
                    hash_x = (u16)(hash ^ face_word(&car_obj->angular_momentum_y));
                    hash_y = (u16)(hash ^ face_word(car_obj->angular_momentum_x_bytes));
                    amplitude = 4.0e-5f * car_obj->drag;
                    shake_x = amplitude * (hash_x / 65536.0f);
                    shake_y = amplitude * (hash_y / 65536.0f);
                    mathutil_mtxA_rotate_x((s16)((s16)(s32)(10430.378f * shake_x) * 2));
                    mathutil_mtxA_rotate_y((s16)((s16)(s32)(10430.378f * shake_y) * 2));
                }
                gxutil_load_mtxa();
                objput_draw_model(model);
            }
            GXCopyTex(slot->tex, GX_TRUE);
        }
        GXInvalidateTexAll();
        objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    }
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    view_frustum_restore();
    mathutil_mtx_copy(saved_mtxb, mathutil_scratch()->mtxb);
    GXSetViewport(viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]);
    gxutil_set_scissor(scissor_left, scissor_top, scissor_wd, scissor_ht);
    gxutil_set_projectionv(projection);
    face_heap_pop();
}

/* Face slot `index` (no range check). Caller: hud_draw_faces. */
/* @orig main_rel 0x000D2D24 */
FaceSlot* face_get_slot(s32 index) { return &s_face.slots[index]; }

/* Non-zero when there is one face per player (only face_init sets it, to 0). Callers: hud_draw_faces,
 * sel_time_disp_faces. */
/* @orig main_rel 0x000D2D38 */
s32 face_is_players_only(void) { return s_face.players_only; }

/* The number of face slots in use (set by face_setup). Callers: hud_draw_screen, sel_time_disp_faces. */
/* @orig main_rel 0x000D2D48 */
u8 face_get_slot_count(void) { return s_face.slot_count; }

/* The slot showing placing `rank`; NULL if there is none, or (during the race) if its machine is out. */
/* @orig main_rel 0x000D2D58 */
FaceSlot* face_find_slot_by_rank(u32 rank) {
    s32 i;

    for (i = 0; i < s_face.slot_count; i++) {
        if (rank == s_face.slots[i].rank) {
            if (game_get_race_state() == SMD_GAME_RACE && (car_get_flags((s32)s_face.slots[i].car) & FACE_CAR_OUT_FLAGS)) {
                return NULL;
            }
            return &s_face.slots[i];
        }
    }
    return NULL;
}

/* qsort order of placings (u8). */
/* @orig main_rel 0x000D2E18 */
static int face_rank_compare(const void* a, const void* b) {
    u8 rank_a = *(const u8*)a;
    u8 rank_b = *(const u8*)b;

    if (rank_a > rank_b) {
        return 1;
    }
    if (rank_a < rank_b) {
        return -1;
    }
    return 0;
}

/* The placing of machine `car` (car_get_course_rank); with players_only its placing among the
 * players' machines. */
/* @orig main_rel 0x000D2E44 */
static u8 face_get_rank(u8 car) {
    u8 ranks[FACE_SLOT_NUM];
    u8 i;

    if (s_face.players_only != 0) {
        if (car >= 4) {
            GAME_PANIC_AT("face.c", 1267, "Not Player CarId!");
        }
        for (i = 0; i < s_face.slot_count; i++) {
            ranks[i] = car_get_course_rank(i);
        }
        msl_qsort(ranks, s_face.slot_count, 1, face_rank_compare);
        for (i = 0; i < s_face.slot_count; i++) {
            if (ranks[i] == car_get_course_rank(car)) {
                return i;
            }
        }
        return ranks[car];
    }
    return car_get_course_rank(car);
}

/* Makes face.c's heap the current heap (face_heap_pop goes back). */
/* @orig main_rel 0x000D2F50 */
static void face_heap_push(void) { s_face_prev_heap = heap_set_current(s_face_heap); }

/* Makes the heap that was current before face_heap_push current again. Callers: face_init, face_setup,
 * face_exit, face_update, face_disp. */
/* @orig main_rel 0x000D2F84 */
static void face_heap_pop(void) { heap_set_current(s_face_prev_heap); }

/* face.c's heap (-1: none). Callers: game_start_race, game_init. */
/* @orig main_rel 0x000D2FB0 */
s32 face_get_heap(void) { return s_face_heap; }

/* ================================================================================================
 * The debug window (main_rel 0xD2FC0-0xD3213): on development hardware with extended memory the game
 * loads the module "fze.window.rel" into the extended memory and runs its _prolog; the module sets the
 * hooks g_debug_window_*_func. The module is not on the disc.
 * ============================================================================================= */

/* At start-up (main.rel _prolog): loads the debug window module "fze.window.rel". */
/* @orig main_rel 0x000D2FC0 */
void debug_window_init(void) {
    char path[0x40];

    strcpy(path, "fze.");
    strcat(path, "window");
    strcat(path, ".rel");
    debug_window_load(path, &s_debug_window);
}

/* Loads the debug window module `file_name` into `mod` and runs its _prolog (only with extended memory,
 * AV_FLAG_EXT_MEM). */
/* @orig main_rel 0x000D3020 */
static void debug_window_load(const char* file_name, RelModule* mod) {
    DVDFileInfo info;
    const GameModule* module;

    if (!(g_av_flags & AV_FLAG_EXT_MEM)) {
        return;
    }
    mod->module = NULL;
    mod->bss = NULL;
    if (!DVDOpen(file_name, &info)) {
        return;
    }
    /* port: the console requires the bottom of the free extended memory (g_av_ext_mem_lo) to be below
     * 0x82000000, else it reports "Caution : Debug Window can't use. (Arena problem)\n" and returns (the
     * file stays open); then it allocates the module image (the file length rounded up to 32 bytes) and
     * its .bss (OSModuleHeader.bssSize, 0x20 if 0) from the bottom of the extended memory
     * (alloc_ext_mem_bottom, 32-byte aligned), reads the file with dvderr_read, links it with OSLink and
     * calls OSModuleHeader.prolog. Natively the modules are part of the executable (modules_find); a
     * module the port does not have counts as a failed read. */
    module = modules_find(file_name);
    if (module != NULL) {
        mod->module = module;
        modules_fresh_data(module); /* port: the module's statics as read from the disc (modules.h) */
        if (module->prolog != NULL) {
            module->prolog();
        }
    } else {
        OSReport("Caution : Debug Window can't use. (Cant read DVD)\n");
        mod->module = NULL;
    }
    DVDClose(&info);
}

/* Calls the debug window hook g_debug_window_draw_func if one is set (nothing sets it). Caller: main_prolog. */
/* @orig main_rel 0x000D3144 */
void debug_window_draw(void) {
    if (g_debug_window_draw_func != NULL) {
        g_debug_window_draw_func();
    }
}

/* Calls the debug window hook g_debug_window_draw_late_func if one is set (nothing sets it). Caller: main_prolog. */
/* @orig main_rel 0x000D3178 */
void debug_window_draw_late(void) {
    if (g_debug_window_draw_late_func != NULL) {
        g_debug_window_draw_late_func();
    }
}

/* Calls the debug window hook g_debug_window_frame_func if one is set (nothing sets it). Caller: main_prolog. */
/* @orig main_rel 0x000D31AC */
void debug_window_frame_begin(void) {
    if (g_debug_window_frame_func != NULL) {
        g_debug_window_frame_func();
    }
}

/* Calls the debug window hook g_debug_window_mode_func if one is set (nothing sets it). Caller: mode_on_change. */
/* @orig main_rel 0x000D31E0 */
void debug_window_mode_change(void) {
    if (g_debug_window_mode_func != NULL) {
        g_debug_window_mode_func();
    }
}
